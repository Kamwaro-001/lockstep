//
// Created by job on 12/11/26.
//

#ifndef WALLET_ENGINE_LENDING_SERVICE_HPP
#define WALLET_ENGINE_LENDING_SERVICE_HPP

#endif //WALLET_ENGINE_LENDING_SERVICE_HPP
#pragma once

#include "modules/ledger/ledger_service.hpp"
#include "modules/lending/lending_repository.hpp"
#include "modules/shortener/link_service.hpp"

#include <drogon/drogon.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lockstep::lending {

    struct CreateIouRequest {
        std::string actor_user_id;
        IouDirection direction{IouDirection::LENT};
        std::optional<std::string> counterparty_handle;
        std::optional<std::string> external_name;
        int64_t amount_minor{0};
        std::string currency{"KES"};
        std::optional<std::string> title;
        std::optional<std::string> notes;
        std::optional<std::string> due_at;
        bool generate_payment_link{false};
        // Optional destination account when generating a payment link (defaults to actor's MAIN wallet)
        std::optional<std::string> destination_account_id;
    };

    struct IouView {
        IouRecord iou;
        int64_t remaining_minor{0};
        std::optional<lockstep::shortener::CreateLinkResponse> payment_link;
    };

    struct RepayIouRequest {
        std::string actor_user_id;
        std::string iou_id;
        int64_t amount_minor{0};
        SettlementMode settlement_mode{SettlementMode::WALLET_TRANSFER};
        // Required for WALLET_TRANSFER: account from which funds leave the payer
        std::optional<std::string> source_account_id;
        // Optional destination account for the receiver (defaults to receiver's MAIN wallet)
        std::optional<std::string> destination_account_id;
        std::string pin;
        std::string idempotency_key;
        std::optional<std::string> external_reference;
    };

    struct RepayIouResponse {
        std::string iou_id;
        int64_t total_minor{0};
        int64_t paid_minor{0};
        int64_t remaining_minor{0};
        std::string currency;
        IouStatus status{IouStatus::OPEN};
        IouRepaymentRecord repayment;
    };

    struct SplitParticipantInput {
        std::optional<std::string> handle;
        std::optional<std::string> external_name;
        int64_t share_minor{0};
    };

    struct CreateSplitRequest {
        std::string creator_user_id;
        std::string title;
        int64_t total_minor{0};
        std::string currency{"KES"};
        std::string paid_from_account_id;
        std::optional<std::string> due_at;
        bool generate_payment_links{true};
        std::vector<SplitParticipantInput> participants;
    };

    struct CreateSplitResponse {
        BillSplitRecord split;
        std::vector<IouView> generated_ious;
    };

    class LendingService {
    public:
        LendingService(
            drogon::orm::DbClientPtr db_client,
            std::shared_ptr<LendingRepository> repo,
            std::shared_ptr<lockstep::ledger::LedgerService> ledger_service,
            std::shared_ptr<lockstep::shortener::LinkService> link_service);

        // POST /v1/ious
        [[nodiscard]] IouView create_iou(const CreateIouRequest &req);

        // GET /v1/ious
        [[nodiscard]] std::vector<IouView> list_ious(
            const std::string &actor_user_id,
            std::optional<IouStatus> status_filter = std::nullopt,
            std::optional<IouDirection> direction_filter = std::nullopt);

        // GET /v1/ious/:id
        [[nodiscard]] IouView get_iou(
            const std::string &actor_user_id,
            const std::string &iou_id);

        // POST /v1/ious/:id/repay
        [[nodiscard]] drogon::Task<RepayIouResponse> repay_iou(const RepayIouRequest &req);

        // POST /v1/ious/:id/write-off
        [[nodiscard]] IouView write_off_iou(
            const std::string &actor_user_id,
            const std::string &iou_id);

        // POST /v1/splits
        [[nodiscard]] CreateSplitResponse create_split(const CreateSplitRequest &req);

    private:
        [[nodiscard]] std::optional<lockstep::shortener::CreateLinkResponse> try_mint_iou_link(
            const std::string &lender_user_id,
            const std::string &destination_account_id,
            const std::string &title,
            int64_t amount_minor,
            const std::optional<std::string> &due_at);

        drogon::orm::DbClientPtr db_;
        std::shared_ptr<LendingRepository> repo_;
        std::shared_ptr<lockstep::ledger::LedgerService> ledger_;
        std::shared_ptr<lockstep::shortener::LinkService> links_;
    };

} // namespace lockstep::lending