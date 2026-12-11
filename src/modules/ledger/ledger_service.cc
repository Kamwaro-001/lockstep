//
// Created by job on 12/8/26.
//
#include "modules/ledger/ledger_service.hpp"
#include "common/crypto.hpp"
#include "common/money.hpp"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace lockstep::ledger {
    using namespace drogon;

    namespace {
        struct LockedAccount {
            std::string id;
            std::string user_id;
            std::string currency;
            int64_t balance_minor{0};
            bool allow_overdraft{false};
            std::string status;
        };

        constexpr const char *kSystemUserId = "00000000-0000-0000-0000-000000000000";

        std::string normalizeCode(std::string code) {
            for (char &c : code) {
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
            return code;
        }

        Task<std::string> resolveOrCreateCategoryAccount(
            const orm::DbClientPtr &tx,
            const std::string &raw_code,
            const std::string &account_type,
            const std::string &currency) {
            if (raw_code.empty() || raw_code.size() > 40 ||
                raw_code.find_first_not_of(" \t\r\n") == std::string::npos) {
                throw std::invalid_argument("INVALID_CATEGORY_CODE");
            }
            const std::string code = account_type + ":" + normalizeCode(raw_code);

            co_await tx->execSqlCoro(
                "INSERT INTO users (id, handle, email, password_hash, pin_hash, default_currency, status) "
                "VALUES ($1, 'system_treasury', 'treasury@lockstep.internal', "
                "'LOCKED_SYSTEM_ACCOUNT', 'LOCKED_SYSTEM_ACCOUNT', 'KES', 'ACTIVE') "
                "ON CONFLICT (id) DO NOTHING;",
                kSystemUserId);

            auto inserted = co_await tx->execSqlCoro(
                "INSERT INTO accounts (user_id, name, type, category_code, currency, balance_minor, allow_overdraft) "
                "VALUES ($1, $2, $3, $4, $5, 0, TRUE) "
                "ON CONFLICT (category_code, currency) WHERE category_code IS NOT NULL DO NOTHING "
                "RETURNING id;",
                kSystemUserId, code, account_type, code, currency);
            if (!inserted.empty()) {
                co_return inserted[0]["id"].as<std::string>();
            }

            auto existing = co_await tx->execSqlCoro(
                "SELECT id FROM accounts WHERE category_code = $1 AND currency = $2 LIMIT 1;",
                code, currency);
            if (existing.empty()) {
                throw std::runtime_error("CATEGORY_ACCOUNT_NOT_FOUND");
            }
            co_return existing[0]["id"].as<std::string>();
        }
    } // namespace

    Task<AccountSummary> LedgerService::createAccount(const CreateAccountInput &in) {
        if (in.name.empty() || in.name.size() > 64) {
            throw std::invalid_argument("INVALID_ACCOUNT_NAME");
        }
        if (in.type != "VAULT" && in.type != "EXTERNAL") {
            throw std::invalid_argument("INVALID_ACCOUNT_TYPE");
        }
        if (!money::isValidCurrency(in.currency)) {
            throw std::invalid_argument("INVALID_CURRENCY");
        }

        auto db = app().getDbClient("primary");
        auto res = co_await db->execSqlCoro(
            "INSERT INTO accounts (user_id, name, type, currency, balance_minor, allow_overdraft) "
            "VALUES ($1, $2, $3, $4, 0, FALSE) "
            "RETURNING id, name, type, currency, balance_minor, status;",
            in.user_id, in.name, in.type, in.currency);

        co_return AccountSummary{
            .id = res[0]["id"].as<std::string>(),
            .name = res[0]["name"].as<std::string>(),
            .type = res[0]["type"].as<std::string>(),
            .currency = res[0]["currency"].as<std::string>(),
            .balance_minor = res[0]["balance_minor"].as<int64_t>(),
            .status = res[0]["status"].as<std::string>()
        };
    }

    Task<TransferResult> LedgerService::executeTransfer(
        const TransferInput &in,
        std::shared_ptr<drogon::orm::Transaction> transaction) {
        // 1. Validate positive minor-unit amount and ISO currency before touching DB
        const auto amount = money::makePositiveAmount(in.amount_minor, in.currency);

        std::shared_ptr<drogon::orm::Transaction> tx = std::move(transaction);
        if (!tx) {
            auto db = app().getDbClient("primary");
            tx = co_await db->newTransactionCoro();
        }

        // 2. Verify Actor's Transaction PIN
        auto userRes = co_await tx->execSqlCoro(
            "SELECT pin_hash, status FROM users WHERE id = $1 LIMIT 1;",
            in.actor_user_id);

        if (userRes.empty() || userRes[0]["status"].as<std::string>() != "ACTIVE") {
            throw std::runtime_error("ACCOUNT_INACTIVE");
        }
        if (!in.skip_pin_check &&
            !crypto::verifySecret(in.pin, userRes[0]["pin_hash"].as<std::string>())) {
            throw std::runtime_error("INVALID_PIN");
        }

        const bool hasSourceAccount = in.source_account_id && !in.source_account_id->empty();
        const bool hasSourceCategory = in.source_category_code && !in.source_category_code->empty();
        if (hasSourceAccount == hasSourceCategory) {
            throw std::invalid_argument("SOURCE_REQUIRED");
        }

        std::string src_account_id;
        bool is_income_entry = false;
        if (hasSourceAccount) {
            src_account_id = *in.source_account_id;
        } else {
            src_account_id = co_await resolveOrCreateCategoryAccount(
                tx, *in.source_category_code, "INCOME", amount.currency);
            is_income_entry = true;
        }

        // 3. Resolve Destination Account ID (explicit UUID, @handle's MAIN wallet, or category)
        std::string dest_account_id;
        const bool hasDestinationAccount = in.destination_account_id && !in.destination_account_id->empty();
        const bool hasDestinationHandle = in.destination_handle && !in.destination_handle->empty();
        const bool hasDestinationCategory =
            in.destination_category_code && !in.destination_category_code->empty();
        if (static_cast<int>(hasDestinationAccount) + static_cast<int>(hasDestinationHandle) +
            static_cast<int>(hasDestinationCategory) != 1) {
            throw std::invalid_argument("DESTINATION_REQUIRED");
        }

        std::string tx_type = is_income_entry ? "INCOME" : "TRANSFER";
        if (hasDestinationAccount) {
            dest_account_id = *in.destination_account_id;
        } else if (hasDestinationHandle) {
            auto destLookup = co_await tx->execSqlCoro(
                "SELECT a.id FROM accounts a "
                "JOIN users u ON u.id = a.user_id "
                "WHERE u.handle = $1 AND a.type = 'MAIN' AND u.status = 'ACTIVE' "
                "LIMIT 1;",
                *in.destination_handle);
            if (destLookup.empty()) {
                throw std::runtime_error("RECIPIENT_NOT_FOUND");
            }
            dest_account_id = destLookup[0]["id"].as<std::string>();
        } else {
            dest_account_id = co_await resolveOrCreateCategoryAccount(
                tx, *in.destination_category_code, "EXPENSE", amount.currency);
            tx_type = "EXPENSE";
        }

        if (src_account_id == dest_account_id) {
            throw std::invalid_argument("SELF_TRANSFER_NOT_ALLOWED");
        }

        // 4. Deterministic Lock Ordering:
        // Always lock the lexicographically smaller UUID first to prevent deadlocks
        // when User A pays User B at the exact same instant User B pays User A.
        std::vector<std::string> lock_order = {src_account_id, dest_account_id};
        std::sort(lock_order.begin(), lock_order.end());

        LockedAccount first_acc, second_acc;
        auto lockAccount = [&](const std::string &acc_id) -> Task<LockedAccount> {
            auto res = co_await tx->execSqlCoro(
                "SELECT id, COALESCE(user_id::text, '') AS user_id, currency, "
                "balance_minor, allow_overdraft, status "
                "FROM accounts WHERE id = $1 FOR UPDATE;",
                acc_id);
            if (res.empty()) {
                throw std::runtime_error("ACCOUNT_NOT_FOUND");
            }
            co_return LockedAccount{
                .id = res[0]["id"].as<std::string>(),
                .user_id = res[0]["user_id"].as<std::string>(),
                .currency = res[0]["currency"].as<std::string>(),
                .balance_minor = res[0]["balance_minor"].as<int64_t>(),
                .allow_overdraft = res[0]["allow_overdraft"].as<bool>(),
                .status = res[0]["status"].as<std::string>()
            };
        };

        first_acc = co_await lockAccount(lock_order[0]);
        second_acc = co_await lockAccount(lock_order[1]);

        const LockedAccount &src = (first_acc.id == src_account_id) ? first_acc : second_acc;
        const LockedAccount &dst = (first_acc.id == dest_account_id) ? first_acc : second_acc;

        // 5. Domain & Authorization Checks
        if (is_income_entry) {
            if (dst.user_id != in.actor_user_id) {
                throw std::runtime_error("FORBIDDEN_DESTINATION_ACCOUNT");
            }
        } else if (src.user_id != in.actor_user_id) {
            throw std::runtime_error("FORBIDDEN_SOURCE_ACCOUNT");
        }
        if (src.status != "ACTIVE" || dst.status != "ACTIVE") {
            throw std::runtime_error("ACCOUNT_FROZEN_OR_CLOSED");
        }
        if (src.currency != amount.currency || dst.currency != amount.currency) {
            throw std::invalid_argument("CURRENCY_MISMATCH");
        }

        const money::Money src_before{.minor_units = src.balance_minor, .currency = src.currency};
        const money::Money dst_before{.minor_units = dst.balance_minor, .currency = dst.currency};

        const money::Money src_after = money::subtract(src_before, amount);
        const money::Money dst_after = money::add(dst_before, amount);

        if (!src.allow_overdraft && src_after.minor_units < 0) {
            throw std::runtime_error("INSUFFICIENT_FUNDS");
        }

        // 6. Create Immutable Ledger Transaction Header
        auto txRes = co_await tx->execSqlCoro(
            "INSERT INTO ledger_transactions (type, status, reference, idempotency_key, initiated_by) "
            "VALUES ($1, 'POSTED', NULLIF($2, ''), NULLIF($3, ''), $4) "
            "RETURNING id, created_at::text AS created_at;",
            tx_type, in.reference, in.idempotency_key, in.actor_user_id);

        const std::string tx_id = txRes[0]["id"].as<std::string>();
        const std::string created_at = txRes[0]["created_at"].as<std::string>();

        // 7. Insert Balanced Double-Entry Postings (DEBIT source, CREDIT destination)
        // Postgres deferred trigger trg_verify_double_entry verifies SUM(DEBIT) == SUM(CREDIT) on commit
        co_await tx->execSqlCoro(
            "INSERT INTO ledger_entries (transaction_id, account_id, direction, amount_minor, balance_after_minor) "
            "VALUES ($1, $2, 'DEBIT', $3, $4), ($1, $5, 'CREDIT', $3, $6);",
            tx_id,
            src.id, amount.minor_units, src_after.minor_units,
            dst.id, dst_after.minor_units);

        // 8. Update Materialized Account Balances
        co_await tx->execSqlCoro(
            "UPDATE accounts SET balance_minor = $1, updated_at = NOW() WHERE id = $2;",
            src_after.minor_units, src.id);

        co_await tx->execSqlCoro(
            "UPDATE accounts SET balance_minor = $1, updated_at = NOW() WHERE id = $2;",
            dst_after.minor_units, dst.id);

        // 9. Write Transactional Outbox Event atomically in the same DB transaction
        Json::Value event_payload;
        event_payload["transaction_id"] = tx_id;
        event_payload["source_account_id"] = src.id;
        event_payload["destination_account_id"] = dst.id;
        event_payload["source_user_id"] = src.user_id;
        event_payload["destination_user_id"] = dst.user_id;
        event_payload["amount_minor"] = static_cast<Json::Int64>(amount.minor_units);
        event_payload["currency"] = amount.currency;
        event_payload["reference"] = in.reference;
        event_payload["type"] = tx_type;

        Json::StreamWriterBuilder writer;
        writer["indentation"] = "";
        const std::string payload_str = Json::writeString(writer, event_payload);

        co_await tx->execSqlCoro(
            "INSERT INTO outbox_events (aggregate_type, aggregate_id, event_type, payload) "
            "VALUES ($1, $2, $3, $4::jsonb);",
            tx_type, tx_id,
            tx_type == "TRANSFER" ? "transfer.posted" :
                (tx_type == "INCOME" ? "income.posted" : "expense.posted"),
            payload_str);

        co_return TransferResult{
            .transaction_id = tx_id,
            .status = "POSTED",
            .source_account_id = src.id,
            .destination_account_id = dst.id,
            .amount_minor = amount.minor_units,
            .currency = amount.currency,
            .source_balance_after = src_after.minor_units,
            .destination_balance_after = dst_after.minor_units,
            .created_at = created_at
        };
    }

    Task<ReversalResult> LedgerService::reverseTransfer(
        const std::string &actor_user_id,
        const std::string &transaction_id,
        const std::string &reason,
        const std::string &pin) {
        auto db = app().getDbClient("primary");
        auto tx = co_await db->newTransactionCoro();

        auto userRes = co_await tx->execSqlCoro(
            "SELECT pin_hash, status FROM users WHERE id = $1 LIMIT 1;",
            actor_user_id);
        if (userRes.empty() || userRes[0]["status"].as<std::string>() != "ACTIVE") {
            throw std::runtime_error("ACCOUNT_INACTIVE");
        }
        if (!crypto::verifySecret(pin, userRes[0]["pin_hash"].as<std::string>())) {
            throw std::runtime_error("INVALID_PIN");
        }

        auto origRes = co_await tx->execSqlCoro(
            "SELECT id, type, status, initiated_by::text AS initiated_by, reversed_by_tx_id "
            "FROM ledger_transactions WHERE id = $1 FOR UPDATE;",
            transaction_id);
        if (origRes.empty()) {
            throw std::runtime_error("TRANSACTION_NOT_FOUND");
        }
        if (origRes[0]["initiated_by"].as<std::string>() != actor_user_id) {
            throw std::runtime_error("FORBIDDEN_TRANSACTION");
        }
        if (origRes[0]["type"].as<std::string>() == "REVERSAL") {
            throw std::runtime_error("TRANSACTION_NOT_REVERSIBLE");
        }
        if (origRes[0]["status"].as<std::string>() != "POSTED" ||
            !origRes[0]["reversed_by_tx_id"].isNull()) {
            throw std::runtime_error("TRANSACTION_NOT_REVERSIBLE");
        }

        auto entriesRes = co_await tx->execSqlCoro(
            "SELECT account_id::text AS account_id, direction, amount_minor "
            "FROM ledger_entries WHERE transaction_id = $1;",
            transaction_id);
        if (entriesRes.size() != 2) {
            throw std::runtime_error("UNSUPPORTED_ENTRY_COUNT");
        }

        std::string orig_debit_acc;
        std::string orig_credit_acc;
        int64_t amount_minor = 0;
        bool amountSet = false;
        for (const auto &row : entriesRes) {
            const int64_t entryAmount = row["amount_minor"].as<int64_t>();
            if (entryAmount <= 0 || (amountSet && entryAmount != amount_minor)) {
                throw std::runtime_error("UNSUPPORTED_ENTRY_COUNT");
            }
            amount_minor = entryAmount;
            amountSet = true;
            const std::string direction = row["direction"].as<std::string>();
            if (direction == "DEBIT" && orig_debit_acc.empty()) {
                orig_debit_acc = row["account_id"].as<std::string>();
            } else if (direction == "CREDIT" && orig_credit_acc.empty()) {
                orig_credit_acc = row["account_id"].as<std::string>();
            } else {
                throw std::runtime_error("UNSUPPORTED_ENTRY_COUNT");
            }
        }
        if (orig_debit_acc.empty() || orig_credit_acc.empty()) {
            throw std::runtime_error("UNSUPPORTED_ENTRY_COUNT");
        }
        if (orig_debit_acc == orig_credit_acc) {
            throw std::runtime_error("UNSUPPORTED_ENTRY_COUNT");
        }

        std::vector<std::string> lock_order = {orig_debit_acc, orig_credit_acc};
        std::sort(lock_order.begin(), lock_order.end());

        auto lockAccount = [&](const std::string &id) -> Task<LockedAccount> {
            auto res = co_await tx->execSqlCoro(
                "SELECT id, COALESCE(user_id::text, '') AS user_id, currency, "
                "balance_minor, allow_overdraft, status "
                "FROM accounts WHERE id = $1 FOR UPDATE;",
                id);
            if (res.empty()) {
                throw std::runtime_error("ACCOUNT_NOT_FOUND");
            }
            co_return LockedAccount{
                .id = res[0]["id"].as<std::string>(),
                .user_id = res[0]["user_id"].as<std::string>(),
                .currency = res[0]["currency"].as<std::string>(),
                .balance_minor = res[0]["balance_minor"].as<int64_t>(),
                .allow_overdraft = res[0]["allow_overdraft"].as<bool>(),
                .status = res[0]["status"].as<std::string>()
            };
        };

        const LockedAccount a1 = co_await lockAccount(lock_order[0]);
        const LockedAccount a2 = co_await lockAccount(lock_order[1]);
        const LockedAccount &refund_to = (a1.id == orig_debit_acc) ? a1 : a2;
        const LockedAccount &clawback_from = (a1.id == orig_credit_acc) ? a1 : a2;
        if (refund_to.status != "ACTIVE" || clawback_from.status != "ACTIVE" ||
            refund_to.currency != clawback_from.currency) {
            throw std::runtime_error("ACCOUNT_FROZEN_OR_CLOSED");
        }

        const money::Money amount{.minor_units = amount_minor, .currency = refund_to.currency};
        const money::Money clawback_after = money::subtract(
            {.minor_units = clawback_from.balance_minor, .currency = clawback_from.currency}, amount);
        const money::Money refund_after = money::add(
            {.minor_units = refund_to.balance_minor, .currency = refund_to.currency}, amount);
        if (!clawback_from.allow_overdraft && clawback_after.minor_units < 0) {
            throw std::runtime_error("INSUFFICIENT_FUNDS_FOR_REVERSAL");
        }

        auto revRes = co_await tx->execSqlCoro(
            "INSERT INTO ledger_transactions (type, status, reference, initiated_by) "
            "VALUES ('REVERSAL', 'POSTED', NULLIF($1, ''), $2) "
            "RETURNING id, created_at::text AS created_at;",
            reason, actor_user_id);
        const std::string rev_tx_id = revRes[0]["id"].as<std::string>();
        const std::string created_at = revRes[0]["created_at"].as<std::string>();

        co_await tx->execSqlCoro(
            "INSERT INTO ledger_entries (transaction_id, account_id, direction, amount_minor, balance_after_minor) "
            "VALUES ($1, $2, 'DEBIT', $3, $4), ($1, $5, 'CREDIT', $3, $6);",
            rev_tx_id, clawback_from.id, amount_minor, clawback_after.minor_units,
            refund_to.id, refund_after.minor_units);
        co_await tx->execSqlCoro(
            "UPDATE accounts SET balance_minor = $1, updated_at = NOW() WHERE id = $2;",
            clawback_after.minor_units, clawback_from.id);
        co_await tx->execSqlCoro(
            "UPDATE accounts SET balance_minor = $1, updated_at = NOW() WHERE id = $2;",
            refund_after.minor_units, refund_to.id);
        co_await tx->execSqlCoro(
            "UPDATE ledger_transactions "
            "SET status = 'REVERSED', reversed_by_tx_id = $1, reversal_reason = NULLIF($2, '') "
            "WHERE id = $3;",
            rev_tx_id, reason, transaction_id);

        Json::Value event_payload;
        event_payload["transaction_id"] = rev_tx_id;
        event_payload["original_transaction_id"] = transaction_id;
        event_payload["source_account_id"] = clawback_from.id;
        event_payload["destination_account_id"] = refund_to.id;
        event_payload["amount_minor"] = static_cast<Json::Int64>(amount_minor);
        event_payload["currency"] = amount.currency;
        event_payload["reason"] = reason;
        Json::StreamWriterBuilder writer;
        writer["indentation"] = "";
        co_await tx->execSqlCoro(
            "INSERT INTO outbox_events (aggregate_type, aggregate_id, event_type, payload) "
            "VALUES ('REVERSAL', $1, 'transfer.reversed', $2::jsonb);",
            rev_tx_id, Json::writeString(writer, event_payload));

        co_return ReversalResult{
            .reversal_transaction_id = rev_tx_id,
            .original_transaction_id = transaction_id,
            .original_status = "REVERSED",
            .created_at = created_at
        };
    }

    Task<std::vector<AccountSummary> > LedgerService::getUserAccounts(const std::string &user_id) {
        auto db = app().getDbClient("primary");
        auto res = co_await db->execSqlCoro(
            "SELECT id, name, type, currency, balance_minor, status "
            "FROM accounts WHERE user_id = $1 ORDER BY created_at ASC;",
            user_id);

        std::vector<AccountSummary> accounts;
        accounts.reserve(res.size());
        for (const auto &row: res) {
            accounts.push_back(AccountSummary{
                .id = row["id"].as<std::string>(),
                .name = row["name"].as<std::string>(),
                .type = row["type"].as<std::string>(),
                .currency = row["currency"].as<std::string>(),
                .balance_minor = row["balance_minor"].as<int64_t>(),
                .status = row["status"].as<std::string>()
            });
        }
        co_return accounts;
    }

    Task<std::vector<LedgerEntryView> > LedgerService::getAccountEntries(
        const std::string &user_id,
        const std::string &account_id,
        int limit,
        int offset) {
        auto db = app().getDbClient("primary");

        // Verify ownership before exposing statement entries
        auto ownerCheck = co_await db->execSqlCoro(
            "SELECT 1 FROM accounts WHERE id = $1 AND user_id = $2 LIMIT 1;",
            account_id, user_id);
        if (ownerCheck.empty()) {
            throw std::runtime_error("FORBIDDEN_ACCOUNT");
        }

        const int64_t safe_limit = std::clamp(limit, 1, 100);
        const int64_t safe_offset = std::max(0, offset);

        auto res = co_await db->execSqlCoro(
            "SELECT e.id, e.transaction_id, e.direction, e.amount_minor, "
            "e.balance_after_minor, COALESCE(t.reference, '') AS reference, "
            "e.created_at::text AS created_at "
            "FROM ledger_entries e "
            "JOIN ledger_transactions t ON t.id = e.transaction_id "
            "WHERE e.account_id = $1 "
            "ORDER BY e.created_at DESC "
            "LIMIT $2 OFFSET $3;",
            account_id, safe_limit, safe_offset);

        std::vector<LedgerEntryView> entries;
        entries.reserve(res.size());
        for (const auto &row: res) {
            entries.push_back(LedgerEntryView{
                .id = row["id"].as<std::string>(),
                .transaction_id = row["transaction_id"].as<std::string>(),
                .direction = row["direction"].as<std::string>(),
                .amount_minor = row["amount_minor"].as<int64_t>(),
                .balance_after_minor = row["balance_after_minor"].as<int64_t>(),
                .reference = row["reference"].as<std::string>(),
                .created_at = row["created_at"].as<std::string>()
            });
        }
        co_return entries;
    }
} // namespace lockstep::ledger
