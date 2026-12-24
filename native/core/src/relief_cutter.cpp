#include "relief_cutter.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "kerfkite/cam.hpp"
#include "project.hpp"

namespace kerfkite {

using json = Json;

namespace {

constexpr double kSame = 0.01;  // mm: finer than cutters are ground, and than 1/8 inch is often typed

struct Cutter {
    double diameter = 0;
    std::string shape;  // empty: not said
    double angle = 60;  // of a V bit
};

// How far a cutter's edge is above its tip, at this distance from its axis.
double rise(const Cutter &cutter, double radius) {
    const double whole = cutter.diameter / 2;
    if (cutter.shape == "ball") return whole - std::sqrt(std::max(0.0, whole * whole - radius * radius));
    if (cutter.shape == "v") return radius / std::tan(cutter.angle * std::acos(-1.0) / 360);
    return 0;
}

// Whether `now` takes away anything that `made` would leave, with their tips at the same place. Both edges start at the tip
// and a ball's bends upwards, so a V bit that is not below it at its own rim is not below it anywhere.
bool reaches_further(const Cutter &now, const Cutter &made) {
    if (now.diameter > made.diameter + kSame) return true;
    if (now.shape.empty() || made.shape != "ball" || now.shape == "ball") return false;
    return rise(now, now.diameter / 2) < rise(made, now.diameter / 2) - kSame;
}

std::string name_of(const Cutter &cutter) {
    char size[40];
    std::snprintf(size, sizeof size, "%.3f", cutter.diameter);
    std::string out = size;
    out.erase(out.find_last_not_of('0') + 1);
    if (out.back() == '.') out.pop_back();
    return std::string(cutter.shape == "ball" ? "ball-nose cutter" : cutter.shape == "flat" ? "flat end mill" : cutter.shape == "v" ? "V bit" : "cutter") + " of " + out + " mm";
}

double size_of(const json *value) { return value && value->is_number() ? value->get<double>() : 0; }
std::string word_of(const json *value) { return value && value->is_string() ? value->get<std::string>() : std::string(); }

}  // namespace

CutterCheck relief_cutter(const Json &operation) {
    CutterCheck out;
    const json *given = detail::get(operation, "relief_cutter");
    if (!given || !given->is_object()) return out;
    Cutter made, now;
    made.diameter = size_of(detail::get(*given, "diameter"));
    made.shape = word_of(detail::get(*given, "shape"));
    if (!std::isfinite(made.diameter) || made.diameter <= 0 || (made.shape != "ball" && made.shape != "flat")) return out;
    const json *diameter = detail::get(operation, "tool_diameter");
    now.diameter = diameter ? detail::number(diameter, "Tool diameter", 0.01, 100, "0.01", "100") : 3.175;
    now.shape = word_of(detail::get(operation, "tool_shape"));
    if (const double angle = size_of(detail::get(operation, "v_angle")); angle >= 10 && angle <= 170) now.angle = angle;
    out.too_deep = reaches_further(now, made);
    if (!out.too_deep && std::fabs(now.diameter - made.diameter) <= kSame && (now.shape.empty() || now.shape == made.shape)) return out;
    own_rule("a relief that is cut with another cutter than it was worked out for");
    out.warning = "This relief was worked out for a " + name_of(made) + ", and the job cuts it with a " + name_of(now) + ". " +
                  (out.too_deep ? "That would cut too deep: make the relief again for the cutter you use, or change the cutter back."
                                : "That would leave ridges or stock standing: make the relief again for the cutter you use.");
    return out;
}

}  // namespace kerfkite
