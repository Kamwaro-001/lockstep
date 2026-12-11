//
// Created by job on 12/10/26.
//

#ifndef WALLET_ENGINE_LINK_SERVICE_HPP
#define WALLET_ENGINE_LINK_SERVICE_HPP

#endif //WALLET_ENGINE_LINK_SERVICE_HPP
#pragma once

#include "modules/ledger/ledger_service.hpp"
#include "modules/shortener/link_repository.hpp"

#include <drogon/orm/DbClient.h>
#include <drogon/nosql/RedisClient.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::shortener {
    struct CreateLinkRequest {
        std::string creator_user_id;
        std::string destination_account_id;
        std::string title;
        std::optional<int64_t> amount_minor;
        std::optional<int32_t> max_uses;
        int64_t expires_in_seconds{86400}; // Default 24h
    };

    struct CreateLinkResponse {
        std::string link_id;
        std::string code;
        std::string short_url;
        PaymentLinkStatus status{PaymentLinkStatus::ACTIVE};
        std::string expires_at;
        std::optional<int64_t> amount_minor;
        std::string currency;
    };

    struct UserLinkItem {
        PaymentLinkRecord link;
        std::string short_url;
    };

    struct PublicLinkInfo {
        std::string code;
        std::string title;
        std::optional<int64_t> amount_minor;
        std::string currency;
        PaymentLinkStatus status{PaymentLinkStatus::ACTIVE};
        std::string expires_at;
    };

    struct ResolveLinkResult {
        enum class Outcome {
            FOUND_ACTIVE,
            NOT_FOUND, // 404
            GONE_INACTIVE // 410 (EXPIRED, EXHAUSTED, REVOKED)
        };

        Outcome outcome{Outcome::NOT_FOUND};
        std::optional<PaymentLinkRecord> link;
        std::string checkout_redirect_url;
    };

    struct PayLinkRequest {
        std::string code;
        std::string payer_user_id;
        std::string source_account_id;
        std::string pin;
        std::optional<int64_t> amount_minor; // Required when link is open-amount
        std::string idempotency_key;
    };

    struct PayLinkResponse {
        std::string transaction_id;
        PaymentLinkStatus link_status{PaymentLinkStatus::ACTIVE};
        std::optional<int32_t> remaining_uses;
        int64_t settled_amount_minor{0};
        std::string currency;
    };

    class LinkService {
    public:
        static constexpr const char *kNullSentinel = "__NULL__";
        static constexpr int kActiveCacheTtlSec = 300; // 5 min cache-aside TTL
        static constexpr int kNullSentinelTtlSec = 60; // 1 min negative cache TTL

        LinkService(
            drogon::orm::DbClientPtr db_client,
            std::shared_ptr<LinkRepository> repo,
            drogon::nosql::RedisClientPtr redis,
            std::shared_ptr<lockstep::ledger::LedgerService> ledger_service,
            std::string short_base_url,
            std::string checkout_spa_base_url);

        // POST /v1/links
        [[nodiscard]] CreateLinkResponse create_link(const CreateLinkRequest &req);

        // GET /v1/links
        [[nodiscard]] std::vector<UserLinkItem> list_user_links(
            const std::string &creator_user_id,
            std::optional<PaymentLinkStatus> status_filter = std::nullopt);

        // GET /p/:code (Cache-Aside with NULL sentinel protection + async click telemetry)
        [[nodiscard]] ResolveLinkResult resolve_code(
            const std::string &code,
            const std::string &client_ip_hash,
            const std::string &user_agent,
            const std::string &referer);

        // GET /p/:code/info (Public checkout data without click telemetry or internal IDs)
        [[nodiscard]] PublicLinkInfo get_link_info(const std::string &code);

        // POST /p/:code/pay
        [[nodiscard]] drogon::Task<PayLinkResponse> pay_link(const PayLinkRequest &req);

        // DELETE /v1/links/:id
        [[nodiscard]] PaymentLinkRecord revoke_link(
            const std::string &link_id,
            const std::string &requester_user_id);

    private:
        [[nodiscard]] static std::string cache_key(const std::string &code);

        [[nodiscard]] std::optional<PaymentLinkRecord> lookup_cached_or_db(const std::string &code);

        void write_link_cache(const PaymentLinkRecord &link);

        void evict_link_cache(const std::string &code);

        drogon::orm::DbClientPtr db_;
        std::shared_ptr<LinkRepository> repo_;
        drogon::nosql::RedisClientPtr redis_;
        std::shared_ptr<lockstep::ledger::LedgerService> ledger_;
        std::string short_base_url_;
        std::string checkout_spa_base_url_;
    };
} // namespace lockstep::shortener
