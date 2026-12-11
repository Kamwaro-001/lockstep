//
// Created by job on 12/11/26.
//
#include "modules/lending/lending_service.hpp"
#include "common/errors.hpp"
#include "common/money.hpp"

#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <unordered_set>
#include <utility>

namespace lockstep::lending {
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    namespace {
        // Converts ISO-8601 UTC timestamp (e.g. "2026-12-20T18:00:00Z") into seconds from now.
        // Falls back to 7 days if unparseable or unset.
        int64_t compute_link_ttl_seconds(const std::optional<std::string> &due_at) {
            constexpr int64_t kDefaultTtl = 7 * 86400; // 7 days
            constexpr int64_t kMinTtl = 300; // 5 minutes

            if (!due_at || due_at->empty()) {
                return kDefaultTtl;
            }

            std::tm tm{};
            std::istringstream ss(*due_at);
            ss >> std::get_time(&tm, "%Y-%m-%dT%H:%M:%S");
            if (ss.fail()) {
                return kDefaultTtl;
            }

#if defined(_WIN32)
            std::time_t target = _mkgmtime(&tm);
#else
            std::time_t target = timegm(&tm);
#endif
            auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
            int64_t diff = static_cast<int64_t>(target - now);
            return diff > kMinTtl ? diff : kDefaultTtl;
        }
    } // namespace

    LendingService::LendingService(
        drogon::orm::DbClientPtr db_client,
        std::shared_ptr<LendingRepository> repo,
        std::shared_ptr<lockstep::ledger::LedgerService> ledger_service,
        std::shared_ptr<lockstep::shortener::LinkService> link_service)
        : db_(std::move(db_client)),
          repo_(std::move(repo)),
          ledger_(std::move(ledger_service)),
          links_(std::move(link_service)) {
    }

    std::optional<lockstep::shortener::CreateLinkResponse> LendingService::try_mint_iou_link(
        const std::string &lender_user_id,
        const std::string &destination_account_id,
        const std::string &title,
        int64_t amount_minor,
        const std::optional<std::string> &due_at) {
        if (!links_) {
            return std::nullopt;
        }

        lockstep::shortener::CreateLinkRequest link_req;
        link_req.creator_user_id = lender_user_id;
        link_req.destination_account_id = destination_account_id;
        link_req.title = title;
        link_req.amount_minor = amount_minor;
        link_req.max_uses = 1; // Single-use settlement link
        link_req.expires_in_seconds = compute_link_ttl_seconds(due_at);

        return links_->create_link(link_req);
    }

    IouView LendingService::create_iou(const CreateIouRequest &req) {
        if (!lockstep::money::isValidCurrency(req.currency)) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Invalid ISO currency code");
        }
        if (req.amount_minor <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "amount_minor must be positive");
        }

        const bool has_handle = req.counterparty_handle && !req.counterparty_handle->empty();
        const bool has_ext = req.external_name && !req.external_name->empty();
        if (has_handle == has_ext) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "Provide exactly one of counterparty_handle or external_name");
        }

        std::optional<std::string> counterparty_user_id;
        if (has_handle) {
            counterparty_user_id = repo_->find_user_id_by_handle(*req.counterparty_handle);
            if (!counterparty_user_id) {
                throw DomainException(
                    ErrorCode::NOT_FOUND,
                    "Counterparty handle not found: " + *req.counterparty_handle);
            }
            if (*counterparty_user_id == req.actor_user_id) {
                throw DomainException(
                    ErrorCode::VALIDATION_ERROR,
                    "Cannot create an IOU with yourself");
            }
        }

        // Only a lender (direction == LENT) can mint an inbound payment link
        if (req.generate_payment_link && req.direction != IouDirection::LENT) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "Payment links can only be generated when direction is LENT");
        }

        std::optional<lockstep::shortener::CreateLinkResponse> minted_link;
        if (req.generate_payment_link) {
            std::string dest_account;
            if (req.destination_account_id && !req.destination_account_id->empty()) {
                if (!repo_->user_owns_account(req.actor_user_id, *req.destination_account_id, req.currency)) {
                    throw DomainException(
                        ErrorCode::FORBIDDEN,
                        "Destination account does not belong to you or currency mismatches");
                }
                dest_account = *req.destination_account_id;
            } else {
                auto main_acc = repo_->find_main_account_id_by_user(req.actor_user_id, req.currency);
                if (!main_acc) {
                    throw DomainException(
                        ErrorCode::NOT_FOUND,
                        "No active MAIN account found for currency " + req.currency);
                }
                dest_account = *main_acc;
            }

            const std::string link_title = (req.title && !req.title->empty())
                                               ? *req.title
                                               : "IOU Settlement";

            minted_link = try_mint_iou_link(
                req.actor_user_id,
                dest_account,
                link_title,
                req.amount_minor,
                req.due_at);
        }

        CreateIouParams params;
        params.owner_user_id = req.actor_user_id;
        params.counterparty_user_id = counterparty_user_id;
        params.external_name = has_ext ? req.external_name : std::nullopt;
        params.direction = req.direction;
        params.title = req.title;
        params.notes = req.notes;
        params.total_minor = req.amount_minor;
        params.currency = req.currency;
        if (minted_link) {
            params.payment_link_id = minted_link->link_id;
        }
        params.due_at = req.due_at;

        try {
            auto created = repo_->create_iou(params);
            return IouView{
                .iou = created,
                .remaining_minor = created.total_minor - created.paid_minor,
                .payment_link = minted_link
            };
        } catch (...) {
            // Best-effort compensating rollback if DB insert fails after link creation
            if (minted_link && links_) {
                try {
                    (void) links_->revoke_link(minted_link->link_id, req.actor_user_id);
                } catch (...) {
                }
            }
            throw;
        }
    }

    std::vector<IouView> LendingService::list_ious(
        const std::string &actor_user_id,
        std::optional<IouStatus> status_filter,
        std::optional<IouDirection> direction_filter) {
        auto records = repo_->list_ious_for_user(actor_user_id, status_filter, direction_filter);
        std::vector<IouView> views;
        views.reserve(records.size());
        for (auto &rec: records) {
            int64_t rem = rec.total_minor - rec.paid_minor;
            views.push_back(IouView{
                .iou = std::move(rec),
                .remaining_minor = rem,
                .payment_link = std::nullopt
            });
        }
        return views;
    }

    IouView LendingService::get_iou(
        const std::string &actor_user_id,
        const std::string &iou_id) {
        auto rec = repo_->find_iou_by_id(iou_id);
        if (!rec) {
            throw DomainException(ErrorCode::NOT_FOUND, "IOU not found");
        }

        const bool is_owner = (rec->owner_user_id == actor_user_id);
        const bool is_counterparty = (rec->counterparty_user_id && *rec->counterparty_user_id == actor_user_id);
        if (!is_owner && !is_counterparty) {
            throw DomainException(ErrorCode::FORBIDDEN, "Access denied to this IOU");
        }

        int64_t rem = rec->total_minor - rec->paid_minor;
        return IouView{
            .iou = std::move(*rec),
            .remaining_minor = rem,
            .payment_link = std::nullopt
        };
    }

    drogon::Task<RepayIouResponse> LendingService::repay_iou(const RepayIouRequest &req) {
        if (req.amount_minor <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Repayment amount_minor must be positive");
        }

        // Open an explicit DB transaction so row locking (FOR UPDATE), LedgerService double-entry,
        // IOU state update, and repayment audit row all commit or roll back atomically.
        auto tx = db_->newTransaction();

        try {
            auto iou_opt = repo_->find_iou_for_update(req.iou_id, tx);
            if (!iou_opt) {
                throw DomainException(ErrorCode::NOT_FOUND, "IOU not found");
            }
            const auto &iou = *iou_opt;

            const bool is_owner = (iou.owner_user_id == req.actor_user_id);
            const bool is_counterparty = (iou.counterparty_user_id && *iou.counterparty_user_id == req.actor_user_id);
            if (!is_owner && !is_counterparty) {
                throw DomainException(ErrorCode::FORBIDDEN, "You are not a party to this IOU");
            }

            if (iou.status == IouStatus::SETTLED) {
                throw DomainException(ErrorCode::CONFLICT, "IOU is already settled");
            }
            if (iou.status == IouStatus::WRITTEN_OFF) {
                throw DomainException(ErrorCode::CONFLICT, "Cannot repay a written-off IOU");
            }

            const int64_t remaining = iou.total_minor - iou.paid_minor;
            if (req.amount_minor > remaining) {
                throw DomainException(
                    ErrorCode::VALIDATION_ERROR,
                    "Repayment exceeds remaining balance (" + std::to_string(remaining) + ")");
            }

            // Determine who is the lender (receiver) and who is the borrower (payer)
            std::string lender_user_id;
            std::optional<std::string> borrower_user_id;
            if (iou.direction == IouDirection::LENT) {
                lender_user_id = iou.owner_user_id;
                borrower_user_id = iou.counterparty_user_id;
            } else {
                // Owner borrowed from counterparty
                borrower_user_id = iou.owner_user_id;
                lender_user_id = iou.counterparty_user_id.value_or("");
            }

            std::optional<std::string> ledger_tx_id;

            if (req.settlement_mode == SettlementMode::WALLET_TRANSFER) {
                if (!borrower_user_id || lender_user_id.empty()) {
                    throw DomainException(
                        ErrorCode::VALIDATION_ERROR,
                        "WALLET_TRANSFER requires both parties to be registered users; use EXTERNAL_CASH instead");
                }
                if (req.actor_user_id != *borrower_user_id) {
                    throw DomainException(
                        ErrorCode::FORBIDDEN,
                        "Only the borrower can initiate a WALLET_TRANSFER repayment");
                }
                if (!req.source_account_id || req.source_account_id->empty()) {
                    throw DomainException(
                        ErrorCode::VALIDATION_ERROR,
                        "source_account_id is required for WALLET_TRANSFER");
                }
                if (req.pin.empty()) {
                    throw DomainException(
                        ErrorCode::VALIDATION_ERROR,
                        "Transaction PIN is required for WALLET_TRANSFER");
                }

                // Resolve lender's destination account (explicit or MAIN wallet)
                std::string dest_account_id;
                if (req.destination_account_id && !req.destination_account_id->empty()) {
                    if (!repo_->user_owns_account(lender_user_id, *req.destination_account_id, iou.currency, tx)) {
                        throw DomainException(
                            ErrorCode::VALIDATION_ERROR,
                            "Invalid destination_account_id for lender");
                    }
                    dest_account_id = *req.destination_account_id;
                } else {
                    auto main_acc = repo_->find_main_account_id_by_user(lender_user_id, iou.currency, tx);
                    if (!main_acc) {
                        throw DomainException(
                            ErrorCode::NOT_FOUND,
                            "Lender has no active MAIN account for " + iou.currency);
                    }
                    dest_account_id = *main_acc;
                }

                // Delegate money movement strictly to LedgerService inside the SAME transaction
                lockstep::ledger::TransferInput transfer_in;
                transfer_in.actor_user_id = req.actor_user_id;
                transfer_in.source_account_id = *req.source_account_id;
                transfer_in.destination_account_id = dest_account_id;
                transfer_in.amount_minor = req.amount_minor;
                transfer_in.currency = iou.currency;
                transfer_in.reference = "IOU repayment (" + iou.id + ")";
                transfer_in.idempotency_key = req.idempotency_key.empty()
                                                  ? ("iou-repay-" + iou.id + "-" + std::to_string(
                                                         iou.paid_minor + req.amount_minor))
                                                  : req.idempotency_key;
                transfer_in.pin = req.pin;

                auto transfer_res = co_await ledger_->executeTransfer(transfer_in, tx);
                ledger_tx_id = transfer_res.transaction_id;
            } else {
                // EXTERNAL_CASH: only the IOU owner records off-platform cash settlements
                if (!is_owner) {
                    throw DomainException(
                        ErrorCode::FORBIDDEN,
                        "Only the IOU owner can record an EXTERNAL_CASH settlement");
                }
            }

            const int64_t new_paid_minor = iou.paid_minor + req.amount_minor;
            const IouStatus new_status = (new_paid_minor == iou.total_minor)
                                             ? IouStatus::SETTLED
                                             : IouStatus::PARTIALLY_PAID;

            auto updated_iou = repo_->update_iou_payment_progress(iou.id, new_paid_minor, new_status, tx);

            CreateRepaymentParams repay_params;
            repay_params.iou_id = iou.id;
            repay_params.recorded_by_user_id = req.actor_user_id;
            repay_params.amount_minor = req.amount_minor;
            repay_params.currency = iou.currency;
            repay_params.settlement_mode = req.settlement_mode;
            repay_params.ledger_transaction_id = ledger_tx_id;
            repay_params.external_reference = req.external_reference;

            auto repayment_rec = repo_->create_repayment(repay_params, tx);

            // If fully settled and an active short payment link was attached, revoke it best-effort
            if (new_status == IouStatus::SETTLED && iou.payment_link_id && links_) {
                try {
                    (void) links_->revoke_link(*iou.payment_link_id, lender_user_id);
                } catch (...) {
                    // Link may already be EXHAUSTED/EXPIRED/REVOKED; ignore safely
                }
            }

            // tx commits automatically when shared_ptr<Transaction> goes out of scope without rollback
            co_return RepayIouResponse{
                .iou_id = updated_iou.id,
                .total_minor = updated_iou.total_minor,
                .paid_minor = updated_iou.paid_minor,
                .remaining_minor = updated_iou.total_minor - updated_iou.paid_minor,
                .currency = updated_iou.currency,
                .status = updated_iou.status,
                .repayment = std::move(repayment_rec)
            };
        } catch (...) {
            tx->rollback();
            throw;
        }
    }

    IouView LendingService::write_off_iou(
        const std::string &actor_user_id,
        const std::string &iou_id) {
        auto tx = db_->newTransaction();
        try {
            auto iou_opt = repo_->find_iou_for_update(iou_id, tx);
            if (!iou_opt) {
                throw DomainException(ErrorCode::NOT_FOUND, "IOU not found");
            }
            const auto &iou = *iou_opt;

            if (iou.owner_user_id != actor_user_id) {
                throw DomainException(ErrorCode::FORBIDDEN, "Only the IOU owner can write off this IOU");
            }
            if (iou.status == IouStatus::SETTLED) {
                throw DomainException(ErrorCode::CONFLICT, "Cannot write off an already settled IOU");
            }
            if (iou.status == IouStatus::WRITTEN_OFF) {
                throw DomainException(ErrorCode::CONFLICT, "IOU is already written off");
            }

            auto updated = repo_->mark_iou_written_off(iou.id, tx);

            if (iou.payment_link_id && links_) {
                try {
                    (void) links_->revoke_link(*iou.payment_link_id, actor_user_id);
                } catch (...) {
                }
            }

            return IouView{
                .iou = updated,
                .remaining_minor = updated.total_minor - updated.paid_minor,
                .payment_link = std::nullopt
            };
        } catch (...) {
            tx->rollback();
            throw;
        }
    }

    CreateSplitResponse LendingService::create_split(const CreateSplitRequest &req) {
        if (!lockstep::money::isValidCurrency(req.currency)) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Invalid ISO currency code");
        }
        if (req.title.empty()) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "Split title is required");
        }
        if (req.total_minor <= 0) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "total_minor must be positive");
        }
        if (req.participants.empty()) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "At least one participant is required");
        }
        if (!repo_->user_owns_account(req.creator_user_id, req.paid_from_account_id, req.currency)) {
            throw DomainException(
                ErrorCode::FORBIDDEN,
                "paid_from_account_id does not belong to you or currency mismatches");
        }

        // Validate participant shares & ensure sum of shares <= total_minor
        // (Remainder is the creator's own portion of the bill)
        int64_t allocated_sum = 0;
        std::unordered_set<std::string> seen_handles;

        struct ResolvedParticipant {
            std::optional<std::string> user_id;
            std::optional<std::string> external_name;
            int64_t share_minor{0};
        };
        std::vector<ResolvedParticipant> resolved;
        resolved.reserve(req.participants.size());

        for (const auto &p: req.participants) {
            if (p.share_minor <= 0) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "Each participant share_minor must be positive");
            }

            const bool has_handle = p.handle && !p.handle->empty();
            const bool has_ext = p.external_name && !p.external_name->empty();
            if (has_handle == has_ext) {
                throw DomainException(
                    ErrorCode::VALIDATION_ERROR,
                    "Each participant must specify exactly one of handle or external_name");
            }

            allocated_sum += p.share_minor;
            if (allocated_sum > req.total_minor) {
                throw DomainException(
                    ErrorCode::VALIDATION_ERROR,
                    "Sum of participant shares cannot exceed total_minor");
            }

            if (has_handle) {
                auto uid = repo_->find_user_id_by_handle(*p.handle);
                if (!uid) {
                    throw DomainException(ErrorCode::NOT_FOUND, "Participant handle not found: " + *p.handle);
                }
                if (*uid == req.creator_user_id) {
                    throw DomainException(
                        ErrorCode::VALIDATION_ERROR,
                        "Do not include yourself as an IOU participant; your share is total_minor minus participant shares");
                }
                if (!seen_handles.insert(*uid).second) {
                    throw DomainException(
                        ErrorCode::VALIDATION_ERROR,
                        "Duplicate participant handle in split: " + *p.handle);
                }
                resolved.push_back(ResolvedParticipant{
                    .user_id = uid,
                    .external_name = std::nullopt,
                    .share_minor = p.share_minor
                });
            } else {
                resolved.push_back(ResolvedParticipant{
                    .user_id = std::nullopt,
                    .external_name = p.external_name,
                    .share_minor = p.share_minor
                });
            }
        }

        auto tx = db_->newTransaction();
        std::vector<std::string> minted_link_ids;

        try {
            CreateSplitParams split_params;
            split_params.creator_user_id = req.creator_user_id;
            split_params.paid_from_account_id = req.paid_from_account_id;
            split_params.title = req.title;
            split_params.total_minor = req.total_minor;
            split_params.currency = req.currency;

            auto split_rec = repo_->create_split(split_params, tx);

            std::vector<IouView> generated;
            generated.reserve(resolved.size());

            for (const auto &rp: resolved) {
                std::optional<lockstep::shortener::CreateLinkResponse> minted_link;
                if (req.generate_payment_links) {
                    minted_link = try_mint_iou_link(
                        req.creator_user_id,
                        req.paid_from_account_id,
                        req.title + " (Split)",
                        rp.share_minor,
                        req.due_at);
                    if (minted_link) {
                        minted_link_ids.push_back(minted_link->link_id);
                    }
                }

                CreateIouParams iou_params;
                iou_params.owner_user_id = req.creator_user_id;
                iou_params.split_id = split_rec.id;
                iou_params.counterparty_user_id = rp.user_id;
                iou_params.external_name = rp.external_name;
                iou_params.direction = IouDirection::LENT;
                iou_params.title = req.title;
                iou_params.total_minor = rp.share_minor;
                iou_params.currency = req.currency;
                if (minted_link) {
                    iou_params.payment_link_id = minted_link->link_id;
                }
                iou_params.due_at = req.due_at;

                auto iou_rec = repo_->create_iou(iou_params, tx);
                generated.push_back(IouView{
                    .iou = std::move(iou_rec),
                    .remaining_minor = rp.share_minor,
                    .payment_link = std::move(minted_link)
                });
            }

            return CreateSplitResponse{
                .split = std::move(split_rec),
                .generated_ious = std::move(generated)
            };
        } catch (...) {
            tx->rollback();
            // Compensating cleanup for any short links already committed on LinkService's DB connection
            if (links_) {
                for (const auto &link_id: minted_link_ids) {
                    try {
                        (void) links_->revoke_link(link_id, req.creator_user_id);
                    } catch (...) {
                    }
                }
            }
            throw;
        }
    }
} // namespace lockstep::lending
