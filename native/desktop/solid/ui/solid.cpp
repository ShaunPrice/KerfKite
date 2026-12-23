#include "solid.hpp"

#include <QBoxLayout>
#include <QToolButton>
#include <cmath>

#include "../../canvas.hpp"
#include "../../form.hpp"
#include "../core/links.hpp"
#include "../core/model.hpp"
#include "kerfkite/errors.hpp"
#include "part_panel.hpp"
#include "stage.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

namespace {

constexpr double kDegree = 3.14159265358979323846 / 180;

const char *kNoLesson = "Exit the CAD tutorial or open a supported project before changing the part.";

// Files bytes that a route made.
void save_answer(Editor &editor, const char *path, Json data, const QString &file, const Done &done) {
    ask(
        editor, &editor, path, std::move(data),
        [file, done](const Json &answer) {
            try {
                write_file(file, answer.at("file").get<std::string>());
            } catch (const std::exception &e) {
                return done(e.what());
            }
            done(QString());
        },
        done);
}

void propose(Editor &editor, const std::function<Proposed(const Json &)> &change, const char *meanwhile,
             const std::function<void(const std::string &)> &applied, const Done &refused) {
    Modeller &m = Modeller::of(editor);
    try {
        if (m.lesson_step() >= 0 || m.failed()) throw ValueError(kNoLesson);
        const Proposed next = change(m.model());
        const std::string id = string_of(next.model.at("features").at(next.at), "id");
        m.propose(next.model, static_cast<int>(next.at), meanwhile, [applied, id] { applied(id); }, refused);
    } catch (const std::exception &e) {
        refused(e.what());
    }
}

View3D &view_of(Editor &editor) {
    const auto &view = Modeller::of(editor).view;
    if (!view) throw ValueError("Open 3D CAD to change its view.");
    return *view;
}

}  // namespace

Json model(Editor &editor) { return Modeller::of(editor).model(); }

void set_model(Editor &editor, const Json &model, const std::string &chosen) {
    const Json &features = model.at("features");
    int index = 0;
    for (size_t i = 0; i < features.size(); ++i)
        if (string_of(features.at(i), "id") == chosen) index = static_cast<int>(i);
    Modeller::of(editor).replace(model, index);
}

Json selected_script(Editor &editor) {
    Modeller &m = Modeller::of(editor);
    const Json &features = m.model().at("features");
    if (m.index() < 0 || m.index() >= static_cast<int>(features.size())) return Json();
    const Json &feature = features.at(static_cast<size_t>(m.index()));
    return string_of(feature, "kind") == "script" ? feature : Json();
}

void apply_script(Editor &editor, const std::string &source, const Json &id, const Json &expected, const std::string &name, const Json &overrides,
                  const std::function<void(const std::string &)> &applied, const Done &refused) {
    propose(
        editor,
        [&](const Json &model) {
            if (model != expected) throw ValueError("The part changed. Reopen the script before applying.");
            return with_script(model, source, id, name, overrides.is_null() ? nullptr : &overrides);
        },
        "The part changed during the build. Reopen the script before applying.", applied, refused);
}

void add_step(Editor &editor, const std::string &content, const Done &done) {
    propose(
        editor, [&](const Json &model) { return with_step(model, content); }, "The part changed during import. Review it before adding the STEP solid.",
        [done](const std::string &) { done(QString()); }, done);
}

void add_feature(Editor &editor, const Json &feature, const Done &done) {
    propose(
        editor, [&](const Json &model) { return with_feature(model, feature); }, "The part changed meanwhile. Add the feature again.",
        [done](const std::string &) { done(QString()); }, done);
}

void set_parameter(Editor &editor, const std::string &name, const Json &value) {
    Modeller &m = Modeller::of(editor);
    if (!m.model().at("parameters").contains(name) && !value.is_null() && !parameter_name_free(m.model(), name))
        throw ValueError("Choose a unique parameter name starting with a letter, up to 32 characters.");
    m.edit([&](Json &model) {
        if (value.is_null()) model["parameters"].erase(name);
        else model["parameters"][name] = value;
    });
}

void rebuild(Editor &editor) { Modeller::of(editor).rebuild(); }
void undo(Editor &editor) { Modeller::of(editor).undo(); }
void redo(Editor &editor) { Modeller::of(editor).redo(); }

void export_stl(Editor &editor, const QString &file, const Done &done) {
    Modeller::of(editor).stl(
        [file, done](const std::string &bytes) {
            try {
                write_file(file, bytes);
            } catch (const std::exception &e) {
                return done(e.what());
            }
            done(QString());
        },
        done);
}

void export_step(Editor &editor, const Json &what, const QString &file, const Done &done) { save_answer(editor, "/api/solid-cad/step/export", what, file, done); }

bool shown(Editor &editor) {
    const auto *tab = editor.window()->findChild<QToolButton *>("tab_3d_cad");
    return tab && tab->isChecked();
}

void show(Editor &editor, bool model) {
    if (shown(editor) != model) show_tab(editor, model ? "3d_cad" : "design");
}

Json camera(Editor &editor, const std::string &command, const std::vector<double> &arguments) {
    static const std::pair<const char *, std::pair<double, double>> looks[] = {{"iso", {-45, 35.264389682754654}},
                                                                               {"top", {0, 90}},
                                                                               {"bottom", {0, -90}},
                                                                               {"front", {0, 0}},
                                                                               {"back", {180, 0}},
                                                                               {"right", {-90, 0}},
                                                                               {"left", {90, 0}}};
    View3D &view = view_of(editor);
    View3D::Camera now = view.camera();
    const size_t wanted = command == "orbit" || command == "pan" ? 2 : command == "zoom" ? 1 : 0;
    if (arguments.size() != wanted) throw ValueError("Enter " + std::to_string(wanted) + " finite numeric view argument" + (wanted == 1 ? "" : "s") + ".");
    for (const double value : arguments)
        if (!(std::fabs(value) <= 1e6)) throw ValueError("View arguments must be within \xc2\xb1" "1000000.");
    if (command == "fit") {
        now.zoom = 1;
        now.shift = QPointF();
    } else if (command == "orbit") {
        now.yaw += arguments[0];
        now.pitch += arguments[1];
    } else if (command == "pan") {
        now.shift += QPointF(arguments[0], arguments[1]);
    } else if (command == "zoom") {
        if (arguments[0] <= 0) throw ValueError("Zoom factor must be positive.");
        now.zoom = std::max(0.05, std::min(128.0, now.zoom * arguments[0]));
    } else {
        const auto *found = std::find_if(std::begin(looks), std::end(looks), [&](const auto &each) { return command == each.first; });
        if (found == std::end(looks)) throw ValueError("Unknown 3D view command.");
        now.yaw = found->second.first;
        now.pitch = found->second.second;
    }
    view.set_camera(now);
    return camera_state(editor);
}

Json camera_state(Editor &editor) {
    const View3D::Camera now = view_of(editor).camera();
    Json out = Json::object();
    out["yaw"] = now.yaw * kDegree;
    out["pitch"] = now.pitch * kDegree;
    out["zoom"] = now.zoom;
    out["panX"] = now.shift.x();
    out["panY"] = now.shift.y();
    return out;
}

void restore_camera(Editor &editor, const Json &state) {
    view_of(editor).set_camera({number_of(state, "yaw") / kDegree, number_of(state, "pitch") / kDegree, number_of(state, "zoom", 1),
                                QPointF(number_of(state, "panX"), number_of(state, "panY"))});
}

void set_script_opener(Editor &editor, std::function<void()> open) { Modeller::of(editor).open_script = std::move(open); }
void set_relief_taker(Editor &editor, std::function<void(const ReliefSource &)> take) { Modeller::of(editor).take_relief = std::move(take); }

void check_relief(Editor &editor, const Json &staged) {
    if (!staged.is_null() && staged.at("revision") != editor.document().extra("solidRevision"))
        throw ValueError("The staged relief belongs to an earlier CAD revision. Prepare the current part in CAM again.");
}

Json relief_link(Editor &editor, const Json &staged, const Json &data, const Json &result) {
    check_relief(editor, staged);
    return staged.is_null() ? Json() : relief_link(staged, data, result, digest);
}

}  // namespace solid

void add_solid(Editor &editor) {
    using namespace solid;
    Modeller &m = Modeller::of(editor);
    editor.add_section(Tab::Solid, "Part design", new PartPanel(m));
    editor.add_section(Tab::Solid, "Prepare machining", new MachiningPanel(m));
    auto *more = new QWidget;
    auto *column = new QVBoxLayout(more);
    column->setContentsMargins(4, 0, 4, 4);
    column->addWidget(push("cad-exchange-open", QString::fromUtf8("Surfaces and STEP\xe2\x80\xa6"), &m, [&editor] { open_exchange(editor); }));
    column->addWidget(push("assembly-open", QString::fromUtf8("Assembly mates and interference\xe2\x80\xa6"), &m, [&editor] { open_assembly(editor); }));
    editor.add_section(Tab::Solid, "Surfaces and assembly", more);
    editor.add_section(Tab::Properties, "CAD link", new LinkPanel(m));

    editor.add_action("Tools", "solid_exchange", QString::fromUtf8("Surfaces and STEP\xe2\x80\xa6"), QKeySequence(), [&editor] { open_exchange(editor); });
    editor.add_action("Tools", "solid_assembly", QString::fromUtf8("Assembly mates and interference\xe2\x80\xa6"), QKeySequence(),
                      [&editor] { open_assembly(editor); });
    editor.add_import("STEP geometry", {"*.step", "*.stp"}, [&editor](const QString &file) {
        solid::show(editor, true);
        open_exchange(editor, file);
    });
    const auto said = [&editor](const QString &file) {
        return [&editor, file](const QString &trouble) { editor.say(trouble.isEmpty() ? "Exported " + file + "." : trouble, !trouble.isEmpty()); };
    };
    editor.add_export("3D CAD part as STL", "export_solid_stl", [&editor, said] {
        if (Modeller::of(editor).mesh().is_null()) throw ValueError("Rebuild the solid before exporting.");
        save_file(editor, "solid-part.stl", "STL (*.stl)", [&](const QString &file) { export_stl(editor, file, said(file)); });
    });
    editor.add_export("3D CAD part as STEP", "export_solid_step", [&editor, said] {
        Json what = Json::object();
        what["model"] = model(editor);
        if (what.at("model").at("features").empty()) throw ValueError("Add a feature to the part first.");
        save_file(editor, "part-geometry.step", "STEP (*.step *.stp)", [&](const QString &file) { export_step(editor, what, file, said(file)); });
    });

    // A job is only made, and only started, from what is up to date with the part it was drawn from.
    const auto current = [&editor, &m] {
        m.commit();
        const Document &d = editor.document();
        require_current(d.objects(), d.extra("solidRevision"), [&d](size_t i) { return d.output(i); });
    };
    editor.add_request_step([current](Json &) { current(); });
    editor.add_run_options([&editor, current](const Json &) {
        current();
        if (!editor.preview_current()) throw ValueError("Preview the current drawing first.");
        return Json();
    });

    // The model stands in the drawing's place while its tab is open.
    auto *stage = new Stage(m);
    stage->setParent(editor.window());
    stage->hide();
    auto *tab = editor.window()->findChild<QToolButton *>("tab_3d_cad");
    const auto change = [&editor, &m, stage](bool on) {
        Canvas &canvas = editor.canvas();
        auto *column = qobject_cast<QBoxLayout *>(canvas.parentWidget()->layout());
        if (on && column && stage->parentWidget() != canvas.parentWidget()) column->insertWidget(column->indexOf(&canvas) + 1, stage, 1);
        if (!column) stage->setWindowFlag(Qt::Window);  // the drawing is laid out in another way: beside it, then
        else canvas.setVisible(!on);
        stage->setVisible(on);
        m.show(on);
    };
    if (tab) QObject::connect(tab, &QToolButton::toggled, stage, change);
}

}  // namespace desktop
}  // namespace kerfkite
