#pragma once

#include <drogon/drogon.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::ledger {
    struct CreateAccountInput {
        std::string user_id;
        std::string name;
        std::string type;
        std::string currency{"KES"};
    };

    struct TransferInput {
        std::string actor_user_id;
        // Provide either a user account or an INCOME category as the source.
        std::optional<std::string> source_account_id;
        std::optional<std::string> source_category_code;
        // Provide a user account, @handle's MAIN wallet, or an EXPENSE category as destination.
        std::optional<std::string> destination_account_id;
        std::optional<std::string> destination_handle;
        std::optional<std::string> destination_category_code;
        int64_t amount_minor{0};
        std::string currency{"KES"};
        std::string reference;
        std::string idempotency_key;
        std::string pin; // Required when transferring out of a user-owned account
        bool skip_pin_check{false}; // Set only by trusted internal scheduled-transfer workers
    };

    struct ReversalResult {
        std::string reversal_transaction_id;
        std::string original_transaction_id;
        std::string original_status;
        std::string created_at;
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
        drogon::Task<AccountSummary> createAccount(const CreateAccountInput &in);

        // Executes a double-entry transfer with deterministic UUID row locking and
        // transactional outbox emission. Uses the supplied transaction when provided.
        drogon::Task<TransferResult> executeTransfer(
            const TransferInput &in,
            std::shared_ptr<drogon::orm::Transaction> transaction = nullptr);

        drogon::Task<ReversalResult> reverseTransfer(
            const std::string &actor_user_id,
            const std::string &transaction_id,
            const std::string &reason,
            const std::string &pin);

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
