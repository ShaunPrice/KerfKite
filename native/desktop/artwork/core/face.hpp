// A type face as lettering needs it: which glyph a character has, its outline, its advance and the kerning of a pair,
// all in the font's own units. TrueType files are read here (cmap, glyf with composites, hmtx, and pair kerning from
// GPOS or kern), as opentype.js reads them for the web editor. Other faces implement Face with the system's outlines.
#ifndef KERFKITE_DESKTOP_ARTWORK_FACE_HPP
#define KERFKITE_DESKTOP_ARTWORK_FACE_HPP

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "outline.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

struct Stroke {
    enum Kind { Move, Line, Quadratic, Cubic } kind;
    Point to{}, first{}, second{};  // the ends and the control points; Y is up
};
using Strokes = std::vector<Stroke>;

class Face {
public:
    virtual ~Face() = default;
    virtual double units() const = 0;  // to the em
    virtual int glyph(char32_t character) const = 0;  // 0: the font has none
    virtual double advance(int glyph) const = 0;
    virtual double kerning(int left, int right) const = 0;
    virtual Strokes outline(int glyph) const = 0;
};

// Pair kerning by a font's GPOS table where it has one, and by its kern table otherwise. Empty text: no table.
class Kerning {
public:
    Kerning(std::string gpos, std::string kern);
    double between(int left, int right) const;

private:
    std::string gpos_;
    std::vector<size_t> subtables_;  // of the pair lookups of the default script
    std::map<std::pair<int, int>, int> pairs_;
};

// A TrueType font file, as its default instance where it is a variable one. Throws ValueError when it cannot be read;
// has_outlines() is false for a file whose outlines are of the other kind (CFF).
std::shared_ptr<const Face> truetype(std::string file);
bool has_outlines(const std::string &file);
// The name of a face for programs (name table, entry 6), or empty.
std::string postscript_name(const std::string &name_table);

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
