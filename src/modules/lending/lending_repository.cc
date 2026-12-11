//
// Created by job on 12/11/26.
//
#include "modules/lending/lending_repository.hpp"
#include "common/errors.hpp"

#include <utility>

namespace lockstep::lending {
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    std::string to_string(IouDirection dir) {
        switch (dir) {
            case IouDirection::LENT: return "LENT";
            case IouDirection::BORROWED: return "BORROWED";
        }
        return "LENT";
    }

    IouDirection direction_from_string(const std::string &str) {
        if (str == "LENT") return IouDirection::LENT;
        if (str == "BORROWED") return IouDirection::BORROWED;
        throw DomainException(ErrorCode::VALIDATION_ERROR, "Invalid IOU direction: " + str);
    }

    std::string to_string(IouStatus status) {
        switch (status) {
            case IouStatus::OPEN: return "OPEN";
            case IouStatus::PARTIALLY_PAID: return "PARTIALLY_PAID";
            case IouStatus::SETTLED: return "SETTLED";
            case IouStatus::WRITTEN_OFF: return "WRITTEN_OFF";
        }
        return "OPEN";
    }

    IouStatus status_from_string(const std::string &str) {
        if (str == "OPEN") return IouStatus::OPEN;
        if (str == "PARTIALLY_PAID") return IouStatus::PARTIALLY_PAID;
        if (str == "SETTLED") return IouStatus::SETTLED;
        if (str == "WRITTEN_OFF") return IouStatus::WRITTEN_OFF;
        throw DomainException(ErrorCode::VALIDATION_ERROR, "Invalid IOU status: " + str);
    }

    std::string to_string(SettlementMode mode) {
        switch (mode) {
            case SettlementMode::WALLET_TRANSFER: return "WALLET_TRANSFER";
            case SettlementMode::EXTERNAL_CASH: return "EXTERNAL_CASH";
        }
        return "WALLET_TRANSFER";
    }

    SettlementMode settlement_mode_from_string(const std::string &str) {
        if (str == "WALLET_TRANSFER") return SettlementMode::WALLET_TRANSFER;
        if (str == "EXTERNAL_CASH") return SettlementMode::EXTERNAL_CASH;
        throw DomainException(ErrorCode::VALIDATION_ERROR, "Invalid settlement mode: " + str);
    }

    LendingRepository::LendingRepository(drogon::orm::DbClientPtr db_client)
        : db_(std::move(db_client)) {
    }

    drogon::orm::DbClientPtr LendingRepository::runner(
        const drogon::orm::DbClientPtr &tx) const {
        return tx ? tx : db_;
    }

    std::optional<std::string> LendingRepository::find_user_id_by_handle(
        const std::string &handle,
        const drogon::orm::DbClientPtr &tx) const {
        // Strip leading '@' if caller passed "@alice"
        std::string normalized = (!handle.empty() && handle[0] == '@') ? handle.substr(1) : handle;

        auto res = runner(tx)->execSqlSync(
            "SELECT id::text AS id FROM users WHERE lower(handle) = lower($1) LIMIT 1",
            normalized);

        if (res.empty()) {
            return std::nullopt;
        }
        return res[0]["id"].as<std::string>();
    }

    std::optional<std::string> LendingRepository::find_main_account_id_by_user(
        const std::string &user_id,
        const std::string &currency,
        const drogon::orm::DbClientPtr &tx) const {
        auto res = runner(tx)->execSqlSync(
            "SELECT id::text AS id FROM accounts "
            "WHERE user_id = $1::uuid AND type = 'MAIN' AND currency = $2 AND status = 'ACTIVE' "
            "LIMIT 1",
            user_id,
            currency);

        if (res.empty()) {
            return std::nullopt;
        }
        return res[0]["id"].as<std::string>();
    }

    bool LendingRepository::user_owns_account(
        const std::string &user_id,
        const std::string &account_id,
        const std::string &expected_currency,
        const drogon::orm::DbClientPtr &tx) const {
        auto res = runner(tx)->execSqlSync(
            "SELECT 1 FROM accounts "
            "WHERE id = $1::uuid AND user_id = $2::uuid AND currency = $3 AND status = 'ACTIVE' "
            "LIMIT 1",
            account_id,
            user_id,
            expected_currency);

        return !res.empty();
    }

    BillSplitRecord LendingRepository::create_split(
        const CreateSplitParams &params,
        const drogon::orm::DbClientPtr &tx) const {
        auto res = runner(tx)->execSqlSync(
            "INSERT INTO bill_splits (creator_user_id, paid_from_account_id, title, total_minor, currency) "
            "VALUES ($1::uuid, $2::uuid, $3, $4, $5) "
            "RETURNING id::text, creator_user_id::text, paid_from_account_id::text, "
            "title, total_minor, currency, created_at::text, updated_at::text",
            params.creator_user_id,
            params.paid_from_account_id,
            params.title,
            params.total_minor,
            params.currency);

        return map_split_row(res[0]);
    }

    IouRecord LendingRepository::create_iou(
        const CreateIouParams &params,
        const drogon::orm::DbClientPtr &tx) const {
        auto res = runner(tx)->execSqlSync(
            "INSERT INTO ious ("
            "  owner_user_id, split_id, counterparty_user_id, external_name, "
            "  direction, status, title, notes, total_minor, paid_minor, currency, "
            "  payment_link_id, due_at"
            ") VALUES ("
            "  $1::uuid, NULLIF($2, '')::uuid, NULLIF($3, '')::uuid, NULLIF($4, ''), "
            "  $5::iou_direction, 'OPEN'::iou_status, NULLIF($6, ''), NULLIF($7, ''), "
            "  $8, 0, $9, NULLIF($10, '')::uuid, NULLIF($11, '')::timestamptz"
            ") "
            "RETURNING id::text, owner_user_id::text, split_id::text, counterparty_user_id::text, "
            "external_name, direction::text, status::text, title, notes, total_minor, paid_minor, "
            "currency, payment_link_id::text, due_at::text, settled_at::text, written_off_at::text, "
            "created_at::text, updated_at::text",
            params.owner_user_id,
            params.split_id.value_or(""),
            params.counterparty_user_id.value_or(""),
            params.external_name.value_or(""),
            to_string(params.direction),
            params.title.value_or(""),
            params.notes.value_or(""),
            params.total_minor,
            params.currency,
            params.payment_link_id.value_or(""),
            params.due_at.value_or(""));

        return map_iou_row(res[0]);
    }

    std::optional<IouRecord> LendingRepository::find_iou_by_id(
        const std::string &iou_id,
        const drogon::orm::DbClientPtr &tx) const {
        auto res = runner(tx)->execSqlSync(
            "SELECT id::text, owner_user_id::text, split_id::text, counterparty_user_id::text, "
            "external_name, direction::text, status::text, title, notes, total_minor, paid_minor, "
            "currency, payment_link_id::text, due_at::text, settled_at::text, written_off_at::text, "
            "created_at::text, updated_at::text "
            "FROM ious WHERE id = $1::uuid LIMIT 1",
            iou_id);

        if (res.empty()) {
            return std::nullopt;
        }
        return map_iou_row(res[0]);
    }

    std::optional<IouRecord> LendingRepository::find_iou_for_update(
        const std::string &iou_id,
        const drogon::orm::DbClientPtr &tx) const {
        if (!tx) {
            throw DomainException(ErrorCode::INTERNAL_ERROR, "find_iou_for_update requires an active transaction");
        }

        auto res = tx->execSqlSync(
            "SELECT id::text, owner_user_id::text, split_id::text, counterparty_user_id::text, "
            "external_name, direction::text, status::text, title, notes, total_minor, paid_minor, "
            "currency, payment_link_id::text, due_at::text, settled_at::text, written_off_at::text, "
            "created_at::text, updated_at::text "
            "FROM ious WHERE id = $1::uuid FOR UPDATE",
            iou_id);

        if (res.empty()) {
            return std::nullopt;
        }
        return map_iou_row(res[0]);
    }

    std::vector<IouRecord> LendingRepository::list_ious_for_user(
        const std::string &user_id,
        std::optional<IouStatus> status_filter,
        std::optional<IouDirection> direction_filter) const {
        std::string sql =
                "SELECT id::text, owner_user_id::text, split_id::text, counterparty_user_id::text, "
                "external_name, direction::text, status::text, title, notes, total_minor, paid_minor, "
                "currency, payment_link_id::text, due_at::text, settled_at::text, written_off_at::text, "
                "created_at::text, updated_at::text "
                "FROM ious "
                "WHERE (owner_user_id = $1::uuid OR counterparty_user_id = $1::uuid) ";

        drogon::orm::Result res(nullptr);
        if (status_filter && direction_filter) {
            sql += "AND status = $2::iou_status AND direction = $3::iou_direction ORDER BY created_at DESC";
            res = db_->execSqlSync(sql, user_id, to_string(*status_filter), to_string(*direction_filter));
        } else if (status_filter) {
            sql += "AND status = $2::iou_status ORDER BY created_at DESC";
            res = db_->execSqlSync(sql, user_id, to_string(*status_filter));
        } else if (direction_filter) {
            sql += "AND direction = $2::iou_direction ORDER BY created_at DESC";
            res = db_->execSqlSync(sql, user_id, to_string(*direction_filter));
        } else {
            sql += "ORDER BY created_at DESC";
            res = db_->execSqlSync(sql, user_id);
        }

        std::vector<IouRecord> out;
        out.reserve(res.size());
        for (const auto &row: res) {
            out.push_back(map_iou_row(row));
        }
        return out;
    }

    IouRecord LendingRepository::update_iou_payment_progress(
        const std::string &iou_id,
        int64_t new_paid_minor,
        IouStatus new_status,
        const drogon::orm::DbClientPtr &tx) const {
        auto res = tx->execSqlSync(
            "UPDATE ious "
            "SET paid_minor = $2, "
            "    status = $3::iou_status, "
            "    settled_at = CASE WHEN $3::iou_status = 'SETTLED'::iou_status THEN NOW() ELSE settled_at END, "
            "    updated_at = NOW() "
            "WHERE id = $1::uuid "
            "RETURNING id::text, owner_user_id::text, split_id::text, counterparty_user_id::text, "
            "external_name, direction::text, status::text, title, notes, total_minor, paid_minor, "
            "currency, payment_link_id::text, due_at::text, settled_at::text, written_off_at::text, "
            "created_at::text, updated_at::text",
            iou_id,
            new_paid_minor,
            to_string(new_status));

        return map_iou_row(res[0]);
    }

    IouRecord LendingRepository::mark_iou_written_off(
        const std::string &iou_id,
        const drogon::orm::DbClientPtr &tx) const {
        auto res = tx->execSqlSync(
            "UPDATE ious "
            "SET status = 'WRITTEN_OFF'::iou_status, "
            "    written_off_at = NOW(), "
            "    updated_at = NOW() "
            "WHERE id = $1::uuid "
            "RETURNING id::text, owner_user_id::text, split_id::text, counterparty_user_id::text, "
            "external_name, direction::text, status::text, title, notes, total_minor, paid_minor, "
            "currency, payment_link_id::text, due_at::text, settled_at::text, written_off_at::text, "
            "created_at::text, updated_at::text",
            iou_id);

        return map_iou_row(res[0]);
    }

    IouRepaymentRecord LendingRepository::create_repayment(
        const CreateRepaymentParams &params,
        const drogon::orm::DbClientPtr &tx) const {
        auto res = tx->execSqlSync(
            "INSERT INTO iou_repayments ("
            "  iou_id, recorded_by_user_id, amount_minor, currency, "
            "  settlement_mode, ledger_transaction_id, external_reference"
            ") VALUES ("
            "  $1::uuid, $2::uuid, $3, $4, $5::iou_settlement_mode, "
            "  NULLIF($6, '')::uuid, NULLIF($7, '')"
            ") "
            "RETURNING id::text, iou_id::text, recorded_by_user_id::text, amount_minor, "
            "currency, settlement_mode::text, ledger_transaction_id::text, "
            "external_reference, created_at::text",
            params.iou_id,
            params.recorded_by_user_id,
            params.amount_minor,
            params.currency,
            to_string(params.settlement_mode),
            params.ledger_transaction_id.value_or(""),
            params.external_reference.value_or(""));

        return map_repayment_row(res[0]);
    }

    std::vector<IouRepaymentRecord> LendingRepository::list_repayments_for_iou(
        const std::string &iou_id) const {
        auto res = db_->execSqlSync(
            "SELECT id::text, iou_id::text, recorded_by_user_id::text, amount_minor, "
            "currency, settlement_mode::text, ledger_transaction_id::text, "
            "external_reference, created_at::text "
            "FROM iou_repayments WHERE iou_id = $1::uuid ORDER BY created_at ASC",
            iou_id);

        std::vector<IouRepaymentRecord> out;
        out.reserve(res.size());
        for (const auto &row: res) {
            out.push_back(map_repayment_row(row));
        }
        return out;
    }

    BillSplitRecord LendingRepository::map_split_row(const drogon::orm::Row &row) {
        BillSplitRecord r;
        r.id = row["id"].as<std::string>();
        r.creator_user_id = row["creator_user_id"].as<std::string>();
        r.paid_from_account_id = row["paid_from_account_id"].as<std::string>();
        r.title = row["title"].as<std::string>();
        r.total_minor = row["total_minor"].as<int64_t>();
        r.currency = row["currency"].as<std::string>();
        r.created_at = row["created_at"].as<std::string>();
        r.updated_at = row["updated_at"].as<std::string>();
        return r;
    }

    IouRecord LendingRepository::map_iou_row(const drogon::orm::Row &row) {
        IouRecord r;
        r.id = row["id"].as<std::string>();
        r.owner_user_id = row["owner_user_id"].as<std::string>();
        if (!row["split_id"].isNull()) r.split_id = row["split_id"].as<std::string>();
        if (!row["counterparty_user_id"].isNull())
            r.counterparty_user_id = row["counterparty_user_id"].as<std::string>();
        if (!row["external_name"].isNull()) r.external_name = row["external_name"].as<std::string>();
        r.direction = direction_from_string(row["direction"].as<std::string>());
        r.status = status_from_string(row["status"].as<std::string>());
        if (!row["title"].isNull()) r.title = row["title"].as<std::string>();
        if (!row["notes"].isNull()) r.notes = row["notes"].as<std::string>();
        r.total_minor = row["total_minor"].as<int64_t>();
        r.paid_minor = row["paid_minor"].as<int64_t>();
        r.currency = row["currency"].as<std::string>();
        if (!row["payment_link_id"].isNull()) r.payment_link_id = row["payment_link_id"].as<std::string>();
        if (!row["due_at"].isNull()) r.due_at = row["due_at"].as<std::string>();
        if (!row["settled_at"].isNull()) r.settled_at = row["settled_at"].as<std::string>();
        if (!row["written_off_at"].isNull()) r.written_off_at = row["written_off_at"].as<std::string>();
        r.created_at = row["created_at"].as<std::string>();
        r.updated_at = row["updated_at"].as<std::string>();
        return r;
    }

    IouRepaymentRecord LendingRepository::map_repayment_row(const drogon::orm::Row &row) {
        IouRepaymentRecord r;
        r.id = row["id"].as<std::string>();
        r.iou_id = row["iou_id"].as<std::string>();
        r.recorded_by_user_id = row["recorded_by_user_id"].as<std::string>();
        r.amount_minor = row["amount_minor"].as<int64_t>();
        r.currency = row["currency"].as<std::string>();
        r.settlement_mode = settlement_mode_from_string(row["settlement_mode"].as<std::string>());
        if (!row["ledger_transaction_id"].isNull()) {
            r.ledger_transaction_id = row["ledger_transaction_id"].as<std::string>();
        }
        if (!row["external_reference"].isNull()) {
            r.external_reference = row["external_reference"].as<std::string>();
        }
        r.created_at = row["created_at"].as<std::string>();
        return r;
    }
} // namespace lockstep::lending
