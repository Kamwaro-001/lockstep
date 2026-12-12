#pragma once

#include "modules/goals/goal_service.hpp"

#include <drogon/HttpController.h>
#include <functional>
#include <memory>
#include <string>

namespace lockstep::goals {
    class GoalController : public drogon::HttpController<GoalController, false> {
    public:
        explicit GoalController(std::shared_ptr<std::shared_ptr<GoalService>> goal_service);

        METHOD_LIST_BEGIN
            ADD_METHOD_TO(GoalController::create_goal, "/v1/goals", drogon::Post,
                          "lockstep::filters::AuthFilter", "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(GoalController::list_goals, "/v1/goals", drogon::Get,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(GoalController::get_goal, "/v1/goals/{id}", drogon::Get,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(GoalController::contribute, "/v1/goals/{id}/contribute", drogon::Post,
                          "lockstep::filters::AuthFilter", "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(GoalController::withdraw, "/v1/goals/{id}/withdraw", drogon::Post,
                          "lockstep::filters::AuthFilter", "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(GoalController::cancel_goal, "/v1/goals/{id}/cancel", drogon::Post,
                          "lockstep::filters::AuthFilter", "lockstep::filters::IdempotencyFilter");
        METHOD_LIST_END

        drogon::Task<drogon::HttpResponsePtr> create_goal(drogon::HttpRequestPtr req);
        void list_goals(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);
        void get_goal(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);
        drogon::Task<drogon::HttpResponsePtr> contribute(drogon::HttpRequestPtr req, std::string id);
        drogon::Task<drogon::HttpResponsePtr> withdraw(drogon::HttpRequestPtr req, std::string id);
        void cancel_goal(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

    private:
        [[nodiscard]] GoalService &service() const;

        std::shared_ptr<std::shared_ptr<GoalService>> service_;
    };
} // namespace lockstep::goals
