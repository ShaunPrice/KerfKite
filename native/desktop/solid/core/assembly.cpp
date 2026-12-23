#include "assembly.hpp"

#include <cmath>

#include "kerfkite/errors.hpp"
#include "kerfkite/number_text.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

namespace {

bool is_text(const Json &object, const char *name, const std::string &value) {
    const Json *found = member(object, name);
    return found && *found == Json(value);
}

Json frame(const std::string &origin, const std::string &rotation) {
    Json out = Json::object();
    out["origin"] = read_vector(origin);
    out["rotation"] = read_vector(rotation);
    return out;
}

template <class Keep> Json kept(const Json &list, const Keep &keep) {
    Json out = Json::array();
    for (const Json &one : list)
        if (keep(one)) out.push_back(one);
    return out;
}

Json &part_in(Json &assembly, const std::string &id) {
    for (Json &part : assembly["parts"])
        if (is_text(part, "id", id)) return part;
    throw ValueError("Choose a part of the assembly.");
}

// Six significant digits, with the thousands apart.
std::string volume_text(double value) {
    if (!(value > 0)) return "0";
    const int whole = static_cast<int>(std::floor(std::log10(value))) + 1;
    const double unit = whole > 6 ? std::pow(10.0, whole - 6) : 1;
    std::string out;
    if (whole > 0) {
        out = text::fixed_exact(value / unit, std::max(0, 6 - whole));
    } else {
        const std::string digits = text::fixed_exact(value * std::pow(10.0, 6 - whole), 0);
        out = "0." + std::string(static_cast<size_t>(std::max(0, 6 - whole - static_cast<int>(digits.size()))), '0') + digits;
    }
    if (unit > 1) out = text::fixed_exact(std::floor(value / unit + 0.5) * unit, 0);
    size_t point = out.find('.');
    if (point != std::string::npos) {
        while (out.back() == '0') out.pop_back();
        if (out.back() == '.') out.pop_back();
    }
    point = std::min(out.find('.'), out.size());
    for (size_t i = point; i > 3; i -= 3) out.insert(i - 3, ",");
    return out;
}

}  // namespace

Json read_assembly(const Json *saved) {
    if (!saved || saved->is_null()) return Json::parse(R"({"version":1,"parts":[],"mates":[]})");
    const Json *version = member(*saved, "version"), *parts = member(*saved, "parts"), *mates = member(*saved, "mates");
    if (!version || *version != Json(1) || !parts || !parts->is_array() || !mates || !mates->is_array() ||
        (saved->contains("constraints") && !saved->at("constraints").is_array()))
        throw ValueError("Unsupported assembly document.");
    return *saved;
}

Json read_vector(const std::string &text) {
    Json out = Json::array();
    const std::string all = trimmed(text);
    const char *between = ", \t\r\n";
    for (size_t from = 0; from <= all.size();) {
        const size_t end = std::min(all.find_first_of(between, from), all.size());
        const double value = plain(Json(all.substr(from, end - from)));
        if (!std::isfinite(value) || out.size() == 3) throw ValueError("Enter three comma-separated numbers for each XYZ field.");
        out.push_back(number(value));
        if (end == all.size()) break;
        from = std::min(all.find_first_not_of(between, end), all.size());
    }
    if (out.size() != 3) throw ValueError("Enter three comma-separated numbers for each XYZ field.");
    return out;
}

std::string vector_text(const Json *values) {
    if (!values || !values->is_array()) return "0, 0, 0";
    std::string out;
    for (const Json &value : *values) out += (out.empty() ? "" : ", ") + value_text(value);
    return out;
}

const Json *part_of(const Json &assembly, const std::string &id) {
    for (const Json &part : assembly.at("parts"))
        if (is_text(part, "id", id)) return &part;
    return nullptr;
}

const Json *mate_of(const Json &assembly, const std::string &child) {
    for (const Json &mate : assembly.at("mates"))
        if (is_text(mate, "child", child)) return &mate;
    return nullptr;
}

void set_placement(Json &assembly, const std::string &id, const Placement &fields) {
    Json next = assembly;
    if (fields.parent.empty()) {
        const Json origin = read_vector(fields.origin), rotation = read_vector(fields.rotation);
        Json &part = part_in(next, id);
        part["origin"] = origin;
        part["rotation"] = rotation;
    }
    next["mates"] = kept(assembly.at("mates"), [&](const Json &mate) { return !is_text(mate, "child", id); });
    if (!fields.parent.empty()) {
        Json mate = Json::object();
        mate["parent"] = fields.parent;
        mate["child"] = id;
        mate["kind"] = fields.kind;
        mate["parentFrame"] = frame(fields.parent_origin, fields.parent_rotation);
        mate["childFrame"] = frame(fields.child_origin, fields.child_rotation);
        mate["offset"] = read_vector(fields.offset);
        mate["rotation"] = read_vector(fields.turn);
        next["mates"].push_back(std::move(mate));
    }
    assembly = std::move(next);
}

std::string add_part(Json &assembly, const Json &model) {
    if (assembly.at("parts").size() >= kMostParts) throw ValueError("An assembly may contain up to 24 parts.");
    int n = 1;
    while (part_of(assembly, "Part " + std::to_string(n))) ++n;
    Json part = Json::object();
    part["id"] = "Part " + std::to_string(n);
    part["model"] = model;
    assembly["parts"].push_back(part);
    return part.at("id").get<std::string>();
}

void rename_part(Json &assembly, const std::string &id, const std::string &wanted) {
    const std::string name = trimmed(wanted);
    if (name.empty() || (name != id && part_of(assembly, name))) throw ValueError("Choose a unique, nonempty part name.");
    part_in(assembly, id)["id"] = name;
    for (const char *list : {"mates", "constraints"}) {
        if (!member(assembly, list)) continue;
        for (Json &mate : assembly[list])
            for (const char *end : {"child", "parent"})
                if (is_text(mate, end, id)) mate[end] = name;
    }
}

void replace_geometry(Json &assembly, const std::string &id, const Json &model) { part_in(assembly, id)["model"] = model; }

void remove_part(Json &assembly, const std::string &id) {
    if (const Json *more = member(assembly, "constraints"))
        for (const Json &one : *more)
            if (is_text(one, "parent", id) || is_text(one, "child", id)) throw ValueError("Remove additional mates referencing this part before removing it.");
    for (const Json &mate : assembly.at("mates"))
        if (is_text(mate, "parent", id)) throw ValueError("Release this part\xe2\x80\x99s child mates before removing it.");
    assembly["parts"] = kept(Json(assembly.at("parts")), [&](const Json &part) { return !is_text(part, "id", id); });
    assembly["mates"] = kept(Json(assembly.at("mates")), [&](const Json &mate) { return !is_text(mate, "child", id); });
}

void add_relation(Json &assembly, const std::string &id, const Relation &fields) {
    Json relation = Json::object();
    relation["child"] = id;
    relation["parent"] = fields.other;
    relation["kind"] = fields.kind;
    relation["childFrame"] = frame(fields.own_origin, fields.own_rotation);
    relation["parentFrame"] = frame(fields.other_origin, fields.other_rotation);
    if (member(assembly, "constraints") && assembly.at("constraints").size() >= kMostMates) throw ValueError("Use up to 48 additional mates.");
    assembly["constraints"].push_back(std::move(relation));
}

void remove_relation(Json &assembly, size_t index) {
    Json left = Json::array();
    for (size_t i = 0; i < assembly.at("constraints").size(); ++i)
        if (i != index) left.push_back(assembly.at("constraints").at(i));
    assembly["constraints"] = std::move(left);
}

const char *freedom_of(const std::string &kind) {
    if (kind == "planar") return "Slide in X and Y and turn about Z. Both datum planes share a normal.";
    if (kind == "concentric") return "Slide along Z or turn about Z. The two datum Z axes coincide.";
    if (kind == "point") return "Turn about X, Y or Z. Both datum origins coincide.";
    return "Both frames coincide. Shift and turn are zero.";
}

std::string report_of(const Json &solved) {
    const auto pair = [](const Json &one, const char *between) {
        std::string out;
        for (const Json &part : one.at("parts")) out += (out.empty() ? "" : between) + part.get<std::string>();
        return out;
    };
    std::string overlaps, out;
    for (const Json &one : solved.at("interferences"))
        overlaps += (overlaps.empty() ? "" : ", ") + pair(one, " \xc3\x97 ") + " (" + volume_text(one.at("volume").get<double>()) + " mm\xc2\xb3)";
    out = overlaps.empty() ? "No interference detected." : "Interference: " + overlaps;
    for (const Json &one : solved.at("contacts")) out += " Contact: " + pair(one, " / ");
    return out;
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
