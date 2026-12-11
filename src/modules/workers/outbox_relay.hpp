#pragma once

#include "modules/workers/event_consumers.hpp"

#include <drogon/drogon.h>
#include <drogon/orm/DbClient.h>
#include <memory>

namespace lockstep::workers {

    struct OutboxFlushStats {
        int claimed{0};
        int processed{0};
        int failed{0};
    };

    class OutboxRelay {
    public:
        OutboxRelay(
            drogon::orm::DbClientPtr db_client,
            std::shared_ptr<EventConsumers> consumers);

        [[nodiscard]] drogon::Task<OutboxFlushStats> flush_pending(int batch_size = 50);

    private:
        drogon::orm::DbClientPtr db_;
        std::shared_ptr<EventConsumers> consumers_;
    };

} // namespace lockstep::workers
