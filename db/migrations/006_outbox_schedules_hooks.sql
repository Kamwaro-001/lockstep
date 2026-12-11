-- migrations/006_outbox_schedules_hooks.sql
-- Slice 6: Transactional Outbox Extensions, Scheduled Transfers & Developer Webhooks

BEGIN;

-- 1. Extend existing outbox_events (created in Slice 2) with safe retry & claiming columns
ALTER TABLE outbox_events
    ADD COLUMN IF NOT EXISTS attempts INT NOT NULL DEFAULT 0 CHECK (attempts >= 0),
    ADD COLUMN IF NOT EXISTS next_attempt_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    ADD COLUMN IF NOT EXISTS claimed_at TIMESTAMPTZ NULL,
    ADD COLUMN IF NOT EXISTS last_error TEXT NULL;

DO $$
BEGIN
    IF EXISTS (
        SELECT 1
        FROM information_schema.columns
        WHERE table_schema = current_schema()
          AND table_name = 'outbox_events'
          AND column_name = 'processed_at'
    ) THEN
        CREATE INDEX IF NOT EXISTS idx_outbox_events_unprocessed_due
            ON outbox_events (next_attempt_at ASC, created_at ASC)
            WHERE processed_at IS NULL;
    ELSIF EXISTS (
        SELECT 1
        FROM information_schema.columns
        WHERE table_schema = current_schema()
          AND table_name = 'outbox_events'
          AND column_name = 'status'
    ) THEN
        CREATE INDEX IF NOT EXISTS idx_outbox_events_unprocessed_due
            ON outbox_events (next_attempt_at ASC, created_at ASC)
            WHERE status = 'PENDING';
    ELSE
        RAISE EXCEPTION 'outbox_events has no recognized completion column';
    END IF;
END
$$;

-- 2. Recurring Scheduled Transfers (/v1/schedules)
DO $$
BEGIN
    IF NOT EXISTS (SELECT 1 FROM pg_type WHERE typname = 'schedule_status') THEN
CREATE TYPE schedule_status AS ENUM ('ACTIVE', 'PAUSED', 'CANCELLED', 'COMPLETED');
END IF;
END
$$;

CREATE TABLE IF NOT EXISTS scheduled_transfers (
                                                   id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id UUID NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    source_account_id UUID NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,

    -- Destination: internal account_id, @recipient_handle, or EXPENSE category_code
    destination_account_id UUID NULL REFERENCES accounts(id) ON DELETE RESTRICT,
    destination_handle VARCHAR(64) NULL,
    destination_category_code VARCHAR(64) NULL,

    amount_minor BIGINT NOT NULL CHECK (amount_minor > 0),
    currency CHAR(3) NOT NULL DEFAULT 'KES' CHECK (currency ~ '^[A-Z]{3}$'),
    reference VARCHAR(160) NULL,

    -- Simple interval in seconds (e.g. 86400 = daily, 604800 = weekly, 2592000 = 30d)
    -- paired with optional cron_expr label for display
    interval_seconds BIGINT NOT NULL CHECK (interval_seconds >= 60),
    cron_expr VARCHAR(64) NULL,

    status schedule_status NOT NULL DEFAULT 'ACTIVE',
    next_run_at TIMESTAMPTZ NOT NULL,
    last_run_at TIMESTAMPTZ NULL,
    last_transaction_id UUID NULL REFERENCES ledger_transactions(id) ON DELETE SET NULL,
    failure_count INT NOT NULL DEFAULT 0 CHECK (failure_count >= 0),
    last_error TEXT NULL,

    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),

    -- Invariant: Exactly one destination target must be populated
    CONSTRAINT chk_scheduled_transfers_dest_xor CHECK (
    ((destination_account_id IS NOT NULL)::int
    + (destination_handle IS NOT NULL AND length(trim(destination_handle)) > 0)::int
    + (destination_category_code IS NOT NULL AND length(trim(destination_category_code)) > 0)::int) = 1
    )
    );

CREATE INDEX IF NOT EXISTS idx_scheduled_transfers_due
    ON scheduled_transfers (next_run_at ASC)
    WHERE status = 'ACTIVE';

CREATE INDEX IF NOT EXISTS idx_scheduled_transfers_user
    ON scheduled_transfers (user_id, created_at DESC);

-- 3. Developer Outbound Webhooks (/v1/webhooks)
CREATE TABLE IF NOT EXISTS webhook_endpoints (
                                                 id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id UUID NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    target_url TEXT NOT NULL CHECK (target_url ~ '^https?://'),
    -- Subscribed event types, e.g. '{"transfer.settled","link.paid","budget.exceeded"}'
    events TEXT[] NOT NULL CHECK (array_length(events, 1) >= 1),
    -- HMAC-SHA256 signing secret (returned once on creation)
    signing_secret VARCHAR(128) NOT NULL,
    is_active BOOLEAN NOT NULL DEFAULT TRUE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
    );

CREATE INDEX IF NOT EXISTS idx_webhook_endpoints_user_active
    ON webhook_endpoints (user_id)
    WHERE is_active = TRUE;

-- 4. Webhook Delivery Audit & Retry Log
CREATE TABLE IF NOT EXISTS webhook_deliveries (
                                                  id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    webhook_id UUID NOT NULL REFERENCES webhook_endpoints(id) ON DELETE CASCADE,
    outbox_event_id UUID NULL REFERENCES outbox_events(id) ON DELETE SET NULL,
    event_type VARCHAR(64) NOT NULL,
    payload JSONB NOT NULL,
    response_status INT NULL,
    response_body TEXT NULL,
    delivered_at TIMESTAMPTZ NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
    );

CREATE INDEX IF NOT EXISTS idx_webhook_deliveries_webhook_created
    ON webhook_deliveries (webhook_id, created_at DESC);

COMMIT;
