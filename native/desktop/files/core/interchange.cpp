#include "interchange.hpp"

#include <algorithm>
#include <cmath>

#include "kerfkite/errors.hpp"
#include "script_text.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

const Json kNone = Json::array();

const Json &list(const Json &from, const char *name) {
    const Json *found = member(from, name);
    return found && found->is_array() ? *found : kNone;
}

std::string word(const Json *value) {  // String(value ?? '')
    if (!value || value->is_null()) return std::string();
    return value->is_string() ? value->get<std::string>() : value->is_number() ? number_text(value->get<double>()) : value->dump();
}

struct Wanted {
    std::string key;
    const Json *layer;  // null: only named by an object
};

// The draft's layers, and after them those its objects name that it does not list.
std::vector<Wanted> wanted(const Json &draft) {
    std::vector<Wanted> out;
    for (const Json &layer : list(draft, "layers")) out.push_back({word(member(layer, "key")), &layer});
    for (const Json &object : list(draft, "objects")) {
        const std::string key = word(member(object, "sourceLayer"));
        if (std::none_of(out.begin(), out.end(), [&](const Wanted &each) { return each.key == key; })) out.push_back({key, nullptr});
    }
    return out;
}

bool is(const Json *value, bool wanted) { return value && value->is_boolean() && value->get<bool>() == wanted; }

bool head(const Json *mode) { return is_text(mode, "laser") || is_text(mode, "router") || is_text(mode, "knife") || is_text(mode, "pen"); }

}  // namespace

Json layer_rows(const Json &extras) {
    const Json *rows = member(extras, "designLayers");
    if (rows && rows->is_array() && !rows->empty()) return *rows;
    return Json::parse(R"([{"id":"default","name":"Default","color":"#176a9a","visible":true,"output":true,"settings":{}}])");
}

size_t draft_layers(const Json &draft, const Json &extras) {
    const size_t more = wanted(draft).size();
    if (layer_rows(extras).size() + more > 64) throw ValueError("Adding these layers would exceed the 64-layer limit. Open a new project or import fewer layers.");
    return more;
}

Json new_layer(const std::string &id, const std::string &given, const std::string &color, bool visible, Json settings) {
    const std::string name = trimmed(first_units(given, 80));
    if (name.empty()) throw ValueError("Layer name must contain 1\xE2\x80\x93" "80 characters.");
    if (color.size() != 7 || color[0] != '#' || color.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) throw ValueError("Choose a valid layer colour.");
    if (!settings.is_object()) throw ValueError("Invalid layer settings.");
    Json row = Json::object();
    row["id"] = id;
    row["name"] = name;
    row["color"] = color;
    row["visible"] = visible;
    row["output"] = false;  // nothing is cut until the layer has been reviewed and turned on
    row["settings"] = std::move(settings);
    return row;
}

void check_size(const Json &objects, const std::string &message) {
    size_t paths = 0, points = 0;
    for (const Json &object : objects) {
        paths += object.at("paths").size();
        for (const Json &path : object.at("paths")) {
            points += path.size();
            for (const Json &p : path)
                for (const Json &v : p)
                    if (!v.is_number() || !std::isfinite(v.get<double>()) || std::fabs(v.get<double>()) > 2000) throw ValueError(message);
        }
    }
    if (objects.size() > 1000 || paths > 3000 || points > 100000) throw ValueError(message);
}

void add_draft(Json &objects, Json &settings, Json &extras, const Json &draft, const std::vector<std::string> &ids) {
    draft_layers(draft, extras);
    const std::vector<Wanted> layers = wanted(draft);
    Json rows = layer_rows(extras);
    for (size_t i = 0; i < layers.size(); ++i) {
        const Json *from = layers[i].layer;
        const std::string name = from ? word(member(*from, "name")) : layers[i].key.empty() ? "Imported artwork" : layers[i].key;
        const std::string color = from ? word(member(*from, "color")) : std::string();
        const Json *own = from ? member(*from, "settings") : nullptr;
        rows.push_back(new_layer(ids.at(i), name.empty() ? "Imported layer" : name, color.empty() ? "#176a79" : color, !from || !is(member(*from, "visible"), false),
                                 own && !own->is_null() ? *own : Json::object()));
    }
    const bool was_empty = objects.empty();
    for (const Json &object : list(draft, "objects")) {
        const std::string key = word(member(object, "sourceLayer"));
        const size_t place = static_cast<size_t>(std::find_if(layers.begin(), layers.end(), [&](const Wanted &each) { return each.key == key; }) - layers.begin());
        Json made = object;
        made.erase("sourceLayer");
        made["designLayerId"] = ids.at(place);
        if (layers[place].layer && is(member(*layers[place].layer, "output"), false)) made["output"] = false;
        objects.push_back(std::move(made));
    }
    check_size(objects, "Imported drawing exceeds Studio project limits");
    Json setups = list(extras, "importSetups");
    for (const Json &device : list(draft, "devices")) {
        Json one = device;
        one["kind"] = "device";
        setups.push_back(std::move(one));
    }
    const Json *mode = member(draft, "mode");
    for (const Json &preset : list(draft, "presets")) {
        Json one = preset;
        if (word(member(one, "mode")).empty()) one["mode"] = mode ? *mode : Json();
        one["kind"] = "preset";
        setups.push_back(std::move(one));
    }
    if (setups.size() > 4000) throw ValueError("Project setup library exceeds 4,000 entries");
    if (was_empty && !list(draft, "objects").empty() && head(mode)) settings["mode"] = *mode;
    extras["importSetups"] = std::move(setups);
    extras["designLayers"] = std::move(rows);
}

std::string setup_text(const Json &setup) {
    if (is_text(member(setup, "kind"), "device")) return word(member(setup, "width")) + " \xC3\x97 " + word(member(setup, "height")) + " mm work area";
    std::string out = word(member(setup, "mode"));
    const Json *settings = member(setup, "settings");
    if (settings && settings->is_object())
        for (const auto &item : settings->items()) out += (out.empty() ? "" : " \xC2\xB7 ") + item.key() + " " + word(&item.value());
    return out;
}

void apply_setup(Json &settings, const Json &setup) {
    if (is_text(member(setup, "kind"), "device")) {
        const Json *w = member(setup, "width"), *h = member(setup, "height");
        const auto good = [](const Json *v) { return v && v->is_number() && v->get<double>() >= 1 && v->get<double>() <= 2000; };
        if (!good(w) || !good(h)) throw ValueError("Invalid work area");
        settings["width"] = *w;
        settings["height"] = *h;
        return;
    }
    const Json *own = member(setup, "settings");
    for (const char *name : {"feed", "power", "passes", "operation", "interval", "hatch_angle", "crosshatch", "knife_offset", "depth", "step", "plunge"}) {
        const Json *value = own ? member(*own, name) : nullptr;
        if (!value || value->is_null()) continue;
        if (std::string(name) == "operation" ? !value->is_string() : !value->is_number()) throw ValueError("This set-up holds a value that cannot be used: " + std::string(name));
        settings[name] = *value;
    }
    if (head(member(setup, "mode"))) settings["mode"] = *member(setup, "mode");
}

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
