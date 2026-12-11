#include "modules/workers/event_consumers.hpp"

#include <json/json.h>
#include <sstream>
#include <unordered_set>
#include <utility>
#include <vector>

namespace lockstep::workers {

    namespace {
        Json::Value parse_json_or_empty(const std::string &raw) {
            Json::CharReaderBuilder builder;
            Json::Value root(Json::objectValue);
            std::string errs;
            std::istringstream iss(raw);
            if (!Json::parseFromStream(builder, iss, &root, &errs)) {
                return Json::Value(Json::objectValue);
            }
            return root;
        }

        std::string stringify_compact(const Json::Value &val) {
            Json::StreamWriterBuilder builder;
            builder["indentation"] = "";
            return Json::writeString(builder, val);
        }

        std::vector<std::string> extract_involved_user_ids(const Json::Value &payload) {
            std::vector<std::string> users;
            std::unordered_set<std::string> seen;
            const auto add_if_str = [&](const char *key) {
                if (payload.isMember(key) && payload[key].isString()) {
                    std::string uid = payload[key].asString();
                    if (!uid.empty() && seen.insert(uid).second) {
                        users.push_back(std::move(uid));
                    }
                }
            };
            add_if_str("actor_user_id");
            add_if_str("user_id");
            add_if_str("initiated_by");
            add_if_str("source_user_id");
            add_if_str("destination_user_id");
            add_if_str("recipient_user_id");
            return users;
        }
    } // namespace

    EventConsumers::EventConsumers(
        std::shared_ptr<lockstep::budgeting::BudgetService> budget_service,
        std::shared_ptr<lockstep::webhooks::WebhookService> webhook_service,
        std::shared_ptr<lockstep::realtime::SseHub> sse_hub)
        : budgets_(std::move(budget_service)),
          webhooks_(std::move(webhook_service)),
          sse_(std::move(sse_hub)) {
    }

    drogon::Task<void> EventConsumers::handle_event(const OutboxEventMessage &event) {
        const Json::Value payload = parse_json_or_empty(event.payload_json);
        const auto user_ids = extract_involved_user_ids(payload);
        std::string tx_id;
        if (payload.isMember("transaction_id") && payload["transaction_id"].isString()) {
            tx_id = payload["transaction_id"].asString();
        } else if (event.aggregate_type == "ledger_transaction" || event.aggregate_type == "transaction") {
            tx_id = event.aggregate_id;
        }

        if (sse_) {
            for (const auto &uid : user_ids) {
                sse_->publish(uid, event.event_type, event.payload_json);
                if (event.event_type == "transfer.settled" ||
                    event.event_type == "transfer.posted" ||
                    event.event_type == "income.posted" ||
                    event.event_type == "expense.posted" ||
                    event.event_type == "transfer.reversed") {
                    sse_->publish(uid, "balance.updated", event.payload_json);
                }
            }
        }

        if (budgets_ && !tx_id.empty() &&
            (event.event_type == "transfer.settled" || event.event_type == "expense.posted")) {
            for (const auto &uid : user_ids) {
                const auto triggered = budgets_->evaluate_thresholds_for_transaction(uid, tx_id);
                for (const auto &alert : triggered) {
                    Json::Value alert_json(Json::objectValue);
                    alert_json["budget_id"] = alert.budget_id;
                    alert_json["period_month"] = alert.period_month;
                    alert_json["threshold_percent"] = alert.threshold_percent;
                    alert_json["spent_minor"] = static_cast<Json::Int64>(alert.spent_minor);
                    alert_json["limit_minor"] = static_cast<Json::Int64>(alert.limit_minor);
                    alert_json["currency"] = alert.currency;
                    alert_json["transaction_id"] = alert.transaction_id;
                    alert_json["category_code"] = alert.category_code
                        ? Json::Value(*alert.category_code) : Json::nullValue;
                    alert_json["tag_id"] = alert.tag_id ? Json::Value(*alert.tag_id) : Json::nullValue;

                    const std::string alert_str = stringify_compact(alert_json);
                    if (sse_) {
                        sse_->publish(uid, "budget.exceeded", alert_str);
                    }
                    if (webhooks_) {
                        (void)co_await webhooks_->dispatch_event(uid, "budget.exceeded", alert_str, event.id);
                    }
                }
            }
        }

        if (webhooks_) {
            for (const auto &uid : user_ids) {
                (void)co_await webhooks_->dispatch_event(
                    uid, event.event_type, event.payload_json, event.id);
            }
        }
        co_return;
    }

} // namespace lockstep::workers
