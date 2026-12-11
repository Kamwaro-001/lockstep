#pragma once

#include "modules/schedules/schedule_repository.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::schedules {

    struct CreateScheduleRequest {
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

    class ScheduleService {
    public:
        explicit ScheduleService(std::shared_ptr<ScheduleRepository> repo);

        [[nodiscard]] ScheduledTransferRecord create_schedule(const CreateScheduleRequest &req);
        [[nodiscard]] std::vector<ScheduledTransferRecord> list_schedules(const std::string &user_id);
        void cancel_schedule(const std::string &user_id, const std::string &schedule_id);

    private:
        std::shared_ptr<ScheduleRepository> repo_;
    };

} // namespace lockstep::schedules
