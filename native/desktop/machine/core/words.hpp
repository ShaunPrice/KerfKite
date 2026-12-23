// Numbers and text as the web editor writes them, for the machine part's calculations. No Qt here.
#ifndef KERFKITE_DESKTOP_MACHINE_WORDS_HPP
#define KERFKITE_DESKTOP_MACHINE_WORDS_HPP

#include <cmath>
#include <string>

#include "kerfkite/errors.hpp"
#include "kerfkite/json.hpp"
#include "kerfkite/number_text.hpp"

namespace kerfkite {
namespace desktop {
namespace machine {

// Number.toFixed: a value exactly half way goes away from zero.
inline std::string fixed(double value, int decimals) {
    const double scale = kerfkite::text::scale_of(decimals), size = std::fabs(value), scaled = size * scale;
    if (value == 0) value = 0;
    if (std::fma(size, scale, -scaled) == 0 && scaled - std::floor(scaled) == 0.5) value = std::copysign((std::floor(scaled) + 1) / scale, value);
    return kerfkite::text::fixed_exact(value, decimals);
}

// Number(value.toFixed(decimals))
inline double rounded(double value, int decimals) { return Json::parse(fixed(value, decimals)).get<double>(); }

// A whole number without its point, as a project file holds it.
inline Json plain(double value) {
    return std::isfinite(value) && value == std::floor(value) && std::fabs(value) < 1e15 ? Json(static_cast<long long>(value)) : Json(value);
}
inline std::string words(double value) { return plain(value).dump(); }

inline double number(double value, const char *label, double low, double high) {
    if (!std::isfinite(value) || value < low || value > high) throw ValueError(std::string(label) + " must be between " + words(low) + " and " + words(high));
    return value;
}

inline std::string trimmed(const std::string &text) {
    const char *space = " \t\r\n\v\f";
    const size_t from = text.find_first_not_of(space);
    return from == std::string::npos ? std::string() : text.substr(from, text.find_last_not_of(space) - from + 1);
}

// Characters as the web editor counts them (UTF-16 units).
inline size_t length(const std::string &text) {
    size_t units = 0;
    for (const char c : text) {
        const unsigned char byte = static_cast<unsigned char>(c);
        if ((byte & 0xC0) != 0x80) units += byte >= 0xF0 ? 2 : 1;
    }
    return units;
}

inline const Json *find(const Json &object, const char *name) {
    if (!object.is_object()) return nullptr;
    const auto found = object.find(name);
    return found == object.end() ? nullptr : &*found;
}
inline std::string text_of(const Json &object, const char *name) {
    const Json *found = find(object, name);
    return found && found->is_string() ? found->get<std::string>() : std::string();
}

}  // namespace machine
}  // namespace desktop
}  // namespace kerfkite

#endif
