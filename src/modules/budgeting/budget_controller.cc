//
// Created by job on 12/11/26.
//
#include "modules/budgeting/budget_controller.hpp"
#include "common/errors.hpp"

#include <json/json.h>
#include <stdexcept>
#include <utility>

namespace lockstep::budgeting {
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

        Json::Value serialize_tag(const TagRecord &tag) {
            Json::Value j(Json::objectValue);
            j["id"] = tag.id;
            j["user_id"] = tag.user_id;
            j["name"] = tag.name;
            j["color_hex"] = tag.color_hex;
            j["created_at"] = tag.created_at;
            j["updated_at"] = tag.updated_at;
            return j;
        }

        Json::Value serialize_alert(const BudgetAlertRecord &alert) {
            Json::Value j(Json::objectValue);
            j["id"] = alert.id;
            j["budget_id"] = alert.budget_id;
            j["threshold_percent"] = alert.threshold_percent;
            j["spent_minor_at_trigger"] = static_cast<Json::Int64>(alert.spent_minor_at_trigger);
            j["triggered_by_transaction_id"] = alert.triggered_by_transaction_id
                                                   ? Json::Value(*alert.triggered_by_transaction_id)
                                                   : Json::nullValue;
            j["triggered_at"] = alert.triggered_at;
            return j;
        }

        Json::Value serialize_budget_progress(const BudgetProgressView &view) {
            const auto &b = view.budget;
            Json::Value j(Json::objectValue);
            j["id"] = b.id;
            j["user_id"] = b.user_id;
            j["category_code"] = b.category_code ? Json::Value(*b.category_code) : Json::nullValue;
            j["tag_id"] = b.tag_id ? Json::Value(*b.tag_id) : Json::nullValue;
            j["tag_name"] = b.tag_name ? Json::Value(*b.tag_name) : Json::nullValue;
            j["period_month"] = b.period_month;
            j["limit_minor"] = static_cast<Json::Int64>(b.limit_minor);
            j["spent_minor"] = static_cast<Json::Int64>(view.spent_minor);
            j["remaining_minor"] = static_cast<Json::Int64>(view.remaining_minor);
            j["percent_used"] = view.percent_used;
            j["currency"] = b.currency;

            Json::Value thresholds(Json::arrayValue);
            for (int t: b.alert_thresholds) {
                thresholds.append(t);
            }
            j["alert_thresholds"] = std::move(thresholds);

            Json::Value alerts(Json::arrayValue);
            for (const auto &a: view.triggered_alerts) {
                alerts.append(serialize_alert(a));
            }
            j["triggered_alerts"] = std::move(alerts);

            j["created_at"] = b.created_at;
            j["updated_at"] = b.updated_at;
            return j;
        }

        drogon::HttpResponsePtr handle_exception(const std::exception &ex) {
            if (const auto *dom = dynamic_cast<const DomainException *>(&ex)) {
                return dom->to_http_response();
            }
            DomainException fallback(ErrorCode::INTERNAL_ERROR, ex.what());
            return fallback.to_http_response();
        }
    } // namespace

    BudgetController::BudgetController(
        std::shared_ptr<std::shared_ptr<BudgetService> > budget_service)
        : service_(std::move(budget_service)) {
    }

    BudgetService &BudgetController::service() const {
        if (!service_ || !(*service_)) {
            throw DomainException(ErrorCode::INTERNAL_ERROR, "BudgetService not initialized");
        }
        return **service_;
    }

    void BudgetController::create_tag(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            const auto &body = require_json_body(req);

            if (!body.isMember("name") || !body["name"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "name is required");
            }

            CreateTagRequest in;
            in.user_id = user_id;
            in.name = body["name"].asString();
            if (body.isMember("color_hex") && body["color_hex"].isString()) {
                in.color_hex = body["color_hex"].asString();
            }

            auto tag = service().create_tag(in);
            auto resp = drogon::HttpResponse::newHttpJsonResponse(serialize_tag(tag));
            resp->setStatusCode(drogon::k201Created);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void BudgetController::list_tags(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            auto tags = service().list_tags(user_id);

            Json::Value root(Json::objectValue);
            Json::Value arr(Json::arrayValue);
            for (const auto &t: tags) {
                arr.append(serialize_tag(t));
            }
            root["items"] = std::move(arr);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void BudgetController::delete_tag(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            service().delete_tag(user_id, id);

            auto resp = drogon::HttpResponse::newHttpResponse();
            resp->setStatusCode(drogon::k204NoContent);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void BudgetController::attach_transaction_tags(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            const auto &body = require_json_body(req);

            if (!body.isMember("tag_ids") || !body["tag_ids"].isArray()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "tag_ids array is required");
            }

            AttachTransactionTagsRequest in;
            in.user_id = user_id;
            in.transaction_id = std::move(id);
            for (const auto &item: body["tag_ids"]) {
                if (!item.isString()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, "Each item in tag_ids must be a UUID string");
                }
                in.tag_ids.push_back(item.asString());
            }

            auto tags = service().attach_tags_to_transaction(in);
            Json::Value root(Json::objectValue);
            Json::Value arr(Json::arrayValue);
            for (const auto &t: tags) {
                arr.append(serialize_tag(t));
            }
            root["tags"] = std::move(arr);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void BudgetController::list_transaction_tags(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            auto tags = service().list_transaction_tags(user_id, id);

            Json::Value root(Json::objectValue);
            Json::Value arr(Json::arrayValue);
            for (const auto &t: tags) {
                arr.append(serialize_tag(t));
            }
            root["tags"] = std::move(arr);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void BudgetController::detach_transaction_tag(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id,
        std::string tag_id) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            service().detach_tag_from_transaction(user_id, id, tag_id);

            auto resp = drogon::HttpResponse::newHttpResponse();
            resp->setStatusCode(drogon::k204NoContent);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void BudgetController::create_budget(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            const auto &body = require_json_body(req);

            if (!body.isMember("period_month") || !body["period_month"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "period_month ('YYYY-MM') is required");
            }
            if (!body.isMember("limit_minor") || !body["limit_minor"].isInt64()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "limit_minor (int64) is required");
            }

            CreateBudgetRequest in;
            in.user_id = user_id;
            in.period_month = body["period_month"].asString();
            in.limit_minor = body["limit_minor"].asInt64();
            in.currency = body.get("currency", "KES").asString();

            if (body.isMember("category_code") && body["category_code"].isString()) {
                in.category_code = body["category_code"].asString();
            }
            if (body.isMember("tag_id") && body["tag_id"].isString()) {
                in.tag_id = body["tag_id"].asString();
            }
            if (body.isMember("alert_thresholds") && body["alert_thresholds"].isArray()) {
                in.alert_thresholds.clear();
                for (const auto &t: body["alert_thresholds"]) {
                    if (!t.isInt()) {
                        throw DomainException(ErrorCode::VALIDATION_ERROR, "alert_thresholds must contain integers");
                    }
                    in.alert_thresholds.push_back(t.asInt());
                }
            }

            auto view = service().create_budget(in);
            auto resp = drogon::HttpResponse::newHttpJsonResponse(serialize_budget_progress(view));
            resp->setStatusCode(drogon::k201Created);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void BudgetController::list_budgets(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = require_authenticated_user_id(req);

            std::optional<std::string> period_filter;
            const auto &period_param = req->getParameter("period");
            if (!period_param.empty()) {
                period_filter = period_param;
            }

            auto items = service().list_budgets(user_id, period_filter);
            Json::Value root(Json::objectValue);
            Json::Value arr(Json::arrayValue);
            for (const auto &b: items) {
                arr.append(serialize_budget_progress(b));
            }
            root["budgets"] = std::move(arr);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void BudgetController::get_budget(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            auto view = service().get_budget(user_id, id);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(serialize_budget_progress(view));
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void BudgetController::delete_budget(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            service().delete_budget(user_id, id);

            auto resp = drogon::HttpResponse::newHttpResponse();
            resp->setStatusCode(drogon::k204NoContent);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }
} // namespace lockstep::budgeting
