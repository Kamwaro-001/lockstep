#pragma once

#include "modules/budgeting/budget_service.hpp"
#include "modules/webhooks/webhook_service.hpp"
#include "realtime/sse_hub.hpp"

#include <drogon/drogon.h>
#include <memory>
#include <string>

namespace lockstep::workers {

    struct OutboxEventMessage {
        std::string id;
        std::string aggregate_type;
        std::string aggregate_id;
        std::string event_type;
        std::string payload_json;
    };

    class EventConsumers {
    public:
        EventConsumers(
            std::shared_ptr<lockstep::budgeting::BudgetService> budget_service,
            std::shared_ptr<lockstep::webhooks::WebhookService> webhook_service,
            std::shared_ptr<lockstep::realtime::SseHub> sse_hub);

        [[nodiscard]] drogon::Task<void> handle_event(const OutboxEventMessage &event);

    private:
        std::shared_ptr<lockstep::budgeting::BudgetService> budgets_;
        std::shared_ptr<lockstep::webhooks::WebhookService> webhooks_;
        std::shared_ptr<lockstep::realtime::SseHub> sse_;
    };

} // namespace lockstep::workers
