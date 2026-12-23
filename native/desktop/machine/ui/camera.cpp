// Camera bed registration (studio/static/camera-register.js).
#include <QBoxLayout>
#include <QDoubleValidator>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QSlider>
#include <QThreadPool>
#include <QUrl>
#include <algorithm>
#include <cmath>

#include "../../canvas.hpp"
#include "../../form.hpp"
#include "../core/words.hpp"
#include "panels.hpp"
#include "web_transfer.hpp"

namespace kerfkite {
namespace desktop {

using machine::camera::Point;

namespace {

QString words3(double value) { return text(machine::fixed(value, 3)); }
bool finite(const std::optional<Point> &p) { return p && std::isfinite((*p)[0]) && std::isfinite((*p)[1]); }

// Reads one picture from a camera's address through the TLS program beside this one, which follows no redirects and
// takes a bounded answer.
Json fetched(const std::string &program, const std::string &address) {
    Json request = Json::object();
    request["method"] = "GET";
    request["url"] = address;
    request["timeout_seconds"] = 10;
    request["limit"] = 8 * 1024 * 1024 + 1;
    try {
        return server::relay_fetch(program, request, 15);
    } catch (const std::exception &e) {
        return Json{{"error", std::string(e.what())}};
    }
}

}  // namespace

// The frozen picture with its markers; a press tells where, in shares of its width and height.
class PictureView : public QWidget {
public:
    PictureView() {
        QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setCursor(Qt::CrossCursor);
    }
    int heightForWidth(int width) const override { return picture.isNull() ? 60 : std::max(20, width * picture.height() / picture.width()); }
    QSize sizeHint() const override { return {240, heightForWidth(240)}; }

    QImage picture;
    std::vector<std::pair<Point, QString>> marks;
    int chosen = -1;
    std::function<void(Point)> pressed;

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        if (picture.isNull()) {
            painter.setPen(QPen(QColor("#8fa3ad"), 1, Qt::DashLine));
            painter.drawRect(rect().adjusted(0, 0, -1, -1));
            painter.drawText(rect(), Qt::AlignCenter, "No picture yet");
            return;
        }
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawImage(rect(), picture);
        QFont font = painter.font();
        font.setBold(true);
        painter.setFont(font);
        for (int i = 0; i < static_cast<int>(marks.size()); ++i) {
            const QPointF at(marks[static_cast<size_t>(i)].first[0] * width(), marks[static_cast<size_t>(i)].first[1] * height());
            painter.setPen(QPen(QColor(i == chosen ? "#e34d1c" : "#1552ae"), 2));
            painter.drawEllipse(at, 5, 5);
            painter.drawText(at + QPointF(7, -5), marks[static_cast<size_t>(i)].second);
        }
    }
    void mousePressEvent(QMouseEvent *event) override {
        if (picture.isNull() || event->button() != Qt::LeftButton) return;
        const auto share = [](double value, int size) { return std::max(0.0, std::min(1.0, value / std::max(1, size))); };
        pressed({share(event->position().x(), width()), share(event->position().y(), height())});
    }
};

CameraRegistration::CameraRegistration(Editor &editor, const Profiles &profiles) : editor_(editor), profiles_(profiles), source_(TraceSource::of(editor)) {
    auto *column = new QVBoxLayout(this);
    column->addWidget(hint("Pick a target on the frozen image and enter its measured XY on the work plane. Surround the artwork with the first four targets. For lens correction, add "
                           "five targets spread across the interior and near the sides."));
    column->addWidget(push("camera-file", "Image file…", &editor, [this] {
        const QString file = QFileDialog::getOpenFileName(this, "Camera image", QString(), "Pictures (*.png *.jpg *.jpeg *.webp *.bmp)");
        if (!file.isEmpty()) load_file(file);
    }));
    auto *web = new QHBoxLayout;
    column->addLayout(web);
    web->addWidget(address_ = new QLineEdit, 1);
    address_->setObjectName("camera-address");
    address_->setAccessibleName("Address of the camera's still picture");
    address_->setPlaceholderText("http://camera/snapshot.jpg");
    web->addWidget(fetch_ = push("camera-fetch", "Get picture", &editor, [this] { fetch(address_->text()); }));
    auto *form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    column->addLayout(form);
    form->addRow("Camera model", model_ = choice_field("camera-reg-model", {{"perspective", "Perspective · four targets"}, {"radial", "Perspective and radial lens · nine targets"}}));
    model_->setAccessibleName("Camera model");
    limit_ = number_field("camera-reg-limit", .01, 20, 1, 3, .1, "mm");
    limit_->setAccessibleName("Maximum target error");
    form->addRow(limit_label_ = new QLabel("Maximum target error"), limit_);
    column->addWidget(push("camera-reg-demo", "Try registration card", &editor, [this] { guarded([this] { teach(false); }); }));
    column->addWidget(push("camera-reg-lens-demo", "Try lens calibration card", &editor, [this] { guarded([this] { teach(true); }); }));
    auto *second = new QFormLayout;
    column->addLayout(second);
    second->addRow("Marker", marker_ = choice_field("camera-reg-marker", {}));
    marker_->setAccessibleName("Marker");
    column->addWidget(view_ = new PictureView);
    view_->setObjectName("camera-reg-image");
    view_->setAccessibleName("Frozen camera image with calibration markers");
    view_->pressed = [this](Point p) {
        marks_[static_cast<size_t>(marker())].image = p;
        show_fields();
        changed();
    };
    auto *grid = new QGridLayout;
    column->addLayout(grid);
    const auto field = [&](const char *name, const QString &label, int row, int at, bool work) {
        auto *box = new QLineEdit;
        box->setObjectName(name);
        box->setAccessibleName(label);
        auto *validator = new QDoubleValidator(box);
        validator->setLocale(QLocale::c());
        box->setValidator(validator);
        grid->addWidget(new QLabel(label), row, at);
        grid->addWidget(box, row + 1, at);
        connect(box, &QLineEdit::textEdited, this, [this, work] { typed(work); });
        return box;
    };
    px_ = field("camera-reg-px", "Image X · px", 0, 0, false);
    py_ = field("camera-reg-py", "Image Y · px", 0, 1, false);
    wx_ = field("camera-reg-wx", "Work X · mm", 2, 0, true);
    wy_ = field("camera-reg-wy", "Work Y · mm", 2, 1, true);
    column->addWidget(push("camera-reg-fit", "Solve registration", &editor, [this] { guarded([this] { solve(); }); }));
    column->addWidget(save_ = push("camera-reg-save", "Save for this profile", &editor, [this] { guarded([this] { save(); }); }));
    column->addWidget(push("camera-reg-recall", "Recall profile calibration", &editor, [this] { guarded([this] { recall(); }); }));
    column->addWidget(check_ = push("camera-reg-check", "Measure check error", &editor, [this] { guarded([this] { measure(); }); }));
    auto *third = new QFormLayout;
    third->setRowWrapPolicy(QFormLayout::WrapLongRows);
    column->addLayout(third);
    third->addRow("Bed overlay opacity", opacity_ = new QSlider(Qt::Horizontal));
    opacity_->setObjectName("camera-reg-opacity");
    opacity_->setAccessibleName("Bed overlay opacity");
    opacity_->setRange(0, 100);
    opacity_->setValue(45);
    column->addWidget(add_ = push("camera-reg-add", "Place previewed trace on bed", &editor, [this] { guarded([this] { place(); }); }));
    column->addWidget(info_ = hint("Choose a trace image, get a camera's picture or try the teaching card."));
    info_->setObjectName("camera-reg-info");

    editor.canvas().add_overlay([this](QPainter &painter, const Canvas &canvas) {
        if (overlay_.isNull()) return;
        painter.setOpacity(opacity_->value() / 100.0);
        painter.drawImage(QRectF(canvas.to_screen(0, area_[1]), canvas.to_screen(area_[0], 0)), overlay_);
    });
    connect(opacity_, &QSlider::valueChanged, this, [this] { editor_.canvas().update(); });
    connect(marker_, &QComboBox::currentIndexChanged, this, [this] { marker_changed(); });
    connect(model_, &QComboBox::activated, this, [this] {
        const int was = marker();
        reset_markers();
        marker_->setCurrentIndex(std::max(0, marker_->findData(was)));
        clear_fit();
        marker_changed();
        info_->setText("Camera model changed. Solve the measured targets again.");
    });
    connect(limit_, &QDoubleSpinBox::valueChanged, this, [this] {
        clear_fit();
        info_->setText("Solve again with the chosen maximum target error.");
    });
    connect(&source_, &TraceSource::picture_changed, this, [this] { reset(); });
    connect(&source_, &TraceSource::trace_changed, this, [this] { show_buttons(); });
    connect(&editor, &Editor::document_replaced, this, [this] { reset(); });
    connect(&editor, &Editor::changed, this, [this] {
        if (bed() != area_ || profiles_.current() != profile_) reset();
    });
    reset();
}

bool CameraRegistration::lens() const { return model_->currentData() == "radial"; }
int CameraRegistration::marker() const { return marker_->currentData().toInt(); }
Point CameraRegistration::bed() const { return {editor_.document().number("width"), editor_.document().number("height")}; }
QString CameraRegistration::key() const { return "camera-registration-" + text(profiles_.current().empty() ? "project" : profiles_.current()); }

void CameraRegistration::guarded(const std::function<void()> &run) {
    try {
        run();
    } catch (const std::exception &e) {
        info_->setText(e.what());
    }
}

// ---- the picture

void CameraRegistration::load_file(const QString &file) {
    guarded([&] {
        source_.load(QByteArray::fromStdString(read_file(file, 8 * 1024 * 1024)), QFileInfo(file).fileName());
        info_->setText("Picture loaded. Pick the targets on it.");
    });
}

void CameraRegistration::fetch(const QString &address) {
    guarded([&] {
        const QUrl url(address.trimmed(), QUrl::StrictMode);
        if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https"))
            throw ValueError("Enter the address of the camera's still picture, starting with http:// or https://");
        const std::string program = editor_.workstation().tls_program();
        if (program.empty()) throw ValueError("This installation has no kerfkite-pendant-tls, which reads web addresses. Save the camera's picture and choose Image file.");
        fetch_->setEnabled(false);
        info_->setText("Waiting for the camera…");
        // Off the window's thread, and off the machine's.
        QThreadPool::globalInstance()->start([panel = QPointer<CameraRegistration>(this), window = QPointer<Editor>(&editor_), program, asked = text(url.toString(QUrl::FullyEncoded))] {
            const Json answer = fetched(program, asked);
            if (!window) return;
            QMetaObject::invokeMethod(window, [panel, answer] {
                if (!panel) return;
                panel->fetch_->setEnabled(true);
                panel->guarded([&] {
                    const std::string error = string_of(answer, "error");
                    if (!error.empty()) throw ValueError("The camera did not answer: " + error);
                    if (number_of(answer, "status") != 200) throw ValueError("The camera answered with status " + machine::words(number_of(answer, "status")) + ", not a picture.");
                    panel->source_.load(QByteArray::fromBase64(QByteArray::fromStdString(string_of(answer, "body"))), "Camera capture");
                    panel->info_->setText("Picture taken and frozen. Pick the targets on it.");
                });
            });
        });
    });
}

// ---- the targets

void CameraRegistration::reset_markers() {
    const QSignalBlocker quiet(marker_);
    marker_->clear();
    for (const int i : lens() ? std::vector<int>{0, 1, 2, 3, 5, 6, 7, 8, 9, 4} : std::vector<int>{0, 1, 2, 3, 4})
        marker_->addItem(i == 4 ? QString("Independent check point") : QString::number(i < 4 ? i + 1 : i), i);
    limit_->setVisible(lens());
    limit_label_->setVisible(lens());
}

void CameraRegistration::reset() {
    area_ = bed();
    profile_ = profiles_.current();
    const double w = area_[0], h = area_[1];
    marks_ = {};
    const Point corners[] = {{0, h}, {w, h}, {w, 0}, {0, 0}, {w / 2, h / 2}};
    for (size_t i = 0; i < 5; ++i) marks_[i].work = corners[i];
    reset_markers();
    clear_fit();
    marker_changed();
}

void CameraRegistration::clear_fit() {
    active_.reset();
    overlay_ = QImage();
    editor_.canvas().update();
    show_buttons();
}

void CameraRegistration::show_buttons() {
    save_->setEnabled(active_.has_value());
    check_->setEnabled(active_.has_value());
    add_->setEnabled(active_.has_value() && source_.trace().is_array());
}

void CameraRegistration::marker_changed() {
    show_fields();
    const int chosen = marker();
    view_->picture = source_.picture();
    view_->marks.clear();
    view_->chosen = -1;
    for (int i = 0; i < static_cast<int>(marks_.size()); ++i) {
        const Mark &mark = marks_[static_cast<size_t>(i)];
        if (!finite(mark.image) || (!lens() && i > 4)) continue;
        if (i == chosen) view_->chosen = static_cast<int>(view_->marks.size());
        view_->marks.emplace_back(*mark.image, i == 4 ? QString::fromUtf8("\xe2\x9c\x93") : QString::number(i < 4 ? i + 1 : i));
    }
    view_->updateGeometry();
    view_->update();
}

void CameraRegistration::show_fields() {
    const Mark &mark = marks_[static_cast<size_t>(marker())];
    const QImage &picture = source_.picture();
    const auto show = [](QLineEdit *box, bool there, double value) {
        if (!box->hasFocus() || !there) box->setText(there && std::isfinite(value) ? text(machine::words(machine::rounded(value, 3))) : QString());
    };
    const bool image = mark.image && !picture.isNull();
    show(px_, image, image ? (*mark.image)[0] * picture.width() : 0);
    show(py_, image, image ? (*mark.image)[1] * picture.height() : 0);
    show(wx_, mark.work.has_value(), mark.work ? (*mark.work)[0] : 0);
    show(wy_, mark.work.has_value(), mark.work ? (*mark.work)[1] : 0);
}

void CameraRegistration::typed(bool work) {
    const auto value = [](const QLineEdit *box) {
        bool sound = false;
        const double number = QLocale::c().toDouble(box->text(), &sound);
        return sound ? number : std::nan("");
    };
    Mark &mark = marks_[static_cast<size_t>(marker())];
    const QImage &picture = source_.picture();
    if (work) mark.work = Point{value(wx_), value(wy_)};
    else if (!picture.isNull()) mark.image = Point{value(px_) / picture.width(), value(py_) / picture.height()};
    changed();
}

void CameraRegistration::changed() {
    if (marker() != 4) {
        clear_fit();
        info_->setText("Registration changed. Solve to update the bed overlay.");
    }
    marker_changed();
}

// ---- the calculation

void CameraRegistration::solve() {
    const QImage &picture = source_.picture();
    if (picture.isNull()) throw ValueError("Choose an image or get a camera's picture first.");
    clear_fit();
    std::vector<machine::camera::Pair> pairs;
    for (size_t i = 0; i < (lens() ? marks_.size() : 4); ++i) {
        if (i == 4) continue;
        const Point none{std::nan(""), std::nan("")};
        pairs.push_back({marks_[i].image.value_or(none), marks_[i].work.value_or(none)});
    }
    active_ = machine::camera::calibrate(pairs, area_, lens(), static_cast<double>(picture.width()) / picture.height(), limit_->value());
    render();
    show_buttons();
    info_->setText(lens() ? "Lens fit using nine measured targets. RMS error " + words3(active_->rms) + " mm · maximum " + words3(active_->worst) + " mm · k " +
                                text(machine::fixed(active_->k, 5)) + ". Measure an independent check point."
                          : QString("Registration solved. Check a separate measured point before placing artwork."));
}

// The picture as the bed sees it; outside the measured region it stays clear.
void CameraRegistration::render() {
    const QImage &picture = source_.picture();
    const double w = area_[0], h = area_[1], scale = std::min(1.0, 750 / std::max(w, h));
    QImage out(std::max(1, qRound(w * scale)), std::max(1, qRound(h * scale)), QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    for (int y = 0; y < out.height(); ++y)
        for (int x = 0; x < out.width(); ++x) {
            const Point work{(x + .5) * w / out.width(), h - (y + .5) * h / out.height()};
            if (!machine::camera::inside(work, active_->work)) continue;
            const Point at = machine::camera::to_image(*active_, work);
            if (at[0] < 0 || at[0] > 1 || at[1] < 0 || at[1] > 1) continue;
            out.setPixel(x, y, picture.pixel(std::min(picture.width() - 1, static_cast<int>(at[0] * picture.width())), std::min(picture.height() - 1, static_cast<int>(at[1] * picture.height()))) | 0xff000000);
        }
    overlay_ = out;
    editor_.canvas().update();
}

void CameraRegistration::save() {
    const QImage &picture = source_.picture();
    if (!active_ || picture.isNull()) throw ValueError("Solve the landmarks first.");
    const auto point = [](const std::optional<Point> &p) { return finite(p) ? Json(*p) : Json(); };
    Json pairs = Json::array();
    for (const Mark &mark : marks_) pairs.push_back(Json{{"image", point(mark.image)}, {"work", point(mark.work)}});
    editor_.store().write(key(), Json{{"version", 2},
                                      {"bed", Json(area_)},
                                      {"aspect", static_cast<double>(picture.width()) / picture.height()},
                                      {"model", text(model_->currentData().toString())},
                                      {"tolerance", limit_->value()},
                                      {"pairs", pairs}});
    info_->setText("Calibration saved on this computer for the selected machine profile.");
}

void CameraRegistration::recall() {
    const QImage &picture = source_.picture();
    if (picture.isNull()) throw ValueError("Load a frozen image from the calibrated camera first.");
    const Json record = editor_.store().read(key());
    if (number_of(record, "version") != 2) throw ValueError("No saved calibration for this profile.");
    if (record.at("bed") != Json(area_) || std::fabs(number_of(record, "aspect") / (static_cast<double>(picture.width()) / picture.height()) - 1) > .005)
        throw ValueError("Bed dimensions or image aspect ratio differ from calibration.");
    const std::string model = string_of(record, "model");
    const Json *pairs = machine::find(record, "pairs");
    if ((model != "perspective" && model != "radial") || !pairs || !pairs->is_array() || pairs->size() != marks_.size()) throw ValueError("Invalid saved camera calibration.");
    const auto point = [](const Json &pair, const char *name) -> std::optional<Point> {
        const Json *value = machine::find(pair, name);
        if (!value || !value->is_array() || value->size() != 2 || !value->at(0).is_number() || !value->at(1).is_number()) return std::nullopt;
        return Point{value->at(0).get<double>(), value->at(1).get<double>()};
    };
    model_->setCurrentIndex(model_->findData(text(model)));
    {
        const QSignalBlocker quiet(limit_);
        limit_->setValue(number_of(record, "tolerance", 1));
    }
    reset();
    for (size_t i = 0; i < marks_.size(); ++i) marks_[i] = {point(pairs->at(i), "image"), point(pairs->at(i), "work")};
    marker_changed();
    solve();
}

void CameraRegistration::measure() {
    const Mark &sample = marks_[4];
    if (!active_ || !finite(sample.image) || !finite(sample.work))
        throw ValueError("Select Independent check point and set its image and work coordinates inside the measured region.");
    const QImage &picture = source_.picture();
    for (size_t i = 0; i < marks_.size(); ++i) {
        const Mark &mark = marks_[i];
        if (i == 4 || (!lens() && i > 3) || !finite(mark.image) || !finite(mark.work)) continue;
        if (std::hypot(((*mark.image)[0] - (*sample.image)[0]) * picture.width(), ((*mark.image)[1] - (*sample.image)[1]) * picture.height()) < .5 ||
            std::hypot((*mark.work)[0] - (*sample.work)[0], (*mark.work)[1] - (*sample.work)[1]) < 1e-7)
            throw ValueError("Choose an independent check point different from the fitted targets.");
    }
    const Point p = machine::camera::to_work(*active_, *sample.image);
    if (!machine::camera::inside(*sample.work, active_->work) || !machine::camera::inside(p, active_->work)) throw ValueError("Select an independent point inside the measured region.");
    const double error = std::hypot(p[0] - (*sample.work)[0], p[1] - (*sample.work)[1]);
    info_->setText("Independent check error " + words3(error) + " mm. Predicted work XY " + words3(p[0]) + ", " + words3(p[1]) + " mm." +
                   (!active_->lens                  ? ""
                    : error > active_->tolerance ? " Exceeds the chosen tolerance. Remeasure before using this calibration."
                                                 : " Within the chosen tolerance."));
}

void CameraRegistration::place() {
    const QImage &picture = source_.picture();
    if (picture.isNull() || !source_.trace().is_array() || !active_) throw ValueError("Solve the registration and preview the trace.");
    std::vector<machine::camera::Path> paths;
    for (const Json &path : source_.trace()) {
        paths.emplace_back();
        for (const Json &p : path) paths.back().push_back({p.at(0).get<double>(), p.at(1).get<double>()});
    }
    const std::vector<machine::camera::Path> placed = machine::camera::place(paths, {static_cast<double>(picture.width()), static_cast<double>(picture.height())}, *active_, area_);
    Json object = Json::object();
    object["name"] = "Registered trace · " + text(source_.name());
    object["paths"] = Json::array();
    for (const machine::camera::Path &path : placed) object["paths"].push_back(Json(path));
    size_t index = 0;

    if (!editor_.act([&] { index = editor_.document().add_object(std::move(object)); })) return;
    editor_.select({index});
    info_->setText(QString::number(placed.size()) + " registered contours or strokes added in work coordinates.");
}

// ---- the teaching cards

void CameraRegistration::teach(bool with_lens) {
    QImage card(240, 160, QImage::Format_RGB32);
    card.fill(Qt::white);
    const double k = -.32, aspect = 1.5, w = area_[0], h = area_[1];
    std::array<Mark, 10> marks = marks_;
    const auto target = [&](double x, double y) {
        QPainter painter(&card);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(QRectF(x - 2, y - 2, 4, 4), QColor("#49e6cb"));
    };
    if (!with_lens) {
        QPainter(&card).fillRect(100, 66, 40, 28, Qt::black);
        const Point corners[] = {{30, 12}, {223, 23}, {207, 149}, {15, 132}};
        const Point work[] = {{0, h}, {w, h}, {w, 0}, {0, 0}};
        marks = {};
        marks[4].work = Point{w / 2, h / 2};
        for (size_t i = 0; i < 4; ++i) {
            target(corners[i][0], corners[i][1]);
            marks[i] = {Point{corners[i][0] / 240, corners[i][1] / 160}, work[i]};
        }
    } else {
        for (int y = 0; y < 160; ++y)
            for (int x = 0; x < 240; ++x) {
                const Point at = machine::camera::radial({(x + .5) / 240, (y + .5) / 160}, k, aspect);
                if (at[0] > .32 && at[0] < .62 && at[1] > .34 && at[1] < .58) card.setPixel(x, y, qRgb(0, 0, 0));
            }
        const Point locations[] = {{.15, .15}, {.85, .15}, {.85, .85}, {.15, .85}, {.65, .62}, {.50, .20}, {.79, .53}, {.47, .76}, {.21, .52}, {.67, .39}};
        for (size_t i = 0; i < 10; ++i) {
            const Point at = machine::camera::radial(locations[i], k, aspect, true);
            target(at[0] * 240, at[1] * 160);
            marks[i] = {at, Point{std::max(0.0, std::min(w, (locations[i][0] - .15) / .70 * w)), std::max(0.0, std::min(h, (.85 - locations[i][1]) / .70 * h))}};
        }
        const QSignalBlocker quiet(limit_);
        limit_->setValue(1);
    }
    model_->setCurrentIndex(with_lens ? 1 : 0);
    source_.set_picture(card, "Registration teaching card");  // and with it reset()
    marks_ = marks;
    marker_changed();
    solve();
    if (!with_lens)
        info_->setText("Teaching card solved from four turquoise targets. Preview its dark rectangle in Image and camera line tracing, then place the trace on the bed.");
}

}  // namespace desktop
}  // namespace kerfkite
