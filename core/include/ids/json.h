// IDS Engine - minimal dependency-free JSON reader/writer used for profiles, lessons and reports.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <stdexcept>

namespace ids {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), b_(b) {}
    Json(double d) : type_(Type::Number), d_(d) {}
    Json(int i) : type_(Type::Number), d_(i) {}
    Json(long i) : type_(Type::Number), d_(static_cast<double>(i)) {}
    Json(long long i) : type_(Type::Number), d_(static_cast<double>(i)) {}
    Json(unsigned long long i) : type_(Type::Number), d_(static_cast<double>(i)) {}
    Json(unsigned i) : type_(Type::Number), d_(i) {}
    Json(const char* s) : type_(Type::String), s_(s) {}
    Json(std::string s) : type_(Type::String), s_(std::move(s)) {}
    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isObject() const { return type_ == Type::Object; }
    bool isArray() const { return type_ == Type::Array; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }

    // Accessors with defaults (never throw on missing keys).
    double num(double def = 0) const { return type_ == Type::Number ? d_ : (type_ == Type::Bool ? (b_ ? 1 : 0) : def); }
    bool boolean(bool def = false) const { return type_ == Type::Bool ? b_ : (type_ == Type::Number ? d_ != 0 : def); }
    const std::string& str() const { static const std::string e; return type_ == Type::String ? s_ : e; }
    std::string str(const std::string& def) const { return type_ == Type::String ? s_ : def; }

    bool has(const std::string& k) const { return type_ == Type::Object && obj_.count(k) > 0; }
    const Json& operator[](const std::string& k) const;
    Json& operator[](const std::string& k);  // creates object/key
    const Json& operator[](std::size_t i) const;
    const Json& operator[](int i) const { return (*this)[static_cast<std::size_t>(i)]; }
    std::size_t size() const { return type_ == Type::Array ? arr_.size() : (type_ == Type::Object ? obj_.size() : 0); }
    void push(Json v) { if (type_ != Type::Array) { *this = array(); } arr_.push_back(std::move(v)); }
    const std::vector<Json>& items() const { return arr_; }
    const std::map<std::string, Json>& members() const { return obj_; }

    double get(const std::string& k, double def) const { return has(k) ? (*this)[k].num(def) : def; }
    std::string get(const std::string& k, const char* def) const { return has(k) ? (*this)[k].str(def) : std::string(def); }
    bool getBool(const std::string& k, bool def) const { return has(k) ? (*this)[k].boolean(def) : def; }

    static Json parse(const std::string& text);
    static Json loadFile(const std::string& path);
    std::string dump(int indent = -1) const;
    void saveFile(const std::string& path, int indent = 2) const;

private:
    void dumpTo(std::string& out, int indent, int level) const;
    Type type_ = Type::Null;
    bool b_ = false;
    double d_ = 0;
    std::string s_;
    std::vector<Json> arr_;
    std::map<std::string, Json> obj_;
};

}  // namespace ids
