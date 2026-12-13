//
// Created by job on 12/10/26.
//
#include "modules/shortener/link_service.hpp"
#include "common/errors.hpp"
#include "common/snowflake.hpp"

#include <drogon/drogon.h>
#include <json/reader.h>
#include <json/writer.h>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace lockstep::shortener {
    using lockstep::common::Base62;
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;
    using lockstep::common::SnowflakeGenerator;

    namespace {
        [[noreturn]] void translate_ledger_error(const std::exception &error) {
            const std::string message = error.what();
            if (message == "INVALID_PIN") {
                throw DomainException(ErrorCode::FORBIDDEN, "Invalid transaction PIN");
            }
            if (message == "FORBIDDEN_SOURCE_ACCOUNT" ||
                message == "FORBIDDEN_DESTINATION_ACCOUNT") {
                throw DomainException(ErrorCode::FORBIDDEN, "You are not authorized to use this account");
            }
            if (message == "ACCOUNT_NOT_FOUND" || message == "RECIPIENT_NOT_FOUND") {
                throw DomainException(ErrorCode::NOT_FOUND, "Payment account not found");
            }
            if (message == "INSUFFICIENT_FUNDS") {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "Insufficient funds");
            }
            if (message == "ACCOUNT_INACTIVE" || message == "ACCOUNT_FROZEN_OR_CLOSED") {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "An account is inactive");
            }
            if (message == "CURRENCY_MISMATCH") {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "Account currency does not match the payment link");
            }
            throw;
        }

        // Parses ISO-8601 UTC string "YYYY-MM-DDTHH:MM:SSZ" into epoch seconds to verify cached expiry locally
        std::optional<int64_t> parse_iso8601_utc(const std::string &iso) {
            std::tm tm{};
            std::istringstream ss(iso);
            ss >> std::get_time(&tm, "%Y-%m-%dT%H:%M:%SZ");
            if (ss.fail()) {
                return std::nullopt;
            }
#if defined(_WIN32)
            time_t t = _mkgmtime(&tm);
#else
            time_t t = timegm(&tm);
#endif
            return static_cast<int64_t>(t);
        }

        bool is_expired_now(const std::string &expires_at_iso) {
            auto exp = parse_iso8601_utc(expires_at_iso);
            if (!exp.has_value()) return false;
            const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                    .count();
            return now >= *exp;
        }
    } // namespace

    LinkService::LinkService(
        drogon::orm::DbClientPtr db_client,
        std::shared_ptr<LinkRepository> repo,
        drogon::nosql::RedisClientPtr redis,
        std::shared_ptr<lockstep::ledger::LedgerService> ledger_service,
        std::string short_base_url,
        std::string checkout_spa_base_url)
        : db_(std::move(db_client)),
          repo_(std::move(repo)),
          redis_(std::move(redis)),
          ledger_(std::move(ledger_service)),
          short_base_url_(std::move(short_base_url)),
          checkout_spa_base_url_(std::move(checkout_spa_base_url)) {
    }

    std::string LinkService::cache_key(const std::string &code) {
        return "lockstep:link:code:" + code;
    }

    void LinkService::write_link_cache(const PaymentLinkRecord &link) {
        if (!redis_) return;
        Json::StreamWriterBuilder writer;
        writer["indentation"] = "";
        const std::string payload = Json::writeString(writer, link.to_cache_json());
        const auto key = cache_key(link.code);
        redis_->execCommandSync(
            [](const drogon::nosql::RedisResult &result) { return result.asString(); },
            "setex %s %d %s",
            key.c_str(),
            kActiveCacheTtlSec,
            payload.c_str());
    }

    void LinkService::evict_link_cache(const std::string &code) {
        if (!redis_) return;
        const auto key = cache_key(code);
        redis_->execCommandSync(
            [](const drogon::nosql::RedisResult &result) { return result.asInteger(); },
            "del %s",
            key.c_str());
    }

    std::optional<PaymentLinkRecord> LinkService::lookup_cached_or_db(const std::string &code) {
        if (!Base62::decode(code).has_value()) {
            return std::nullopt;
        }

        std::optional<PaymentLinkRecord> link_opt;
        if (redis_) {
            const auto key = cache_key(code);
            const auto cached = redis_->execCommandSync(
                [](const drogon::nosql::RedisResult &result) -> std::optional<std::string> {
                    if (result.isNil()) {
                        return std::nullopt;
                    }
                    return result.asString();
                },
                "get %s",
                key.c_str());
            if (cached.has_value()) {
                if (*cached == kNullSentinel) {
                    return std::nullopt;
                }
                Json::CharReaderBuilder reader;
                Json::Value root;
                std::string errs;
                std::istringstream iss(*cached);
                if (Json::parseFromStream(reader, iss, &root, &errs)) {
                    link_opt = PaymentLinkRecord::from_cache_json(root);
                }
            }
        }

        if (link_opt.has_value() &&
            link_opt->status == PaymentLinkStatus::ACTIVE &&
            is_expired_now(link_opt->expires_at)) {
            evict_link_cache(code);
            link_opt.reset();
        }

        if (!link_opt.has_value()) {
            link_opt = repo_->find_by_code(code);
            if (!link_opt.has_value()) {
                if (redis_) {
                    const auto key = cache_key(code);
                    redis_->execCommandSync(
                        [](const drogon::nosql::RedisResult &result) { return result.asString(); },
                        "setex %s %d %s",
                        key.c_str(),
                        kNullSentinelTtlSec,
                        kNullSentinel);
                }
                return std::nullopt;
            }
            write_link_cache(*link_opt);
        }

        return link_opt;
    }

    CreateLinkResponse LinkService::create_link(const CreateLinkRequest &req) {
        if (req.title.empty() || req.title.size() > 120) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Title must be between 1 and 120 characters");
        }
        if (req.amount_minor.has_value() && *req.amount_minor <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "amount_minor must be positive when specified");
        }
        if (req.max_uses.has_value() && *req.max_uses <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "max_uses must be positive when specified");
        }
        if (req.expires_in_seconds < 60 || req.expires_in_seconds > 31536000) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "expires_in_seconds must be between 60 seconds and 365 days");
        }

        auto currency_opt = repo_->find_owned_active_account_currency(
            req.destination_account_id,
            req.creator_user_id);

        if (!currency_opt.has_value()) {
            throw DomainException(
                ErrorCode::FORBIDDEN,
                "Destination account does not exist, is inactive, or does not belong to you");
        }

        const int64_t snowflake_id = SnowflakeGenerator::instance().next_id();
        const std::string code = Base62::encode(static_cast<uint64_t>(snowflake_id));

        CreatePaymentLinkParams params{
            .snowflake_id = snowflake_id,
            .code = code,
            .creator_user_id = req.creator_user_id,
            .destination_account_id = req.destination_account_id,
            .title = req.title,
            .amount_minor = req.amount_minor,
            .currency = *currency_opt,
            .max_uses = req.max_uses,
            .expires_in_seconds = req.expires_in_seconds
        };

        auto created = repo_->insert_link(params);
        write_link_cache(created);

        return CreateLinkResponse{
            .link_id = created.id,
            .code = created.code,
            .short_url = short_base_url_ + "/p/" + created.code,
            .status = created.status,
            .expires_at = created.expires_at,
            .amount_minor = created.amount_minor,
            .currency = created.currency
        };
    }

    std::vector<UserLinkItem> LinkService::list_user_links(
        const std::string &creator_user_id,
        std::optional<PaymentLinkStatus> status_filter) {
        auto records = repo_->list_by_creator(creator_user_id, status_filter);
        std::vector<UserLinkItem> items;
        items.reserve(records.size());
        for (auto &record: records) {
            auto short_url = short_base_url_ + "/p/" + record.code;
            items.push_back(UserLinkItem{
                .link = std::move(record),
                .short_url = std::move(short_url)
            });
        }
        return items;
    }

    ResolveLinkResult LinkService::resolve_code(
        const std::string &code,
        const std::string &client_ip_hash,
        const std::string &user_agent,
        const std::string &referer) {
        auto link_opt = lookup_cached_or_db(code);
        if (!link_opt.has_value()) {
            return ResolveLinkResult{.outcome = ResolveLinkResult::Outcome::NOT_FOUND};
        }

        // Only the redirect endpoint records click telemetry.
        repo_->insert_click_async(link_opt->id, client_ip_hash, user_agent, referer);

        if (link_opt->status != PaymentLinkStatus::ACTIVE) {
            return ResolveLinkResult{
                .outcome = ResolveLinkResult::Outcome::GONE_INACTIVE,
                .link = link_opt
            };
        }

        std::string redirect_url = checkout_spa_base_url_ + "/pay/" + link_opt->code;
        return ResolveLinkResult{
            .outcome = ResolveLinkResult::Outcome::FOUND_ACTIVE,
            .link = link_opt,
            .checkout_redirect_url = std::move(redirect_url)
        };
    }

    PublicLinkInfo LinkService::get_link_info(const std::string &code) {
        auto link_opt = lookup_cached_or_db(code);
        if (!link_opt.has_value()) {
            throw DomainException(ErrorCode::NOT_FOUND, "Payment link not found");
        }

        if (link_opt->status != PaymentLinkStatus::ACTIVE) {
            throw DomainException(
                ErrorCode::GONE,
                "Payment link is no longer available (status: " + to_string(link_opt->status) + ")");
        }

        return PublicLinkInfo{
            .code = link_opt->code,
            .title = link_opt->title,
            .amount_minor = link_opt->amount_minor,
            .currency = link_opt->currency,
            .status = link_opt->status,
            .expires_at = link_opt->expires_at
        };
    }

    drogon::Task<PayLinkResponse> LinkService::pay_link(const PayLinkRequest &req) {
        if (!Base62::decode(req.code).has_value()) {
            throw DomainException(ErrorCode::NOT_FOUND, "Payment link not found");
        }

        // Pre-fetch outside lock to resolve open vs fixed amount & destination account
        auto pre_link = repo_->find_by_code(req.code);
        if (!pre_link.has_value()) {
            throw DomainException(ErrorCode::NOT_FOUND, "Payment link not found");
        }
        if (pre_link->status != PaymentLinkStatus::ACTIVE) {
            throw DomainException(
                ErrorCode::CONFLICT,
                "Payment link is " + to_string(pre_link->status));
        }

        int64_t effective_amount = 0;
        if (pre_link->amount_minor.has_value()) {
            if (req.amount_minor.has_value() && *req.amount_minor != *pre_link->amount_minor) {
                throw DomainException(
                    ErrorCode::VALIDATION_ERROR,
                    "Amount is fixed by this payment link");
            }
            effective_amount = *pre_link->amount_minor;
        } else {
            if (!req.amount_minor.has_value() || *req.amount_minor <= 0) {
                throw DomainException(
                    ErrorCode::VALIDATION_ERROR,
                    "amount_minor is required for open-amount payment links");
            }
            effective_amount = *req.amount_minor;
        }

        // Lock and validate the link before moving money so concurrent payers cannot
        // settle more transfers than the link's configured maximum uses.
        PaymentLinkRecord updated_link;
        lockstep::ledger::TransferResult transfer_res;
        {
            auto tx = db_->newTransaction();
            auto locked = repo_->lock_and_validate_for_redemption(tx, req.code, effective_amount);

            if (req.source_account_id == locked.destination_account_id) {
                throw DomainException(
                    ErrorCode::VALIDATION_ERROR,
                    "Cannot pay a payment link using its own destination account");
            }

            // Execute double-entry transfer through LedgerService (single authority on money)
            lockstep::ledger::TransferInput transfer_req{
                .actor_user_id = req.payer_user_id,
                .source_account_id = req.source_account_id,
                .destination_account_id = locked.destination_account_id,
                .amount_minor = effective_amount,
                .currency = locked.currency,
                .reference = "Payment link: " + locked.title + " (" + locked.code + ")",
                .idempotency_key = req.idempotency_key,
                .pin = req.pin
            };
            try {
                transfer_res = co_await ledger_->executeTransfer(transfer_req, tx);
            } catch (const DomainException &) {
                throw;
            } catch (const std::exception &error) {
                translate_ledger_error(error);
            }

            repo_->record_redemption_and_increment(
                tx,
                locked.id,
                req.payer_user_id,
                req.source_account_id,
                transfer_res.transaction_id,
                effective_amount,
                locked.currency,
                updated_link);
        }

        // Update Redis cache with new use_count / EXHAUSTED status
        write_link_cache(updated_link);

        std::optional<int32_t> remaining;
        if (updated_link.max_uses.has_value()) {
            remaining = std::max(0, *updated_link.max_uses - updated_link.use_count);
        }

        co_return PayLinkResponse{
            .transaction_id = transfer_res.transaction_id,
            .link_status = updated_link.status,
            .remaining_uses = remaining,
            .settled_amount_minor = effective_amount,
            .currency = updated_link.currency
        };
    }

    PaymentLinkRecord LinkService::revoke_link(
        const std::string &link_id,
        const std::string &requester_user_id) {
        auto existing = repo_->find_by_id(link_id);
        if (!existing.has_value()) {
            throw DomainException(ErrorCode::NOT_FOUND, "Payment link not found");
        }
        if (existing->creator_user_id != requester_user_id) {
            throw DomainException(ErrorCode::FORBIDDEN, "You do not own this payment link");
        }
        if (existing->status != PaymentLinkStatus::ACTIVE) {
            throw DomainException(
                ErrorCode::CONFLICT,
                "Only ACTIVE payment links can be revoked (current: " + to_string(existing->status) + ")");
        }

        auto revoked = repo_->revoke_link(link_id, requester_user_id);
        if (!revoked.has_value()) {
            throw DomainException(ErrorCode::CONFLICT, "Payment link could not be revoked");
        }

        // Evict & refresh Redis cache so subsequent /p/:code hits return 410 immediately
        evict_link_cache(revoked->code);
        write_link_cache(*revoked);

        return *revoked;
    }
} // namespace lockstep::shortener
