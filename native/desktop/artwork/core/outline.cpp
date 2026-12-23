#include "outline.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "kerfkite/errors.hpp"
#include "kerfkite/number_text.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

Json to_json(const Outlines &paths) {
    Json out = Json::array();
    for (const Outline &path : paths) {
        Json line = Json::array();
        for (const Point &p : path) line.push_back(Json::array({Json(p[0]), Json(p[1])}));
        out.push_back(std::move(line));
    }
    return out;
}

Outlines outlines_of(const Json &paths) {
    Outlines out;
    if (!paths.is_array()) throw ValueError("There are no outlines.");
    out.reserve(paths.size());
    for (const Json &path : paths) {
        if (!path.is_array()) throw ValueError("There are no outlines.");
        Outline line;
        line.reserve(path.size());
        for (const Json &p : path) {
            if (!p.is_array() || p.size() != 2 || !p.at(0).is_number() || !p.at(1).is_number()) throw ValueError("An outline holds something that is no point.");
            line.push_back({p.at(0).get<double>(), p.at(1).get<double>()});
        }
        out.push_back(std::move(line));
    }
    return out;
}

Box extent(const Outlines &paths) {
    const double far = std::numeric_limits<double>::infinity();
    Box box{far, far, -far, -far};
    for (const Outline &path : paths)
        for (const Point &p : path) box = {std::min(box[0], p[0]), std::min(box[1], p[1]), std::max(box[2], p[0]), std::max(box[3], p[1])};
    return box;
}

std::vector<char32_t> characters(const std::string &text) {
    std::vector<char32_t> out;
    for (size_t i = 0; i < text.size();) {
        const unsigned char first = static_cast<unsigned char>(text[i]);
        const int more = first < 0x80 ? 0 : first < 0xe0 ? 1 : first < 0xf0 ? 2 : 3;
        char32_t value = more == 0 ? first : first & (0x3fu >> more);
        for (int k = 1; k <= more; ++k) value = (value << 6) | (i + static_cast<size_t>(k) < text.size() ? static_cast<unsigned char>(text[i + static_cast<size_t>(k)]) & 0x3fu : 0u);
        out.push_back(value);
        i += static_cast<size_t>(more) + 1;
    }
    return out;
}

std::string utf8(char32_t c) {
    std::string out;
    const auto tail = [&](int shift) { out.push_back(static_cast<char>(0x80 | ((c >> shift) & 0x3f))); };
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xc0 | (c >> 6)));
        tail(0);
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xe0 | (c >> 12)));
        tail(6);
        tail(0);
    } else {
        out.push_back(static_cast<char>(0xf0 | (c >> 18)));
        tail(12);
        tail(6);
        tail(0);
    }
    return out;
}

bool blank(char32_t c) {
    return (c >= 9 && c <= 13) || c == 0x20 || c == 0xa0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f || c == 0x205f ||
           c == 0x3000 || c == 0xfeff;
}

std::string trimmed(const std::string &text) {
    const std::vector<char32_t> all = characters(text);
    size_t from = 0, to = all.size();
    while (from < to && blank(all[from])) ++from;
    while (to > from && blank(all[to - 1])) --to;
    std::string out;
    for (size_t i = from; i < to; ++i) out += utf8(all[i]);
    return out;
}

size_t utf16_length(const std::string &text) {
    size_t length = 0;
    for (const char32_t c : characters(text)) length += c > 0xffff ? 2 : 1;
    return length;
}

std::string number_text(double value) {
    std::string out = text::repr(value == 0 ? 0 : value);
    if (out.size() > 2 && out.compare(out.size() - 2, 2, ".0") == 0) out.resize(out.size() - 2);
    return out;
}

double number_in(const Json &value) {
    if (value.is_number()) return value.get<double>();
    if (!value.is_string()) return std::numeric_limits<double>::quiet_NaN();
    const std::string words = trimmed(value.get<std::string>());
    double out = 0;
    if (words.empty() || text::parse_double(words.data(), words.data() + words.size(), out)) return out;
    return std::numeric_limits<double>::quiet_NaN();
}

double limited(double value, const char *label, double low, double high, bool whole) {
    if (std::isfinite(value) && value >= low && value <= high && (!whole || value == std::floor(value))) return value;
    throw ValueError(std::string(label) + " must be " + (whole ? "an integer " : "") + "between " + number_text(low) + " and " + number_text(high));
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
