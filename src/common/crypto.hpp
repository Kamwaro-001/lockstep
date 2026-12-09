#pragma once

#include <optional>
#include <string>

namespace lockstep::crypto {
    // Decoded payload extracted from a valid access JWT
    struct JwtClaims {
        std::string user_id;
        std::string device_id;
    };

    // 1. Password & PIN Hashing
    std::string hashSecret(const std::string &plain);

    bool verifySecret(const std::string &plain, const std::string &stored_hash);

    // 2. Refresh Token & Entropy Helpers
    std::string sha256Hex(const std::string &input);

    std::string generateRandomHex(size_t num_bytes = 32);

    // 3. Short-Lived Access JWTs
    std::string issueAccessToken(const std::string &user_id,
                                 const std::string &device_id,
                                 const std::string &jwt_secret,
                                 int ttl_seconds = 3600);

    // Returns std::nullopt if signature is invalid or token is expired
    std::optional<JwtClaims> verifyAccessToken(const std::string &token,
                                               const std::string &jwt_secret);

    // 4. Device Binding Check
    bool verifyDeviceSignature(const std::string &signature_hex,
                               const std::string &device_key,
                               const std::string &payload);
} // namespace lockstep::crypto
