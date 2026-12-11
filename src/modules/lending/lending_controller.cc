//
// Created by job on 12/11/26.
//
#include "modules/lending/lending_controller.hpp"
#include "common/errors.hpp"

#include <json/json.h>
#include <stdexcept>
#include <utility>

namespace lockstep::lending {
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    namespace {
        std::string require_authenticated_user_id(const drogon::HttpRequestPtr &req) {
            auto user_id = req->attributes()->get<std::string>("user_id");
            if (user_id.empty()) {
                throw DomainException(ErrorCode::UNAUTHORIZED, "Missing authenticated user context");
            }
            return user_id;
        }

        const Json::Value &require_json_body(const drogon::HttpRequestPtr &req) {
            auto json = req->getJsonObject();
            if (!json || !json->isObject()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "Request body must be a JSON object");
            }
            return *json;
        }

        Json::Value serialize_link(const lockstep::shortener::CreateLinkResponse &link) {
            Json::Value j(Json::objectValue);
            j["link_id"] = link.link_id;
            j["code"] = link.code;
            j["short_url"] = link.short_url;
            j["status"] = lockstep::shortener::to_string(link.status);
            j["expires_at"] = link.expires_at;
            if (link.amount_minor) {
                j["amount_minor"] = static_cast<Json::Int64>(*link.amount_minor);
            } else {
                j["amount_minor"] = Json::nullValue;
            }
            j["currency"] = link.currency;
            return j;
        }

        Json::Value serialize_iou_view(const IouView &view) {
            const auto &iou = view.iou;
            Json::Value j(Json::objectValue);
            j["id"] = iou.id;
            j["owner_user_id"] = iou.owner_user_id;
            j["split_id"] = iou.split_id ? Json::Value(*iou.split_id) : Json::nullValue;
            j["counterparty_user_id"] = iou.counterparty_user_id
                                            ? Json::Value(*iou.counterparty_user_id)
                                            : Json::nullValue;
            j["external_name"] = iou.external_name ? Json::Value(*iou.external_name) : Json::nullValue;
            j["direction"] = to_string(iou.direction);
            j["status"] = to_string(iou.status);
            j["title"] = iou.title ? Json::Value(*iou.title) : Json::nullValue;
            j["notes"] = iou.notes ? Json::Value(*iou.notes) : Json::nullValue;
            j["total_minor"] = static_cast<Json::Int64>(iou.total_minor);
            j["paid_minor"] = static_cast<Json::Int64>(iou.paid_minor);
            j["remaining_minor"] = static_cast<Json::Int64>(view.remaining_minor);
            j["currency"] = iou.currency;
            j["payment_link_id"] = iou.payment_link_id
                                       ? Json::Value(*iou.payment_link_id)
                                       : Json::nullValue;
            j["payment_link"] = view.payment_link
                                    ? serialize_link(*view.payment_link)
                                    : Json::nullValue;
            j["due_at"] = iou.due_at ? Json::Value(*iou.due_at) : Json::nullValue;
            j["settled_at"] = iou.settled_at ? Json::Value(*iou.settled_at) : Json::nullValue;
            j["written_off_at"] = iou.written_off_at ? Json::Value(*iou.written_off_at) : Json::nullValue;
            j["created_at"] = iou.created_at;
            j["updated_at"] = iou.updated_at;
            return j;
        }

        Json::Value serialize_repayment(const IouRepaymentRecord &rep) {
            Json::Value j(Json::objectValue);
            j["id"] = rep.id;
            j["iou_id"] = rep.iou_id;
            j["recorded_by_user_id"] = rep.recorded_by_user_id;
            j["amount_minor"] = static_cast<Json::Int64>(rep.amount_minor);
            j["currency"] = rep.currency;
            j["settlement_mode"] = to_string(rep.settlement_mode);
            j["ledger_transaction_id"] = rep.ledger_transaction_id
                                             ? Json::Value(*rep.ledger_transaction_id)
                                             : Json::nullValue;
            j["external_reference"] = rep.external_reference
                                          ? Json::Value(*rep.external_reference)
                                          : Json::nullValue;
            j["created_at"] = rep.created_at;
            return j;
        }

        drogon::HttpResponsePtr handle_exception(const std::exception &ex) {
            if (const auto *dom = dynamic_cast<const DomainException *>(&ex)) {
                return dom->to_http_response();
            }
            DomainException fallback(ErrorCode::INTERNAL_ERROR, ex.what());
            return fallback.to_http_response();
        }
    } // namespace

    LendingController::LendingController(
        std::shared_ptr<std::shared_ptr<LendingService> > lending_service)
        : service_(std::move(lending_service)) {
    }

    LendingService &LendingController::service() const {
        if (!service_ || !(*service_)) {
            throw DomainException(ErrorCode::INTERNAL_ERROR, "LendingService not initialized");
        }
        return **service_;
    }

    void LendingController::create_iou(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            const auto &body = require_json_body(req);

            if (!body.isMember("direction") || !body["direction"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "direction ('LENT' or 'BORROWED') is required");
            }
            if (!body.isMember("amount_minor") || !body["amount_minor"].isInt64()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "amount_minor (int64) is required");
            }

            CreateIouRequest in;
            in.actor_user_id = user_id;
            in.direction = direction_from_string(body["direction"].asString());
            in.amount_minor = body["amount_minor"].asInt64();
            in.currency = body.get("currency", "KES").asString();

            if (body.isMember("counterparty_handle") && body["counterparty_handle"].isString()) {
                in.counterparty_handle = body["counterparty_handle"].asString();
            }
            if (body.isMember("external_name") && body["external_name"].isString()) {
                in.external_name = body["external_name"].asString();
            }
            if (body.isMember("title") && body["title"].isString()) {
                in.title = body["title"].asString();
            }
            if (body.isMember("notes") && body["notes"].isString()) {
                in.notes = body["notes"].asString();
            }
            if (body.isMember("due_at") && body["due_at"].isString()) {
                in.due_at = body["due_at"].asString();
            }
            if (body.isMember("generate_payment_link") && body["generate_payment_link"].isBool()) {
                in.generate_payment_link = body["generate_payment_link"].asBool();
            }
            if (body.isMember("destination_account_id") && body["destination_account_id"].isString()) {
                in.destination_account_id = body["destination_account_id"].asString();
            }

            auto view = service().create_iou(in);
            auto resp = drogon::HttpResponse::newHttpJsonResponse(serialize_iou_view(view));
            resp->setStatusCode(drogon::k201Created);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void LendingController::list_ious(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = require_authenticated_user_id(req);

            std::optional<IouStatus> status_filter;
            const auto &status_param = req->getParameter("status");
            if (!status_param.empty()) {
                status_filter = status_from_string(status_param);
            }

            std::optional<IouDirection> dir_filter;
            const auto &dir_param = req->getParameter("direction");
            if (!dir_param.empty()) {
                dir_filter = direction_from_string(dir_param);
            }

            auto items = service().list_ious(user_id, status_filter, dir_filter);
            Json::Value root(Json::objectValue);
            Json::Value arr(Json::arrayValue);
            for (const auto &item: items) {
                arr.append(serialize_iou_view(item));
            }
            root["items"] = std::move(arr);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void LendingController::get_iou(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            auto view = service().get_iou(user_id, id);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(serialize_iou_view(view));
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    drogon::Task<drogon::HttpResponsePtr> LendingController::repay_iou(
        drogon::HttpRequestPtr req,
        std::string id) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            const auto &body = require_json_body(req);

            if (!body.isMember("amount_minor") || !body["amount_minor"].isInt64()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "amount_minor (int64) is required");
            }
            if (!body.isMember("settlement_mode") || !body["settlement_mode"].isString()) {
                throw DomainException(
                    ErrorCode::VALIDATION_ERROR,
                    "settlement_mode ('WALLET_TRANSFER' or 'EXTERNAL_CASH') is required");
            }

            RepayIouRequest in;
            in.actor_user_id = user_id;
            in.iou_id = std::move(id);
            in.amount_minor = body["amount_minor"].asInt64();
            in.settlement_mode = settlement_mode_from_string(body["settlement_mode"].asString());
            in.idempotency_key = req->getHeader("Idempotency-Key");
            in.pin = req->getHeader("X-Transaction-Pin");

            if (body.isMember("source_account_id") && body["source_account_id"].isString()) {
                in.source_account_id = body["source_account_id"].asString();
            }
            if (body.isMember("destination_account_id") && body["destination_account_id"].isString()) {
                in.destination_account_id = body["destination_account_id"].asString();
            }
            if (body.isMember("external_reference") && body["external_reference"].isString()) {
                in.external_reference = body["external_reference"].asString();
            }

            auto result = co_await service().repay_iou(in);

            Json::Value root(Json::objectValue);
            root["iou_id"] = result.iou_id;
            root["total_minor"] = static_cast<Json::Int64>(result.total_minor);
            root["paid_minor"] = static_cast<Json::Int64>(result.paid_minor);
            root["remaining_minor"] = static_cast<Json::Int64>(result.remaining_minor);
            root["currency"] = result.currency;
            root["status"] = to_string(result.status);
            root["repayment"] = serialize_repayment(result.repayment);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k200OK);
            co_return resp;
        } catch (const std::exception &ex) {
            co_return handle_exception(ex);
        }
    }

    void LendingController::write_off_iou(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            auto view = service().write_off_iou(user_id, id);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(serialize_iou_view(view));
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }

    void LendingController::create_split(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = require_authenticated_user_id(req);
            const auto &body = require_json_body(req);

            if (!body.isMember("title") || !body["title"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "title is required");
            }
            if (!body.isMember("total_minor") || !body["total_minor"].isInt64()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "total_minor (int64) is required");
            }
            if (!body.isMember("paid_from_account_id") || !body["paid_from_account_id"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "paid_from_account_id is required");
            }
            if (!body.isMember("participants") || !body["participants"].isArray()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "participants array is required");
            }

            CreateSplitRequest in;
            in.creator_user_id = user_id;
            in.title = body["title"].asString();
            in.total_minor = body["total_minor"].asInt64();
            in.currency = body.get("currency", "KES").asString();
            in.paid_from_account_id = body["paid_from_account_id"].asString();

            if (body.isMember("due_at") && body["due_at"].isString()) {
                in.due_at = body["due_at"].asString();
            }
            if (body.isMember("generate_payment_links") && body["generate_payment_links"].isBool()) {
                in.generate_payment_links = body["generate_payment_links"].asBool();
            }

            for (const auto &item: body["participants"]) {
                if (!item.isObject() || !item.isMember("share_minor") || !item["share_minor"].isInt64()) {
                    throw DomainException(
                        ErrorCode::VALIDATION_ERROR,
                        "Each participant must be an object with share_minor (int64)");
                }
                SplitParticipantInput p;
                p.share_minor = item["share_minor"].asInt64();
                if (item.isMember("handle") && item["handle"].isString()) {
                    p.handle = item["handle"].asString();
                }
                if (item.isMember("external_name") && item["external_name"].isString()) {
                    p.external_name = item["external_name"].asString();
                }
                in.participants.push_back(std::move(p));
            }

            auto out = service().create_split(in);

            Json::Value root(Json::objectValue);
            root["split_id"] = out.split.id;
            root["title"] = out.split.title;
            root["total_minor"] = static_cast<Json::Int64>(out.split.total_minor);
            root["currency"] = out.split.currency;
            root["paid_from_account_id"] = out.split.paid_from_account_id;
            root["created_at"] = out.split.created_at;

            Json::Value ious_arr(Json::arrayValue);
            for (const auto &iou_view: out.generated_ious) {
                ious_arr.append(serialize_iou_view(iou_view));
            }
            root["generated_ious"] = std::move(ious_arr);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(root);
            resp->setStatusCode(drogon::k201Created);
            callback(resp);
        } catch (const std::exception &ex) {
            callback(handle_exception(ex));
        }
    }
} // namespace lockstep::lending
