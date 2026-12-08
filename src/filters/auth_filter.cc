//
// Created by job on 12/8/26.
//
#include "filters/auth_filter.hpp"
#include "common/crypto.hpp"
#include <drogon/drogon.h>

namespace lockstep::filters {
    using namespace drogon;

    namespace {
        HttpResponsePtr unauthorized(const std::string &code) {
            Json::Value body;
            body["error"] = code;
            auto resp = HttpResponse::newHttpJsonResponse(body);
            resp->setStatusCode(k401Unauthorized);
            return resp;
        }
    } // namespace

    Task<HttpResponsePtr> AuthFilter::doFilter(const HttpRequestPtr &req) {
        // 1. Extract Bearer JWT
        const auto auth_header = req->getHeader("authorization");
        if (auth_header.size() < 8 || auth_header.substr(0, 7) != "Bearer ") {
            co_return unauthorized("MISSING_BEARER_TOKEN");
        }

        const std::string token = auth_header.substr(7);
        const std::string secret = app().getCustomConfig().get("JWT_SECRET", "dev-insecure-secret-change-me").
                asString();

        auto claims = crypto::verifyAccessToken(token, secret);
        if (!claims) {
            co_return unauthorized("INVALID_OR_EXPIRED_JWT");
        }

        // 2. Require Device Binding Headers
        const std::string dev_sig = req->getHeader("x-device-signature");
        const std::string timestamp = req->getHeader("x-timestamp");
        if (dev_sig.empty() || timestamp.empty()) {
            co_return unauthorized("MISSING_DEVICE_SIGNATURE");
        }

        // 3. Verify Device Is Still Trusted in Postgres
        auto db = app().getDbClient("primary");
        auto devRes = co_await db->execSqlCoro(
            "SELECT public_key_pem, is_trusted FROM user_devices "
            "WHERE id = $1 AND user_id = $2 LIMIT 1;",
            claims->device_id, claims->user_id);

        if (devRes.empty() || !devRes[0]["is_trusted"].as<bool>()) {
            co_return unauthorized("UNTRUSTED_DEVICE");
        }

        // 4. Verify HMAC-SHA256(device_key, "METHOD:PATH:TIMESTAMP")
        const std::string signed_payload =
                std::string(req->methodString()) + ":" + req->path() + ":" + timestamp;

        if (!crypto::verifyDeviceSignature(
            dev_sig, devRes[0]["public_key_pem"].as<std::string>(), signed_payload)) {
            co_return unauthorized("INVALID_DEVICE_SIGNATURE");
        }

        // 5. Inject Authenticated Context for Downstream Controllers (like req.user in NestJS)
        req->attributes()->insert("user_id", claims->user_id);
        req->attributes()->insert("device_id", claims->device_id);

        co_return nullptr; // Proceed to the controller
    }
} // namespace lockstep::filters
