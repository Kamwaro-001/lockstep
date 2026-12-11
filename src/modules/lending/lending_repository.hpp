//
// Created by job on 12/11/26.
//

#ifndef WALLET_ENGINE_LENDING_REPOSITORY_HPP
#define WALLET_ENGINE_LENDING_REPOSITORY_HPP

#endif //WALLET_ENGINE_LENDING_REPOSITORY_HPP
#pragma once

#include <drogon/orm/DbClient.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::lending {
    enum class IouDirection {
        LENT,
        BORROWED
    };

    enum class IouStatus {
        OPEN,
        PARTIALLY_PAID,
        SETTLED,
        WRITTEN_OFF
    };

    enum class SettlementMode {
        WALLET_TRANSFER,
        EXTERNAL_CASH
    };

    struct BillSplitRecord {
        std::string id;
        std::string creator_user_id;
        std::string paid_from_account_id;
        std::string title;
        int64_t total_minor{0};
        std::string currency;
        std::string created_at;
        std::string updated_at;
    };

    struct IouRecord {
        std::string id;
        std::string owner_user_id;
        std::optional<std::string> split_id;
        std::optional<std::string> counterparty_user_id;
        std::optional<std::string> external_name;
        IouDirection direction{IouDirection::LENT};
        IouStatus status{IouStatus::OPEN};
        std::optional<std::string> title;
        std::optional<std::string> notes;
        int64_t total_minor{0};
        int64_t paid_minor{0};
        std::string currency;
        std::optional<std::string> payment_link_id;
        std::optional<std::string> due_at;
        std::optional<std::string> settled_at;
        std::optional<std::string> written_off_at;
        std::string created_at;
        std::string updated_at;
    };

    struct IouRepaymentRecord {
        std::string id;
        std::string iou_id;
        std::string recorded_by_user_id;
        int64_t amount_minor{0};
        std::string currency;
        SettlementMode settlement_mode{SettlementMode::WALLET_TRANSFER};
        std::optional<std::string> ledger_transaction_id;
        std::optional<std::string> external_reference;
        std::string created_at;
    };

    struct CreateSplitParams {
        std::string creator_user_id;
        std::string paid_from_account_id;
        std::string title;
        int64_t total_minor{0};
        std::string currency{"KES"};
    };

    struct CreateIouParams {
        std::string owner_user_id;
        std::optional<std::string> split_id;
        std::optional<std::string> counterparty_user_id;
        std::optional<std::string> external_name;
        IouDirection direction{IouDirection::LENT};
        std::optional<std::string> title;
        std::optional<std::string> notes;
        int64_t total_minor{0};
        std::string currency{"KES"};
        std::optional<std::string> payment_link_id;
        std::optional<std::string> due_at;
    };

    struct CreateRepaymentParams {
        std::string iou_id;
        std::string recorded_by_user_id;
        int64_t amount_minor{0};
        std::string currency{"KES"};
        SettlementMode settlement_mode{SettlementMode::WALLET_TRANSFER};
        std::optional<std::string> ledger_transaction_id;
        std::optional<std::string> external_reference;
    };

    // Enum string helpers
    [[nodiscard]] std::string to_string(IouDirection dir);

    [[nodiscard]] IouDirection direction_from_string(const std::string &str);

    [[nodiscard]] std::string to_string(IouStatus status);

    [[nodiscard]] IouStatus status_from_string(const std::string &str);

    [[nodiscard]] std::string to_string(SettlementMode mode);

    [[nodiscard]] SettlementMode settlement_mode_from_string(const std::string &str);

    class LendingRepository {
    public:
        explicit LendingRepository(drogon::orm::DbClientPtr db_client);

        // User / account lookup helpers for validation
        [[nodiscard]] std::optional<std::string> find_user_id_by_handle(
            const std::string &handle,
            const drogon::orm::DbClientPtr &tx = nullptr) const;

        [[nodiscard]] std::optional<std::string> find_main_account_id_by_user(
            const std::string &user_id,
            const std::string &currency,
            const drogon::orm::DbClientPtr &tx = nullptr) const;

        [[nodiscard]] bool user_owns_account(
            const std::string &user_id,
            const std::string &account_id,
            const std::string &expected_currency,
            const drogon::orm::DbClientPtr &tx = nullptr) const;

        // Bill splits
        [[nodiscard]] BillSplitRecord create_split(
            const CreateSplitParams &params,
            const drogon::orm::DbClientPtr &tx = nullptr) const;

        // IOUs
        [[nodiscard]] IouRecord create_iou(
            const CreateIouParams &params,
            const drogon::orm::DbClientPtr &tx = nullptr) const;

        [[nodiscard]] std::optional<IouRecord> find_iou_by_id(
            const std::string &iou_id,
            const drogon::orm::DbClientPtr &tx = nullptr) const;

        // Acquires row-level lock (SELECT ... FOR UPDATE) inside a transaction
        [[nodiscard]] std::optional<IouRecord> find_iou_for_update(
            const std::string &iou_id,
            const drogon::orm::DbClientPtr &tx) const;

        // Lists IOUs where user is either the owner or the registered counterparty
        [[nodiscard]] std::vector<IouRecord> list_ious_for_user(
            const std::string &user_id,
            std::optional<IouStatus> status_filter = std::nullopt,
            std::optional<IouDirection> direction_filter = std::nullopt) const;

        [[nodiscard]] IouRecord update_iou_payment_progress(
            const std::string &iou_id,
            int64_t new_paid_minor,
            IouStatus new_status,
            const drogon::orm::DbClientPtr &tx) const;

        [[nodiscard]] IouRecord mark_iou_written_off(
            const std::string &iou_id,
            const drogon::orm::DbClientPtr &tx) const;

        // Repayments
        [[nodiscard]] IouRepaymentRecord create_repayment(
            const CreateRepaymentParams &params,
            const drogon::orm::DbClientPtr &tx) const;

        [[nodiscard]] std::vector<IouRepaymentRecord> list_repayments_for_iou(
            const std::string &iou_id) const;

    private:
        [[nodiscard]] drogon::orm::DbClientPtr runner(
            const drogon::orm::DbClientPtr &tx) const;

        [[nodiscard]] static BillSplitRecord map_split_row(const drogon::orm::Row &row);

        [[nodiscard]] static IouRecord map_iou_row(const drogon::orm::Row &row);

        [[nodiscard]] static IouRepaymentRecord map_repayment_row(const drogon::orm::Row &row);

        drogon::orm::DbClientPtr db_;
    };
} // namespace lockstep::lending
