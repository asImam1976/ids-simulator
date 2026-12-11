// IDS Engine - small dependency-free crypto helpers for instructor accounts: SHA-256, HMAC-SHA-256,
// PBKDF2-HMAC-SHA-256 and random salts/nonces. Used only for log-ins and record sign-off; nothing in
// the simulation depends on them.
#pragma once
#include <cstdint>
#include <string>

namespace ids {

std::string sha256(const std::string& data);                       // 32 raw bytes
std::string hmacSha256(const std::string& key, const std::string& msg);   // 32 raw bytes
std::string pbkdf2Sha256(const std::string& password, const std::string& salt, int iterations, std::size_t len = 32);
std::string toHex(const std::string& raw);
std::string fromHex(const std::string& hex);                        // "" on bad input
std::string randomBytes(std::size_t n);                             // from std::random_device
bool constantTimeEquals(const std::string& a, const std::string& b);

}  // namespace ids
