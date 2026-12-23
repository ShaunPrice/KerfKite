#include "values.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>

#include "kerfkite/decimal.hpp"
#include "kerfkite/number_text.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

Json number(double value) {
    if (std::fabs(value) < 9007199254740992.0 && std::floor(value) == value) return Json(static_cast<long long>(value));
    return Json(value);
}

std::string number_text(double value) {
    if (std::isnan(value)) return "NaN";
    if (value == 0) return "0";
    std::string out = value < 0 ? "-" : "";
    if (std::isinf(value)) return out + "Infinity";
    char digits[20];
    int point = 0;
    const int count = text::shortest_digits(std::fabs(value), digits, point);
    const std::string shown(digits, static_cast<size_t>(count));
    if (count <= point && point <= 21) return out + shown + std::string(static_cast<size_t>(point - count), '0');
    if (0 < point && point <= 21) return out + shown.substr(0, static_cast<size_t>(point)) + "." + shown.substr(static_cast<size_t>(point));
    if (-6 < point && point <= 0) return out + "0." + std::string(static_cast<size_t>(-point), '0') + shown;
    const int exponent = point - 1;
    return out + shown.substr(0, 1) + (count > 1 ? "." + shown.substr(1) : "") + "e" + (exponent < 0 ? "-" : "+") + number_text(std::abs(exponent));
}

std::string value_text(const Json &value) {
    if (value.is_string()) return value.get<std::string>();
    return value.is_number() ? number_text(value.get<double>()) : std::string();
}

double fixed(double value, int decimals) {
    // Half-way cases go up, where Python's rounding (rounded_exact) takes the even one.
    const double size = std::fabs(value), twice = 2 * std::pow(10.0, decimals), units = size * twice;
    double out = text::rounded_exact(size, decimals);
    if (units < 9007199254740992.0 && std::fmod(units, 2) == 1 && std::fma(size, twice, -units) == 0) out = (units + 1) / 2 / (twice / 2);
    return value < 0 && out != 0 ? -out : out;
}

std::string trimmed(const std::string &text) {
    const char *blank = " \t\r\n\f\v";
    const size_t from = text.find_first_not_of(blank);
    return from == std::string::npos ? std::string() : text.substr(from, text.find_last_not_of(blank) - from + 1);
}

bool is_number_text(const std::string &text) {
    double value = 0;
    return text::parse_double(text.data(), text.data() + text.size(), value);
}

bool driven(const Json &value) { return value.is_string() && !is_number_text(trimmed(value.get<std::string>())); }

double plain(const Json &value) {
    if (value.is_number()) return value.get<double>();
    const std::string text = value.is_string() ? trimmed(value.get<std::string>()) : std::string();
    double out = 0;
    return text::parse_double(text.data(), text.data() + text.size(), out) ? out : std::numeric_limits<double>::quiet_NaN();
}

Json typed(const std::string &text) {
    const std::string shown = trimmed(text);
    const double value = plain(Json(shown));
    return std::isfinite(value) ? number(value) : Json(shown);
}

std::string base64(const std::string &bytes) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const size_t left = bytes.size() - i;
        const auto byte = [&](size_t k) { return k < left ? static_cast<unsigned>(static_cast<unsigned char>(bytes[i + k])) : 0u; };
        const unsigned three = byte(0) << 16 | byte(1) << 8 | byte(2);
        out += alphabet[three >> 18];
        out += alphabet[three >> 12 & 63];
        out += left > 1 ? alphabet[three >> 6 & 63] : '=';
        out += left > 2 ? alphabet[three & 63] : '=';
    }
    return out;
}

P2 point(const Json &pair) { return {pair.at(0).get<double>(), pair.at(1).get<double>()}; }
Json point(const P2 &pair) { return Json::array({number(pair[0]), number(pair[1])}); }

std::array<double, 4> bounds(const Json &paths) {
    const double far = std::numeric_limits<double>::infinity();
    std::array<double, 4> box{far, far, -far, -far};
    for (const Json &path : paths)
        for (const Json &p : path) {
            const P2 at = point(p);
            box = {std::min(box[0], at[0]), std::min(box[1], at[1]), std::max(box[2], at[0]), std::max(box[3], at[1])};
        }
    return box;
}

const Json *member(const Json &object, const char *name) {
    if (!object.is_object()) return nullptr;
    const auto found = object.find(name);
    return found == object.end() || found->is_null() ? nullptr : &*found;
}

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite
