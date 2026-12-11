#pragma once

#include <drogon/orm/DbClient.h>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::webhooks {

    struct WebhookEndpointRecord {
        std::string id;
        std::string user_id;
        std::string target_url;
        std::vector<std::string> events;
        std::string signing_secret;
        bool is_active{true};
        std::string created_at;
        std::string updated_at;
    };

    struct WebhookDeliveryRecord {
        std::string id;
        std::string webhook_id;
        std::optional<std::string> outbox_event_id;
        std::string event_type;
        std::string payload_json;
        std::optional<int> response_status;
        std::optional<std::string> response_body;
        std::optional<std::string> delivered_at;
        std::string created_at;
    };

    struct CreateWebhookParams {
        std::string user_id;
        std::string target_url;
        std::vector<std::string> events;
        std::string signing_secret;
    };

    class WebhookRepository {
    public:
        explicit WebhookRepository(drogon::orm::DbClientPtr db_client);

        [[nodiscard]] WebhookEndpointRecord create_endpoint(const CreateWebhookParams &params) const;
        [[nodiscard]] std::vector<WebhookEndpointRecord> list_endpoints_for_user(
            const std::string &user_id) const;
        [[nodiscard]] std::vector<WebhookEndpointRecord> find_active_subscribers(
            const std::string &user_id,
            const std::string &event_type) const;
        [[nodiscard]] bool delete_endpoint(
            const std::string &webhook_id,
            const std::string &user_id) const;
        [[nodiscard]] WebhookDeliveryRecord record_delivery(
            const std::string &webhook_id,
            const std::optional<std::string> &outbox_event_id,
            const std::string &event_type,
            const std::string &payload_json,
            std::optional<int> response_status,
            const std::optional<std::string> &response_body,
            bool succeeded) const;
        [[nodiscard]] std::vector<WebhookDeliveryRecord> list_deliveries_for_webhook(
            const std::string &webhook_id,
            const std::string &user_id,
            int limit = 20) const;

    private:
        [[nodiscard]] static std::string to_pg_text_array(const std::vector<std::string> &items);
        [[nodiscard]] static std::vector<std::string> parse_pg_text_array(const std::string &pg_array);
        [[nodiscard]] static WebhookEndpointRecord map_endpoint_row(const drogon::orm::Row &row);
        [[nodiscard]] static WebhookDeliveryRecord map_delivery_row(const drogon::orm::Row &row);

        drogon::orm::DbClientPtr db_;
    };

} // namespace lockstep::webhooks
