#include "materials.hpp"

#include <algorithm>
#include <cmath>
#include <set>

#include "kerfkite/errors.hpp"
#include "values.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

extern const char *const MATERIALS_JSON[];  // materials_data.cpp

namespace {

const char *kFormat = "kerfkite-material-samples/1";

bool text_up_to(const Json *value, size_t most) { return value && value->is_string() && length_of(value->get_ref<const std::string &>()) <= most; }

// An ISO 8601 date, alone or with a time and its zone, as the notebook writes it.
bool date_like(const std::string &text) {
    const std::string shape = "dddd-dd-ddTdd:dd:dd";
    if (text.size() != 10 && text.size() < shape.size() + 1) return false;
    for (size_t i = 0; i < std::min(text.size(), shape.size()); ++i)
        if (shape[i] == 'd' ? text[i] < '0' || text[i] > '9' : text[i] != shape[i]) return false;
    const auto two = [&text](size_t at) { return (text[at] - '0') * 10 + text[at + 1] - '0'; };
    if (two(5) < 1 || two(5) > 12 || two(8) < 1 || two(8) > 31) return false;
    if (text.size() == 10) return true;
    if (two(11) > 23 || two(14) > 59 || two(17) > 59) return false;
    size_t at = shape.size();
    if (text[at] == '.')
        for (++at; at < text.size() && text[at] >= '0' && text[at] <= '9';) ++at;
    const std::string zone = text.substr(at);
    return zone == "Z" || (zone.size() == 6 && (zone[0] == '+' || zone[0] == '-') && zone[3] == ':');
}

}  // namespace

const Json &catalogue() {
    static const Json all = [] {
        std::string text;
        for (const char *const *line = MATERIALS_JSON; *line; ++line) text += *line;
        return Json::parse(text);
    }();
    return all;
}

const Json *entry_of(const Json &list, const std::string &id) {
    for (const Json &each : list)
        if (words(each, "id") == id) return &each;
    return nullptr;
}

Assessment assess(const Json &material, const std::string &tool, const std::string &operation) {
    const Json &entry = material.at("tools").at(tool);
    const Json *detail = member(entry.at("operations"), operation.c_str());
    const std::string advice = detail ? words(*detail, "advice") : std::string();
    return {&entry, detail ? words(*detail, "status") : words(entry, "status"), advice.empty() ? words(entry, "summary") : advice};
}

Json checked_sample(const Json &row) {
    const Json *tool = entry_of(catalogue().at("tools"), words(row, "tool")), *id = member(row, "id"), *thickness = member(row, "thickness");
    const std::string result = words(row, "result");
    const auto plain = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'; };
    const bool sound = tool && entry_of(tool->at("operations"), words(row, "operation")) && entry_of(catalogue().at("materials"), words(row, "material")) &&
                       text_up_to(id, 64) && !words(row, "id").empty() &&
                       [&] {
                           const std::string text = words(row, "id");
                           return std::all_of(text.begin(), text.end(), plain);
                       }() &&
                       date_like(words(row, "date")) && (result == "pass" || result == "adjust" || result == "reject") &&
                       text_up_to(member(row, "stock"), 100) && text_up_to(member(row, "notes"), 1000) && !trimmed(words(row, "notes")).empty() &&
                       text_up_to(member(row, "settings"), 300) && thickness &&
                       (thickness->is_null() || (thickness->is_number() && std::isfinite(thickness->get<double>()) && thickness->get<double>() > 0));
    if (!sound) throw ValueError("A sample has missing or invalid values.");
    Json out = Json::object();
    for (const char *name : {"id", "date", "material", "tool", "operation", "stock", "thickness", "settings", "result", "notes"}) out[name] = row.at(name);
    return out;
}

void save_sample(Json &samples, const Json &sample, const Json &was) {
    const Json row = checked_sample(sample);
    if (!samples.is_array()) samples = Json::array();
    if (was.is_null()) {
        if (samples.size() >= SAMPLES) throw ValueError("Notebook full. Export a backup and remove old samples.");
        samples.push_back(row);
        return;
    }
    for (Json &each : samples)
        if (each == was) {
            each = row;
            return;
        }
    throw ValueError("This sample changed in another window. Reopen it to edit.");
}

size_t import_samples(Json &samples, const Json &file) {
    const Json *given = member(file, "samples");
    if (!is_text(member(file, "format"), kFormat) || !given || !given->is_array() || given->size() > SAMPLES)
        throw ValueError("Choose a KerfKite materials notebook with up to 1,000 samples.");
    if (!samples.is_array()) samples = Json::array();
    std::set<std::string> there;
    for (const Json &each : samples) there.insert(words(each, "id"));
    // Of two with the same name in the file the last stands, in the first one's place.
    Json fresh = Json::array();
    for (const Json &each : *given) {
        const Json row = checked_sample(each);
        if (there.count(words(row, "id"))) continue;
        const auto same = std::find_if(fresh.begin(), fresh.end(), [&](const Json &other) { return other.at("id") == row.at("id"); });
        if (same != fresh.end())
            *same = row;
        else
            fresh.push_back(row);
    }
    if (samples.size() + fresh.size() > SAMPLES) throw ValueError("Import would exceed the notebook limit of 1,000 samples.");
    for (const Json &each : fresh) samples.push_back(each);
    return fresh.size();
}

Json notebook_file(const Json &samples) {
    Json out = Json::object();
    out["format"] = kFormat;
    out["samples"] = samples.is_array() ? samples : Json::array();
    return out;
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
