#include "parts.hpp"

#include <QAbstractSpinBox>
#include <QComboBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QImageReader>
#include <QLineEdit>
#include <QPainter>
#include <QUuid>
#include <cmath>
#include <cstring>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

namespace {

template <class Field> Field *field(Editor &editor, const char *name) { return editor.window()->findChild<Field *>(name); }

}  // namespace

double field_number(Editor &editor, const char *name, double fallback) {
    if (const auto *box = field<QAbstractSpinBox>(editor, name)) return box->property("value").toDouble();
    if (const auto *line = field<QLineEdit>(editor, name)) return number_in(Json(text(line->text())));
    const QVariant kept = editor.property(name);
    return kept.isValid() ? kept.toDouble() : fallback;
}

QString field_choice(Editor &editor, const char *name, const QString &fallback) {
    const auto *box = field<QComboBox>(editor, name);
    return box && box->currentIndex() >= 0 ? box->currentData().toString() : fallback;
}

Frame frame(Editor &editor) {
    const Frame out{field_number(editor, "shapeX", 20), field_number(editor, "shapeY", 20), field_number(editor, "shapeW", 60), field_number(editor, "shapeH", 30)};
    if (!std::isfinite(out.x) || !std::isfinite(out.y) || !(out.width > 0) || !(out.height > 0) || !std::isfinite(out.width) || !std::isfinite(out.height))
        throw ValueError("Enter a positive shape width and height");
    return out;
}

void move_frame(Editor &editor, double x, double y) {
    for (const auto &[name, value] : {std::pair{"shapeX", x}, {"shapeY", y}}) {
        if (auto *box = field<QAbstractSpinBox>(editor, name)) box->setProperty("value", value);
        else if (auto *line = field<QLineEdit>(editor, name)) line->setText(QString::number(value));
        else editor.setProperty(name, value);
    }
}

std::string active_layer(Editor &editor) {
    const std::string id = text(editor.property("active_layer").toString());
    for (const Json &row : editor.document().layers())
        if (row.at("id") == Json(id)) return id;
    return "default";
}

void add_objects(Editor &editor, std::vector<Json> objects, bool laser) {
    const std::string layer = active_layer(editor);
    editor.document().edit([&](Document::Parts &parts) {
        if (laser) {
            parts.settings["mode"] = "laser";
            parts.settings["operation"] = "line";
        }
        for (Json &object : objects) {
            if (!object.contains("designLayerId")) object["designLayerId"] = layer;
            parts.objects.push_back(std::move(object));
        }
    });
    editor.select({editor.document().objects().size() - 1});
}

void check_in_bed(Editor &editor, const Outlines &paths) {
    const Box box = extent(paths);
    if (box[0] < 0 || box[1] < 0 || box[2] > editor.document().number("width") || box[3] > editor.document().number("height"))
        throw ValueError("Shape exceeds the work area; reduce its size or change X/Y");
}

void check_room(Editor &editor, const std::vector<Json> &objects, const char *refusal) {
    size_t paths = 0, points = 0;
    const auto count = [&](const Json &object) {
        paths += object.at("paths").size();
        for (const Json &path : object.at("paths")) points += path.size();
    };
    for (const Json &object : editor.document().objects()) count(object);
    for (const Json &object : objects) count(object);
    if (paths > 3000 || points > 100000) throw ValueError(refusal);
}

std::string new_id() { return text("custom-" + QUuid::createUuid().toString(QUuid::WithoutBraces)); }

QString ask_open(Editor &editor, const QString &title, const QString &filter) { return QFileDialog::getOpenFileName(editor.window(), title, QString(), filter); }
QString ask_save(Editor &editor, const QString &title, const QString &name, const QString &filter) {
    return QFileDialog::getSaveFileName(editor.window(), title, name, filter);
}

Pixels pixels_of(const QImage &image) {
    const QImage plain = image.convertToFormat(QImage::Format_RGBA8888);
    Pixels out{plain.width(), plain.height(), {}};
    const size_t row = static_cast<size_t>(out.width) * 4;
    out.rgba.resize(row * static_cast<size_t>(out.height));
    for (int y = 0; y < out.height; ++y) std::memcpy(&out.rgba[row * static_cast<size_t>(y)], plain.constScanLine(y), row);
    return out;
}

QImage image_of(const Pixels &pixels) {
    return QImage(pixels.rgba.data(), pixels.width, pixels.height, pixels.width * 4, QImage::Format_RGBA8888).copy();
}

QImage read_image(const QString &file) {
    if (QFileInfo(file).size() > 8000000) throw ValueError("Choose an image up to 8 MB");
    QImageReader reader(file);
    reader.setAutoTransform(true);
    reader.setDecideFormatFromContent(true);
    const QSize size = reader.size();
    if (size.isValid() && static_cast<double>(size.width()) * size.height() > 40000000) throw ValueError("Image dimensions exceed the 40 megapixel limit");
    const QImage image = reader.read();
    if (image.isNull())
        throw ValueError(reader.error() == QImageReader::UnsupportedFormatError ? "KerfKite cannot read this kind of image here. Choose a PNG, JPEG or BMP image."
                                                                                : "The image could not be read: " + text(reader.errorString()));
    if (static_cast<double>(image.width()) * image.height() > 40000000) throw ValueError("Image dimensions exceed the 40 megapixel limit");
    return image;
}

QPainterPath drawn(const Outlines &paths) {
    QPainterPath out;
    for (const Outline &path : paths)
        for (size_t i = 0; i < path.size(); ++i) {
            const QPointF at(path[i][0], path[i][1]);
            if (i) out.lineTo(at);
            else out.moveTo(at);
        }
    return out;
}

Proof::Proof(const char *name, const QString &about, int height, QWidget *parent) : QWidget(parent), height_(height) {
    setObjectName(name);
    setAccessibleName(about);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void Proof::show_image(QImage image) {
    image_ = std::move(image);
    path_ = QPainterPath();
    update();
}

void Proof::show_outline(QPainterPath path, const QRectF &view, bool filled) {
    image_ = QImage();
    path_ = std::move(path);
    view_ = view;
    filled_ = filled;
    update();
}

void Proof::show_over(QPainterPath path) {
    path_ = std::move(path);
    filled_ = false;
    update();
}

void Proof::clear() { show_image(QImage()); }

void Proof::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.fillRect(rect(), Qt::white);
    painter.setPen(QColor("#c5d1d7"));
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
    const QRectF view = image_.isNull() ? view_ : QRectF(image_.rect());
    if (empty() || !(view.width() > 0) || !(view.height() > 0)) return;
    const double scale = std::min((width() - 8) / view.width(), (height() - 8) / view.height());
    painter.translate(width() / 2.0, height() / 2.0);
    painter.scale(scale, scale);
    painter.translate(-view.center());
    if (!image_.isNull()) {
        painter.setRenderHint(QPainter::SmoothPixmapTransform, scale < 1);
        painter.drawImage(QPointF(0, 0), image_);
    }
    painter.setRenderHint(QPainter::Antialiasing, !filled_);
    if (filled_) return painter.fillPath(path_, QColor("#14252a"));
    QPen pen(QColor(image_.isNull() ? "#173842" : "#176a9a"), 1.2);
    pen.setCosmetic(true);
    painter.strokePath(path_, pen);
}

bool Panel::event(QEvent *event) {
    const bool done = QWidget::event(event);
    if (layout() && (event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest || event->type() == QEvent::Show)) {
        const int needed = layout()->hasHeightForWidth() ? layout()->totalHeightForWidth(width()) : layout()->totalMinimumSize().height();
        if (needed != minimumHeight()) setMinimumHeight(needed);
    }
    return done;
}

Fields::Fields(QWidget *parent) : QWidget(parent), form_(new QFormLayout(this)) {
    form_->setContentsMargins(0, 0, 0, 0);
    form_->setRowWrapPolicy(QFormLayout::WrapLongRows);
}

void Fields::add(const QString &label, QWidget *field) {
    field->setAccessibleName(label);
    form_->addRow(label, field);
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
