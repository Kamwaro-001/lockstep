#pragma once

#include <drogon/drogon.h>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::ledger {
    struct TransferInput {
        std::string actor_user_id;
        std::string source_account_id;
        // Provide EITHER destination_account_id (for internal vault moves or explicit account ID)
        // OR destination_handle (for P2P transfers to @handle's MAIN wallet)
        std::optional<std::string> destination_account_id;
        std::optional<std::string> destination_handle;
        int64_t amount_minor{0};
        std::string currency{"KES"};
        std::string reference;
        std::string idempotency_key;
        std::string pin; // Required when transferring out of a user-owned account
    };

    struct TransferResult {
        std::string transaction_id;
        std::string status; // "POSTED"
        std::string source_account_id;
        std::string destination_account_id;
        int64_t amount_minor{0};
        std::string currency;
        int64_t source_balance_after{0};
        int64_t destination_balance_after{0};
        std::string created_at;
    };

    struct AccountSummary {
        std::string id;
        std::string name;
        std::string type;
        std::string currency;
        int64_t balance_minor{0};
        std::string status;
    };

    struct LedgerEntryView {
        std::string id;
        std::string transaction_id;
        std::string direction; // "DEBIT" or "CREDIT"
        int64_t amount_minor{0};
        int64_t balance_after_minor{0};
        std::string reference;
        std::string created_at;
    };

    class LedgerService {
    public:
        // Executes an atomic double-entry transfer with deterministic UUID row locking
        // and transactional outbox event emission.
        drogon::Task<TransferResult> executeTransfer(const TransferInput &in);

        // Lists all active accounts belonging to a user
        drogon::Task<std::vector<AccountSummary> > getUserAccounts(const std::string &user_id);

        // Returns cursor/offset paginated ledger entries for an account owned by user_id
        drogon::Task<std::vector<LedgerEntryView> > getAccountEntries(
            const std::string &user_id,
            const std::string &account_id,
            int limit = 20,
            int offset = 0);
    };
} // namespace lockstep::ledger
