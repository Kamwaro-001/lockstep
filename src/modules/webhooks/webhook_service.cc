#include "modules/webhooks/webhook_service.hpp"
#include "common/errors.hpp"

#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <chrono>
#include <iomanip>
#include <regex>
#include <sstream>
#include <unordered_set>
#include <utility>

namespace lockstep::webhooks {

    using lockstep::common::DomainException;
    using lockstep::common::ErrorCode;

    namespace {
        bool is_allowed_event(const std::string &ev) {
            static const std::unordered_set<std::string> kAllowed = {
                "*", "transfer.settled", "transfer.reversed", "link.paid",
                "budget.exceeded", "iou.settled", "transfer.posted",
                "income.posted", "expense.posted"
            };
            return kAllowed.count(ev) > 0;
        }

        std::pair<std::string, std::string> split_url(const std::string &url) {
            const auto scheme_end = url.find("://");
            if (scheme_end == std::string::npos) {
                return {"", ""};
            }
            const auto path_start = url.find('/', scheme_end + 3);
            if (path_start == std::string::npos) {
                return {url, "/"};
            }
            return {url.substr(0, path_start), url.substr(path_start)};
        }
    } // namespace

    WebhookService::WebhookService(std::shared_ptr<WebhookRepository> repo)
        : repo_(std::move(repo)) {
    }

    std::string WebhookService::generate_signing_secret() {
        unsigned char buf[24];
        if (RAND_bytes(buf, sizeof(buf)) != 1) {
            throw DomainException(ErrorCode::INTERNAL_ERROR, "Failed to generate webhook signing secret");
        }
        std::ostringstream oss;
        oss << "whsec_" << std::hex << std::setfill('0');
        for (unsigned char byte : buf) {
            oss << std::setw(2) << static_cast<int>(byte);
        }
        return oss.str();
    }

    std::string WebhookService::compute_hmac_sha256_hex(
        const std::string &secret,
        const std::string &message) {
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int digest_len = 0;
        if (HMAC(
                EVP_sha256(),
                secret.data(),
                static_cast<int>(secret.size()),
                reinterpret_cast<const unsigned char *>(message.data()),
                message.size(),
                digest,
                &digest_len) == nullptr) {
            throw DomainException(ErrorCode::INTERNAL_ERROR, "Failed to compute webhook signature");
        }

        std::ostringstream oss;
        oss << std::hex << std::setfill('0');
        for (unsigned int i = 0; i < digest_len; ++i) {
            oss << std::setw(2) << static_cast<int>(digest[i]);
        }
        return oss.str();
    }

    WebhookEndpointRecord WebhookService::create_webhook(const CreateWebhookRequest &req) {
        static const std::regex kUrlPattern("^https?://[^\\s/$.?#].[^\\s]*$");
        if (!std::regex_match(req.target_url, kUrlPattern)) {
            throw DomainException(
                ErrorCode::VALIDATION_ERROR,
                "target_url must be a valid http:// or https:// URL");
        }
        if (req.events.empty()) {
            throw DomainException(ErrorCode::VALIDATION_ERROR, "At least one event subscription is required");
        }

        std::vector<std::string> deduped;
        std::unordered_set<std::string> seen;
        for (const auto &ev : req.events) {
            if (!is_allowed_event(ev)) {
                throw DomainException(ErrorCode::VALIDATION_ERROR, "Unsupported webhook event: " + ev);
            }
            if (seen.insert(ev).second) {
                deduped.push_back(ev);
            }
        }

        return repo_->create_endpoint(CreateWebhookParams{
            .user_id = req.user_id,
            .target_url = req.target_url,
            .events = std::move(deduped),
            .signing_secret = generate_signing_secret()
        });
    }

    std::vector<WebhookEndpointRecord> WebhookService::list_webhooks(const std::string &user_id) {
        return repo_->list_endpoints_for_user(user_id);
    }

    void WebhookService::delete_webhook(const std::string &user_id, const std::string &webhook_id) {
        if (!repo_->delete_endpoint(webhook_id, user_id)) {
            throw DomainException(ErrorCode::NOT_FOUND, "Webhook endpoint not found");
        }
    }

    std::vector<WebhookDeliveryRecord> WebhookService::list_deliveries(
        const std::string &user_id,
        const std::string &webhook_id,
        int limit) {
        return repo_->list_deliveries_for_webhook(webhook_id, user_id, limit);
    }

    drogon::Task<int> WebhookService::dispatch_event(
        const std::string &user_id,
        const std::string &event_type,
        const std::string &payload_json,
        const std::optional<std::string> &outbox_event_id) {
        const auto subscribers = repo_->find_active_subscribers(user_id, event_type);
        int delivered_count = 0;
        const auto now_sec = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const std::string ts_str = std::to_string(now_sec);

        for (const auto &sub : subscribers) {
            const auto [host, path] = split_url(sub.target_url);
            if (host.empty()) {
                continue;
            }

            const std::string signed_payload = ts_str + "." + payload_json;
            const std::string sig_hex = compute_hmac_sha256_hex(sub.signing_secret, signed_payload);

            try {
                auto client = drogon::HttpClient::newHttpClient(host);
                auto req = drogon::HttpRequest::newHttpRequest();
                req->setMethod(drogon::Post);
                req->setPath(path);
                req->setContentTypeCode(drogon::CT_APPLICATION_JSON);
                req->setBody(payload_json);
                req->addHeader("X-Lockstep-Event", event_type);
                req->addHeader("X-Lockstep-Timestamp", ts_str);
                req->addHeader("X-Lockstep-Signature", "t=" + ts_str + ",v1=" + sig_hex);

                auto resp = co_await client->sendRequestCoro(req, 5.0);
                const int status = static_cast<int>(resp->statusCode());
                const bool ok = status >= 200 && status < 300;
                const std::string body_preview(resp->body().substr(0, 500));
                (void)repo_->record_delivery(
                    sub.id, outbox_event_id, event_type, payload_json, status, body_preview, ok);
                if (ok) {
                    ++delivered_count;
                }
            } catch (const std::exception &ex) {
                (void)repo_->record_delivery(
                    sub.id, outbox_event_id, event_type, payload_json,
                    std::nullopt, std::string(ex.what()), false);
            }
        }
        co_return delivered_count;
    }

} // namespace lockstep::webhooks
