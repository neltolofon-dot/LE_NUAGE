-- Billing (F10) — owner TOLOFON Nelkaël. Dedicated SQLite: billing.sqlite.
-- All monetary values are INTEGER in the smallest unit. No REAL columns.
PRAGMA journal_mode=WAL;
PRAGMA foreign_keys=ON;

CREATE TABLE IF NOT EXISTS usage_events (
    sequence INTEGER PRIMARY KEY AUTOINCREMENT,
    tenant_id TEXT NOT NULL,
    resource_id TEXT NOT NULL,
    template_name TEXT NOT NULL,
    period_start INTEGER NOT NULL,
    period_end INTEGER NOT NULL,
    cpu_seconds INTEGER NOT NULL CHECK(cpu_seconds >= 0),
    storage_mib_seconds INTEGER NOT NULL CHECK(storage_mib_seconds >= 0),
    traffic_mib INTEGER NOT NULL CHECK(traffic_mib >= 0)
);
CREATE INDEX IF NOT EXISTS idx_usage_tenant_period
    ON usage_events(tenant_id, period_start, period_end);

CREATE TABLE IF NOT EXISTS quotas (
    tenant_id TEXT PRIMARY KEY,
    max_vms INTEGER NOT NULL DEFAULT 0,
    max_cpu_milli INTEGER NOT NULL DEFAULT 0,
    max_ram_mib INTEGER NOT NULL DEFAULT 0,
    max_storage_mib INTEGER NOT NULL DEFAULT 0,
    max_networks INTEGER NOT NULL DEFAULT 0,
    soft_spend INTEGER NOT NULL DEFAULT 0,
    hard_spend INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS invoices (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    tenant_id TEXT NOT NULL,
    period_start INTEGER NOT NULL,
    period_end INTEGER NOT NULL,
    subtotal INTEGER NOT NULL,
    tax INTEGER NOT NULL,
    total INTEGER NOT NULL,
    digest TEXT NOT NULL,
    UNIQUE(tenant_id, period_start, period_end)
);

CREATE TABLE IF NOT EXISTS invoice_lines (
    invoice_id INTEGER NOT NULL REFERENCES invoices(id),
    ordinal INTEGER NOT NULL,
    label TEXT NOT NULL,
    quantity INTEGER NOT NULL,
    unit_price INTEGER NOT NULL,
    amount INTEGER NOT NULL,
    PRIMARY KEY(invoice_id, ordinal)
);
