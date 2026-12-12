#include "modules/goals/goal_service.hpp"
#include "common/errors.hpp"
#include "common/money.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <regex>
#include <utility>

namespace lockstep::goals {
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    namespace {
        bool is_valid_iso_date(const std::string &value) {
            static const std::regex pattern(
                "^([0-9]{4})-(0[1-9]|1[0-2])-(0[1-9]|[12][0-9]|3[01])$");
            std::smatch match;
            if (!std::regex_match(value, match, pattern)) return false;
            const auto year = std::chrono::year{std::stoi(match[1].str())};
            const auto month = std::chrono::month{static_cast<unsigned>(std::stoi(match[2].str()))};
            const auto day = std::chrono::day{static_cast<unsigned>(std::stoi(match[3].str()))};
            return year > std::chrono::year{0} &&
                   std::chrono::year_month_day{year, month, day}.ok();
        }

        std::string trimmed(std::string value) {
            const auto first = value.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) return {};
            const auto last = value.find_last_not_of(" \t\r\n");
            return value.substr(first, last - first + 1);
        }
    }

    GoalService::GoalService(
        std::shared_ptr<GoalRepository> repo,
        std::shared_ptr<lockstep::ledger::LedgerService> ledger_service)
        : repo_(std::move(repo)),
          ledger_(std::move(ledger_service)) {
    }

    GoalProgressView GoalService::build_progress_view(const GoalRecord &record) {
        const int64_t remaining = std::max<int64_t>(0, record.target_minor - record.saved_minor);
        const double raw_percent = record.target_minor > 0
            ? static_cast<double>(record.saved_minor) * 100.0 / static_cast<double>(record.target_minor)
            : 0.0;
        return GoalProgressView{
            .goal = record,
            .remaining_minor = remaining,
            .percent_complete = std::round(raw_percent * 100.0) / 100.0
        };
    }

    drogon::Task<GoalProgressView> GoalService::create_goal(const CreateGoalRequest &req) {
        const std::string name = trimmed(req.name);
        if (name.empty() || name.size() > 120) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Goal name must be between 1 and 120 characters");
        }
        if (req.target_minor <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "target_minor must be positive");
        }
        if (!lockstep::money::isValidCurrency(req.currency)) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Invalid ISO currency code");
        }
        if (req.target_date && !req.target_date->empty() && !is_valid_iso_date(*req.target_date)) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "target_date must be a valid YYYY-MM-DD date");
        }

        lockstep::ledger::CreateAccountInput account;
        account.user_id = req.user_id;
        account.name = "Savings goal vault";
        account.type = "VAULT";
        account.currency = req.currency;
        auto vault = co_await ledger_->createAccount(account);

        auto created = repo_->create_goal(CreateGoalParams{
            .user_id = req.user_id,
            .vault_account_id = vault.id,
            .name = name,
            .target_minor = req.target_minor,
            .currency = req.currency,
            .target_date = req.target_date
        });
        co_return build_progress_view(created);
    }

    std::vector<GoalProgressView> GoalService::list_goals(
        const std::string &user_id,
        std::optional<GoalStatus> status_filter) {
        auto records = repo_->list_goals_for_user(user_id, status_filter);
        std::vector<GoalProgressView> out;
        out.reserve(records.size());
        for (const auto &record : records) out.push_back(build_progress_view(record));
        return out;
    }

    GoalProgressView GoalService::get_goal(
        const std::string &user_id,
        const std::string &goal_id) {
        auto record = repo_->find_goal_by_id_for_user(goal_id, user_id);
        if (!record) throw DomainException(ErrorCode::NOT_FOUND, "Savings goal not found");
        return build_progress_view(*record);
    }

    drogon::Task<MoveGoalFundsResponse> GoalService::contribute(const MoveGoalFundsRequest &req) {
        if (req.amount_minor <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "amount_minor must be positive");
        }
        if (req.pin.empty()) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "X-Transaction-Pin is required");
        }

        auto found = repo_->find_goal_by_id_for_user(req.goal_id, req.user_id);
        if (!found) throw DomainException(ErrorCode::NOT_FOUND, "Savings goal not found");
        const auto &goal = *found;
        if (goal.status == GoalStatus::CANCELLED) {
            throw DomainException(ErrorCode::CONFLICT, "Cannot contribute to a cancelled goal");
        }

        std::string source_id;
        if (req.account_id && !req.account_id->empty()) {
            if (!repo_->user_owns_active_account(req.user_id, *req.account_id, goal.currency)) {
                throw DomainException(ErrorCode::FORBIDDEN, "Source account does not belong to you or currency mismatches");
            }
            source_id = *req.account_id;
        } else {
            auto main_id = repo_->find_main_account_id_by_user(req.user_id, goal.currency);
            if (!main_id) {
                throw DomainException(ErrorCode::NOT_FOUND, "No active MAIN account found for " + goal.currency);
            }
            source_id = *main_id;
        }
        if (source_id == goal.vault_account_id) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Source account cannot be the goal vault itself");
        }

        lockstep::ledger::TransferInput transfer;
        transfer.actor_user_id = req.user_id;
        transfer.source_account_id = source_id;
        transfer.destination_account_id = goal.vault_account_id;
        transfer.amount_minor = req.amount_minor;
        transfer.currency = goal.currency;
        transfer.reference = "Goal contribution: " + goal.name;
        transfer.idempotency_key = req.idempotency_key;
        transfer.pin = req.pin;
        auto result = co_await ledger_->executeTransfer(transfer);

        auto refreshed = repo_->find_goal_by_id_for_user(goal.id, req.user_id);
        if (!refreshed) throw DomainException(ErrorCode::NOT_FOUND, "Savings goal not found");
        if (refreshed->status == GoalStatus::ACTIVE && refreshed->saved_minor >= refreshed->target_minor) {
            refreshed = repo_->update_goal_status(goal.id, GoalStatus::COMPLETED);
        }
        co_return MoveGoalFundsResponse{
            .progress = build_progress_view(*refreshed),
            .transaction_id = result.transaction_id
        };
    }

    drogon::Task<MoveGoalFundsResponse> GoalService::withdraw(const MoveGoalFundsRequest &req) {
        if (req.amount_minor <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "amount_minor must be positive");
        }
        if (req.pin.empty()) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "X-Transaction-Pin is required");
        }

        auto found = repo_->find_goal_by_id_for_user(req.goal_id, req.user_id);
        if (!found) throw DomainException(ErrorCode::NOT_FOUND, "Savings goal not found");
        const auto &goal = *found;

        std::string destination_id;
        if (req.account_id && !req.account_id->empty()) {
            if (!repo_->user_owns_active_account(req.user_id, *req.account_id, goal.currency)) {
                throw DomainException(ErrorCode::FORBIDDEN, "Destination account does not belong to you or currency mismatches");
            }
            destination_id = *req.account_id;
        } else {
            auto main_id = repo_->find_main_account_id_by_user(req.user_id, goal.currency);
            if (!main_id) {
                throw DomainException(ErrorCode::NOT_FOUND, "No active MAIN account found for " + goal.currency);
            }
            destination_id = *main_id;
        }
        if (destination_id == goal.vault_account_id) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Destination account cannot be the goal vault itself");
        }

        lockstep::ledger::TransferInput transfer;
        transfer.actor_user_id = req.user_id;
        transfer.source_account_id = goal.vault_account_id;
        transfer.destination_account_id = destination_id;
        transfer.amount_minor = req.amount_minor;
        transfer.currency = goal.currency;
        transfer.reference = "Goal withdrawal: " + goal.name;
        transfer.idempotency_key = req.idempotency_key;
        transfer.pin = req.pin;
        auto result = co_await ledger_->executeTransfer(transfer);

        auto refreshed = repo_->find_goal_by_id_for_user(goal.id, req.user_id);
        if (!refreshed) throw DomainException(ErrorCode::NOT_FOUND, "Savings goal not found");
        if (refreshed->status == GoalStatus::COMPLETED && refreshed->saved_minor < refreshed->target_minor) {
            refreshed = repo_->update_goal_status(goal.id, GoalStatus::ACTIVE);
        }
        co_return MoveGoalFundsResponse{
            .progress = build_progress_view(*refreshed),
            .transaction_id = result.transaction_id
        };
    }

    GoalProgressView GoalService::cancel_goal(
        const std::string &user_id,
        const std::string &goal_id) {
        auto found = repo_->find_goal_by_id_for_user(goal_id, user_id);
        if (!found) throw DomainException(ErrorCode::NOT_FOUND, "Savings goal not found");
        if (found->status == GoalStatus::CANCELLED) {
            throw DomainException(ErrorCode::CONFLICT, "Goal is already cancelled");
        }
        if (found->saved_minor > 0) {
            throw DomainException(ErrorCode::CONFLICT, "Withdraw all remaining funds from the goal vault before cancelling");
        }
        return build_progress_view(repo_->update_goal_status(found->id, GoalStatus::CANCELLED));
    }
} // namespace lockstep::goals
