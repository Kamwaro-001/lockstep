//
// Created by job on 12/8/26.
//

#ifndef WALLET_ENGINE_AUTH_CONTROLLER_HPP
#define WALLET_ENGINE_AUTH_CONTROLLER_HPP

#endif //WALLET_ENGINE_AUTH_CONTROLLER_HPP
#pragma once

#include <drogon/HttpController.h>
#include "modules/auth/auth_service.hpp"

namespace lockstep::auth {
    class AuthController : public drogon::HttpController<AuthController> {
    public:
        METHOD_LIST_BEGIN
            ADD_METHOD_TO(AuthController::registerUser, "/v1/auth/register", drogon::Post);
            ADD_METHOD_TO(AuthController::login, "/v1/auth/login", drogon::Post);
            ADD_METHOD_TO(AuthController::refresh, "/v1/auth/refresh", drogon::Post);
        METHOD_LIST_END

        drogon::Task<drogon::HttpResponsePtr> registerUser(drogon::HttpRequestPtr req);

        drogon::Task<drogon::HttpResponsePtr> login(drogon::HttpRequestPtr req);

        drogon::Task<drogon::HttpResponsePtr> refresh(drogon::HttpRequestPtr req);

    private:
        AuthService &service();
    };
} // namespace lockstep::auth
