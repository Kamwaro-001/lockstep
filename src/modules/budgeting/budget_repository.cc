//
// Created by job on 12/11/26.
//
#include "modules/budgeting/budget_repository.hpp"
#include "common/errors.hpp"

#include <sstream>
#include <utility>

namespace lockstep::budgeting {
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    BudgetRepository::BudgetRepository(drogon::orm::DbClientPtr db_client)
        : db_(std::move(db_client)) {
    }

    std::vector<int> BudgetRepository::parse_pg_int_array(const std::string &pg_array) {
        std::vector<int> result;
        if (pg_array.size() < 2 || pg_array.front() != '{' || pg_array.back() != '}') {
            return result;
        }
        std::string inner = pg_array.substr(1, pg_array.size() - 2);
        if (inner.empty()) {
            return result;
        }
        std::stringstream ss(inner);
        std::string token;
        while (std::getline(ss, token, ',')) {
            if (!token.empty()) {
                result.push_back(std::stoi(token));
            }
        }
        return result;
    }

    std::string BudgetRepository::to_pg_int_array(const std::vector<int> &values) {
        std::ostringstream oss;
        oss << "{";
        for (size_t i = 0; i < values.size(); ++i) {
            if (i > 0) oss << ",";
            oss << values[i];
        }
        oss << "}";
        return oss.str();
    }

    TagRecord BudgetRepository::create_tag(const CreateTagParams &params) const {
        try {
            auto res = db_->execSqlSync(
                "INSERT INTO tags (user_id, name, color_hex) "
                "VALUES ($1::uuid, trim($2), upper($3)) "
                "RETURNING id::text, user_id::text, name, color_hex, created_at::text, updated_at::text",
                params.user_id,
                params.name,
                params.color_hex);

            return map_tag_row(res[0]);
        } catch (const drogon::orm::DrogonDbException &ex) {
            std::string msg = ex.base().what();
            if (msg.find("uq_tags_user_lower_name") != std::string::npos ||
                msg.find("unique") != std::string::npos) {
                throw DomainException(ErrorCode::CONFLICT, "Tag with this name already exists");
            }
            throw;
        }
    }

    std::vector<TagRecord> BudgetRepository::list_tags_for_user(const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "SELECT id::text, user_id::text, name, color_hex, created_at::text, updated_at::text "
            "FROM tags WHERE user_id = $1::uuid ORDER BY name ASC",
            user_id);

        std::vector<TagRecord> out;
        out.reserve(res.size());
        for (const auto &row: res) {
            out.push_back(map_tag_row(row));
        }
        return out;
    }

    std::optional<TagRecord> BudgetRepository::find_tag_by_id_for_user(
        const std::string &tag_id,
        const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "SELECT id::text, user_id::text, name, color_hex, created_at::text, updated_at::text "
            "FROM tags WHERE id = $1::uuid AND user_id = $2::uuid LIMIT 1",
            tag_id,
            user_id);

        if (res.empty()) {
            return std::nullopt;
        }
        return map_tag_row(res[0]);
    }

    bool BudgetRepository::delete_tag(const std::string &tag_id, const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "DELETE FROM tags WHERE id = $1::uuid AND user_id = $2::uuid",
            tag_id,
            user_id);
        return res.affectedRows() > 0;
    }

    bool BudgetRepository::user_can_access_transaction(
        const std::string &user_id,
        const std::string &transaction_id) const {
        // User initiated the transaction OR owns an account touched by one of its ledger entries
        auto res = db_->execSqlSync(
            "SELECT 1 FROM ledger_transactions lt "
            "WHERE lt.id = $1::uuid "
            "  AND (lt.initiated_by = $2::uuid OR EXISTS ("
            "       SELECT 1 FROM ledger_entries le "
            "       JOIN accounts a ON a.id = le.account_id "
            "       WHERE le.transaction_id = lt.id AND a.user_id = $2::uuid"
            "  )) "
            "LIMIT 1",
            transaction_id,
            user_id);

        return !res.empty();
    }

    void BudgetRepository::attach_tags_to_transaction(
        const std::string &transaction_id,
        const std::vector<std::string> &tag_ids) const {
        for (const auto &tag_id: tag_ids) {
            db_->execSqlSync(
                "INSERT INTO transaction_tags (transaction_id, tag_id) "
                "VALUES ($1::uuid, $2::uuid) "
                "ON CONFLICT (transaction_id, tag_id) DO NOTHING",
                transaction_id,
                tag_id);
        }
    }

    void BudgetRepository::detach_tag_from_transaction(
        const std::string &transaction_id,
        const std::string &tag_id) const {
        db_->execSqlSync(
            "DELETE FROM transaction_tags WHERE transaction_id = $1::uuid AND tag_id = $2::uuid",
            transaction_id,
            tag_id);
    }

    std::vector<TagRecord> BudgetRepository::list_tags_for_transaction(
        const std::string &transaction_id,
        const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "SELECT t.id::text, t.user_id::text, t.name, t.color_hex, t.created_at::text, t.updated_at::text "
            "FROM tags t "
            "JOIN transaction_tags tt ON tt.tag_id = t.id "
            "WHERE tt.transaction_id = $1::uuid AND t.user_id = $2::uuid "
            "ORDER BY t.name ASC",
            transaction_id,
            user_id);

        std::vector<TagRecord> out;
        out.reserve(res.size());
        for (const auto &row: res) {
            out.push_back(map_tag_row(row));
        }
        return out;
    }

    bool BudgetRepository::expense_category_exists(
        const std::string &category_code,
        const std::string &currency) const {
        auto res = db_->execSqlSync(
            "SELECT 1 FROM accounts "
            "WHERE type = 'EXPENSE' AND upper(category_code) = upper($1) "
            "  AND currency = $2 AND status = 'ACTIVE' "
            "LIMIT 1",
            category_code,
            currency);

        return !res.empty();
    }

    BudgetRecord BudgetRepository::create_budget(const CreateBudgetParams &params) const {
        try {
            auto res = db_->execSqlSync(
                "WITH inserted AS ("
                "  INSERT INTO budgets (user_id, category_code, tag_id, period_month, limit_minor, currency, alert_thresholds) "
                "  VALUES ($1::uuid, NULLIF(upper($2), ''), NULLIF($3, '')::uuid, $4, $5, $6, $7::int[]) "
                "  RETURNING *"
                ") "
                "SELECT b.id::text, b.user_id::text, b.category_code, b.tag_id::text, t.name AS tag_name, "
                "b.period_month, b.limit_minor, b.currency, b.alert_thresholds::text, "
                "b.created_at::text, b.updated_at::text "
                "FROM inserted b LEFT JOIN tags t ON t.id = b.tag_id",
                params.user_id,
                params.category_code.value_or(""),
                params.tag_id.value_or(""),
                params.period_month,
                params.limit_minor,
                params.currency,
                to_pg_int_array(params.alert_thresholds));

            return map_budget_row(res[0]);
        } catch (const drogon::orm::DrogonDbException &ex) {
            std::string msg = ex.base().what();
            if (msg.find("uq_budgets_") != std::string::npos ||
                msg.find("unique") != std::string::npos) {
                throw DomainException(
                    ErrorCode::CONFLICT,
                    "A budget already exists for this target and period_month");
            }
            throw;
        }
    }

    std::optional<BudgetRecord> BudgetRepository::find_budget_by_id_for_user(
        const std::string &budget_id,
        const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "SELECT b.id::text, b.user_id::text, b.category_code, b.tag_id::text, t.name AS tag_name, "
            "b.period_month, b.limit_minor, b.currency, b.alert_thresholds::text, "
            "b.created_at::text, b.updated_at::text "
            "FROM budgets b LEFT JOIN tags t ON t.id = b.tag_id "
            "WHERE b.id = $1::uuid AND b.user_id = $2::uuid LIMIT 1",
            budget_id,
            user_id);

        if (res.empty()) {
            return std::nullopt;
        }
        return map_budget_row(res[0]);
    }

    std::vector<BudgetRecord> BudgetRepository::list_budgets_for_user(
        const std::string &user_id,
        const std::optional<std::string> &period_month) const {
        drogon::orm::Result res(nullptr);
        if (period_month && !period_month->empty()) {
            res = db_->execSqlSync(
                "SELECT b.id::text, b.user_id::text, b.category_code, b.tag_id::text, t.name AS tag_name, "
                "b.period_month, b.limit_minor, b.currency, b.alert_thresholds::text, "
                "b.created_at::text, b.updated_at::text "
                "FROM budgets b LEFT JOIN tags t ON t.id = b.tag_id "
                "WHERE b.user_id = $1::uuid AND b.period_month = $2 "
                "ORDER BY b.created_at DESC",
                user_id,
                *period_month);
        } else {
            res = db_->execSqlSync(
                "SELECT b.id::text, b.user_id::text, b.category_code, b.tag_id::text, t.name AS tag_name, "
                "b.period_month, b.limit_minor, b.currency, b.alert_thresholds::text, "
                "b.created_at::text, b.updated_at::text "
                "FROM budgets b LEFT JOIN tags t ON t.id = b.tag_id "
                "WHERE b.user_id = $1::uuid "
                "ORDER BY b.period_month DESC, b.created_at DESC",
                user_id);
        }

        std::vector<BudgetRecord> out;
        out.reserve(res.size());
        for (const auto &row: res) {
            out.push_back(map_budget_row(row));
        }
        return out;
    }

    bool BudgetRepository::delete_budget(
        const std::string &budget_id,
        const std::string &user_id) const {
        auto res = db_->execSqlSync(
            "DELETE FROM budgets WHERE id = $1::uuid AND user_id = $2::uuid",
            budget_id,
            user_id);
        return res.affectedRows() > 0;
    }

    int64_t BudgetRepository::compute_spent_minor(const BudgetRecord &budget) const {
        // Month window: [YYYY-MM-01 00:00:00 UTC, next month 00:00:00 UTC)
        const std::string month_start = budget.period_month + "-01T00:00:00Z";

        if (budget.category_code) {
            // Sum all POSTED outbound spend where user's account was DEBITED
            // and the matching EXPENSE category account was CREDITED in this currency & month.
            auto res = db_->execSqlSync(
                "SELECT COALESCE(SUM(le_user.amount_minor), 0)::bigint AS spent "
                "FROM ledger_transactions lt "
                "JOIN ledger_entries le_user ON le_user.transaction_id = lt.id AND le_user.direction = 'DEBIT' "
                "JOIN accounts a_user ON a_user.id = le_user.account_id AND a_user.user_id = $1::uuid "
                "JOIN ledger_entries le_cat ON le_cat.transaction_id = lt.id AND le_cat.direction = 'CREDIT' "
                "JOIN accounts a_cat ON a_cat.id = le_cat.account_id "
                "  AND a_cat.type = 'EXPENSE' "
                "  AND upper(a_cat.category_code) = upper($2) "
                "  AND a_cat.currency = $3 "
                "WHERE lt.status = 'POSTED' "
                "  AND lt.created_at >= $4::timestamptz "
                "  AND lt.created_at < ($4::timestamptz + INTERVAL '1 month')",
                budget.user_id,
                *budget.category_code,
                budget.currency,
                month_start);

            return res[0]["spent"].as<int64_t>();
        }

        if (budget.tag_id) {
            // Sum all POSTED outbound debits from user's accounts on transactions carrying tag_id
            auto res = db_->execSqlSync(
                "SELECT COALESCE(SUM(le_user.amount_minor), 0)::bigint AS spent "
                "FROM transaction_tags tt "
                "JOIN ledger_transactions lt ON lt.id = tt.transaction_id "
                "JOIN ledger_entries le_user ON le_user.transaction_id = lt.id AND le_user.direction = 'DEBIT' "
                "JOIN accounts a_user ON a_user.id = le_user.account_id "
                "  AND a_user.user_id = $1::uuid "
                "  AND a_user.currency = $3 "
                "WHERE tt.tag_id = $2::uuid "
                "  AND lt.status = 'POSTED' "
                "  AND lt.created_at >= $4::timestamptz "
                "  AND lt.created_at < ($4::timestamptz + INTERVAL '1 month')",
                budget.user_id,
                *budget.tag_id,
                budget.currency,
                month_start);

            return res[0]["spent"].as<int64_t>();
        }

        return 0;
    }

    std::vector<BudgetRecord> BudgetRepository::find_matching_budgets_for_transaction(
        const std::string &user_id,
        const std::string &transaction_id) const {
        auto res = db_->execSqlSync(
            "SELECT DISTINCT b.id::text, b.user_id::text, b.category_code, b.tag_id::text, t.name AS tag_name, "
            "b.period_month, b.limit_minor, b.currency, b.alert_thresholds::text, "
            "b.created_at::text, b.updated_at::text "
            "FROM ledger_transactions lt "
            "JOIN ledger_entries le_user ON le_user.transaction_id = lt.id AND le_user.direction = 'DEBIT' "
            "JOIN accounts a_user ON a_user.id = le_user.account_id AND a_user.user_id = $1::uuid "
            "JOIN budgets b ON b.user_id = $1::uuid "
            "  AND b.currency = a_user.currency "
            "  AND b.period_month = to_char(lt.created_at AT TIME ZONE 'UTC', 'YYYY-MM') "
            "LEFT JOIN tags t ON t.id = b.tag_id "
            "WHERE lt.id = $2::uuid "
            "  AND lt.status = 'POSTED' "
            "  AND ("
            "    (b.category_code IS NOT NULL AND EXISTS ("
            "       SELECT 1 FROM ledger_entries le_cat "
            "       JOIN accounts a_cat ON a_cat.id = le_cat.account_id "
            "       WHERE le_cat.transaction_id = lt.id "
            "         AND le_cat.direction = 'CREDIT' "
            "         AND a_cat.type = 'EXPENSE' "
            "         AND upper(a_cat.category_code) = upper(b.category_code)"
            "    )) "
            "    OR "
            "    (b.tag_id IS NOT NULL AND EXISTS ("
            "       SELECT 1 FROM transaction_tags tt "
            "       WHERE tt.transaction_id = lt.id AND tt.tag_id = b.tag_id"
            "    ))"
            "  )",
            user_id,
            transaction_id);

        std::vector<BudgetRecord> out;
        out.reserve(res.size());
        for (const auto &row: res) {
            out.push_back(map_budget_row(row));
        }
        return out;
    }

    std::optional<BudgetAlertRecord> BudgetRepository::record_alert_if_new(
        const std::string &budget_id,
        int threshold_percent,
        int64_t spent_minor_at_trigger,
        const std::optional<std::string> &triggered_by_transaction_id) const {
        auto res = db_->execSqlSync(
            "INSERT INTO budget_alerts (budget_id, threshold_percent, spent_minor_at_trigger, triggered_by_transaction_id) "
            "VALUES ($1::uuid, $2, $3, NULLIF($4, '')::uuid) "
            "ON CONFLICT (budget_id, threshold_percent) DO NOTHING "
            "RETURNING id::text, budget_id::text, threshold_percent, spent_minor_at_trigger, "
            "triggered_by_transaction_id::text, triggered_at::text",
            budget_id,
            threshold_percent,
            spent_minor_at_trigger,
            triggered_by_transaction_id.value_or(""));

        if (res.empty()) {
            return std::nullopt;
        }
        return map_alert_row(res[0]);
    }

    std::vector<BudgetAlertRecord> BudgetRepository::list_alerts_for_budget(
        const std::string &budget_id) const {
        auto res = db_->execSqlSync(
            "SELECT id::text, budget_id::text, threshold_percent, spent_minor_at_trigger, "
            "triggered_by_transaction_id::text, triggered_at::text "
            "FROM budget_alerts WHERE budget_id = $1::uuid ORDER BY threshold_percent ASC",
            budget_id);

        std::vector<BudgetAlertRecord> out;
        out.reserve(res.size());
        for (const auto &row: res) {
            out.push_back(map_alert_row(row));
        }
        return out;
    }

    TagRecord BudgetRepository::map_tag_row(const drogon::orm::Row &row) {
        TagRecord r;
        r.id = row["id"].as<std::string>();
        r.user_id = row["user_id"].as<std::string>();
        r.name = row["name"].as<std::string>();
        r.color_hex = row["color_hex"].as<std::string>();
        r.created_at = row["created_at"].as<std::string>();
        r.updated_at = row["updated_at"].as<std::string>();
        return r;
    }

    BudgetRecord BudgetRepository::map_budget_row(const drogon::orm::Row &row) {
        BudgetRecord r;
        r.id = row["id"].as<std::string>();
        r.user_id = row["user_id"].as<std::string>();
        if (!row["category_code"].isNull()) r.category_code = row["category_code"].as<std::string>();
        if (!row["tag_id"].isNull()) r.tag_id = row["tag_id"].as<std::string>();
        if (!row["tag_name"].isNull()) r.tag_name = row["tag_name"].as<std::string>();
        r.period_month = row["period_month"].as<std::string>();
        r.limit_minor = row["limit_minor"].as<int64_t>();
        r.currency = row["currency"].as<std::string>();
        r.alert_thresholds = parse_pg_int_array(row["alert_thresholds"].as<std::string>());
        r.created_at = row["created_at"].as<std::string>();
        r.updated_at = row["updated_at"].as<std::string>();
        return r;
    }

    BudgetAlertRecord BudgetRepository::map_alert_row(const drogon::orm::Row &row) {
        BudgetAlertRecord r;
        r.id = row["id"].as<std::string>();
        r.budget_id = row["budget_id"].as<std::string>();
        r.threshold_percent = row["threshold_percent"].as<int>();
        r.spent_minor_at_trigger = row["spent_minor_at_trigger"].as<int64_t>();
        if (!row["triggered_by_transaction_id"].isNull()) {
            r.triggered_by_transaction_id = row["triggered_by_transaction_id"].as<std::string>();
        }
        r.triggered_at = row["triggered_at"].as<std::string>();
        return r;
    }
} // namespace lockstep::budgeting
