#include "qr.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {

namespace {

// The error correction levels a symbol may have here, low to high: medium, quartile, high.
constexpr int kLevels = 3;
const int kFormat[kLevels] = {0, 3, 2};
// Error correction codewords in each block, and the number of blocks, for versions 1 to 40 (tables 7 and 9).
const uint8_t kCheck[kLevels][40] = {
    {10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
    {13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30}};
const uint8_t kBlocks[kLevels][40] = {
    {1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
    {1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
    {1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81}};

int side(int version) { return 4 * version + 17; }

std::vector<int> alignment_centres(int version) {
    if (version == 1) return {};
    const int count = version / 7 + 2, gaps = count - 1;
    // Even steps from the far edge, as wide as they must be for the first to end at 6.
    const int step = version == 32 ? 26 : (4 * version + 4 + 2 * gaps - 1) / (2 * gaps) * 2;
    std::vector<int> out(static_cast<size_t>(count), 6);
    for (int i = 1; i < count; ++i) out[static_cast<size_t>(i)] = side(version) - 7 - (count - 1 - i) * step;
    return out;
}

// All codewords of a symbol, data and check.
int codewords(int version) {
    int modules = side(version) * side(version) - 3 * 64 - 2 * (side(version) - 16) - 31;  // finders, timing, format
    const int centres = static_cast<int>(alignment_centres(version).size());
    if (centres) modules -= (centres * centres - 3) * 25 - 2 * (centres - 2) * 5;  // two rows of them lie on the timing pattern
    if (version >= 7) modules -= 36;
    return modules / 8;
}

int data_codewords(int version, int level) { return codewords(version) - kCheck[level][version - 1] * kBlocks[level][version - 1]; }

class Bits {
public:
    void add(uint32_t value, int count) {
        for (int i = count - 1; i >= 0; --i) bits_.push_back((value >> i) & 1);
    }
    size_t size() const { return bits_.size(); }
    std::vector<uint8_t> bytes() const {
        std::vector<uint8_t> out((bits_.size() + 7) / 8, 0);
        for (size_t i = 0; i < bits_.size(); ++i)
            if (bits_[i]) out[i / 8] = static_cast<uint8_t>(out[i / 8] | (0x80 >> (i % 8)));
        return out;
    }

private:
    std::vector<bool> bits_;
};

const char kAlphanumeric[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";

// The message for a version: mode, length and characters.
Bits message(const std::string &text, int version) {
    Bits out;
    const int range = version < 10 ? 0 : version < 27 ? 1 : 2;
    const uint32_t size = static_cast<uint32_t>(text.size());
    const auto all = [&](auto &&is) { return std::all_of(text.begin(), text.end(), is); };
    if (all([](char c) { return c >= '0' && c <= '9'; })) {
        out.add(1, 4);
        out.add(size, 10 + 2 * range);
        for (size_t i = 0; i < text.size(); i += 3) {
            uint32_t group = 0;
            const size_t count = std::min<size_t>(3, text.size() - i);
            for (size_t k = 0; k < count; ++k) group = group * 10 + static_cast<uint32_t>(text[i + k] - '0');
            out.add(group, 3 * static_cast<int>(count) + 1);
        }
    } else if (all([](char c) { return c && std::strchr(kAlphanumeric, c); })) {
        const auto place = [](char c) { return static_cast<uint32_t>(std::strchr(kAlphanumeric, c) - kAlphanumeric); };
        out.add(2, 4);
        out.add(size, 9 + 2 * range);
        for (size_t i = 0; i + 1 < text.size(); i += 2) out.add(place(text[i]) * 45 + place(text[i + 1]), 11);
        if (text.size() % 2) out.add(place(text.back()), 6);
    } else {
        if (!all([](char c) { return c >= 0x20 && c <= 0x7e; })) {
            out.add(7, 4);  // the character set by its number: UTF-8 is 26
            out.add(26, 8);
        }
        out.add(4, 4);
        out.add(size, range ? 16 : 8);
        for (const char c : text) out.add(static_cast<unsigned char>(c), 8);
    }
    return out;
}

// In the field of 256 elements modulo x^8 + x^4 + x^3 + x^2 + 1.
uint8_t times(uint8_t a, uint8_t b) {
    unsigned out = 0;
    for (int i = 7; i >= 0; --i) {
        out = (out << 1) ^ ((out >> 7) * 0x11d);
        if ((b >> i) & 1) out ^= a;
    }
    return static_cast<uint8_t>(out);
}

std::vector<uint8_t> check_codewords(const std::vector<uint8_t> &data, int count) {
    // The product of (x - 2^i), highest power first and its leading 1 left out; then the remainder of the data by it.
    std::vector<uint8_t> divisor(1, 1);
    uint8_t root = 1;
    for (int i = 0; i < count; ++i) {
        divisor.push_back(0);
        for (size_t k = divisor.size() - 1; k > 0; --k) divisor[k] = static_cast<uint8_t>(divisor[k] ^ times(divisor[k - 1], root));
        root = times(root, 2);
    }
    std::vector<uint8_t> rest(static_cast<size_t>(count), 0);
    for (const uint8_t byte : data) {
        const uint8_t factor = static_cast<uint8_t>(byte ^ rest.front());
        rest.erase(rest.begin());
        rest.push_back(0);
        for (size_t k = 0; k < rest.size(); ++k) rest[k] = static_cast<uint8_t>(rest[k] ^ times(divisor[k + 1], factor));
    }
    return rest;
}

class Symbol {
public:
    Symbol(int version, int level) : version_(version), level_(level), side_(side(version)), dark(cells()), fixed_(cells()) {}

    void draw(const std::vector<uint8_t> &data) {
        for (int i = 0; i < side_; ++i) {
            fix(6, i, i % 2 == 0);
            fix(i, 6, i % 2 == 0);
        }
        for (const auto &[x, y] : {std::pair{3, 3}, {side_ - 4, 3}, {3, side_ - 4}}) square(x, y, 4, 2, 4);
        const std::vector<int> centres = alignment_centres(version_);
        for (const int x : centres)
            for (const int y : centres)
                if (!(x == 6 && (y == 6 || y == centres.back())) && !(y == 6 && x == centres.back())) square(x, y, 2, 1, -1);
        format(0);
        if (version_ >= 7) version();
        place(interleaved(data));
        int best = 0, least = 0;
        for (int mask = 0; mask < 8; ++mask) {
            cover(mask);
            format(mask);
            const int found = penalty();
            if (mask == 0 || found < least) {
                best = mask;
                least = found;
            }
            cover(mask);  // off again
        }
        cover(best);
        format(best);
    }

private:
    std::vector<std::vector<bool>> cells() const { return std::vector<std::vector<bool>>(static_cast<size_t>(side_), std::vector<bool>(static_cast<size_t>(side_), false)); }
    bool at(int x, int y) const { return dark[static_cast<size_t>(y)][static_cast<size_t>(x)]; }
    bool fixed(int x, int y) const { return fixed_[static_cast<size_t>(y)][static_cast<size_t>(x)]; }
    void set(int x, int y, bool on) { dark[static_cast<size_t>(y)][static_cast<size_t>(x)] = on; }
    void fix(int x, int y, bool on) {
        set(x, y, on);
        fixed_[static_cast<size_t>(y)][static_cast<size_t>(x)] = true;
    }
    // Rings about a centre, dark but for those at the two distances.
    void square(int x, int y, int reach, int light, int light_too) {
        for (int dy = -reach; dy <= reach; ++dy)
            for (int dx = -reach; dx <= reach; ++dx) {
                const int ring = std::max(std::abs(dx), std::abs(dy));
                if (x + dx >= 0 && x + dx < side_ && y + dy >= 0 && y + dy < side_) fix(x + dx, y + dy, ring != light && ring != light_too);
            }
    }
    void format(int mask) {
        const int data = kFormat[level_] << 3 | mask;
        int rest = data;
        for (int i = 0; i < 10; ++i) rest = (rest << 1) ^ ((rest >> 9) * 0x537);
        const int bits = (data << 10 | rest) ^ 0x5412;
        for (int i = 0; i < 15; ++i) {
            const bool on = (bits >> i) & 1;
            // Round the first finder, past the timing pattern, and split between the other two.
            if (i < 8) fix(8, i < 6 ? i : i + 1, on);
            else fix(i == 8 ? 7 : 14 - i, 8, on);
            if (i < 8) fix(side_ - 1 - i, 8, on);
            else fix(8, side_ - 15 + i, on);
        }
        // The two bits by the corner: 7 lies at (8, 8).
        fix(8, side_ - 8, true);
    }
    void version() {
        int rest = version_;
        for (int i = 0; i < 12; ++i) rest = (rest << 1) ^ ((rest >> 11) * 0x1f25);
        const int bits = version_ << 12 | rest;
        for (int i = 0; i < 18; ++i) {
            const int across = side_ - 11 + i % 3, down = i / 3;
            fix(across, down, (bits >> i) & 1);
            fix(down, across, (bits >> i) & 1);
        }
    }
    std::vector<uint8_t> interleaved(const std::vector<uint8_t> &data) const {
        const size_t blocks = kBlocks[level_][version_ - 1], check = kCheck[level_][version_ - 1], all = static_cast<size_t>(codewords(version_));
        const size_t length = all / blocks - check, longer = all % blocks;  // the last blocks hold one codeword more
        std::vector<std::vector<uint8_t>> parts, checks;
        size_t from = 0;
        for (size_t i = 0; i < blocks; ++i) {
            const size_t count = length + (i >= blocks - longer ? 1 : 0);
            parts.emplace_back(data.begin() + static_cast<std::ptrdiff_t>(from), data.begin() + static_cast<std::ptrdiff_t>(from + count));
            checks.push_back(check_codewords(parts.back(), static_cast<int>(check)));
            from += count;
        }
        std::vector<uint8_t> out;
        for (size_t k = 0; k <= length; ++k)
            for (const auto &part : parts)
                if (k < part.size()) out.push_back(part[k]);
        for (size_t k = 0; k < check; ++k)
            for (const auto &part : checks) out.push_back(part[k]);
        return out;
    }
    void place(const std::vector<uint8_t> &bytes) {
        size_t bit = 0;
        bool up = true;
        for (int right = side_ - 1; right >= 1; right -= 2, up = !up) {
            if (right == 6) right = 5;  // the timing pattern's column
            for (int i = 0; i < side_; ++i)
                for (const int x : {right, right - 1}) {
                    const int y = up ? side_ - 1 - i : i;
                    if (fixed(x, y) || bit >= bytes.size() * 8) continue;
                    set(x, y, (bytes[bit / 8] >> (7 - bit % 8)) & 1);
                    ++bit;
                }
        }
    }
    void cover(int mask) {
        for (int y = 0; y < side_; ++y)
            for (int x = 0; x < side_; ++x) {
                if (fixed(x, y)) continue;
                const int product = x * y;
                const int kinds[] = {(x + y) % 2, y % 2, x % 3, (x + y) % 3, (x / 3 + y / 2) % 2, product % 2 + product % 3, (product % 2 + product % 3) % 2, ((x + y) % 2 + product % 3) % 2};
                if (kinds[mask] == 0) set(x, y, !at(x, y));
            }
    }
    int penalty() const {
        int out = 0, count = 0;
        for (int i = 0; i < side_; ++i) {
            out += line([&](int k) { return at(k, i); });
            out += line([&](int k) { return at(i, k); });
        }
        for (int y = 0; y < side_; ++y)
            for (int x = 0; x < side_; ++x) {
                count += at(x, y);
                if (x + 1 < side_ && y + 1 < side_ && at(x, y) == at(x + 1, y) && at(x, y) == at(x, y + 1) && at(x, y) == at(x + 1, y + 1)) out += 3;
            }
        // Ten for every whole twentieth that the dark share lies beyond the nearest one to a half.
        const int total = side_ * side_, off = std::abs(count * 20 - total * 10);
        return out + ((off + total - 1) / total - 1) * 10;
    }
    // Runs of five and more, and what looks like a finder: 1:1:3:1:1 with four light on one side.
    template <class At>
    int line(const At &at) const {
        std::vector<int> runs(1, 0);  // light, dark, light, ... with the quiet zone at both ends
        int out = 0;
        for (int i = 0; i < side_; ++i) {
            const bool on = at(i);
            if (on != (runs.size() % 2 == 0)) runs.push_back(0);
            ++runs.back();
        }
        for (const int run : runs)
            if (run >= 5) out += run - 2;
        if (runs.size() % 2 == 0) runs.push_back(0);
        runs.front() += side_;
        runs.back() += side_;
        for (size_t i = 1; i + 5 < runs.size(); i += 2) {
            const int one = runs[i], before = runs[i - 1], after = runs[i + 5];
            if (runs[i + 1] != one || runs[i + 2] != 3 * one || runs[i + 3] != one || runs[i + 4] != one) continue;
            if (before >= 4 * one && after >= one) out += 40;
            if (after >= 4 * one && before >= one) out += 40;
        }
        return out;
    }

    int version_, level_, side_;

public:
    std::vector<std::vector<bool>> dark;

private:
    std::vector<std::vector<bool>> fixed_;
};

}  // namespace

std::vector<std::vector<bool>> qr_code(const std::string &text) {
    for (int version = 1; version <= 40; ++version) {
        Bits bits = message(text, version);
        // The length must fit its field: 8 bits for the bytes of the small versions, which hold fewer anyway.
        const auto fits = [&](int level) { return bits.size() <= static_cast<size_t>(data_codewords(version, level)) * 8; };
        if (!fits(0)) continue;
        int level = 0;
        while (level + 1 < kLevels && fits(level + 1)) ++level;
        const size_t room = static_cast<size_t>(data_codewords(version, level)) * 8;
        bits.add(0, static_cast<int>(std::min<size_t>(4, room - bits.size())));
        std::vector<uint8_t> data = bits.bytes();
        for (uint8_t pad = 0xec; data.size() < room / 8; pad ^= 0xec ^ 0x11) data.push_back(pad);
        Symbol symbol(version, level);
        symbol.draw(data);
        return symbol.dark;
    }
    throw ValueError("This is more than a QR code holds.");
}

}  // namespace desktop
}  // namespace kerfkite
