//
// Created by job on 12/8/26.
//

#ifndef WALLET_ENGINE_RATE_LIMIT_FILTER_HPP
#define WALLET_ENGINE_RATE_LIMIT_FILTER_HPP

#endif //WALLET_ENGINE_RATE_LIMIT_FILTER_HPP
#pragma once

#include <drogon/HttpFilter.h>

namespace lockstep::filters {
    class RateLimitFilter : public drogon::HttpCoroFilter<RateLimitFilter> {
    public:
        drogon::Task<drogon::HttpResponsePtr> doFilter(const drogon::HttpRequestPtr &req) override;
    };
} // namespace lockstep::filters
