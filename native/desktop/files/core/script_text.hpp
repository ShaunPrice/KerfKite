// Text and numbers as the web editor's JavaScript reads and writes them, so that a name, a tool or a coordinate comes
// out the same from either editor. Nothing here depends on the locale.
#ifndef KERFKITE_DESKTOP_FILES_SCRIPT_TEXT_HPP
#define KERFKITE_DESKTOP_FILES_SCRIPT_TEXT_HPP

#include <string>

#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

std::string number_text(double value);         // String(value)
double number_of_text(const std::string &text);  // Number(text): NaN when it is no number
Json number_json(double value);                // a whole number where the value is one
double round6(double value);
std::string trimmed(const std::string &text);
std::string lower(std::string text);                      // ASCII letters
std::string first_units(const std::string &text, size_t count);  // text.slice(0, count), never half a character
std::string extension(const std::string &name);           // lower case, without the dot
std::string valid_utf8(const std::string &bytes);         // what is not UTF-8 becomes U+FFFD; no byte order mark

const Json *member(const Json &object, const char *name);  // null when it is missing
bool is_text(const Json *value, const char *text);
double finite_number(const Json *value, const char *name, double low, double high);  // or ValueError in the web editor's words

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite

#endif
