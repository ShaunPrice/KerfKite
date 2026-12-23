// Production labels: serial numbers, Code 39 and QR symbols, and symbols as engraving lines (production-labels.js).
#ifndef KERFKITE_DESKTOP_ARTWORK_LABELS_HPP
#define KERFKITE_DESKTOP_ARTWORK_LABELS_HPP

#include "outline.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

// The labels of a series: {n} is the serial number, written with at least so many digits.
std::vector<std::string> sequence(const std::string &pattern, double count, double start, double increment, double digits);

struct Symbol {
    std::vector<std::vector<bool>> rows;  // dark modules; one row for a barcode
    int quiet_x, quiet_y;                 // modules to be kept clear on each side
};
Symbol code39(const std::string &text);
Symbol qr_symbol(const std::string &text);

struct Engraving {
    Outlines paths;
    double width, height;  // with the quiet zone
};
// Parallel lines filling the dark modules; `budget` is how many paths the project still takes.
Engraving engrave(const Symbol &symbol, double unit, double spacing, double height, double x, double y, double budget);

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite

#endif
