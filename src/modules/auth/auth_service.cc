#include "modules/auth/auth_service.hpp"
#include "common/crypto.hpp"
#include <stdexcept>

namespace lockstep::auth {
    using namespace drogon;

    Task<AuthTokens> AuthService::registerUser(const RegisterInput &in) {
        auto db = app().getDbClient("primary");
        auto tx = co_await db->newTransactionCoro();

        const auto pwd_hash = crypto::hashSecret(in.password);
        const auto pin_hash = crypto::hashSecret(in.pin);
        const std::string currency = in.currency.empty() ? "KES" : in.currency;

        // 1. Insert User
        auto userRes = co_await tx->execSqlCoro(
            "INSERT INTO users (handle, email, phone, password_hash, pin_hash, default_currency) "
            "VALUES ($1, $2, NULLIF($3, ''), $4, $5, $6) RETURNING id;",
            in.handle, in.email, in.phone, pwd_hash, pin_hash, currency);
        const std::string user_id = userRes[0]["id"].as<std::string>();

        // 2. Auto-Create Main Wallet Account
        auto accRes = co_await tx->execSqlCoro(
            "INSERT INTO accounts (user_id, name, type, currency, balance_minor, allow_overdraft) "
            "VALUES ($1, 'Main Wallet', 'MAIN', $2, 0, FALSE) RETURNING id;",
            user_id, currency);
        const std::string main_account_id = accRes[0]["id"].as<std::string>();

        // 3. Register Trusted Device
        auto devRes = co_await tx->execSqlCoro(
            "INSERT INTO user_devices (user_id, device_fp, public_key_pem, device_name) "
            "VALUES ($1, $2, $3, $4) RETURNING id;",
            user_id, in.device_fp, in.device_key, in.device_name);
        const std::string device_id = devRes[0]["id"].as<std::string>();

        // 4. Issue Refresh Token Family (store only SHA-256 hash in DB)
        const std::string raw_refresh = crypto::generateRandomHex(32);
        const std::string refresh_hash = crypto::sha256Hex(raw_refresh);
        co_await tx->execSqlCoro(
            "INSERT INTO refresh_tokens (user_id, device_id, family_id, token_hash, expires_at) "
            "VALUES ($1, $2, gen_random_uuid(), $3, NOW() + INTERVAL '30 days');",
            user_id, device_id, refresh_hash);

        co_return AuthTokens{
            .user_id = user_id,
            .main_account_id = main_account_id,
            .device_id = device_id,
            .access_token = crypto::issueAccessToken(user_id, device_id, jwt_secret_, 3600),
            .refresh_token = raw_refresh,
            .expires_in = 3600
        };
    }

    Task<AuthTokens> AuthService::loginUser(const LoginInput &in) {
        auto db = app().getDbClient("primary");

        auto userRes = co_await db->execSqlCoro(
            "SELECT id, password_hash, status FROM users "
            "WHERE email = $1 OR handle = $1 LIMIT 1;",
            in.identifier);

        if (userRes.empty()) {
            throw std::runtime_error("INVALID_CREDENTIALS");
        }
        if (userRes[0]["status"].as<std::string>() != "ACTIVE") {
            throw std::runtime_error("ACCOUNT_LOCKED");
        }
        if (!crypto::verifySecret(in.password, userRes[0]["password_hash"].as<std::string>())) {
            throw std::runtime_error("INVALID_CREDENTIALS");
        }

        const std::string user_id = userRes[0]["id"].as<std::string>();
        auto tx = co_await db->newTransactionCoro();

        // Upsert device binding so returning devices update their key/timestamp cleanly
        auto devRes = co_await tx->execSqlCoro(
            "INSERT INTO user_devices (user_id, device_fp, public_key_pem, device_name, last_seen_at) "
            "VALUES ($1, $2, $3, $4, NOW()) "
            "ON CONFLICT (user_id, device_fp) DO UPDATE "
            "SET public_key_pem = EXCLUDED.public_key_pem, last_seen_at = NOW(), is_trusted = TRUE "
            "RETURNING id;",
            user_id, in.device_fp, in.device_key, in.device_name);
        const std::string device_id = devRes[0]["id"].as<std::string>();

        auto mainAccRes = co_await tx->execSqlCoro(
            "SELECT id FROM accounts WHERE user_id = $1 AND type = 'MAIN' LIMIT 1;",
            user_id);
        const std::string main_account_id = mainAccRes.empty() ? "" : mainAccRes[0]["id"].as<std::string>();

        const std::string raw_refresh = crypto::generateRandomHex(32);
        co_await tx->execSqlCoro(
            "INSERT INTO refresh_tokens (user_id, device_id, family_id, token_hash, expires_at) "
            "VALUES ($1, $2, gen_random_uuid(), $3, NOW() + INTERVAL '30 days');",
            user_id, device_id, crypto::sha256Hex(raw_refresh));

        co_return AuthTokens{
            .user_id = user_id,
            .main_account_id = main_account_id,
            .device_id = device_id,
            .access_token = crypto::issueAccessToken(user_id, device_id, jwt_secret_, 3600),
            .refresh_token = raw_refresh,
            .expires_in = 3600
        };
    }

    Task<AuthTokens> AuthService::rotateRefreshToken(const std::string &raw_refresh_token) {
        auto db = app().getDbClient("primary");
        auto tx = co_await db->newTransactionCoro();

        const std::string hash = crypto::sha256Hex(raw_refresh_token);
        auto tokRes = co_await tx->execSqlCoro(
            "SELECT id, user_id, device_id, family_id, revoked_at, (expires_at < NOW()) AS expired "
            "FROM refresh_tokens WHERE token_hash = $1 FOR UPDATE;",
            hash);

        if (tokRes.empty()) {
            throw std::runtime_error("INVALID_REFRESH_TOKEN");
        }

        const std::string family_id = tokRes[0]["family_id"].as<std::string>();

        // Replay detection: if a previously rotated token is reused, revoke the entire token family
        if (!tokRes[0]["revoked_at"].isNull()) {
            co_await tx->execSqlCoro(
                "UPDATE refresh_tokens SET revoked_at = NOW() WHERE family_id = $1;",
                family_id);
            throw std::runtime_error("TOKEN_REUSE_DETECTED");
        }
        if (tokRes[0]["expired"].as<bool>()) {
            throw std::runtime_error("REFRESH_TOKEN_EXPIRED");
        }

        const std::string token_id = tokRes[0]["id"].as<std::string>();
        const std::string user_id = tokRes[0]["user_id"].as<std::string>();
        const std::string device_id = tokRes[0]["device_id"].as<std::string>();

        // Mark current token used
        co_await tx->execSqlCoro("UPDATE refresh_tokens SET revoked_at = NOW() WHERE id = $1;", token_id);

        // Mint replacement token inside the same family_id
        const std::string next_raw = crypto::generateRandomHex(32);
        co_await tx->execSqlCoro(
            "INSERT INTO refresh_tokens (user_id, device_id, family_id, token_hash, expires_at) "
            "VALUES ($1, $2, $3, $4, NOW() + INTERVAL '30 days');",
            user_id, device_id, family_id, crypto::sha256Hex(next_raw));

        co_return AuthTokens{
            .user_id = user_id,
            .main_account_id = "",
            .device_id = device_id,
            .access_token = crypto::issueAccessToken(user_id, device_id, jwt_secret_, 3600),
            .refresh_token = next_raw,
            .expires_in = 3600
        };
    }
} // namespace lockstep::auth
