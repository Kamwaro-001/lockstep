//
// Created by job on 12/11/26.
//

#ifndef WALLET_ENGINE_LENDING_CONTROLLER_HPP
#define WALLET_ENGINE_LENDING_CONTROLLER_HPP

#endif //WALLET_ENGINE_LENDING_CONTROLLER_HPP
#pragma once

#include "modules/lending/lending_service.hpp"

#include <drogon/HttpController.h>
#include <functional>
#include <memory>
#include <string>

namespace lockstep::lending {
    class LendingController : public drogon::HttpController<LendingController, false> {
    public:
        explicit LendingController(std::shared_ptr<std::shared_ptr<LendingService> > lending_service);

        METHOD_LIST_BEGIN
            ADD_METHOD_TO(LendingController::create_iou, "/v1/ious", drogon::Post,
                          "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(LendingController::list_ious, "/v1/ious", drogon::Get,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(LendingController::get_iou, "/v1/ious/{id}", drogon::Get,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(LendingController::repay_iou, "/v1/ious/{id}/repay", drogon::Post,
                          "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(LendingController::write_off_iou, "/v1/ious/{id}/write-off", drogon::Post,
                          "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(LendingController::create_split, "/v1/splits", drogon::Post,
                          "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");
        METHOD_LIST_END

        void create_iou(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);

        void list_ious(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);

        void get_iou(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

        drogon::Task<drogon::HttpResponsePtr> repay_iou(
            drogon::HttpRequestPtr req,
            std::string id);

        void write_off_iou(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

        void create_split(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);

    private:
        [[nodiscard]] LendingService &service() const;

        std::shared_ptr<std::shared_ptr<LendingService> > service_;
    };
} // namespace lockstep::lending
