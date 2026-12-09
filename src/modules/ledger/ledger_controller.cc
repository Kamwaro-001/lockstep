//
// Created by job on 12/8/26.
//
#include "modules/ledger/ledger_controller.hpp"
#include "common/money.hpp"
#include "filters/idempotency_filter.hpp"
#include <cstdlib>
#include <optional>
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
    if (err == "INVALID_PIN" || err == "FORBIDDEN_SOURCE_ACCOUNT" ||
        err == "FORBIDDEN_DESTINATION_ACCOUNT" || err == "FORBIDDEN_TRANSACTION") {
        return k403Forbidden;
    }
    if (err == "RECIPIENT_NOT_FOUND" || err == "ACCOUNT_NOT_FOUND" ||
        err == "CATEGORY_ACCOUNT_NOT_FOUND" || err == "TRANSACTION_NOT_FOUND") {
        return k404NotFound;
    }
    if (err == "INSUFFICIENT_FUNDS" || err == "CURRENCY_MISMATCH" ||
        err == "AMOUNT_MUST_BE_POSITIVE" || err == "INVALID_CURRENCY" ||
        err == "SELF_TRANSFER_NOT_ALLOWED" || err == "ACCOUNT_FROZEN_OR_CLOSED" ||
        err == "ACCOUNT_INACTIVE" || err == "TRANSACTION_NOT_REVERSIBLE" ||
        err == "INSUFFICIENT_FUNDS_FOR_REVERSAL" || err == "INVALID_CATEGORY_CODE" ||
        err == "INVALID_ACCOUNT_NAME" || err == "INVALID_ACCOUNT_TYPE" ||
        err == "SOURCE_REQUIRED" || err == "DESTINATION_REQUIRED" ||
        err == "UNSUPPORTED_ENTRY_COUNT") {
        return k422UnprocessableEntity;
    }
    return k400BadRequest;
}

} // namespace

Task<HttpResponsePtr> LedgerController::createAccount(HttpRequestPtr req) {
    const std::string user_id = req->attributes()->get<std::string>("user_id");
    auto json = req->getJsonObject();
    if (!json || !json->isMember("name") || !json->isMember("type")) {
        co_return jsonError(
            k400BadRequest, "VALIDATION_ERROR", "Required: name, type (VAULT or EXTERNAL).");
    }

    try {
        const auto acc = co_await service_.createAccount(CreateAccountInput{
            .user_id = user_id,
            .name = (*json)["name"].asString(),
            .type = (*json)["type"].asString(),
            .currency = json->get("currency", "KES").asString()
        });

        Json::Value body;
        body["id"] = acc.id;
        body["name"] = acc.name;
        body["type"] = acc.type;
        body["currency"] = acc.currency;
        body["balance_minor"] = static_cast<Json::Int64>(acc.balance_minor);
        body["status"] = acc.status;

        auto resp = HttpResponse::newHttpJsonResponse(body);
        resp->setStatusCode(k201Created);
        co_return resp;
    } catch (const std::exception& e) {
        co_return jsonError(k422UnprocessableEntity, e.what(), "Could not create account.");
    }
}

Task<HttpResponsePtr> LedgerController::reverseTransfer(
    HttpRequestPtr req, std::string transaction_id) {
    const std::string user_id = req->attributes()->get<std::string>("user_id");
    const std::string idem_key = req->attributes()->get<std::string>("idempotency_key");

    auto json = req->getJsonObject();
    if (!json || !json->isMember("pin")) {
        Json::Value err;
        err["error"] = "VALIDATION_ERROR";
        err["message"] = "Required: pin (and optional reason).";
        co_await filters::saveIdempotencyResponse(user_id, idem_key, k400BadRequest, err);
        auto resp = HttpResponse::newHttpJsonResponse(err);
        resp->setStatusCode(k400BadRequest);
        co_return resp;
    }

    Json::Value responseBody;
    HttpStatusCode responseStatus;
    try {
        const auto result = co_await service_.reverseTransfer(
            user_id,
            transaction_id,
            json->get("reason", "").asString(),
            (*json)["pin"].asString());

        responseBody["reversal_transaction_id"] = result.reversal_transaction_id;
        responseBody["original_transaction_id"] = result.original_transaction_id;
        responseBody["original_status"] = result.original_status;
        responseBody["created_at"] = result.created_at;
        responseStatus = k201Created;
    } catch (const std::exception& e) {
        const std::string code = e.what();
        responseBody["error"] = code;
        responseBody["message"] = "Reversal rejected.";
        responseStatus = mapTransferErrorCode(code);
    }

    co_await filters::saveIdempotencyResponse(user_id, idem_key, responseStatus, responseBody);
    auto resp = HttpResponse::newHttpJsonResponse(responseBody);
    resp->setStatusCode(responseStatus);
    co_return resp;
}

Task<HttpResponsePtr> LedgerController::createTransfer(HttpRequestPtr req) {
    const std::string user_id = req->attributes()->get<std::string>("user_id");
    const std::string idem_key = req->attributes()->get<std::string>("idempotency_key");

    auto json = req->getJsonObject();
    const auto hasValue = [&json](const char *key) {
        return json && json->isMember(key) && (*json)[key].isString() &&
               !(*json)[key].asString().empty();
    };
    const int source_count =
        static_cast<int>(hasValue("source_account_id")) +
        static_cast<int>(hasValue("source_category_code"));
    const int destination_count =
        static_cast<int>(hasValue("destination_account_id")) +
        static_cast<int>(hasValue("destination_handle")) +
        static_cast<int>(hasValue("destination_category_code"));

    if (!json || source_count != 1 || destination_count != 1 ||
        !json->isMember("amount_minor") || !json->isMember("pin")) {
        Json::Value err;
        err["error"] = "VALIDATION_ERROR";
        err["message"] =
            "Provide exactly one source (source_account_id or source_category_code), exactly one destination (destination_account_id, destination_handle, or destination_category_code), amount_minor, and pin.";
        co_await filters::saveIdempotencyResponse(user_id, idem_key, k400BadRequest, err);
        auto resp = HttpResponse::newHttpJsonResponse(err);
        resp->setStatusCode(k400BadRequest);
        co_return resp;
    }

    auto optStr = [&](const char* key) -> std::optional<std::string> {
        return json->isMember(key)
            ? std::optional<std::string>((*json)[key].asString())
            : std::nullopt;
    };

    TransferInput in{
        .actor_user_id = user_id,
        .source_account_id = optStr("source_account_id"),
        .source_category_code = optStr("source_category_code"),
        .destination_account_id = optStr("destination_account_id"),
        .destination_handle = optStr("destination_handle"),
        .destination_category_code = optStr("destination_category_code"),
        .amount_minor = (*json)["amount_minor"].asInt64(),
        .currency = json->get("currency", "KES").asString(),
        .reference = json->get("reference", "").asString(),
        .idempotency_key = idem_key,
        .pin = (*json)["pin"].asString()
    };

    Json::Value responseBody;
    HttpStatusCode responseStatus;
    try {
        const auto result = co_await service_.executeTransfer(in);

        responseBody["transaction_id"] = result.transaction_id;
        responseBody["status"] = result.status;
        responseBody["source_account_id"] = result.source_account_id;
        responseBody["destination_account_id"] = result.destination_account_id;
        responseBody["amount_minor"] = static_cast<Json::Int64>(result.amount_minor);
        responseBody["formatted_amount"] = money::format(result.amount_minor, result.currency);
        responseBody["currency"] = result.currency;
        responseBody["source_balance_after"] = static_cast<Json::Int64>(result.source_balance_after);
        responseBody["destination_balance_after"] = static_cast<Json::Int64>(result.destination_balance_after);
        responseBody["created_at"] = result.created_at;
        responseStatus = k201Created;
    } catch (const std::exception& e) {
        const std::string code = e.what();
        responseBody["error"] = code;
        responseBody["message"] = "Transfer rejected.";
        responseStatus = mapTransferErrorCode(code);
    }

    // Persist completed outcomes so retries with the same Idempotency-Key replay identically.
    co_await filters::saveIdempotencyResponse(user_id, idem_key, responseStatus, responseBody);

    auto resp = HttpResponse::newHttpJsonResponse(responseBody);
    resp->setStatusCode(responseStatus);
    co_return resp;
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