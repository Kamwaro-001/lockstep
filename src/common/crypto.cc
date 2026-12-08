#include "common/crypto.hpp"
#include <jwt-cpp/jwt.h>
#include <jwt-cpp/traits/open-source-parsers-jsoncpp/traits.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <vector>

namespace lockstep::crypto {
    namespace {
        using JwtJsonTraits = jwt::traits::open_source_parsers_jsoncpp;

        // Converts raw binary bytes into a lowercase hexadecimal string
        std::string toHex(const unsigned char *data, size_t len) {
            std::ostringstream oss;
            for (size_t i = 0; i < len; ++i) {
                oss << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(data[i]);
            }
            return oss.str();
        }

        // Parses a hexadecimal string back into raw bytes
        std::vector<unsigned char> fromHex(const std::string &hex) {
            std::vector<unsigned char> bytes;
            if (hex.size() % 2 != 0) return bytes;
            bytes.reserve(hex.size() / 2);
            for (size_t i = 0; i < hex.size(); i += 2) {
                bytes.push_back(static_cast<unsigned char>(std::stoul(hex.substr(i, 2), nullptr, 16)));
            }
            return bytes;
        }
    } // namespace

    std::string generateRandomHex(size_t num_bytes) {
        std::vector<unsigned char> buf(num_bytes);
        RAND_bytes(buf.data(), static_cast<int>(num_bytes));
        return toHex(buf.data(), buf.size());
    }

    std::string sha256Hex(const std::string &input) {
        unsigned char hash[EVP_MAX_MD_SIZE];
        unsigned int len = 0;
        EVP_Digest(input.data(), input.size(), hash, &len, EVP_sha256(), nullptr);
        return toHex(hash, len);
    }

    std::string hashSecret(const std::string &plain) {
        constexpr int iterations = 100000;
        unsigned char salt[16];
        unsigned char key[32];
        RAND_bytes(salt, sizeof(salt));

        PKCS5_PBKDF2_HMAC(plain.c_str(), static_cast<int>(plain.size()),
                          salt, sizeof(salt), iterations,
                          EVP_sha256(), sizeof(key), key);

        return toHex(salt, sizeof(salt)) + ":" + toHex(key, sizeof(key));
    }

    bool verifySecret(const std::string &plain, const std::string &stored_hash) {
        auto sep = stored_hash.find(':');
        if (sep == std::string::npos) return false;

        auto salt = fromHex(stored_hash.substr(0, sep));
        auto expected_key = fromHex(stored_hash.substr(sep + 1));
        if (salt.empty() || expected_key.empty()) return false;

        std::vector<unsigned char> derived(expected_key.size());
        constexpr int iterations = 100000;
        PKCS5_PBKDF2_HMAC(plain.c_str(), static_cast<int>(plain.size()),
                          salt.data(), static_cast<int>(salt.size()), iterations,
                          EVP_sha256(), static_cast<int>(derived.size()), derived.data());

        return CRYPTO_memcmp(derived.data(), expected_key.data(), derived.size()) == 0;
    }

    std::string issueAccessToken(const std::string &user_id,
                                 const std::string &device_id,
                                 const std::string &jwt_secret,
                                 int ttl_seconds) {
        auto now = std::chrono::system_clock::now();
        return jwt::create<JwtJsonTraits>()
                .set_issuer("lockstep")
                .set_type("JWT")
                .set_subject(user_id)
                .set_payload_claim("did", jwt::basic_claim<JwtJsonTraits>(device_id))
                .set_issued_at(now)
                .set_expires_at(now + std::chrono::seconds{ttl_seconds})
                .sign(jwt::algorithm::hs256{jwt_secret});
    }

    std::optional<JwtClaims> verifyAccessToken(const std::string &token,
                                               const std::string &jwt_secret) {
        try {
            auto verifier = jwt::verify<JwtJsonTraits>()
                    .allow_algorithm(jwt::algorithm::hs256{jwt_secret})
                    .with_issuer("lockstep");

            auto decoded = jwt::decode<JwtJsonTraits>(token);
            verifier.verify(decoded);

            JwtClaims claims;
            claims.user_id = decoded.get_subject();
            claims.device_id = decoded.get_payload_claim("did").as_string();
            return claims;
        } catch (...) {
            return std::nullopt;
        }
    }

    bool verifyDeviceSignature(const std::string &signature_hex,
                               const std::string &device_key,
                               const std::string &payload) {
        unsigned char mac[EVP_MAX_MD_SIZE];
        unsigned int mac_len = 0;
        HMAC(EVP_sha256(),
             device_key.data(), static_cast<int>(device_key.size()),
             reinterpret_cast<const unsigned char *>(payload.data()), payload.size(),
             mac, &mac_len);

        std::string expected = toHex(mac, mac_len);
        if (expected.size() != signature_hex.size()) return false;
        return CRYPTO_memcmp(expected.data(), signature_hex.data(), expected.size()) == 0;
    }
} // namespace lockstep::crypto
