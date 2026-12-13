#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <drogon/drogon.h>
#include <drogon/orm/DbConfig.h>
#include <json/json.h>
#include <libpq-fe.h>
#include "common/env.hpp"
#include "modules/ledger/ledger_service.hpp"
#include "modules/budgeting/budget_controller.hpp"
#include "modules/budgeting/budget_repository.hpp"
#include "modules/budgeting/budget_service.hpp"
#include "modules/goals/goal_controller.hpp"
#include "modules/goals/goal_repository.hpp"
#include "modules/goals/goal_service.hpp"
#include "modules/lending/lending_controller.hpp"
#include "modules/lending/lending_repository.hpp"
#include "modules/lending/lending_service.hpp"
#include "modules/shortener/link_controller.hpp"
#include "modules/schedules/schedule_controller.hpp"
#include "modules/schedules/schedule_repository.hpp"
#include "modules/schedules/schedule_service.hpp"
#include "modules/webhooks/webhook_controller.hpp"
#include "modules/webhooks/webhook_repository.hpp"
#include "modules/webhooks/webhook_service.hpp"
#include "modules/workers/event_consumers.hpp"
#include "modules/workers/outbox_relay.hpp"
#include "modules/workers/schedule_runner.hpp"
#include "modules/workers/worker_controller.hpp"
#include "realtime/sse_controller.hpp"
#include "realtime/sse_hub.hpp"

using namespace drogon;
using namespace lockstep::config;

namespace {
    drogon::orm::PostgresConfig postgresConfigFromEnvironment() {
        drogon::orm::PostgresConfig config{};
        const int poolSize = getEnvIntOr("DB_POOL_SIZE", 4);
        if (poolSize < 1) {
            throw std::runtime_error("DB_POOL_SIZE must be greater than zero");
        }
        config.connectionNumber = static_cast<size_t>(poolSize);
        config.name = "primary";
        config.isFast = false;
        config.characterSet = "utf8";
        config.timeout = 10.0;
        config.autoBatch = false;

        const std::string databaseUrl = getEnvOr("DATABASE_URL", "");
        if (databaseUrl.empty()) {
            config.host = getEnvOr("DB_HOST", "127.0.0.1");
            const int port = getEnvIntOr("DB_PORT", 5432);
            if (port < 1 || port > 65535) {
                throw std::runtime_error("DB_PORT must be between 1 and 65535");
            }
            config.port = static_cast<unsigned short>(port);
            config.databaseName = getEnvOr("DB_NAME", "wallet_db");
            config.username = getEnvOr("DB_USER", "wallet_user");
            config.password = requireEnv("DB_PASSWORD");
            return config;
        }

        if (!databaseUrl.starts_with("postgres://") &&
            !databaseUrl.starts_with("postgresql://")) {
            throw std::runtime_error("DATABASE_URL must be a PostgreSQL URL");
        }

        char *parseError = nullptr;
        auto *rawOptions = PQconninfoParse(databaseUrl.c_str(), &parseError);
        if (parseError != nullptr) {
            PQfreemem(parseError);
        }
        if (rawOptions == nullptr) {
            throw std::runtime_error("DATABASE_URL is not a valid PostgreSQL URL");
        }
        std::unique_ptr<PQconninfoOption, decltype(&PQconninfoFree)> options(
            rawOptions, &PQconninfoFree);

        for (auto *option = options.get(); option->keyword != nullptr; ++option) {
            if (option->val == nullptr) {
                continue;
            }
            const std::string key(option->keyword);
            const std::string value(option->val);
            if (key == "host") {
                config.host = value;
            } else if (key == "port") {
                try {
                    std::size_t parsed = 0;
                    const int port = std::stoi(value, &parsed);
                    if (parsed != value.size() || port < 1 || port > 65535) {
                        throw std::runtime_error("invalid port");
                    }
                    config.port = static_cast<unsigned short>(port);
                } catch (const std::exception &) {
                    throw std::runtime_error("DATABASE_URL has an invalid PostgreSQL port");
                }
            } else if (key == "dbname") {
                config.databaseName = value;
            } else if (key == "user") {
                config.username = value;
            } else if (key == "password") {
                config.password = value;
            } else if (key == "sslmode") {
                if (setenv("PGSSLMODE", value.c_str(), 1) != 0) {
                    throw std::runtime_error("Unable to apply DATABASE_URL sslmode");
                }
            } else if (key == "channel_binding") {
                if (setenv("PGCHANNELBINDING", value.c_str(), 1) != 0) {
                    throw std::runtime_error("Unable to apply DATABASE_URL channel_binding");
                }
            }
        }

        if (config.host.empty() || config.databaseName.empty() ||
            config.username.empty() || config.password.empty()) {
            throw std::runtime_error(
                "DATABASE_URL must include a host, database, username, and password");
        }
        if (config.port == 0) {
            config.port = 5432;
        }
        return config;
    }

    bool isAllowedOrigin(std::string_view origin) {
        return origin == getEnvOr("CORS_ALLOWED_ORIGIN", "http://localhost:4200");
    }

    void addCorsHeaders(const std::string &origin, const HttpResponsePtr &response) {
        response->addHeader("Access-Control-Allow-Origin", origin);
        response->addHeader("Vary", "Origin");
        response->addHeader("Access-Control-Expose-Headers", "X-Idempotent-Replayed");
    }

    HttpResponsePtr handleCorsPreflight(const HttpRequestPtr &request) {
        if (request->method() != Options) {
            return nullptr;
        }

        const std::string origin = request->getHeader("origin");
        auto response = HttpResponse::newHttpResponse(k204NoContent, CT_NONE);
        if (origin.empty()) {
            return response;
        }
        if (!isAllowedOrigin(origin)) {
            return HttpResponse::newHttpResponse(k403Forbidden, CT_NONE);
        }

        const std::string requestedMethod =
            request->getHeader("access-control-request-method");
        if (!requestedMethod.empty() &&
            requestedMethod != "GET" &&
            requestedMethod != "POST" &&
            requestedMethod != "DELETE") {
            return HttpResponse::newHttpResponse(k405MethodNotAllowed, CT_NONE);
        }

        response->addHeader("Access-Control-Allow-Origin", origin);
        response->addHeader("Access-Control-Allow-Methods", "GET, POST, DELETE, OPTIONS");
        response->addHeader(
            "Access-Control-Allow-Headers",
            "Authorization, Content-Type, Idempotency-Key, X-Device-Signature, X-Timestamp, "
            "X-Transaction-Pin, X-Worker-Secret");
        response->addHeader("Access-Control-Max-Age", "600");
        response->addHeader("Vary", "Origin, Access-Control-Request-Method, Access-Control-Request-Headers");
        return response;
    }
}

int main() {
    loadDotEnv();

    // 1. Load non-secret runtime settings (port, threads, log level)
    app().loadConfigFile(getEnvOr("DROGON_CONFIG", "config.dev.json"));
    const int port = getEnvIntOr("PORT", 8080);
    if (port < 1 || port > 65535) {
        throw std::runtime_error("PORT must be between 1 and 65535");
    }
    app().addListener("0.0.0.0", static_cast<unsigned short>(port));

    app().registerSyncAdvice(handleCorsPreflight);
    app().registerPreSendingAdvice([](const HttpRequestPtr &request, const HttpResponsePtr &response) {
        if (request->method() == Options ||
            !isAllowedOrigin(request->getHeader("origin"))) {
            return;
        }
        addCorsHeaders(request->getHeader("origin"), response);
    });

    // 2. Inject JWT secret from environment (fail fast if missing)
    app().getCustomConfig().get("JWT_SECRET", "default") = requireEnv("JWT_SECRET");

    // 3. Register PostgreSQL pool ("primary") from Neon DATABASE_URL or DB_* settings
    app().addDbClient(drogon::orm::DbConfig{postgresConfigFromEnvironment()});

    // 4. Register Redis pool ("default") from environment
    app().createRedisClient(
        getEnvOr("REDIS_HOST", "127.0.0.1"),
        static_cast<unsigned short>(getEnvIntOr("REDIS_PORT", 6379)),
        "default", // client name used by getRedisClient("default")
        getEnvOr("REDIS_PASSWORD", ""),
        getEnvIntOr("REDIS_POOL_SIZE", 2),
        false, // isFast
        5.0, // timeout (seconds)
        static_cast<unsigned int>(getEnvIntOr("REDIS_DB", 0)),
        getEnvOr("REDIS_USER", "")
    );

    auto ledger_service = std::make_shared<lockstep::ledger::LedgerService>();
    auto link_service =
        std::make_shared<std::shared_ptr<lockstep::shortener::LinkService>>();
    auto lending_service =
        std::make_shared<std::shared_ptr<lockstep::lending::LendingService>>();
    auto budget_service =
        std::make_shared<std::shared_ptr<lockstep::budgeting::BudgetService>>();
    auto goal_service =
        std::make_shared<std::shared_ptr<lockstep::goals::GoalService>>();
    auto webhook_service =
        std::make_shared<std::shared_ptr<lockstep::webhooks::WebhookService>>();
    auto schedule_service =
        std::make_shared<std::shared_ptr<lockstep::schedules::ScheduleService>>();
    auto outbox_relay =
        std::make_shared<std::shared_ptr<lockstep::workers::OutboxRelay>>();
    auto schedule_runner =
        std::make_shared<std::shared_ptr<lockstep::workers::ScheduleRunner>>();
    auto event_consumers =
        std::make_shared<std::shared_ptr<lockstep::workers::EventConsumers>>();
    auto sse_hub = std::make_shared<lockstep::realtime::SseHub>();
    const std::string worker_secret = getEnvOr("WORKER_SECRET", "");

    app().registerController(
        std::make_shared<lockstep::shortener::LinkController>(link_service));
    app().registerController(
        std::make_shared<lockstep::lending::LendingController>(lending_service));
    app().registerController(
        std::make_shared<lockstep::budgeting::BudgetController>(budget_service));
    app().registerController(
        std::make_shared<lockstep::goals::GoalController>(goal_service));
    app().registerController(std::make_shared<lockstep::realtime::SseController>(sse_hub));
    app().registerController(
        std::make_shared<lockstep::webhooks::WebhookController>(webhook_service));
    app().registerController(
        std::make_shared<lockstep::schedules::ScheduleController>(schedule_service));
    app().registerController(std::make_shared<lockstep::workers::WorkerController>(
        outbox_relay, schedule_runner, event_consumers, worker_secret));
    app().registerBeginningAdvice([
        link_service,
        lending_service,
        budget_service,
        goal_service,
        webhook_service,
        schedule_service,
        outbox_relay,
        schedule_runner,
        event_consumers,
        sse_hub,
        ledger_service
    ] {
        auto db_client = app().getDbClient("primary");
        auto redis_client = app().getRedisClient("default");
        auto link_repo = std::make_shared<lockstep::shortener::LinkRepository>(db_client);
        *link_service = std::make_shared<lockstep::shortener::LinkService>(
            db_client,
            link_repo,
            redis_client,
            ledger_service,
            getEnvOr("SHORT_BASE_URL", "http://localhost:8080"),
            getEnvOr("CHECKOUT_SPA_BASE_URL", "http://localhost:4200"));
        auto lending_repo = std::make_shared<lockstep::lending::LendingRepository>(db_client);
        *lending_service = std::make_shared<lockstep::lending::LendingService>(
            db_client,
            lending_repo,
            ledger_service,
            *link_service);
        auto budget_repo = std::make_shared<lockstep::budgeting::BudgetRepository>(db_client);
        *budget_service =
            std::make_shared<lockstep::budgeting::BudgetService>(budget_repo);
        auto goal_repo = std::make_shared<lockstep::goals::GoalRepository>(db_client);
        *goal_service =
            std::make_shared<lockstep::goals::GoalService>(goal_repo, ledger_service);

        auto webhook_repo = std::make_shared<lockstep::webhooks::WebhookRepository>(db_client);
        *webhook_service =
            std::make_shared<lockstep::webhooks::WebhookService>(webhook_repo);

        auto schedule_repo = std::make_shared<lockstep::schedules::ScheduleRepository>(db_client);
        *schedule_service =
            std::make_shared<lockstep::schedules::ScheduleService>(schedule_repo);

        *event_consumers = std::make_shared<lockstep::workers::EventConsumers>(
            *budget_service, *webhook_service, sse_hub);
        *outbox_relay = std::make_shared<lockstep::workers::OutboxRelay>(
            db_client, *event_consumers);
        *schedule_runner = std::make_shared<lockstep::workers::ScheduleRunner>(
            schedule_repo, ledger_service);

        app().getLoop()->runEvery(25.0, [sse_hub] {
            sse_hub->broadcast_heartbeat();
        });
    });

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

    LOG_INFO << "Lockstep listening on http://0.0.0.0:" << port;
    app().run();
    return 0;
}
