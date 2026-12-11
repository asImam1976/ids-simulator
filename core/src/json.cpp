#include "ids/json.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace ids {

namespace {
struct Parser {
    const std::string& s;
    std::size_t p = 0;
    [[noreturn]] void fail(const char* msg) {
        throw std::runtime_error(std::string("JSON parse error at offset ") + std::to_string(p) + ": " + msg);
    }
    void ws() {
        while (p < s.size()) {
            char c = s[p];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { ++p; continue; }
            // allow // comments in config files
            if (c == '/' && p + 1 < s.size() && s[p + 1] == '/') { while (p < s.size() && s[p] != '\n') ++p; continue; }
            break;
        }
    }
    Json value() {
        ws();
        if (p >= s.size()) fail("unexpected end");
        char c = s[p];
        if (c == '{') return object();
        if (c == '[') return array();
        if (c == '"') return Json(string());
        if (s.compare(p, 4, "true") == 0) { p += 4; return Json(true); }
        if (s.compare(p, 5, "false") == 0) { p += 5; return Json(false); }
        if (s.compare(p, 4, "null") == 0) { p += 4; return Json(); }
        return number();
    }
    Json number() {
        std::size_t start = p;
        if (s[p] == '-' || s[p] == '+') ++p;
        while (p < s.size() && (isdigit(static_cast<unsigned char>(s[p])) || s[p] == '.' || s[p] == 'e' || s[p] == 'E' || s[p] == '-' || s[p] == '+')) ++p;
        if (start == p) fail("bad value");
        return Json(std::stod(s.substr(start, p - start)));
    }
    std::string string() {
        ++p;  // opening quote
        std::string out;
        while (p < s.size() && s[p] != '"') {
            char c = s[p++];
            if (c == '\\') {
                if (p >= s.size()) fail("bad escape");
                char e = s[p++];
                switch (e) {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'u': {
                        if (p + 4 > s.size()) fail("bad unicode escape");
                        unsigned cp = static_cast<unsigned>(std::stoul(s.substr(p, 4), nullptr, 16)); p += 4;
                        if (cp < 0x80) out += static_cast<char>(cp);
                        else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
                        else { out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
                        break;
                    }
                    default: out += e;
                }
            } else out += c;
        }
        if (p >= s.size()) fail("unterminated string");
        ++p;
        return out;
    }
    Json array() {
        ++p; Json a = Json::array(); ws();
        if (p < s.size() && s[p] == ']') { ++p; return a; }
        for (;;) {
            a.push(value()); ws();
            if (p < s.size() && s[p] == ',') { ++p; ws(); if (p < s.size() && s[p] == ']') { ++p; return a; } continue; }
            if (p < s.size() && s[p] == ']') { ++p; return a; }
            fail("expected , or ]");
        }
    }
    Json object() {
        ++p; Json o = Json::object(); ws();
        if (p < s.size() && s[p] == '}') { ++p; return o; }
        for (;;) {
            ws();
            if (p >= s.size() || s[p] != '"') fail("expected key");
            std::string k = string(); ws();
            if (p >= s.size() || s[p] != ':') fail("expected :");
            ++p;
            o[k] = value(); ws();
            if (p < s.size() && s[p] == ',') { ++p; ws(); if (p < s.size() && s[p] == '}') { ++p; return o; } continue; }
            if (p < s.size() && s[p] == '}') { ++p; return o; }
            fail("expected , or }");
        }
    }
};

void escape(std::string& out, const std::string& v) {
    out += '"';
    for (char c : v) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            case '\r': out += "\\r"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
                else out += c;
        }
    }
    out += '"';
}
}  // namespace

const Json& Json::operator[](const std::string& k) const {
    static const Json null;
    if (type_ != Type::Object) return null;
    auto it = obj_.find(k);
    return it == obj_.end() ? null : it->second;
}
Json& Json::operator[](const std::string& k) {
    if (type_ != Type::Object) *this = object();
    return obj_[k];
}
const Json& Json::operator[](std::size_t i) const {
    static const Json null;
    return (type_ == Type::Array && i < arr_.size()) ? arr_[i] : null;
}

Json Json::parse(const std::string& text) { Parser ps{text}; Json v = ps.value(); return v; }

Json Json::loadFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + path);
    std::stringstream ss; ss << f.rdbuf();
    try { return parse(ss.str()); }
    catch (const std::exception& e) { throw std::runtime_error(path + ": " + e.what()); }
}

void Json::saveFile(const std::string& path, int indent) const {
    std::ofstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("cannot write " + path);
    f << dump(indent) << "\n";
}

std::string Json::dump(int indent) const { std::string out; dumpTo(out, indent, 0); return out; }

void Json::dumpTo(std::string& out, int indent, int level) const {
    auto nl = [&](int lvl) { if (indent >= 0) { out += '\n'; out.append(static_cast<std::size_t>(lvl * indent), ' '); } };
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += b_ ? "true" : "false"; break;
        case Type::Number: {
            if (!std::isfinite(d_)) { out += "null"; break; }
            char b[32];
            if (d_ == std::floor(d_) && std::fabs(d_) < 1e15) std::snprintf(b, sizeof b, "%.0f", d_);
            else {
                // shortest representation that round-trips exactly (replays depend on it)
                std::snprintf(b, sizeof b, "%.15g", d_);
                if (std::strtod(b, nullptr) != d_) std::snprintf(b, sizeof b, "%.17g", d_);
            }
            out += b; break;
        }
        case Type::String: escape(out, s_); break;
        case Type::Array: {
            out += '[';
            for (std::size_t i = 0; i < arr_.size(); ++i) { if (i) out += ','; nl(level + 1); arr_[i].dumpTo(out, indent, level + 1); }
            if (!arr_.empty()) nl(level);
            out += ']'; break;
        }
        case Type::Object: {
            out += '{'; bool first = true;
            for (auto& [k, v] : obj_) {
                if (!first) out += ',';
                first = false; nl(level + 1); escape(out, k); out += indent >= 0 ? ": " : ":"; v.dumpTo(out, indent, level + 1);
            }
            if (!obj_.empty()) nl(level);
            out += '}'; break;
        }
    }
}

}  // namespace ids
