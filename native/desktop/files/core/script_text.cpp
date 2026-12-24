#include "script_text.hpp"

#include <cmath>
#include <limits>

#include "kerfkite/errors.hpp"
#include "kerfkite/number_text.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

bool space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

// The length of the well-formed character at `at`, or 0.
size_t character(const std::string &s, size_t at) {
    const auto byte = [&](size_t i) { return i < s.size() ? static_cast<unsigned char>(s[i]) : 0u; };
    const unsigned a = byte(at), b = byte(at + 1);
    if (a < 0x80) return 1;
    const auto more = [&](size_t i) { return (byte(i) & 0xC0) == 0x80; };
    if (a >= 0xC2 && a <= 0xDF) return more(at + 1) ? 2 : 0;
    if (a >= 0xE0 && a <= 0xEF) return more(at + 1) && more(at + 2) && !(a == 0xE0 && b < 0xA0) && !(a == 0xED && b >= 0xA0) ? 3 : 0;
    if (a >= 0xF0 && a <= 0xF4) return more(at + 1) && more(at + 2) && more(at + 3) && !(a == 0xF0 && b < 0x90) && !(a == 0xF4 && b >= 0x90) ? 4 : 0;
    return 0;
}

}  // namespace

std::string number_text(double value) {
    if (std::isnan(value)) return "NaN";
    if (value == 0) return "0";
    std::string out = value < 0 ? "-" : "";
    if (std::isinf(value)) return out + "Infinity";
    char digits[17];
    int point = 0;
    const int count = text::shortest_digits(std::fabs(value), digits, point);
    const std::string all(digits, static_cast<size_t>(count));
    if (count <= point && point <= 21) return out + all + std::string(static_cast<size_t>(point - count), '0');
    if (point > 0 && point <= 21) return out + all.substr(0, static_cast<size_t>(point)) + "." + all.substr(static_cast<size_t>(point));
    if (point > -6 && point <= 0) return out + "0." + std::string(static_cast<size_t>(-point), '0') + all;
    const int exponent = point - 1;
    return out + all.substr(0, 1) + (count > 1 ? "." + all.substr(1) : "") + "e" + (exponent < 0 ? "-" : "+") + std::to_string(std::abs(exponent));
}

double number_of_text(const std::string &given) {
    const std::string text = trimmed(given);
    if (text.empty()) return 0;
    const double none = std::numeric_limits<double>::quiet_NaN(), endless = std::numeric_limits<double>::infinity();
    if (text == "Infinity" || text == "+Infinity") return endless;
    if (text == "-Infinity") return -endless;
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        double value = 0;
        for (size_t i = 2; i < text.size(); ++i) {
            const char c = text[i];
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0) return none;
            value = value * 16 + digit;
        }
        return value;
    }
    double value = 0;
    return text::parse_double(text.data(), text.data() + text.size(), value) ? value : none;
}

Json number_json(double value) {
    if (std::isfinite(value) && std::fabs(value) < 9e15 && value == std::floor(value)) return Json(static_cast<long long>(value));
    return Json(value);
}

double round6(double value) { return std::floor(value * 1e6 + 0.5) / 1e6; }

std::string trimmed(const std::string &text) {
    size_t from = 0, to = text.size();
    while (from < to && space(text[from])) ++from;
    while (to > from && space(text[to - 1])) --to;
    return text.substr(from, to - from);
}

std::string lower(std::string text) {
    for (char &c : text)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return text;
}

std::string first_units(const std::string &text, size_t count) {
    size_t at = 0, units = 0;
    while (at < text.size()) {
        const size_t length = std::max<size_t>(1, character(text, at));
        units += length == 4 ? 2 : 1;
        if (units > count) break;
        at += length;
    }
    return text.substr(0, at);
}

std::string extension(const std::string &name) { return lower(name.substr(name.rfind('.') == std::string::npos ? 0 : name.rfind('.') + 1)); }

std::string valid_utf8(const std::string &bytes) {
    std::string out;
    out.reserve(bytes.size());
    for (size_t at = bytes.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0; at < bytes.size();) {
        const size_t length = character(bytes, at);
        if (length) out.append(bytes, at, length);
        else out += "\xEF\xBF\xBD";
        at += std::max<size_t>(1, length);
    }
    return out;
}

const Json *member(const Json &object, const char *name) {
    if (!object.is_object()) return nullptr;
    const auto found = object.find(name);
    return found == object.end() ? nullptr : &*found;
}

bool is_text(const Json *value, const char *text) { return value && value->is_string() && value->get_ref<const std::string &>() == text; }

double finite_number(const Json *value, const char *name, double low, double high) {
    if (!value || !value->is_number() || !std::isfinite(value->get<double>())) throw ValueError(std::string(name) + " must be a number");
    const double out = value->get<double>();
    if (out < low || out > high) throw ValueError(std::string(name) + " must be between " + number_text(low) + " and " + number_text(high));
    return out;
}

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
