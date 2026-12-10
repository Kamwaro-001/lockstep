#include "common/snowflake.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <stdexcept>
#include <thread>

namespace lockstep::common {

namespace {

consteval bool validate_alphabet(std::string_view alphabet) {
    if (alphabet.size() != 62) {
        return false;
    }

    std::array<bool, 256> seen{};
    for (char c : alphabet) {
        const auto index = static_cast<unsigned char>(c);
        if (seen[index]) {
            return false;
        }
        seen[index] = true;
    }
    return true;
}

static_assert(validate_alphabet(Base62::kAlphabet),
              "Base62 alphabet must contain exactly 62 unique characters");

constexpr std::array<int8_t, 256> build_decode_table() {
    std::array<int8_t, 256> table{};
    table.fill(-1);
    for (size_t i = 0; i < Base62::kAlphabet.size(); ++i) {
        table[static_cast<unsigned char>(Base62::kAlphabet[i])] =
            static_cast<int8_t>(i);
    }
    return table;
}

constexpr auto kDecodeTable = build_decode_table();

uint16_t resolve_worker_id_from_env() {
    if (const char* env = std::getenv("WORKER_ID"); env != nullptr && *env != '\0') {
        int value = 0;
        const char* end = env;
        while (*end != '\0') {
            ++end;
        }
        const auto [parsed_end, error] = std::from_chars(env, end, value);
        if (error == std::errc{} && parsed_end == end &&
            value >= 0 && value <= SnowflakeGenerator::kMaxWorkerId) {
            return static_cast<uint16_t>(value);
        }
    }

    const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
    return static_cast<uint16_t>(seed & SnowflakeGenerator::kMaxWorkerId);
}

} // namespace

SnowflakeGenerator::SnowflakeGenerator(uint16_t worker_id) : worker_id_(worker_id) {
    if (worker_id_ > kMaxWorkerId) {
        throw std::invalid_argument("Snowflake worker_id must be between 0 and 1023");
    }
}

SnowflakeGenerator& SnowflakeGenerator::instance() {
    static SnowflakeGenerator generator(resolve_worker_id_from_env());
    return generator;
}

int64_t SnowflakeGenerator::current_time_ms() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

int64_t SnowflakeGenerator::wait_next_ms(int64_t last_ts) {
    int64_t timestamp = current_time_ms();
    while (timestamp <= last_ts) {
        std::this_thread::yield();
        timestamp = current_time_ms();
    }
    return timestamp;
}

int64_t SnowflakeGenerator::next_id() {
    std::lock_guard<std::mutex> lock(mu_);

    int64_t now = current_time_ms();
    if (now < kCustomEpochMs) {
        throw std::runtime_error("System clock is before Lockstep Snowflake epoch");
    }

    if (now < last_timestamp_ms_) {
        const int64_t drift = last_timestamp_ms_ - now;
        if (drift <= 50) {
            now = wait_next_ms(last_timestamp_ms_);
        } else {
            throw std::runtime_error("System clock moved backwards by more than 50ms");
        }
    }

    if (now == last_timestamp_ms_) {
        sequence_ = (sequence_ + 1) & kMaxSequence;
        if (sequence_ == 0) {
            now = wait_next_ms(last_timestamp_ms_);
        }
    } else {
        sequence_ = 0;
    }

    const int64_t elapsed = now - kCustomEpochMs;
    constexpr int64_t max_elapsed = INT64_MAX >> kTimestampShift;
    if (elapsed > max_elapsed) {
        throw std::runtime_error("System clock exceeds Lockstep Snowflake timestamp range");
    }
    last_timestamp_ms_ = now;

    return (elapsed << kTimestampShift) |
           (static_cast<int64_t>(worker_id_) << kWorkerShift) |
           sequence_;
}

std::string Base62::encode(uint64_t value) {
    if (value == 0) {
        return std::string(1, kAlphabet[0]);
    }

    std::string result;
    result.reserve(11);
    while (value > 0) {
        result.push_back(kAlphabet[value % 62]);
        value /= 62;
    }
    std::reverse(result.begin(), result.end());
    return result;
}

std::optional<uint64_t> Base62::decode(std::string_view code) {
    if (code.empty() || code.size() > 11) {
        return std::nullopt;
    }

    uint64_t result = 0;
    for (char c : code) {
        const int8_t digit = kDecodeTable[static_cast<unsigned char>(c)];
        if (digit < 0) {
            return std::nullopt;
        }
        const auto unsigned_digit = static_cast<uint64_t>(digit);
        if (result > (UINT64_MAX - unsigned_digit) / 62ULL) {
            return std::nullopt;
        }
        result = result * 62ULL + unsigned_digit;
    }
    return result;
}

} // namespace lockstep::common
