#include "finder.hpp"

#include <algorithm>

#include "../../../core/src/python_text.hpp"
#include "commands.hpp"

namespace kerfkite {
namespace desktop {
namespace workbench {

int rank(const Named &item, const std::string &query) {
    if (query.empty()) return item.tab ? 3 : 0;
    const std::string all = item.label + " " + item.scope + " " + item.keywords;
    const Words parts = words_of(query), names = words_of(item.label);
    for (const std::string &part : parts)
        if (all.find(part) == std::string::npos) return -1;
    int score = item.label == query ? 100 : item.label.compare(0, query.size(), query) == 0 ? 65 : item.label.find(query) != std::string::npos ? 48 : 0;
    for (const std::string &part : parts) {
        if (std::find(names.begin(), names.end(), part) != names.end()) score += 14;
        else if (item.label.find(part) != std::string::npos) score += 8;
        else if (item.keywords.find(part) != std::string::npos) score += 5;
    }
    return score;
}

std::vector<size_t> search(const std::vector<Named> &items, const std::string &query, size_t most) {
    std::vector<std::pair<int, size_t>> hits;
    for (size_t i = 0; i < items.size(); ++i) {
        const int score = rank(items[i], query);
        if (score >= 0) hits.emplace_back(score, i);
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    std::vector<size_t> out;
    for (size_t i = 0; i < hits.size() && i < most; ++i) out.push_back(hits[i].second);
    return out;
}

namespace {

// Text as it reads: links by their words, without the marks for code, emphasis and tables.
std::string unmarked(const std::string &line) {
    std::string out;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == ']' && i + 1 < line.size() && line[i + 1] == '(') {
            const size_t close = line.find(')', i);
            i = close == std::string::npos ? line.size() : close;
        } else if (c == '|') out += ' ';
        else if (c != '`' && c != '*' && c != '[' && !(c == '!' && i + 1 < line.size() && line[i + 1] == '[')) out += c;
    }
    const auto points = kerfkite::detail::code_points(out);
    return kerfkite::detail::python_strip(out, points);
}

// As GitHub names a heading's place: small letters, digits, hyphens and underscores, a hyphen for each space.
std::string anchor_of(const std::string &title) {
    std::string out;
    const std::string small = lower(title);
    for (const auto &c : kerfkite::detail::code_points(small)) {
        if (c.code == ' ') out += '-';
        else if (c.code == '-' || kerfkite::detail::python_word(c.code)) out += small.substr(c.begin, c.end - c.begin);
    }
    return out;
}

}  // namespace

std::vector<Heading> headings(const std::string &markdown) {
    std::vector<Heading> out;
    bool code = false;
    for (size_t at = 0; at < markdown.size();) {
        const size_t end = std::min(markdown.find('\n', at), markdown.size());
        std::string line = markdown.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.compare(0, 3, "```") == 0) {
            code = !code;
            continue;
        }
        const size_t level = line.find_first_not_of('#');
        if (!code && level != std::string::npos && level > 0 && level <= 6 && line[level] == ' ') {
            Heading next;
            next.level = static_cast<int>(level);
            next.title = unmarked(line.substr(level));
            next.anchor = anchor_of(next.title);
            const auto same = std::count_if(out.begin(), out.end(), [&](const Heading &h) { return h.anchor == next.anchor; });
            if (same) next.anchor += "-" + plain(static_cast<double>(same), 0);
            out.push_back(std::move(next));
        } else if (!out.empty()) {
            const std::string words = code ? line : unmarked(line);
            if (!words.empty() && words.find_first_not_of("-: ") != std::string::npos) out.back().text += (out.back().text.empty() ? "" : " ") + words;
        }
    }
    return out;
}

std::vector<Found> search_guides(const std::vector<std::vector<Heading>> &guides, const std::string &query, size_t most) {
    const Words parts = words_of(lower(query));
    std::vector<Found> named, others;
    if (parts.empty()) return named;
    for (size_t g = 0; g < guides.size(); ++g)
        for (size_t h = 0; h < guides[g].size(); ++h) {
            const std::string title = lower(guides[g][h].title), text = lower(guides[g][h].text);
            const auto in = [&](const std::string &where, const std::string &part) { return where.find(part) != std::string::npos; };
            if (!std::all_of(parts.begin(), parts.end(), [&](const std::string &part) { return in(title, part) || in(text, part); })) continue;
            const bool by_name = std::any_of(parts.begin(), parts.end(), [&](const std::string &part) { return in(title, part); });
            // A few words around the first one found, cut between words.
            const std::string &whole = guides[g][h].text;
            size_t at = text.size() == whole.size() ? text.find(parts.front()) : 0;
            if (at == std::string::npos) at = 0;
            size_t from = at < 40 ? 0 : whole.rfind(' ', at - 40);
            from = from == std::string::npos ? 0 : from;
            const size_t to = whole.size() < from + 120 ? whole.size() : std::min(whole.find(' ', from + 120), whole.size());
            const size_t first = whole.empty() ? 0 : std::min(whole.find_first_not_of(' ', from), to);
            Found hit{g, h, (first ? "…" : "") + whole.substr(first, to - first) + (to < whole.size() ? "…" : "")};
            (by_name ? named : others).push_back(std::move(hit));
        }
    named.insert(named.end(), std::make_move_iterator(others.begin()), std::make_move_iterator(others.end()));
    if (named.size() > most) named.resize(most);
    return named;
}

}  // namespace workbench
}  // namespace desktop
}  // namespace kerfkite
