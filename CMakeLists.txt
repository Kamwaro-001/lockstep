cmake_minimum_required(VERSION 3.24)
project(lockstep VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(Drogon CONFIG REQUIRED)
find_package(PostgreSQL REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(jwt-cpp CONFIG REQUIRED)

file(GLOB MODEL_SOURCES CONFIGURE_DEPENDS "src/models/*.cc")
add_executable(${PROJECT_NAME}
        src/main.cc
        ${MODEL_SOURCES}
        src/common/crypto.hpp
        src/common/crypto.cc
        src/modules/auth/auth_service.cc
        src/modules/auth/auth_controller.hpp
        src/modules/auth/auth_controller.cc
        src/filters/auth_filter.hpp
        src/filters/auth_filter.cc
        src/common/env.hpp
        src/common/money.hpp
        src/common/money.cc
        src/common/snowflake.hpp
        src/common/snowflake.cc
        src/filters/rate_limit_filter.hpp
        src/filters/rate_limit_filter.cc
        src/filters/idempotency_filter.hpp
        src/filters/idempotency_filter.cc
        src/modules/ledger/ledger_service.cc
        src/modules/ledger/ledger_controller.hpp
        src/modules/ledger/ledger_controller.cc
        src/modules/shortener/link_repository.hpp
        src/modules/shortener/link_repository.cc
        src/modules/shortener/link_service.cc
        src/modules/shortener/link_service.hpp
        src/common/errors.hpp
        src/modules/shortener/link_controller.hpp
        src/modules/shortener/link_controller.cc
        src/modules/lending/lending_repository.hpp
        src/modules/lending/lending_repository.cc
        src/modules/lending/lending_service.hpp
        src/modules/lending/lending_service.cc
        src/modules/lending/lending_controller.hpp
        src/modules/lending/lending_controller.cc
        src/modules/budgeting/budget_repository.hpp
        src/modules/budgeting/budget_repository.cc
        src/modules/budgeting/budget_service.hpp
        src/modules/budgeting/budget_service.cc
        src/modules/budgeting/budget_controller.hpp
        src/modules/budgeting/budget_controller.cc
        src/realtime/sse_hub.hpp
        src/realtime/sse_hub.cc
        src/realtime/sse_controller.hpp
        src/realtime/sse_controller.cc
        src/modules/webhooks/webhook_repository.cc
        src/modules/webhooks/webhook_service.cc
        src/modules/webhooks/webhook_controller.hpp
        src/modules/webhooks/webhook_controller.cc
        src/modules/schedules/schedule_repository.cc
        src/modules/schedules/schedule_service.cc
        src/modules/schedules/schedule_controller.hpp
        src/modules/schedules/schedule_controller.cc
        src/modules/goals/goal_repository.hpp
        src/modules/goals/goal_repository.cc
        src/modules/goals/goal_service.hpp
        src/modules/goals/goal_service.cc
        src/modules/goals/goal_controller.hpp
        src/modules/goals/goal_controller.cc
        src/modules/workers/event_consumers.cc
        src/modules/workers/outbox_relay.cc
        src/modules/workers/schedule_runner.cc
        src/modules/workers/worker_controller.hpp
        src/modules/workers/worker_controller.cc
)

target_include_directories(${PROJECT_NAME} PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(${PROJECT_NAME} PRIVATE
        Drogon::Drogon
        PostgreSQL::PostgreSQL
        OpenSSL::SSL
        OpenSSL::Crypto
        jwt-cpp::jwt-cpp
)

# Copy dev config to build directory automatically
configure_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/config/config.dev.json
        ${CMAKE_CURRENT_BINARY_DIR}/config.dev.json
        COPYONLY
)
