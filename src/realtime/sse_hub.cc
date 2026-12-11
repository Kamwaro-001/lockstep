#include "realtime/sse_hub.hpp"

#include <algorithm>
#include <sstream>
#include <utility>

namespace lockstep::realtime {

    uint64_t SseHub::subscribe(
        const std::string &user_id,
        drogon::ResponseStreamPtr stream) {
        if (!stream) {
            return 0;
        }

        std::lock_guard<std::mutex> lock(mutex_);
        const uint64_t conn_id = next_id_++;
        connections_[user_id].push_back(ClientConnection{
            .id = conn_id,
            .stream = std::move(stream)
        });
        return conn_id;
    }

    void SseHub::unsubscribe(const std::string &user_id, uint64_t connection_id) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = connections_.find(user_id);
        if (it == connections_.end()) {
            return;
        }

        auto &vec = it->second;
        vec.erase(
            std::remove_if(vec.begin(), vec.end(), [connection_id](const ClientConnection &c) {
                return c.id == connection_id;
            }),
            vec.end());

        if (vec.empty()) {
            connections_.erase(it);
        }
    }

    std::string SseHub::format_sse_frame(
        const std::string &event_name,
        const std::string &json_payload) {
        std::ostringstream oss;
        oss << "event: " << event_name << "\n";

        std::istringstream lines(json_payload);
        std::string line;
        bool wrote_any = false;
        while (std::getline(lines, line)) {
            oss << "data: " << line << "\n";
            wrote_any = true;
        }
        if (!wrote_any) {
            oss << "data: {}\n";
        }
        oss << "\n";
        return oss.str();
    }

    void SseHub::publish(
        const std::string &user_id,
        const std::string &event_name,
        const std::string &json_payload) {
        const std::string frame = format_sse_frame(event_name, json_payload);

        std::lock_guard<std::mutex> lock(mutex_);
        auto it = connections_.find(user_id);
        if (it == connections_.end()) {
            return;
        }

        auto &vec = it->second;
        vec.erase(
            std::remove_if(vec.begin(), vec.end(), [&frame](const ClientConnection &c) {
                if (!c.stream) {
                    return true;
                }
                return !c.stream->send(frame);
            }),
            vec.end());

        if (vec.empty()) {
            connections_.erase(it);
        }
    }

    void SseHub::broadcast_heartbeat() {
        static const std::string kPing = ": ping\n\n";

        std::lock_guard<std::mutex> lock(mutex_);
        for (auto it = connections_.begin(); it != connections_.end();) {
            auto &vec = it->second;
            vec.erase(
                std::remove_if(vec.begin(), vec.end(), [](const ClientConnection &c) {
                    return !c.stream || !c.stream->send(kPing);
                }),
                vec.end());

            if (vec.empty()) {
                it = connections_.erase(it);
            } else {
                ++it;
            }
        }
    }

    size_t SseHub::active_connection_count() const {
        std::lock_guard<std::mutex> lock(mutex_);
        size_t total = 0;
        for (const auto &[_, vec] : connections_) {
            total += vec.size();
        }
        return total;
    }

} // namespace lockstep::realtime
