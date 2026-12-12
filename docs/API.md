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
| `POST` | `/v1/ious` | Create an IOU | Bearer JWT + device signature + idempotency key |
| `GET` | `/v1/ious` | List IOUs; optionally filter with `?status=OPEN&direction=LENT` | Bearer JWT + device signature |
| `GET` | `/v1/ious/{id}` | Get an IOU | Bearer JWT + device signature |
| `POST` | `/v1/ious/{id}/repay` | Record a wallet or external-cash repayment | Bearer JWT + device signature + idempotency key |
| `POST` | `/v1/ious/{id}/write-off` | Write off an IOU | Bearer JWT + device signature + idempotency key |
| `POST` | `/v1/splits` | Create a bill split and participant IOUs | Bearer JWT + device signature + idempotency key |
| `POST` | `/v1/tags` | Create a custom transaction tag | Bearer JWT + device signature + idempotency key |
| `GET` | `/v1/tags` | List the caller's custom tags | Bearer JWT + device signature |
| `DELETE` | `/v1/tags/{id}` | Delete one of the caller's tags | Bearer JWT + device signature |
| `POST` | `/v1/transfers/{id}/tags` | Attach tags to a transaction | Bearer JWT + device signature + idempotency key |
| `GET` | `/v1/transfers/{id}/tags` | List tags on a transaction | Bearer JWT + device signature |
| `DELETE` | `/v1/transfers/{id}/tags/{tag_id}` | Detach a tag from a transaction | Bearer JWT + device signature |
| `POST` | `/v1/budgets` | Create a monthly category or tag budget | Bearer JWT + device signature + idempotency key |
| `GET` | `/v1/budgets` | List budgets; optionally filter with `?period=YYYY-MM` | Bearer JWT + device signature |
| `GET` | `/v1/budgets/{id}` | Get a budget and its spending progress | Bearer JWT + device signature |
| `DELETE` | `/v1/budgets/{id}` | Delete one of the caller's budgets | Bearer JWT + device signature |
| `POST` | `/v1/goals` | Create a savings goal and dedicated vault | Bearer JWT + device signature + idempotency key |
| `GET` | `/v1/goals` | List goals; optionally filter with `?status=ACTIVE` | Bearer JWT + device signature |
| `GET` | `/v1/goals/{id}` | Get a goal and live savings progress | Bearer JWT + device signature |
| `POST` | `/v1/goals/{id}/contribute` | Transfer funds into a goal vault | Bearer JWT + device signature + PIN + idempotency key |
| `POST` | `/v1/goals/{id}/withdraw` | Transfer funds out of a goal vault | Bearer JWT + device signature + PIN + idempotency key |
| `POST` | `/v1/goals/{id}/cancel` | Cancel a goal after withdrawing its balance | Bearer JWT + device signature + idempotency key |
| `GET` | `/v1/stream` | Receive authenticated server-sent events | Bearer JWT + device signature |
| `POST` | `/v1/webhooks` | Register a webhook endpoint | Bearer JWT + device signature + idempotency key |
| `GET` | `/v1/webhooks` | List the caller's webhook endpoints | Bearer JWT + device signature |
| `DELETE` | `/v1/webhooks/{id}` | Delete one of the caller's webhook endpoints | Bearer JWT + device signature |
| `GET` | `/v1/webhooks/{id}/deliveries` | List recent delivery attempts | Bearer JWT + device signature |
| `POST` | `/v1/schedules` | Create a recurring scheduled transfer | Bearer JWT + device signature + idempotency key |
| `GET` | `/v1/schedules` | List the caller's scheduled transfers | Bearer JWT + device signature |
| `DELETE` | `/v1/schedules/{id}` | Cancel an active or paused schedule | Bearer JWT + device signature |
| `POST` | `/v1/links` | Create a payment link | Bearer JWT + device signature + idempotency key |
| `GET` | `/v1/links` | List the caller's payment links; optionally filter with `?status=ACTIVE` | Bearer JWT + device signature |
| `DELETE` | `/v1/links/{id}` | Revoke one of your payment links | Bearer JWT + device signature |
| `GET` | `/p/{code}` | Resolve a payment link and redirect to checkout | None |
| `GET` | `/p/{code}/info` | Fetch public checkout details for an active payment link | None |
| `POST` | `/p/{code}/pay` | Pay a payment link | Bearer JWT + device signature + idempotency key |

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

## IOUs and bill splits

Amounts are positive integers in minor currency units. `currency` defaults to
`KES`. `direction` is from the owner's perspective: `LENT` means the owner is
the lender; `BORROWED` means the owner borrowed from the counterparty. Provide
exactly one counterparty identifier (`counterparty_handle` or `external_name`).
Timestamps such as `due_at` use ISO 8601 format.

All mutation requests require an `Idempotency-Key` (1–128 characters). Sign
each request using its concrete path, including any IOU ID. Authenticated
requests require `Authorization`, `X-Timestamp`, and `X-Device-Signature` as
described above.

### Create an IOU

`generate_payment_link` defaults to `false` and is valid only for `LENT` IOUs.
If enabled, `destination_account_id` can select an account owned by the caller
with matching currency; otherwise the caller's MAIN account is used.

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/ious",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "aa23e7fd-f8fd-4a55-9fe4-70de6243be14",
    "Content-Type": "application/json"
  },
  "body": {
    "direction": "LENT",
    "counterparty_handle": "@sam",
    "amount_minor": 125000,
    "currency": "KES",
    "title": "Shared rent",
    "notes": "January rent",
    "due_at": "2027-01-15T00:00:00Z",
    "generate_payment_link": true,
    "destination_account_id": "<OWNED_ACCOUNT_UUID>"
  }
}
```

Sign `POST:/v1/ious:<TIMESTAMP>`. The successful response is HTTP 201:

```json
{
  "id": "<IOU_UUID>",
  "owner_user_id": "<OWNER_USER_UUID>",
  "split_id": null,
  "counterparty_user_id": "<COUNTERPARTY_USER_UUID>",
  "external_name": null,
  "direction": "LENT",
  "status": "OPEN",
  "title": "Shared rent",
  "notes": "January rent",
  "total_minor": 125000,
  "paid_minor": 0,
  "remaining_minor": 125000,
  "currency": "KES",
  "payment_link_id": "<PAYMENT_LINK_UUID>",
  "payment_link": {
    "link_id": "<PAYMENT_LINK_UUID>",
    "code": "<LINK_CODE>",
    "short_url": "http://localhost:8080/p/<LINK_CODE>",
    "status": "ACTIVE",
    "expires_at": "2027-01-15T00:00:00+00:00",
    "amount_minor": 125000,
    "currency": "KES"
  },
  "due_at": "2027-01-15T00:00:00+00:00",
  "settled_at": null,
  "written_off_at": null,
  "created_at": "<TIMESTAMP>",
  "updated_at": "<TIMESTAMP>"
}
```

When no payment link is generated, both `payment_link_id` and `payment_link`
are `null`. `GET /v1/ious/{id}` returns this IOU shape, with `payment_link`
currently `null`. Only the owner or registered counterparty can fetch it.

### List IOUs

`status` may be `OPEN`, `PARTIALLY_PAID`, `SETTLED`, or `WRITTEN_OFF`.
`direction` may be `LENT` or `BORROWED`. Both filters are optional:

```json
{
  "method": "GET",
  "url": "http://localhost:8080/v1/ious?status=OPEN&direction=LENT",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>"
  },
  "body": null
}
```

Sign `GET:/v1/ious:<TIMESTAMP>` (the query string is not signed). The HTTP 200
response is an object containing `items`, an array of IOUs in the shape above:

```json
{
  "items": [
    {
      "id": "<IOU_UUID>",
      "owner_user_id": "<OWNER_USER_UUID>",
      "split_id": null,
      "counterparty_user_id": "<COUNTERPARTY_USER_UUID>",
      "external_name": null,
      "direction": "LENT",
      "status": "OPEN",
      "title": "Shared rent",
      "notes": null,
      "total_minor": 125000,
      "paid_minor": 0,
      "remaining_minor": 125000,
      "currency": "KES",
      "payment_link_id": null,
      "payment_link": null,
      "due_at": null,
      "settled_at": null,
      "written_off_at": null,
      "created_at": "<TIMESTAMP>",
      "updated_at": "<TIMESTAMP>"
    }
  ]
}
```

### Record a repayment

For `WALLET_TRANSFER`, only the borrower can initiate payment. Include the
borrower's source account in the body and transaction PIN in the
`X-Transaction-Pin` header. The destination account is optional and defaults
to the lender's MAIN account. For `EXTERNAL_CASH`, only the IOU owner can
record an off-platform payment; no transaction PIN or account is required.

Wallet repayment:

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/ious/<IOU_UUID>/repay",
  "headers": {
    "Authorization": "Bearer <BORROWER_ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "X-Transaction-Pin": "<TRANSACTION_PIN>",
    "Idempotency-Key": "be771b17-857c-4746-a6cb-e63e7f3698ee",
    "Content-Type": "application/json"
  },
  "body": {
    "amount_minor": 25000,
    "settlement_mode": "WALLET_TRANSFER",
    "source_account_id": "<BORROWER_ACCOUNT_UUID>"
  }
}
```

External-cash repayment body:

```json
{
  "amount_minor": 25000,
  "settlement_mode": "EXTERNAL_CASH",
  "external_reference": "Cash received"
}
```

Sign `POST:/v1/ious/<IOU_UUID>/repay:<TIMESTAMP>`. A successful HTTP 200
response includes the updated balance and the created repayment record:

```json
{
  "iou_id": "<IOU_UUID>",
  "total_minor": 50000,
  "paid_minor": 25000,
  "remaining_minor": 25000,
  "currency": "KES",
  "status": "PARTIALLY_PAID",
  "repayment": {
    "id": "<REPAYMENT_UUID>",
    "iou_id": "<IOU_UUID>",
    "recorded_by_user_id": "<BORROWER_USER_UUID>",
    "amount_minor": 25000,
    "currency": "KES",
    "settlement_mode": "WALLET_TRANSFER",
    "ledger_transaction_id": "<LEDGER_TRANSACTION_UUID>",
    "external_reference": null,
    "created_at": "<TIMESTAMP>"
  }
}
```

For `EXTERNAL_CASH`, `ledger_transaction_id` is `null` and
`settlement_mode` is `EXTERNAL_CASH`.

### Write off an IOU

Only the IOU owner can write it off. This endpoint has no JSON body; include
the required idempotency key and sign the concrete path:

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/ious/<IOU_UUID>/write-off",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "b9cd2e92-fb84-4c75-84a8-30321917b20f"
  },
  "body": null
}
```

Sign `POST:/v1/ious/<IOU_UUID>/write-off:<TIMESTAMP>`. HTTP 200 returns the
updated IOU object shape shown above, with `status: "WRITTEN_OFF"` and a
non-null `written_off_at`.

### Create a bill split

The caller must own `paid_from_account_id`, and its currency must match the
split currency. Each participant must have exactly one of `handle` or
`external_name` and a positive `share_minor`. Shares may add up to less than
or equal to `total_minor`; the remainder is the creator's portion. Payment
links are generated by default; set `generate_payment_links` to `false` to
disable them.

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/splits",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "44f59980-ea21-43b4-9aa4-bdd5e8592095",
    "Content-Type": "application/json"
  },
  "body": {
    "title": "Dinner",
    "total_minor": 9000,
    "currency": "KES",
    "paid_from_account_id": "<OWNED_ACCOUNT_UUID>",
    "due_at": "2027-01-15T00:00:00Z",
    "generate_payment_links": true,
    "participants": [
      {
        "handle": "@sam",
        "share_minor": 3000
      },
      {
        "external_name": "Alex",
        "share_minor": 2000
      }
    ]
  }
}
```

Sign `POST:/v1/splits:<TIMESTAMP>`. HTTP 201 returns the split and an
`generated_ious` array containing one IOU object per participant:

```json
{
  "split_id": "<SPLIT_UUID>",
  "title": "Dinner",
  "total_minor": 9000,
  "currency": "KES",
  "paid_from_account_id": "<OWNED_ACCOUNT_UUID>",
  "created_at": "<TIMESTAMP>",
  "generated_ious": [
    {
      "id": "<IOU_UUID>",
      "owner_user_id": "<OWNER_USER_UUID>",
      "split_id": "<SPLIT_UUID>",
      "counterparty_user_id": "<COUNTERPARTY_USER_UUID>",
      "external_name": null,
      "direction": "LENT",
      "status": "OPEN",
      "title": "Dinner",
      "notes": null,
      "total_minor": 3000,
      "paid_minor": 0,
      "remaining_minor": 3000,
      "currency": "KES",
      "payment_link_id": "<PAYMENT_LINK_UUID>",
      "payment_link": {
        "link_id": "<PAYMENT_LINK_UUID>",
        "code": "<LINK_CODE>",
        "short_url": "http://localhost:8080/p/<LINK_CODE>",
        "status": "ACTIVE",
        "expires_at": "2027-01-15T00:00:00+00:00",
        "amount_minor": 3000,
        "currency": "KES"
      },
      "due_at": "2027-01-15T00:00:00+00:00",
      "settled_at": null,
      "written_off_at": null,
      "created_at": "<TIMESTAMP>",
      "updated_at": "<TIMESTAMP>"
    }
  ]
}
```

## Payment links

Creating a link requires a destination account owned by the caller. The link's
currency is inherited from that account. `amount_minor` is optional: omit it to
create an open-amount link, for which the payer must supply an amount when
paying. `max_uses` is optional; omit it for unlimited uses. `expires_in_seconds`
defaults to 86400 and must be between 60 and 31536000. Creation and payment
require an `Idempotency-Key`; the same key can only be reused with the same
request body.

The public resolve endpoint redirects active links with HTTP 302 to
`CHECKOUT_SPA_BASE_URL/pay/{code}`. Missing links return 404, and expired,
exhausted, or revoked links return 410.

Create a fixed-amount link. In Yaak, use the JSON object's `method`, `url`,
`headers`, and `body` values for the request:

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/links",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "c0ccfab8-c122-4c64-bc93-ea6db7d2ca11",
    "Content-Type": "application/json"
  },
  "body": {
    "destination_account_id": "<DESTINATION_ACCOUNT_UUID>",
    "title": "Invoice 1042",
    "amount_minor": 125000,
    "max_uses": 1,
    "expires_in_seconds": 86400
  }
}
```

Sign `POST:/v1/links:<TIMESTAMP>`. The response contains `link_id`, `code`,
`short_url`, `status`, `expires_at`, `currency`, and `amount_minor`.

Resolve a link without authentication; this follows the redirect in clients
that automatically follow HTTP redirects:

```json
{
  "method": "GET",
  "url": "http://localhost:8080/p/<LINK_CODE>",
  "headers": {},
  "body": null
}
```

Fetch the public checkout details without following a redirect. The response
includes `amount_minor: null` for an open-amount link:

```json
{
  "method": "GET",
  "url": "http://localhost:8080/p/<LINK_CODE>/info",
  "headers": {},
  "body": null
}
```

The response contains `code`, `title`, `amount_minor`, `currency`, `status`,
and `expires_at`.

Pay a fixed-amount link. Supply the payer's source account and transaction PIN.
For an open-amount link, include a positive `amount_minor`:

```json
{
  "method": "POST",
  "url": "http://localhost:8080/p/<LINK_CODE>/pay",
  "headers": {
    "Authorization": "Bearer <PAYER_ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "3a0cdd9d-868e-4e16-96e2-7e5df9238468",
    "Content-Type": "application/json"
  },
  "body": {
    "source_account_id": "<PAYER_ACCOUNT_UUID>",
    "pin": "<TRANSACTION_PIN>",
    "amount_minor": 125000
  }
}
```

Sign `POST:/p/<LINK_CODE>/pay:<TIMESTAMP>`. The successful response contains
`transaction_id`, `link_status`, `settled_amount_minor`, `currency`, and
`remaining_uses` (`null` for unlimited-use links).

Revoke a link using its `link_id` (not its short code):

```json
{
  "method": "DELETE",
  "url": "http://localhost:8080/v1/links/<LINK_UUID>",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>"
  },
  "body": null
}
```

Sign `DELETE:/v1/links/<LINK_UUID>:<TIMESTAMP>`. Only the creator can revoke
an active link. A successful response contains `link_id` and `status: REVOKED`.

## Tags and monthly budgets

Tags belong to the authenticated user. Create one with a 1–64 character
`name` and optional `color_hex` (a `#` followed by six hex digits); names are
unique without regard to case. `GET /v1/tags` returns `{ "items": [...] }`.
Deleting a tag also removes its transaction associations and any budgets
scoped to it.

Attach one or more owned tags to a transaction with
`POST /v1/transfers/<TRANSACTION_UUID>/tags` and a JSON body containing
`tag_ids`, an array of tag UUIDs. Include an `Idempotency-Key`. The response
contains `{ "tags": [...] }`. `GET` on the same path lists attached tags;
`DELETE /v1/transfers/<TRANSACTION_UUID>/tags/<TAG_UUID>` detaches one.
Transactions are accessible to their initiator and users who own an account
involved in the transaction.

Create a monthly budget by providing a `period_month` in `YYYY-MM` format, a
positive integer `limit_minor`, and exactly one of `category_code` or `tag_id`.
Category budgets must target an active `EXPENSE` category in the selected
currency. `currency` defaults to `KES`; `alert_thresholds` is an optional
array of positive percentages (default `[80, 100]`). Budget creation requires
an `Idempotency-Key`.

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/budgets",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "fbaed3d7-7d98-4645-8bac-94937f613470",
    "Content-Type": "application/json"
  },
  "body": {
    "category_code": "FOOD",
    "period_month": "2026-12",
    "limit_minor": 250000,
    "currency": "KES",
    "alert_thresholds": [80, 100]
  }
}
```

Sign `POST:/v1/budgets:<TIMESTAMP>`. The response includes the budget fields
plus `spent_minor`, `remaining_minor`, `percent_used`, and `triggered_alerts`.
`GET /v1/budgets?period=2026-12` filters by month; omitting `period` lists all
budgets. The same progress fields are returned by `GET /v1/budgets/<BUDGET_UUID>`.
Budget alerts are recorded once per threshold and budget.

## Scheduled transfers

Create a schedule with a positive `amount_minor`, a source account in the
requested currency, an ISO-8601 `next_run_at`, and exactly one destination:
`destination_account_id`, `destination_handle`, or
`destination_category_code`. `currency` defaults to `KES`,
`interval_seconds` defaults to 86400 and must be at least 60, and `reference`
and `cron_expr` are optional. `cron_expr` is stored for display; executions
are advanced using the fixed `interval_seconds`. Creation requires an
`Idempotency-Key`.

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/schedules",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "98cdf4b7-46be-4c0f-b153-913efdd5e56e",
    "Content-Type": "application/json"
  },
  "body": {
    "source_account_id": "<SOURCE_ACCOUNT_UUID>",
    "destination_handle": "@sam",
    "amount_minor": 125000,
    "currency": "KES",
    "interval_seconds": 86400,
    "next_run_at": "2027-01-15T09:00:00Z",
    "reference": "Monthly rent"
  }
}
```

Sign `POST:/v1/schedules:<TIMESTAMP>`. The response is the created schedule,
including its `id`, destination, interval, status (`ACTIVE`), next/last run
timestamps, last transaction, failure count, and timestamps. `GET
/v1/schedules` returns `{ "schedules": [...] }`. `DELETE
/v1/schedules/<SCHEDULE_UUID>` returns `204`; it cancels only schedules owned
by the caller that are currently `ACTIVE` or `PAUSED`. Invalid requests return
`400`; an unavailable or non-owned source account returns `403`.

Workers claim due rows with `FOR UPDATE SKIP LOCKED` and advance
`next_run_at` at claim time, so concurrent worker calls do not claim the same
row. A failed transfer increments `failure_count`; after three failures the
schedule is paused and `last_error` is recorded. Each execution uses a
deterministic idempotency key and bypasses the interactive PIN check only
inside the trusted worker, because creating the schedule was the user's
authorization.

## Savings goals

Creating a goal provisions a dedicated `VAULT` account and links it to the
goal. `target_minor` must be positive, `currency` defaults to `KES`, and
`target_date` is optional (`YYYY-MM-DD`). Goal balances are read live from the
vault ledger account. The vault is named "Savings goal vault" in the account
list; use `vault_account_id` to identify it.

Create a goal with an idempotency key:

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/goals",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "f40f21fd-6947-4565-86aa-905da63233ca",
    "Content-Type": "application/json"
  },
  "body": {
    "name": "Emergency fund",
    "target_minor": 5000000,
    "currency": "KES",
    "target_date": "2027-12-31"
  }
}
```

Sign `POST:/v1/goals:<TIMESTAMP>`. The response contains `saved_minor`,
`remaining_minor`, and `percent_complete` alongside the goal fields.
`GET /v1/goals?status=ACTIVE` filters by `ACTIVE`, `COMPLETED`, or `CANCELLED`;
omitting `status` lists all goals.

Contributions and withdrawals transfer through the ledger and require both an
`Idempotency-Key` and `X-Transaction-Pin`. Contributions default to the user's
active `MAIN` account in the goal currency; withdrawals default back to that
account. An optional `source_account_id` or `destination_account_id` selects a
different caller-owned active account in the matching currency.

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/goals/<GOAL_UUID>/contribute",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "b86a0d4c-d9c8-46ae-b825-5a15283c3fb8",
    "X-Transaction-Pin": "<TRANSACTION_PIN>",
    "Content-Type": "application/json"
  },
  "body": {
    "amount_minor": 250000
  }
}
```

Sign the concrete request path, for example
`POST:/v1/goals/<GOAL_UUID>/contribute:<TIMESTAMP>`. Reaching the target
automatically marks an active goal `COMPLETED`; withdrawing below target
reopens a completed goal as `ACTIVE`. These transitions also run on all ledger
balance updates, including scheduled transfers into a goal vault. A cancelled goal cannot receive
contributions. To cancel a goal, first withdraw its entire balance, then call
`POST /v1/goals/<GOAL_UUID>/cancel` with an idempotency key and no body.

## Webhooks

Register a target URL and one or more subscriptions from `*`,
`transfer.settled`, `transfer.reversed`, `link.paid`, `budget.exceeded`, and
`iou.settled`. Ledger outbox events also include `transfer.posted`,
`income.posted`, and `expense.posted`. `target_url` must use HTTP or HTTPS.
Creation requires an `Idempotency-Key`.

```json
{
  "method": "POST",
  "url": "http://localhost:8080/v1/webhooks",
  "headers": {
    "Authorization": "Bearer <ACCESS_TOKEN>",
    "X-Timestamp": "<TIMESTAMP>",
    "X-Device-Signature": "<64-character-lowercase-HMAC-hex>",
    "Idempotency-Key": "f68a0ab7-e832-4bf3-b8f0-7856012e6a51",
    "Content-Type": "application/json"
  },
  "body": {
    "target_url": "https://example.com/hooks/lockstep",
    "events": ["transfer.settled", "budget.exceeded"]
  }
}
```

Sign `POST:/v1/webhooks:<TIMESTAMP>`. The `201` response contains the endpoint
and its `signing_secret` (`whsec_...`). Copy this secret when created: it is
omitted from `GET /v1/webhooks` and is not retrievable later. To rotate a lost
secret, delete and recreate the endpoint. The list response is
`{ "webhooks": [...] }`.

Lockstep sends a JSON `POST` with `X-Lockstep-Event`,
`X-Lockstep-Timestamp`, and `X-Lockstep-Signature` headers. The signature is
`t=<unix-seconds>,v1=<hex-HMAC-SHA256>`, where the HMAC key is the signing
secret and the signed bytes are `<timestamp>.<raw request body>`. Receivers
should verify the HMAC and reject timestamps more than five minutes from their
current time to prevent replay. A `2xx` response is recorded as delivered;
the delivery audit stores the response status, at most 500 response-body
characters, and delivery time. `GET /v1/webhooks/<WEBHOOK_UUID>/deliveries`
returns the latest 20 records as `{ "deliveries": [...] }` (the request
payload is not returned). `DELETE /v1/webhooks/<WEBHOOK_UUID>` returns `204`.

## Live events and internal workers

`GET /v1/stream` is an authenticated Server-Sent Events stream. Each frame has
an event name and JSON `data`; the server sends `: ping` heartbeats every 25
seconds. Events include outbox events and generated `budget.exceeded` alerts.
Clients should reconnect if the stream closes.

The internal worker endpoints are intended for a trusted scheduler or local
development only. Configure a strong `WORKER_SECRET`; each request must send
it in `X-Worker-Secret`. There is no built-in authentication fallback when
the secret is unset.

| Method and path | Behavior |
|---|---|
| `POST /internal/workers/outbox/flush` | Claim and process up to 50 due outbox events; returns `claimed`, `processed`, and `failed` counts. |
| `POST /internal/workers/schedules/run` | Claim and run up to 25 due schedules; returns `claimed`, `succeeded`, and `failed` counts. |
| `POST /internal/workers/events/consume` | Consume a supplied event object with `id`, `aggregate_type`, `aggregate_id`, `event_type`, and `payload`. |

The outbox relay retries failed processing with exponential backoff and a
60-second claim visibility timeout. Processing is at-least-once; consumers
should be idempotent. Webhook delivery outcomes are recorded, but a failed
webhook HTTP response is not currently retried independently.

## CORS

The development server allows browser requests from `http://localhost:4200`.
Preflight requests allow `GET`, `POST`, and `DELETE` with `Authorization`,
`Content-Type`, `Idempotency-Key`, `X-Device-Signature`, and `X-Timestamp`
headers, plus `X-Transaction-Pin` for wallet repayments and
`X-Worker-Secret` for internal worker requests.
