#include "face.hpp"

#include <algorithm>
#include <set>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace artwork {

namespace {

[[noreturn]] void broken() { throw ValueError("This font file cannot be read."); }

// Big-endian numbers of a table; past its end is an error, not a read.
class Bytes {
public:
    explicit Bytes(const std::string &data, size_t from = 0) : data_(data), at(from) {}
    unsigned byte(size_t where) const {
        if (where >= data_.size()) broken();
        return static_cast<unsigned char>(data_[where]);
    }
    unsigned word(size_t where) const { return byte(where) << 8 | byte(where + 1); }
    int whole(size_t where) const { return static_cast<int16_t>(word(where)); }
    uint32_t large(size_t where) const { return static_cast<uint32_t>(word(where)) << 16 | word(where + 2); }
    unsigned next_byte() { return byte(at++); }
    unsigned next_word() {
        at += 2;
        return word(at - 2);
    }
    int next_whole() { return static_cast<int16_t>(next_word()); }
    double next_fraction() { return next_whole() / 16384.0; }

private:
    const std::string &data_;

public:
    size_t at;
};

std::string tag(const std::string &data, size_t at) { return at + 4 <= data.size() ? data.substr(at, 4) : std::string(); }

std::map<std::string, std::string> tables_of(const std::string &file) {
    const Bytes in(file);
    const std::string kind = tag(file, 0);
    if (kind != std::string("\0\1\0\0", 4) && kind != "true" && kind != "typ1" && kind != "OTTO") throw ValueError("Choose a TrueType or OpenType font file.");
    std::map<std::string, std::string> out;
    for (size_t i = 0; i < in.word(4); ++i) {
        const size_t row = 12 + 16 * i, from = in.large(row + 8), size = in.large(row + 12);
        if (from > file.size() || size > file.size() - from) broken();
        out[tag(file, row)] = file.substr(from, size);
    }
    return out;
}

// The place of the last range [start, end, value] that begins at or before a glyph, when the glyph is in it.
bool in_range(const Bytes &in, size_t rows, unsigned count, unsigned glyph, unsigned &value, unsigned &start) {
    unsigned low = 0, high = count;
    while (low < high) {
        const unsigned middle = (low + high) / 2;
        if (in.word(rows + 6 * middle) <= glyph) low = middle + 1;
        else high = middle;
    }
    if (!low || glyph > in.word(rows + 6 * (low - 1) + 2)) return false;
    start = in.word(rows + 6 * (low - 1));
    value = in.word(rows + 6 * (low - 1) + 4);
    return true;
}

int covered(const Bytes &in, size_t table, unsigned glyph) {
    const unsigned format = in.word(table), count = in.word(table + 2);
    if (format == 1) {
        unsigned low = 0, high = count;
        while (low < high) {
            const unsigned middle = (low + high) / 2;
            if (in.word(table + 4 + 2 * middle) < glyph) low = middle + 1;
            else high = middle;
        }
        return low < count && in.word(table + 4 + 2 * low) == glyph ? static_cast<int>(low) : -1;
    }
    unsigned value = 0, start = 0;
    return format == 2 && in_range(in, table + 4, count, glyph, value, start) ? static_cast<int>(value + glyph - start) : -1;
}

unsigned class_of(const Bytes &in, size_t table, unsigned glyph) {
    const unsigned format = in.word(table);
    if (format == 1) {
        const unsigned first = in.word(table + 2), count = in.word(table + 4);
        return glyph >= first && glyph < first + count ? in.word(table + 6 + 2 * (glyph - first)) : 0;
    }
    unsigned value = 0, start = 0;
    return format == 2 && in_range(in, table + 4, in.word(table + 2), glyph, value, start) ? value : 0;
}

int fields(unsigned format) {
    int count = 0;
    for (; format; format >>= 1) count += format & 1;
    return count;
}

// The change of the first glyph's advance in a value record, 0 where the record has none.
int advance_in(const Bytes &in, size_t record, unsigned format) { return format & 4 ? in.whole(record + 2 * static_cast<size_t>(fields(format & 3))) : 0; }

}  // namespace

Kerning::Kerning(std::string gpos, std::string kern) : gpos_(std::move(gpos)) {
    if (!gpos_.empty()) {
        const Bytes in(gpos_);
        const size_t scripts = in.word(4), features = in.word(6), lookups = in.word(8);
        if (!scripts || !features || !lookups) return;
        size_t script = 0;
        for (size_t i = 0; i < in.word(scripts); ++i) {
            const size_t row = scripts + 2 + 6 * i;
            const std::string name = tag(gpos_, row);
            if (name != "DFLT" && name != "latn") continue;
            script = scripts + in.word(row + 4);
            if (name == "DFLT") break;
        }
        if (!script || !in.word(script)) return;
        const size_t language = script + in.word(script);
        for (size_t i = 0; i < in.word(language + 4); ++i) {
            const size_t row = features + 2 + 6 * in.word(language + 6 + 2 * i);
            if (tag(gpos_, row) != "kern") continue;
            const size_t feature = features + in.word(row + 4);
            for (size_t k = 0; k < in.word(feature + 2); ++k) {
                const size_t lookup = lookups + in.word(lookups + 2 + 2 * in.word(feature + 4 + 2 * k));
                if (in.word(lookup) != 2) continue;
                for (size_t n = 0; n < in.word(lookup + 4); ++n) subtables_.push_back(lookup + in.word(lookup + 6 + 2 * n));
            }
            break;
        }
    } else if (!kern.empty()) {
        Bytes in(kern);
        const unsigned version = in.next_word();
        if (version == 0) {
            in.at = 10;  // past the first subtable's version, length and coverage
        } else {
            in.at = 12;
            if (in.next_word() & 0xff) return;
            in.at = 16;
        }
        const size_t count = in.next_word();
        in.at += 6;
        for (size_t i = 0; i < count; ++i) {
            const int left = static_cast<int>(in.next_word()), right = static_cast<int>(in.next_word());
            pairs_[{left, right}] = in.next_whole();
        }
    }
}

double Kerning::between(int left, int right) const {
    if (left <= 0 || right <= 0) return 0;
    const Bytes in(gpos_);
    for (const size_t table : subtables_) {
        const unsigned kind = in.word(table), first = in.word(table + 4), second = in.word(table + 6);
        const int place = covered(in, table + in.word(table + 2), static_cast<unsigned>(left));
        if (place < 0) continue;
        const size_t record = 2 * static_cast<size_t>(fields(first) + fields(second));
        if (kind == 1) {
            const size_t set = table + in.word(table + 10 + 2 * static_cast<size_t>(place));
            for (size_t i = 0; i < in.word(set); ++i) {
                const size_t row = set + 2 + (2 + record) * i;
                if (in.word(row) == static_cast<unsigned>(right)) return advance_in(in, row + 2, first);
            }
        } else if (kind == 2) {
            const size_t rows = class_of(in, table + in.word(table + 8), static_cast<unsigned>(left)), columns = in.word(table + 14);
            return advance_in(in, table + 16 + record * (rows * columns + class_of(in, table + in.word(table + 10), static_cast<unsigned>(right))), first);
        }
    }
    const auto found = pairs_.find({left, right});
    return found == pairs_.end() ? 0 : found->second;
}

namespace {

class TrueType : public Face {
public:
    explicit TrueType(const std::string &file) : tables_(tables_of(file)), kerning_(tables_["GPOS"], tables_["kern"]) {
        for (const char *name : {"head", "maxp", "hhea", "hmtx", "loca", "glyf", "cmap"})
            if (tables_[name].empty()) throw ValueError("This font has no TrueType outlines.");
        units_ = Bytes(tables_["head"]).word(18);
        long_places_ = Bytes(tables_["head"]).word(50) != 0;
        glyphs_ = static_cast<int>(Bytes(tables_["maxp"]).word(4));
        advances_ = static_cast<int>(Bytes(tables_["hhea"]).word(34));
        if (!units_ || !advances_) broken();
        read_characters();
    }
    double units() const override { return units_; }
    int glyph(char32_t character) const override {
        const auto found = characters_.find(character);
        return found == characters_.end() ? 0 : found->second;
    }
    double advance(int glyph) const override { return Bytes(tables_.at("hmtx")).word(4 * static_cast<size_t>(std::min(glyph, advances_ - 1))); }
    double kerning(int left, int right) const override { return kerning_.between(left, right); }
    Strokes outline(int glyph) const override {
        Parts within;
        const std::vector<Dot> dots = dots_of(glyph, within);
        Strokes out;
        for (size_t from = 0, to = 0; from < dots.size(); from = to) {
            while (to < dots.size() && !dots[to].last) ++to;
            if (to == dots.size()) broken();
            ++to;
            const size_t count = to - from;
            const auto at = [&](size_t i) -> const Dot & { return dots[from + i % count]; };
            const auto between = [](const Dot &a, const Dot &b) { return Point{(a.x + b.x) * 0.5, (a.y + b.y) * 0.5}; };
            const Dot &end = at(count - 1), &start = at(0);
            out.push_back({Stroke::Move, end.on ? Point{end.x, end.y} : start.on ? Point{start.x, start.y} : between(end, start), {}, {}});
            for (size_t i = 0; i < count; ++i) {
                const Dot &here = at(i), &next = at(i + 1);
                if (here.on) out.push_back({Stroke::Line, {here.x, here.y}, {}, {}});
                else out.push_back({Stroke::Quadratic, next.on ? Point{next.x, next.y} : between(here, next), {here.x, here.y}, {}});
            }
        }
        return out;
    }

private:
    struct Dot {
        double x, y;
        bool on, last;
    };
    struct Parts {
        std::set<int> open;  // the composites being put together
        int read = 0;
    };

    void read_characters() {
        const std::string &table = tables_["cmap"];
        const Bytes in(table);
        size_t map = 0;
        // The last subtable for Unicode (or Mac Roman), as opentype.js chooses it.
        for (size_t i = in.word(2); i-- > 0 && !map;) {
            const unsigned platform = in.word(4 + 8 * i), encoding = in.word(6 + 8 * i);
            if ((platform == 3 && (encoding == 0 || encoding == 1 || encoding == 10)) || (platform == 0 && encoding != 5 && encoding <= 6) || (platform == 1 && encoding == 0))
                map = in.large(8 + 8 * i);
        }
        if (!map) throw ValueError("This font has no table of characters that KerfKite reads.");
        const unsigned format = in.word(map);
        if (format == 4) {
            const size_t count = in.word(map + 6) / 2, ends = map + 14, starts = ends + 2 * count + 2, deltas = starts + 2 * count, places = deltas + 2 * count;
            for (size_t i = 0; i + 1 < count; ++i) {
                const unsigned end = in.word(ends + 2 * i), start = in.word(starts + 2 * i), delta = in.word(deltas + 2 * i), place = in.word(places + 2 * i);
                for (unsigned c = start; c <= end; ++c) {
                    unsigned glyph = c;
                    if (place) glyph = in.word(places + 2 * i + place + 2 * (c - start));
                    if (!place || glyph) glyph = (glyph + delta) & 0xffff;
                    characters_[c] = static_cast<int>(glyph);
                }
            }
        } else if (format == 12 || format == 13) {
            size_t all = 0;
            for (size_t i = 0; i < in.large(map + 12); ++i) {
                const size_t row = map + 16 + 12 * i;
                const uint32_t start = in.large(row), end = in.large(row + 4), glyph = in.large(row + 8);
                if (end > 0x10ffff || start > end || (all += end - start + 1) > 0x110000) broken();
                for (uint32_t c = start; c <= end; ++c) characters_[c] = static_cast<int>(format == 12 ? glyph + (c - start) : glyph);
            }
        } else if (format == 0) {
            for (unsigned c = 0; c < 128; ++c) characters_[c] = static_cast<int>(in.byte(map + 6 + c));  // the ASCII half, alike in every encoding
        } else {
            throw ValueError("This font has no table of characters that KerfKite reads.");
        }
    }

    std::vector<Dot> dots_of(int glyph, Parts &within) const {
        if (glyph < 0 || glyph >= glyphs_) return {};
        if (++within.read > 1000) broken();
        const Bytes places(tables_.at("loca"));
        const auto place = [&](int i) { return long_places_ ? static_cast<size_t>(places.large(4 * static_cast<size_t>(i))) : 2 * static_cast<size_t>(places.word(2 * static_cast<size_t>(i))); };
        if (place(glyph) == place(glyph + 1)) return {};
        Bytes in(tables_.at("glyf"), place(glyph));
        const int contours = in.next_whole();
        in.at += 8;
        std::vector<Dot> out;
        if (contours >= 0) {
            std::vector<unsigned> ends;
            for (int i = 0; i < contours; ++i) ends.push_back(in.next_word());
            in.at += in.word(in.at) + 2;  // the hinting instructions
            if (ends.empty()) return out;
            const size_t count = ends.back() + 1;
            std::vector<unsigned> flags;
            while (flags.size() < count) {
                const unsigned flag = in.next_byte();
                flags.push_back(flag);
                if (flag & 8)
                    for (unsigned more = in.next_byte(); more; --more) flags.push_back(flag);
            }
            if (flags.size() != count) broken();
            for (size_t i = 0; i < count; ++i) out.push_back({0, 0, (flags[i] & 1) != 0, std::find(ends.begin(), ends.end(), i) != ends.end()});
            const auto read = [&](double Dot::*part, unsigned brief, unsigned same) {
                int at = 0;
                for (size_t i = 0; i < count; ++i) {
                    if (flags[i] & brief) at += flags[i] & same ? static_cast<int>(in.next_byte()) : -static_cast<int>(in.next_byte());
                    else if (!(flags[i] & same)) at += in.next_whole();
                    out[i].*part = at;
                }
            };
            read(&Dot::x, 2, 16);
            read(&Dot::y, 4, 32);
            return out;
        }
        within.open.insert(glyph);
        for (unsigned flags = 32; flags & 32;) {
            flags = in.next_word();
            const int part = static_cast<int>(in.next_word());
            double dx = 0, dy = 0, xx = 1, xy = 0, yx = 0, yy = 1;
            size_t mine = 0, theirs = 0;
            const bool matched = !(flags & 2);
            if (matched) {
                mine = flags & 1 ? in.next_word() : in.next_byte();
                theirs = flags & 1 ? in.next_word() : in.next_byte();
            } else {
                dx = flags & 1 ? in.next_whole() : static_cast<int8_t>(in.next_byte());
                dy = flags & 1 ? in.next_whole() : static_cast<int8_t>(in.next_byte());
            }
            if (flags & 8) {
                xx = yy = in.next_fraction();
            } else if (flags & 64) {
                xx = in.next_fraction();
                yy = in.next_fraction();
            } else if (flags & 128) {
                xx = in.next_fraction();
                xy = in.next_fraction();
                yx = in.next_fraction();
                yy = in.next_fraction();
            }
            if (within.open.count(part)) continue;  // a glyph made of itself
            std::vector<Dot> dots = dots_of(part, within);
            const auto turned = [&](const Dot &dot) { return Point{xx * dot.x + yx * dot.y, xy * dot.x + yy * dot.y}; };
            if (matched && !dots.empty()) {
                if (mine >= out.size() || theirs >= dots.size()) broken();
                const Point at = turned(dots[theirs]);
                dx = out[mine].x - at[0];
                dy = out[mine].y - at[1];
            }
            for (const Dot &dot : dots) {
                const Point at = turned(dot);
                out.push_back({at[0] + dx, at[1] + dy, dot.on, dot.last});
            }
            if (out.size() > 100000) broken();
        }
        within.open.erase(glyph);
        return out;
    }

    std::map<std::string, std::string> tables_;
    Kerning kerning_;
    std::map<char32_t, int> characters_;
    unsigned units_ = 0;
    bool long_places_ = false;
    int glyphs_ = 0, advances_ = 0;
};

}  // namespace

std::shared_ptr<const Face> truetype(std::string file) { return std::make_shared<TrueType>(file); }

bool has_outlines(const std::string &file) {
    const auto tables = tables_of(file);
    return tables.count("glyf") && tables.count("loca");
}

std::string postscript_name(const std::string &table) {
    if (table.size() < 6) return std::string();
    const Bytes in(table);
    const size_t words = in.word(4);
    for (size_t i = 0; i < in.word(2); ++i) {
        const size_t row = 6 + 12 * i;
        if (in.word(row + 6) != 6) continue;
        const bool wide = in.word(row) != 1;  // Windows and Unicode names are UTF-16; this one is always ASCII
        const size_t from = words + in.word(row + 10), size = in.word(row + 8);
        std::string out;
        for (size_t k = wide ? 1 : 0; k < size; k += wide ? 2 : 1) out.push_back(static_cast<char>(in.byte(from + k)));
        return out;
    }
    return std::string();
}

}  // namespace artwork
}  // namespace desktop
}  // namespace kerfkite
