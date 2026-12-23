#include "xml.hpp"

#include <algorithm>
#include <utility>

#include "kerfkite/errors.hpp"

namespace kerfkite {
namespace desktop {
namespace files {

namespace {

constexpr size_t kDeepest = 1000;
const char *kXmlSpace = "http://www.w3.org/XML/1998/namespace", *kXmlnsSpace = "http://www.w3.org/2000/xmlns/";

class Reader {
public:
    Reader(const std::string &text, size_t most) : text_(text), most_(most) {}

    Xml read() {
        for (size_t i = 0; i < text_.size(); ++i) {
            const unsigned char c = static_cast<unsigned char>(text_[i]);
            if (c < 0x20 && c != '\t' && c != '\n' && c != '\r') at_ = i, fail("a control character");
        }
        if (starts("<?xml") && at_ + 5 < text_.size() && white(text_[at_ + 5])) past("?>");
        while (at_ < text_.size()) {
            if (text_[at_] == '<') mark();
            else words();
        }
        if (!open_.empty()) fail("<" + open_.back()->name + "> is not closed");
        if (out_.nodes.empty()) fail("there is no element");
        return std::move(out_);
    }

private:
    [[noreturn]] void fail(const std::string &what) const {
        throw ValueError("line " + std::to_string(1 + std::count(text_.begin(), text_.begin() + static_cast<std::ptrdiff_t>(std::min(at_, text_.size())), '\n')) + ": " + what);
    }
    static bool white(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
    static bool starter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':' || static_cast<unsigned char>(c) >= 0x80; }
    static bool inner(char c) { return starter(c) || (c >= '0' && c <= '9') || c == '-' || c == '.'; }
    bool starts(const char *mark) const { return text_.compare(at_, std::char_traits<char>::length(mark), mark) == 0; }
    void past(const char *end) {
        const size_t found = text_.find(end, at_);
        if (found == std::string::npos) fail(std::string("no ") + end);
        at_ = found + std::char_traits<char>::length(end);
    }
    bool skip() {
        const size_t from = at_;
        while (at_ < text_.size() && white(text_[at_])) ++at_;
        return at_ > from;
    }
    std::string name() {
        const size_t from = at_;
        if (at_ >= text_.size() || !starter(text_[at_])) fail("a name is missing");
        while (at_ < text_.size() && inner(text_[at_])) ++at_;
        std::string found = text_.substr(from, at_ - from);
        const size_t colon = found.find(':');
        if (colon != std::string::npos && (colon == 0 || colon + 1 == found.size() || found.find(':', colon + 1) != std::string::npos || !starter(found[colon + 1])))
            fail("the name " + found);
        return found;
    }
    void reference(std::string &to) {
        const size_t end = text_.find(';', at_);
        if (end == std::string::npos || end - at_ > 12) fail("an & that begins no character");
        const std::string what = text_.substr(at_ + 1, end - at_ - 1);
        static const std::pair<const char *, char> known[] = {{"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}};
        for (const auto &each : known)
            if (what == each.first) {
                to += each.second;
                at_ = end + 1;
                return;
            }
        const bool hex = what.size() > 1 && what[1] == 'x';
        if (what.size() < (hex ? 3u : 2u) || what[0] != '#') fail("&" + what + "; is not known");
        unsigned long code = 0;
        for (size_t i = hex ? 2 : 1; i < what.size(); ++i) {
            const char c = what[i];
            const int digit = c >= '0' && c <= '9' ? c - '0' : hex && c >= 'a' && c <= 'f' ? c - 'a' + 10 : hex && c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0) fail("&" + what + "; is no character");
            code = code * (hex ? 16 : 10) + static_cast<unsigned long>(digit);
            if (code > 0x10FFFF) fail("&" + what + "; is no character");
        }
        if ((code < 0x20 && code != 9 && code != 10 && code != 13) || (code >= 0xD800 && code < 0xE000) || code == 0xFFFE || code == 0xFFFF)
            fail("&" + what + "; is no character");
        const auto byte = [&](unsigned long v) { to += static_cast<char>(v); };
        if (code < 0x80) byte(code);
        else if (code < 0x800) byte(0xC0 | code >> 6), byte(0x80 | (code & 63));
        else if (code < 0x10000) byte(0xE0 | code >> 12), byte(0x80 | (code >> 6 & 63)), byte(0x80 | (code & 63));
        else byte(0xF0 | code >> 18), byte(0x80 | (code >> 12 & 63)), byte(0x80 | (code >> 6 & 63)), byte(0x80 | (code & 63));
        at_ = end + 1;
    }
    void words() {
        std::string found;
        while (at_ < text_.size() && text_[at_] != '<') {
            const char c = text_[at_];
            if (c == '&') {
                if (open_.empty()) fail("text outside the document");
                reference(found);
                continue;
            }
            if (c == ']' && starts("]]>")) fail("]]> in text");
            if (open_.empty() && !white(c)) fail("text outside the document");
            newline(found);
        }
        if (!open_.empty()) open_.back()->text += found;
    }
    void newline(std::string &to) {  // one character, with every line end as a line feed
        const char c = text_[at_++];
        if (c == '\r') {
            if (at_ < text_.size() && text_[at_] == '\n') ++at_;
            to += '\n';
        } else {
            to += c;
        }
    }
    void mark() {
        if (starts("<!--")) {
            at_ += 4;
            const size_t end = text_.find("--", at_);
            if (end == std::string::npos || end + 2 >= text_.size() || text_[end + 2] != '>') fail("a comment that does not end");
            at_ = end + 3;
        } else if (starts("<![CDATA[")) {
            if (open_.empty()) fail("text outside the document");
            const size_t from = at_ + 9;
            past("]]>");
            open_.back()->text += text_.substr(from, at_ - 3 - from);
        } else if (starts("<!")) {
            fail("document declarations are not read");
        } else if (starts("<?")) {
            at_ += 2;
            const std::string target = name();
            if (target.size() == 3 && (target[0] | 32) == 'x' && (target[1] | 32) == 'm' && (target[2] | 32) == 'l') fail("an XML declaration that is not at the start");
            past("?>");
        } else if (starts("</")) {
            at_ += 2;
            const std::string closed = name();
            skip();
            if (at_ >= text_.size() || text_[at_] != '>') fail("</" + closed + " is not finished");
            ++at_;
            if (open_.empty() || open_.back()->name != closed) fail("</" + closed + "> closes nothing");
            leave();
        } else {
            element();
        }
    }
    void leave() {
        open_.pop_back();
        spaces_.resize(marks_.back());
        marks_.pop_back();
    }
    std::string space(const std::string &prefix) const {
        for (size_t i = spaces_.size(); i-- > 0;)
            if (spaces_[i].first == prefix) return spaces_[i].second;
        if (prefix == "xml") return kXmlSpace;
        if (!prefix.empty()) fail("the prefix " + prefix + " is not declared");
        return std::string();
    }
    void element() {
        ++at_;
        if (open_.empty() && !out_.nodes.empty()) fail("a second root element");
        if (out_.nodes.size() >= most_) fail("more than " + std::to_string(most_) + " elements");
        if (open_.size() >= kDeepest) fail("elements nested too deeply");
        out_.nodes.emplace_back();
        XmlNode &node = out_.nodes.back();
        node.name = name();
        marks_.push_back(spaces_.size());
        for (;;) {
            const bool gap = skip();
            if (at_ >= text_.size()) fail("<" + node.name + " is not finished");
            if (text_[at_] == '>' || starts("/>")) break;
            if (!gap) fail("no space before an attribute");
            XmlAttribute one;
            one.name = name();
            skip();
            if (at_ >= text_.size() || text_[at_] != '=') fail(one.name + " has no value");
            ++at_;
            skip();
            const char quote = at_ < text_.size() ? text_[at_] : ' ';
            if (quote != '"' && quote != '\'') fail(one.name + " has no value in quotes");
            for (++at_; at_ < text_.size() && text_[at_] != quote;) {
                if (text_[at_] == '<') fail("< in a value");
                if (text_[at_] == '&') reference(one.value);
                else if (white(text_[at_])) one.value += ' ', at_ += starts("\r\n") ? 2 : 1;
                else one.value += text_[at_++];
            }
            if (at_ >= text_.size()) fail(one.name + " has no end to its value");
            ++at_;
            if (one.name == "xmlns") spaces_.emplace_back(std::string(), one.value);
            else if (one.name.compare(0, 6, "xmlns:") == 0) {
                if (one.value.empty()) fail("the prefix " + one.name.substr(6) + " has no namespace");
                spaces_.emplace_back(one.name.substr(6), one.value);
            }
            node.attributes.push_back(std::move(one));
            if (node.attributes.size() > 1000) fail("more than 1000 attributes");
        }
        const auto split = [this](const std::string &full, std::string &local, std::string &in, bool element) {
            const size_t colon = full.find(':');
            local = colon == std::string::npos ? full : full.substr(colon + 1);
            if (colon != std::string::npos) in = full.compare(0, 6, "xmlns:") == 0 ? kXmlnsSpace : space(full.substr(0, colon));
            else if (element) in = space(std::string());
            else if (full == "xmlns") in = kXmlnsSpace;
        };
        split(node.name, node.local, node.space, true);
        for (XmlAttribute &one : node.attributes) split(one.name, one.local, one.space, false);
        for (size_t i = 0; i < node.attributes.size(); ++i)
            for (size_t k = 0; k < i; ++k)
                if (node.attributes[i].local == node.attributes[k].local && node.attributes[i].space == node.attributes[k].space) fail(node.attributes[i].name + " is given twice");
        if (!open_.empty()) open_.back()->children.push_back(&node);
        open_.push_back(&node);
        if (text_[at_] == '/') {
            at_ += 2;
            leave();
        } else {
            ++at_;
        }
    }

    const std::string &text_;
    size_t most_, at_ = 0;
    Xml out_;
    std::vector<XmlNode *> open_;
    std::vector<std::pair<std::string, std::string>> spaces_;  // prefix and namespace, the nearest last
    std::vector<size_t> marks_;
};

}  // namespace

const std::string *XmlNode::attribute(const char *wanted) const {
    for (const XmlAttribute &one : attributes)
        if (one.name == wanted) return &one.value;
    return nullptr;
}

std::vector<const XmlNode *> XmlNode::named(const char *wanted) const {
    std::vector<const XmlNode *> out;
    for (const XmlNode *child : children)
        if (child->name == wanted) out.push_back(child);
    return out;
}

Xml parse_xml(const std::string &text, size_t most_elements) { return Reader(text, most_elements).read(); }

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite
