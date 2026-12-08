#pragma once

#include <cstdint>
#include <string>

namespace lockstep::money {
    // Validated representation of a monetary amount in minor units (e.g., cents)
    struct Money {
        int64_t minor_units{0};
        std::string currency{"KES"};

        bool operator==(const Money &other) const = default;
    };

    // Validates that currency is a 3-letter uppercase ISO code (e.g., "KES", "USD")
    bool isValidCurrency(const std::string &currency);

    // Validates currency and ensures minor_units > 0 for transfer amounts
    Money makePositiveAmount(int64_t minor_units, const std::string &currency);

    // Overflow-safe addition and subtraction (throws std::overflow_error or std::invalid_argument)
    Money add(const Money &a, const Money &b);

    Money subtract(const Money &a, const Money &b);

    // Formats minor units to human-readable string (e.g., 10550, "KES" -> "KES 105.50")
    std::string format(int64_t minor_units, const std::string &currency);
} // namespace lockstep::money
