#include "model.hpp"

#include <algorithm>
#include <cmath>

#include "kerfkite/errors.hpp"
#include "sketch.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

namespace {

bool has_id(const Json &features, const std::string &id) {
    for (const Json &feature : features)
        if (feature.is_object() && feature.contains("id") && feature.at("id") == Json(id)) return true;
    return false;
}

std::string free_id(const Json &features, const std::string &stem) {
    int n = 1;
    while (has_id(features, stem + std::to_string(n))) ++n;
    return stem + std::to_string(n);
}

std::string shortened(const std::string &name) {  // to 64 bytes, never within a character
    size_t end = std::min<size_t>(64, name.size());
    while (end < name.size() && end > 0 && (static_cast<unsigned char>(name[end]) & 0xC0) == 0x80) --end;
    return name.substr(0, end);
}

const Json &features_of(const Json &model) {
    static const Json none = Json::array();
    const Json *features = member(model, "features");
    return features ? *features : none;
}

void check_room(const Json &model) {
    if (features_of(model).size() >= kMostFeatures) throw ValueError("A part may contain up to 64 features.");
}

Proposed appended(const Json &model, Json feature) {
    check_room(model);
    Proposed out{model, features_of(model).size()};
    out.model["features"].push_back(std::move(feature));
    return out;
}

void remap(Json &feature, const std::vector<int> &indices) {
    const size_t count = feature.at("points").size();
    Json curves, relations;
    if (const Json *given = member(feature, "curves")) curves = remap_curves(*given, indices, false);
    if (const Json *given = member(feature, "constraints")) relations = remap_relations(*given, count, indices);
    if (!curves.is_null()) feature["curves"] = std::move(curves);
    if (!relations.is_null()) feature["constraints"] = std::move(relations);
}

}  // namespace

Json empty_model() { return Json::parse(R"({"version":1,"parameters":{},"features":[]})"); }

Json lesson_model() {
    return Json::parse(R"({"version":1,"parameters":{"width":60},"features":[{"id":"plate","kind":"box","op":"add","size":["width",32,6]},
        {"id":"bore","kind":"cylinder","op":"cut","radius":4,"height":8,"origin":["width / 2",16,-1]}]})");
}

Json read_model(const Json *saved) {
    if (!saved || saved->is_null()) return empty_model();
    const Json *version = member(*saved, "version"), *features = member(*saved, "features"), *parameters = member(*saved, "parameters");
    bool sound = version && *version == Json(1) && features && features->is_array() && parameters && parameters->is_object();
    if (sound)
        for (const Json &feature : *features) sound = sound && feature.is_object();
    if (!sound) throw ValueError("Unsupported CAD project format.");
    return *saved;
}

bool parameter_name_free(const Json &model, const std::string &name) {
    const auto letter = [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
    if (name.empty() || name.size() > 32 || !letter(name[0])) return false;
    for (const char c : name)
        if (!letter(c) && !(c >= '0' && c <= '9') && c != '_') return false;
    return !model.at("parameters").contains(name);
}

Json new_feature(const std::string &kind, const Json &features) {
    static const Json kinds = Json::parse(R"({
        "box":{"size":[60,32,6]},
        "cylinder":{"radius":4,"height":8,"origin":[12,12,-1]},
        "sphere":{"radius":10},
        "loft":{"baseShape":"rectangle","baseWidth":36,"baseDepth":24,"topShape":"circle","topWidth":18,"topDepth":18,"height":16,"offset":[0,0],"origin":[20,15,0]},
        "extrude":{"height":8,"points":[[0,0],[30,0],[15,20]]},
        "revolve":{"angle":360,"points":[[4,0],[14,0],[10,18],[4,18]]}})");
    const Json *own = member(kinds, kind.c_str());
    if (!own) throw ValueError("Choose a feature type.");
    Json out = Json::parse(R"({"op":"add","origin":[0,0,0],"rotation":[0,0,0]})");
    out["id"] = free_id(features, kind);
    out["kind"] = kind;
    for (const auto &item : own->items()) out[item.key()] = item.value();
    return out;
}

Json new_pattern(const std::string &kind) {
    if (kind == "linear") return Json::parse(R"({"kind":"linear","count":3,"step":[10,0,0]})");
    if (kind == "polar") return Json::parse(R"({"kind":"polar","count":4,"angle":90,"center":[0,0,0]})");
    return Json();
}

Proposed with_script(const Json &model, const std::string &source, const Json &id, const std::string &name, const Json *overrides) {
    if (!id.is_null()) {
        const Json &features = features_of(model);
        for (size_t i = 0; i < features.size(); ++i)
            if (features.at(i).contains("id") && features.at(i).at("id") == id && features.at(i).contains("kind") && features.at(i).at("kind") == Json("script")) {
                Proposed out{model, i};
                out.model["features"].at(i)["source"] = source;
                return out;
            }
        throw ValueError("The scripted feature has been removed.");
    }
    Json feature = Json::object();
    feature["id"] = free_id(features_of(model), name.empty() ? "script" : shortened(name));
    feature["kind"] = "script";
    feature["op"] = "add";
    feature["source"] = source;
    if (overrides) feature["scriptParameters"] = *overrides;
    return appended(model, std::move(feature));
}

Proposed with_step(const Json &model, const std::string &content) {
    Json feature = Json::object();
    feature["id"] = free_id(features_of(model), "step");
    feature["kind"] = "step";
    feature["op"] = "add";
    feature["content"] = content;
    return appended(model, std::move(feature));
}

Proposed with_feature(const Json &model, Json feature) {
    if (!feature.is_object() || !feature.contains("kind") || !feature.at("kind").is_string()) throw ValueError("Supply a feature with its kind.");
    const Json *id = member(feature, "id");
    if (!id || !id->is_string() || has_id(features_of(model), id->get<std::string>()))
        feature["id"] = free_id(features_of(model), feature.at("kind").get<std::string>());
    return appended(model, std::move(feature));
}

void remove_point(Json &feature, size_t index) {
    const Json &points = feature.at("points");
    if (points.size() <= 3 || index >= points.size()) throw ValueError("A sketch needs at least three points.");
    std::vector<int> kept;
    for (size_t i = 0; i < points.size(); ++i)
        if (i != index) kept.push_back(static_cast<int>(i));
    Json next = feature;
    remap(next, kept);
    for (const char *key : {"points", "fillets"}) {
        if (!member(feature, key)) continue;
        Json row = Json::array();
        for (const int i : kept) row.push_back(feature.at(key).at(static_cast<size_t>(i)));
        next[key] = std::move(row);
    }
    feature = std::move(next);
}

void add_point(Json &feature) {
    std::vector<int> order;
    for (size_t i = 0; i < feature.at("points").size(); ++i) order.push_back(static_cast<int>(i));
    order.push_back(kNew);
    Json next = feature;
    remap(next, order);
    next["points"].push_back(Json::array({0, 10}));
    if (member(next, "fillets")) next["fillets"].push_back(0);
    feature = std::move(next);
}

void check_placement(const Json &mesh, double x, double y, Bed bed, double slack, const char *refusal) {
    const Json &b = mesh.at("bounds");
    const double width = b.at(3).get<double>() - b.at(0).get<double>(), height = b.at(4).get<double>() - b.at(1).get<double>();
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0 || y < 0 || x + width > bed.width + slack || y + height > bed.height + slack) throw ValueError(refusal);
}

int lesson_step(int step, const Json &model, const Json &mesh) {
    const Json *values = member(mesh, "parameters"), *width = values ? member(*values, "width") : nullptr;
    const bool wide = width && width->is_number() && width->get<double>() == 80;
    bool there = true;  // a bore that has been removed counts as enabled, as the web editor counts it
    for (const Json &feature : model.at("features"))
        if (feature.contains("id") && feature.at("id") == Json("bore")) there = !(feature.contains("enabled") && feature.at("enabled") == Json(false));
    if (step == 0 && wide) step = 1;
    if (step == 1 && wide && !there) step = 2;
    if (step == 2 && wide && there) step = 3;
    return step;
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
