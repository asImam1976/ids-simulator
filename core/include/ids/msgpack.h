// IDS Engine - minimal dependency-free MessagePack encoder/decoder over ids::Json.
//
// Used by the optional BeamNG.tech bridge (beamng.h): the BeamNG.tech research API exchanges
// MessagePack maps over TCP. Only what that protocol needs is covered: nil, bool, integers,
// float32/64, str, bin (decoded as a string), array and map. Map keys that are not strings are
// converted to their decimal text, the way BeamNGpy decodes with strict_map_key=False.
#pragma once
#include <string>
#include "ids/json.h"

namespace ids {
namespace msgpack {

// Numbers that are whole and fit in 64 bits are written as integers (request ids, gears),
// everything else as float64.
std::string encode(const Json& value);
// Throws std::runtime_error on malformed or truncated input.
Json decode(const std::string& bytes);

}  // namespace msgpack
}  // namespace ids
