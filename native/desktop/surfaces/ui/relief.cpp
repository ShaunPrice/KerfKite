#include "../core/relief.hpp"

#include <QAbstractItemView>
#include <QBoxLayout>
#include <QBuffer>
#include <QColorSpace>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <memory>

#include "../relief_source.hpp"
#include "panel.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

// The image over white, stretched to a square map: RGB bytes, the top row first.
std::string pixels_of(const std::string &file, int side) {
    QByteArray bytes = QByteArray::fromRawData(file.data(), static_cast<qsizetype>(file.size()));
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);  // a photograph the way up it was taken
    QImage image = reader.read();
    if (image.isNull()) refuse("The image could not be read: " + text(reader.errorString()));
    if (image.colorSpace().isValid() && image.colorSpace() != QColorSpace(QColorSpace::SRgb)) image.convertToColorSpace(QColorSpace(QColorSpace::SRgb));
    image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    if (image.size() != QSize(side, side)) image = image.scaled(side, side, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QImage map(side, side, QImage::Format_RGB32);
    map.fill(Qt::white);
    QPainter(&map).drawImage(0, 0, image);
    std::string out;
    out.reserve(static_cast<size_t>(side) * static_cast<size_t>(side) * 3);
    for (int y = 0; y < side; ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(map.constScanLine(y));
        for (int x = 0; x < side; ++x)
            for (const int value : {qRed(row[x]), qGreen(row[x]), qBlue(row[x])}) out += static_cast<char>(value);
    }
    return out;
}

class Relief : public QWidget {
public:
    explicit Relief(Editor &editor) : editor_(editor) {
        setObjectName("reliefPanel");
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 0, 0, 0);
        column->addWidget(push("reliefFile", "Choose an image or STL…", &editor, [this] {
            const QString chosen = QFileDialog::getOpenFileName(this, "Relief source", QString(), "Images and STL models (*.png *.jpg *.jpeg *.stl)");
            if (!chosen.isEmpty()) use(chosen);
        }));
        column->addWidget(name_ = hint("No image or STL chosen"));
        name_->setObjectName("reliefName");
        auto *fields = new Fields;
        column->addLayout(fields);
        fields->add("X", x_ = number_field("reliefX", 0, 2000, 20, 2, 1, "mm"));
        fields->add("Y", y_ = number_field("reliefY", 0, 2000, 20, 2, 1, "mm"));
        fields->add("Width", width_ = number_field("reliefWidth", .1, 2000, 60, 2, 1, "mm"));
        fields->add("Height", height_ = number_field("reliefHeight", .1, 2000, 30, 2, 1, "mm"));
        fields->add("Maximum depth", depth_ = number_field("reliefDepth", .01, 50, 3, 2, .5, "mm"));
        fields->add("Cutter shape", shape_ = choice_field("reliefTool", {{"ball", "Ball nose"}, {"flat", "Flat end"}}));
        fields->add("Stock allowance", allowance_ = number_field("reliefAllowance", 0, 50, 0, 2, .1, "mm"));
        fields->add("Map resolution", resolution_ = number_field("reliefResolution", 16, kImageMap, 64, 0, 16));
        column->addWidget(push("reliefPlace", "Place over the selected object", &editor, [this] {
            const int index = editor_.selected();
            if (index < 0) return editor_.say("Select an object", true);
            const Box box = editor_.document().bounds(static_cast<size_t>(index));
            place({box[0], box[1], box[2] - box[0], box[3] - box[1]});
        }));
        column->addWidget(cutter_ = hint(QString()));
        cutter_->setObjectName("reliefCutter");
        make_ = push("makeRelief", "Generate relief contours", &editor, [this] { make(); });
        column->addWidget(make_);
        column->addWidget(status_ = status_line("reliefStatus"));
        column->addWidget(hint(
            "White is stock top; black is maximum depth. Image maps go up to 1024 points a side, STL maps up to 128. Large maps need a wider stepover to stay "
            "within 100,000 path "
            "points. Nonzero allowance creates a roughing surface. Clear cutter overhang at map edges. STL is viewed from +Z; undercuts cannot be machined."));
        connect(&editor, &Editor::changed, this, [this] { show(); });
        connect(&editor, &Editor::document_replaced, this, [this] { ++document_; });
        show();
    }

    void use(const QString &file) {
        source_ = {};
        source_.name = QFileInfo(file).fileName();
        file_ = file;
        chosen();
    }
    void use(ReliefSource source) {
        source_ = std::move(source);
        file_.clear();
        chosen();
        place({source_.place[0], source_.place[1], source_.place[2], source_.place[3]});
        depth_->setValue(source_.place[4]);
        editor_.show_section("3D relief · image / STL");
        editor_.say("Part loaded at its model dimensions. Review cutter, stepover and depth, then generate the relief.");
    }
    void place(const Box &box) {
        x_->setValue(box[0]);
        y_->setValue(box[1]);
        width_->setValue(box[2]);
        height_->setValue(box[3]);
    }
    std::string file_name() const { return text(source_.name); }

    // Asks the core for passes over the chosen surface. `more` makes its own request of the relief's; done hears the
    // answer and the request, unless the source or the project is another by then.
    void ask(const char *path, QPushButton *button, const QString &saying, const std::function<Json(Json)> &more,
             const std::function<void(const Json &, const Json &)> &done) {
        const unsigned chosen = chosen_, document = document_;
        if (source_.name.isEmpty()) return editor_.say("Choose a grayscale image or STL", true);
        ReliefRequest request;
        request.x = x_->value(), request.y = y_->value(), request.width = width_->value(), request.height = height_->value();
        request.depth = depth_->value(), request.allowance = allowance_->value();
        request.shape = text(shape_->currentData().toString());
        request.resolution = static_cast<int>(resolution_->value());
        const bool stl = source_.name.endsWith(".stl", Qt::CaseInsensitive);
        std::string bytes;
        try {
            if (source_.check) source_.check();
            check_relief(request, stl);
            bytes = file_.isEmpty() ? source_.stl : read_file(file_, static_cast<qint64>(kReliefFile));
        } catch (const std::exception &e) {
            return editor_.say(e.what(), true);
        }
        button->setEnabled(false);
        editor_.say(saying);
        auto made = std::make_shared<Json>();
        editor_.workstation().work(
            [request, stl, more, path, made, settings = editor_.document().settings(), bytes = std::move(bytes)](const Workstation::Route &route) {
                *made = more(relief_request(request, settings, stl, stl ? bytes : pixels_of(bytes, request.resolution)));
                return route(path, *made);
            },
            [this, button, chosen, document, done, made](const Json &answer) {
                button->setEnabled(true);
                if (answer.contains("error")) editor_.say(text(string_of(answer, "error")), true);
                else if (chosen != chosen_ || document != document_) editor_.say("The relief source changed. Generate the new selection.", true);
                else done(answer, *made);
            });
    }

private:
    void chosen() {
        ++chosen_;
        name_->setText(source_.name);
    }
    void make() {
        ask(
            "/api/relief", make_, "Calculating cutter contact…", [](Json request) { return request; },
            [this](const Json &answer, const Json &request) {
                try {
                    if (source_.check) source_.check();
                    apply(editor_, add_relief(drawing_of(editor_), file_name(), answer, source_.link ? source_.link(request, answer) : Json()), status_);
                } catch (const std::exception &e) {
                    editor_.say(e.what(), true);
                }
            });
    }
    void show() {
        const Document &d = editor_.document();
        cutter_->setText(QString("Uses the CAM cutter, %1 mm, and stepover, %2 mm. Work area %3 × %4 mm.")
                             .arg(text(plain(d.number("tool_diameter"))), text(plain(d.number("stepover"))), text(plain(d.number("width"))),
                                  text(plain(d.number("height")))));
    }

    Editor &editor_;
    ReliefSource source_;
    QString file_;
    unsigned chosen_ = 0, document_ = 0;
    QDoubleSpinBox *x_, *y_, *width_, *height_, *depth_, *allowance_, *resolution_;
    QComboBox *shape_;
    QLabel *name_, *cutter_, *status_;
    QPushButton *make_;
};

class Roughing : public QWidget {
public:
    Roughing(Editor &editor, Relief &relief) : editor_(editor), relief_(relief) {
        auto *column = new QVBoxLayout(this);
        column->setContentsMargins(4, 0, 0, 0);
        column->addWidget(
            hint("A deep relief is roughed out before it is finished: a flat cutter takes the stock down one level at a time and leaves an allowance, and the "
                 "finishing cutter then takes a "
                 "light, even cut. Choose the same file and placement as the relief, then add the roughing passes. They are placed ahead of the finishing "
                 "relief in the cutting order."));
        auto *fields = new Fields;
        column->addLayout(fields);
        fields->add("Roughing strategy",
                    strategy_ = choice_field("roughStrategy", {{"raster", "Level passes along the rasters · follows the surface closely"},
                                                               {"adaptive", "Adaptive clearing · keeps the width of cut even"}}),
                    true);
        strategy_->view()->setMinimumWidth(strategy_->view()->sizeHintForColumn(0) + 30);  // the choices in full, wider than the panel
        fields->add("Roughing cutter diameter", tool_ = number_field("roughTool", .1, 50, 6.35, 3, .5, "mm"));
        fields->add("Step down for each level", step_ = number_field("roughStep", .05, 100, 2, 2, .25, "mm"));
        fields->add("Allowance left for finishing", allowance_ = number_field("roughAllowance", 0, 10, .5, 2, .05, "mm"));
        stepover_label_ = fields->add("Stepover", stepover_ = number_field("roughStepover", .1, 50, 2.5, 2, .1, "mm"));
        stepover_label_->setObjectName("roughStepoverLabel");
        connect(strategy_, &QComboBox::currentIndexChanged, this, [this] {
            stepover_label_->setText(strategy_->currentData() == "adaptive" ? "Width of cut to keep" : "Stepover");
            stepover_->setAccessibleName(stepover_label_->text());
        });
        make_ = push("makeRoughing", "Add roughing passes", &editor, [this] { make(); });
        column->addWidget(make_);
        column->addWidget(status_ = status_line("roughingStatus"));
    }

private:
    void make() {
        const RoughingRequest ask{strategy_->currentData() == "adaptive", tool_->value(), step_->value(), allowance_->value(), stepover_->value()};
        relief_.ask(
            "/api/relief-roughing", make_, "Calculating roughing passes…", [ask](Json request) { return roughing_request(std::move(request), ask); },
            [this, ask](const Json &answer, const Json &) {
                try {
                    apply(editor_, add_roughing(drawing_of(editor_), relief_.file_name(), answer, ask), status_);
                } catch (const std::exception &e) {
                    editor_.say(e.what(), true);
                }
            });
    }

    Editor &editor_;
    Relief &relief_;
    QComboBox *strategy_;
    QDoubleSpinBox *tool_, *step_, *allowance_, *stepover_;
    QLabel *stepover_label_, *status_;
    QPushButton *make_;
};

}  // namespace

QWidget *relief_panel(Editor &editor) { return new Relief(editor); }
QWidget *roughing_panel(Editor &editor, QWidget *relief) { return new Roughing(editor, static_cast<Relief &>(*relief)); }

}  // namespace surfaces

namespace {
surfaces::Relief *panel_of(Editor &editor) { return static_cast<surfaces::Relief *>(editor.window()->findChild<QWidget *>("reliefPanel")); }
}  // namespace

void use_relief_source(Editor &editor, ReliefSource source) {
    if (auto *panel = panel_of(editor)) panel->use(std::move(source));
}
void use_relief_file(Editor &editor, const QString &file) {
    if (auto *panel = panel_of(editor)) panel->use(file);
}

}  // namespace desktop
}  // namespace kerfkite
