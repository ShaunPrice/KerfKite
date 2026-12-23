#include "doc_json.hpp"

#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace kerfkite::editor {
namespace {

// The C library's number conversions follow the locale's decimal point (Qt sets the locale from the
// environment); these read and write through it, so the editor's numbers do not depend on the locale.
char decimal_point() {
    const char *p = std::localeconv()->decimal_point;
    return p && p[0] ? p[0] : '.';
}

double read_double(std::string text) {
    const char point = decimal_point();
    if (point != '.')
        for (char &c : text)
            if (c == '.') c = point;
    return std::strtod(text.c_str(), nullptr);
}

// The shortest scientific digits of a finite, nonzero, positive value: digits d1d2…dk and n such that the value
// is 0.d1d2…dk × 10^n.
void shortest(double value, std::string &digits, int &n) {
    char buffer[64];
    for (int precision = 1; precision <= 17; ++precision) {
        std::snprintf(buffer, sizeof buffer, "%.*e", precision - 1, value);
        std::string mantissa;
        const char *p = buffer;
        for (; *p && *p != 'e' && *p != 'E'; ++p)
            if (*p >= '0' && *p <= '9') mantissa.push_back(*p);
        const int exponent = *p ? std::atoi(p + 1) : 0;
        std::string check = mantissa.substr(0, 1);
        if (mantissa.size() > 1) check += "." + mantissa.substr(1);
        check += "e" + std::to_string(exponent);
        if (read_double(check) == value || precision == 17) {
            while (mantissa.size() > 1 && mantissa.back() == '0') mantissa.pop_back();
            digits = mantissa;
            n = exponent + 1;
            return;
        }
    }
}

struct Parser {
    std::string_view text;
    size_t at = 0;

    [[noreturn]] void fail(const std::string &what) const {
        throw Value::ParseError(what + " at byte " + std::to_string(at), at);
    }
    void space() {
        while (at < text.size() && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r')) ++at;
    }
    bool take(char c) {
        if (at < text.size() && text[at] == c) {
            ++at;
            return true;
        }
        return false;
    }
    void expect(std::string_view word) {
        if (text.substr(at, word.size()) != word) fail("Unexpected text");
        at += word.size();
    }

    Value value(int depth) {
        if (depth > Value::MAX_DEPTH) fail("Nested too deeply");
        space();
        if (at >= text.size()) fail("Unexpected end of text");
        const char c = text[at];
        if (c == '{') return object(depth);
        if (c == '[') return array(depth);
        if (c == '"') return Value(string());
        if (c == 't') return expect("true"), Value(true);
        if (c == 'f') return expect("false"), Value(false);
        if (c == 'n') return expect("null"), Value(nullptr);
        if (c == '-' || (c >= '0' && c <= '9')) return number();
        fail("Unexpected character");
    }

    Value object(int depth) {
        ++at;
        Value result{Value::Object{}};
        space();
        if (take('}')) return result;
        for (;;) {
            space();
            if (at >= text.size() || text[at] != '"') fail("Expected a member name");
            std::string name = string();
            space();
            if (!take(':')) fail("Expected ':'");
            Value member = value(depth + 1);
            result.set(name, std::move(member));  // a repeated name keeps its first place and its last value
            space();
            if (take('}')) return result;
            if (!take(',')) fail("Expected ',' or '}'");
        }
    }

    Value array(int depth) {
        ++at;
        Value::Array items;
        space();
        if (take(']')) return Value(std::move(items));
        for (;;) {
            items.push_back(value(depth + 1));
            space();
            if (take(']')) return Value(std::move(items));
            if (!take(',')) fail("Expected ',' or ']'");
        }
    }

    Value number() {
        const size_t start = at;
        take('-');
        if (take('0')) {
        } else if (at < text.size() && text[at] >= '1' && text[at] <= '9') {
            while (at < text.size() && text[at] >= '0' && text[at] <= '9') ++at;
        } else {
            fail("Invalid number");
        }
        if (take('.')) {
            if (at >= text.size() || text[at] < '0' || text[at] > '9') fail("Invalid number");
            while (at < text.size() && text[at] >= '0' && text[at] <= '9') ++at;
        }
        if (at < text.size() && (text[at] == 'e' || text[at] == 'E')) {
            ++at;
            if (!take('+')) take('-');
            if (at >= text.size() || text[at] < '0' || text[at] > '9') fail("Invalid number");
            while (at < text.size() && text[at] >= '0' && text[at] <= '9') ++at;
        }
        return Value(read_double(std::string(text.substr(start, at - start))));
    }

    static void utf8(std::string &out, unsigned code) {
        if (code < 0x80) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else if (code < 0x10000) {  // includes a lone surrogate, kept as its three bytes
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }

    unsigned hex4() {
        if (at + 4 > text.size()) fail("Invalid escape");
        unsigned code = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text[at++];
            code <<= 4;
            if (c >= '0' && c <= '9') code |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') code |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') code |= static_cast<unsigned>(c - 'A' + 10);
            else fail("Invalid escape");
        }
        return code;
    }

    // One UTF-8 character from the text, validated.
    void copy_utf8(std::string &out) {
        const auto byte = [&](size_t i) { return static_cast<unsigned char>(text[i]); };
        const unsigned char lead = byte(at);
        size_t length = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : (lead >> 3) == 0x1E ? 4 : 0;
        if (!length || at + length > text.size()) fail("Text is not UTF-8");
        unsigned code = length == 1 ? lead : length == 2 ? lead & 0x1F : length == 3 ? lead & 0x0F : lead & 0x07;
        for (size_t i = 1; i < length; ++i) {
            if ((byte(at + i) & 0xC0) != 0x80) fail("Text is not UTF-8");
            code = (code << 6) | (byte(at + i) & 0x3F);
        }
        static const unsigned least[] = {0, 0, 0x80, 0x800, 0x10000};
        if (code < least[length] || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) fail("Text is not UTF-8");
        out.append(text.substr(at, length));
        at += length;
    }

    std::string string() {
        ++at;  // the opening quote
        std::string out;
        for (;;) {
            if (at >= text.size()) fail("Unterminated string");
            const char c = text[at];
            if (c == '"') {
                ++at;
                return out;
            }
            if (static_cast<unsigned char>(c) < 0x20) fail("Control character in string");
            if (c != '\\') {
                copy_utf8(out);
                continue;
            }
            ++at;
            if (at >= text.size()) fail("Invalid escape");
            const char e = text[at++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    unsigned code = hex4();
                    if (code >= 0xD800 && code <= 0xDBFF && text.substr(at, 2) == "\\u") {
                        const size_t back = at;
                        at += 2;
                        const unsigned low = hex4();
                        if (low >= 0xDC00 && low <= 0xDFFF) code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                        else at = back;
                    }
                    utf8(out, code);
                    break;
                }
                default: fail("Invalid escape");
            }
        }
    }
};

void write_string(std::string &out, const std::string &s) {
    static const char hex[] = "0123456789abcdef";
    out.push_back('"');
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        switch (c) {
            case '"': out += "\\\""; continue;
            case '\\': out += "\\\\"; continue;
            case '\b': out += "\\b"; continue;
            case '\f': out += "\\f"; continue;
            case '\n': out += "\\n"; continue;
            case '\r': out += "\\r"; continue;
            case '\t': out += "\\t"; continue;
            default: break;
        }
        if (c < 0x20) {
            out += "\\u00";
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 15]);
        } else if (c == 0xED && i + 2 < s.size() && (static_cast<unsigned char>(s[i + 1]) & 0xE0) == 0xA0) {
            // A lone surrogate, as JSON.stringify writes one.
            const unsigned code = 0xD000 | ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6) | (static_cast<unsigned char>(s[i + 2]) & 0x3F);
            out += "\\u";
            for (int shift = 12; shift >= 0; shift -= 4) out.push_back(hex[(code >> shift) & 15]);
            i += 2;
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    out.push_back('"');
}

void newline(std::string &out, int level) {
    out.push_back('\n');
    out.append(static_cast<size_t>(level) * 2, ' ');
}

}  // namespace

std::string js_number(double value) {
    if (!std::isfinite(value)) return "null";
    if (value == 0) return "0";
    std::string out;
    if (value < 0) {
        out.push_back('-');
        value = -value;
    }
    std::string digits;
    int n = 0;
    shortest(value, digits, n);
    const int k = static_cast<int>(digits.size());
    if (k <= n && n <= 21) {
        out += digits;
        out.append(static_cast<size_t>(n - k), '0');
    } else if (0 < n && n <= 21) {
        out += digits.substr(0, static_cast<size_t>(n)) + "." + digits.substr(static_cast<size_t>(n));
    } else if (-6 < n && n <= 0) {
        out += "0.";
        out.append(static_cast<size_t>(-n), '0');
        out += digits;
    } else {
        out += digits.substr(0, 1);
        if (k > 1) out += "." + digits.substr(1);
        out += n - 1 >= 0 ? "e+" : "e-";
        out += std::to_string(std::abs(n - 1));
    }
    return out;
}

Value Value::parse(std::string_view text) {
    Parser p{text};
    if (text.substr(0, 3) == "\xEF\xBB\xBF") p.at = 3;  // a byte order mark, which the browser drops too
    Value v = p.value(0);
    p.space();
    if (p.at != text.size()) p.fail("Unexpected text after the value");
    return v;
}

bool Value::as_bool() const {
    if (type_ != Type::boolean) throw std::runtime_error("Expected true or false");
    return boolean_;
}
double Value::as_number() const {
    if (type_ != Type::number) throw std::runtime_error("Expected a number");
    return number_;
}
const std::string &Value::as_string() const {
    if (type_ != Type::string) throw std::runtime_error("Expected text");
    return string_;
}
const Value::Array &Value::as_array() const {
    if (type_ != Type::array) throw std::runtime_error("Expected a list");
    return array_;
}
Value::Array &Value::as_array() {
    if (type_ != Type::array) throw std::runtime_error("Expected a list");
    return array_;
}
const Value::Object &Value::as_object() const {
    if (type_ != Type::object) throw std::runtime_error("Expected an object");
    return object_;
}
Value::Object &Value::as_object() {
    if (type_ != Type::object) throw std::runtime_error("Expected an object");
    return object_;
}

const Value *Value::find(std::string_view name) const {
    if (type_ != Type::object) return nullptr;
    for (const Member &m : object_)
        if (m.first == name) return &m.second;
    return nullptr;
}
Value *Value::find(std::string_view name) {
    if (type_ != Type::object) return nullptr;
    for (Member &m : object_)
        if (m.first == name) return &m.second;
    return nullptr;
}
void Value::set(std::string_view name, Value value) {
    if (type_ != Type::object) throw std::runtime_error("Expected an object");
    if (Value *existing = find(name)) *existing = std::move(value);
    else object_.emplace_back(std::string(name), std::move(value));
}
void Value::erase(std::string_view name) {
    if (type_ != Type::object) return;
    for (auto it = object_.begin(); it != object_.end(); ++it)
        if (it->first == name) {
            object_.erase(it);
            return;
        }
}

std::string Value::dump(bool indent) const {
    std::string out;
    write(out, indent, 0);
    return out;
}

void Value::write(std::string &out, bool indent, int level) const {
    switch (type_) {
        case Type::null: out += "null"; return;
        case Type::boolean: out += boolean_ ? "true" : "false"; return;
        case Type::number: out += js_number(number_); return;
        case Type::string: write_string(out, string_); return;
        case Type::array:
            if (array_.empty()) {
                out += "[]";
                return;
            }
            out.push_back('[');
            for (size_t i = 0; i < array_.size(); ++i) {
                if (i) out.push_back(',');
                if (indent) newline(out, level + 1);
                array_[i].write(out, indent, level + 1);
            }
            if (indent) newline(out, level);
            out.push_back(']');
            return;
        case Type::object:
            if (object_.empty()) {
                out += "{}";
                return;
            }
            out.push_back('{');
            for (size_t i = 0; i < object_.size(); ++i) {
                if (i) out.push_back(',');
                if (indent) newline(out, level + 1);
                write_string(out, object_[i].first);
                out += indent ? ": " : ":";
                object_[i].second.write(out, indent, level + 1);
            }
            if (indent) newline(out, level);
            out.push_back('}');
            return;
    }
}

bool Value::operator==(const Value &other) const {
    if (type_ != other.type_) return false;
    switch (type_) {
        case Type::null: return true;
        case Type::boolean: return boolean_ == other.boolean_;
        case Type::number: return number_ == other.number_;
        case Type::string: return string_ == other.string_;
        case Type::array: return array_ == other.array_;
        case Type::object: return object_ == other.object_;
    }
    return false;
}

}  // namespace kerfkite::editor
