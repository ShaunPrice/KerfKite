#include "links.hpp"

#include <cmath>
#include <map>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

namespace {

const char *kTool[] = {"tool_diameter", "tool_shape", "stepover", "allowance", "resolution"};

// Math.round
double nearest(double value) {
    const double low = std::floor(value), out = value - low >= 0.5 ? low + 1 : low;
    return out == 0 ? 0 : out;
}

bool is_pair(const Json *value) {
    return value && value->is_array() && value->size() == 2 && value->at(0).is_number() && value->at(1).is_number();
}

std::string name_of(const Json &object) {
    const Json *name = member(object, "name");
    return name && name->is_string() ? name->get<std::string>() : std::string();
}

Json low_corner(const Json &paths) {
    const auto box = bounds(paths);
    return point(P2{box[0], box[1]});
}

Json geometry_of(const Json &object) {
    Json out = Json::array({object.at("paths"), Json()});
    if (const Json *depths = member(object, "depths")) out.at(1) = *depths;
    return out;
}

}  // namespace

bool stale(const Json &object, const Json &revision) {
    const Json *link = member(object, "solidLink");
    if (!link) return false;
    const Json *version = member(*link, "version"), *made = member(*link, "revision");
    return !version || *version != Json(1) || !revision.is_string() || revision.get_ref<const std::string &>().empty() || !made || *made != revision;
}

bool any_stale(const Json &objects, const Json &revision) {
    for (const Json &object : objects)
        if (stale(object, revision)) return true;
    return false;
}

void require_current(const Json &objects, const Json &revision, const std::function<bool(size_t)> &goes) {
    for (size_t i = 0; i < objects.size(); ++i)
        if (stale(objects.at(i), revision) && goes(i))
            throw ValueError("\xe2\x80\x9c" + name_of(objects.at(i)) +
                             "\xe2\x80\x9d needs its CAD source rebuilt. Open 3D CAD and rebuild, or select the object and detach its CAD link.");
}

Json place(const Json &rings, const Json &mesh, P2 at, Bed bed) {
    if (rings.empty()) throw ValueError("No contours at the selected plane.");
    const Json &b = mesh.at("bounds");
    const double x0 = b.at(0).get<double>(), y0 = b.at(1).get<double>(), x1 = b.at(3).get<double>(), y1 = b.at(4).get<double>();
    if (!std::isfinite(at[0]) || !std::isfinite(at[1]) || at[0] < 0 || at[1] < 0 || at[0] + x1 - x0 > bed.width + 1e-8 || at[1] + y1 - y0 > bed.height + 1e-8)
        throw ValueError("The rebuilt part does not fit at its placement in the work area.");
    Json out = Json::array();
    for (const Json &path : rings) {
        Json moved = Json::array();
        for (const Json &p : path) moved.push_back(point(P2{at[0] + (p.at(0).get<double>() - x0), at[1] + (p.at(1).get<double>() - y0)}));
        out.push_back(std::move(moved));
    }
    return out;
}

std::string geometry_text(const Json &paths, const Json *depths) {
    const auto box = bounds(paths);
    std::string out = depths ? "[[" : "[";
    const auto each = [&out](const Json &list, const std::function<void(const Json &)> &write) {
        bool first = true;
        for (const Json &one : list) {
            if (!first) out += ',';
            first = false;
            write(one);
        }
    };
    each(paths, [&](const Json &path) {
        out += '[';
        each(path, [&](const Json &p) {
            const P2 at = point(p);
            out += '[' + number_text(nearest((at[0] - box[0]) * 1e8)) + ',' + number_text(nearest((at[1] - box[1]) * 1e8)) + ']';
        });
        out += ']';
    });
    out += ']';
    if (!depths) return out;
    out += ",[";
    each(*depths, [&](const Json &row) {
        out += '[';
        each(row, [&](const Json &depth) { out += number_text(depth.get<double>()); });
        out += ']';
    });
    return out + "]]";
}

Json link_for(const Json &paths, P2 at, const Json &section, const std::string &revision, const Digest &digest) {
    Json out = Json::object();
    out["version"] = 1;
    out["revision"] = revision;
    out["sectionZ"] = section;
    out["placement"] = point(at);
    out["min"] = low_corner(paths);
    out["key"] = digest(geometry_text(paths, nullptr));
    return out;
}

Json sizes(const Json &mesh) {
    const Json &b = mesh.at("bounds");
    Json out = Json::array();
    for (size_t i = 0; i < 3; ++i) out.push_back(number(b.at(i + 3).get<double>() - b.at(i).get<double>()));
    return out;
}

Json relief_link(const Json &staged, const Json &data, const Json &result, const Digest &digest) {
    Json scale = Json::array();
    const char *measures[] = {"width", "height", "depth"};
    for (size_t i = 0; i < 3; ++i) {
        const double share = data.at(measures[i]).get<double>() / staged.at("size").at(i).get<double>();
        if (!std::isfinite(share) || share <= 0) throw ValueError("The relief needs a solid with a positive XYZ size.");
        scale.push_back(number(share));
    }
    Json tool = Json::object();
    for (const char *name : kTool)
        if (data.contains(name)) tool[name] = data.at(name);
    Json out = Json::object();
    out["kind"] = "relief";
    out["version"] = 1;
    out["revision"] = staged.at("revision");
    out["placement"] = Json::array({data.at("x"), data.at("y")});
    out["min"] = low_corner(result.at("paths"));
    out["scale"] = std::move(scale);
    out["tool"] = std::move(tool);
    out["key"] = digest(geometry_text(result.at("paths"), member(result, "path_depths")));
    return out;
}

Json relief_settings(const Json &link, const Json &mesh, P2 at, Bed bed) {
    const Json *scale = member(link, "scale"), *tool = member(link, "tool");
    bool sound = scale && scale->is_array() && scale->size() == 3 && tool && tool->is_object();
    for (size_t i = 0; sound && i < 3; ++i) sound = scale->at(i).is_number() && scale->at(i).get<double>() > 0;
    if (!sound) throw ValueError("Invalid linked relief dimensions or tool settings.");
    const Json size = sizes(mesh);
    const auto measure = [&](size_t i) { return size.at(i).get<double>() * scale->at(i).get<double>(); };
    if (at[0] < -1e-8 || at[1] < -1e-8 || at[0] + measure(0) > bed.width + 1e-8 || at[1] + measure(1) > bed.height + 1e-8)
        throw ValueError("The rebuilt relief does not fit at its placement in the work area.");
    // Only the fields of the recipe are taken from the project. The mesh is always the present part's.
    Json out = Json::object();
    out["width"] = number(measure(0));
    out["height"] = number(measure(1));
    out["depth"] = number(measure(2));
    out["x"] = number(at[0]);
    out["y"] = number(at[1]);
    for (const char *name : kTool)
        if (tool->contains(name)) out[name] = tool->at(name);
    return out;
}

Json refresh(const Json &objects, const std::string &revision, const Json &model, const Json &mesh, Bed bed, const Route &route, const Digest &digest) {
    Json updates = Json::array(), errors = Json::array();
    std::map<double, Json> sections;
    std::string stl;
    for (size_t i = 0; i < objects.size(); ++i) {
        const Json &object = objects.at(i);
        if (revision.empty() || !stale(object, Json(revision))) continue;
        const Json &link = object.at("solidLink");
        try {
            const Json *kind = member(link, "kind"), *version = member(link, "version"), *section = member(link, "sectionZ"), *depths = member(object, "depths");
            const bool relief = kind && *kind == Json("relief");
            if (!version || *version != Json(1) || !is_pair(member(link, "placement")) || !is_pair(member(link, "min")) ||
                (!relief && (kind || !link.contains("sectionZ") || (section && !section->is_number()))))
                throw ValueError("Unsupported machining link.");
            const Json *key = member(link, "key");
            if (member(object, "powers") || relief != (depths != nullptr) || !key || *key != Json(digest(geometry_text(object.at("paths"), depths))))
                throw ValueError("The drawing geometry was edited. Detach it to keep the edit, or replace it from CAD.");
            const auto box = bounds(object.at("paths"));
            const P2 placed = point(link.at("placement")), low = point(link.at("min")), at{placed[0] + (box[0] - low[0]), placed[1] + (box[1] - low[1])};
            Json update = Json::object();
            update["index"] = static_cast<long long>(i);
            update["link"] = link;
            update["was"] = geometry_of(object);
            if (relief) {
                Json settings = relief_settings(link, mesh, at, bed);
                if (stl.empty()) {
                    Json asked = Json::object();
                    asked["model"] = model;
                    stl = base64(route("/api/solid-cad/stl", asked).at("file").get<std::string>());
                }
                settings["content_base64"] = stl;
                const Json result = route("/api/relief", settings);
                Json next = link;
                next["revision"] = revision;
                next["placement"] = point(at);
                next["min"] = low_corner(result.at("paths"));
                next["key"] = digest(geometry_text(result.at("paths"), member(result, "path_depths")));
                update["paths"] = result.at("paths");
                update["depths"] = result.at("path_depths");
                if (const Json *surface = member(result, "surface")) update["surface"] = *surface;
                update["next"] = std::move(next);
            } else {
                Json rings = mesh.at("profiles");
                if (section) {
                    const double z = section->get<double>();
                    if (!sections.count(z)) {
                        Json asked = Json::object();
                        asked["model"] = model;
                        asked["z"] = *section;
                        sections[z] = route("/api/solid-cad/section", asked).at("profiles");
                    }
                    rings = sections.at(z);
                }
                update["paths"] = place(rings, mesh, at, bed);
                update["next"] = link_for(update.at("paths"), at, section ? *section : Json(), revision, digest);
            }
            updates.push_back(std::move(update));
        } catch (const std::exception &e) {
            errors.push_back(name_of(object) + " \xc2\xb7 " + e.what());
        }
    }
    Json out = Json::object();
    out["updates"] = std::move(updates);
    out["errors"] = std::move(errors);
    return out;
}

void apply(Json &objects, const Json &refreshed, std::vector<std::string> &errors) {
    for (const Json &error : refreshed.at("errors")) errors.push_back(error.get<std::string>());
    for (const Json &update : refreshed.at("updates")) {
        // Where it was, or wherever the drawing has it by now.
        const size_t place = update.at("index").get<size_t>();
        const auto is = [&](size_t i, bool whole) {
            const Json *link = i < objects.size() ? member(objects.at(i), "solidLink") : nullptr;
            return link && *link == update.at("link") && (!whole || geometry_of(objects.at(i)) == update.at("was"));
        };
        size_t found = place;
        for (size_t i = 0; !is(found, true) && i < objects.size(); ++i)
            if (is(i, true)) found = i;
        if (!is(found, true)) {
            if (is(place, false)) errors.push_back(name_of(objects.at(place)) + " changed during rebuild. Rebuild again.");
            continue;
        }
        Json &object = objects.at(found);
        object["paths"] = update.at("paths");
        if (const Json *depths = member(update, "depths")) {
            object["depths"] = *depths;
            object.erase("surface");
            if (const Json *surface = member(update, "surface")) object["surface"] = *surface;
        }
        object["solidLink"] = update.at("next");
    }
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
