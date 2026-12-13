//
// Created by job on 12/8/26.
//
#include "filters/rate_limit_filter.hpp"
#include <drogon/drogon.h>
#include <chrono>
#include <string>

namespace lockstep::filters {
    using namespace drogon;

    namespace {
        // Atomic Fixed-Window Lua Script:
        // KEYS[1] = rate limit key
        // ARGV[1] = max requests allowed in window
        // ARGV[2] = window TTL in seconds
        // Returns: {current_count, ttl_remaining}
        constexpr const char *kRateLimitLua = R"(
            local current = redis.call('INCR', KEYS[1])
            if current == 1 then
                redis.call('EXPIRE', KEYS[1], ARGV[2])
            end
            local ttl = redis.call('TTL', KEYS[1])
            return {current, ttl}
        )";

        HttpResponsePtr tooManyRequests(int limit, int retry_after_sec) {
            Json::Value body;
            body["error"] = "RATE_LIMIT_EXCEEDED";
            body["message"] = "Too many requests. Please slow down.";
            body["retry_after_seconds"] = retry_after_sec;

            auto resp = HttpResponse::newHttpJsonResponse(body);
            resp->setStatusCode(k429TooManyRequests);
            resp->addHeader("X-RateLimit-Limit", std::to_string(limit));
            resp->addHeader("X-RateLimit-Remaining", "0");
            resp->addHeader("Retry-After", std::to_string(retry_after_sec));
            return resp;
        }
    } // namespace

    Task<HttpResponsePtr> RateLimitFilter::doFilter(const HttpRequestPtr &req) {
        // 1. Identify caller: prefer authenticated user_id (if AuthFilter ran first), fallback to client IP
        std::string identity;
        if (req->attributes()->find("user_id")) {
            identity = "user:" + req->attributes()->get<std::string>("user_id");
        } else {
            const auto forwarded = req->getHeader("x-forwarded-for");
            identity = "ip:" + (!forwarded.empty() ? forwarded : req->peerAddr().toIp());
        }

        // 2. Bucket by route path + 60-second window (e.g., 30 requests/min per route)
        constexpr int kMaxRequests = 30;
        constexpr int kWindowSeconds = 60;

        const auto now_sec = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const long long window_bucket = now_sec / kWindowSeconds;

        const std::string redis_key =
                "lockstep:rl:" + req->path() + ":" + identity + ":" + std::to_string(window_bucket);

        try {
            auto redis = app().getRedisClient("default");
            auto res = co_await redis->execCommandCoro(
                "EVAL %s 1 %s %d %d",
                kRateLimitLua,
                redis_key.c_str(),
                kMaxRequests,
                kWindowSeconds);

            const auto arr = res.asArray();
            const long long current_count = arr[0].asInteger();
            const long long ttl = arr[1].asInteger();

            if (current_count > kMaxRequests) {
                co_return tooManyRequests(kMaxRequests, ttl > 0 ? static_cast<int>(ttl) : kWindowSeconds);
            }
        } catch (const std::exception &e) {
            // Fail-open on transient Redis errors so a cache hiccup doesn't take down payments
            LOG_WARN << "RateLimitFilter Redis error (failing open): " << e.what();
        }

        co_return nullptr;
    }
} // namespace lockstep::filters
