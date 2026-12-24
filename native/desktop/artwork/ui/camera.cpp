#include "camera.hpp"

#if !defined(KERFKITE_MULTIMEDIA) && defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
#include <QCoreApplication>
#include <QLibrary>
#endif

#ifdef KERFKITE_MULTIMEDIA
#include <QCamera>
#include <QCameraDevice>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QVideoFrame>
#include <QVideoSink>
#include <cstdlib>
#include <memory>
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
#if QT_CONFIG(permissions)
#define KERFKITE_ASKS_PERMISSION
#include <QPermissions>
#endif
#endif
#endif

namespace kerfkite {
namespace desktop {
namespace artwork {

#ifdef KERFKITE_MULTIMEDIA

namespace {

class QtCamera : public CameraFeed {
public:
    using CameraFeed::CameraFeed;
    ~QtCamera() override { close(); }

    std::vector<Name> cameras() override {
        std::vector<Name> out;
        for (const QCameraDevice &each : QMediaDevices::videoInputs()) out.push_back({each.id(), each.description()});
        return out;
    }

    void open(const QByteArray &id) override {
        close();
#ifdef KERFKITE_ASKS_PERMISSION
        const unsigned asked = asked_;
        const QCameraPermission camera;
        const Qt::PermissionStatus now = qApp->checkPermission(camera);
        if (now == Qt::PermissionStatus::Undetermined)
            return qApp->requestPermission(camera, this, [this, id, asked](const QPermission &answer) {
                if (asked != asked_) return;  // stopped meanwhile
                if (answer.status() == Qt::PermissionStatus::Granted) begin(id);
                else emit failed(kRefused);
            });
        if (now == Qt::PermissionStatus::Denied) return emit failed(kRefused);
#endif
        begin(id);
    }

    void close() override {
        ++asked_;
        if (!open_) return;
        open_->camera.disconnect(this);
        open_->sink.disconnect(this);
        open_->camera.stop();
        open_.release()->deleteLater();  // this may be called from one of its own signals
    }

private:
    struct Open : QObject {
        explicit Open(const QCameraDevice &device) : camera(device) {
            session.setCamera(&camera);
            session.setVideoSink(&sink);
        }
        QCamera camera;
        QVideoSink sink;
        QMediaCaptureSession session;
    };

    void begin(const QByteArray &id) {
        QCameraDevice device = id.isEmpty() ? QMediaDevices::defaultVideoInput() : QCameraDevice();
        for (const QCameraDevice &each : QMediaDevices::videoInputs())
            if (!id.isEmpty() && each.id() == id) device = each;
        if (device.isNull()) return emit failed(id.isEmpty() ? "No camera was found." : "That camera is no longer connected.");
        open_ = std::make_unique<Open>(device);
        // The picture is traced at 384 pixels a side: 1280 by 720, or what comes closest, is plenty.
        QCameraFormat best;
        const auto away = [](const QCameraFormat &format) { return std::abs(format.resolution().width() - 1280) + std::abs(format.resolution().height() - 720); };
        for (const QCameraFormat &each : device.videoFormats())
            if (best.isNull() || away(each) < away(best) || (away(each) == away(best) && best.maxFrameRate() < 15 && each.maxFrameRate() > best.maxFrameRate())) best = each;
        if (!best.isNull()) open_->camera.setCameraFormat(best);
        connect(&open_->camera, &QCamera::errorOccurred, this, [this](QCamera::Error error, const QString &why) {
            if (error != QCamera::NoError) emit failed(why.isEmpty() ? QString("The camera stopped.") : why);
        });
        shown_.invalidate();
        connect(&open_->sink, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame &frame) {
            if (shown_.isValid() && shown_.elapsed() < 60) return;  // enough to aim by
            const QImage picture = frame.toImage();
            if (picture.isNull()) return;
            shown_.start();
            emit this->frame(picture);
        });
        open_->camera.start();
    }

    [[maybe_unused]] static constexpr const char *kRefused = "The system does not let KerfKite use the camera. Allow it in the system's privacy settings.";
    std::unique_ptr<Open> open_;
    unsigned asked_ = 0;
    QElapsedTimer shown_;
};

}  // namespace

#ifdef KERFKITE_CAMERA_MODULE
extern "C" Q_DECL_EXPORT CameraFeed *kerfkite_camera(QObject *parent) { return new QtCamera(parent); }
#else
CameraFeed *system_camera(QObject *parent) { return new QtCamera(parent); }
#endif

#elif defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)

CameraFeed *system_camera(QObject *parent) {
    // Null as well where this system has no Qt Multimedia, or not the sound and video libraries it asks for.
    static const auto make = reinterpret_cast<CameraFeed *(*)(QObject *)>(QLibrary::resolve(QCoreApplication::applicationDirPath() + "/kerfkite-camera.so", "kerfkite_camera"));
    return make ? make(parent) : nullptr;
}

#else

CameraFeed *system_camera(QObject *) { return nullptr; }

#endif

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
