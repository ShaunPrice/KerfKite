// The frozen picture that tracing and camera registration both work on, and its last trace. Image tracing (the
// artwork part) and camera registration share it: either may load the picture, tracing sets the trace.
#ifndef KERFKITE_DESKTOP_TRACE_SOURCE_HPP
#define KERFKITE_DESKTOP_TRACE_SOURCE_HPP

#include <QImage>
#include <QObject>

#include "../../editor.hpp"

namespace kerfkite {
namespace desktop {

class TraceSource : public QObject {
    Q_OBJECT
public:
    static TraceSource &of(Editor &editor);

    static constexpr int kMaxSide = 384;
    // Taken in on white and reduced to at most kMaxSide pixels a side; the trace of the picture before it goes.
    void set_picture(const QImage &picture, const QString &name);
    // Throws in the operator's words: PNG, JPEG, WebP or BMP, at most 8 MB and 40 megapixels.
    void load(const QByteArray &bytes, const QString &name);
    // Paths in pixels of the picture, from its top left; null: none.
    void set_trace(const Json &paths);

    const QImage &picture() const { return picture_; }
    const QString &name() const { return name_; }
    const Json &trace() const { return trace_; }

signals:
    void picture_changed();
    void trace_changed();

private:
    using QObject::QObject;
    QImage picture_;
    QString name_ = "Camera";
    Json trace_;
};

}  // namespace desktop
}  // namespace kerfkite

#endif
