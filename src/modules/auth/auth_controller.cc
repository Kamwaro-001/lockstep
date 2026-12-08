//
// Created by job on 12/8/26.
//
#include "modules/auth/auth_controller.hpp"

namespace lockstep::auth {
    using namespace drogon;

    namespace {
        // Helper to build consistent JSON error responses
        HttpResponsePtr jsonError(HttpStatusCode code, const std::string &error_code, const std::string &msg) {
            Json::Value err;
            err["error"] = error_code;
            err["message"] = msg;
            auto resp = HttpResponse::newHttpJsonResponse(err);
            resp->setStatusCode(code);
            return resp;
        }

        // Helper to serialize AuthTokens into JSON
        HttpResponsePtr tokensResponse(HttpStatusCode code, const AuthTokens &t) {
            Json::Value body;
            body["user_id"] = t.user_id;
            if (!t.main_account_id.empty()) {
                body["main_account_id"] = t.main_account_id;
            }
            body["device_id"] = t.device_id;
            body["access_token"] = t.access_token;
            body["refresh_token"] = t.refresh_token;
            body["expires_in"] = t.expires_in;

            auto resp = HttpResponse::newHttpJsonResponse(body);
            resp->setStatusCode(code);
            return resp;
        }
    } // namespace

    AuthService &AuthController::service() {
        static AuthService instance(
            app().getCustomConfig().get("JWT_SECRET", "dev-insecure-secret-change-me").asString());
        return instance;
    }

    Task<HttpResponsePtr> AuthController::registerUser(HttpRequestPtr req) {
        auto json = req->getJsonObject();
        if (!json || !json->isMember("email") || !json->isMember("handle") ||
            !json->isMember("password") || !json->isMember("pin") ||
            !json->isMember("device_fp") || !json->isMember("device_key")) {
            co_return jsonError(k400BadRequest, "VALIDATION_ERROR", "Missing required registration fields.");
        }

        RegisterInput in{
            .handle = (*json)["handle"].asString(),
            .email = (*json)["email"].asString(),
            .phone = json->get("phone", "").asString(),
            .password = (*json)["password"].asString(),
            .pin = (*json)["pin"].asString(),
            .currency = json->get("currency", "KES").asString(),
            .device_fp = (*json)["device_fp"].asString(),
            .device_key = (*json)["device_key"].asString(),
            .device_name = json->get("device_name", "Unknown Device").asString()
        };

        try {
            auto tokens = co_await service().registerUser(in);
            co_return tokensResponse(k201Created, tokens);
        } catch (const orm::DrogonDbException &e) {
            const auto *sql_error = dynamic_cast<const orm::SqlError *>(&e.base());
            if (sql_error && sql_error->sqlState() == "23505") {
                co_return jsonError(
                    k409Conflict,
                    "USER_ALREADY_EXISTS",
                    "A user with this handle, email, or phone already exists.");
            }

            LOG_ERROR << "User registration database error: " << e.base().what();
            co_return jsonError(
                k500InternalServerError,
                "INTERNAL_ERROR",
                "Registration failed due to a server error.");
        } catch (const std::exception &e) {
            LOG_ERROR << "User registration error: " << e.what();
            co_return jsonError(
                k500InternalServerError,
                "INTERNAL_ERROR",
                "Registration failed due to a server error.");
        }
    }

    Task<HttpResponsePtr> AuthController::login(HttpRequestPtr req) {
        auto json = req->getJsonObject();
        if (!json || !json->isMember("identifier") || !json->isMember("password") ||
            !json->isMember("device_fp") || !json->isMember("device_key")) {
            co_return jsonError(k400BadRequest, "VALIDATION_ERROR", "Missing required login fields.");
        }

        LoginInput in{
            .identifier = (*json)["identifier"].asString(),
            .password = (*json)["password"].asString(),
            .device_fp = (*json)["device_fp"].asString(),
            .device_key = (*json)["device_key"].asString(),
            .device_name = json->get("device_name", "Unknown Device").asString()
        };

        try {
            auto tokens = co_await service().loginUser(in);
            co_return tokensResponse(k200OK, tokens);
        } catch (const std::exception &e) {
            co_return jsonError(k401Unauthorized, e.what(), "Authentication failed.");
        }
    }

    Task<HttpResponsePtr> AuthController::refresh(HttpRequestPtr req) {
        auto json = req->getJsonObject();
        if (!json || !json->isMember("refresh_token")) {
            co_return jsonError(k400BadRequest, "VALIDATION_ERROR", "refresh_token is required.");
        }

        try {
            auto tokens = co_await service().rotateRefreshToken((*json)["refresh_token"].asString());
            co_return tokensResponse(k200OK, tokens);
        } catch (const std::exception &e) {
            co_return jsonError(k401Unauthorized, e.what(), "Token refresh failed.");
        }
    }
} // namespace lockstep::auth
