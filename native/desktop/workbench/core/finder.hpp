// How well a tool's name answers what was typed (tool-finder.js), and the guides' headings and their search. The
// words are folded by the window: small letters and digits with one space between words. No Qt here.
#ifndef KERFKITE_DESKTOP_WORKBENCH_FINDER_HPP
#define KERFKITE_DESKTOP_WORKBENCH_FINDER_HPP

#include <string>
#include <vector>

namespace kerfkite {
namespace desktop {
namespace workbench {

struct Named {
    std::string label, scope, keywords;
    bool tab = false;
};
// Below zero when it does not match; the best first.
int rank(const Named &item, const std::string &query);
std::vector<size_t> search(const std::vector<Named> &items, const std::string &query, size_t most = 32);

struct Heading {
    int level = 1;
    std::string title, anchor;  // the anchor as a link to it names it
    std::string text;           // up to the next heading, without marks
};
std::vector<Heading> headings(const std::string &markdown);

struct Found {
    size_t guide, heading;
    std::string excerpt;
};
// Sections that hold every word, those with a word in their heading first.
std::vector<Found> search_guides(const std::vector<std::vector<Heading>> &guides, const std::string &query, size_t most = 60);

}  // namespace workbench
}  // namespace desktop
}  // namespace kerfkite

#endif
