-- Nimbus billing database, migration 001 (owner: EDJROSSE Steve, F10).
-- Conventions: 16-byte BLOB ids, Tick INTEGER ms, Money/quantities INTEGER 64-bit.
-- No float, no cross-database foreign keys.

CREATE TABLE IF NOT EXISTS schema_migrations (
    version    INTEGER PRIMARY KEY NOT NULL,
    name       TEXT    NOT NULL,
    checksum   TEXT    NOT NULL,
    applied_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS usage_events (
    sequence            INTEGER PRIMARY KEY NOT NULL,
    tenant_id           BLOB    NOT NULL,
    resource_id         BLOB    NOT NULL,
    period_start        INTEGER NOT NULL,
    period_end          INTEGER NOT NULL,
    template_name       TEXT    NOT NULL DEFAULT '',
    cpu_seconds         INTEGER NOT NULL DEFAULT 0,
    storage_mib_seconds INTEGER NOT NULL DEFAULT 0,
    traffic_mib         INTEGER NOT NULL DEFAULT 0,
    recorded_at         INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_usage_events_tenant_period
    ON usage_events (tenant_id, period_start, period_end);

-- Deduplication: one metered sample per tenant/resource/period.
CREATE UNIQUE INDEX IF NOT EXISTS idx_usage_events_dedup
    ON usage_events (tenant_id, resource_id, period_start, period_end);

CREATE TABLE IF NOT EXISTS quotas (
    tenant_id        BLOB PRIMARY KEY NOT NULL,
    max_vms          INTEGER NOT NULL DEFAULT 0,
    max_cpu_milli    INTEGER NOT NULL DEFAULT 0,
    max_ram_mib      INTEGER NOT NULL DEFAULT 0,
    max_storage_mib  INTEGER NOT NULL DEFAULT 0,
    max_networks     INTEGER NOT NULL DEFAULT 0,
    soft_spend_limit INTEGER NOT NULL DEFAULT 0,
    hard_spend_limit INTEGER NOT NULL DEFAULT 0,
    updated_at       INTEGER NOT NULL DEFAULT 0
);

-- Current usage snapshot used by checkQuota(). Updated by the engine/controller
-- when resources are allocated or released (and by syncUsage in tests/tools).
CREATE TABLE IF NOT EXISTS quota_usage (
    tenant_id   BLOB PRIMARY KEY NOT NULL,
    vms         INTEGER NOT NULL DEFAULT 0,
    cpu_milli   INTEGER NOT NULL DEFAULT 0,
    ram_mib     INTEGER NOT NULL DEFAULT 0,
    storage_mib INTEGER NOT NULL DEFAULT 0,
    networks    INTEGER NOT NULL DEFAULT 0,
    spent       INTEGER NOT NULL DEFAULT 0,
    updated_at  INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS invoices (
    id           BLOB PRIMARY KEY NOT NULL,
    tenant_id    BLOB NOT NULL,
    period_start INTEGER NOT NULL,
    period_end   INTEGER NOT NULL,
    subtotal     INTEGER NOT NULL,
    tax          INTEGER NOT NULL,
    total        INTEGER NOT NULL,
    digest       TEXT NOT NULL,
    created_at   INTEGER NOT NULL,
    UNIQUE (tenant_id, period_start, period_end)
);

CREATE TABLE IF NOT EXISTS invoice_lines (
    id          BLOB PRIMARY KEY NOT NULL,
    invoice_id  BLOB NOT NULL,
    label       TEXT NOT NULL,
    quantity    INTEGER NOT NULL,
    unit_price  INTEGER NOT NULL,
    amount      INTEGER NOT NULL,
    line_order  INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_invoice_lines_invoice
    ON invoice_lines (invoice_id, line_order);
