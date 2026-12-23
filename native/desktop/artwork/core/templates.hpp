// The template library: KerfKite's own artwork from the catalogue file, and what the operator adds
// (templates.js, library.js). A template fills the square from 0 to 100; `aspect` is its width over its height.
//
// The catalogue is made from the web editor's by scripts/build_desktop_templates.cjs: "KKTMPL1\n", the length of the
// packed list (32 bits, little-endian), the packed list and the packed artwork. The list is JSON,
// [[packed size, unpacked size], ...] for the groups and [group, id, name, category, aspect] for each template, those
// of one group together and in its order. A group holds the numbers of its paths and points, then for every point its X,
// then its Y, each as the change of the step from the point before in 1/10000 of a unit, zigzag and in sevens of bits.
#ifndef KERFKITE_DESKTOP_ARTWORK_TEMPLATES_HPP
#define KERFKITE_DESKTOP_ARTWORK_TEMPLATES_HPP

#include <map>
#include <string>
#include <vector>

#include "outline.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

struct Template {
    std::string id, name, category;
    double aspect;  // 0: as wide and high as it is asked for
    size_t group;
    size_t place;  // within the group
};

class Catalogue {
public:
    explicit Catalogue(std::string file);  // throws ValueError when it is not whole
    const std::vector<Template> &templates() const { return templates_; }
    const Outlines &paths(const Template &which) const;  // unpacked when it is first asked for

private:
    struct Group {
        size_t from, size, length;
        std::vector<size_t> members;
    };
    std::string file_;
    std::vector<Template> templates_;
    std::vector<Group> groups_;
    mutable std::map<size_t, std::vector<Outlines>> unpacked_;
    mutable size_t held_ = 0;
};

Outlines normalised(const Outlines &paths);

// A template of the operator's, checked and normalised: name, category and paths. Throws ValueError.
Json checked_template(const Json &given);
// The library as it is kept, {custom, favorites}, read again: every template checked, one without an id given one.
Json checked_library(const Json &saved, std::string (*new_id)());
std::string exported_library(const Json &library);
// The library with those of an exported file added under new ids; favourites follow. `added`: how many.
Json imported_library(const std::string &file, const Json &library, const std::vector<Template> &built_in, std::string (*new_id)(), size_t &added);
// The template at x, y within a width and height, keeping its proportions when it has any.
Outlines inserted(const Outlines &paths, double aspect, double x, double y, double width, double height);

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
