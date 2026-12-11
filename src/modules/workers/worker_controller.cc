#include "modules/workers/worker_controller.hpp"
#include "common/errors.hpp"

#include <json/json.h>
#include <openssl/crypto.h>
#include <utility>

namespace lockstep::workers {

    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    namespace {
        bool constant_time_equals(const std::string &a, const std::string &b) {
            if (a.size() != b.size() || a.empty()) {
                return false;
            }
            return CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
        }
    } // namespace

    WorkerController::WorkerController(
        std::shared_ptr<std::shared_ptr<OutboxRelay>> outbox_relay,
        std::shared_ptr<std::shared_ptr<ScheduleRunner>> schedule_runner,
        std::shared_ptr<std::shared_ptr<EventConsumers>> event_consumers,
        std::string worker_secret)
        : relay_(std::move(outbox_relay)),
          runner_(std::move(schedule_runner)),
          consumers_(std::move(event_consumers)),
          worker_secret_(std::move(worker_secret)) {
    }

    void WorkerController::verify_worker_auth(const drogon::HttpRequestPtr &req) const {
        if (worker_secret_.empty()) {
            throw DomainException(ErrorCode::INTERNAL_ERROR, "WORKER_SECRET is not configured");
        }
        const std::string provided = req->getHeader("X-Worker-Secret");
        if (!constant_time_equals(provided, worker_secret_)) {
            throw DomainException(ErrorCode::UNAUTHORIZED, "Invalid worker credentials");
        }
    }

    drogon::Task<drogon::HttpResponsePtr> WorkerController::flush_outbox(drogon::HttpRequestPtr req) {
        try {
            verify_worker_auth(req);
            if (!relay_ || !(*relay_)) {
                throw DomainException(ErrorCode::INTERNAL_ERROR, "OutboxRelay not initialized");
            }
            const auto stats = co_await (*relay_)->flush_pending(50);
            Json::Value root(Json::objectValue);
            root["claimed"] = stats.claimed;
            root["processed"] = stats.processed;
            root["failed"] = stats.failed;
            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            co_return resp;
        } catch (const DomainException &ex) {
            co_return ex.to_http_response();
        } catch (const std::exception &ex) {
            co_return DomainException(ErrorCode::INTERNAL_ERROR, ex.what()).to_http_response();
        }
    }

    drogon::Task<drogon::HttpResponsePtr> WorkerController::run_schedules(drogon::HttpRequestPtr req) {
        try {
            verify_worker_auth(req);
            if (!runner_ || !(*runner_)) {
                throw DomainException(ErrorCode::INTERNAL_ERROR, "ScheduleRunner not initialized");
            }
            const auto stats = co_await (*runner_)->run_due_schedules(25);
            Json::Value root(Json::objectValue);
            root["claimed"] = stats.claimed;
            root["succeeded"] = stats.succeeded;
            root["failed"] = stats.failed;
            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            co_return resp;
        } catch (const DomainException &ex) {
            co_return ex.to_http_response();
        } catch (const std::exception &ex) {
            co_return DomainException(ErrorCode::INTERNAL_ERROR, ex.what()).to_http_response();
        }
    }

    drogon::Task<drogon::HttpResponsePtr> WorkerController::consume_event(drogon::HttpRequestPtr req) {
        try {
            verify_worker_auth(req);
            if (!consumers_ || !(*consumers_)) {
                throw DomainException(ErrorCode::INTERNAL_ERROR, "EventConsumers not initialized");
            }
            auto json = req->getJsonObject();
            if (!json || !json->isObject()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "JSON payload required");
            }

            OutboxEventMessage msg;
            msg.id = json->get("id", "").asString();
            msg.aggregate_type = json->get("aggregate_type", "").asString();
            msg.aggregate_id = json->get("aggregate_id", "").asString();
            msg.event_type = json->get("event_type", "").asString();
            Json::StreamWriterBuilder builder;
            builder["indentation"] = "";
            msg.payload_json = json->isMember("payload")
                ? Json::writeString(builder, (*json)["payload"]) : "{}";
            co_await (*consumers_)->handle_event(msg);

            Json::Value root(Json::objectValue);
            root["status"] = "consumed";
            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            co_return resp;
        } catch (const DomainException &ex) {
            co_return ex.to_http_response();
        } catch (const std::exception &ex) {
            co_return DomainException(ErrorCode::INTERNAL_ERROR, ex.what()).to_http_response();
        }
    }

} // namespace lockstep::workers
