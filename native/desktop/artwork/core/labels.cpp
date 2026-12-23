#include "labels.hpp"

#include <algorithm>
#include <cmath>

#include "kerfkite/errors.hpp"
#include "qr.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

std::vector<std::string> sequence(const std::string &pattern, double count, double start, double increment, double digits) {
    if (trimmed(pattern).empty() || utf16_length(pattern) > 120) throw ValueError("Enter 1\xe2\x80\x93" "120 characters for the label.");
    const double limits[][3] = {{count, 1, 100}, {start, 0, 99999999}, {increment, 1, 99999999}, {digits, 1, 8}};
    for (const auto &each : limits)
        if (!std::isfinite(each[0]) || each[0] != std::floor(each[0]) || each[0] < each[1] || each[0] > each[2])
            throw ValueError("Check the number of labels, first number, increment and digits.");
    if (count > 1 && pattern.find("{n}") == std::string::npos) throw ValueError("Include {n} in the label to insert the serial number.");
    std::vector<std::string> out;
    for (int i = 0; i < static_cast<int>(count); ++i) {
        std::string number = std::to_string(static_cast<long long>(start) + static_cast<long long>(i) * static_cast<long long>(increment));
        if (number.size() < static_cast<size_t>(digits)) number.insert(0, static_cast<size_t>(digits) - number.size(), '0');
        std::string label;
        size_t from = 0;
        for (size_t at; (at = pattern.find("{n}", from)) != std::string::npos; from = at + 3) label += pattern.substr(from, at - from) + number;
        out.push_back(label + pattern.substr(from));
    }
    return out;
}

Symbol code39(const std::string &text) {
    // Nine bars and spaces a character, three of them wide. In a group of ten the bars tell the character, the wide space the group.
    static const std::string groups[] = {"1234567890", "ABCDEFGHIJ", "KLMNOPQRST", "UVWXYZ-. *"}, marks = "$/+%";
    static const int bars[] = {0x101, 0x041, 0x140, 0x011, 0x110, 0x050, 0x005, 0x104, 0x044, 0x014}, spaces[] = {0x020, 0x008, 0x002, 0x080},
                     marked[] = {0x0a8, 0x0a2, 0x08a, 0x02a};
    static const std::string allowed = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ .$+/%-";
    if (text.empty() || text.size() > 64 || text.find_first_not_of(allowed) != std::string::npos)
        throw ValueError("Code 39 accepts up to 64 uppercase letters, digits, spaces and - . $ / + %.");
    std::vector<bool> row;
    for (const char character : "*" + text + "*") {
        int wide = 0;
        const size_t mark = marks.find(character);
        if (mark != std::string::npos) wide = marked[mark];
        else
            for (size_t group = 0; group < 4; ++group) {
                const size_t place = groups[group].find(character);
                if (place != std::string::npos) wide = bars[place] | spaces[group];
            }
        if (!row.empty()) row.push_back(false);
        for (int i = 0; i < 9; ++i) row.insert(row.end(), wide & (1 << (8 - i)) ? 3 : 1, i % 2 == 0);
    }
    return {{row}, 10, 0};
}

Symbol qr_symbol(const std::string &text) {
    if (text.empty() || text.size() > 160) throw ValueError("QR data must fit in 160 UTF-8 bytes.");
    return {qr_code(text), 4, 4};
}

Engraving engrave(const Symbol &symbol, double unit, double spacing, double height, double x, double y, double budget) {
    for (const double value : {unit, spacing, height, x, y})
        if (!std::isfinite(value)) unit = 0;
    if (unit < 0.1 || unit > 5 || spacing < 0.025 || spacing > unit / 2 || height < 1 || height > 100)
        throw ValueError("Use a module of 0.1\xe2\x80\x93" "5 mm and a line spacing of at most half a module (minimum 0.025 mm).");
    const double row_height = symbol.rows.size() == 1 ? height : unit;
    const int passes = static_cast<int>(std::ceil(row_height / spacing));
    const double pitch = row_height / passes;
    Engraving out;
    for (size_t r = 0; r < symbol.rows.size(); ++r) {
        const std::vector<bool> &row = symbol.rows[r];
        const double bottom = y + symbol.quiet_y * unit + static_cast<double>(symbol.rows.size() - r - 1) * row_height;
        for (size_t column = 0; column < row.size();) {
            if (!row[column]) {
                ++column;
                continue;
            }
            const size_t start = column;
            while (column < row.size() && row[column]) ++column;
            // Half a line inside the dark run on each side.
            const double left = x + (symbol.quiet_x + static_cast<double>(start)) * unit + pitch / 2, right = x + (symbol.quiet_x + static_cast<double>(column)) * unit - pitch / 2;
            if (static_cast<double>(out.paths.size()) + passes > budget) throw ValueError("Label exceeds the project path limit. Increase line spacing or reduce the series.");
            for (int pass = 0; pass < passes; ++pass) {
                const double level = bottom + (pass + .5) * pitch;
                out.paths.push_back(pass % 2 == 0 ? Outline{{left, level}, {right, level}} : Outline{{right, level}, {left, level}});
            }
        }
    }
    out.width = static_cast<double>(symbol.rows[0].size() + 2 * static_cast<size_t>(symbol.quiet_x)) * unit;
    out.height = static_cast<double>(symbol.rows.size()) * row_height + 2 * symbol.quiet_y * unit;
    return out;
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
