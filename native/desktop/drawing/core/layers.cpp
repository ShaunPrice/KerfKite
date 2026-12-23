#include "layers.hpp"

#include <algorithm>
#include <set>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

bool valid_id(const Json *id) {
    if (!id || !id->is_string()) return false;
    const std::string &text = id->get_ref<const std::string &>();
    return !text.empty() && text.size() <= 80 && std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    });
}

bool valid_color(const Json *color) {
    if (!color || !color->is_string()) return false;
    const std::string &text = color->get_ref<const std::string &>();
    return text.size() == 7 && text[0] == '#' && text.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos;
}

}  // namespace

std::string trimmed(const std::string &text) {
    static const char *const spaces[] = {" ",            "\t",           "\n",           "\v",           "\f",           "\r",           "\xc2\xa0",     "\xe1\x9a\x80", "\xe2\x80\x80",
                                         "\xe2\x80\x81", "\xe2\x80\x82", "\xe2\x80\x83", "\xe2\x80\x84", "\xe2\x80\x85", "\xe2\x80\x86", "\xe2\x80\x87", "\xe2\x80\x88", "\xe2\x80\x89",
                                         "\xe2\x80\x8a", "\xe2\x80\xa8", "\xe2\x80\xa9", "\xe2\x80\xaf", "\xe2\x81\x9f", "\xe3\x80\x80", "\xef\xbb\xbf"};
    size_t first = 0, last = text.size();
    for (bool more = true; more;) {
        more = false;
        for (const std::string space : spaces) {
            if (last - first >= space.size() && text.compare(first, space.size(), space) == 0) first += space.size(), more = true;
            if (last - first >= space.size() && text.compare(last - space.size(), space.size(), space) == 0) last -= space.size(), more = true;
        }
    }
    return text.substr(first, last - first);
}

size_t text_length(const std::string &text) {
    size_t out = 0;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if ((byte & 0xc0) != 0x80) out += byte >= 0xf0 ? 2 : 1;
    }
    return out;
}

Json captured_settings(const Json &settings) {
    Json out = Json::object();
    for (const char *name : layer_settings())
        if (const Json *value = member(settings, name)) out[name] = *value;
    return out;
}

Json checked_layers(const Json &rows) {
    if (!rows.is_array() || rows.empty() || rows.size() > 64) throw ValueError("Use 1\xe2\x80\x93" "64 design layers.");
    std::set<std::string> ids;
    Json out = Json::array();
    for (const Json &row : rows) {
        const Json *id = member(row, "id"), *name = member(row, "name"), *visible = member(row, "visible"), *output = member(row, "output"), *settings = member(row, "settings");
        if (!valid_id(id) || !ids.insert(id->get<std::string>()).second) throw ValueError("Invalid or duplicate layer ID.");
        if (!name || !name->is_string() || trimmed(name->get<std::string>()).empty() || text_length(name->get<std::string>()) > 80)
            throw ValueError("Layer name must contain 1\xe2\x80\x93" "80 characters.");
        if (!valid_color(member(row, "color"))) throw ValueError("Choose a valid layer colour.");
        if (!visible || !visible->is_boolean() || !output || !output->is_boolean() || !settings || !settings->is_object()) throw ValueError("Invalid layer settings.");
        Json kept = row;
        kept["name"] = trimmed(name->get<std::string>());
        kept["settings"] = captured_settings(*settings);
        out.push_back(std::move(kept));
    }
    if (!ids.count("default")) throw ValueError("The Default layer is required.");
    return out;
}

const Json &layer_of(const Json &object, const Json &rows) {
    const Json *id = member(object, "designLayerId"), *fallback = nullptr;
    for (const Json &row : rows) {
        if (id && row.at("id") == *id) return row;
        if (row.at("id") == Json("default")) fallback = &row;
    }
    return *fallback;
}

size_t layer_index(const Json &rows, const std::string &id) {
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows.at(i).at("id") == Json(id)) return i;
    throw ValueError("Layer not found");
}

}  // namespace desktop
}  // namespace kerfkite
