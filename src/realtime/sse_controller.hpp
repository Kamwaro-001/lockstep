#pragma once

#include "realtime/sse_hub.hpp"

#include <drogon/HttpController.h>
#include <functional>
#include <memory>

namespace lockstep::realtime {

    class SseController : public drogon::HttpController<SseController, false> {
    public:
        explicit SseController(std::shared_ptr<SseHub> hub);

        METHOD_LIST_BEGIN
            ADD_METHOD_TO(SseController::stream, "/v1/stream", drogon::Get,
                          "lockstep::filters::AuthFilter");
        METHOD_LIST_END

        void stream(
            const drogon::HttpRequestPtr &req,
            std::function<void(const drogon::HttpResponsePtr &)> &&callback);

    private:
        std::shared_ptr<SseHub> hub_;
    };

} // namespace lockstep::realtime
