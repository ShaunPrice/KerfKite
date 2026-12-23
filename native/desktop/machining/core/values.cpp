#include "values.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "kerfkite/decimal.hpp"
#include "kerfkite/number_text.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

const Json *member(const Json &object, const char *name) {
    if (!object.is_object()) return nullptr;
    const auto found = object.find(name);
    return found == object.end() ? nullptr : &*found;
}

bool truthy(const Json *value) {
    if (!value || value->is_null()) return false;
    if (value->is_boolean()) return value->get<bool>();
    if (value->is_number()) return value->get<double>() != 0;
    return !value->is_string() || !value->get_ref<const std::string &>().empty();
}

bool is_text(const Json *value, const char *text) { return value && value->is_string() && value->get_ref<const std::string &>() == text; }

std::string words(const Json &object, const char *name, const std::string &fallback) {
    const Json *found = member(object, name);
    return found && found->is_string() ? found->get<std::string>() : fallback;
}

double round_half_up(double value) {
    const double below = std::floor(value);
    return value - below >= 0.5 ? below + 1 : below;
}

double hypotenuse(double a, double b) {
    a = std::fabs(a);
    b = std::fabs(b);
    const double most = std::max(a, b);
    if (most == 0) return 0;
    if (std::isinf(most)) return most;
    double sum = 0, lost = 0;
    for (const double each : {a / most, b / most}) {
        const double term = each * each - lost, next = sum + term;
        lost = (next - sum) - term;
        sum = next;
    }
    return std::sqrt(sum) * most;
}

std::string fixed(double value, int decimals) {
    // The core rounds a tie to the even digit; toFixed takes the larger.
    double unit = 1;
    for (int i = 0; i < decimals; ++i) unit *= 10;
    const double twice = value * (2 * unit);
    const bool tie = std::fabs(twice) < 9e15 && std::fma(value, 2 * unit, -twice) == 0 && std::fmod(std::fabs(twice), 2) == 1;
    std::string out = text::fixed_exact(tie ? std::copysign((std::fabs(twice) + 1) / 2 / unit, value) : value, decimals);
    // Nothing is left of a small negative but its sign, which toFixed writes and an operator need not see.
    if (out[0] == '-' && out.find_first_not_of("-0.") == std::string::npos) out.erase(0, 1);
    return out;
}

double to_places(double value, int decimals) { return number_from(fixed(value, decimals)); }

std::string number_text(double value) {
    if (std::isnan(value)) return "NaN";
    if (std::isinf(value)) return value < 0 ? "-Infinity" : "Infinity";
    if (value == 0) return "0";
    char digits[17];
    int point = 0;  // of the digits before the decimal point
    const int count = text::shortest_digits(std::fabs(value), digits, point);
    const std::string all(digits, static_cast<size_t>(count));
    std::string out = value < 0 ? "-" : "";
    if (point > 21 || point < -5) {
        const int exponent = point - 1;
        out += all.substr(0, 1) + (count > 1 ? "." + all.substr(1) : "") + "e" + (exponent < 0 ? "-" : "+") + std::to_string(std::abs(exponent));
    } else if (point <= 0) {
        out += "0." + std::string(static_cast<size_t>(-point), '0') + all;
    } else if (count <= point) {
        out += all + std::string(static_cast<size_t>(point - count), '0');
    } else {
        out += all.substr(0, static_cast<size_t>(point)) + "." + all.substr(static_cast<size_t>(point));
    }
    return out;
}

double number_from(const std::string &given) {
    const std::string text = trimmed(given);
    if (text.empty()) return 0;
    double value = 0;
    return text::parse_double(text.data(), text.data() + text.size(), value) ? value : std::numeric_limits<double>::quiet_NaN();
}

double number_from(const Json *value) {
    if (value && value->is_number()) return value->get<double>();
    if (value && value->is_string()) return number_from(value->get_ref<const std::string &>());
    if (value && value->is_boolean()) return value->get<bool>() ? 1 : 0;
    return value && value->is_null() ? 0 : std::numeric_limits<double>::quiet_NaN();
}

std::string trimmed(const std::string &text) {
    const char *spaces = " \t\n\r\f\v";
    const size_t first = text.find_first_not_of(spaces);
    return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(spaces) - first + 1);
}

size_t length_of(const std::string &text) {
    size_t units = 0;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        units += (byte & 0xc0) != 0x80 ? (byte >= 0xf0 ? 2 : 1) : 0;
    }
    return units;
}

bool has_control(const std::string &text) {
    return std::any_of(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; });
}

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite
