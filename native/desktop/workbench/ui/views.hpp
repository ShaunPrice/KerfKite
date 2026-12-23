// The drawing's and the solid's views (cad-views.js). They move the eye only, never the design.
#ifndef KERFKITE_DESKTOP_WORKBENCH_VIEWS_HPP
#define KERFKITE_DESKTOP_WORKBENCH_VIEWS_HPP

#include "../../canvas.hpp"
#include "workbench.hpp"

namespace kerfkite {
namespace desktop {

class Views : public QObject {
public:
    explicit Views(Editor &editor);
    enum class On { Current, Drawing, Solid };
    // Throws ValueError for a view this place does not have. `more`: shapes that are not in the drawing yet.
    void apply(const std::string &name, const std::vector<double> &arguments, On on = On::Current, const std::vector<Box> &more = {});
    bool solid() const;  // the 3D CAD tab is the one in front
    void open(bool solid);
    struct State {
        QString tab;
        QPointF centre;
        double scale;
        Json camera;
    };
    State state() const;
    void restore(const State &state);

protected:
    bool eventFilter(QObject *, QEvent *) override;

private:
    void show(QPointF centre, double scale);
    void add_menu();
    Editor &editor_;
};

// A tab by its button's name.
QString design_tab(Editor &);
void open_tab(Editor &, const QString &name);

}  // namespace desktop
}  // namespace kerfkite

#endif
