#pragma once

#include <drogon/drogon.h>
#include <string>

namespace lockstep::auth {
    // Input DTO for creating a user + auto-creating their Main Wallet + binding their first device
    struct RegisterInput {
        std::string handle;
        std::string email;
        std::string phone;
        std::string password;
        std::string pin;
        std::string currency;
        std::string device_fp;
        std::string device_key;
        std::string device_name;
    };

    // Input DTO for authenticating an existing user on a new or returning device
    struct LoginInput {
        std::string identifier; // accepts either email or @handle
        std::string password;
        std::string device_fp;
        std::string device_key;
        std::string device_name;
    };

    // Output DTO returned upon successful registration, login, or token rotation
    struct AuthTokens {
        std::string user_id;
        std::string main_account_id;
        std::string device_id;
        std::string access_token;
        std::string refresh_token;
        int expires_in{3600}; // one hour :)
    };

    class AuthService {
    public:
        explicit AuthService(std::string jwt_secret) : jwt_secret_(std::move(jwt_secret)) {
        }

        // Runs inside an atomic Postgres transaction: inserts user, MAIN account, device, and refresh token
        drogon::Task<AuthTokens> registerUser(const RegisterInput &in);

        // Verifies password, upserts trusted device record, and issues a new token family
        drogon::Task<AuthTokens> loginUser(const LoginInput &in);

        // Single-use refresh token rotation with automatic family revocation on replay
        drogon::Task<AuthTokens> rotateRefreshToken(const std::string &raw_refresh_token);

    private:
        std::string jwt_secret_;
    };
} // namespace lockstep::auth
