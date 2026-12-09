# Lockstep API

The canonical API definition is [`openapi.yaml`](openapi.yaml) (OpenAPI 3.1).
The local server listens at `http://localhost:8080`.

## Endpoints

| Method | Path | Purpose | Authentication |
|---|---|---|---|
| `GET` | `/health` | Check API, PostgreSQL, and Redis status | None |
| `POST` | `/v1/auth/register` | Register a user and device | None |
| `POST` | `/v1/auth/login` | Sign in and bind a device | None |
| `POST` | `/v1/auth/refresh` | Rotate a refresh token | None |
| `GET` | `/v1/accounts` | List the caller's accounts | Bearer JWT + device signature |
| `POST` | `/v1/accounts` | Create a `VAULT` or `EXTERNAL` account | Bearer JWT + device signature |
| `GET` | `/v1/accounts/{account_id}/entries` | List account ledger entries | Bearer JWT + device signature |
| `POST` | `/v1/transfers` | Post a transfer, income, or expense | Bearer JWT + device signature + idempotency key |
| `POST` | `/v1/transfers/{transaction_id}/reverse` | Reverse an eligible transaction | Bearer JWT + device signature + idempotency key |

## Authenticated requests

Send `Authorization: Bearer <access_token>`, plus `X-Timestamp` and
`X-Device-Signature`. The signature is lowercase hexadecimal HMAC-SHA256 using
the registered `device_key` over this exact string:

```text
<HTTP_METHOD>:<PATH>:<X-Timestamp>
```

For example, sign `GET:/v1/accounts:1710000000`. The signature covers the URL
path, not its query string.

The access token currently expires after 3600 seconds. Refresh tokens rotate
and are single-use; reusing a rotated token revokes its token family.

## Yaak request examples

The JSON below describes each request's method, URL, headers, and body. In
Yaak, enter the URL and method, add the listed headers in the Headers tab, and
put a non-null `body` in the JSON body editor. GET requests have no JSON body.
Replace placeholders with values from your login/registration response.

Check service health:

```json
{
  "method": "GET",
  "url": "http://localhost:8080/health",
  "headers": {},
  "body": null
}
```

List the authenticated user's accounts:

```json
{
  "method": "GET",
  "url": "http://localhost:8080/v1/accounts",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>"
  },
  "body": null
}
```

For each authenticated request, calculate `X-Device-Signature` as lowercase
hex HMAC-SHA256 using the registered `device_key` over
`<METHOD>:<PATH>:<TIMESTAMP>`. For the request above, sign
`GET:/v1/accounts:<TIMESTAMP>`. There is no separate device-ID header; the
device ID is carried in the access token.

List an account's entries. `limit` defaults to 20 and is clamped to 1–100;
`offset` defaults to 0. The signature covers the path, not the query string:

```json
{
  "method": "GET",
  "url": "http://localhost:8080/v1/accounts/<ACCOUNT_ID>/entries?limit=20&offset=0",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>"
  },
  "body": null
}
```

Sign `GET:/v1/accounts/<ACCOUNT_ID>/entries:<TIMESTAMP>`.

## Transfers

`amount_minor` is a positive integer in minor units. Supply exactly one source
(`source_account_id` or `source_category_code`) and exactly one destination
(`destination_account_id`, `destination_handle`, or `destination_category_code`).

- For income, use `source_category_code` (such as `SALARY`) and a user-owned
  `destination_account_id`.
- For an expense, use a user-owned `source_account_id` and
  `destination_category_code` (such as `FOOD`).
- For a person-to-person transfer, use a user-owned `source_account_id` and
  either the recipient's `destination_handle` or `destination_account_id`.

Transfers and reversals require an `Idempotency-Key` header (1–128 characters).
The API replays a completed response for the same user, key, and request body
for 24 hours. Use a new key when submitting a different operation.

For example, Yaak's request settings for an expense can be:

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/transfers",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "53b8c5bb-dac2-4226-8175-2d229823c444"
  },
  "body": {
    "source_account_id": "<SOURCE_ACCOUNT_UUID>",
    "destination_category_code": "FOOD",
    "amount_minor": 85000,
    "currency": "KES",
    "reference": "Java House lunch",
    "pin": "<TRANSACTION_PIN>"
  }
}
```

Sign `POST:/v1/transfers:<TIMESTAMP>`. Use the same key only when retrying
the identical request; generate a new key for a new transfer.

For a reversal, include an `Idempotency-Key` and sign the concrete transaction
path:

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/transfers/<TRANSACTION_UUID>/reverse",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "f59b0655-250c-4260-b95e-c1cb0013a7af"
  },
  "body": {
    "pin": "<TRANSACTION_PIN>",
    "reason": "Duplicate payment"
  }
}
```

Sign `POST:/v1/transfers/<TRANSACTION_UUID>/reverse:<TIMESTAMP>`.

## CORS

The development server allows browser requests from `http://localhost:4200`.
Preflight requests allow `GET` and `POST` with `Authorization`, `Content-Type`,
and `Idempotency-Key` headers.
