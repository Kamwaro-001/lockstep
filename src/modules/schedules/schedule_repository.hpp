#pragma once

#include <drogon/orm/DbClient.h>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::schedules {

    enum class ScheduleStatus {
        ACTIVE,
        PAUSED,
        CANCELLED,
        COMPLETED
    };

    struct ScheduledTransferRecord {
        std::string id;
        std::string user_id;
        std::string source_account_id;
        std::optional<std::string> destination_account_id;
        std::optional<std::string> destination_handle;
        std::optional<std::string> destination_category_code;
        int64_t amount_minor{0};
        std::string currency;
        std::optional<std::string> reference;
        int64_t interval_seconds{86400};
        std::optional<std::string> cron_expr;
        ScheduleStatus status{ScheduleStatus::ACTIVE};
        std::string next_run_at;
        std::optional<std::string> last_run_at;
        std::optional<std::string> last_transaction_id;
        int failure_count{0};
        std::optional<std::string> last_error;
        std::string created_at;
        std::string updated_at;
    };

    struct CreateScheduleParams {
        std::string user_id;
        std::string source_account_id;
        std::optional<std::string> destination_account_id;
        std::optional<std::string> destination_handle;
        std::optional<std::string> destination_category_code;
        int64_t amount_minor{0};
        std::string currency{"KES"};
        std::optional<std::string> reference;
        int64_t interval_seconds{86400};
        std::optional<std::string> cron_expr;
        std::string next_run_at;
    };

    [[nodiscard]] std::string to_string(ScheduleStatus status);
    [[nodiscard]] ScheduleStatus schedule_status_from_string(const std::string &str);

    class ScheduleRepository {
    public:
        explicit ScheduleRepository(drogon::orm::DbClientPtr db_client);
        [[nodiscard]] bool user_owns_active_account(
            const std::string &user_id,
            const std::string &account_id,
            const std::string &currency) const;
        [[nodiscard]] ScheduledTransferRecord create_schedule(const CreateScheduleParams &params) const;
        [[nodiscard]] std::vector<ScheduledTransferRecord> list_schedules_for_user(
            const std::string &user_id) const;
        [[nodiscard]] bool cancel_schedule(
            const std::string &schedule_id,
            const std::string &user_id) const;
        [[nodiscard]] std::vector<ScheduledTransferRecord> claim_due_schedules(int limit = 25) const;
        void mark_run_succeeded(const std::string &schedule_id, const std::string &transaction_id) const;
        void mark_run_failed(
            const std::string &schedule_id,
            const std::string &error_message,
            int max_failures_before_pause = 3) const;

    private:
        [[nodiscard]] static ScheduledTransferRecord map_row(const drogon::orm::Row &row);

        drogon::orm::DbClientPtr db_;
    };

} // namespace lockstep::schedules
