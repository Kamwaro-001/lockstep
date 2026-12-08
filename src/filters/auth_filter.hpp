#pragma once

#include <drogon/HttpFilter.h>

namespace lockstep::filters {
    class AuthFilter : public drogon::HttpCoroFilter<AuthFilter> {
    public:
        drogon::Task<drogon::HttpResponsePtr> doFilter(const drogon::HttpRequestPtr &req) override;
    };
} // namespace lockstep::filters
