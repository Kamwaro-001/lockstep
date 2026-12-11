//
// Created by job on 12/10/26.
//
#include "modules/shortener/link_repository.hpp"
#include "common/errors.hpp"

#include <drogon/drogon.h>
#include <stdexcept>

namespace lockstep::shortener {
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    std::string to_string(PaymentLinkStatus status) {
        switch (status) {
            case PaymentLinkStatus::ACTIVE: return "ACTIVE";
            case PaymentLinkStatus::EXHAUSTED: return "EXHAUSTED";
            case PaymentLinkStatus::EXPIRED: return "EXPIRED";
            case PaymentLinkStatus::REVOKED: return "REVOKED";
        }
        return "ACTIVE";
    }

    PaymentLinkStatus parse_link_status(std::string_view raw) {
        if (raw == "ACTIVE") return PaymentLinkStatus::ACTIVE;
        if (raw == "EXHAUSTED") return PaymentLinkStatus::EXHAUSTED;
        if (raw == "EXPIRED") return PaymentLinkStatus::EXPIRED;
        if (raw == "REVOKED") return PaymentLinkStatus::REVOKED;
        throw std::invalid_argument("Unknown PaymentLinkStatus: " + std::string(raw));
    }

    Json::Value PaymentLinkRecord::to_cache_json() const {
        Json::Value v(Json::objectValue);
        v["id"] = id;
        v["snowflake_id"] = static_cast<Json::Int64>(snowflake_id);
        v["code"] = code;
        v["creator_user_id"] = creator_user_id;
        v["destination_account_id"] = destination_account_id;
        v["title"] = title;
        if (amount_minor.has_value()) {
            v["amount_minor"] = static_cast<Json::Int64>(*amount_minor);
        } else {
            v["amount_minor"] = Json::nullValue;
        }
        v["currency"] = currency;
        if (max_uses.has_value()) {
            v["max_uses"] = *max_uses;
        } else {
            v["max_uses"] = Json::nullValue;
        }
        v["use_count"] = use_count;
        v["status"] = to_string(status);
        v["expires_at"] = expires_at;
        if (revoked_at.has_value()) {
            v["revoked_at"] = *revoked_at;
        } else {
            v["revoked_at"] = Json::nullValue;
        }
        v["created_at"] = created_at;
        return v;
    }

    std::optional<PaymentLinkRecord> PaymentLinkRecord::from_cache_json(const Json::Value &v) {
        if (!v.isObject() || !v.isMember("id") || !v.isMember("code")) {
            return std::nullopt;
        }
        PaymentLinkRecord rec;
        rec.id = v["id"].asString();
        rec.snowflake_id = v["snowflake_id"].asInt64();
        rec.code = v["code"].asString();
        rec.creator_user_id = v["creator_user_id"].asString();
        rec.destination_account_id = v["destination_account_id"].asString();
        rec.title = v["title"].asString();
        if (!v["amount_minor"].isNull()) {
            rec.amount_minor = v["amount_minor"].asInt64();
        }
        rec.currency = v["currency"].asString();
        if (!v["max_uses"].isNull()) {
            rec.max_uses = v["max_uses"].asInt();
        }
        rec.use_count = v["use_count"].asInt();
        rec.status = parse_link_status(v["status"].asString());
        rec.expires_at = v["expires_at"].asString();
        if (!v["revoked_at"].isNull()) {
            rec.revoked_at = v["revoked_at"].asString();
        }
        rec.created_at = v["created_at"].asString();
        return rec;
    }

    LinkRepository::LinkRepository(drogon::orm::DbClientPtr db_client)
        : db_(std::move(db_client)) {
    }

    PaymentLinkRecord LinkRepository::map_row(const drogon::orm::Row &row) {
        PaymentLinkRecord rec;
        rec.id = row["id"].as<std::string>();
        rec.snowflake_id = row["snowflake_id"].as<int64_t>();
        rec.code = row["code"].as<std::string>();
        rec.creator_user_id = row["creator_user_id"].as<std::string>();
        rec.destination_account_id = row["destination_account_id"].as<std::string>();
        rec.title = row["title"].as<std::string>();
        if (!row["amount_minor"].isNull()) {
            rec.amount_minor = row["amount_minor"].as<int64_t>();
        }
        rec.currency = row["currency"].as<std::string>();
        if (!row["max_uses"].isNull()) {
            rec.max_uses = row["max_uses"].as<int32_t>();
        }
        rec.use_count = row["use_count"].as<int32_t>();
        rec.status = parse_link_status(row["status"].as<std::string>());
        rec.expires_at = row["expires_at"].as<std::string>();
        if (!row["revoked_at"].isNull()) {
            rec.revoked_at = row["revoked_at"].as<std::string>();
        }
        rec.created_at = row["created_at"].as<std::string>();
        return rec;
    }

    std::optional<std::string> LinkRepository::find_owned_active_account_currency(
        const std::string &account_id,
        const std::string &owner_user_id) {
        auto res = db_->execSqlSync(
            "SELECT currency FROM accounts "
            "WHERE id = $1::uuid AND user_id = $2::uuid AND status = 'ACTIVE'",
            account_id,
            owner_user_id);

        if (res.empty()) {
            return std::nullopt;
        }
        return res[0]["currency"].as<std::string>();
    }

    PaymentLinkRecord LinkRepository::insert_link(const CreatePaymentLinkParams &params) {
        const std::string sql =
                "INSERT INTO payment_links ("
                "  snowflake_id, code, creator_user_id, destination_account_id, "
                "  title, amount_minor, currency, max_uses, expires_at"
                ") VALUES ("
                "  $1, $2, $3::uuid, $4::uuid, "
                "  $5, NULLIF($6::bigint, 0::bigint), $7, "
                "  NULLIF($8::integer, 0::integer), NOW() + ($9 || ' seconds')::interval"
                ") RETURNING "
                "  id::text, snowflake_id, code, creator_user_id::text, destination_account_id::text, "
                "  title, amount_minor, currency, max_uses, use_count, status::text, "
                "  to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS expires_at, "
                "  to_char(revoked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS revoked_at, "
                "  to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at";

        const int64_t amt_arg = params.amount_minor.value_or(0);
        const int32_t max_uses_arg = params.max_uses.value_or(0);

        auto res = db_->execSqlSync(
            sql,
            params.snowflake_id,
            params.code,
            params.creator_user_id,
            params.destination_account_id,
            params.title,
            amt_arg,
            params.currency,
            max_uses_arg,
            std::to_string(params.expires_in_seconds));

        return map_row(res[0]);
    }

    std::optional<PaymentLinkRecord> LinkRepository::find_by_code(const std::string &code) {
        // Atomically mark expired if past expires_at while returning current state
        const std::string sql =
                "WITH updated AS ("
                "  UPDATE payment_links "
                "  SET status = 'EXPIRED', updated_at = NOW() "
                "  WHERE code = $1 AND status = 'ACTIVE' AND expires_at <= NOW() "
                "  RETURNING *"
                ") "
                "SELECT "
                "  id::text, snowflake_id, code, creator_user_id::text, destination_account_id::text, "
                "  title, amount_minor, currency, max_uses, use_count, status::text, "
                "  to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS expires_at, "
                "  to_char(revoked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS revoked_at, "
                "  to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at "
                "FROM updated "
                "UNION ALL "
                "SELECT "
                "  id::text, snowflake_id, code, creator_user_id::text, destination_account_id::text, "
                "  title, amount_minor, currency, max_uses, use_count, status::text, "
                "  to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS expires_at, "
                "  to_char(revoked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS revoked_at, "
                "  to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at "
                "FROM payment_links "
                "WHERE code = $1 AND NOT EXISTS (SELECT 1 FROM updated)";

        auto res = db_->execSqlSync(sql, code);
        if (res.empty()) {
            return std::nullopt;
        }
        return map_row(res[0]);
    }

    std::optional<PaymentLinkRecord> LinkRepository::find_by_id(const std::string &link_id) {
        auto res = db_->execSqlSync(
            "SELECT "
            "  id::text, snowflake_id, code, creator_user_id::text, destination_account_id::text, "
            "  title, amount_minor, currency, max_uses, use_count, status::text, "
            "  to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS expires_at, "
            "  to_char(revoked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS revoked_at, "
            "  to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at "
            "FROM payment_links WHERE id = $1::uuid",
            link_id);

        if (res.empty()) {
            return std::nullopt;
        }
        return map_row(res[0]);
    }

    std::vector<PaymentLinkRecord> LinkRepository::list_by_creator(
        const std::string &creator_user_id,
        std::optional<PaymentLinkStatus> status_filter) {
        db_->execSqlSync(
            "UPDATE payment_links "
            "SET status = 'EXPIRED', updated_at = NOW() "
            "WHERE creator_user_id = $1::uuid AND status = 'ACTIVE' AND expires_at <= NOW()",
            creator_user_id);

        const std::string select_columns =
                "SELECT "
                "  id::text, snowflake_id, code, creator_user_id::text, destination_account_id::text, "
                "  title, amount_minor, currency, max_uses, use_count, status::text, "
                "  to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS expires_at, "
                "  to_char(revoked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS revoked_at, "
                "  to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at "
                "FROM payment_links ";

        auto res = status_filter.has_value()
                       ? db_->execSqlSync(
                             select_columns +
                                 "WHERE creator_user_id = $1::uuid AND status = $2::payment_link_status "
                                 "ORDER BY created_at DESC",
                             creator_user_id,
                             to_string(*status_filter))
                       : db_->execSqlSync(
                             select_columns +
                                 "WHERE creator_user_id = $1::uuid "
                                 "ORDER BY created_at DESC",
                             creator_user_id);

        std::vector<PaymentLinkRecord> links;
        links.reserve(res.size());
        for (const auto &row: res) {
            links.push_back(map_row(row));
        }
        return links;
    }

    std::optional<PaymentLinkRecord> LinkRepository::revoke_link(
        const std::string &link_id,
        const std::string &creator_user_id) {
        auto res = db_->execSqlSync(
            "UPDATE payment_links "
            "SET status = 'REVOKED', revoked_at = NOW(), updated_at = NOW() "
            "WHERE id = $1::uuid AND creator_user_id = $2::uuid AND status = 'ACTIVE' "
            "RETURNING "
            "  id::text, snowflake_id, code, creator_user_id::text, destination_account_id::text, "
            "  title, amount_minor, currency, max_uses, use_count, status::text, "
            "  to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS expires_at, "
            "  to_char(revoked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS revoked_at, "
            "  to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at",
            link_id,
            creator_user_id);

        if (res.empty()) {
            return std::nullopt;
        }
        return map_row(res[0]);
    }

    PaymentLinkRecord LinkRepository::lock_and_validate_for_redemption(
        const std::shared_ptr<drogon::orm::Transaction> &tx,
        const std::string &code,
        int64_t requested_amount_minor) {
        auto res = tx->execSqlSync(
            "SELECT "
            "  id::text, snowflake_id, code, creator_user_id::text, destination_account_id::text, "
            "  title, amount_minor, currency, max_uses, use_count, status::text, "
            "  to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS expires_at, "
            "  to_char(revoked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS revoked_at, "
            "  to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at, "
            "  (expires_at <= NOW()) AS is_past_expiry "
            "FROM payment_links "
            "WHERE code = $1 "
            "FOR UPDATE",
            code);

        if (res.empty()) {
            throw DomainException(ErrorCode::NOT_FOUND, "Payment link not found");
        }

        auto link = map_row(res[0]);
        const bool is_past_expiry = res[0]["is_past_expiry"].as<bool>();

        if (link.status == PaymentLinkStatus::ACTIVE && is_past_expiry) {
            tx->execSqlSync(
                "UPDATE payment_links SET status = 'EXPIRED', updated_at = NOW() WHERE id = $1::uuid",
                link.id);
            link.status = PaymentLinkStatus::EXPIRED;
        }

        if (link.status != PaymentLinkStatus::ACTIVE) {
            throw DomainException(
                ErrorCode::CONFLICT,
                "Payment link is no longer active (status: " + to_string(link.status) + ")");
        }

        if (link.max_uses.has_value() && link.use_count >= *link.max_uses) {
            throw DomainException(ErrorCode::CONFLICT, "Payment link has reached maximum uses");
        }

        if (link.amount_minor.has_value() && *link.amount_minor != requested_amount_minor) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "Payment amount does not match fixed payment link amount");
        }

        if (requested_amount_minor <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Payment amount must be greater than zero");
        }

        return link;
    }

    void LinkRepository::record_redemption_and_increment(
        const std::shared_ptr<drogon::orm::Transaction> &tx,
        const std::string &link_id,
        const std::string &payer_user_id,
        const std::string &source_account_id,
        const std::string &transaction_id,
        int64_t amount_minor,
        const std::string &currency,
        PaymentLinkRecord &updated_link_out) {
        tx->execSqlSync(
            "INSERT INTO payment_link_redemptions ("
            "  payment_link_id, payer_user_id, source_account_id, transaction_id, amount_minor, currency"
            ") VALUES ($1::uuid, $2::uuid, $3::uuid, $4::uuid, $5, $6)",
            link_id,
            payer_user_id,
            source_account_id,
            transaction_id,
            amount_minor,
            currency);

        auto upd = tx->execSqlSync(
            "UPDATE payment_links "
            "SET "
            "  use_count = use_count + 1, "
            "  status = CASE "
            "    WHEN max_uses IS NOT NULL AND (use_count + 1) >= max_uses THEN 'EXHAUSTED'::payment_link_status "
            "    ELSE status "
            "  END, "
            "  updated_at = NOW() "
            "WHERE id = $1::uuid "
            "RETURNING "
            "  id::text, snowflake_id, code, creator_user_id::text, destination_account_id::text, "
            "  title, amount_minor, currency, max_uses, use_count, status::text, "
            "  to_char(expires_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS expires_at, "
            "  to_char(revoked_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS revoked_at, "
            "  to_char(created_at AT TIME ZONE 'UTC', 'YYYY-MM-DD\"T\"HH24:MI:SS\"Z\"') AS created_at",
            link_id);

        updated_link_out = map_row(upd[0]);
    }

    void LinkRepository::insert_click_async(
        const std::string &payment_link_id,
        const std::string &ip_hash,
        const std::string &user_agent,
        const std::string &referer) {
        db_->execSqlAsync(
            "INSERT INTO payment_link_clicks (payment_link_id, ip_hash, user_agent, referer) "
            "VALUES ($1::uuid, NULLIF($2, ''), NULLIF($3, ''), NULLIF($4, ''))",
            [](const drogon::orm::Result &) {
            },
            [](const drogon::orm::DrogonDbException &e) {
                LOG_WARN << "Failed to record payment link click telemetry: " << e.base().what();
            },
            payment_link_id,
            ip_hash,
            user_agent,
            referer);
    }
} // namespace lockstep::shortener
