-- migrations/005_budgets_and_tags.sql
-- Slice 5: Custom Tags & Monthly Category/Tag Budgets

BEGIN;

-- 1. User-defined Tags (e.g., "Coffee", "Naivasha Trip", "Client Reimbursement")
CREATE TABLE IF NOT EXISTS tags (
                                    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id UUID NOT NULL REFERENCES users(id) ON DELETE CASCADE,
    name VARCHAR(64) NOT NULL,
    color_hex CHAR(7) NOT NULL DEFAULT '#3B82F6' CHECK (color_hex ~ '^#[0-9A-Fa-f]{6}$'),
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW()
    );

-- Case-insensitive uniqueness per user ("Food" and "food" cannot duplicate)
CREATE UNIQUE INDEX IF NOT EXISTS uq_tags_user_lower_name
    ON tags (user_id, lower(trim(name)));

CREATE INDEX IF NOT EXISTS idx_tags_user_created
    ON tags (user_id, created_at DESC);

-- 2. Many-to-Many Join between Ledger Transactions and Tags
CREATE TABLE IF NOT EXISTS transaction_tags (
                                                transaction_id UUID NOT NULL REFERENCES ledger_transactions(id) ON DELETE CASCADE,
    tag_id UUID NOT NULL REFERENCES tags(id) ON DELETE CASCADE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    PRIMARY KEY (transaction_id, tag_id)
    );

CREATE INDEX IF NOT EXISTS idx_transaction_tags_tag_id
    ON transaction_tags (tag_id, transaction_id);

-- 3. Monthly Spending Budgets (scoped to either an EXPENSE category_code OR a user tag_id)
CREATE TABLE IF NOT EXISTS budgets (
                                       id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    user_id UUID NOT NULL REFERENCES users(id) ON DELETE CASCADE,

    -- Target scope: either a system expense category (e.g. 'FOOD', 'TRANSPORT') OR a custom tag
    category_code VARCHAR(64) NULL,
    tag_id UUID NULL REFERENCES tags(id) ON DELETE CASCADE,

    -- Calendar month formatted strictly as 'YYYY-MM' (e.g. '2026-12')
    period_month CHAR(7) NOT NULL CHECK (period_month ~ '^[0-9]{4}-(0[1-9]|1[0-2])$'),

    limit_minor BIGINT NOT NULL CHECK (limit_minor > 0),
    currency CHAR(3) NOT NULL DEFAULT 'KES' CHECK (currency ~ '^[A-Z]{3}$'),

    -- Sorted percentage thresholds that trigger alerts (e.g., '{80,100}')
    alert_thresholds INT[] NOT NULL DEFAULT '{80,100}',

    created_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),

    -- Invariant 1: Budget targets either a category_code OR a tag_id, never both or neither
    CONSTRAINT chk_budgets_target_xor CHECK (
    (category_code IS NOT NULL AND length(trim(category_code)) > 0 AND tag_id IS NULL)
    OR
(category_code IS NULL AND tag_id IS NOT NULL)
    ),

    -- Invariant 2: Threshold percentages must be positive
    CONSTRAINT chk_budgets_thresholds_non_empty CHECK (
                                                          array_length(alert_thresholds, 1) >= 1
    )
    );

-- One budget per user + period_month + category_code
CREATE UNIQUE INDEX IF NOT EXISTS uq_budgets_user_period_category
    ON budgets (user_id, period_month, upper(category_code))
    WHERE category_code IS NOT NULL;

-- One budget per user + period_month + tag_id
CREATE UNIQUE INDEX IF NOT EXISTS uq_budgets_user_period_tag
    ON budgets (user_id, period_month, tag_id)
    WHERE tag_id IS NOT NULL;

CREATE INDEX IF NOT EXISTS idx_budgets_user_period
    ON budgets (user_id, period_month);

-- 4. Fired Budget Alerts (Idempotency log so 80% / 100% alerts fire at most once per budget)
CREATE TABLE IF NOT EXISTS budget_alerts (
                                             id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    budget_id UUID NOT NULL REFERENCES budgets(id) ON DELETE CASCADE,
    threshold_percent INT NOT NULL CHECK (threshold_percent > 0),
    spent_minor_at_trigger BIGINT NOT NULL CHECK (spent_minor_at_trigger >= 0),
    triggered_by_transaction_id UUID NULL REFERENCES ledger_transactions(id) ON DELETE SET NULL,
    triggered_at TIMESTAMPTZ NOT NULL DEFAULT NOW(),
    UNIQUE (budget_id, threshold_percent)
    );

COMMIT;