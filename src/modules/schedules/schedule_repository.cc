#include "modules/schedules/schedule_repository.hpp"
#include "common/errors.hpp"

#include <utility>

namespace lockstep::schedules {

    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    std::string to_string(ScheduleStatus status) {
        switch (status) {
            case ScheduleStatus::ACTIVE: return "ACTIVE";
            case ScheduleStatus::PAUSED: return "PAUSED";
            case ScheduleStatus::CANCELLED: return "CANCELLED";
            case ScheduleStatus::COMPLETED: return "COMPLETED";
        }
        return "ACTIVE";
    }

    ScheduleStatus schedule_status_from_string(const std::string &str) {
        if (str == "ACTIVE") return ScheduleStatus::ACTIVE;
        if (str == "PAUSED") return ScheduleStatus::PAUSED;
        if (str == "CANCELLED") return ScheduleStatus::CANCELLED;
        if (str == "COMPLETED") return ScheduleStatus::COMPLETED;
        throw DomainException(ErrorCode::VALIDATION_ERROR, "Invalid schedule status: " + str);
    }

    ScheduleRepository::ScheduleRepository(drogon::orm::DbClientPtr db_client)
        : db_(std::move(db_client)) {
    }

    bool ScheduleRepository::user_owns_active_account(
        const std::string &user_id,
        const std::string &account_id,
        const std::string &currency) const {
        auto res = db_->execSqlSync(
            "SELECT 1 FROM accounts "
            "WHERE id = $1::uuid AND user_id = $2::uuid AND currency = $3 AND status = 'ACTIVE' "
            "LIMIT 1",
            account_id,
            user_id,
            currency);
        return !res.empty();
    }

    ScheduledTransferRecord ScheduleRepository::create_schedule(const CreateScheduleParams &params) const {
        auto res = db_->execSqlSync(
            "INSERT INTO scheduled_transfers ("
            "  user_id, source_account_id, destination_account_id, destination_handle, "
            "  destination_category_code, amount_minor, currency, reference, "
            "  interval_seconds, cron_expr, status, next_run_at"
            ") VALUES ("
            "  $1::uuid, $2::uuid, NULLIF($3, '')::uuid, NULLIF($4, ''), "
            "  NULLIF(upper($5), ''), $6, $7, NULLIF($8, ''), "
            "  $9, NULLIF($10, ''), 'ACTIVE'::schedule_status, $11::timestamptz"
            ") "
            "RETURNING id::text, user_id::text, source_account_id::text, "
            "destination_account_id::text, destination_handle, destination_category_code, "
            "amount_minor, currency, reference, interval_seconds, cron_expr, "
            "status::text, next_run_at::text, last_run_at::text, last_transaction_id::text, "
            "failure_count, last_error, created_at::text, updated_at::text",
            params.user_id,
            params.source_account_id,
            params.destination_account_id.value_or(""),
            params.destination_handle.value_or(""),
            params.destination_category_code.value_or(""),
            params.amount_minor,
            params.currency,
            params.reference.value_or(""),
            params.interval_seconds,
            params.cron_expr.value_or(""),
            params.next_run_at);
        return map_row(res[0]);
    }

    std::vector<ScheduledTransferRecord> ScheduleRepository::list_schedules_for_user(
        const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "SELECT id::text, user_id::text, source_account_id::text, "
            "destination_account_id::text, destination_handle, destination_category_code, "
            "amount_minor, currency, reference, interval_seconds, cron_expr, "
            "status::text, next_run_at::text, last_run_at::text, last_transaction_id::text, "
            "failure_count, last_error, created_at::text, updated_at::text "
            "FROM scheduled_transfers WHERE user_id = $1::uuid ORDER BY created_at DESC",
            user_id);
        std::vector<ScheduledTransferRecord> out;
        out.reserve(res.size());
        for (const auto &row : res) {
            out.push_back(map_row(row));
        }
        return out;
    }

    bool ScheduleRepository::cancel_schedule(
        const std::string &schedule_id,
        const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "UPDATE scheduled_transfers "
            "SET status = 'CANCELLED'::schedule_status, updated_at = NOW() "
            "WHERE id = $1::uuid AND user_id = $2::uuid AND status IN ('ACTIVE', 'PAUSED')",
            schedule_id,
            user_id);
        return res.affectedRows() > 0;
    }

    std::vector<ScheduledTransferRecord> ScheduleRepository::claim_due_schedules(int limit) const {
        auto res = db_->execSqlSync(
            "WITH due AS ("
            "  SELECT id FROM scheduled_transfers "
            "  WHERE status = 'ACTIVE' AND next_run_at <= NOW() "
            "  ORDER BY next_run_at ASC "
            "  LIMIT $1 "
            "  FOR UPDATE SKIP LOCKED"
            ") "
            "UPDATE scheduled_transfers s "
            "SET next_run_at = s.next_run_at + (s.interval_seconds * INTERVAL '1 second'), "
            "    updated_at = NOW() "
            "FROM due "
            "WHERE s.id = due.id "
            "RETURNING s.id::text, s.user_id::text, s.source_account_id::text, "
            "s.destination_account_id::text, s.destination_handle, s.destination_category_code, "
            "s.amount_minor, s.currency, s.reference, s.interval_seconds, s.cron_expr, "
            "s.status::text, s.next_run_at::text, s.last_run_at::text, s.last_transaction_id::text, "
            "s.failure_count, s.last_error, s.created_at::text, s.updated_at::text",
            static_cast<int64_t>(limit));
        std::vector<ScheduledTransferRecord> out;
        out.reserve(res.size());
        for (const auto &row : res) {
            out.push_back(map_row(row));
        }
        return out;
    }

    void ScheduleRepository::mark_run_succeeded(
        const std::string &schedule_id,
        const std::string &transaction_id) const {
        db_->execSqlSync(
            "UPDATE scheduled_transfers "
            "SET last_run_at = NOW(), last_transaction_id = $2::uuid, "
            "    failure_count = 0, last_error = NULL, updated_at = NOW() "
            "WHERE id = $1::uuid",
            schedule_id,
            transaction_id);
    }

    void ScheduleRepository::mark_run_failed(
        const std::string &schedule_id,
        const std::string &error_message,
        int max_failures_before_pause) const {
        db_->execSqlSync(
            "UPDATE scheduled_transfers "
            "SET failure_count = failure_count + 1, last_error = $2, "
            "    status = CASE WHEN failure_count + 1 >= $3 "
            "                   THEN 'PAUSED'::schedule_status ELSE status END, "
            "    updated_at = NOW() "
            "WHERE id = $1::uuid",
            schedule_id,
            error_message,
            max_failures_before_pause);
    }

    ScheduledTransferRecord ScheduleRepository::map_row(const drogon::orm::Row &row) {
        ScheduledTransferRecord r;
        r.id = row["id"].as<std::string>();
        r.user_id = row["user_id"].as<std::string>();
        r.source_account_id = row["source_account_id"].as<std::string>();
        if (!row["destination_account_id"].isNull()) {
            r.destination_account_id = row["destination_account_id"].as<std::string>();
        }
        if (!row["destination_handle"].isNull()) {
            r.destination_handle = row["destination_handle"].as<std::string>();
        }
        if (!row["destination_category_code"].isNull()) {
            r.destination_category_code = row["destination_category_code"].as<std::string>();
        }
        r.amount_minor = row["amount_minor"].as<int64_t>();
        r.currency = row["currency"].as<std::string>();
        if (!row["reference"].isNull()) r.reference = row["reference"].as<std::string>();
        r.interval_seconds = row["interval_seconds"].as<int64_t>();
        if (!row["cron_expr"].isNull()) r.cron_expr = row["cron_expr"].as<std::string>();
        r.status = schedule_status_from_string(row["status"].as<std::string>());
        r.next_run_at = row["next_run_at"].as<std::string>();
        if (!row["last_run_at"].isNull()) r.last_run_at = row["last_run_at"].as<std::string>();
        if (!row["last_transaction_id"].isNull()) {
            r.last_transaction_id = row["last_transaction_id"].as<std::string>();
        }
        r.failure_count = row["failure_count"].as<int>();
        if (!row["last_error"].isNull()) r.last_error = row["last_error"].as<std::string>();
        r.created_at = row["created_at"].as<std::string>();
        r.updated_at = row["updated_at"].as<std::string>();
        return r;
    }

} // namespace lockstep::schedules
