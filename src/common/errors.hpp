//
// Created by job on 12/10/26.
//

#ifndef WALLET_ENGINE_ERRORS_HPP
#define WALLET_ENGINE_ERRORS_HPP

#endif //WALLET_ENGINE_ERRORS_HPP
#pragma once

#include <drogon/HttpResponse.h>
#include <drogon/HttpTypes.h>
#include <json/json.h>

#include <stdexcept>
#include <string>
#include <string_view>

namespace lockstep::common {
    enum class ErrorCode {
        VALIDATION_ERROR, // 400
        UNAUTHORIZED, // 401
        FORBIDDEN, // 403
        NOT_FOUND, // 404
        CONFLICT, // 409
        GONE, // 410
        RATE_LIMITED, // 429
        INTERNAL_ERROR // 500
    };

    [[nodiscard]] inline std::string_view to_string(ErrorCode code) noexcept {
        switch (code) {
            case ErrorCode::VALIDATION_ERROR: return "VALIDATION_ERROR";
            case ErrorCode::UNAUTHORIZED: return "UNAUTHORIZED";
            case ErrorCode::FORBIDDEN: return "FORBIDDEN";
            case ErrorCode::NOT_FOUND: return "NOT_FOUND";
            case ErrorCode::CONFLICT: return "CONFLICT";
            case ErrorCode::GONE: return "GONE";
            case ErrorCode::RATE_LIMITED: return "RATE_LIMITED";
            case ErrorCode::INTERNAL_ERROR: return "INTERNAL_ERROR";
        }
        return "INTERNAL_ERROR";
    }

    [[nodiscard]] inline drogon::HttpStatusCode to_http_status(ErrorCode code) noexcept {
        switch (code) {
            case ErrorCode::VALIDATION_ERROR: return drogon::k400BadRequest;
            case ErrorCode::UNAUTHORIZED: return drogon::k401Unauthorized;
            case ErrorCode::FORBIDDEN: return drogon::k403Forbidden;
            case ErrorCode::NOT_FOUND: return drogon::k404NotFound;
            case ErrorCode::CONFLICT: return drogon::k409Conflict;
            case ErrorCode::GONE: return drogon::k410Gone;
            case ErrorCode::RATE_LIMITED: return drogon::k429TooManyRequests;
            case ErrorCode::INTERNAL_ERROR: return drogon::k500InternalServerError;
        }
        return drogon::k500InternalServerError;
    }

    class DomainException : public std::runtime_error {
    public:
        DomainException(ErrorCode code, std::string message)
            : std::runtime_error(message),
              code_(code),
              message_(std::move(message)) {
        }

        [[nodiscard]] ErrorCode code() const noexcept { return code_; }
        [[nodiscard]] const std::string &message() const noexcept { return message_; }

        [[nodiscard]] drogon::HttpResponsePtr to_http_response() const {
            Json::Value body(Json::objectValue);
            body["error"]["code"] = std::string(to_string(code_));
            body["error"]["message"] = message_;

            auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
            resp->setStatusCode(to_http_status(code_));
            return resp;
        }

    private:
        ErrorCode code_;
        std::string message_;
    };
} // namespace lockstep::common
