#include "realtime/sse_controller.hpp"
#include "common/errors.hpp"

#include <utility>

namespace lockstep::realtime {

    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    SseController::SseController(std::shared_ptr<SseHub> hub)
        : hub_(std::move(hub)) {
    }

    void SseController::stream(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        const auto user_id = req->attributes()->get<std::string>("user_id");
        if (user_id.empty()) {
            DomainException ex(ErrorCode::UNAUTHORIZED, "Missing authenticated user context");
            callback(ex.to_http_response());
            return;
        }

        auto hub = hub_;
        auto resp = drogon::HttpResponse::newAsyncStreamResponse(
            [hub, user_id](drogon::ResponseStreamPtr stream) {
                if (!stream) {
                    return;
                }
                if (!stream->send(": connected\n\n")) {
                    return;
                }
                (void)hub->subscribe(user_id, std::move(stream));
            });

        resp->setContentTypeString("text/event-stream; charset=utf-8");
        resp->addHeader("Cache-Control", "no-cache, no-transform");
        resp->addHeader("Connection", "keep-alive");
        resp->addHeader("X-Accel-Buffering", "no");

        callback(resp);
    }

} // namespace lockstep::realtime
