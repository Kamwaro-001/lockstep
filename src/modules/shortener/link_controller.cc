//
// Created by job on 12/10/26.
//
#include "modules/shortener/link_controller.hpp"
#include "common/errors.hpp"
#include "filters/idempotency_filter.hpp"

#include <drogon/HttpResponse.h>
#include <json/json.h>
#include <openssl/sha.h>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace lockstep::shortener {
    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    namespace {
        Json::Value error_json(const DomainException &error) {
            Json::Value body(Json::objectValue);
            body["error"]["code"] = std::string(lockstep::common::to_string(error.code()));
            body["error"]["message"] = error.message();
            return body;
        }
    } // namespace

    LinkController::LinkController(std::shared_ptr<std::shared_ptr<LinkService>> link_service)
        : service_(std::move(link_service)) {
    }

    LinkService &LinkController::service() const {
        if (!service_ || !*service_) {
            throw std::runtime_error("Payment link service is not initialized");
        }
        return **service_;
    }

    std::string LinkController::sha256_hex(const std::string &input) {
        if (input.empty()) return "";
        unsigned char hash[SHA256_DIGEST_LENGTH];
        SHA256(reinterpret_cast<const unsigned char *>(input.data()), input.size(), hash);

        std::ostringstream oss;
        oss << std::hex << std::setfill('0');
        for (unsigned char byte: hash) {
            oss << std::setw(2) << static_cast<int>(byte);
        }
        return oss.str();
    }

    drogon::Task<drogon::HttpResponsePtr> LinkController::create_link(
        drogon::HttpRequestPtr req) {
        const auto user_id = req->attributes()->get<std::string>("user_id");
        const auto idempotency_key = req->attributes()->get<std::string>("idempotency_key");
        Json::Value out(Json::objectValue);
        drogon::HttpStatusCode status = drogon::k201Created;
        try {
            const auto json = req->getJsonObject();
            if (!json || !json->isObject()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "Request body must be a JSON object");
            }

            if (!json->isMember("destination_account_id") || !(*json)["destination_account_id"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "destination_account_id is required");
            }
            if (!json->isMember("title") || !(*json)["title"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "title is required");
            }

            CreateLinkRequest create_req;
            create_req.creator_user_id = user_id;
            create_req.destination_account_id = (*json)["destination_account_id"].asString();
            create_req.title = (*json)["title"].asString();

            if (json->isMember("amount_minor") && !(*json)["amount_minor"].isNull()) {
                if (!(*json)["amount_minor"].isIntegral()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, "amount_minor must be an integer");
                }
                create_req.amount_minor = (*json)["amount_minor"].asInt64();
            }

            if (json->isMember("max_uses") && !(*json)["max_uses"].isNull()) {
                if (!(*json)["max_uses"].isIntegral()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, "max_uses must be an integer");
                }
                create_req.max_uses = (*json)["max_uses"].asInt();
            }

            if (json->isMember("expires_in_seconds") && !(*json)["expires_in_seconds"].isNull()) {
                if (!(*json)["expires_in_seconds"].isIntegral()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, "expires_in_seconds must be an integer");
                }
                create_req.expires_in_seconds = (*json)["expires_in_seconds"].asInt64();
            }

            auto res = service().create_link(create_req);

            out["link_id"] = res.link_id;
            out["code"] = res.code;
            out["short_url"] = res.short_url;
            out["status"] = to_string(res.status);
            out["expires_at"] = res.expires_at;
            out["currency"] = res.currency;
            if (res.amount_minor.has_value()) {
                out["amount_minor"] = static_cast<Json::Int64>(*res.amount_minor);
            } else {
                out["amount_minor"] = Json::nullValue;
            }

        } catch (const DomainException &e) {
            out = error_json(e);
            status = lockstep::common::to_http_status(e.code());
        } catch (const std::exception &e) {
            LOG_ERROR << "create_link error: " << e.what();
            const DomainException error(ErrorCode::INTERNAL_ERROR, "Failed to create payment link");
            out = error_json(error);
            status = drogon::k500InternalServerError;
        }
        co_await filters::saveIdempotencyResponse(
            user_id, idempotency_key, static_cast<int>(status), out);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(out);
        resp->setStatusCode(status);
        co_return resp;
    }

    void LinkController::list_links(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback) {
        try {
            const auto user_id = req->attributes()->get<std::string>("user_id");
            std::optional<PaymentLinkStatus> status_filter;
            const auto status_param = req->getParameter("status");
            if (!status_param.empty()) {
                try {
                    status_filter = parse_link_status(status_param);
                } catch (const std::invalid_argument &) {
                    throw DomainException(
                        ErrorCode::VALIDATION_ERROR,
                        "Invalid status filter (expected ACTIVE, EXHAUSTED, EXPIRED, or REVOKED)");
                }
            }

            const auto items = service().list_user_links(user_id, status_filter);
            Json::Value links(Json::arrayValue);
            for (const auto &item: items) {
                Json::Value link = item.link.to_cache_json();
                link["link_id"] = item.link.id;
                link.removeMember("id");
                link["short_url"] = item.short_url;
                links.append(std::move(link));
            }

            Json::Value out(Json::objectValue);
            out["links"] = std::move(links);
            auto resp = drogon::HttpResponse::newHttpJsonResponse(out);
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const DomainException &e) {
            callback(e.to_http_response());
        } catch (const std::exception &e) {
            LOG_ERROR << "list_links error: " << e.what();
            callback(DomainException(ErrorCode::INTERNAL_ERROR, "Failed to list payment links").to_http_response());
        }
    }

    void LinkController::resolve_link(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string code) {
        try {
            const std::string client_ip = req->getPeerAddr().toIp();
            const std::string ip_hash = sha256_hex(client_ip);
            const std::string user_agent = req->getHeader("User-Agent");
            const std::string referer = req->getHeader("Referer");

            auto resolved = service().resolve_code(code, ip_hash, user_agent, referer);

            if (resolved.outcome == ResolveLinkResult::Outcome::NOT_FOUND) {
                throw DomainException(ErrorCode::NOT_FOUND, "Payment link not found");
            }

            if (resolved.outcome == ResolveLinkResult::Outcome::GONE_INACTIVE) {
                const std::string status_str = resolved.link.has_value()
                                                   ? to_string(resolved.link->status)
                                                   : "INACTIVE";
                throw DomainException(
                    ErrorCode::GONE,
                    "Payment link is no longer available (status: " + status_str + ")");
            }

            // 302 Found redirect to Checkout SPA (prevent browser caching of mutable link status)
            auto resp = drogon::HttpResponse::newRedirectionResponse(
                resolved.checkout_redirect_url,
                drogon::k302Found);
            resp->addHeader("Cache-Control", "no-store, max-age=0");
            callback(resp);
        } catch (const DomainException &e) {
            callback(e.to_http_response());
        } catch (const std::exception &e) {
            LOG_ERROR << "resolve_link error: " << e.what();
            callback(DomainException(ErrorCode::INTERNAL_ERROR, "Failed to resolve payment link").to_http_response());
        }
    }

    void LinkController::get_link_info(
        const drogon::HttpRequestPtr &,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string code) {
        try {
            const auto info = service().get_link_info(code);
            Json::Value out(Json::objectValue);
            out["code"] = info.code;
            out["title"] = info.title;
            out["currency"] = info.currency;
            out["status"] = to_string(info.status);
            out["expires_at"] = info.expires_at;
            if (info.amount_minor.has_value()) {
                out["amount_minor"] = static_cast<Json::Int64>(*info.amount_minor);
            } else {
                out["amount_minor"] = Json::nullValue;
            }

            auto resp = drogon::HttpResponse::newHttpJsonResponse(out);
            resp->setStatusCode(drogon::k200OK);
            resp->addHeader("Cache-Control", "no-store, max-age=0");
            callback(resp);
        } catch (const DomainException &e) {
            callback(e.to_http_response());
        } catch (const std::exception &e) {
            LOG_ERROR << "get_link_info error: " << e.what();
            callback(DomainException(ErrorCode::INTERNAL_ERROR, "Failed to fetch payment link info").to_http_response());
        }
    }

    drogon::Task<drogon::HttpResponsePtr> LinkController::pay_link(
        drogon::HttpRequestPtr req,
        std::string code) {
        const auto user_id = req->attributes()->get<std::string>("user_id");
        const auto idempotency_key = req->attributes()->get<std::string>("idempotency_key");
        Json::Value out(Json::objectValue);
        drogon::HttpStatusCode status = drogon::k201Created;
        try {
            const auto json = req->getJsonObject();
            if (!json || !json->isObject()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "Request body must be a JSON object");
            }

            if (!json->isMember("source_account_id") || !(*json)["source_account_id"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "source_account_id is required");
            }
            if (!json->isMember("pin") || !(*json)["pin"].isString()) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "pin is required");
            }

            PayLinkRequest pay_req;
            pay_req.code = std::move(code);
            pay_req.payer_user_id = user_id;
            pay_req.source_account_id = (*json)["source_account_id"].asString();
            pay_req.pin = (*json)["pin"].asString();
            pay_req.idempotency_key = idempotency_key;

            if (json->isMember("amount_minor") && !(*json)["amount_minor"].isNull()) {
                if (!(*json)["amount_minor"].isIntegral()) {
                    throw DomainException(ErrorCode::VALIDATION_ERROR, "amount_minor must be an integer");
                }
                pay_req.amount_minor = (*json)["amount_minor"].asInt64();
            }

            auto res = co_await service().pay_link(pay_req);

            out["transaction_id"] = res.transaction_id;
            out["link_status"] = to_string(res.link_status);
            out["settled_amount_minor"] = static_cast<Json::Int64>(res.settled_amount_minor);
            out["currency"] = res.currency;
            if (res.remaining_uses.has_value()) {
                out["remaining_uses"] = *res.remaining_uses;
            } else {
                out["remaining_uses"] = Json::nullValue;
            }

        } catch (const DomainException &e) {
            out = error_json(e);
            status = lockstep::common::to_http_status(e.code());
        } catch (const std::exception &e) {
            LOG_ERROR << "pay_link error: " << e.what();
            const DomainException error(ErrorCode::INTERNAL_ERROR, "Failed to process payment link");
            out = error_json(error);
            status = drogon::k500InternalServerError;
        }
        co_await filters::saveIdempotencyResponse(
            user_id, idempotency_key, static_cast<int>(status), out);
        auto resp = drogon::HttpResponse::newHttpJsonResponse(out);
        resp->setStatusCode(status);
        co_return resp;
    }

    void LinkController::revoke_link(
        const drogon::HttpRequestPtr &req,
        std::function<void(const drogon::HttpResponsePtr &)> &&callback,
        std::string id) {
        try {
            const auto user_id = req->attributes()->get<std::string>("user_id");
            auto revoked = service().revoke_link(id, user_id);

            Json::Value out(Json::objectValue);
            out["link_id"] = revoked.id;
            out["status"] = to_string(revoked.status);

            auto resp = drogon::HttpResponse::newHttpJsonResponse(out);
            resp->setStatusCode(drogon::k200OK);
            callback(resp);
        } catch (const DomainException &e) {
            callback(e.to_http_response());
        } catch (const std::exception &e) {
            LOG_ERROR << "revoke_link error: " << e.what();
            callback(DomainException(ErrorCode::INTERNAL_ERROR, "Failed to revoke payment link").to_http_response());
        }
    }
} // namespace lockstep::shortener
