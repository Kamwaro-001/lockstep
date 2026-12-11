#pragma once

#include "modules/webhooks/webhook_repository.hpp"

#include <drogon/drogon.h>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::webhooks {

    struct CreateWebhookRequest {
        std::string user_id;
        std::string target_url;
        std::vector<std::string> events;
    };

    class WebhookService {
    public:
        explicit WebhookService(std::shared_ptr<WebhookRepository> repo);

        [[nodiscard]] WebhookEndpointRecord create_webhook(const CreateWebhookRequest &req);
        [[nodiscard]] std::vector<WebhookEndpointRecord> list_webhooks(const std::string &user_id);
        void delete_webhook(const std::string &user_id, const std::string &webhook_id);
        [[nodiscard]] std::vector<WebhookDeliveryRecord> list_deliveries(
            const std::string &user_id,
            const std::string &webhook_id,
            int limit = 20);
        [[nodiscard]] drogon::Task<int> dispatch_event(
            const std::string &user_id,
            const std::string &event_type,
            const std::string &payload_json,
            const std::optional<std::string> &outbox_event_id = std::nullopt);
        [[nodiscard]] static std::string compute_hmac_sha256_hex(
            const std::string &secret,
            const std::string &message);

    private:
        [[nodiscard]] static std::string generate_signing_secret();

        std::shared_ptr<WebhookRepository> repo_;
    };

} // namespace lockstep::webhooks
