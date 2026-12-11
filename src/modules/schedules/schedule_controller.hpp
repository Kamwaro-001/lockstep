#pragma once

#include "modules/schedules/schedule_service.hpp"

#include <drogon/HttpController.h>
#include <functional>
#include <memory>
#include <string>

namespace lockstep::schedules {

    class ScheduleController : public drogon::HttpController<ScheduleController, false> {
    public:
        explicit ScheduleController(std::shared_ptr<std::shared_ptr<ScheduleService>> schedule_service);

        METHOD_LIST_BEGIN
            ADD_METHOD_TO(ScheduleController::create_schedule, "/v1/schedules", drogon::Post,
                          "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(ScheduleController::list_schedules, "/v1/schedules", drogon::Get,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(ScheduleController::cancel_schedule, "/v1/schedules/{id}", drogon::Delete,
                          "lockstep::filters::AuthFilter");
        METHOD_LIST_END

        void create_schedule(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);
        void list_schedules(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);
        void cancel_schedule(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

    private:
        [[nodiscard]] ScheduleService &service() const;

        std::shared_ptr<std::shared_ptr<ScheduleService>> service_;
    };

} // namespace lockstep::schedules
