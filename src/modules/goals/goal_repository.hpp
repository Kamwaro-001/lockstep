#pragma once

#include <drogon/orm/DbClient.h>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::goals {
    enum class GoalStatus {
        ACTIVE,
        COMPLETED,
        CANCELLED
    };

    struct GoalRecord {
        std::string id;
        std::string user_id;
        std::string vault_account_id;
        std::string name;
        int64_t target_minor{0};
        int64_t saved_minor{0};
        std::string currency;
        std::optional<std::string> target_date;
        GoalStatus status{GoalStatus::ACTIVE};
        std::optional<std::string> completed_at;
        std::optional<std::string> cancelled_at;
        std::string created_at;
        std::string updated_at;
    };

    struct CreateGoalParams {
        std::string user_id;
        std::string vault_account_id;
        std::string name;
        int64_t target_minor{0};
        std::string currency{"KES"};
        std::optional<std::string> target_date;
    };

    [[nodiscard]] std::string to_string(GoalStatus status);
    [[nodiscard]] GoalStatus goal_status_from_string(const std::string &str);

    class GoalRepository {
    public:
        explicit GoalRepository(drogon::orm::DbClientPtr db_client);

        [[nodiscard]] std::optional<std::string> find_main_account_id_by_user(
            const std::string &user_id,
            const std::string &currency) const;

        [[nodiscard]] bool user_owns_active_account(
            const std::string &user_id,
            const std::string &account_id,
            const std::string &currency) const;

        [[nodiscard]] GoalRecord create_goal(const CreateGoalParams &params) const;

        [[nodiscard]] std::optional<GoalRecord> find_goal_by_id_for_user(
            const std::string &goal_id,
            const std::string &user_id) const;

        [[nodiscard]] std::vector<GoalRecord> list_goals_for_user(
            const std::string &user_id,
            std::optional<GoalStatus> status_filter = std::nullopt) const;

        [[nodiscard]] GoalRecord update_goal_status(
            const std::string &goal_id,
            GoalStatus new_status) const;

    private:
        [[nodiscard]] static GoalRecord map_row(const drogon::orm::Row &row);

        drogon::orm::DbClientPtr db_;
    };
} // namespace lockstep::goals
