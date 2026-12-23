#include "trace_source.hpp"

#include <QBuffer>
#include <QImageReader>
#include <QPainter>
#include <algorithm>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

TraceSource &TraceSource::of(Editor &editor) {
    auto *found = editor.findChild<TraceSource *>();
    return found ? *found : *new TraceSource(&editor);
}

void TraceSource::set_picture(const QImage &picture, const QString &name) {
    const qint64 pixels = static_cast<qint64>(picture.width()) * picture.height();
    if (pixels < 1 || pixels > 40000000) throw ValueError("Image dimensions exceed the 40 megapixel limit");
    const double scale = std::min(1.0, kMaxSide / static_cast<double>(std::max(picture.width(), picture.height())));
    const QSize size(std::max(1, qRound(picture.width() * scale)), std::max(1, qRound(picture.height() * scale)));
    QImage made(size, QImage::Format_RGB32);
    made.fill(Qt::white);
    QPainter painter(&made);
    painter.drawImage(QPoint(), size == picture.size() ? picture : picture.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    painter.end();
    picture_ = made;
    name_ = name;
    trace_ = Json();
    emit picture_changed();
    emit trace_changed();
}

void TraceSource::load(const QByteArray &bytes, const QString &name) {
    if (bytes.size() > 8 * 1024 * 1024) throw ValueError("Image exceeds 8 MB");
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QByteArray format = reader.format();
    if (format != "png" && format != "jpeg" && format != "jpg" && format != "webp" && format != "bmp") throw ValueError("Choose a PNG, JPEG, WebP or BMP image");
    const QSize size = reader.size();
    if (size.isValid() && static_cast<qint64>(size.width()) * size.height() > 40000000) throw ValueError("Image dimensions exceed the 40 megapixel limit");
    const QImage picture = reader.read();
    if (picture.isNull()) throw ValueError("The picture could not be read: " + text(reader.errorString()));
    set_picture(picture, name);
}

void TraceSource::set_trace(const Json &paths) {
    trace_ = paths;
    emit trace_changed();
}

}  // namespace desktop
}  // namespace kerfkite
