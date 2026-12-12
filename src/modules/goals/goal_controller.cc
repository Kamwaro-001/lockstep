#include "modules/goals/goal_controller.hpp"
#include "common/errors.hpp"

#include <json/json.h>
#include <stdexcept>
#include <utility>

namespace lockstep::goals {
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    namespace {
        std::string authenticated_user_id(const drogon::HttpRequestPtr &req) {
            auto user_id = req->attributes()->get<std::string>("user_id");
            if (user_id.empty()) {
                throw DomainException(ErrorCode::UNAUTHORIZED, "Missing authenticated user context");
            }
            return user_id;
        }

        const Json::Value &json_body(const drogon::HttpRequestPtr &req) {
            auto json = req->getJsonObject();
            if (!json || !json->isObject()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "Request body must be a JSON object");
            }
            return *json;
        }

        Json::Value serialize_goal(const GoalProgressView &view) {
            const auto &goal = view.goal;
            Json::Value json(Json::objectValue);
            json["id"] = goal.id;
            json["user_id"] = goal.user_id;
            json["vault_account_id"] = goal.vault_account_id;
            json["name"] = goal.name;
            json["target_minor"] = static_cast<Json::Int64>(goal.target_minor);
            json["saved_minor"] = static_cast<Json::Int64>(goal.saved_minor);
            json["remaining_minor"] = static_cast<Json::Int64>(view.remaining_minor);
            json["percent_complete"] = view.percent_complete;
            json["currency"] = goal.currency;
            json["target_date"] = goal.target_date ? Json::Value(*goal.target_date) : Json::nullValue;
            json["status"] = to_string(goal.status);
            json["completed_at"] = goal.completed_at ? Json::Value(*goal.completed_at) : Json::nullValue;
            json["cancelled_at"] = goal.cancelled_at ? Json::Value(*goal.cancelled_at) : Json::nullValue;
            json["created_at"] = goal.created_at;
            json["updated_at"] = goal.updated_at;
            return json;
        }

        drogon::HttpResponsePtr handle_exception(const std::exception &exception) {
            if (const auto *domain = dynamic_cast<const DomainException *>(&exception)) {
                return domain->to_http_response();
            }
            return DomainException(ErrorCode::INTERNAL_ERROR, exception.what()).to_http_response();
        }

        std::string required_string(const Json::Value &body, const char *key) {
            if (!body.isMember(key) || !body[key].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, std::string(key) + " is required");
            }
            return body[key].asString();
        }

        int64_t required_int64(const Json::Value &body, const char *key) {
            if (!body.isMember(key) || !body[key].isInt64()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, std::string(key) + " (int64) is required");
            }
            return body[key].asInt64();
        }

        MoveGoalFundsRequest move_request(
            const drogon::HttpRequestPtr &req,
            std::string goal_id,
            const Json::Value &body,
            const char *account_field) {
            MoveGoalFundsRequest request;
            request.user_id = authenticated_user_id(req);
            request.goal_id = std::move(goal_id);
            request.amount_minor = required_int64(body, "amount_minor");
            request.pin = req->getHeader("X-Transaction-Pin");
            request.idempotency_key = req->getHeader("Idempotency-Key");
            if (body.isMember(account_field)) {
                if (!body[account_field].isString()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, std::string(account_field) + " must be a string");
                }
                request.account_id = body[account_field].asString();
            }
            return request;
        }
    }

    GoalController::GoalController(std::shared_ptr<std::shared_ptr<GoalService>> goal_service)
        : service_(std::move(goal_service)) {
    }

    GoalService &GoalController::service() const {
        if (!service_ || !*service_) {
            throw DomainException(ErrorCode::INTERNAL_ERROR, "GoalService not initialized");
        }
        return **service_;
    }

    drogon::Task<drogon::HttpResponsePtr> GoalController::create_goal(drogon::HttpRequestPtr req) {
        try {
            const auto &body = json_body(req);
            CreateGoalRequest request;
            request.user_id = authenticated_user_id(req);
            request.name = required_string(body, "name");
            request.target_minor = required_int64(body, "target_minor");
            if (body.isMember("currency")) {
                if (!body["currency"].isString()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, "currency must be a string");
                }
                request.currency = body["currency"].asString();
            }
            if (body.isMember("target_date")) {
                if (!body["target_date"].isNull() && !body["target_date"].isString()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, "target_date must be a YYYY-MM-DD string or null");
                }
                if (body["target_date"].isString()) request.target_date = body["target_date"].asString();
            }
            auto progress = co_await service().create_goal(request);
            auto response = drogon::HttpResponse::newHttpJsonResponse(serialize_goal(progress));
            response->setStatusCode(drogon::k201Created);
            co_return response;
        } catch (const std::exception &exception) {
            co_return handle_exception(exception);
        }
    }

    void GoalController::list_goals(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = authenticated_user_id(req);
            std::optional<GoalStatus> status;
            const auto &param = req->getParameter("status");
            if (!param.empty()) status = goal_status_from_string(param);
            Json::Value root(Json::objectValue);
            Json::Value goals(Json::arrayValue);
            for (const auto &goal : service().list_goals(user_id, status)) {
                goals.append(serialize_goal(goal));
            }
            root["goals"] = std::move(goals);
            callback(drogon::HttpResponse::newHttpJsonResponse(root));
        } catch (const std::exception &exception) {
            callback(handle_exception(exception));
        }
    }

    void GoalController::get_goal(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            callback(drogon::HttpResponse::newHttpJsonResponse(
                serialize_goal(service().get_goal(authenticated_user_id(req), id))));
        } catch (const std::exception &exception) {
            callback(handle_exception(exception));
        }
    }

    drogon::Task<drogon::HttpResponsePtr> GoalController::contribute(
        drogon::HttpRequestPtr req,
        std::string id) {
        try {
            const auto &body = json_body(req);
            auto result = co_await service().contribute(move_request(req, std::move(id), body, "source_account_id"));
            Json::Value response = serialize_goal(result.progress);
            response["transaction_id"] = result.transaction_id;
            co_return drogon::HttpResponse::newHttpJsonResponse(response);
        } catch (const std::exception &exception) {
            co_return handle_exception(exception);
        }
    }

    drogon::Task<drogon::HttpResponsePtr> GoalController::withdraw(
        drogon::HttpRequestPtr req,
        std::string id) {
        try {
            const auto &body = json_body(req);
            auto result = co_await service().withdraw(move_request(req, std::move(id), body, "destination_account_id"));
            Json::Value response = serialize_goal(result.progress);
            response["transaction_id"] = result.transaction_id;
            co_return drogon::HttpResponse::newHttpJsonResponse(response);
        } catch (const std::exception &exception) {
            co_return handle_exception(exception);
        }
    }

    void GoalController::cancel_goal(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            callback(drogon::HttpResponse::newHttpJsonResponse(
                serialize_goal(service().cancel_goal(authenticated_user_id(req), id))));
        } catch (const std::exception &exception) {
            callback(handle_exception(exception));
        }
    }
} // namespace lockstep::goals
