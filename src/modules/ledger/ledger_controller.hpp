//
// Created by job on 12/8/26.
//

#pragma once

#include <drogon/HttpController.h>
#include <string>
#include "modules/ledger/ledger_service.hpp"

namespace lockstep::ledger {
    class LedgerController : public drogon::HttpController<LedgerController> {
    public:
        METHOD_LIST_BEGIN
            ADD_METHOD_TO(
                LedgerController::createAccount,
                "/v1/accounts",
                drogon::Post,
                "lockstep::filters::AuthFilter",
                "lockstep::filters::RateLimitFilter");

            ADD_METHOD_TO(
                LedgerController::reverseTransfer,
                "/v1/transfers/{1}/reverse",
                drogon::Post,
                "lockstep::filters::AuthFilter",
                "lockstep::filters::RateLimitFilter",
                "lockstep::filters::IdempotencyFilter");

            ADD_METHOD_TO(
                LedgerController::createTransfer,
                "/v1/transfers",
                drogon::Post,
                "lockstep::filters::AuthFilter",
                "lockstep::filters::RateLimitFilter",
                "lockstep::filters::IdempotencyFilter");

            ADD_METHOD_TO(
                LedgerController::listAccounts,
                "/v1/accounts",
                drogon::Get,
                "lockstep::filters::AuthFilter",
                "lockstep::filters::RateLimitFilter");

            ADD_METHOD_TO(
                LedgerController::listEntries,
                "/v1/accounts/{1}/entries",
                drogon::Get,
                "lockstep::filters::AuthFilter",
                "lockstep::filters::RateLimitFilter");
        METHOD_LIST_END

        drogon::Task<drogon::HttpResponsePtr> createAccount(drogon::HttpRequestPtr req);

        drogon::Task<drogon::HttpResponsePtr> reverseTransfer(
            drogon::HttpRequestPtr req, std::string transaction_id);

        drogon::Task<drogon::HttpResponsePtr> createTransfer(drogon::HttpRequestPtr req);

        drogon::Task<drogon::HttpResponsePtr> listAccounts(drogon::HttpRequestPtr req);

        drogon::Task<drogon::HttpResponsePtr> listEntries(
            drogon::HttpRequestPtr req, std::string account_id);

    private:
        LedgerService service_;
    };
} // namespace lockstep::ledger
