#pragma once

#include "modules/webhooks/webhook_service.hpp"

#include <drogon/HttpController.h>
#include <functional>
#include <memory>
#include <string>

namespace lockstep::webhooks {

    class WebhookController : public drogon::HttpController<WebhookController, false> {
    public:
        explicit WebhookController(std::shared_ptr<std::shared_ptr<WebhookService>> webhook_service);

        METHOD_LIST_BEGIN
            ADD_METHOD_TO(WebhookController::create_webhook, "/v1/webhooks", drogon::Post,
                          "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(WebhookController::list_webhooks, "/v1/webhooks", drogon::Get,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(WebhookController::delete_webhook, "/v1/webhooks/{id}", drogon::Delete,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(WebhookController::list_deliveries, "/v1/webhooks/{id}/deliveries", drogon::Get,
                          "lockstep::filters::AuthFilter");
        METHOD_LIST_END

        void create_webhook(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);
        void list_webhooks(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);
        void delete_webhook(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);
        void list_deliveries(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

    private:
        [[nodiscard]] WebhookService &service() const;

        std::shared_ptr<std::shared_ptr<WebhookService>> service_;
    };

} // namespace lockstep::webhooks
