// A camera of this computer, for a picture to trace or to register: Qt Multimedia where the program is built with it.
// The frames stay in this process.
#ifndef KERFKITE_DESKTOP_ARTWORK_CAMERA_HPP
#define KERFKITE_DESKTOP_ARTWORK_CAMERA_HPP

#include <QImage>
#include <QObject>
#include <vector>

namespace kerfkite {
namespace desktop {
namespace artwork {

class CameraFeed : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    struct Name {
        QByteArray id;
        QString name;
    };
    virtual std::vector<Name> cameras() = 0;
    // The camera of that id, or with none the usual one. Asks the system's permission where it wants one. frame() follows,
    // or failed().
    virtual void open(const QByteArray &id) = 0;
    virtual void close() = 0;  // lets go of the camera; also when open() still waits for the permission

signals:
    void frame(const QImage &picture);
    void failed(const QString &why);
};

CameraFeed *system_camera(QObject *parent);  // null in a build without Qt Multimedia. It opens nothing by itself.

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
