# Lockstep

**Lockstep** is a high-performance, double-entry financial ledger and personal payment engine built in **C++20**. It provides multi-currency (`KES` / `USD`) wallet accounts, atomic P2P and internal transfers, Base62 short payment links, social IOUs and bill splitting, savings goal vaults, monthly spending budgets, recurring scheduled transfers, HMAC-signed developer webhooks, and real-time Server-Sent Events (SSE).

---

## System Architecture

```mermaid
flowchart LR
    Client["Angular v22 PWA<br/>(Cloudflare Pages)<br/>SubtleCrypto HMAC + SSE"]

    subgraph API ["Lockstep API Server (C++20 / Drogon on Cloud Run)"]
        Auth["Auth & Device Guard<br/>(JWT + HMAC-SHA256)"]
        RL["Rate Limiter & Idempotency<br/>(Atomic Redis Lua)"]
        Ledger["Double-Entry Ledger Engine<br/>(ACID Postings & Reversals)"]
        Domain["Social IOUs, Splits, Goals,<br/>Budgets & Payment Links"]
        SSE["Authenticated SSE Stream<br/>(GET /v1/stream)"]
        Workers["Internal Worker Endpoints<br/>(Outbox Relay & Scheduler)"]
    end

    PG[("PostgreSQL 16 (Neon)<br/>Ledger, Outbox, Schedules,<br/>SKIP LOCKED Queues")]
    Redis[("Redis (Upstash)<br/>Sliding-Window Counters &<br/>24h Idempotency Cache")]
    Hooks["External Webhook Targets<br/>(HMAC-SHA256 Signed POST)"]

    Client -->|"Bearer JWT + X-Device-Signature"| Auth
    Auth --> RL
    RL <--> Redis
    RL --> Ledger
    RL --> Domain
    Ledger <--> PG
    Domain <--> PG
    Workers <-->|"FOR UPDATE SKIP LOCKED"| PG
    Workers -->|"v1 HMAC-SHA256"| Hooks
    Workers --> SSE
    SSE -->|"text/event-stream"| Client
```

---

## Key Engineering Highlights

* **Strict Double-Entry Accounting & Minor-Unit Precision:** All monetary values are stored and processed as 64-bit signed integers (`int64_t`) in minor currency units (`cents` / `halala`), eliminating floating-point rounding drift. Every financial movement (transfers, link settlements, IOU repayments, goal vault contributions/withdrawals) writes balanced debit and credit postings summing to zero within a single PostgreSQL ACID transaction.
* **Immutable Ledger & Offsetting Reversals:** Settled ledger entries are never mutated or deleted. Transaction reversals (`POST /v1/transfers/{id}/reverse`) verify ownership and generate offsetting ledger entries while preserving the full audit trail.
* **Device-Bound Request Authentication:** Beyond short-lived Bearer JWTs and single-use rotating refresh token families, every authenticated endpoint verifies `X-Device-Signature` — a lowercase hex HMAC-SHA256 signature computed over `<HTTP_METHOD>:<PATH>:<X-Timestamp>` using a per-device key provisioned at registration/login.
* **24-Hour Idempotency & Atomic Rate Limiting:** Mutations require an `Idempotency-Key` header. Identical retries replay the exact stored response; reusing a key with a mismatched payload is rejected. Sliding-window rate limiting executes atomically in Redis via Lua scripts.
* **Concurrent Background Workers (`SKIP LOCKED`):** Recurring scheduled transfers and the transactional outbox relay claim due rows using `FOR UPDATE SKIP LOCKED`, allowing horizontal worker concurrency without duplicate execution.
* **Real-Time Telemetry & Outbound Webhooks:** Emits live domain events (`transfer.settled`, `transfer.reversed`, `link.paid`, `budget.exceeded`, `iou.settled`) over an authenticated `GET /v1/stream` SSE channel and delivers signed webhook payloads (`X-Lockstep-Signature: t=<ts>,v1=<hmac>`) with delivery status auditing.

---

## Core Capabilities & API Surface

Canonical OpenAPI 3.1 specification: [`openapi.yaml`](openapi.yaml) | Endpoint guide: [`API.md`](API.md)

| Domain                   | Key Endpoints                                                                            | Highlights                                                                                                 |
| :----------------------- | :--------------------------------------------------------------------------------------- | :--------------------------------------------------------------------------------------------------------- |
| **Auth & Devices**       | `POST /v1/auth/register`, `/login`, `/refresh`                                           | Binds browser/mobile `device_key`, rotates single-use refresh tokens, revokes compromised families.        |
| **Double-Entry Ledger**  | `GET/POST /v1/accounts`, `POST /v1/transfers`, `POST /v1/transfers/{id}/reverse`         | Supports `MAIN`, `VAULT`, and `EXTERNAL` accounts; P2P `@handle`, internal, income, and expense flows.     |
| **Short Payment Links**  | `POST/GET/DELETE /v1/links`, `GET /p/{code}`, `GET /p/{code}/info`, `POST /p/{code}/pay` | Fixed or open-amount Base62 checkout links with max-use caps, expiry, and public metadata resolution.      |
| **Social IOUs & Splits** | `POST/GET /v1/ious`, `POST /v1/ious/{id}/repay`, `write-off`, `POST /v1/splits`          | Tracks `LENT`/`BORROWED` balances, multi-participant bill splits, wallet or external-cash repayments.      |
| **Savings Goals**        | `POST/GET /v1/goals`, `POST /v1/goals/{id}/contribute`, `withdraw`, `cancel`             | Auto-provisions a dedicated `VAULT` account per goal and transitions `ACTIVE` ↔ `COMPLETED` automatically. |
| **Budgets & Tagging**    | `POST/GET/DELETE /v1/tags`, `/v1/transfers/{id}/tags`, `/v1/budgets`                     | Monthly category or tag spending caps with configurable alert thresholds (default `80%`, `100%`).          |
| **Automation & Events**  | `GET /v1/stream`, `POST/GET/DELETE /v1/schedules`, `/v1/webhooks`                        | Recurring standing orders (auto-pauses after 3 consecutive failures), SSE feed, and webhook delivery logs. |

---

## Tech Stack

* **Language & Web Framework:** C++20, [Drogon](https://github.com/drogonframework/drogon) (non-blocking async HTTP/SSE server)
* **Primary Datastore:** PostgreSQL 16 (transactions, row-level locking, `SKIP LOCKED` job queues)
* **Cache & Rate Limiting:** Redis (atomic Lua sliding-window rate limiter & idempotency store)
* **Cryptography & Auth:** OpenSSL (HMAC-SHA256, CSPRNG token/secret generation), `jwt-cpp`, Argon2/bcrypt password & PIN hashing
* **Build & Packaging:** CMake, Ninja, vcpkg, multi-stage Docker container

---

## Local Development

### Prerequisites
* C++20 compiler (`GCC 12+` or `Clang 15+`), `CMake 3.24+`, `Ninja`, and `vcpkg`
* PostgreSQL 15+ and Redis 7+ (or Docker Compose)

### Environment Configuration
Create a `.env` file (or export environment variables):

```bash
PORT=8080
DATABASE_URL=postgresql://lockstep:lockstep@localhost:5432/lockstep
REDIS_URL=redis://localhost:6379
JWT_SECRET=replace-with-a-64-char-random-secret
WORKER_SECRET=replace-with-a-strong-worker-secret
CHECKOUT_SPA_BASE_URL=http://localhost:4200
CORS_ALLOWED_ORIGIN=http://localhost:4200
```

### Build & Run

```bash
# Configure and build with CMake + vcpkg
cmake -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build -j$(nproc)

# Start the server (applies SQL migrations on boot)
./build/lockstep
```

### Triggering Background Workers Locally
In production, an external scheduler invokes the internal worker endpoints with `X-Worker-Secret`:

```bash
# Flush up to 50 due outbox events (SSE + webhooks)
curl -X POST http://localhost:8080/internal/workers/outbox/flush \
  -H "X-Worker-Secret: $WORKER_SECRET"

# Execute up to 25 due scheduled transfers
curl -X POST http://localhost:8080/internal/workers/schedules/run \
  -H "X-Worker-Secret: $WORKER_SECRET"
```