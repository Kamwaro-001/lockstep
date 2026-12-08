//
// Created by job on 12/8/26.
//
#include "modules/ledger/ledger_service.hpp"
#include "common/crypto.hpp"
#include "common/money.hpp"
#include <algorithm>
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
    } // namespace

    Task<TransferResult> LedgerService::executeTransfer(const TransferInput &in) {
        // 1. Validate positive minor-unit amount and ISO currency before touching DB
        const auto amount = money::makePositiveAmount(in.amount_minor, in.currency);

        if (in.source_account_id.empty()) {
            throw std::invalid_argument("SOURCE_ACCOUNT_REQUIRED");
        }

        auto db = app().getDbClient("primary");
        auto tx = co_await db->newTransactionCoro();

        // 2. Verify Actor's Transaction PIN
        auto userRes = co_await tx->execSqlCoro(
            "SELECT pin_hash, status FROM users WHERE id = $1 LIMIT 1;",
            in.actor_user_id);

        if (userRes.empty() || userRes[0]["status"].as<std::string>() != "ACTIVE") {
            throw std::runtime_error("ACCOUNT_INACTIVE");
        }
        if (!crypto::verifySecret(in.pin, userRes[0]["pin_hash"].as<std::string>())) {
            throw std::runtime_error("INVALID_PIN");
        }

        // 3. Resolve Destination Account ID (either explicit UUID or @handle's MAIN wallet)
        std::string dest_account_id;
        if (in.destination_account_id && !in.destination_account_id->empty()) {
            dest_account_id = *in.destination_account_id;
        } else if (in.destination_handle && !in.destination_handle->empty()) {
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
            throw std::invalid_argument("DESTINATION_REQUIRED");
        }

        if (in.source_account_id == dest_account_id) {
            throw std::invalid_argument("SELF_TRANSFER_NOT_ALLOWED");
        }

        // 4. Deterministic Lock Ordering:
        // Always lock the lexicographically smaller UUID first to prevent deadlocks
        // when User A pays User B at the exact same instant User B pays User A.
        std::vector<std::string> lock_order = {in.source_account_id, dest_account_id};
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

        const LockedAccount &src = (first_acc.id == in.source_account_id) ? first_acc : second_acc;
        const LockedAccount &dst = (first_acc.id == dest_account_id) ? first_acc : second_acc;

        // 5. Domain & Authorization Checks
        if (src.user_id != in.actor_user_id) {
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
            "VALUES ('TRANSFER', 'POSTED', NULLIF($1, ''), NULLIF($2, ''), $3) "
            "RETURNING id, created_at::text AS created_at;",
            in.reference, in.idempotency_key, in.actor_user_id);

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

        Json::StreamWriterBuilder writer;
        writer["indentation"] = "";
        const std::string payload_str = Json::writeString(writer, event_payload);

        co_await tx->execSqlCoro(
            "INSERT INTO outbox_events (aggregate_type, aggregate_id, event_type, payload) "
            "VALUES ('TRANSFER', $1, 'transfer.posted', $2::jsonb);",
            tx_id, payload_str);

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

        const int safe_limit = std::clamp(limit, 1, 100);
        const int safe_offset = std::max(0, offset);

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
