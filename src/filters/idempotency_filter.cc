//
// Created by job on 12/8/26.
//
#include "filters/idempotency_filter.hpp"
#include "common/crypto.hpp"
#include <drogon/drogon.h>
#include <json/json.h>
#include <sstream>

namespace lockstep::filters {
    using namespace drogon;

    namespace {
        HttpResponsePtr jsonError(HttpStatusCode code, const std::string &error_code, const std::string &msg) {
            Json::Value body;
            body["error"] = error_code;
            body["message"] = msg;
            auto resp = HttpResponse::newHttpJsonResponse(body);
            resp->setStatusCode(code);
            return resp;
        }
    } // namespace

    Task<HttpResponsePtr> IdempotencyFilter::doFilter(const HttpRequestPtr &req) {
        // 1. Require authenticated user_id (AuthFilter must run before IdempotencyFilter)
        if (!req->attributes()->find("user_id")) {
            co_return jsonError(k401Unauthorized, "UNAUTHORIZED", "Authentication required.");
        }
        const std::string user_id = req->attributes()->get<std::string>("user_id");

        // 2. Require Idempotency-Key header (e.g., client-generated UUIDv4)
        const std::string idem_key = req->getHeader("idempotency-key");
        if (idem_key.empty() || idem_key.size() > 128) {
            co_return jsonError(
                k400BadRequest,
                "MISSING_IDEMPOTENCY_KEY",
                "Header 'Idempotency-Key' (1-128 chars) is required for this endpoint.");
        }

        // 3. Hash the request body so reusing the same key with a DIFFERENT payload is rejected
        const std::string request_hash = crypto::sha256Hex(std::string(req->body()));

        auto db = app().getDbClient("primary");

        // 4. Atomically claim the (user_id, key) slot via INSERT ... ON CONFLICT DO NOTHING
        auto insertRes = co_await db->execSqlCoro(
            "INSERT INTO idempotency_records (user_id, key, request_hash, expires_at) "
            "VALUES ($1, $2, $3, NOW() + INTERVAL '24 hours') "
            "ON CONFLICT (user_id, key) DO NOTHING "
            "RETURNING key;",
            user_id, idem_key, request_hash);

        if (!insertRes.empty()) {
            // First time seeing this key: pass context to the controller and proceed
            req->attributes()->insert("idempotency_key", idem_key);
            co_return nullptr;
        }

        // 5. Key already exists: inspect stored record
        auto existingRes = co_await db->execSqlCoro(
            "SELECT request_hash, response_code, response_body::text AS body_text "
            "FROM idempotency_records WHERE user_id = $1 AND key = $2 LIMIT 1;",
            user_id, idem_key);

        if (existingRes.empty()) {
            co_return jsonError(k409Conflict, "IDEMPOTENCY_CONFLICT", "Please retry with a new key.");
        }

        // Payload mismatch check: same key used for a different amount/recipient
        if (existingRes[0]["request_hash"].as<std::string>() != request_hash) {
            co_return jsonError(
                k422UnprocessableEntity,
                "IDEMPOTENCY_PAYLOAD_MISMATCH",
                "Idempotency-Key was already used with a different request payload.");
        }

        // In-flight check: an identical request is currently mid-transaction
        if (existingRes[0]["response_code"].isNull()) {
            co_return jsonError(
                k409Conflict,
                "REQUEST_IN_PROGRESS",
                "An identical request with this Idempotency-Key is currently being processed.");
        }

        // Completed check: replay the exact cached status code and JSON body
        const int cached_code = existingRes[0]["response_code"].as<int>();
        const std::string body_text = existingRes[0]["body_text"].as<std::string>();

        Json::Value cached_json;
        Json::CharReaderBuilder builder;
        std::string errs;
        std::istringstream iss(body_text);
        Json::parseFromStream(builder, iss, &cached_json, &errs);

        auto resp = HttpResponse::newHttpJsonResponse(cached_json);
        resp->setStatusCode(static_cast<HttpStatusCode>(cached_code));
        resp->addHeader("X-Idempotent-Replayed", "true");
        co_return resp;
    }

    Task<void> saveIdempotencyResponse(const std::string &user_id,
                                       const std::string &idempotency_key,
                                       int status_code,
                                       const Json::Value &response_body) {
        Json::StreamWriterBuilder writer;
        writer["indentation"] = ""; // compact single-line JSON
        const std::string serialized = Json::writeString(writer, response_body);

        auto db = app().getDbClient("primary");
        co_await db->execSqlCoro(
            "UPDATE idempotency_records "
            "SET response_code = $1, response_body = $2::jsonb "
            "WHERE user_id = $3 AND key = $4;",
            status_code, serialized, user_id, idempotency_key);
    }
} // namespace lockstep::filters
