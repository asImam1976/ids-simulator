// IDS Engine - minimal MessagePack encoder/decoder (see msgpack.h).
#include "ids/msgpack.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace ids {
namespace msgpack {
namespace {

void put8(std::string& o, std::uint8_t v) { o.push_back(static_cast<char>(v)); }
void putBE(std::string& o, std::uint64_t v, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) o.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
}

void encodeTo(std::string& o, const Json& j) {
    switch (j.type()) {
    case Json::Type::Null: put8(o, 0xc0); break;
    case Json::Type::Bool: put8(o, j.boolean() ? 0xc3 : 0xc2); break;
    case Json::Type::Number: {
        double d = j.num();
        if (std::isfinite(d) && std::floor(d) == d && d >= -9.2e18 && d <= 1.8e19) {
            if (d >= 0) {
                std::uint64_t u = static_cast<std::uint64_t>(d);
                if (u < 0x80) put8(o, static_cast<std::uint8_t>(u));
                else if (u <= 0xff) { put8(o, 0xcc); putBE(o, u, 1); }
                else if (u <= 0xffff) { put8(o, 0xcd); putBE(o, u, 2); }
                else if (u <= 0xffffffffull) { put8(o, 0xce); putBE(o, u, 4); }
                else { put8(o, 0xcf); putBE(o, u, 8); }
            } else {
                std::int64_t s = static_cast<std::int64_t>(d);
                if (s >= -32) put8(o, static_cast<std::uint8_t>(static_cast<std::int8_t>(s)));
                else if (s >= -128) { put8(o, 0xd0); putBE(o, static_cast<std::uint64_t>(s), 1); }
                else if (s >= -32768) { put8(o, 0xd1); putBE(o, static_cast<std::uint64_t>(s), 2); }
                else if (s >= -2147483648ll) { put8(o, 0xd2); putBE(o, static_cast<std::uint64_t>(s), 4); }
                else { put8(o, 0xd3); putBE(o, static_cast<std::uint64_t>(s), 8); }
            }
        } else {
            std::uint64_t bits;
            std::memcpy(&bits, &d, 8);
            put8(o, 0xcb); putBE(o, bits, 8);
        }
        break;
    }
    case Json::Type::String: {
        const std::string& s = j.str();
        std::size_t n = s.size();
        if (n < 32) put8(o, static_cast<std::uint8_t>(0xa0 | n));
        else if (n <= 0xff) { put8(o, 0xd9); putBE(o, n, 1); }
        else if (n <= 0xffff) { put8(o, 0xda); putBE(o, n, 2); }
        else { put8(o, 0xdb); putBE(o, n, 4); }
        o += s;
        break;
    }
    case Json::Type::Array: {
        std::size_t n = j.size();
        if (n < 16) put8(o, static_cast<std::uint8_t>(0x90 | n));
        else if (n <= 0xffff) { put8(o, 0xdc); putBE(o, n, 2); }
        else { put8(o, 0xdd); putBE(o, n, 4); }
        for (const auto& v : j.items()) encodeTo(o, v);
        break;
    }
    case Json::Type::Object: {
        std::size_t n = j.size();
        if (n < 16) put8(o, static_cast<std::uint8_t>(0x80 | n));
        else if (n <= 0xffff) { put8(o, 0xde); putBE(o, n, 2); }
        else { put8(o, 0xdf); putBE(o, n, 4); }
        for (const auto& kv : j.members()) { encodeTo(o, Json(kv.first)); encodeTo(o, kv.second); }
        break;
    }
    }
}

struct Reader {
    const std::string& b;
    std::size_t p = 0;
    int depth = 0;
    std::uint8_t u8() {
        if (p >= b.size()) throw std::runtime_error("msgpack: truncated");
        return static_cast<std::uint8_t>(b[p++]);
    }
    std::uint64_t be(int n) {
        if (p + static_cast<std::size_t>(n) > b.size()) throw std::runtime_error("msgpack: truncated");
        std::uint64_t v = 0;
        for (int i = 0; i < n; ++i) v = (v << 8) | static_cast<std::uint8_t>(b[p++]);
        return v;
    }
    std::string bytes(std::size_t n) {
        if (p + n > b.size()) throw std::runtime_error("msgpack: truncated");
        std::string s = b.substr(p, n);
        p += n;
        return s;
    }
    static std::string keyText(const Json& k) {
        if (k.isString()) return k.str();
        if (k.isNumber()) {
            double d = k.num();
            char buf[40];
            if (std::floor(d) == d && std::fabs(d) < 1e18) std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(d));
            else std::snprintf(buf, sizeof buf, "%.17g", d);
            return buf;
        }
        if (k.type() == Json::Type::Bool) return k.boolean() ? "true" : "false";
        return k.dump();
    }
    Json arr(std::size_t n) {
        Json a = Json::array();
        for (std::size_t i = 0; i < n; ++i) a.push(value());
        return a;
    }
    Json map(std::size_t n) {
        Json m = Json::object();
        for (std::size_t i = 0; i < n; ++i) {
            Json k = value();
            m[keyText(k)] = value();
        }
        return m;
    }
    Json value() {
        if (++depth > 200) throw std::runtime_error("msgpack: nesting too deep");
        Json r = valueInner();
        --depth;
        return r;
    }
    Json valueInner() {
        std::uint8_t t = u8();
        if (t <= 0x7f) return Json(static_cast<int>(t));
        if (t >= 0xe0) return Json(static_cast<int>(static_cast<std::int8_t>(t)));
        if ((t & 0xf0) == 0x80) return map(t & 0x0f);
        if ((t & 0xf0) == 0x90) return arr(t & 0x0f);
        if ((t & 0xe0) == 0xa0) return Json(bytes(t & 0x1f));
        switch (t) {
        case 0xc0: return Json();
        case 0xc2: return Json(false);
        case 0xc3: return Json(true);
        case 0xc4: return Json(bytes(be(1)));
        case 0xc5: return Json(bytes(be(2)));
        case 0xc6: return Json(bytes(be(4)));
        case 0xca: { std::uint32_t bits = static_cast<std::uint32_t>(be(4)); float f; std::memcpy(&f, &bits, 4); return Json(static_cast<double>(f)); }
        case 0xcb: { std::uint64_t bits = be(8); double d; std::memcpy(&d, &bits, 8); return Json(d); }
        case 0xcc: return Json(static_cast<double>(be(1)));
        case 0xcd: return Json(static_cast<double>(be(2)));
        case 0xce: return Json(static_cast<double>(be(4)));
        case 0xcf: return Json(static_cast<double>(be(8)));
        case 0xd0: return Json(static_cast<double>(static_cast<std::int8_t>(be(1))));
        case 0xd1: return Json(static_cast<double>(static_cast<std::int16_t>(be(2))));
        case 0xd2: return Json(static_cast<double>(static_cast<std::int32_t>(be(4))));
        case 0xd3: return Json(static_cast<double>(static_cast<std::int64_t>(be(8))));
        case 0xd9: return Json(bytes(be(1)));
        case 0xda: return Json(bytes(be(2)));
        case 0xdb: return Json(bytes(be(4)));
        case 0xdc: return arr(be(2));
        case 0xdd: return arr(be(4));
        case 0xde: return map(be(2));
        case 0xdf: return map(be(4));
        // ext types are not used by BeamNG.tech; skip their payload and return null
        case 0xd4: be(1); be(1); return Json();
        case 0xd5: be(1); bytes(2); return Json();
        case 0xd6: be(1); bytes(4); return Json();
        case 0xd7: be(1); bytes(8); return Json();
        case 0xd8: be(1); bytes(16); return Json();
        case 0xc7: { std::size_t n = be(1); be(1); bytes(n); return Json(); }
        case 0xc8: { std::size_t n = be(2); be(1); bytes(n); return Json(); }
        case 0xc9: { std::size_t n = be(4); be(1); bytes(n); return Json(); }
        default: throw std::runtime_error("msgpack: invalid type byte");
        }
    }
};

}  // namespace

std::string encode(const Json& value) {
    std::string o;
    encodeTo(o, value);
    return o;
}

Json decode(const std::string& bytes) {
    Reader r{bytes};
    Json v = r.value();
    if (r.p != bytes.size()) throw std::runtime_error("msgpack: trailing bytes");
    return v;
}

}  // namespace msgpack
}  // namespace ids
