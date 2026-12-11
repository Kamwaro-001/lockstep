#pragma once

#include <drogon/HttpResponse.h>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace lockstep::realtime {

    class SseHub {
    public:
        SseHub() = default;

        [[nodiscard]] uint64_t subscribe(
            const std::string &user_id,
            drogon::ResponseStreamPtr stream);

        void unsubscribe(const std::string &user_id, uint64_t connection_id);

        void publish(
            const std::string &user_id,
            const std::string &event_name,
            const std::string &json_payload);

        void broadcast_heartbeat();

        [[nodiscard]] size_t active_connection_count() const;

    private:
        struct ClientConnection {
            uint64_t id{0};
            drogon::ResponseStreamPtr stream;
        };

        [[nodiscard]] static std::string format_sse_frame(
            const std::string &event_name,
            const std::string &json_payload);

        mutable std::mutex mutex_;
        uint64_t next_id_{1};
        std::unordered_map<std::string, std::vector<ClientConnection>> connections_;
    };

} // namespace lockstep::realtime
