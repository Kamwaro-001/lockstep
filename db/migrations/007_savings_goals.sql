-- Slice 7: Savings goals backed 1-to-1 by VAULT ledger accounts

BEGIN;

DO $$
BEGIN
    IF NOT EXISTS (SELECT 1 FROM pg_type WHERE typname = 'goal_status') THEN
        CREATE TYPE goal_status AS ENUM ('ACTIVE', 'COMPLETED', 'CANCELLED');
    END IF;
END
$$;

CREATE TABLE IF NOT EXISTS savings_goals (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id UUID NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    vault_account_id UUID NOT NULL UNIQUE REFERENCES accounts(id) ON DELETE RESTRICT,
    name VARCHAR(120) NOT NULL,
    target_minor BIGINT NOT NULL CHECK (target_minor > 0),
    currency CHAR(3) NOT NULL DEFAULT 'KES' CHECK (currency ~ '^[A-Z]{3}$'),
    target_date DATE NULL,
    status goal_status NOT NULL DEFAULT 'ACTIVE',
    completed_at TIMESTAMPTZ NULL,
    cancelled_at TIMESTAMPTZ NULL,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
);

CREATE INDEX IF NOT EXISTS idx_savings_goals_user_status_created
    ON savings_goals (user_id, status, created_at DESC);

CREATE OR REPLACE FUNCTION sync_savings_goal_status_from_vault()
RETURNS TRIGGER AS $$
BEGIN
    UPDATE savings_goals
    SET status = CASE
            WHEN NEW.balance_minor >= target_minor THEN 'COMPLETED'::goal_status
            ELSE 'ACTIVE'::goal_status
        END,
        completed_at = CASE
            WHEN NEW.balance_minor >= target_minor AND status <> 'COMPLETED'
                THEN NOW()
            ELSE completed_at
        END,
        updated_at = NOW()
    WHERE vault_account_id = NEW.id
      AND status <> 'CANCELLED'
      AND status IS DISTINCT FROM CASE
            WHEN NEW.balance_minor >= target_minor THEN 'COMPLETED'::goal_status
            ELSE 'ACTIVE'::goal_status
        END;
    RETURN NEW;
END;
$$ LANGUAGE plpgsql;

DROP TRIGGER IF EXISTS trg_sync_savings_goal_status_from_vault ON accounts;
CREATE TRIGGER trg_sync_savings_goal_status_from_vault
    AFTER UPDATE OF balance_minor ON accounts
    FOR EACH ROW
    WHEN (OLD.balance_minor IS DISTINCT FROM NEW.balance_minor)
    EXECUTE FUNCTION sync_savings_goal_status_from_vault();

COMMIT;
