#include "modules/goals/goal_repository.hpp"
#include "common/errors.hpp"

#include <utility>

namespace lockstep::goals {
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    namespace {
        constexpr const char *kGoalSelect =
            "g.id::text, g.user_id::text, g.vault_account_id::text, g.name, "
            "g.target_minor, COALESCE(a.balance_minor, 0)::bigint AS saved_minor, "
            "g.currency, g.target_date::text, g.status::text, "
            "g.completed_at::text, g.cancelled_at::text, g.created_at::text, g.updated_at::text ";
    }

    std::string to_string(GoalStatus status) {
        switch (status) {
            case GoalStatus::ACTIVE: return "ACTIVE";
            case GoalStatus::COMPLETED: return "COMPLETED";
            case GoalStatus::CANCELLED: return "CANCELLED";
        }
        throw DomainException(ErrorCode::INTERNAL_ERROR, "Unknown savings goal status");
    }

    GoalStatus goal_status_from_string(const std::string &str) {
        if (str == "ACTIVE") return GoalStatus::ACTIVE;
        if (str == "COMPLETED") return GoalStatus::COMPLETED;
        if (str == "CANCELLED") return GoalStatus::CANCELLED;
        throw DomainException(ErrorCode::VALIDATION_ERROR, "Invalid goal status: " + str);
    }

    GoalRepository::GoalRepository(drogon::orm::DbClientPtr db_client)
        : db_(std::move(db_client)) {
    }

    std::optional<std::string> GoalRepository::find_main_account_id_by_user(
        const std::string &user_id,
        const std::string &currency) const {
        auto res = db_->execSqlSync(
            "SELECT id::text AS id FROM accounts "
            "WHERE user_id = $1::uuid AND type = 'MAIN' AND currency = $2 "
            "AND status = 'ACTIVE' LIMIT 1",
            user_id,
            currency);
        if (res.empty()) return std::nullopt;
        return res[0]["id"].as<std::string>();
    }

    bool GoalRepository::user_owns_active_account(
        const std::string &user_id,
        const std::string &account_id,
        const std::string &currency) const {
        auto res = db_->execSqlSync(
            "SELECT 1 FROM accounts WHERE id = $1::uuid AND user_id = $2::uuid "
            "AND currency = $3 AND status = 'ACTIVE' LIMIT 1",
            account_id,
            user_id,
            currency);
        return !res.empty();
    }

    GoalRecord GoalRepository::create_goal(const CreateGoalParams &params) const {
        auto res = db_->execSqlSync(
            "WITH inserted AS ("
            "  INSERT INTO savings_goals "
            "    (user_id, vault_account_id, name, target_minor, currency, target_date) "
            "  SELECT $1::uuid, a.id, trim($3), $4, $5, NULLIF($6, '')::date "
            "  FROM accounts a WHERE a.id = $2::uuid AND a.user_id = $1::uuid "
            "    AND a.type = 'VAULT' AND a.currency = $5 AND a.status = 'ACTIVE' "
            "  RETURNING *"
            ") SELECT "
            + std::string(kGoalSelect) +
            "FROM inserted g JOIN accounts a ON a.id = g.vault_account_id",
            params.user_id,
            params.vault_account_id,
            params.name,
            params.target_minor,
            params.currency,
            params.target_date.value_or(""));
        if (res.empty()) {
            throw DomainException(ErrorCode::CONFLICT, "Could not link an active VAULT account to the savings goal");
        }
        return map_row(res[0]);
    }

    std::optional<GoalRecord> GoalRepository::find_goal_by_id_for_user(
        const std::string &goal_id,
        const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "SELECT " + std::string(kGoalSelect) +
            "FROM savings_goals g JOIN accounts a ON a.id = g.vault_account_id "
            "WHERE g.id = $1::uuid AND g.user_id = $2::uuid LIMIT 1",
            goal_id,
            user_id);
        if (res.empty()) return std::nullopt;
        return map_row(res[0]);
    }

    std::vector<GoalRecord> GoalRepository::list_goals_for_user(
        const std::string &user_id,
        std::optional<GoalStatus> status_filter) const {
        drogon::orm::Result res(nullptr);
        if (status_filter) {
            res = db_->execSqlSync(
                "SELECT " + std::string(kGoalSelect) +
                "FROM savings_goals g JOIN accounts a ON a.id = g.vault_account_id "
                "WHERE g.user_id = $1::uuid AND g.status = $2::goal_status "
                "ORDER BY g.created_at DESC",
                user_id,
                to_string(*status_filter));
        } else {
            res = db_->execSqlSync(
                "SELECT " + std::string(kGoalSelect) +
                "FROM savings_goals g JOIN accounts a ON a.id = g.vault_account_id "
                "WHERE g.user_id = $1::uuid ORDER BY g.created_at DESC",
                user_id);
        }

        std::vector<GoalRecord> out;
        out.reserve(res.size());
        for (const auto &row : res) out.push_back(map_row(row));
        return out;
    }

    GoalRecord GoalRepository::update_goal_status(
        const std::string &goal_id,
        GoalStatus new_status) const {
        auto res = db_->execSqlSync(
            "WITH updated AS ("
            "  UPDATE savings_goals "
            "  SET status = $2::goal_status, "
            "      completed_at = CASE WHEN $2::goal_status = 'COMPLETED'::goal_status "
            "        THEN COALESCE(completed_at, NOW()) ELSE completed_at END, "
            "      cancelled_at = CASE WHEN $2::goal_status = 'CANCELLED'::goal_status "
            "        THEN NOW() ELSE cancelled_at END, "
            "      updated_at = NOW() WHERE id = $1::uuid RETURNING *"
            ") SELECT " + std::string(kGoalSelect) +
            "FROM updated g JOIN accounts a ON a.id = g.vault_account_id",
            goal_id,
            to_string(new_status));
        if (res.empty()) {
            throw DomainException(ErrorCode::NOT_FOUND, "Savings goal not found");
        }
        return map_row(res[0]);
    }

    GoalRecord GoalRepository::map_row(const drogon::orm::Row &row) {
        GoalRecord record;
        record.id = row["id"].as<std::string>();
        record.user_id = row["user_id"].as<std::string>();
        record.vault_account_id = row["vault_account_id"].as<std::string>();
        record.name = row["name"].as<std::string>();
        record.target_minor = row["target_minor"].as<int64_t>();
        record.saved_minor = row["saved_minor"].as<int64_t>();
        record.currency = row["currency"].as<std::string>();
        if (!row["target_date"].isNull()) record.target_date = row["target_date"].as<std::string>();
        record.status = goal_status_from_string(row["status"].as<std::string>());
        if (!row["completed_at"].isNull()) record.completed_at = row["completed_at"].as<std::string>();
        if (!row["cancelled_at"].isNull()) record.cancelled_at = row["cancelled_at"].as<std::string>();
        record.created_at = row["created_at"].as<std::string>();
        record.updated_at = row["updated_at"].as<std::string>();
        return record;
    }
} // namespace lockstep::goals
