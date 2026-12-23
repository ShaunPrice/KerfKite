#include "inside.hpp"

#include <QKeyEvent>
#include <QMenu>
#include <QToolButton>
#include <cmath>
#include <map>

#include "../core/commands.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

constexpr int kMargin = 60;  // what Canvas::fit_box leaves around a box, both sides together

bool orientation(const std::string &name) {
    static const char *const names[] = {"iso", "top", "bottom", "front", "back", "right", "left"};
    return std::any_of(std::begin(names), std::end(names), [&](const char *each) { return name == each; });
}

}  // namespace

QString design_tab(Editor &editor) {
    for (const char *name : {"tab_design", "tab_3d_cad", "tab_properties", "tab_layers", "tab_text", "tab_images", "tab_templates", "tab_projects", "tab_objects"})
        if (auto *button = editor.window()->findChild<QToolButton *>(name); button && button->isChecked()) return name;
    return QString();
}

void open_tab(Editor &editor, const QString &name) {
    if (auto *button = editor.window()->findChild<QToolButton *>(name)) button->click();
}

Views::Views(Editor &editor) : QObject(&editor), editor_(editor) {
    editor.canvas().installEventFilter(this);
    editor.canvas().setToolTip("Scroll to zoom around the pointer. Drag an empty place, middle-drag or use the arrow keys to move. F shows the drawing. + and - zoom.");
    add_menu();
}

bool Views::solid() const { return design_tab(editor_) == "tab_3d_cad"; }
void Views::open(bool solid) { open_tab(editor_, solid ? "tab_3d_cad" : "tab_design"); }

void Views::show(QPointF centre, double scale) {
    Canvas &canvas = editor_.canvas();
    const double w = (canvas.width() - kMargin) / scale, h = (canvas.height() - kMargin) / scale;
    canvas.fit_box({centre.x() - w / 2, centre.y() - h / 2, centre.x() + w / 2, centre.y() + h / 2});
}

void Views::apply(const std::string &name, const std::vector<double> &arguments, On on, const std::vector<Box> &more) {
    const bool spatial = orientation(name) || name == "orbit", drawing = name == "fit-bed" || name == "fit-drawing";
    const size_t wanted = name == "pan" || name == "orbit" ? 2 : name == "zoom" ? 1 : 0;
    if (!spatial && !drawing && name != "zoom" && name != "pan" && name != "fit") throw ValueError("Unknown view command.");
    if (arguments.size() != wanted || std::any_of(arguments.begin(), arguments.end(), [](double v) { return !std::isfinite(v) || std::fabs(v) > 1e6; }))
        throw ValueError("Enter " + std::to_string(wanted) + " finite numeric view argument" + (wanted == 1 ? "." : "s."));
    if (name == "zoom" && arguments[0] <= 0) throw ValueError("Zoom factor must be positive.");
    const bool in_solid = on == On::Current ? spatial || (!drawing && solid()) : on == On::Solid;
    if (in_solid ? drawing : spatial) throw ValueError(std::string("This view belongs to the ") + (spatial ? "3D CAD" : "2D drawing") + " workspace.");
    if (in_solid) {
        const CadLinks &links = cad_links(editor_);
        if (!links.camera) throw ValueError("The 3D CAD view is not open.");
        if (!solid()) open(true);
        links.camera(name, arguments);
        return;
    }
    if (solid()) open(false);
    Canvas &canvas = editor_.canvas();
    const State now = state();
    if (name == "zoom") show(now.centre, now.scale * arguments[0]);
    else if (name == "pan") show(now.centre - QPointF(arguments[0], -arguments[1]) / now.scale, now.scale);
    else {
        std::vector<Box> boxes = more;
        const Document &document = editor_.document();
        for (size_t i = 0; i < document.objects().size(); ++i)
            if (!document.objects().at(i).at("paths").empty() && document.visible(i)) boxes.push_back(document.bounds(i));
        const std::vector<Box> box = name == "fit-bed" ? std::vector<Box>() : workbench::frame(boxes);
        if (!box.empty()) canvas.fit_box(box.front());
        else if (name == "fit-drawing") throw ValueError("Add visible drawing geometry first.");
        else canvas.fit();
    }
}

Views::State Views::state() const {
    const Canvas &canvas = editor_.canvas();
    const CadLinks &links = cad_links(editor_);
    return {design_tab(editor_), canvas.to_world(QPointF(canvas.width() / 2.0, canvas.height() / 2.0)), canvas.scale(), links.camera_state ? links.camera_state() : Json()};
}

void Views::restore(const State &state) {
    if (!state.tab.isEmpty()) open_tab(editor_, state.tab);
    show(state.centre, state.scale);
    if (const CadLinks &links = cad_links(editor_); links.restore_camera && !state.camera.is_null()) links.restore_camera(state.camera);
}

bool Views::eventFilter(QObject *, QEvent *event) {
    if (event->type() != QEvent::KeyPress) return false;
    auto *key = static_cast<QKeyEvent *>(event);
    if (editor_.canvas().tool() || key->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) return false;
    static const std::map<int, QPointF> arrows = {{Qt::Key_Left, {-32, 0}}, {Qt::Key_Right, {32, 0}}, {Qt::Key_Up, {0, -32}}, {Qt::Key_Down, {0, 32}}};
    static const std::map<int, const char *> pad = {{Qt::Key_0, "iso"},  {Qt::Key_1, "front"}, {Qt::Key_3, "right"}, {Qt::Key_7, "top"},
                                                    {Qt::Key_9, "back"}, {Qt::Key_4, "left"},  {Qt::Key_2, "bottom"}};
    const auto arrow = arrows.find(key->key());
    const auto number = pad.find(key->key());
    if (pendant_has_keys(editor_)) return arrow != arrows.end();  // the pendant owns the arrows; none moves the machine from here
    try {
        if (number != pad.end() && key->modifiers() & Qt::KeypadModifier) {
            if (!key->isAutoRepeat()) apply(number->second, {}, On::Solid);
        } else if (arrow != arrows.end()) apply("pan", {arrow->second.x(), arrow->second.y()}, On::Drawing);
        else if (key->key() == Qt::Key_F) apply("fit", {}, On::Drawing);
        else if (key->key() == Qt::Key_Plus || key->key() == Qt::Key_Equal) apply("zoom", {1.25}, On::Drawing);
        else if (key->key() == Qt::Key_Minus) apply("zoom", {0.8}, On::Drawing);
        else return false;
    } catch (const std::exception &e) {
        editor_.say(e.what(), true);
    }
    return true;
}

void Views::add_menu() {
    const auto add = [this](const char *name, const QString &label, const QKeySequence &keys, const std::string &view, const std::vector<double> &arguments, On on) {
        return editor_.add_action("View", name, label, keys, [this, view, arguments, on] {
            try {
                apply(view, arguments, on);
            } catch (const std::exception &e) {
                editor_.say(e.what(), true);
            }
        });
    };
    add("view_fit_drawing", "Fit &drawing", QKeySequence("Ctrl+Shift+0"), "fit-drawing", {}, On::Drawing);
    add("view_zoom_in", "Zoom &in", QKeySequence::ZoomIn, "zoom", {1.25}, On::Current)->setShortcuts({QKeySequence("Ctrl++"), QKeySequence("Ctrl+=")});
    add("view_zoom_out", "Zoom &out", QKeySequence::ZoomOut, "zoom", {0.8}, On::Current);
    QMenu *solid = nullptr;
    for (const auto &[view, label] : {std::pair{"iso", "&Isometric (Num 0)"}, {"front", "&Front (Num 1)"}, {"back", "&Back (Num 9)"}, {"right", "&Right (Num 3)"},
                                      {"left", "&Left (Num 4)"}, {"top", "&Top (Num 7)"}, {"bottom", "B&ottom (Num 2)"}, {"fit", "Fit the &model"}}) {
        QAction *made = add(("view_" + std::string(view)).c_str(), label, QKeySequence(), view, {}, On::Solid);
        auto *menu = qobject_cast<QMenu *>(made->associatedObjects().isEmpty() ? nullptr : made->associatedObjects().constFirst());
        if (!menu) continue;
        if (!solid) {
            solid = new QMenu("&3D view", menu);
            menu->addMenu(solid);
        }
        menu->removeAction(made);
        solid->addAction(made);
    }
}

}  // namespace desktop
}  // namespace kerfkite
