#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace lockstep::common {

class SnowflakeGenerator {
public:
    static constexpr int64_t kCustomEpochMs = 1767225600000LL;

    static constexpr uint8_t kWorkerBits = 10;
    static constexpr uint8_t kSequenceBits = 12;

    static constexpr int64_t kMaxWorkerId = (1LL << kWorkerBits) - 1;
    static constexpr int64_t kMaxSequence = (1LL << kSequenceBits) - 1;

    static constexpr uint8_t kWorkerShift = kSequenceBits;
    static constexpr uint8_t kTimestampShift = kSequenceBits + kWorkerBits;

    explicit SnowflakeGenerator(uint16_t worker_id = 1);

    [[nodiscard]] int64_t next_id();
    static SnowflakeGenerator& instance();

private:
    [[nodiscard]] static int64_t current_time_ms();
    [[nodiscard]] static int64_t wait_next_ms(int64_t last_ts);

    uint16_t worker_id_;
    std::mutex mu_;
    int64_t last_timestamp_ms_{-1};
    int64_t sequence_{0};
};

class Base62 {
public:
    static constexpr std::string_view kAlphabet =
        "k9P2mX7vLqR4nB8wJtY5zGcH3fD6sW1aQpM0eTrUyiIoAdFghjKlZxCVbNEOSu";

    [[nodiscard]] static std::string encode(uint64_t value);
    [[nodiscard]] static std::optional<uint64_t> decode(std::string_view code);
};

} // namespace lockstep::common
