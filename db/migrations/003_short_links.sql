BEGIN;

CREATE TYPE payment_link_status AS ENUM (
    'ACTIVE',
    'EXHAUSTED',
    'EXPIRED',
    'REVOKED'
);

CREATE TABLE payment_links (
    id                      UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    snowflake_id            BIGINT NOT NULL UNIQUE,
    code                    VARCHAR(16) NOT NULL UNIQUE,
    creator_user_id         UUID NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    destination_account_id  UUID NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
    title                   VARCHAR(120) NOT NULL,
    amount_minor            BIGINT NULL CHECK (amount_minor IS NULL OR amount_minor > 0),
    currency                CHAR(3) NOT NULL CHECK (currency ~ '^[A-Z]{3}$'),
    max_uses                INT NULL CHECK (max_uses IS NULL OR max_uses > 0),
    use_count               INT NOT NULL DEFAULT 0 CHECK (use_count >= 0),
    status                  payment_link_status NOT NULL DEFAULT 'ACTIVE',
    expires_at              TIMESTAMPTZ NOT NULL,
    revoked_at              TIMESTAMPTZ NULL,
    created_at              TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at              TIMESTAMPTZ NOT NULL DEFAULT NOW(),

    CONSTRAINT chk_payment_links_uses CHECK (max_uses IS NULL OR use_count <= max_uses)
);

CREATE INDEX idx_payment_links_creator
    ON payment_links (creator_user_id, created_at DESC);
CREATE INDEX idx_payment_links_active_expires
    ON payment_links (expires_at)
    WHERE status = 'ACTIVE';

CREATE TABLE payment_link_redemptions (
    id                      UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    payment_link_id         UUID NOT NULL REFERENCES payment_links(id) ON DELETE RESTRICT,
    payer_user_id           UUID NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    source_account_id       UUID NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
    transaction_id          UUID NOT NULL UNIQUE REFERENCES ledger_transactions(id) ON DELETE RESTRICT,
    amount_minor            BIGINT NOT NULL CHECK (amount_minor > 0),
    currency                CHAR(3) NOT NULL,
    created_at              TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX idx_link_redemptions_link
    ON payment_link_redemptions (payment_link_id, created_at DESC);

CREATE TABLE payment_link_clicks (
    id                      BIGSERIAL PRIMARY KEY,
    payment_link_id         UUID NOT NULL REFERENCES payment_links(id) ON DELETE CASCADE,
    ip_hash                 CHAR(64) NULL,
    user_agent              TEXT NULL,
    referer                 TEXT NULL,
    clicked_at              TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX idx_link_clicks_link_time
    ON payment_link_clicks (payment_link_id, clicked_at DESC);

COMMIT;
