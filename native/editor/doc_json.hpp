// The editor's JSON for project files: members keep the order they were read or added in, and text is written as
// JavaScript's JSON.stringify(value, null, 2) writes it, so that a project the web editor saved and the native
// editor saved unchanged are the same bytes. The core's kerfkite::Json orders names, which suits its own work
// but not a document a person keeps; the two meet as JSON text (to_core).
//
// Standard library only. Numbers are doubles, as in JavaScript. Text that is read may nest at most MAX_DEPTH
// deep and must be UTF-8; a lone surrogate written as \uD800 is kept and written back the same way.
#ifndef KERFKITE_EDITOR_DOC_JSON_HPP
#define KERFKITE_EDITOR_DOC_JSON_HPP

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kerfkite::editor {

class Value {
public:
    enum class Type { null, boolean, number, string, array, object };
    using Array = std::vector<Value>;
    using Member = std::pair<std::string, Value>;
    using Object = std::vector<Member>;

    static constexpr int MAX_DEPTH = 256;

    struct ParseError : std::runtime_error {
        size_t offset;
        ParseError(const std::string &what, size_t at) : std::runtime_error(what), offset(at) {}
    };

    Value() = default;
    Value(std::nullptr_t) {}
    Value(bool b) : type_(Type::boolean), boolean_(b) {}
    Value(double d) : type_(Type::number), number_(d) {}
    Value(int i) : type_(Type::number), number_(i) {}
    Value(std::string s) : type_(Type::string), string_(std::move(s)) {}
    Value(const char *s) : type_(Type::string), string_(s) {}
    Value(Array a) : type_(Type::array), array_(std::move(a)) {}
    Value(Object o) : type_(Type::object), object_(std::move(o)) {}

    static Value parse(std::string_view text);  // throws ParseError

    Type type() const { return type_; }
    bool is_null() const { return type_ == Type::null; }
    bool is_bool() const { return type_ == Type::boolean; }
    bool is_number() const { return type_ == Type::number; }
    bool is_string() const { return type_ == Type::string; }
    bool is_array() const { return type_ == Type::array; }
    bool is_object() const { return type_ == Type::object; }

    bool as_bool() const;
    double as_number() const;
    const std::string &as_string() const;
    const Array &as_array() const;
    Array &as_array();
    const Object &as_object() const;
    Object &as_object();

    // Object members. find gives null when the name is absent; set replaces a member in place or appends it, as
    // assigning a property in JavaScript does; erase removes it if present.
    const Value *find(std::string_view name) const;
    Value *find(std::string_view name);
    bool has(std::string_view name) const { return find(name) != nullptr; }
    void set(std::string_view name, Value value);
    void erase(std::string_view name);

    // JSON.stringify(value, null, indent ? 2 : 0).
    std::string dump(bool indent = true) const;

    bool operator==(const Value &other) const;
    bool operator!=(const Value &other) const { return !(*this == other); }

private:
    void write(std::string &out, bool indent, int level) const;

    Type type_ = Type::null;
    bool boolean_ = false;
    double number_ = 0;
    std::string string_;
    Array array_;
    Object object_;
};

// A number as JavaScript writes it (Number.prototype.toString, which JSON.stringify uses): the shortest digits
// that read back to the same double, in fixed notation from 1e-7 up to 1e21 and exponential beyond. JSON.stringify
// writes -0 as 0 and a value that is not finite as null.
std::string js_number(double value);

}  // namespace kerfkite::editor

#endif
