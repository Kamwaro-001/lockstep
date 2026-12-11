#include "modules/webhooks/webhook_controller.hpp"
#include "common/errors.hpp"

#include <json/json.h>
#include <stdexcept>
#include <utility>

namespace lockstep::webhooks {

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

        Json::Value serialize_endpoint(const WebhookEndpointRecord &ep, bool include_secret) {
            Json::Value j(Json::objectValue);
            j["id"] = ep.id;
            j["user_id"] = ep.user_id;
            j["target_url"] = ep.target_url;
            Json::Value ev_arr(Json::arrayValue);
            for (const auto &ev : ep.events) {
                ev_arr.append(ev);
            }
            j["events"] = std::move(ev_arr);
            j["is_active"] = ep.is_active;
            if (include_secret) {
                j["signing_secret"] = ep.signing_secret;
            }
            j["created_at"] = ep.created_at;
            j["updated_at"] = ep.updated_at;
            return j;
        }

        Json::Value serialize_delivery(const WebhookDeliveryRecord &d) {
            Json::Value j(Json::objectValue);
            j["id"] = d.id;
            j["webhook_id"] = d.webhook_id;
            j["outbox_event_id"] = d.outbox_event_id ? Json::Value(*d.outbox_event_id) : Json::nullValue;
            j["event_type"] = d.event_type;
            j["response_status"] = d.response_status ? Json::Value(*d.response_status) : Json::nullValue;
            j["response_body"] = d.response_body ? Json::Value(*d.response_body) : Json::nullValue;
            j["delivered_at"] = d.delivered_at ? Json::Value(*d.delivered_at) : Json::nullValue;
            j["created_at"] = d.created_at;
            return j;
        }

        drogon::HttpResponsePtr handle_exception(const std::exception &ex) {
            if (const auto *dom = dynamic_cast<const DomainException *>(&ex)) {
                return dom->to_http_response();
            }
            return DomainException(ErrorCode::INTERNAL_ERROR, ex.what()).to_http_response();
        }
    } // namespace

    WebhookController::WebhookController(
        std::shared_ptr<std::shared_ptr<WebhookService>> webhook_service)
        : service_(std::move(webhook_service)) {
    }

    WebhookService &WebhookController::service() const {
        if (!service_ || !(*service_)) {
            throw DomainException(ErrorCode::INTERNAL_ERROR, "WebhookService not initialized");
        }
        return **service_;
    }

    void WebhookController::create_webhook(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            const auto &body = require_json_body(req);
            if (!body.isMember("target_url") || !body["target_url"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "target_url is required");
            }
            if (!body.isMember("events") || !body["events"].isArray()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "events array is required");
            }

            CreateWebhookRequest in;
            in.user_id = user_id;
            in.target_url = body["target_url"].asString();
            for (const auto &ev : body["events"]) {
                if (!ev.isString()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, "Each event must be a string");
                }
                in.events.push_back(ev.asString());
            }

            auto created = service().create_webhook(in);
            auto resp = drogon::HttpResponse::newHttpJsonResponse(serialize_endpoint(created, true));
            resp->setStatusCode(drogon::k201Created);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void WebhookController::list_webhooks(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            const auto items = service().list_webhooks(user_id);
            Json::Value root(Json::objectValue);
            Json::Value arr(Json::arrayValue);
            for (const auto &ep : items) {
                arr.append(serialize_endpoint(ep, false));
            }
            root["webhooks"] = std::move(arr);
            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void WebhookController::delete_webhook(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            service().delete_webhook(require_authenticated_user_id(req), id);
            auto resp = drogon::HttpResponse::newHttpResponse();
            resp->setStatusCode(drogon::k204NoContent);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void WebhookController::list_deliveries(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            const auto deliveries =
                service().list_deliveries(require_authenticated_user_id(req), id, 20);
            Json::Value root(Json::objectValue);
            Json::Value arr(Json::arrayValue);
            for (const auto &d : deliveries) {
                arr.append(serialize_delivery(d));
            }
            root["deliveries"] = std::move(arr);
            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

} // namespace lockstep::webhooks
