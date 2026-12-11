#include "modules/schedules/schedule_controller.hpp"
#include "common/errors.hpp"

#include <json/json.h>
#include <stdexcept>
#include <utility>

namespace lockstep::schedules {

    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    namespace {
        std::string require_authenticated_user_id(const drogon::HttpRequestPtr &req) {
            auto user_id = req->attributes()->get<std::string>("user_id");
            if (user_id.empty()) {
                throw DomainException(ErrorCode::UNAUTHORIZED, "Missing authenticated user context");
            }
            return user_id;
        }

        const Json::Value &require_json_body(const drogon::HttpRequestPtr &req) {
            auto json = req->getJsonObject();
            if (!json || !json->isObject()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "Request body must be a JSON object");
            }
            return *json;
        }

        Json::Value serialize_schedule(const ScheduledTransferRecord &s) {
            Json::Value j(Json::objectValue);
            j["id"] = s.id;
            j["user_id"] = s.user_id;
            j["source_account_id"] = s.source_account_id;
            j["destination_account_id"] = s.destination_account_id
                ? Json::Value(*s.destination_account_id) : Json::nullValue;
            j["destination_handle"] = s.destination_handle
                ? Json::Value(*s.destination_handle) : Json::nullValue;
            j["destination_category_code"] = s.destination_category_code
                ? Json::Value(*s.destination_category_code) : Json::nullValue;
            j["amount_minor"] = static_cast<Json::Int64>(s.amount_minor);
            j["currency"] = s.currency;
            j["reference"] = s.reference ? Json::Value(*s.reference) : Json::nullValue;
            j["interval_seconds"] = static_cast<Json::Int64>(s.interval_seconds);
            j["cron_expr"] = s.cron_expr ? Json::Value(*s.cron_expr) : Json::nullValue;
            j["status"] = to_string(s.status);
            j["next_run_at"] = s.next_run_at;
            j["last_run_at"] = s.last_run_at ? Json::Value(*s.last_run_at) : Json::nullValue;
            j["last_transaction_id"] = s.last_transaction_id
                ? Json::Value(*s.last_transaction_id) : Json::nullValue;
            j["failure_count"] = s.failure_count;
            j["last_error"] = s.last_error ? Json::Value(*s.last_error) : Json::nullValue;
            j["created_at"] = s.created_at;
            j["updated_at"] = s.updated_at;
            return j;
        }

        drogon::HttpResponsePtr handle_exception(const std::exception &ex) {
            if (const auto *dom = dynamic_cast<const DomainException *>(&ex)) {
                return dom->to_http_response();
            }
            return DomainException(ErrorCode::INTERNAL_ERROR, ex.what()).to_http_response();
        }
    } // namespace

    ScheduleController::ScheduleController(
        std::shared_ptr<std::shared_ptr<ScheduleService>> schedule_service)
        : service_(std::move(schedule_service)) {
    }

    ScheduleService &ScheduleController::service() const {
        if (!service_ || !(*service_)) {
            throw DomainException(ErrorCode::INTERNAL_ERROR, "ScheduleService not initialized");
        }
        return **service_;
    }

    void ScheduleController::create_schedule(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            const auto &body = require_json_body(req);
            if (!body.isMember("source_account_id") || !body["source_account_id"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "source_account_id is required");
            }
            if (!body.isMember("amount_minor") || !body["amount_minor"].isInt64()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "amount_minor (int64) is required");
            }
            if (!body.isMember("next_run_at") || !body["next_run_at"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "next_run_at (ISO-8601 UTC) is required");
            }

            CreateScheduleRequest in;
            in.user_id = user_id;
            in.source_account_id = body["source_account_id"].asString();
            in.amount_minor = body["amount_minor"].asInt64();
            if (body.isMember("currency")) {
                if (!body["currency"].isString()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, "currency must be a string");
                }
                in.currency = body["currency"].asString();
            }
            if (body.isMember("interval_seconds")) {
                if (!body["interval_seconds"].isInt64()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, "interval_seconds must be an integer");
                }
                in.interval_seconds = body["interval_seconds"].asInt64();
            }
            in.next_run_at = body["next_run_at"].asString();

            if (body.isMember("destination_account_id") && body["destination_account_id"].isString()) {
                in.destination_account_id = body["destination_account_id"].asString();
            }
            if (body.isMember("destination_handle") && body["destination_handle"].isString()) {
                in.destination_handle = body["destination_handle"].asString();
            }
            if (body.isMember("destination_category_code") &&
                body["destination_category_code"].isString()) {
                in.destination_category_code = body["destination_category_code"].asString();
            }
            if (body.isMember("reference") && body["reference"].isString()) {
                in.reference = body["reference"].asString();
            }
            if (body.isMember("cron_expr") && body["cron_expr"].isString()) {
                in.cron_expr = body["cron_expr"].asString();
            }

            auto created = service().create_schedule(in);
            auto resp = drogon::HttpResponse::newHttpJsonResponse(serialize_schedule(created));
            resp->setStatusCode(drogon::k201Created);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void ScheduleController::list_schedules(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto items = service().list_schedules(require_authenticated_user_id(req));
            Json::Value root(Json::objectValue);
            Json::Value arr(Json::arrayValue);
            for (const auto &s : items) {
                arr.append(serialize_schedule(s));
            }
            root["schedules"] = std::move(arr);
            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void ScheduleController::cancel_schedule(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            service().cancel_schedule(require_authenticated_user_id(req), id);
            auto resp = drogon::HttpResponse::newHttpResponse();
            resp->setStatusCode(drogon::k204NoContent);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

} // namespace lockstep::schedules
