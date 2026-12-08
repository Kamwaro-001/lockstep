//
// Created by job on 12/8/26.
//
#include "common/money.hpp"
#include <cctype>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace lockstep::money {
    bool isValidCurrency(const std::string &currency) {
        if (currency.size() != 3) return false;
        for (unsigned char c: currency) {
            if (!std::isupper(c)) return false;
        }
        return true;
    }

    Money makePositiveAmount(int64_t minor_units, const std::string &currency) {
        if (!isValidCurrency(currency)) {
            throw std::invalid_argument("INVALID_CURRENCY");
        }
        if (minor_units <= 0) {
            throw std::invalid_argument("AMOUNT_MUST_BE_POSITIVE");
        }
        return Money{.minor_units = minor_units, .currency = currency};
    }

    Money add(const Money &a, const Money &b) {
        if (a.currency != b.currency) {
            throw std::invalid_argument("CURRENCY_MISMATCH");
        }
        // Check signed 64-bit integer overflow before adding
        if ((b.minor_units > 0 && a.minor_units > std::numeric_limits<int64_t>::max() - b.minor_units) ||
            (b.minor_units < 0 && a.minor_units < std::numeric_limits<int64_t>::min() - b.minor_units)) {
            throw std::overflow_error("MONEY_ARITHMETIC_OVERFLOW");
        }
        return Money{.minor_units = a.minor_units + b.minor_units, .currency = a.currency};
    }

    Money subtract(const Money &a, const Money &b) {
        if (a.currency != b.currency) {
            throw std::invalid_argument("CURRENCY_MISMATCH");
        }
        if ((b.minor_units < 0 && a.minor_units > std::numeric_limits<int64_t>::max() + b.minor_units) ||
            (b.minor_units > 0 && a.minor_units < std::numeric_limits<int64_t>::min() + b.minor_units)) {
            throw std::overflow_error("MONEY_ARITHMETIC_OVERFLOW");
        }
        return Money{.minor_units = a.minor_units - b.minor_units, .currency = a.currency};
    }

    std::string format(int64_t minor_units, const std::string &currency) {
        const bool negative = minor_units < 0;
        // Use uint64_t safely even if minor_units == INT64_MIN
        const uint64_t abs_units = negative
                                       ? static_cast<uint64_t>(-(minor_units + 1)) + 1ULL
                                       : static_cast<uint64_t>(minor_units);

        const uint64_t major = abs_units / 100;
        const uint64_t minor = abs_units % 100;

        std::ostringstream oss;
        oss << currency << ' ';
        if (negative) oss << '-';
        oss << major << '.' << std::setw(2) << std::setfill('0') << minor;
        return oss.str();
    }
} // namespace lockstep::money
