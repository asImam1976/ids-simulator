// IDS Engine - minimal dependency-free XML reader (DOM) for OpenDRIVE and OpenStreetMap files.
// Supports elements, attributes, text, comments, CDATA, processing instructions, DOCTYPE and the
// five predefined entities plus numeric character references. Namespaces are kept as prefixes.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ids {

struct XmlNode {
    std::string name;
    std::map<std::string, std::string> attrs;
    std::string text;  // concatenated character data / CDATA directly inside this element
    std::vector<std::unique_ptr<XmlNode>> children;

    bool has(const std::string& a) const { return attrs.count(a) > 0; }
    std::string attr(const std::string& a, const std::string& def = "") const;
    double num(const std::string& a, double def = 0) const;
    long long integer(const std::string& a, long long def = 0) const;
    const XmlNode* child(const std::string& n) const;           // first child with this name
    std::vector<const XmlNode*> all(const std::string& n) const;  // all children with this name
};

// Parses a whole document and returns its root element. Throws std::runtime_error on malformed input.
std::unique_ptr<XmlNode> parseXml(const std::string& text);
std::unique_ptr<XmlNode> loadXmlFile(const std::string& path);
std::string xmlEscape(const std::string& s);

}  // namespace ids
