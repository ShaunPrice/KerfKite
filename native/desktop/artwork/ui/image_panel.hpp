// The Images tab: laser image engraving with its material test, and tracing.
#ifndef KERFKITE_DESKTOP_ARTWORK_IMAGE_PANEL_HPP
#define KERFKITE_DESKTOP_ARTWORK_IMAGE_PANEL_HPP

#include <QWidget>
#include <map>

#include "camera.hpp"
#include "parts.hpp"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QTimer;

namespace kerfkite {
namespace desktop {
namespace artwork {

class RasterPanel : public QWidget {
    Q_OBJECT
public:
    explicit RasterPanel(Editor &editor);
    void load(const QString &file);  // throws ValueError
    void show_image(const QImage &image, const QString &name);
    void sample_wedge();
    void sample_dome();
    void add();
    void recall();
    void refresh();

private:
    QDoubleSpinBox *number(Fields &fields, const char *name, const QString &label, double value, double low, double high, int decimals, double step, const char *unit = "");
    Json options() const;
    PowerMap prepared(Json &options);

    Editor &editor_;
    Pixels image_, sampled_;
    std::array<double, 4> sampled_part_{};
    QString name_;
    std::map<std::string, QDoubleSpinBox *> numbers_;
    QComboBox *style_, *mask_;
    QCheckBox *invert_;
    QWidget *slices_;
    QLabel *file_, *status_;
    Proof *proof_;
    QTimer *soon_;
};

class MaterialPanel : public QWidget {
    Q_OBJECT
public:
    explicit MaterialPanel(Editor &editor);
    void insert();

private:
    Editor &editor_;
    std::map<std::string, QDoubleSpinBox *> numbers_;
    QComboBox *pattern_;
};

// Its picture and trace are also what the camera registration of the bed places: found by its name, cameraTracePanel.
class TracePanel : public QWidget {
    Q_OBJECT
public:
    explicit TracePanel(Editor &editor);
    void load(const QString &file);  // throws ValueError
    void show_image(const QImage &image, const QString &name);
    void preview();
    void add();
    const Pixels &source() const { return source_; }  // width 0: none
    const Outlines &traced() const { return traced_; }  // in the picture's pixels, Y down; empty: none
    bool centrelines_traced() const { return centre_; }
    std::array<double, 2> size() const { return size_; }  // in mm, of the whole picture when it was traced
    QString name() const { return name_; }
    void use_camera(CameraFeed *camera);  // in place of this computer's, for tests; null: none. The panel takes it.
    void open_camera();                   // only ever asked for by the operator
    void capture();                       // freezes the picture shown and lets go of the camera
    void stop_camera(const QString &said = QString());

protected:
    void hideEvent(QHideEvent *) override;

signals:
    void source_changed();
    void trace_changed();

private:
    void stale();
    void list_cameras();

    Editor &editor_;
    Pixels source_;
    Outlines traced_;
    bool centre_ = false;
    std::array<double, 2> size_{};
    QString name_;
    QComboBox *mode_;
    QDoubleSpinBox *threshold_, *least_, *width_, *height_;
    QCheckBox *light_;
    QLabel *least_label_, *status_;
    QPushButton *add_;
    Proof *proof_;
    CameraFeed *camera_ = nullptr;
    bool camera_on_ = false;
    QImage frame_;  // the last one of an open camera
    QWidget *camera_box_;
    QLabel *camera_hint_;
    QComboBox *camera_choice_;
    QPushButton *camera_open_, *camera_capture_, *camera_stop_;
    Proof *video_;
};

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
