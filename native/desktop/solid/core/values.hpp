// Numbers and text as the web editor's JavaScript reads and writes them, so that what a project keeps is the same
// from either editor. A dimension of a solid is a number, or text: an expression over the named parameters.
#ifndef KERFKITE_DESKTOP_SOLID_VALUES_HPP
#define KERFKITE_DESKTOP_SOLID_VALUES_HPP

#include <array>
#include <functional>
#include <string>
#include <vector>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace solid {

using P2 = std::array<double, 2>;

// Asks one of the design routes and waits for its answer; throws ValueError with a refusal. An answer that is a file
// has its bytes in "file".
using Route = std::function<Json(const char *path, const Json &data)>;
// SHA-256, in lower-case hexadecimal.
using Digest = std::function<std::string(const std::string &)>;

struct Bed {
    double width, height;
};

Json number(double value);                       // a whole number where it is one
std::string number_text(double value);           // String(value)
std::string value_text(const Json &value);       // a field's text for a number or an expression
double fixed(double value, int decimals);        // Number(value.toFixed(decimals))
std::string trimmed(const std::string &text);
bool is_number_text(const std::string &text);    // a plain decimal number
bool driven(const Json &value);                  // an expression: it stays when the sketch is dragged
double plain(const Json &value);                 // a number, or the number a text spells; NaN for an expression
Json typed(const std::string &text);             // what a field's text stands for: a number or an expression
std::string base64(const std::string &bytes);
P2 point(const Json &pair);
Json point(const P2 &pair);
std::array<double, 4> bounds(const Json &paths);  // left, bottom, right, top; infinite when there are no points
const Json *member(const Json &object, const char *name);  // null when it is missing or JSON null

}  // namespace solid
}  // namespace desktop
}  // namespace kerfkite

#endif
