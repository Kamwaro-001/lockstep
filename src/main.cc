#include <drogon/drogon.h>
#include <json/json.h>
#include "common/env.hpp"

using namespace drogon;
using namespace lockstep::config;

int main() {
    loadDotEnv();

    // 1. Load non-secret runtime settings (port, threads, log level)
    app().loadConfigFile("config.dev.json");

    // 2. Inject JWT secret from environment (fail fast if missing)
    app().getCustomConfig().get("JWT_SECRET", "default") = requireEnv("JWT_SECRET");

    // 3. Register PostgreSQL pool ("primary") from environment
    const std::string pg_conn =
            "host=" + getEnvOr("DB_HOST", "127.0.0.1") +
            " port=" + getEnvOr("DB_PORT", "5432") +
            " dbname=" + getEnvOr("DB_NAME", "wallet_db") +
            " user=" + getEnvOr("DB_USER", "wallet_user") +
            " password=" + requireEnv("DB_PASSWORD");

    app().createDbClient(
        "postgresql",
        getEnvOr("DB_HOST", "127.0.0.1"),
        static_cast<unsigned short>(getEnvIntOr("DB_PORT", 5432)),
        getEnvOr("DB_NAME", "wallet_db"),
        getEnvOr("DB_USER", "wallet_user"),
        requireEnv("DB_PASSWORD"),
        getEnvIntOr("DB_POOL_SIZE", 4), // number of connections
        "", // filename (unused for Postgres)
        "primary", // client name used by getDbClient("primary")
        false, // isFast
        "utf8", // characterSet
        10.0 // timeout (seconds)
    );

    // 4. Register Redis pool ("default") from environment
    app().createRedisClient(
        getEnvOr("REDIS_HOST", "127.0.0.1"),
        static_cast<unsigned short>(getEnvIntOr("REDIS_PORT", 6379)),
        "default", // client name used by getRedisClient("default")
        getEnvOr("REDIS_PASSWORD", ""),
        getEnvIntOr("REDIS_POOL_SIZE", 2),
        false, // isFast
        5.0, // timeout (seconds)
        static_cast<unsigned int>(getEnvIntOr("REDIS_DB", 0))
    );

    // 5. Health check endpoint
    app().registerHandler(
        "/health",
        [](HttpRequestPtr req) -> Task<HttpResponsePtr> {
            Json::Value body;
            body["service"] = "lockstep";

            try {
                auto db = app().getDbClient("primary");
                auto pgRes = co_await db->execSqlCoro("SELECT 1 AS ok;");
                body["postgres"] = (pgRes.size() == 1) ? "up" : "error";
            } catch (const std::exception &e) {
                body["postgres"] = e.what();
            }

            try {
                auto redis = app().getRedisClient("default");
                auto redisRes = co_await redis->execCommandCoro("PING");
                body["redis"] = redisRes.asString();
            } catch (const std::exception &e) {
                body["redis"] = e.what();
            }

            auto resp = HttpResponse::newHttpJsonResponse(body);
            resp->setStatusCode(k200OK);
            co_return resp;
        },
        {Get});

    LOG_INFO << "Lockstep listening on http://0.0.0.0:8080";
    app().run();
    return 0;
}
