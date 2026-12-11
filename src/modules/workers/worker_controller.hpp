#pragma once

#include "modules/workers/event_consumers.hpp"
#include "modules/workers/outbox_relay.hpp"
#include "modules/workers/schedule_runner.hpp"

#include <drogon/HttpController.h>
#include <memory>
#include <string>

namespace lockstep::workers {

    class WorkerController : public drogon::HttpController<WorkerController, false> {
    public:
        WorkerController(
            std::shared_ptr<std::shared_ptr<OutboxRelay>> outbox_relay,
            std::shared_ptr<std::shared_ptr<ScheduleRunner>> schedule_runner,
            std::shared_ptr<std::shared_ptr<EventConsumers>> event_consumers,
            std::string worker_secret);

        METHOD_LIST_BEGIN
            ADD_METHOD_TO(WorkerController::flush_outbox, "/internal/workers/outbox/flush", drogon::Post);
            ADD_METHOD_TO(WorkerController::run_schedules, "/internal/workers/schedules/run", drogon::Post);
            ADD_METHOD_TO(WorkerController::consume_event, "/internal/workers/events/consume", drogon::Post);
        METHOD_LIST_END

        drogon::Task<drogon::HttpResponsePtr> flush_outbox(drogon::HttpRequestPtr req);
        drogon::Task<drogon::HttpResponsePtr> run_schedules(drogon::HttpRequestPtr req);
        drogon::Task<drogon::HttpResponsePtr> consume_event(drogon::HttpRequestPtr req);

    private:
        void verify_worker_auth(const drogon::HttpRequestPtr &req) const;

        std::shared_ptr<std::shared_ptr<OutboxRelay>> relay_;
        std::shared_ptr<std::shared_ptr<ScheduleRunner>> runner_;
        std::shared_ptr<std::shared_ptr<EventConsumers>> consumers_;
        std::string worker_secret_;
    };

} // namespace lockstep::workers
