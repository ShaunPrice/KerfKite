#include "macros.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>

#include "../../../core/src/python_text.hpp"
#include "commands.hpp"
#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace workbench {

namespace {

const char *kFormat = "kerfkite-cad-macros";
constexpr size_t kEntries = 100, kName = 64;

[[noreturn]] void refuse(const std::string &what) { throw ValueError(what); }

// Characters as the web editor counts them: UTF-16 units.
size_t units(const std::string &text) {
    size_t out = 0;
    for (const auto &c : kerfkite::detail::code_points(text)) out += c.code > 0xffff ? 2 : 1;
    return out;
}
std::string first_units(const std::string &text, size_t count) {
    size_t used = 0;
    for (const auto &c : kerfkite::detail::code_points(text)) {
        used += c.code > 0xffff ? 2 : 1;
        if (used > count) return text.substr(0, c.begin);
    }
    return text;
}

bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

bool parameter_name(const std::string &name) {
    // The CAD script's own words, and names the web editor cannot hold as a member.
    static const std::set<std::string> reserved = {"true", "false", "PI", "if", "else", "module", "function", "for", "children", "__proto__", "constructor", "__defineGetter__",
                                                   "__defineSetter__", "hasOwnProperty", "__lookupGetter__", "__lookupSetter__", "isPrototypeOf", "propertyIsEnumerable",
                                                   "toString", "valueOf", "toLocaleString"};
    return !name.empty() && name.size() <= 40 && letter(name[0]) && !reserved.count(name) &&
           std::all_of(name.begin(), name.end(), [](char c) { return letter(c) || (c >= '0' && c <= '9'); });
}

const std::string &name_of(const Json &macro) { return macro.at("name").get_ref<const std::string &>(); }

const struct {
    const char *name, *kind, *parameters, *source;
} kStarters[] = {
    {"Drawing frame", "commands", R"({"width":60,"height":30})", "rect {width} {height}\nfit drawing"},
    {"Fastener layout", "commands", R"({"radius":2,"left":8,"right":52,"bottom":8,"top":28})",
     "circle {radius} {left} {bottom}\ncircle {radius} {right} {bottom}\ncircle {radius} {right} {top}\ncircle {radius} {left} {top}\nfit drawing"},
    {"Drilled spacer", "scad", R"({"outer":18,"bore":6,"height":8})",
     "$fn = 64;\ndifference() {\n  cylinder(d=outer, h=height);\n  translate([0,0,-1]) cylinder(d=bore, h=height+2);\n}"},
    {"Rounded tag", "scad", R"({"width":60,"height":24,"corner":4,"hole":5})",
     "$fn = 48;\ndifference() {\n  hull()\n    for (x=[corner,width-corner], y=[corner,height-corner])\n      translate([x,y]) circle(r=corner);\n"
     "  translate([2*corner,height/2]) circle(d=hole);\n}"},
    {"Mounting plate", "scad", R"({"width":70,"length":40,"thickness":5,"margin":7,"bore":4})",
     "$fn = 48;\ndifference() {\n  cube([width,length,thickness]);\n  for (x=[margin,width-margin], y=[margin,length-margin])\n"
     "    translate([x,y,-1]) cylinder(h=thickness+2, d=bore);\n}"},
    {"Flanged bushing", "scad", R"({"body":14,"flange":22,"bore":8,"length":16,"lip":3})",
     "$fn = 64;\ndifference() {\n  union() {\n    cylinder(d=body, h=length);\n    cylinder(d=flange, h=lip);\n  }\n  translate([0,0,-1]) cylinder(d=bore, h=length+2);\n}"},
    {"Slotted panel", "scad", R"({"width":80,"height":40,"slots":4,"slot_length":34,"slot_width":3})",
     "$fn = 32;\ndifference() {\n  square([width,height]);\n  for (i=[1:slots])\n    hull()\n      for (x=[(width-slot_length+slot_width)/2,(width+slot_length-slot_width)/2])\n"
     "        translate([x,i*height/(slots+1)]) circle(d=slot_width);\n}"},
};

// A macro that an earlier import gave a number because its name was taken.
bool imported_copy(const Json &entry, const Json &candidate) {
    const std::string &name = name_of(candidate);
    const size_t open = name.rfind(" (");
    if (open == std::string::npos || name.back() != ')') return false;
    const std::string number = name.substr(open + 2, name.size() - open - 3);
    if (number.empty() || number[0] == '0' || number == "1" || !std::all_of(number.begin(), number.end(), [](char c) { return c >= '0' && c <= '9'; })) return false;
    const std::string suffix = name.substr(open);
    return lower(name) == lower(first_units(name_of(entry), kName - suffix.size()) + suffix) && same_macro(candidate, entry);
}

}  // namespace

Json validate_parameters(const Json &parameters) {
    if (!parameters.is_object() || parameters.size() > kMacroParameters) refuse("Use up to 32 named numeric parameters.");
    for (const auto &item : parameters.items()) {
        const std::string name(item.key());
        if (!parameter_name(name))
            refuse("Invalid parameter name “" + name + "”. Use 1–40 letters, digits or underscores, starting with a letter or underscore.");
        if (!item.value().is_number() || !std::isfinite(item.value().get<double>()) || std::fabs(item.value().get<double>()) > 100000)
            refuse("Enter a finite value from −100000 to 100000 for " + name + ".");
    }
    return parameters;
}

Json validate_macro(const Json &macro) {
    const auto member = [&](const char *name) -> const Json * { return macro.is_object() && macro.contains(name) ? &macro.at(name) : nullptr; };
    const Json *given = member("name"), *kind = member("kind"), *source = member("source"), *parameters = member("parameters");
    if (!given || !given->is_string()) refuse("Each macro needs a name.");
    const std::string whole = given->get<std::string>();
    const std::string name = kerfkite::detail::python_strip(whole, kerfkite::detail::code_points(whole));
    if (name.empty() || units(name) > kName || std::any_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f || c == '='; }))
        refuse("Use a macro name of 1–64 characters without controls or an equals sign.");
    if (!kind || (*kind != Json("commands") && *kind != Json("scad"))) refuse("Select a command sequence or OpenSCAD-style model.");
    if (!source || !source->is_string() || words_of(source->get<std::string>()).empty() || source->get<std::string>().size() > kMacroSource)
        refuse("Enter macro source of up to 64 KiB.");
    Json out = Json::object();
    out["name"] = name;
    out["kind"] = *kind;
    out["source"] = *source;
    out["parameters"] = validate_parameters(parameters ? *parameters : Json());
    return out;
}

Json validate_library(const Json &file) {
    const auto is = [&](const char *name, const Json &value) { return file.is_object() && file.contains(name) && file.at(name) == value; };
    if (!is("format", Json(kFormat)) || !is("version", Json(1)) || !file.contains("macros") || !file.at("macros").is_array())
        refuse("Choose a KerfKite CAD macro library (JSON, version 1).");
    if (file.at("macros").size() > kEntries) refuse("The library supports up to 100 macros.");
    Json out = Json::array();
    std::set<std::string> names;
    for (const Json &macro : file.at("macros")) {
        out.push_back(validate_macro(macro));
        names.insert(lower(name_of(out.at(out.size() - 1))));
    }
    if (names.size() != out.size()) refuse("Every macro in the file needs a unique name.");
    return out;
}

Json parse_library(const std::string &text) {
    if (text.size() > kMacroFile) refuse("Macro libraries must fit within 1 MiB.");
    const Json parsed = Json::parse(text, nullptr, false);
    if (parsed.is_discarded()) refuse("The macro library contains invalid JSON.");
    return validate_library(parsed);
}

Json package_macros(const Json &macros) {
    Json file = Json::object();
    file["format"] = kFormat;
    file["version"] = 1;
    file["macros"] = macros;
    file["macros"] = validate_library(file);
    if (file.dump().size() > kMacroFile) refuse("The combined library exceeds 1 MiB.");
    return file;
}

Json starter_macros() {
    Json out = Json::array();
    for (const auto &each : kStarters) {
        Json macro = Json::object();
        macro["name"] = each.name;
        macro["kind"] = each.kind;
        macro["source"] = each.source;
        macro["parameters"] = Json::parse(each.parameters);
        out.push_back(validate_macro(macro));
    }
    return out;
}

bool same_macro(const Json &a, const Json &b) { return a.at("kind") == b.at("kind") && a.at("source") == b.at("source") && a.at("parameters") == b.at("parameters"); }

const Json *find_macro(const Json &macros, const std::string &name) {
    for (const Json &macro : macros)
        if (lower(name_of(macro)) == lower(name)) return &macro;
    return nullptr;
}

std::string unique_name(const std::string &base, const Json &macros) {
    if (!find_macro(macros, base)) return base;
    for (int i = 2;; ++i) {
        const std::string suffix = " (" + plain(i, 0) + ")", name = first_units(base, kName - suffix.size()) + suffix;
        if (!find_macro(macros, name)) return name;
    }
}

Json merge_macros(const Json &macros, const Json &incoming) {
    Json entries = macros, added = Json::array();
    for (const Json &entry : incoming) {
        const Json *existing = find_macro(entries, name_of(entry));
        if (existing && (same_macro(entry, *existing) || std::any_of(entries.begin(), entries.end(), [&](const Json &each) { return imported_copy(entry, each); }))) continue;
        Json candidate = entry;
        candidate["name"] = unique_name(name_of(entry), entries);
        entries.push_back(candidate);
        added.push_back(std::move(candidate));
    }
    Json out = Json::object();
    out["macros"] = std::move(entries);
    out["added"] = std::move(added);
    return out;
}

Json with_values(const Json &macro, const Json &values) {
    Json out = macro;
    const Json checked = validate_parameters(values);
    for (const auto &item : checked.items()) {
        const std::string name(item.key());
        if (!macro.at("parameters").contains(name)) refuse("Unknown parameter “" + name + "” for " + name_of(macro) + ".");
        out["parameters"][name] = item.value();
    }
    return out;
}

}  // namespace workbench
}  // namespace desktop
}  // namespace kerfkite
