-- Slice 4: IOUs, Loans & Bill Splitting

BEGIN;

-- 1. Domain Enums (idempotent creation)
DO $$
BEGIN
    IF NOT EXISTS (SELECT 1 FROM pg_type WHERE typname = 'iou_direction') THEN
        CREATE TYPE iou_direction AS ENUM ('LENT', 'BORROWED');
    END IF;

    IF NOT EXISTS (SELECT 1 FROM pg_type WHERE typname = 'iou_status') THEN
        CREATE TYPE iou_status AS ENUM ('OPEN', 'PARTIALLY_PAID', 'SETTLED', 'WRITTEN_OFF');
    END IF;

    IF NOT EXISTS (SELECT 1 FROM pg_type WHERE typname = 'iou_settlement_mode') THEN
        CREATE TYPE iou_settlement_mode AS ENUM ('WALLET_TRANSFER', 'EXTERNAL_CASH');
    END IF;
END;
$$;

-- 2. Group Bill Splits (parent header for multi-participant splits)
CREATE TABLE IF NOT EXISTS bill_splits (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    creator_user_id UUID NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    paid_from_account_id UUID NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
    title VARCHAR(160) NOT NULL,
    total_minor BIGINT NOT NULL CHECK (total_minor > 0),
    currency CHAR(3) NOT NULL DEFAULT 'KES' CHECK (currency ~ '^[A-Z]{3}$'),
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_bill_splits_creator_created
    ON bill_splits (creator_user_id, created_at DESC);

-- 3. IOUs & Loans (standalone or child allocation of a bill_split)
CREATE TABLE IF NOT EXISTS ious (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    owner_user_id UUID NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    split_id UUID NULL REFERENCES bill_splits(id) ON DELETE RESTRICT,

    -- Counterparty: either an in-app registered user OR an external person name
    counterparty_user_id UUID NULL REFERENCES users(id) ON DELETE RESTRICT,
    external_name VARCHAR(120) NULL,

    direction iou_direction NOT NULL,
    status iou_status NOT NULL DEFAULT 'OPEN',

    title VARCHAR(160) NULL,
    notes TEXT NULL,

    total_minor BIGINT NOT NULL CHECK (total_minor > 0),
    paid_minor BIGINT NOT NULL DEFAULT 0 CHECK (paid_minor >= 0 AND paid_minor <= total_minor),
    currency CHAR(3) NOT NULL DEFAULT 'KES' CHECK (currency ~ '^[A-Z]{3}$'),

    -- Optional short payment link generated when direction = 'LENT'
    payment_link_id UUID NULL REFERENCES payment_links(id) ON DELETE SET NULL,

    due_at TIMESTAMPTZ NULL,
    settled_at TIMESTAMPTZ NULL,
    written_off_at TIMESTAMPTZ NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),

    -- Invariant 1: Exactly one counterparty representation (registered user XOR external name)
    CONSTRAINT chk_ious_counterparty_xor CHECK (
        (counterparty_user_id IS NOT NULL AND external_name IS NULL)
        OR
        (counterparty_user_id IS NULL AND external_name IS NOT NULL AND length(trim(external_name)) > 0)
    ),

    -- Invariant 2: Cannot create an IOU with yourself
    CONSTRAINT chk_ious_no_self_counterparty CHECK (
        counterparty_user_id IS NULL OR counterparty_user_id <> owner_user_id
    ),

    -- Invariant 3: Status strictly aligns with paid_minor
    CONSTRAINT chk_ious_status_balance_invariant CHECK (
        (status = 'OPEN' AND paid_minor = 0)
        OR (status = 'PARTIALLY_PAID' AND paid_minor > 0 AND paid_minor < total_minor)
        OR (status = 'SETTLED' AND paid_minor = total_minor)
        OR (status = 'WRITTEN_OFF' AND paid_minor < total_minor)
    ),

    CONSTRAINT chk_ious_payment_link_lent CHECK (
        payment_link_id IS NULL OR direction = 'LENT'
    )
);

CREATE INDEX IF NOT EXISTS idx_ious_owner_status_created
    ON ious (owner_user_id, status, created_at DESC);

CREATE INDEX IF NOT EXISTS idx_ious_counterparty_status
    ON ious (counterparty_user_id, status)
    WHERE counterparty_user_id IS NOT NULL;

CREATE INDEX IF NOT EXISTS idx_ious_split_id
    ON ious (split_id)
    WHERE split_id IS NOT NULL;

CREATE INDEX IF NOT EXISTS idx_ious_payment_link_id
    ON ious (payment_link_id)
    WHERE payment_link_id IS NOT NULL;

-- 4. IOU Repayments (partial or full settlements tied to ledger transactions or external cash)
CREATE TABLE IF NOT EXISTS iou_repayments (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    iou_id UUID NOT NULL REFERENCES ious(id) ON DELETE RESTRICT,
    recorded_by_user_id UUID NOT NULL REFERENCES users(id) ON DELETE RESTRICT,
    amount_minor BIGINT NOT NULL CHECK (amount_minor > 0),
    currency CHAR(3) NOT NULL DEFAULT 'KES' CHECK (currency ~ '^[A-Z]{3}$'),
    settlement_mode iou_settlement_mode NOT NULL,

    -- Populated when settlement_mode = 'WALLET_TRANSFER' (or when an external cash account entry is posted)
    ledger_transaction_id UUID NULL REFERENCES ledger_transactions(id) ON DELETE RESTRICT,
    external_reference VARCHAR(160) NULL,

    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),

    CONSTRAINT chk_repayment_wallet_tx_required CHECK (
        settlement_mode <> 'WALLET_TRANSFER' OR ledger_transaction_id IS NOT NULL
    )
);

CREATE INDEX IF NOT EXISTS idx_iou_repayments_iou_created
    ON iou_repayments (iou_id, created_at ASC);

CREATE UNIQUE INDEX IF NOT EXISTS uq_iou_repayments_ledger_tx
    ON iou_repayments (ledger_transaction_id)
    WHERE ledger_transaction_id IS NOT NULL;

CREATE OR REPLACE FUNCTION verify_iou_repayment_wallet_transaction()
RETURNS TRIGGER AS $$
DECLARE
    transaction_status TEXT;
BEGIN
    IF NEW.settlement_mode = 'WALLET_TRANSFER' THEN
        SELECT status
        INTO transaction_status
        FROM ledger_transactions
        WHERE id = NEW.ledger_transaction_id;

        IF transaction_status IS DISTINCT FROM 'POSTED' THEN
            RAISE EXCEPTION 'Wallet repayment must reference a posted ledger transaction';
        END IF;
    END IF;

    RETURN NEW;
END;
$$ LANGUAGE plpgsql;

DROP TRIGGER IF EXISTS trg_verify_iou_repayment_wallet_transaction ON iou_repayments;
CREATE TRIGGER trg_verify_iou_repayment_wallet_transaction
    BEFORE INSERT OR UPDATE OF settlement_mode, ledger_transaction_id ON iou_repayments
    FOR EACH ROW EXECUTE FUNCTION verify_iou_repayment_wallet_transaction();

CREATE OR REPLACE FUNCTION prevent_reversing_iou_repayment_transaction()
RETURNS TRIGGER AS $$
BEGIN
    IF NEW.status <> 'POSTED' AND EXISTS (
        SELECT 1
        FROM iou_repayments
        WHERE ledger_transaction_id = NEW.id
          AND settlement_mode = 'WALLET_TRANSFER'
    ) THEN
        RAISE EXCEPTION 'Cannot reverse a ledger transaction used for an IOU repayment';
    END IF;

    RETURN NEW;
END;
$$ LANGUAGE plpgsql;

DROP TRIGGER IF EXISTS trg_prevent_reversing_iou_repayment_transaction ON ledger_transactions;
CREATE TRIGGER trg_prevent_reversing_iou_repayment_transaction
    BEFORE UPDATE OF status ON ledger_transactions
    FOR EACH ROW EXECUTE FUNCTION prevent_reversing_iou_repayment_transaction();

COMMIT;
