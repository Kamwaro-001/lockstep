//
// Created by job on 12/8/26.
//
#pragma once

#include <drogon/HttpFilter.h>
#include <string>

namespace lockstep::filters {
    class IdempotencyFilter : public drogon::HttpCoroFilter<IdempotencyFilter> {
    public:
        drogon::Task<drogon::HttpResponsePtr> doFilter(const drogon::HttpRequestPtr &req) override;
    };

    // Helper called by controllers (e.g., LedgerController) after completing a request
    // to persist the final HTTP status and JSON body into idempotency_records.
    drogon::Task<void> saveIdempotencyResponse(const std::string &user_id,
                                               const std::string &idempotency_key,
                                               int status_code,
                                               const Json::Value &response_body);
} // namespace lockstep::filters
