#pragma once

#include <drogon/orm/DbClient.h>
#include <json/json.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lockstep::shortener {
    enum class PaymentLinkStatus {
        ACTIVE,
        EXHAUSTED,
        EXPIRED,
        REVOKED
    };

    [[nodiscard]] std::string to_string(PaymentLinkStatus status);

    [[nodiscard]] PaymentLinkStatus parse_link_status(std::string_view raw);

    struct PaymentLinkRecord {
        std::string id;
        int64_t snowflake_id{0};
        std::string code;
        std::string creator_user_id;
        std::string destination_account_id;
        std::string title;
        std::optional<int64_t> amount_minor;
        std::string currency;
        std::optional<int32_t> max_uses;
        int32_t use_count{0};
        PaymentLinkStatus status{PaymentLinkStatus::ACTIVE};
        std::string expires_at;
        std::optional<std::string> revoked_at;
        std::string created_at;

        [[nodiscard]] Json::Value to_cache_json() const;

        [[nodiscard]] static std::optional<PaymentLinkRecord> from_cache_json(const Json::Value &json);
    };

    struct CreatePaymentLinkParams {
        int64_t snowflake_id{0};
        std::string code;
        std::string creator_user_id;
        std::string destination_account_id;
        std::string title;
        std::optional<int64_t> amount_minor;
        std::string currency;
        std::optional<int32_t> max_uses;
        int64_t expires_in_seconds{86400};
    };

    struct RedemptionResult {
        std::string redemption_id;
        std::string link_id;
        std::string code;
        std::string transaction_id;
        PaymentLinkStatus link_status{PaymentLinkStatus::ACTIVE};
        std::optional<int32_t> remaining_uses;
    };

    class LinkRepository {
    public:
        explicit LinkRepository(drogon::orm::DbClientPtr db_client);

        // Verifies destination account belongs to creator, is ACTIVE, and returns its currency
        [[nodiscard]] std::optional<std::string> find_owned_active_account_currency(
            const std::string &account_id,
            const std::string &owner_user_id);

        // Inserts a new payment link and returns the hydrated record
        [[nodiscard]] PaymentLinkRecord insert_link(const CreatePaymentLinkParams &params);

        // Fetches a link by Base62 code (also lazily transitions ACTIVE -> EXPIRED if past expires_at)
        [[nodiscard]] std::optional<PaymentLinkRecord> find_by_code(const std::string &code);

        // Fetches a link by UUID
        [[nodiscard]] std::optional<PaymentLinkRecord> find_by_id(const std::string &link_id);

        // Lists links created by a user, optionally filtered by status
        [[nodiscard]] std::vector<PaymentLinkRecord> list_by_creator(
            const std::string &creator_user_id,
            std::optional<PaymentLinkStatus> status_filter = std::nullopt);

        // Revokes an ACTIVE link owned by creator_user_id; returns updated record if transitioned
        [[nodiscard]] std::optional<PaymentLinkRecord> revoke_link(
            const std::string &link_id,
            const std::string &creator_user_id);

        // Locks payment_link row FOR UPDATE, validates state/amount, records redemption, increments use_count
        // Runs inside an already-open DB transaction or dedicated transaction
        [[nodiscard]] PaymentLinkRecord lock_and_validate_for_redemption(
            const std::shared_ptr<drogon::orm::Transaction> &tx,
            const std::string &code,
            int64_t requested_amount_minor);

        void record_redemption_and_increment(
            const std::shared_ptr<drogon::orm::Transaction> &tx,
            const std::string &link_id,
            const std::string &payer_user_id,
            const std::string &source_account_id,
            const std::string &transaction_id,
            int64_t amount_minor,
            const std::string &currency,
            PaymentLinkRecord &updated_link_out);

        // Fire-and-forget click telemetry insert
        void insert_click_async(
            const std::string &payment_link_id,
            const std::string &ip_hash,
            const std::string &user_agent,
            const std::string &referer);

    private:
        static PaymentLinkRecord map_row(const drogon::orm::Row &row);

        drogon::orm::DbClientPtr db_;
    };
} // namespace lockstep::shortener
