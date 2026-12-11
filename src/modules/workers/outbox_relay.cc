#include "modules/workers/outbox_relay.hpp"

#include <algorithm>
#include <exception>
#include <utility>

namespace lockstep::workers {

    OutboxRelay::OutboxRelay(
        drogon::orm::DbClientPtr db_client,
        std::shared_ptr<EventConsumers> consumers)
        : db_(std::move(db_client)),
          consumers_(std::move(consumers)) {
    }

    drogon::Task<OutboxFlushStats> OutboxRelay::flush_pending(int batch_size) {
        OutboxFlushStats stats;
        auto res = db_->execSqlSync(
            "WITH batch AS ("
            "  SELECT id FROM outbox_events "
            "  WHERE processed_at IS NULL AND next_attempt_at <= NOW() "
            "  ORDER BY created_at ASC "
            "  LIMIT $1 "
            "  FOR UPDATE SKIP LOCKED"
            ") "
            "UPDATE outbox_events o "
            "SET claimed_at = NOW(), attempts = o.attempts + 1, "
            "    next_attempt_at = NOW() + INTERVAL '60 seconds' "
            "FROM batch "
            "WHERE o.id = batch.id "
            "RETURNING o.id::text, o.aggregate_type, o.aggregate_id::text, "
            "o.event_type, o.payload::text, o.attempts",
            static_cast<int64_t>(batch_size));
        stats.claimed = static_cast<int>(res.size());

        for (const auto &row : res) {
            OutboxEventMessage msg;
            msg.id = row["id"].as<std::string>();
            msg.aggregate_type = row["aggregate_type"].as<std::string>();
            msg.aggregate_id = row["aggregate_id"].as<std::string>();
            msg.event_type = row["event_type"].as<std::string>();
            msg.payload_json = row["payload"].as<std::string>();
            const int attempts = row["attempts"].as<int>();

            try {
                co_await consumers_->handle_event(msg);
                db_->execSqlSync(
                    "UPDATE outbox_events SET processed_at = NOW(), last_error = NULL "
                    "WHERE id = $1::uuid",
                    msg.id);
                ++stats.processed;
            } catch (const std::exception &ex) {
                const int shift = std::min(attempts, 9);
                const int64_t backoff_sec = std::min<int64_t>(3600, 10LL * (1LL << shift));
                db_->execSqlSync(
                    "UPDATE outbox_events "
                    "SET last_error = $2, next_attempt_at = NOW() + ($3 * INTERVAL '1 second') "
                    "WHERE id = $1::uuid",
                    msg.id,
                    std::string(ex.what()).substr(0, 500),
                    backoff_sec);
                ++stats.failed;
            }
        }
        co_return stats;
    }

} // namespace lockstep::workers
