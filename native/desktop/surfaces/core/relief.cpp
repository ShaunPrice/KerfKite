#include "relief.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "../../../core/src/base64.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

namespace {

std::string base64_of(const std::string &bytes) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const size_t given = std::min<size_t>(3, bytes.size() - i);
        unsigned group = 0;
        for (size_t k = 0; k < 3; ++k) group = group << 8 | (k < given ? static_cast<unsigned char>(bytes[i + k]) : 0u);
        for (size_t k = 0; k < 4; ++k) out += k <= given ? alphabet[group >> (18 - 6 * k) & 63] : '=';
    }
    return out;
}

void check_place(const Json &paths, const Json &settings, const char *refusal) {
    const Extent box = bounds(paths_of(paths));
    if (box[0] < 0 || box[1] < 0 || box[2] > number(settings, "width") || box[3] > number(settings, "height")) refuse(refusal);
}

std::string warnings_of(const Json &answer) {
    std::string out;
    if (const Json *warnings = member(answer, "warnings"))
        for (const Json &warning : *warnings) out += (out.empty() ? "" : " ") + warning.get<std::string>();
    return out;
}

}  // namespace

void check_relief(const ReliefRequest &ask, bool stl) {
    if (!(ask.width > 0 && ask.height > 0) || !std::isfinite(ask.x) || !std::isfinite(ask.y)) refuse("Enter a positive shape width and height");
    const int most = stl ? kStlMap : kImageMap;
    if (ask.resolution < 16 || ask.resolution > most) refuse(std::string(stl ? "STL" : "Image") + " relief resolution must be 16–" + std::to_string(most));
}

Json relief_request(const ReliefRequest &ask, const Json &settings, bool stl, const std::string &bytes) {
    check_relief(ask, stl);
    Json out = Json::object();
    out["x"] = ask.x;
    out["y"] = ask.y;
    out["width"] = ask.width;
    out["height"] = ask.height;
    out["depth"] = ask.depth;
    out["tool_diameter"] = number(settings, "tool_diameter");
    out["stepover"] = number(settings, "stepover");
    out["allowance"] = ask.allowance;
    out["tool_shape"] = ask.shape;
    out["resolution"] = ask.resolution;
    const size_t side = static_cast<size_t>(ask.resolution);
    if (stl) {
        out["content_base64"] = base64_of(bytes);
        return out;
    }
    if (bytes.size() != side * side * 3) refuse("The image could not be read");
    if (side > 256) {  // the core applies the same luminance
        out["heightmap_rgb"] = base64_of(bytes);
        out["heightmap_size"] = Json::array({ask.resolution, ask.resolution});
        return out;
    }
    Json map = Json::array();
    for (size_t row = side; row-- > 0;) {
        Json line = Json::array();
        for (size_t i = row * side * 3; i < (row + 1) * side * 3; i += 3) {
            const auto at = [&bytes, i](size_t k) { return static_cast<double>(static_cast<unsigned char>(bytes[i + k])); };
            line.push_back((.2126 * at(0) + .7152 * at(1) + .0722 * at(2)) / 255);
        }
        map.push_back(std::move(line));
    }
    out["heightmap"] = std::move(map);
    return out;
}

Change add_relief(const Drawing &drawing, const std::string &file, const Json &answer, const Json &solid_link) {
    check_place(answer.at("paths"), drawing.settings, "Relief exceeds the work area.");
    Json object = Json::object();
    object["designLayerId"] = drawing.layer;
    object["name"] = "Relief · " + file;
    object["paths"] = answer.at("paths");
    object["depths"] = answer.at("path_depths");
    const Json *surface = member(answer, "surface");
    if (surface) object["surface"] = *surface;
    if (!solid_link.is_null()) object["solidLink"] = solid_link;
    Change out{drawing.objects, -1, "", "", Json{{"mode", "router"}, {"operation", "line"}}};
    out.objects.push_back(std::move(object));
    out.selected = static_cast<int>(out.objects.size()) - 1;
    const std::string device = words(answer, "device");
    out.message = std::string(surface && words(*surface, "backend") != "cpp" ? "Python relief. "
                              : device == "gpu"                              ? "C++ accelerated relief on the GPU. "
                              : device == "gpu+cpu"                          ? "C++ accelerated relief on the GPU and processor together. "
                                                                             : "C++ accelerated relief. ") +
                  warnings_of(answer);
    return out;
}

Json roughing_request(Json relief, const RoughingRequest &ask) {
    if (!(ask.tool >= .1 && ask.tool <= 50)) refuse("Roughing cutter diameter must be between 0.1 and 50 mm");
    if (!(ask.stepover > 0 && ask.stepover <= ask.tool)) refuse("The roughing stepover must be more than 0 and no more than the cutter diameter");
    if (ask.adaptive && ask.stepover < .08 * ask.tool) refuse("For adaptive clearing the width of cut must be at least 8% of the cutter diameter");
    relief["tool_shape"] = "flat";
    relief["tool_diameter"] = ask.tool;
    relief["stepover"] = ask.stepover;
    relief["allowance"] = ask.allowance;
    relief["rough_step"] = ask.step;
    if (ask.adaptive) relief["rough_strategy"] = "adaptive";
    return relief;
}

// The passes carry their own levels, so the job takes each in one go: its step down is the whole depth. Roughing and
// finishing use different cutters, so each is a stage of its own: both carry a tool number for Manual tool changes. A
// finishing relief that already has one keeps it.
Change add_roughing(const Drawing &drawing, const std::string &file, const Json &answer, const RoughingRequest &ask) {
    check_place(answer.at("paths"), drawing.settings, "The roughing passes exceed the work area.");
    const Json own = own_settings(drawing.settings);
    const double lowest = number(answer, "lowest");
    size_t finishing = 0;
    while (finishing < drawing.objects.size() && words(drawing.objects.at(finishing), "name") != "Relief · " + file) ++finishing;
    const bool found = finishing < drawing.objects.size();
    ToolNumbers numbers(drawing.objects);
    Json object = Json::object(), settings = own;
    settings["mode"] = "router";
    settings["operation"] = "line";
    settings["tool_diameter"] = ask.tool;
    settings["stepover"] = ask.stepover;
    // Rounded up: a step a hair under the deepest pass would cut every pass twice.
    settings["depth"] = settings["step"] = std::max(.01, std::ceil(-lowest * 1000 - 1e-6) / 1000);
    settings["tool_id"] = numbers.next();
    settings["tool_name"] = "Roughing · " + plain(ask.tool) + " mm flat";
    settings["tool_shape"] = "flat";
    object["designLayerId"] = drawing.layer;
    object["name"] = (ask.adaptive ? "Relief roughing (adaptive) · " : "Relief roughing · ") + file;
    object["paths"] = answer.at("paths");
    object["depths"] = answer.at("path_depths");
    object["operationSettings"] = std::move(settings);
    object["reliefCutter"] = Json{{"diameter", ask.tool}, {"shape", "flat"}};  // for whom the passes are, whatever tool it is given later
    Change out{Json::array(), -1, "", "", Json{{"mode", "router"}}};
    for (size_t i = 0; i < drawing.objects.size(); ++i) {
        Json next = drawing.objects.at(i);
        if (i == finishing) {
            const Json *given = member(next, "operationSettings"), *surface = member(next, "surface");
            const double id = given ? number(*given, "tool_id", .5) : .5;
            if (id != std::floor(id)) {
                const std::string shape = surface && words(*surface, "tool_shape") == "flat" ? "flat" : "ball";
                const double cut = surface ? number(*surface, "tool_diameter") : 0, diameter = cut != 0 ? cut : number(own, "tool_diameter");
                Json finish = own;
                finish["mode"] = "router";
                finish["operation"] = "line";
                if (given && given->is_object())
                    for (const auto &item : given->items()) finish[item.key()] = item.value();
                finish["tool_diameter"] = diameter;
                finish["tool_id"] = numbers.next();
                finish["tool_name"] = "Finishing · " + plain(diameter) + " mm " + shape;
                finish["tool_shape"] = shape;
                next["operationSettings"] = std::move(finish);
            }
            out.objects.push_back(object);  // ahead of the finishing relief of the same file
        }
        out.objects.push_back(std::move(next));
    }
    if (!found) out.objects.push_back(object);
    out.selected = static_cast<int>(found ? finishing : out.objects.size() - 1);
    std::string how = std::to_string(answer.at("paths").size()) + " passes";
    if (ask.adaptive) {
        const double entries = number(answer, "helix_entries"), plunges = number(answer, "plunge_entries"), forced = number(answer, "forced_length");
        how = "adaptive clearing keeping about " + plain(ask.stepover) + " mm of cut, " + plain(entries) + " helix " + (entries == 1 ? "entry" : "entries") +
              (plunges != 0 ? " and " + plain(plunges) + " straight down (use a centre-cutting cutter)" : "") +
              (forced > 0 ? ", " + fixed(forced, 0) + " mm at full width in narrow channels" : "") + "; walls keep up to " +
              fixed(number(answer, "wall_extra"), 2) + " mm more than the allowance and slopes are left in steps";
    }
    out.message = "Roughing added: " + plain(number(answer, "levels")) + " levels of " + plain(number(answer, "step")) + " mm down to " + fixed(-lowest, 2) +
                  " mm, " + how + ", leaving " + plain(ask.allowance) +
                  " mm. It uses a different cutter from the finishing pass: preview one with the other's output off, or use Manual tool changes for a stage "
                  "file for each "
                  "cutter.";
    return out;
}

namespace {
RoughingRequest ask_of(const Json &f) {
    return {words(f, "roughStrategy") == "adaptive", number(f, "roughTool"), number(f, "roughStep"), number(f, "roughAllowance"), number(f, "roughStepover")};
}
}  // namespace

void add_relief_functions(Functions &made) {
    // [the drawing, the panel's fields, {"stl": is it one, "bytes": the file or the pixels in base64}]
    made["relief.request"] = [](const Json &with) {
        const Json &f = with.at(1);
        ReliefRequest ask;
        ask.x = number(f, "shapeX", NAN);
        ask.y = number(f, "shapeY", NAN);
        ask.width = number(f, "shapeW");
        ask.height = number(f, "shapeH");
        ask.depth = number(f, "reliefDepth");
        ask.allowance = number(f, "reliefAllowance");
        ask.shape = words(f, "reliefTool");
        ask.resolution = static_cast<int>(number(f, "reliefResolution"));
        std::vector<unsigned char> bytes;
        if (!detail::base64(words(with.at(2), "bytes"), bytes)) refuse("Supply the file in base64");
        return relief_request(ask, with.at(0).at("settings"), yes(with.at(2), "stl"), std::string(bytes.begin(), bytes.end()));
    };
    made["relief.add"] = [](const Json &with) { return json_of(add_relief(drawing_of(with.at(0)), with.at(1).get<std::string>(), with.at(2))); };
    made["relief.roughingRequest"] = [](const Json &with) { return roughing_request(with.at(0), ask_of(with.at(1))); };
    made["relief.addRoughing"] = [](const Json &with) {
        return json_of(add_roughing(drawing_of(with.at(0)), with.at(1).get<std::string>(), with.at(2), ask_of(with.at(3))));
    };
}

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite
