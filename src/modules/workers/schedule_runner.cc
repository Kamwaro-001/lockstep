#include "modules/workers/schedule_runner.hpp"

#include <exception>
#include <utility>

namespace lockstep::workers {

    ScheduleRunner::ScheduleRunner(
        std::shared_ptr<lockstep::schedules::ScheduleRepository> repo,
        std::shared_ptr<lockstep::ledger::LedgerService> ledger_service)
        : repo_(std::move(repo)),
          ledger_(std::move(ledger_service)) {
    }

    drogon::Task<ScheduleRunStats> ScheduleRunner::run_due_schedules(int batch_size) {
        ScheduleRunStats stats;
        const auto due = repo_->claim_due_schedules(batch_size);
        stats.claimed = static_cast<int>(due.size());
        for (const auto &sched : due) {
            try {
                lockstep::ledger::TransferInput in;
                in.actor_user_id = sched.user_id;
                in.source_account_id = sched.source_account_id;
                in.destination_account_id = sched.destination_account_id;
                in.destination_handle = sched.destination_handle;
                in.destination_category_code = sched.destination_category_code;
                in.amount_minor = sched.amount_minor;
                in.currency = sched.currency;
                in.reference = sched.reference.value_or("Scheduled transfer (" + sched.id + ")");
                in.idempotency_key = "sched-" + sched.id + "-" + sched.next_run_at;
                in.skip_pin_check = true;

                const auto res = co_await ledger_->executeTransfer(in);
                repo_->mark_run_succeeded(sched.id, res.transaction_id);
                ++stats.succeeded;
            } catch (const std::exception &ex) {
                repo_->mark_run_failed(sched.id, ex.what(), 3);
                ++stats.failed;
            }
        }
        co_return stats;
    }

} // namespace lockstep::workers
