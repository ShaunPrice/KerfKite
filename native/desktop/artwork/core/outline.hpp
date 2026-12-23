// Outlines in millimetres as the artwork part's calculations pass them on, and what those calculations share.
#ifndef KERFKITE_DESKTOP_ARTWORK_OUTLINE_HPP
#define KERFKITE_DESKTOP_ARTWORK_OUTLINE_HPP

#include <array>
#include <string>
#include <vector>

#include "../../document.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

constexpr double kPi = 3.14159265358979323846;

using Point = std::array<double, 2>;
using Outline = std::vector<Point>;
using Outlines = std::vector<Outline>;

Json to_json(const Outlines &paths);
Outlines outlines_of(const Json &paths);  // throws ValueError when it holds something that is no point
Box extent(const Outlines &paths);        // left, bottom, right, top; infinite when there are no points

// The characters of UTF-8 text, and text again.
std::vector<char32_t> characters(const std::string &text);
std::string utf8(char32_t character);
bool blank(char32_t character);  // what a JavaScript regular expression takes for white space
std::string trimmed(const std::string &text);
size_t utf16_length(const std::string &text);  // as a web page's field counts it

// A number as JavaScript writes it, and as it reads the text of a field: 0 for none, NaN for what is no number.
std::string number_text(double value);
double number_in(const Json &value);

// For the request limits: throws ValueError(label + " must be between ...") unless low <= value <= high.
double limited(double value, const char *label, double low, double high, bool whole = false);

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
