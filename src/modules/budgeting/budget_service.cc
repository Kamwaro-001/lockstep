//
// Created by job on 12/11/26.
//
#include "modules/budgeting/budget_service.hpp"
#include "common/errors.hpp"
#include "common/money.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <regex>
#include <utility>

namespace lockstep::budgeting {
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    namespace {
        std::string trim_copy(const std::string &s) {
            size_t start = 0;
            while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
                ++start;
            }
            size_t end = s.size();
            while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
                --end;
            }
            return s.substr(start, end - start);
        }

        bool is_valid_hex_color(const std::string &hex) {
            static const std::regex kPattern("^#[0-9A-Fa-f]{6}$");
            return std::regex_match(hex, kPattern);
        }

        bool is_valid_period_month(const std::string &period) {
            static const std::regex kPattern("^[0-9]{4}-(0[1-9]|1[0-2])$");
            return std::regex_match(period, kPattern);
        }

        std::vector<int> normalize_thresholds(std::vector<int> raw) {
            if (raw.empty()) {
                return {80, 100};
            }
            for (int t: raw) {
                if (t <= 0 || t > 1000) {
                    throw DomainException(
                        ErrorCode::VALIDATION_ERROR,
                        "Alert thresholds must be between 1 and 1000 percent");
                }
            }
            std::sort(raw.begin(), raw.end());
            raw.erase(std::unique(raw.begin(), raw.end()), raw.end());
            return raw;
        }
    } // namespace

    BudgetService::BudgetService(std::shared_ptr<BudgetRepository> repo)
        : repo_(std::move(repo)) {
    }

    TagRecord BudgetService::create_tag(const CreateTagRequest &req) {
        std::string cleaned_name = trim_copy(req.name);
        if (cleaned_name.empty() || cleaned_name.size() > 64) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "Tag name must be between 1 and 64 characters");
        }

        std::string color = req.color_hex.value_or("#3B82F6");
        if (!is_valid_hex_color(color)) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "color_hex must be a 6-digit hex color like #3B82F6");
        }

        return repo_->create_tag(CreateTagParams{
            .user_id = req.user_id,
            .name = std::move(cleaned_name),
            .color_hex = std::move(color)
        });
    }

    std::vector<TagRecord> BudgetService::list_tags(const std::string &user_id) {
        return repo_->list_tags_for_user(user_id);
    }

    void BudgetService::delete_tag(const std::string &user_id, const std::string &tag_id) {
        if (!repo_->delete_tag(tag_id, user_id)) {
            throw DomainException(ErrorCode::NOT_FOUND, "Tag not found");
        }
    }

    std::vector<TagRecord> BudgetService::attach_tags_to_transaction(
        const AttachTransactionTagsRequest &req) {
        if (req.tag_ids.empty()) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "At least one tag_id is required");
        }

        if (!repo_->user_can_access_transaction(req.user_id, req.transaction_id)) {
            throw DomainException(
                ErrorCode::NOT_FOUND,
                "Transaction not found or does not belong to you");
        }

        // Verify every tag belongs to the authenticated user before attaching
        for (const auto &tag_id: req.tag_ids) {
            if (!repo_->find_tag_by_id_for_user(tag_id, req.user_id)) {
                throw DomainException(
                    ErrorCode::NOT_FOUND,
                    "Tag not found: " + tag_id);
            }
        }

        repo_->attach_tags_to_transaction(req.transaction_id, req.tag_ids);

        // Re-evaluate tag-scoped budgets in case tagging this transaction pushed a budget over threshold
        (void) evaluate_thresholds_for_transaction(req.user_id, req.transaction_id);

        return repo_->list_tags_for_transaction(req.transaction_id, req.user_id);
    }

    void BudgetService::detach_tag_from_transaction(
        const std::string &user_id,
        const std::string &transaction_id,
        const std::string &tag_id) {
        if (!repo_->user_can_access_transaction(user_id, transaction_id)) {
            throw DomainException(ErrorCode::NOT_FOUND, "Transaction not found");
        }
        if (!repo_->find_tag_by_id_for_user(tag_id, user_id)) {
            throw DomainException(ErrorCode::NOT_FOUND, "Tag not found");
        }
        repo_->detach_tag_from_transaction(transaction_id, tag_id);
    }

    std::vector<TagRecord> BudgetService::list_transaction_tags(
        const std::string &user_id,
        const std::string &transaction_id) {
        if (!repo_->user_can_access_transaction(user_id, transaction_id)) {
            throw DomainException(ErrorCode::NOT_FOUND, "Transaction not found");
        }
        return repo_->list_tags_for_transaction(transaction_id, user_id);
    }

    BudgetProgressView BudgetService::create_budget(const CreateBudgetRequest &req) {
        if (!lockstep::money::isValidCurrency(req.currency)) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Invalid ISO currency code");
        }
        if (!is_valid_period_month(req.period_month)) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "period_month must follow YYYY-MM format (e.g. 2026-12)");
        }
        if (req.limit_minor <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "limit_minor must be positive");
        }

        const bool has_cat = req.category_code && !trim_copy(*req.category_code).empty();
        const bool has_tag = req.tag_id && !trim_copy(*req.tag_id).empty();
        if (has_cat == has_tag) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "Specify exactly one of category_code or tag_id");
        }

        std::optional<std::string> normalized_cat;
        std::optional<std::string> validated_tag_id;

        if (has_cat) {
            std::string cat = trim_copy(*req.category_code);
            for (char &c: cat) {
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
            if (!repo_->expense_category_exists(cat, req.currency)) {
                throw DomainException(
                    ErrorCode::NOT_FOUND,
                    "Active EXPENSE category not found for " + cat + " (" + req.currency + ")");
            }
            normalized_cat = std::move(cat);
        } else {
            std::string tid = trim_copy(*req.tag_id);
            if (!repo_->find_tag_by_id_for_user(tid, req.user_id)) {
                throw DomainException(ErrorCode::NOT_FOUND, "Tag not found: " + tid);
            }
            validated_tag_id = std::move(tid);
        }

        auto thresholds = normalize_thresholds(req.alert_thresholds);

        auto record = repo_->create_budget(CreateBudgetParams{
            .user_id = req.user_id,
            .category_code = normalized_cat,
            .tag_id = validated_tag_id,
            .period_month = req.period_month,
            .limit_minor = req.limit_minor,
            .currency = req.currency,
            .alert_thresholds = std::move(thresholds)
        });

        auto view = build_progress_view(record);

        // If user already has spend in this month/category/tag above a threshold, record those alerts now
        for (int threshold: record.alert_thresholds) {
            if (view.percent_used >= static_cast<double>(threshold)) {
                auto alert = repo_->record_alert_if_new(
                    record.id,
                    threshold,
                    view.spent_minor,
                    std::nullopt);
                if (alert) {
                    view.triggered_alerts.push_back(std::move(*alert));
                }
            }
        }

        return view;
    }

    std::vector<BudgetProgressView> BudgetService::list_budgets(
        const std::string &user_id,
        const std::optional<std::string> &period_month) {
        if (period_month && !period_month->empty() && !is_valid_period_month(*period_month)) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "period_month query parameter must follow YYYY-MM format");
        }

        auto records = repo_->list_budgets_for_user(user_id, period_month);
        std::vector<BudgetProgressView> out;
        out.reserve(records.size());
        for (const auto &rec: records) {
            out.push_back(build_progress_view(rec));
        }
        return out;
    }

    BudgetProgressView BudgetService::get_budget(
        const std::string &user_id,
        const std::string &budget_id) {
        auto rec = repo_->find_budget_by_id_for_user(budget_id, user_id);
        if (!rec) {
            throw DomainException(ErrorCode::NOT_FOUND, "Budget not found");
        }
        return build_progress_view(*rec);
    }

    void BudgetService::delete_budget(const std::string &user_id, const std::string &budget_id) {
        if (!repo_->delete_budget(budget_id, user_id)) {
            throw DomainException(ErrorCode::NOT_FOUND, "Budget not found");
        }
    }

    std::vector<TriggeredThresholdEvent> BudgetService::evaluate_thresholds_for_transaction(
        const std::string &user_id,
        const std::string &transaction_id) {
        std::vector<TriggeredThresholdEvent> newly_triggered;

        auto matching_budgets = repo_->find_matching_budgets_for_transaction(user_id, transaction_id);
        for (const auto &budget: matching_budgets) {
            if (budget.limit_minor <= 0) {
                continue;
            }

            const int64_t spent = repo_->compute_spent_minor(budget);
            const double pct = (static_cast<double>(spent) * 100.0) /
                               static_cast<double>(budget.limit_minor);

            for (int threshold: budget.alert_thresholds) {
                if (pct >= static_cast<double>(threshold)) {
                    auto inserted = repo_->record_alert_if_new(
                        budget.id,
                        threshold,
                        spent,
                        transaction_id);

                    if (inserted) {
                        newly_triggered.push_back(TriggeredThresholdEvent{
                            .user_id = budget.user_id,
                            .budget_id = budget.id,
                            .category_code = budget.category_code,
                            .tag_id = budget.tag_id,
                            .tag_name = budget.tag_name,
                            .period_month = budget.period_month,
                            .threshold_percent = threshold,
                            .spent_minor = spent,
                            .limit_minor = budget.limit_minor,
                            .currency = budget.currency,
                            .transaction_id = transaction_id
                        });
                    }
                }
            }
        }

        return newly_triggered;
    }

    BudgetProgressView BudgetService::build_progress_view(const BudgetRecord &record) const {
        const int64_t spent = repo_->compute_spent_minor(record);
        const int64_t remaining = record.limit_minor - spent; // Can go negative when over budget
        double raw_pct = (record.limit_minor > 0)
                             ? (static_cast<double>(spent) * 100.0) / static_cast<double>(record.limit_minor)
                             : 0.0;
        // Round to 2 decimal places for clean JSON output
        double rounded_pct = std::round(raw_pct * 100.0) / 100.0;

        auto alerts = repo_->list_alerts_for_budget(record.id);

        return BudgetProgressView{
            .budget = record,
            .spent_minor = spent,
            .remaining_minor = remaining,
            .percent_used = rounded_pct,
            .triggered_alerts = std::move(alerts)
        };
    }
} // namespace lockstep::budgeting
