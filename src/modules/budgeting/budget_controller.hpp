//
// Created by job on 12/11/26.
//

#ifndef WALLET_ENGINE_BUDGET_CONTROLLER_HPP
#define WALLET_ENGINE_BUDGET_CONTROLLER_HPP

#endif //WALLET_ENGINE_BUDGET_CONTROLLER_HPP
#pragma once

#include "modules/budgeting/budget_service.hpp"

#include <drogon/HttpController.h>
#include <functional>
#include <memory>
#include <string>

namespace lockstep::budgeting {
    class BudgetController : public drogon::HttpController<BudgetController, false> {
    public:
        explicit BudgetController(std::shared_ptr<std::shared_ptr<BudgetService> > budget_service);

        METHOD_LIST_BEGIN
            // Tags
            ADD_METHOD_TO(BudgetController::create_tag, "/v1/tags", drogon::Post,
                          "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(BudgetController::list_tags, "/v1/tags", drogon::Get,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(BudgetController::delete_tag, "/v1/tags/{id}", drogon::Delete,
                          "lockstep::filters::AuthFilter");

            // Transaction Tagging
            ADD_METHOD_TO(BudgetController::attach_transaction_tags, "/v1/transfers/{id}/tags", drogon::Post,
                          "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(BudgetController::list_transaction_tags, "/v1/transfers/{id}/tags", drogon::Get,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(BudgetController::detach_transaction_tag, "/v1/transfers/{id}/tags/{tag_id}", drogon::Delete,
                          "lockstep::filters::AuthFilter");

            // Budgets
            ADD_METHOD_TO(BudgetController::create_budget, "/v1/budgets", drogon::Post,
                          "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(BudgetController::list_budgets, "/v1/budgets", drogon::Get,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(BudgetController::get_budget, "/v1/budgets/{id}", drogon::Get,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(BudgetController::delete_budget, "/v1/budgets/{id}", drogon::Delete,
                          "lockstep::filters::AuthFilter");
        METHOD_LIST_END

        // Tags
        void create_tag(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);

        void list_tags(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);

        void delete_tag(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

        // Transaction Tagging
        void attach_transaction_tags(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

        void list_transaction_tags(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

        void detach_transaction_tag(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id,
            std::string tag_id);

        // Budgets
        void create_budget(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);

        void list_budgets(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);

        void get_budget(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

        void delete_budget(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

    private:
        [[nodiscard]] BudgetService &service() const;

        std::shared_ptr<std::shared_ptr<BudgetService> > service_;
    };
} // namespace lockstep::budgeting
