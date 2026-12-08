//
// Created by job on 12/8/26.
//
#include "modules/ledger/ledger_controller.hpp"
#include "common/money.hpp"
#include "filters/idempotency_filter.hpp"
#include <cstdlib>
#include <stdexcept>

namespace lockstep::ledger {

using namespace drogon;

namespace {

HttpResponsePtr jsonError(HttpStatusCode code, const std::string& error_code, const std::string& msg) {
    Json::Value err;
    err["error"] = error_code;
    err["message"] = msg;
    auto resp = HttpResponse::newHttpJsonResponse(err);
    resp->setStatusCode(code);
    return resp;
}

HttpStatusCode mapTransferErrorCode(const std::string& err) {
    if (err == "INVALID_PIN" || err == "FORBIDDEN_SOURCE_ACCOUNT") {
        return k403Forbidden;
    }
    if (err == "RECIPIENT_NOT_FOUND" || err == "ACCOUNT_NOT_FOUND") {
        return k404NotFound;
    }
    if (err == "INSUFFICIENT_FUNDS" || err == "CURRENCY_MISMATCH" ||
        err == "AMOUNT_MUST_BE_POSITIVE" || err == "INVALID_CURRENCY" ||
        err == "SELF_TRANSFER_NOT_ALLOWED" || err == "ACCOUNT_FROZEN_OR_CLOSED" ||
        err == "ACCOUNT_INACTIVE") {
        return k422UnprocessableEntity;
    }
    return k400BadRequest;
}

} // namespace

Task<HttpResponsePtr> LedgerController::createTransfer(HttpRequestPtr req) {
    const std::string user_id = req->attributes()->get<std::string>("user_id");
    const std::string idem_key = req->attributes()->get<std::string>("idempotency_key");

    auto json = req->getJsonObject();
    if (!json || !json->isMember("source_account_id") ||
        !json->isMember("amount_minor") || !json->isMember("pin") ||
        (!json->isMember("destination_account_id") && !json->isMember("destination_handle"))) {
        Json::Value err;
        err["error"] = "VALIDATION_ERROR";
        err["message"] = "Required: source_account_id, amount_minor, pin, and destination_account_id or destination_handle.";
        co_await filters::saveIdempotencyResponse(user_id, idem_key, k400BadRequest, err);
        auto resp = HttpResponse::newHttpJsonResponse(err);
        resp->setStatusCode(k400BadRequest);
        co_return resp;
    }

    TransferInput in{
        .actor_user_id = user_id,
        .source_account_id = (*json)["source_account_id"].asString(),
        .destination_account_id = json->isMember("destination_account_id")
            ? std::optional<std::string>((*json)["destination_account_id"].asString())
            : std::nullopt,
        .destination_handle = json->isMember("destination_handle")
            ? std::optional<std::string>((*json)["destination_handle"].asString())
            : std::nullopt,
        .amount_minor = (*json)["amount_minor"].asInt64(),
        .currency = json->get("currency", "KES").asString(),
        .reference = json->get("reference", "").asString(),
        .idempotency_key = idem_key,
        .pin = (*json)["pin"].asString()
    };

    try {
        const auto result = co_await service_.executeTransfer(in);

        Json::Value body;
        body["transaction_id"] = result.transaction_id;
        body["status"] = result.status;
        body["source_account_id"] = result.source_account_id;
        body["destination_account_id"] = result.destination_account_id;
        body["amount_minor"] = static_cast<Json::Int64>(result.amount_minor);
        body["formatted_amount"] = money::format(result.amount_minor, result.currency);
        body["currency"] = result.currency;
        body["source_balance_after"] = static_cast<Json::Int64>(result.source_balance_after);
        body["destination_balance_after"] = static_cast<Json::Int64>(result.destination_balance_after);
        body["created_at"] = result.created_at;

        // Persist completed outcome so retries with the same Idempotency-Key replay identically
        co_await filters::saveIdempotencyResponse(user_id, idem_key, k201Created, body);

        auto resp = HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(k201Created);
        co_return resp;
    } catch (const std::exception& e) {
        const std::string code = e.what();
        const HttpStatusCode status = mapTransferErrorCode(code);

        Json::Value err;
        err["error"] = code;
        err["message"] = "Transfer rejected.";

        co_await filters::saveIdempotencyResponse(user_id, idem_key, status, err);

        auto resp = HttpResponse::newHttpJsonResponse(err);
        resp->setStatusCode(status);
        co_return resp;
    }
}

Task<HttpResponsePtr> LedgerController::listAccounts(HttpRequestPtr req) {
    const std::string user_id = req->attributes()->get<std::string>("user_id");

    try {
        const auto accounts = co_await service_.getUserAccounts(user_id);

        Json::Value arr(Json::arrayValue);
        for (const auto& acc : accounts) {
            Json::Value item;
            item["id"] = acc.id;
            item["name"] = acc.name;
            item["type"] = acc.type;
            item["currency"] = acc.currency;
            item["balance_minor"] = static_cast<Json::Int64>(acc.balance_minor);
            item["formatted_balance"] = money::format(acc.balance_minor, acc.currency);
            item["status"] = acc.status;
            arr.append(item);
        }

        Json::Value body;
        body["accounts"] = arr;
        auto resp = HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(k200OK);
        co_return resp;
    } catch (const std::exception& e) {
        co_return jsonError(k500InternalServerError, "INTERNAL_ERROR", e.what());
    }
}

Task<HttpResponsePtr> LedgerController::listEntries(HttpRequestPtr req, std::string account_id) {
    const std::string user_id = req->attributes()->get<std::string>("user_id");

    int limit = 20;
    int offset = 0;
    if (const auto l = req->getParameter("limit"); !l.empty()) {
        limit = std::atoi(l.c_str());
    }
    if (const auto o = req->getParameter("offset"); !o.empty()) {
        offset = std::atoi(o.c_str());
    }

    try {
        const auto entries = co_await service_.getAccountEntries(user_id, account_id, limit, offset);

        Json::Value arr(Json::arrayValue);
        for (const auto& entry : entries) {
            Json::Value item;
            item["id"] = entry.id;
            item["transaction_id"] = entry.transaction_id;
            item["direction"] = entry.direction;
            item["amount_minor"] = static_cast<Json::Int64>(entry.amount_minor);
            item["balance_after_minor"] = static_cast<Json::Int64>(entry.balance_after_minor);
            item["reference"] = entry.reference;
            item["created_at"] = entry.created_at;
            arr.append(item);
        }

        Json::Value body;
        body["account_id"] = account_id;
        body["entries"] = arr;
        auto resp = HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(k200OK);
        co_return resp;
    } catch (const std::exception& e) {
        const std::string code = e.what();
        if (code == "FORBIDDEN_ACCOUNT") {
            co_return jsonError(k403Forbidden, code, "You do not own this account.");
        }
        co_return jsonError(k500InternalServerError, "INTERNAL_ERROR", code);
    }
}

} // namespace lockstep::ledger