#include "ids/xml.h"
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace ids {

std::string XmlNode::attr(const std::string& a, const std::string& def) const {
    auto it = attrs.find(a);
    return it == attrs.end() ? def : it->second;
}
double XmlNode::num(const std::string& a, double def) const {
    auto it = attrs.find(a);
    if (it == attrs.end() || it->second.empty()) return def;
    char* end = nullptr;
    double v = std::strtod(it->second.c_str(), &end);
    return end == it->second.c_str() ? def : v;
}
long long XmlNode::integer(const std::string& a, long long def) const {
    auto it = attrs.find(a);
    if (it == attrs.end() || it->second.empty()) return def;
    char* end = nullptr;
    long long v = std::strtoll(it->second.c_str(), &end, 10);
    return end == it->second.c_str() ? def : v;
}
const XmlNode* XmlNode::child(const std::string& n) const {
    for (auto& c : children) if (c->name == n) return c.get();
    return nullptr;
}
std::vector<const XmlNode*> XmlNode::all(const std::string& n) const {
    std::vector<const XmlNode*> r;
    for (auto& c : children) if (c->name == n) r.push_back(c.get());
    return r;
}

namespace {

void appendUtf8(std::string& out, unsigned long cp) {
    if (cp < 0x80) out += static_cast<char>(cp);
    else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
    else { out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
}

std::string decode(const std::string& s) {
    if (s.find('&') == std::string::npos) return s;
    std::string out; out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') { out += s[i]; continue; }
        std::size_t semi = s.find(';', i);
        if (semi == std::string::npos) { out += s[i]; continue; }
        std::string ent = s.substr(i + 1, semi - i - 1);
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (!ent.empty() && ent[0] == '#') {
            unsigned long cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? std::strtoul(ent.c_str() + 2, nullptr, 16) : std::strtoul(ent.c_str() + 1, nullptr, 10);
            appendUtf8(out, cp);
        } else { out += s.substr(i, semi - i + 1); }
        i = semi;
    }
    return out;
}

struct Parser {
    const std::string& t;
    std::size_t p = 0;
    explicit Parser(const std::string& s) : t(s) {}
    [[noreturn]] void fail(const char* m) {
        std::size_t line = 1; for (std::size_t i = 0; i < p && i < t.size(); ++i) if (t[i] == '\n') ++line;
        throw std::runtime_error(std::string("XML: ") + m + " at line " + std::to_string(line));
    }
    bool starts(const char* s) const { return t.compare(p, std::char_traits<char>::length(s), s) == 0; }
    void skipWs() { while (p < t.size() && (t[p] == ' ' || t[p] == '\t' || t[p] == '\n' || t[p] == '\r')) ++p; }
    void skipPast(const char* s) {
        std::size_t q = t.find(s, p);
        if (q == std::string::npos) fail("unterminated construct");
        p = q + std::char_traits<char>::length(s);
    }
    void skipDoctype() {
        int depth = 0;
        for (; p < t.size(); ++p) {
            if (t[p] == '[') ++depth; else if (t[p] == ']') --depth;
            else if (t[p] == '>' && depth <= 0) { ++p; return; }
        }
        fail("unterminated DOCTYPE");
    }
    // Skips prolog-like constructs; returns true if something was skipped.
    bool skipMisc() {
        if (starts("<?")) { skipPast("?>"); return true; }
        if (starts("<!--")) { skipPast("-->"); return true; }
        if (starts("<!DOCTYPE")) { skipDoctype(); return true; }
        return false;
    }
    std::string name() {
        std::size_t s = p;
        while (p < t.size() && !std::isspace(static_cast<unsigned char>(t[p])) && t[p] != '>' && t[p] != '/' && t[p] != '=') ++p;
        if (s == p) fail("expected a name");
        return t.substr(s, p - s);
    }
    std::unique_ptr<XmlNode> element() {
        if (t[p] != '<') fail("expected '<'");
        ++p;
        auto n = std::make_unique<XmlNode>();
        n->name = name();
        for (;;) {
            skipWs();
            if (p >= t.size()) fail("unexpected end in tag");
            if (t[p] == '/') { if (p + 1 >= t.size() || t[p + 1] != '>') fail("expected '/>'"); p += 2; return n; }
            if (t[p] == '>') { ++p; break; }
            std::string a = name();
            skipWs();
            if (p >= t.size() || t[p] != '=') fail("expected '=' after attribute name");
            ++p; skipWs();
            if (p >= t.size() || (t[p] != '"' && t[p] != '\'')) fail("expected quoted attribute value");
            char q = t[p++];
            std::size_t e = t.find(q, p);
            if (e == std::string::npos) fail("unterminated attribute value");
            n->attrs[a] = decode(t.substr(p, e - p));
            p = e + 1;
        }
        // content
        for (;;) {
            if (p >= t.size()) fail("unexpected end of document");
            if (starts("</")) {
                p += 2; std::string close = name(); skipWs();
                if (close != n->name) fail("mismatched closing tag");
                if (p >= t.size() || t[p] != '>') fail("expected '>'");
                ++p; return n;
            }
            if (starts("<![CDATA[")) {
                p += 9; std::size_t e = t.find("]]>", p);
                if (e == std::string::npos) fail("unterminated CDATA");
                n->text += t.substr(p, e - p); p = e + 3; continue;
            }
            if (starts("<!--") || starts("<?")) { skipMisc(); continue; }
            if (t[p] == '<') { n->children.push_back(element()); continue; }
            std::size_t e = t.find('<', p);
            if (e == std::string::npos) e = t.size();
            n->text += decode(t.substr(p, e - p));
            p = e;
        }
    }
};

}  // namespace

std::unique_ptr<XmlNode> parseXml(const std::string& text) {
    Parser ps(text);
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF) ps.p = 3;  // UTF-8 BOM
    for (;;) {
        ps.skipWs();
        if (ps.p >= text.size()) ps.fail("no root element");
        if (!ps.skipMisc()) break;
    }
    return ps.element();
}

std::unique_ptr<XmlNode> loadXmlFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path);
    std::stringstream ss; ss << f.rdbuf();
    return parseXml(ss.str());
}

std::string xmlEscape(const std::string& s) {
    std::string o; o.reserve(s.size());
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default: o += c;
        }
    }
    return o;
}

}  // namespace ids
