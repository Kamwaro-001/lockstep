//
// Created by job on 12/11/26.
//

#ifndef WALLET_ENGINE_BUDGET_REPOSITORY_HPP
#define WALLET_ENGINE_BUDGET_REPOSITORY_HPP

#endif //WALLET_ENGINE_BUDGET_REPOSITORY_HPP
#pragma once

#include <drogon/orm/DbClient.h>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::budgeting {
    struct TagRecord {
        std::string id;
        std::string user_id;
        std::string name;
        std::string color_hex;
        std::string created_at;
        std::string updated_at;
    };

    struct BudgetRecord {
        std::string id;
        std::string user_id;
        std::optional<std::string> category_code;
        std::optional<std::string> tag_id;
        std::optional<std::string> tag_name; // Joined for display when tag-scoped
        std::string period_month; // "YYYY-MM"
        int64_t limit_minor{0};
        std::string currency;
        std::vector<int> alert_thresholds; // e.g. {80, 100}
        std::string created_at;
        std::string updated_at;
    };

    struct BudgetAlertRecord {
        std::string id;
        std::string budget_id;
        int threshold_percent{0};
        int64_t spent_minor_at_trigger{0};
        std::optional<std::string> triggered_by_transaction_id;
        std::string triggered_at;
    };

    struct CreateTagParams {
        std::string user_id;
        std::string name;
        std::string color_hex{"#3B82F6"};
    };

    struct CreateBudgetParams {
        std::string user_id;
        std::optional<std::string> category_code;
        std::optional<std::string> tag_id;
        std::string period_month;
        int64_t limit_minor{0};
        std::string currency{"KES"};
        std::vector<int> alert_thresholds{80, 100};
    };

    class BudgetRepository {
    public:
        explicit BudgetRepository(drogon::orm::DbClientPtr db_client);

        // --- Tags ---
        [[nodiscard]] TagRecord create_tag(const CreateTagParams &params) const;

        [[nodiscard]] std::vector<TagRecord> list_tags_for_user(const std::string &user_id) const;

        [[nodiscard]] std::optional<TagRecord> find_tag_by_id_for_user(
            const std::string &tag_id,
            const std::string &user_id) const;

        [[nodiscard]] bool delete_tag(const std::string &tag_id, const std::string &user_id) const;

        // --- Transaction Tagging ---
        [[nodiscard]] bool user_can_access_transaction(
            const std::string &user_id,
            const std::string &transaction_id) const;

        // Attaches tag_ids to a transaction (idempotent ON CONFLICT DO NOTHING)
        void attach_tags_to_transaction(
            const std::string &transaction_id,
            const std::vector<std::string> &tag_ids) const;

        void detach_tag_from_transaction(
            const std::string &transaction_id,
            const std::string &tag_id) const;

        [[nodiscard]] std::vector<TagRecord> list_tags_for_transaction(
            const std::string &transaction_id,
            const std::string &user_id) const;

        // --- Validation Helpers ---
        [[nodiscard]] bool expense_category_exists(
            const std::string &category_code,
            const std::string &currency) const;

        // --- Budgets ---
        [[nodiscard]] BudgetRecord create_budget(const CreateBudgetParams &params) const;

        [[nodiscard]] std::optional<BudgetRecord> find_budget_by_id_for_user(
            const std::string &budget_id,
            const std::string &user_id) const;

        [[nodiscard]] std::vector<BudgetRecord> list_budgets_for_user(
            const std::string &user_id,
            const std::optional<std::string> &period_month = std::nullopt) const;

        [[nodiscard]] bool delete_budget(
            const std::string &budget_id,
            const std::string &user_id) const;

        // Computes actual POSTED spend in minor units for a budget's period_month & scope
        [[nodiscard]] int64_t compute_spent_minor(const BudgetRecord &budget) const;

        // Finds all budgets belonging to user_id that could be affected by transaction_id
        [[nodiscard]] std::vector<BudgetRecord> find_matching_budgets_for_transaction(
            const std::string &user_id,
            const std::string &transaction_id) const;

        // Inserts a fired threshold alert if not already recorded (returns record only if newly inserted)
        [[nodiscard]] std::optional<BudgetAlertRecord> record_alert_if_new(
            const std::string &budget_id,
            int threshold_percent,
            int64_t spent_minor_at_trigger,
            const std::optional<std::string> &triggered_by_transaction_id) const;

        [[nodiscard]] std::vector<BudgetAlertRecord> list_alerts_for_budget(
            const std::string &budget_id) const;

    private:
        [[nodiscard]] static std::vector<int> parse_pg_int_array(const std::string &pg_array);

        [[nodiscard]] static std::string to_pg_int_array(const std::vector<int> &values);

        [[nodiscard]] static TagRecord map_tag_row(const drogon::orm::Row &row);

        [[nodiscard]] static BudgetRecord map_budget_row(const drogon::orm::Row &row);

        [[nodiscard]] static BudgetAlertRecord map_alert_row(const drogon::orm::Row &row);

        drogon::orm::DbClientPtr db_;
    };
} // namespace lockstep::budgeting
