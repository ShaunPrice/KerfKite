// A small reader of XML for the drawings and settings of other programs: elements, their attributes and text, with
// namespaces. It keeps to what is well formed and refuses document type declarations, so no entity can be declared,
// nothing outside the text is ever fetched and nothing expands.
#ifndef KERFKITE_DESKTOP_FILES_XML_HPP
#define KERFKITE_DESKTOP_FILES_XML_HPP

#include <deque>
#include <string>
#include <vector>

namespace kerfkite {
namespace desktop {
namespace files {

struct XmlAttribute {
    std::string name, local, space, value;  // name as written, with its prefix; space: the namespace, or empty
};

struct XmlNode {
    std::string name, local, space, text;  // text: its own, without its children's
    std::vector<XmlAttribute> attributes;
    std::vector<const XmlNode *> children;

    const std::string *attribute(const char *name) const;  // by the name as written; null when it is missing
    std::vector<const XmlNode *> named(const char *name) const;  // the children of that name
};

struct Xml {
    std::deque<XmlNode> nodes;  // in the order they begin; the first is the root
};

// `text` is UTF-8. Throws ValueError with the line and the reason.
Xml parse_xml(const std::string &text, size_t most_elements);

}  // namespace files
}  // namespace desktop
}  // namespace kerfkite

#endif
