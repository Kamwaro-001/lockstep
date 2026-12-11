#include "modules/schedules/schedule_service.hpp"
#include "common/errors.hpp"
#include "common/money.hpp"

#include <utility>

namespace lockstep::schedules {

    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    ScheduleService::ScheduleService(std::shared_ptr<ScheduleRepository> repo)
        : repo_(std::move(repo)) {
    }

    ScheduledTransferRecord ScheduleService::create_schedule(const CreateScheduleRequest &req) {
        if (!lockstep::money::isValidCurrency(req.currency)) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Invalid ISO currency code");
        }
        if (req.amount_minor <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "amount_minor must be positive");
        }
        if (req.interval_seconds < 60) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "interval_seconds must be at least 60 seconds");
        }
        if (req.next_run_at.empty()) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "next_run_at is required");
        }

        const int dest_count =
            (req.destination_account_id && !req.destination_account_id->empty() ? 1 : 0) +
            (req.destination_handle && !req.destination_handle->empty() ? 1 : 0) +
            (req.destination_category_code && !req.destination_category_code->empty() ? 1 : 0);
        if (dest_count != 1) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "Provide exactly one of destination_account_id, destination_handle, or destination_category_code");
        }

        if (!repo_->user_owns_active_account(req.user_id, req.source_account_id, req.currency)) {
            throw DomainException(
                ErrorCode::FORBIDDEN,
                "source_account_id does not belong to you or currency mismatches");
        }

        return repo_->create_schedule(CreateScheduleParams{
            .user_id = req.user_id,
            .source_account_id = req.source_account_id,
            .destination_account_id = req.destination_account_id,
            .destination_handle = req.destination_handle,
            .destination_category_code = req.destination_category_code,
            .amount_minor = req.amount_minor,
            .currency = req.currency,
            .reference = req.reference,
            .interval_seconds = req.interval_seconds,
            .cron_expr = req.cron_expr,
            .next_run_at = req.next_run_at
        });
    }

    std::vector<ScheduledTransferRecord> ScheduleService::list_schedules(const std::string &user_id) {
        return repo_->list_schedules_for_user(user_id);
    }

    void ScheduleService::cancel_schedule(const std::string &user_id, const std::string &schedule_id) {
        if (!repo_->cancel_schedule(schedule_id, user_id)) {
            throw DomainException(ErrorCode::NOT_FOUND, "Active or paused schedule not found");
        }
    }

} // namespace lockstep::schedules
