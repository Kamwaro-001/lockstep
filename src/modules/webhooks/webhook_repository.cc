#include "modules/webhooks/webhook_repository.hpp"

#include <sstream>
#include <utility>

namespace lockstep::webhooks {

    WebhookRepository::WebhookRepository(drogon::orm::DbClientPtr db_client)
        : db_(std::move(db_client)) {
    }

    std::string WebhookRepository::to_pg_text_array(const std::vector<std::string> &items) {
        std::ostringstream oss;
        oss << "{";
        for (size_t i = 0; i < items.size(); ++i) {
            if (i > 0) oss << ",";
            oss << "\"" << items[i] << "\"";
        }
        oss << "}";
        return oss.str();
    }

    std::vector<std::string> WebhookRepository::parse_pg_text_array(const std::string &pg_array) {
        std::vector<std::string> out;
        if (pg_array.size() < 2 || pg_array.front() != '{' || pg_array.back() != '}') {
            return out;
        }
        const std::string inner = pg_array.substr(1, pg_array.size() - 2);
        if (inner.empty()) {
            return out;
        }
        std::stringstream ss(inner);
        std::string token;
        while (std::getline(ss, token, ',')) {
            if (token.size() >= 2 && token.front() == '"' && token.back() == '"') {
                token = token.substr(1, token.size() - 2);
            }
            if (!token.empty()) {
                out.push_back(std::move(token));
            }
        }
        return out;
    }

    WebhookEndpointRecord WebhookRepository::create_endpoint(const CreateWebhookParams &params) const {
        auto res = db_->execSqlSync(
            "INSERT INTO webhook_endpoints (user_id, target_url, events, signing_secret) "
            "VALUES ($1::uuid, $2, $3::text[], $4) "
            "RETURNING id::text, user_id::text, target_url, events::text, signing_secret, "
            "is_active, created_at::text, updated_at::text",
            params.user_id,
            params.target_url,
            to_pg_text_array(params.events),
            params.signing_secret);
        return map_endpoint_row(res[0]);
    }

    std::vector<WebhookEndpointRecord> WebhookRepository::list_endpoints_for_user(
        const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "SELECT id::text, user_id::text, target_url, events::text, signing_secret, "
            "is_active, created_at::text, updated_at::text "
            "FROM webhook_endpoints WHERE user_id = $1::uuid ORDER BY created_at DESC",
            user_id);

        std::vector<WebhookEndpointRecord> out;
        out.reserve(res.size());
        for (const auto &row : res) {
            out.push_back(map_endpoint_row(row));
        }
        return out;
    }

    std::vector<WebhookEndpointRecord> WebhookRepository::find_active_subscribers(
        const std::string &user_id,
        const std::string &event_type) const {
        auto res = db_->execSqlSync(
            "SELECT id::text, user_id::text, target_url, events::text, signing_secret, "
            "is_active, created_at::text, updated_at::text "
            "FROM webhook_endpoints "
            "WHERE user_id = $1::uuid AND is_active = TRUE AND ($2 = ANY(events) OR '*' = ANY(events))",
            user_id,
            event_type);

        std::vector<WebhookEndpointRecord> out;
        out.reserve(res.size());
        for (const auto &row : res) {
            out.push_back(map_endpoint_row(row));
        }
        return out;
    }

    bool WebhookRepository::delete_endpoint(
        const std::string &webhook_id,
        const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "DELETE FROM webhook_endpoints WHERE id = $1::uuid AND user_id = $2::uuid",
            webhook_id,
            user_id);
        return res.affectedRows() > 0;
    }

    WebhookDeliveryRecord WebhookRepository::record_delivery(
        const std::string &webhook_id,
        const std::optional<std::string> &outbox_event_id,
        const std::string &event_type,
        const std::string &payload_json,
        std::optional<int> response_status,
        const std::optional<std::string> &response_body,
        bool succeeded) const {
        auto res = db_->execSqlSync(
            "INSERT INTO webhook_deliveries ("
            "  webhook_id, outbox_event_id, event_type, payload, response_status, response_body, delivered_at"
            ") VALUES ("
            "  $1::uuid, NULLIF($2, '')::uuid, $3, $4::jsonb, "
            "  NULLIF($5, 0), NULLIF($6, ''), CASE WHEN $7 THEN NOW() ELSE NULL END"
            ") "
            "RETURNING id::text, webhook_id::text, outbox_event_id::text, event_type, "
            "payload::text, response_status, response_body, delivered_at::text, created_at::text",
            webhook_id,
            outbox_event_id.value_or(""),
            event_type,
            payload_json,
            response_status.value_or(0),
            response_body.value_or(""),
            succeeded);
        return map_delivery_row(res[0]);
    }

    std::vector<WebhookDeliveryRecord> WebhookRepository::list_deliveries_for_webhook(
        const std::string &webhook_id,
        const std::string &user_id,
        int limit) const {
        auto res = db_->execSqlSync(
            "SELECT d.id::text, d.webhook_id::text, d.outbox_event_id::text, d.event_type, "
            "d.payload::text, d.response_status, d.response_body, d.delivered_at::text, d.created_at::text "
            "FROM webhook_deliveries d "
            "JOIN webhook_endpoints e ON e.id = d.webhook_id "
            "WHERE d.webhook_id = $1::uuid AND e.user_id = $2::uuid "
            "ORDER BY d.created_at DESC LIMIT $3",
            webhook_id,
            user_id,
            static_cast<int64_t>(limit));

        std::vector<WebhookDeliveryRecord> out;
        out.reserve(res.size());
        for (const auto &row : res) {
            out.push_back(map_delivery_row(row));
        }
        return out;
    }

    WebhookEndpointRecord WebhookRepository::map_endpoint_row(const drogon::orm::Row &row) {
        WebhookEndpointRecord r;
        r.id = row["id"].as<std::string>();
        r.user_id = row["user_id"].as<std::string>();
        r.target_url = row["target_url"].as<std::string>();
        r.events = parse_pg_text_array(row["events"].as<std::string>());
        r.signing_secret = row["signing_secret"].as<std::string>();
        r.is_active = row["is_active"].as<bool>();
        r.created_at = row["created_at"].as<std::string>();
        r.updated_at = row["updated_at"].as<std::string>();
        return r;
    }

    WebhookDeliveryRecord WebhookRepository::map_delivery_row(const drogon::orm::Row &row) {
        WebhookDeliveryRecord r;
        r.id = row["id"].as<std::string>();
        r.webhook_id = row["webhook_id"].as<std::string>();
        if (!row["outbox_event_id"].isNull()) {
            r.outbox_event_id = row["outbox_event_id"].as<std::string>();
        }
        r.event_type = row["event_type"].as<std::string>();
        r.payload_json = row["payload"].as<std::string>();
        if (!row["response_status"].isNull()) {
            r.response_status = row["response_status"].as<int>();
        }
        if (!row["response_body"].isNull()) {
            r.response_body = row["response_body"].as<std::string>();
        }
        if (!row["delivered_at"].isNull()) {
            r.delivered_at = row["delivered_at"].as<std::string>();
        }
        r.created_at = row["created_at"].as<std::string>();
        return r;
    }

} // namespace lockstep::webhooks
