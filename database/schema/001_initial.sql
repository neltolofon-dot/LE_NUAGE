-- Nimbus — schéma SQLite initial (migration 001).
-- Propriétaires des connexions (jamais partagées entre modules) :
--   api.sqlite    -> nimbus-api   (nonces, idempotence, limitation de débit)
--   iam.sqlite    -> Nel F5       (locataires, utilisateurs, rôles, politiques, sessions)
--   engine.sqlite -> Steve F1-F4/F11 (hôtes, ressources, réseaux, déploiements, pannes)
--   audit.sqlite  -> Nel F9       (journal chaîné, anomalies)
--   billing.sqlite-> Nel F10      (mesure, quotas, factures)
--   secrets.sqlite-> Nel F8       (coffres, versions, clés enveloppées)
-- Identifiants : texte hexadécimal de 128 bits. Temps : INTEGER (Tick, ms simulées).
-- ARGENT : INTEGER uniquement (plus petite unité). Aucun REAL.

PRAGMA journal_mode=WAL;
PRAGMA foreign_keys=ON;

CREATE TABLE IF NOT EXISTS migrations (
    version        INTEGER PRIMARY KEY,
    name           TEXT NOT NULL,
    applied_at     INTEGER NOT NULL,
    checksum       TEXT NOT NULL
);

-- ---------------------------------------------------------------- IAM (F5)
CREATE TABLE IF NOT EXISTS tenants (
    id             TEXT PRIMARY KEY,
    name           TEXT NOT NULL,
    created_at     INTEGER NOT NULL,
    active         INTEGER NOT NULL DEFAULT 1 CHECK(active IN (0,1))
);

CREATE TABLE IF NOT EXISTS projects (
    id             TEXT PRIMARY KEY,
    tenant_id      TEXT NOT NULL REFERENCES tenants(id),
    name           TEXT NOT NULL,
    created_at     INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_projects_tenant ON projects(tenant_id);

CREATE TABLE IF NOT EXISTS users (
    id             TEXT PRIMARY KEY,
    tenant_id      TEXT NOT NULL REFERENCES tenants(id),
    display_name   TEXT NOT NULL,
    secret_ref     TEXT NOT NULL,       -- référence vers secrets.sqlite, JAMAIS le secret
    active         INTEGER NOT NULL DEFAULT 1 CHECK(active IN (0,1)),
    last_login_at  INTEGER
);
CREATE INDEX IF NOT EXISTS idx_users_tenant ON users(tenant_id);

CREATE TABLE IF NOT EXISTS groups (
    id             TEXT PRIMARY KEY,
    tenant_id      TEXT NOT NULL REFERENCES tenants(id),
    name           TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS group_members (
    group_id       TEXT NOT NULL REFERENCES groups(id),
    user_id        TEXT NOT NULL REFERENCES users(id),
    PRIMARY KEY (group_id, user_id)
);

CREATE TABLE IF NOT EXISTS roles (
    id             TEXT PRIMARY KEY,
    tenant_id      TEXT NOT NULL REFERENCES tenants(id),
    name           TEXT NOT NULL,
    description    TEXT NOT NULL DEFAULT '',
    max_actions    TEXT NOT NULL DEFAULT '[]',   -- JSON, plafond de permissions
    max_cpu_milli  INTEGER NOT NULL DEFAULT 0,
    max_ram_mib    INTEGER NOT NULL DEFAULT 0,
    max_spend      INTEGER NOT NULL DEFAULT 0    -- entier
);

CREATE TABLE IF NOT EXISTS user_roles (
    user_id        TEXT NOT NULL REFERENCES users(id),
    role_id        TEXT NOT NULL REFERENCES roles(id),
    tenant_id      TEXT NOT NULL REFERENCES tenants(id),
    PRIMARY KEY (user_id, role_id)
);

CREATE TABLE IF NOT EXISTS policies (
    id             TEXT PRIMARY KEY,
    tenant_id      TEXT NOT NULL REFERENCES tenants(id),
    name           TEXT NOT NULL,
    document       TEXT NOT NULL,      -- JSON canonique validé avant enregistrement
    version        TEXT NOT NULL,
    created_at     INTEGER NOT NULL,
    updated_at     INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_policies_tenant ON policies(tenant_id);

CREATE TABLE IF NOT EXISTS role_assumptions (
    id             TEXT PRIMARY KEY,
    tenant_id      TEXT NOT NULL REFERENCES tenants(id),
    actor_id       TEXT NOT NULL REFERENCES users(id),
    role_id        TEXT NOT NULL REFERENCES roles(id),
    issued_at      INTEGER NOT NULL,
    expires_at     INTEGER NOT NULL,
    nonce          TEXT NOT NULL UNIQUE,
    revoked        INTEGER NOT NULL DEFAULT 0 CHECK(revoked IN (0,1))
);

CREATE TABLE IF NOT EXISTS sessions (
    id             TEXT PRIMARY KEY,
    tenant_id      TEXT NOT NULL REFERENCES tenants(id),
    actor_id       TEXT NOT NULL REFERENCES users(id),
    issued_at      INTEGER NOT NULL,
    expires_at     INTEGER NOT NULL,
    mfa_verified   INTEGER NOT NULL DEFAULT 0 CHECK(mfa_verified IN (0,1))
);

-- --------------------------------------------------- API / anti-rejeu (F7)
CREATE TABLE IF NOT EXISTS nonces (
    nonce          TEXT NOT NULL,
    tenant_id      TEXT NOT NULL,
    seen_at        INTEGER NOT NULL,
    PRIMARY KEY (tenant_id, nonce)
);

CREATE TABLE IF NOT EXISTS idempotency_keys (
    key            TEXT NOT NULL,
    tenant_id      TEXT NOT NULL,
    resource_id    TEXT NOT NULL,
    created_at     INTEGER NOT NULL,
    PRIMARY KEY (tenant_id, key)
);

CREATE TABLE IF NOT EXISTS rate_limits (
    tenant_id      TEXT PRIMARY KEY,
    tokens         INTEGER NOT NULL,
    replenished_at INTEGER NOT NULL
);

-- ------------------------------------------------ Moteur cloud (F1-F4, F11)
CREATE TABLE IF NOT EXISTS hosts (
    id             TEXT PRIMARY KEY,
    tenant_id      TEXT NOT NULL,
    zone           TEXT NOT NULL,
    cpu_milli      INTEGER NOT NULL CHECK(cpu_milli >= 0),
    ram_mib        INTEGER NOT NULL CHECK(ram_mib >= 0),
    storage_mib    INTEGER NOT NULL CHECK(storage_mib >= 0),
    observed_state TEXT NOT NULL,
    desired_state  TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS resources (
    id             TEXT PRIMARY KEY,
    tenant_id      TEXT NOT NULL,
    project_id     TEXT,
    kind           TEXT NOT NULL,
    name           TEXT NOT NULL,
    host_id        TEXT,
    created_at     INTEGER NOT NULL,
    updated_at     INTEGER NOT NULL
);
CREATE INDEX IF NOT EXISTS idx_resources_tenant_kind ON resources(tenant_id, kind);

CREATE TABLE IF NOT EXISTS resource_specs (
    resource_id    TEXT PRIMARY KEY REFERENCES resources(id),
    desired_state  TEXT NOT NULL,
    image          TEXT NOT NULL DEFAULT '',
    template_name  TEXT NOT NULL DEFAULT '',
    zone           TEXT NOT NULL DEFAULT '',
    cpu_milli      INTEGER NOT NULL DEFAULT 0,
    ram_mib        INTEGER NOT NULL DEFAULT 0,
    storage_mib    INTEGER NOT NULL DEFAULT 0,
    tags           TEXT NOT NULL DEFAULT '{}',
    affinity       TEXT NOT NULL DEFAULT '[]',
    anti_affinity  TEXT NOT NULL DEFAULT '[]',
    priority       INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS resource_status (
    resource_id    TEXT PRIMARY KEY REFERENCES resources(id),
    observed_state TEXT NOT NULL,
    since          INTEGER NOT NULL,
    detail         TEXT NOT NULL DEFAULT '',
    history        TEXT NOT NULL DEFAULT '[]'
);

CREATE TABLE IF NOT EXISTS networks (
    id             TEXT PRIMARY KEY REFERENCES resources(id),
    tenant_id      TEXT NOT NULL,
    cidr           TEXT NOT NULL,
    zone           TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS subnets (
    id             TEXT PRIMARY KEY,
    network_id     TEXT NOT NULL REFERENCES networks(id),
    cidr           TEXT NOT NULL,
    tenant_id      TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS ip_allocations (
    address        TEXT NOT NULL,
    network_id     TEXT NOT NULL REFERENCES networks(id),
    tenant_id      TEXT NOT NULL,
    owner_id       TEXT NOT NULL,
    reserved_until INTEGER NOT NULL DEFAULT 0,
    reserved       INTEGER NOT NULL DEFAULT 0 CHECK(reserved IN (0,1)),
    PRIMARY KEY (network_id, address)
);

CREATE TABLE IF NOT EXISTS security_groups (
    id             TEXT PRIMARY KEY REFERENCES resources(id),
    tenant_id      TEXT NOT NULL,
    name           TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS security_group_rules (
    id             INTEGER PRIMARY KEY AUTOINCREMENT,
    group_id       TEXT NOT NULL REFERENCES security_groups(id),
    ingress        INTEGER NOT NULL CHECK(ingress IN (0,1)),
    protocol       TEXT NOT NULL,
    port_from      INTEGER NOT NULL DEFAULT 0,
    port_to        INTEGER NOT NULL DEFAULT 0,
    cidr           TEXT NOT NULL,
    stateful       INTEGER NOT NULL DEFAULT 1 CHECK(stateful IN (0,1))
);

CREATE TABLE IF NOT EXISTS volumes (
    id             TEXT PRIMARY KEY REFERENCES resources(id),
    tenant_id      TEXT NOT NULL,
    size_mib       INTEGER NOT NULL CHECK(size_mib >= 0)
);

CREATE TABLE IF NOT EXISTS deployments (
    id             TEXT PRIMARY KEY REFERENCES resources(id),
    tenant_id      TEXT NOT NULL,
    desired_instances  INTEGER NOT NULL DEFAULT 0,
    healthy_instances  INTEGER NOT NULL DEFAULT 0,
    wave           INTEGER NOT NULL DEFAULT 0,
    rollback       INTEGER NOT NULL DEFAULT 0 CHECK(rollback IN (0,1))
);

CREATE TABLE IF NOT EXISTS placements (
    id             INTEGER PRIMARY KEY AUTOINCREMENT,
    resource_id    TEXT NOT NULL,
    host_id        TEXT NOT NULL,
    tenant_id      TEXT NOT NULL,
    strategy       TEXT NOT NULL,
    explanation    TEXT NOT NULL,
    at             INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS chaos_events (
    id             INTEGER PRIMARY KEY AUTOINCREMENT,
    at             INTEGER NOT NULL,
    kind           TEXT NOT NULL,
    subject        TEXT NOT NULL,
    seed           INTEGER NOT NULL,
    detail         TEXT NOT NULL DEFAULT ''
);

-- ------------------------------------------------------ Audit (F9)
CREATE TABLE IF NOT EXISTS audit_log (
    sequence       INTEGER PRIMARY KEY,
    at             INTEGER NOT NULL,
    tenant_id      TEXT,
    actor_id       TEXT,
    method         TEXT NOT NULL,
    path           TEXT NOT NULL,
    origin         TEXT NOT NULL,
    result         TEXT NOT NULL,
    policy_id      TEXT NOT NULL DEFAULT '',
    request_hash   TEXT NOT NULL,
    previous_hash  TEXT NOT NULL,
    hash           TEXT NOT NULL UNIQUE
);

CREATE TABLE IF NOT EXISTS anomalies (
    id             INTEGER PRIMARY KEY AUTOINCREMENT,
    at             INTEGER NOT NULL,
    tenant_id      TEXT,
    kind           TEXT NOT NULL,
    origin         TEXT NOT NULL,
    detail         TEXT NOT NULL,
    confidence     INTEGER NOT NULL DEFAULT 0
);

-- ------------------------------------------- Mesure / quotas / facturation (F10)
CREATE TABLE IF NOT EXISTS usage_events (
    sequence       INTEGER PRIMARY KEY AUTOINCREMENT,
    period_start   INTEGER NOT NULL,
    period_end     INTEGER NOT NULL,
    tenant_id      TEXT NOT NULL,
    resource_id    TEXT NOT NULL,
    template_name  TEXT NOT NULL,
    cpu_seconds    INTEGER NOT NULL DEFAULT 0,
    storage_mib_seconds INTEGER NOT NULL DEFAULT 0,
    traffic_mib    INTEGER NOT NULL DEFAULT 0
);
CREATE INDEX IF NOT EXISTS idx_usage_tenant_period ON usage_events(tenant_id, period_start, period_end);

CREATE TABLE IF NOT EXISTS quotas (
    tenant_id      TEXT PRIMARY KEY,
    max_vms        INTEGER NOT NULL DEFAULT 0,
    max_cpu_milli  INTEGER NOT NULL DEFAULT 0,
    max_ram_mib    INTEGER NOT NULL DEFAULT 0,
    max_storage_mib INTEGER NOT NULL DEFAULT 0,
    max_networks   INTEGER NOT NULL DEFAULT 0,
    soft_spend     INTEGER NOT NULL DEFAULT 0,
    hard_spend     INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS invoices (
    id             INTEGER PRIMARY KEY AUTOINCREMENT,
    tenant_id      TEXT NOT NULL,
    period_start   INTEGER NOT NULL,
    period_end     INTEGER NOT NULL,
    subtotal       INTEGER NOT NULL,
    tax            INTEGER NOT NULL,
    total          INTEGER NOT NULL,
    digest         TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS invoice_lines (
    id             INTEGER PRIMARY KEY AUTOINCREMENT,
    invoice_id     INTEGER NOT NULL REFERENCES invoices(id),
    label          TEXT NOT NULL,
    quantity       INTEGER NOT NULL,
    unit_price     INTEGER NOT NULL,
    amount         INTEGER NOT NULL
);

-- ------------------------------------------------------ Secrets (F8)
CREATE TABLE IF NOT EXISTS tenant_keys (
    tenant_id      TEXT PRIMARY KEY,
    wrapped_key    TEXT NOT NULL,      -- clé du locataire enveloppée par la clé maître
    wrap_nonce     TEXT NOT NULL,
    created_at     INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS secrets (
    id             TEXT PRIMARY KEY,
    tenant_id      TEXT NOT NULL,
    name           TEXT NOT NULL,
    current_version INTEGER NOT NULL DEFAULT 0,
    created_at     INTEGER NOT NULL,
    rotated_at     INTEGER NOT NULL,
    UNIQUE (tenant_id, name)
);

CREATE TABLE IF NOT EXISTS secret_versions (
    secret_id      TEXT NOT NULL REFERENCES secrets(id),
    version        INTEGER NOT NULL,
    ciphertext     TEXT NOT NULL,      -- AES-256-GCM, jamais de clair
    nonce          TEXT NOT NULL,
    tag            TEXT NOT NULL,
    created_at     INTEGER NOT NULL,
    active         INTEGER NOT NULL DEFAULT 0 CHECK(active IN (0,1)),
    PRIMARY KEY (secret_id, version)
);

INSERT OR IGNORE INTO migrations(version, name, applied_at, checksum)
VALUES (1, '001_initial', 0, 'pending');
