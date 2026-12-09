ALTER TABLE accounts
    ADD COLUMN IF NOT EXISTS status TEXT NOT NULL DEFAULT 'ACTIVE',
    ADD COLUMN IF NOT EXISTS updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    ADD COLUMN IF NOT EXISTS category_code TEXT;

ALTER TABLE accounts DROP CONSTRAINT IF EXISTS accounts_user_id_type_key;

CREATE UNIQUE INDEX IF NOT EXISTS accounts_main_per_user_idx
    ON accounts (user_id)
    WHERE type = 'MAIN' AND category_code IS NULL;

CREATE UNIQUE INDEX IF NOT EXISTS accounts_category_currency_idx
    ON accounts (category_code, currency)
    WHERE category_code IS NOT NULL;

CREATE TABLE IF NOT EXISTS ledger_transactions (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    type TEXT NOT NULL CHECK (type IN ('TRANSFER', 'INCOME', 'EXPENSE', 'REVERSAL')),
    status TEXT NOT NULL DEFAULT 'POSTED' CHECK (status IN ('POSTED', 'REVERSED')),
    reference TEXT,
    idempotency_key TEXT,
    initiated_by UUID NOT NULL REFERENCES users(id),
    reversed_by_tx_id UUID REFERENCES ledger_transactions(id),
    reversal_reason TEXT,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE UNIQUE INDEX IF NOT EXISTS ledger_transactions_idempotency_idx
    ON ledger_transactions (initiated_by, idempotency_key)
    WHERE idempotency_key IS NOT NULL;

CREATE TABLE IF NOT EXISTS ledger_entries (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    transaction_id UUID NOT NULL REFERENCES ledger_transactions(id),
    account_id UUID NOT NULL REFERENCES accounts(id),
    direction TEXT NOT NULL CHECK (direction IN ('DEBIT', 'CREDIT')),
    amount_minor BIGINT NOT NULL CHECK (amount_minor > 0),
    balance_after_minor BIGINT NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS ledger_entries_account_created_idx
    ON ledger_entries (account_id, created_at DESC);

CREATE INDEX IF NOT EXISTS ledger_entries_transaction_idx
    ON ledger_entries (transaction_id);

CREATE TABLE IF NOT EXISTS outbox_events (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    aggregate_type TEXT NOT NULL,
    aggregate_id UUID NOT NULL,
    event_type TEXT NOT NULL,
    payload JSONB NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    processed_at TIMESTAMPTZ
);

CREATE TABLE IF NOT EXISTS idempotency_records (
    user_id UUID NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    key TEXT NOT NULL,
    request_hash CHAR(64) NOT NULL,
    response_code INTEGER,
    response_body JSONB,
    expires_at TIMESTAMPTZ NOT NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    PRIMARY KEY (user_id, key)
);

CREATE OR REPLACE FUNCTION verify_ledger_transaction_balance()
RETURNS TRIGGER AS $$
DECLARE
    affected_transaction_id UUID;
    entry_count BIGINT;
    debit_total NUMERIC;
    credit_total NUMERIC;
BEGIN
    affected_transaction_id := COALESCE(NEW.transaction_id, OLD.transaction_id);

    SELECT COUNT(*),
           COALESCE(SUM(amount_minor) FILTER (WHERE direction = 'DEBIT'), 0),
           COALESCE(SUM(amount_minor) FILTER (WHERE direction = 'CREDIT'), 0)
    INTO entry_count, debit_total, credit_total
    FROM ledger_entries
    WHERE transaction_id = affected_transaction_id;

    IF entry_count <> 2 OR debit_total <> credit_total THEN
        RAISE EXCEPTION 'Ledger transaction % must contain two balanced entries',
            affected_transaction_id;
    END IF;

    RETURN NULL;
END;
$$ LANGUAGE plpgsql;

DROP TRIGGER IF EXISTS trg_verify_double_entry ON ledger_entries;
CREATE CONSTRAINT TRIGGER trg_verify_double_entry
    AFTER INSERT OR UPDATE OR DELETE ON ledger_entries
    DEFERRABLE INITIALLY DEFERRED
    FOR EACH ROW EXECUTE FUNCTION verify_ledger_transaction_balance();
