// What one part of the editor gives another, once all of them are there.
#include <QPushButton>
#include <algorithm>
#include <memory>

#include "artwork/core/text.hpp"
#include "artwork/ui/fonts.hpp"
#include "artwork/ui/image_panel.hpp"
#include "files/core/svg.hpp"
#include "machine/ui/trace_source.hpp"
#include "solid/ui/solid.hpp"
#include "surfaces/relief_source.hpp"
#include "workbench/ui/workbench.hpp"

namespace kerfkite {
namespace desktop {

namespace {

// The part's STL goes to the relief panel, and the relief made from it stays tied to the part.
void solids_to_reliefs(Editor &editor) {
    solid::set_relief_taker(editor, [&editor](const solid::ReliefSource &from) {
        ReliefSource out{from.name, from.stl, {from.x, from.y, from.width, from.height, from.depth}, nullptr, nullptr};
        if (!from.staged.is_null()) {
            out.check = [&editor, staged = from.staged] { solid::check_relief(editor, staged); };
            out.link = [&editor, staged = from.staged](const Json &request, const Json &answer) { return solid::relief_link(editor, staged, request, answer); };
        }
        use_relief_source(editor, std::move(out));
    });
}

void commands_to_parts(Editor &editor) {
    solid::set_script_opener(editor, [&editor] { open_cad_script(editor, true); });
    CadLinks &links = cad_links(editor);
    links.part = [&editor] { return solid::model(editor); };
    links.set_part = [&editor](const Json &model, const std::string &id) { solid::set_model(editor, model, id); };
    links.selected_script = [&editor] { return solid::selected_script(editor); };
    links.camera = [&editor](const std::string &name, const std::vector<double> &arguments) { solid::camera(editor, name, arguments); };
    links.camera_state = [&editor] { return solid::camera_state(editor); };
    links.restore_camera = [&editor](const Json &state) { solid::restore_camera(editor, state); };
    links.text_paths = [fonts = std::make_shared<artwork::Fonts>()](const std::string &words, double height) {
        Json settings = artwork::text_defaults();
        settings["textValue"] = words;
        settings["textSize"] = height;
        return artwork::text_paths(settings, fonts->face(text(string_of(settings, "textFont"))), 0, 0).at("paths");
    };
    links.svg = [&editor] { return files::svg_text(editor.document().objects(), editor.document().number("width"), editor.document().number("height")); };
}

// Tracing and camera registration work on one picture: what either loads, and its trace, the other has.
void traces_to_camera(Editor &editor) {
    auto *panel = editor.window()->findChild<artwork::TracePanel *>("cameraTracePanel");
    if (!panel) return;
    TraceSource &camera = TraceSource::of(editor);
    auto passing = std::make_shared<bool>(false);
    QObject::connect(panel, &artwork::TracePanel::source_changed, &camera, [panel, &camera, passing] {
        if (*passing) return;
        *passing = true;
        const auto &from = panel->source();
        QImage picture(from.width, from.height, QImage::Format_RGBA8888);
        for (int y = 0; y < from.height; ++y)
            std::copy_n(from.rgba.data() + static_cast<size_t>(y) * static_cast<size_t>(from.width) * 4, static_cast<size_t>(from.width) * 4, picture.scanLine(y));
        camera.set_picture(picture, panel->name());
        *passing = false;
    });
    QObject::connect(&camera, &TraceSource::picture_changed, panel, [panel, &camera, passing] {
        if (*passing || camera.picture().isNull()) return;
        *passing = true;
        panel->show_image(camera.picture(), camera.name());
        *passing = false;
    });
    QObject::connect(panel, &artwork::TracePanel::trace_changed, &camera, [panel, &camera] {
        // The camera's picture is the same one, and may be smaller.
        const double x = camera.picture().width() / std::max(1.0, static_cast<double>(panel->source().width)),
                     y = camera.picture().height() / std::max(1.0, static_cast<double>(panel->source().height));
        Json paths = Json::array();
        for (const auto &path : panel->traced()) {
            Json line = Json::array();
            for (const auto &p : path) line.push_back(Json::array({Json(p[0] * x), Json(p[1] * y)}));
            paths.push_back(std::move(line));
        }
        camera.set_trace(paths.empty() ? Json() : paths);
    });
}

}  // namespace

void connect_parts(Editor &editor) {
    solids_to_reliefs(editor);
    commands_to_parts(editor);
    traces_to_camera(editor);
}

}  // namespace desktop
}  // namespace kerfkite
