//
// Created by job on 12/11/26.
//

#ifndef WALLET_ENGINE_BUDGET_SERVICE_HPP
#define WALLET_ENGINE_BUDGET_SERVICE_HPP

#endif //WALLET_ENGINE_BUDGET_SERVICE_HPP
#pragma once

#include "modules/budgeting/budget_repository.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::budgeting {
    struct CreateTagRequest {
        std::string user_id;
        std::string name;
        std::optional<std::string> color_hex;
    };

    struct AttachTransactionTagsRequest {
        std::string user_id;
        std::string transaction_id;
        std::vector<std::string> tag_ids;
    };

    struct CreateBudgetRequest {
        std::string user_id;
        std::optional<std::string> category_code;
        std::optional<std::string> tag_id;
        std::string period_month; // "YYYY-MM"
        int64_t limit_minor{0};
        std::string currency{"KES"};
        std::vector<int> alert_thresholds{80, 100};
    };

    struct BudgetProgressView {
        BudgetRecord budget;
        int64_t spent_minor{0};
        int64_t remaining_minor{0};
        double percent_used{0.0};
        std::vector<BudgetAlertRecord> triggered_alerts;
    };

    struct TriggeredThresholdEvent {
        std::string user_id;
        std::string budget_id;
        std::optional<std::string> category_code;
        std::optional<std::string> tag_id;
        std::optional<std::string> tag_name;
        std::string period_month;
        int threshold_percent{0};
        int64_t spent_minor{0};
        int64_t limit_minor{0};
        std::string currency;
        std::string transaction_id;
    };

    class BudgetService {
    public:
        explicit BudgetService(std::shared_ptr<BudgetRepository> repo);

        // --- Tags ---
        [[nodiscard]] TagRecord create_tag(const CreateTagRequest &req);

        [[nodiscard]] std::vector<TagRecord> list_tags(const std::string &user_id);

        void delete_tag(const std::string &user_id, const std::string &tag_id);

        // --- Transaction Tagging ---
        // Attaches tags to a transaction and evaluates any newly crossed tag-budget thresholds
        [[nodiscard]] std::vector<TagRecord> attach_tags_to_transaction(
            const AttachTransactionTagsRequest &req);

        void detach_tag_from_transaction(
            const std::string &user_id,
            const std::string &transaction_id,
            const std::string &tag_id);

        [[nodiscard]] std::vector<TagRecord> list_transaction_tags(
            const std::string &user_id,
            const std::string &transaction_id);

        // --- Budgets ---
        [[nodiscard]] BudgetProgressView create_budget(const CreateBudgetRequest &req);

        [[nodiscard]] std::vector<BudgetProgressView> list_budgets(
            const std::string &user_id,
            const std::optional<std::string> &period_month = std::nullopt);

        [[nodiscard]] BudgetProgressView get_budget(
            const std::string &user_id,
            const std::string &budget_id);

        void delete_budget(const std::string &user_id, const std::string &budget_id);

        // Evaluates matching category/tag budgets after a transaction is posted or tagged.
        // Idempotent via budget_alerts UNIQUE(budget_id, threshold_percent).
        [[nodiscard]] std::vector<TriggeredThresholdEvent> evaluate_thresholds_for_transaction(
            const std::string &user_id,
            const std::string &transaction_id);

    private:
        [[nodiscard]] BudgetProgressView build_progress_view(const BudgetRecord &record) const;

        std::shared_ptr<BudgetRepository> repo_;
    };
} // namespace lockstep::budgeting
