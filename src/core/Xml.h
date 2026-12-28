// A small XML reader for the files of macOS packages: the table of contents of a xar archive, the Distribution and
// PackageInfo of a .pkg, and the property list of a disk image.
//
// It keeps elements, their attributes in document order and their text (character data and CDATA sections, entities
// resolved). Comments, processing instructions and the document type are skipped, and entities that a document declares
// are refused. Namespaces are names like any other. The input comes from packages of anyone: its size, the depth of the
// elements and their number are limited (Xml.cpp).
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kompou::xml {

struct Node {
    std::string name;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<Node> children;  // the elements inside, in document order
    std::string text;            // the character data directly inside, joined

    /// The value of an attribute, or null.
    const std::string* attribute(std::string_view name) const;
    std::string attributeOr(std::string_view name, std::string fallback = {}) const;
    /// The first element inside with this name, or null.
    const Node* child(std::string_view name) const;
    /// Every element inside with this name.
    std::vector<const Node*> all(std::string_view name) const;
};

/// The root element of `text`. Throws std::runtime_error, with the byte offset, when it is not well-formed or beyond the
/// limits.
Node parse(std::string_view text);

/// `text` without the white space at its start and end.
std::string trimmed(std::string_view text);

} // namespace kompou::xml
