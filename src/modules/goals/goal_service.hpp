#pragma once

#include "modules/goals/goal_repository.hpp"
#include "modules/ledger/ledger_service.hpp"

#include <drogon/drogon.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::goals {
    struct CreateGoalRequest {
        std::string user_id;
        std::string name;
        int64_t target_minor{0};
        std::string currency{"KES"};
        std::optional<std::string> target_date;
    };

    struct GoalProgressView {
        GoalRecord goal;
        int64_t remaining_minor{0};
        double percent_complete{0.0};
    };

    struct MoveGoalFundsRequest {
        std::string user_id;
        std::string goal_id;
        int64_t amount_minor{0};
        std::optional<std::string> account_id;
        std::string pin;
        std::string idempotency_key;
    };

    struct MoveGoalFundsResponse {
        GoalProgressView progress;
        std::string transaction_id;
    };

    class GoalService {
    public:
        GoalService(
            std::shared_ptr<GoalRepository> repo,
            std::shared_ptr<lockstep::ledger::LedgerService> ledger_service);

        [[nodiscard]] drogon::Task<GoalProgressView> create_goal(const CreateGoalRequest &req);
        [[nodiscard]] std::vector<GoalProgressView> list_goals(
            const std::string &user_id,
            std::optional<GoalStatus> status_filter = std::nullopt);
        [[nodiscard]] GoalProgressView get_goal(
            const std::string &user_id,
            const std::string &goal_id);
        [[nodiscard]] drogon::Task<MoveGoalFundsResponse> contribute(const MoveGoalFundsRequest &req);
        [[nodiscard]] drogon::Task<MoveGoalFundsResponse> withdraw(const MoveGoalFundsRequest &req);
        [[nodiscard]] GoalProgressView cancel_goal(
            const std::string &user_id,
            const std::string &goal_id);

    private:
        [[nodiscard]] static GoalProgressView build_progress_view(const GoalRecord &record);

        std::shared_ptr<GoalRepository> repo_;
        std::shared_ptr<lockstep::ledger::LedgerService> ledger_;
    };
} // namespace lockstep::goals
