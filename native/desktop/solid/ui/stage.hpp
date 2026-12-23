// The page in the drawing's place while the 3D CAD tab is open: the model, its views and what can be done with it.
#ifndef KERFKITE_DESKTOP_SOLID_STAGE_HPP
#define KERFKITE_DESKTOP_SOLID_STAGE_HPP

#include <QWidget>

#include "modeller.hpp"

class QLabel;
class QPushButton;

namespace kerfkite {
namespace desktop {
namespace solid {

class Stage : public QWidget {
public:
    explicit Stage(Modeller &modeller);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void show_mesh();
    void show_lesson();

    Modeller &modeller_;
    View3D *view_;
    QWidget *lesson_;
    QLabel *lesson_title_, *lesson_text_, *status_, *size_, *volume_;
    QPushButton *guide_, *keep_, *rebuild_, *export_;
};

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
