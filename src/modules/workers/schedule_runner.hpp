#pragma once

#include "modules/ledger/ledger_service.hpp"
#include "modules/schedules/schedule_repository.hpp"

#include <drogon/drogon.h>
#include <memory>

namespace lockstep::workers {

    struct ScheduleRunStats {
        int claimed{0};
        int succeeded{0};
        int failed{0};
    };

    class ScheduleRunner {
    public:
        ScheduleRunner(
            std::shared_ptr<lockstep::schedules::ScheduleRepository> repo,
            std::shared_ptr<lockstep::ledger::LedgerService> ledger_service);

        [[nodiscard]] drogon::Task<ScheduleRunStats> run_due_schedules(int batch_size = 25);

    private:
        std::shared_ptr<lockstep::schedules::ScheduleRepository> repo_;
        std::shared_ptr<lockstep::ledger::LedgerService> ledger_;
    };

} // namespace lockstep::workers
