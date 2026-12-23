// What the calculations of this part share. A tool that changes the drawing takes it as it is and gives what it
// becomes, so that the web editor's own buttons can be held against it (tests/js/desktop-surfaces.test.cjs).
#ifndef KERFKITE_DESKTOP_SURFACES_COMMON_HPP
#define KERFKITE_DESKTOP_SURFACES_COMMON_HPP

#include <array>
#include <set>
#include <string>
#include <vector>

#include "../../functions.hpp"
#include "kerfkite/errors.hpp"
#include "kerfkite/json.hpp"

namespace kerfkite {
namespace desktop {
namespace surfaces {

using Point = std::array<double, 2>;
using Path = std::vector<Point>;
using Paths = std::vector<Path>;
using Extent = std::array<double, 4>;  // left, bottom, right, top

constexpr double kPi = 3.141592653589793;

struct Drawing {
    Json objects, settings;
    std::string layer = "default";  // where new objects go
    int selected = -1;
};

struct Change {
    Json objects;
    int selected = -1;
    std::string message;
    std::string note;                 // for the tool's own panel
    Json settings = Json::object();  // the settings that change with it
};

[[noreturn]] inline void refuse(const std::string &what) { throw ValueError(what); }

const Json *member(const Json &object, const char *name);
double number(const Json &object, const char *name, double fallback = 0);  // the fallback for what is no number
std::string words(const Json &object, const char *name, const std::string &fallback = std::string());
bool yes(const Json &object, const char *name);

// Numbers in messages as the web editor writes them: `${value}` and value.toFixed(places).
std::string plain(double value);
std::string fixed(double value, int places);
double rounded(double value, int places);  // Number(value.toFixed(places))

Paths paths_of(const Json &paths);  // throws for what is no list of points
Json json_of(const Path &path);
Json json_of(const Paths &paths);
Extent bounds(const Paths &paths);

// The settings an object keeps as its own when it is given some: the web editor's editorSettings().
Json own_settings(const Json &settings);
const Json &chosen(const Drawing &drawing);  // throws when nothing is selected
// Tool numbers no object has yet, one after another.
class ToolNumbers {
public:
    explicit ToolNumbers(const Json &objects);
    int next();

private:
    std::set<long long> taken_;
};
// The object moved, with what it keeps of its own place.
Json moved(Json object, double dx, double dy);

Drawing drawing_of(const Json &value);
Json json_of(const Change &change);

void add_joinery_functions(Functions &);
void add_wizard_functions(Functions &);
void add_relief_functions(Functions &);
void add_rotary_functions(Functions &);
void add_setup_functions(Functions &);

}  // namespace surfaces
}  // namespace desktop
}  // namespace kerfkite

#endif
