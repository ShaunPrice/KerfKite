// The web editor's arithmetic and text where they differ from C++'s: rounding, fixed decimals, numbers read from what
// was typed. The parts of the machining panels give the same figures as it does, to the last digit shown.
#ifndef KERFKITE_DESKTOP_MACHINING_VALUES_HPP
#define KERFKITE_DESKTOP_MACHINING_VALUES_HPP

#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace machining {

constexpr double PI = 3.141592653589793;

const Json *member(const Json &object, const char *name);  // null when it is not there
bool truthy(const Json *value);                            // not missing, null, false, zero or empty text
bool is_text(const Json *value, const char *text);
std::string words(const Json &object, const char *name, const std::string &fallback = std::string());

double round_half_up(double value);              // Math.round
double hypotenuse(double a, double b);           // Math.hypot, to the last bit: ties in a cut order depend on it
std::string fixed(double value, int decimals);   // toFixed
double to_places(double value, int decimals);    // Number(toFixed)
std::string number_text(double value);           // String(number)
double number_from(const std::string &text);     // Number(text); not a number is NaN, nothing at all is 0
double number_from(const Json *value);           // Number(value)
std::string trimmed(const std::string &text);
size_t length_of(const std::string &text);       // in UTF-16 units, as the web editor's fields count
bool has_control(const std::string &text);

}  // namespace machining
}  // namespace desktop
}  // namespace kerfkite

#endif
