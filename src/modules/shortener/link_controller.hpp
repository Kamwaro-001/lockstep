//
// Created by job on 12/10/26.
//

#ifndef WALLET_ENGINE_LINK_CONTROLLER_HPP
#define WALLET_ENGINE_LINK_CONTROLLER_HPP

#endif //WALLET_ENGINE_LINK_CONTROLLER_HPP
#pragma once

#include "modules/shortener/link_service.hpp"

#include <drogon/HttpController.h>
#include <memory>
#include <string>

namespace lockstep::shortener {
    class LinkController : public drogon::HttpController<LinkController, false> {
    public:
        explicit LinkController(std::shared_ptr<std::shared_ptr<LinkService>> link_service);

        METHOD_LIST_BEGIN
            // Protected endpoints (AuthFilter enforces Bearer JWT + X-Device-Signature)
            ADD_METHOD_TO(LinkController::create_link, "/v1/links", drogon::Post, "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");
            ADD_METHOD_TO(LinkController::revoke_link, "/v1/links/{id}", drogon::Delete,
                          "lockstep::filters::AuthFilter");
            ADD_METHOD_TO(LinkController::pay_link, "/p/{code}/pay", drogon::Post, "lockstep::filters::AuthFilter",
                          "lockstep::filters::IdempotencyFilter");

            // Public unauthenticated short-link resolver (protected by Redis rate limiter)
            ADD_METHOD_TO(LinkController::resolve_link, "/p/{code}", drogon::Get, "lockstep::filters::RateLimitFilter");
        METHOD_LIST_END

        drogon::Task<drogon::HttpResponsePtr> create_link(drogon::HttpRequestPtr req);

        void resolve_link(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string code);

        drogon::Task<drogon::HttpResponsePtr> pay_link(
            drogon::HttpRequestPtr req,
            std::string code);

        void revoke_link(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback,
            std::string id);

    private:
        [[nodiscard]] static std::string sha256_hex(const std::string &input);
        [[nodiscard]] LinkService &service() const;

        std::shared_ptr<std::shared_ptr<LinkService>> service_;
    };
} // namespace lockstep::shortener
