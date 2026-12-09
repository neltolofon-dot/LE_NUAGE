-- Nimbus engine database, migration 001 (owner: EDJROSSE Steve, F1-F4/F11).
-- Applied inside one transaction by nimbus-f1 EngineDatabase::migrate().
-- Conventions: identifiers are 16-byte BLOBs, times are Tick milliseconds (INTEGER),
-- capacities are integers (milli-cores / MiB), no floating point, no cross-database FK
-- (tenants/projects are references owned by IAM; local *_refs tables are display copies).

CREATE TABLE IF NOT EXISTS schema_migrations (
    version    INTEGER PRIMARY KEY NOT NULL,
    name       TEXT    NOT NULL,
    checksum   TEXT    NOT NULL,
    applied_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS tenant_refs (
    id         BLOB PRIMARY KEY NOT NULL,
    label      TEXT NOT NULL,
    created_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS project_refs (
    id         BLOB PRIMARY KEY NOT NULL,
    tenant_id  BLOB NOT NULL,
    name       TEXT NOT NULL,
    created_at INTEGER NOT NULL,
    UNIQUE (tenant_id, name)
);

CREATE TABLE IF NOT EXISTS hosts (
    id          BLOB PRIMARY KEY NOT NULL,
    zone        TEXT NOT NULL,
    name        TEXT NOT NULL,
    cpu_milli   INTEGER NOT NULL CHECK (cpu_milli >= 0),
    ram_mib     INTEGER NOT NULL CHECK (ram_mib >= 0),
    storage_mib INTEGER NOT NULL CHECK (storage_mib >= 0),
    state       INTEGER NOT NULL DEFAULT 3,
    created_at  INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_hosts_zone ON hosts (zone);

CREATE TABLE IF NOT EXISTS resources (
    id            BLOB PRIMARY KEY NOT NULL,
    tenant_id     BLOB NOT NULL,
    project_id    BLOB,
    deployment_id BLOB,
    kind          INTEGER NOT NULL,
    name          TEXT NOT NULL,
    created_at    INTEGER NOT NULL,
    updated_at    INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_resources_tenant ON resources (tenant_id, kind, id);
CREATE INDEX IF NOT EXISTS idx_resources_project ON resources (tenant_id, project_id);
CREATE INDEX IF NOT EXISTS idx_resources_deployment ON resources (tenant_id, deployment_id);

CREATE TABLE IF NOT EXISTS resource_specs (
    resource_id   BLOB PRIMARY KEY NOT NULL REFERENCES resources (id) ON DELETE CASCADE,
    desired       INTEGER NOT NULL,
    image         TEXT NOT NULL,
    template      TEXT NOT NULL,
    zone          TEXT NOT NULL,
    cpu_milli     INTEGER NOT NULL CHECK (cpu_milli >= 0),
    ram_mib       INTEGER NOT NULL CHECK (ram_mib >= 0),
    storage_mib   INTEGER NOT NULL CHECK (storage_mib >= 0),
    pinned_host   BLOB,
    priority      INTEGER NOT NULL,
    affinity      TEXT NOT NULL,
    anti_affinity TEXT NOT NULL,
    generation    INTEGER NOT NULL DEFAULT 1
);

CREATE TABLE IF NOT EXISTS resource_status (
    resource_id BLOB PRIMARY KEY NOT NULL REFERENCES resources (id) ON DELETE CASCADE,
    observed    INTEGER NOT NULL,
    since       INTEGER NOT NULL,
    detail      TEXT NOT NULL,
    placed_on   BLOB,
    generation  INTEGER NOT NULL DEFAULT 1
);

CREATE INDEX IF NOT EXISTS idx_status_placed ON resource_status (placed_on);

CREATE TABLE IF NOT EXISTS resource_state_history (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    resource_id BLOB NOT NULL REFERENCES resources (id) ON DELETE CASCADE,
    at          INTEGER NOT NULL,
    from_state  INTEGER NOT NULL,
    to_state    INTEGER NOT NULL,
    reason      TEXT NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_history_resource ON resource_state_history (resource_id, at, id);

CREATE TABLE IF NOT EXISTS resource_tags (
    resource_id BLOB NOT NULL REFERENCES resources (id) ON DELETE CASCADE,
    key         TEXT NOT NULL,
    value       TEXT NOT NULL,
    PRIMARY KEY (resource_id, key)
);

CREATE TABLE IF NOT EXISTS networks (
    resource_id BLOB PRIMARY KEY NOT NULL REFERENCES resources (id) ON DELETE CASCADE,
    tenant_id   BLOB NOT NULL,
    cidr        TEXT NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_networks_tenant ON networks (tenant_id);

CREATE TABLE IF NOT EXISTS subnets (
    id         BLOB PRIMARY KEY NOT NULL,
    tenant_id  BLOB NOT NULL,
    network_id BLOB NOT NULL REFERENCES networks (resource_id) ON DELETE CASCADE,
    cidr       TEXT NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_subnets_network ON subnets (network_id);

CREATE TABLE IF NOT EXISTS ip_allocations (
    subnet_id   BLOB NOT NULL REFERENCES subnets (id) ON DELETE CASCADE,
    address     TEXT NOT NULL,
    tenant_id   BLOB NOT NULL,
    resource_id BLOB,
    reserved    INTEGER NOT NULL DEFAULT 0,
    expires_at  INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (subnet_id, address)
);

CREATE INDEX IF NOT EXISTS idx_ip_owner ON ip_allocations (subnet_id, resource_id);

CREATE TABLE IF NOT EXISTS security_groups (
    resource_id BLOB PRIMARY KEY NOT NULL REFERENCES resources (id) ON DELETE CASCADE,
    tenant_id   BLOB NOT NULL,
    network_id  BLOB
);

CREATE TABLE IF NOT EXISTS public_addresses (
    resource_id BLOB PRIMARY KEY NOT NULL REFERENCES resources (id) ON DELETE CASCADE,
    tenant_id   BLOB NOT NULL,
    address     TEXT NOT NULL
);

CREATE UNIQUE INDEX IF NOT EXISTS idx_public_address ON public_addresses (address);

CREATE TABLE IF NOT EXISTS security_group_rules (
    id        INTEGER PRIMARY KEY AUTOINCREMENT,
    group_id  BLOB NOT NULL REFERENCES security_groups (resource_id) ON DELETE CASCADE,
    ingress   INTEGER NOT NULL,
    protocol  TEXT NOT NULL,
    port_from INTEGER NOT NULL CHECK (port_from >= 0 AND port_from <= 65535),
    port_to   INTEGER NOT NULL CHECK (port_to >= 0 AND port_to <= 65535),
    cidr      TEXT NOT NULL,
    stateful  INTEGER NOT NULL DEFAULT 1
);

CREATE INDEX IF NOT EXISTS idx_sg_rules_group ON security_group_rules (group_id);

CREATE TABLE IF NOT EXISTS volumes (
    resource_id BLOB PRIMARY KEY NOT NULL REFERENCES resources (id) ON DELETE CASCADE,
    tenant_id   BLOB NOT NULL,
    size_mib    INTEGER NOT NULL CHECK (size_mib >= 0),
    attached_to BLOB
);

CREATE TABLE IF NOT EXISTS deployments (
    resource_id       BLOB PRIMARY KEY NOT NULL REFERENCES resources (id) ON DELETE CASCADE,
    tenant_id         BLOB NOT NULL,
    desired_instances INTEGER NOT NULL CHECK (desired_instances >= 0),
    min_instances     INTEGER NOT NULL CHECK (min_instances >= 0),
    max_instances     INTEGER NOT NULL CHECK (max_instances >= 0),
    up_threshold      INTEGER NOT NULL,
    down_threshold    INTEGER NOT NULL,
    cooldown_ms       INTEGER NOT NULL CHECK (cooldown_ms >= 0),
    template_name     TEXT NOT NULL,
    version           TEXT NOT NULL,
    previous_version  TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS placements (
    resource_id BLOB PRIMARY KEY NOT NULL,
    tenant_id   BLOB NOT NULL,
    host_id     BLOB NOT NULL,
    strategy    TEXT NOT NULL,
    explanation TEXT NOT NULL,
    priority    INTEGER NOT NULL,
    at          INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS idx_placements_host ON placements (host_id);
CREATE INDEX IF NOT EXISTS idx_placements_tenant ON placements (tenant_id);

CREATE TABLE IF NOT EXISTS chaos_events (
    sequence INTEGER PRIMARY KEY NOT NULL,
    at       INTEGER NOT NULL,
    type     TEXT NOT NULL,
    subject  TEXT NOT NULL,
    detail   TEXT NOT NULL,
    seed     INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS idempotency_keys (
    tenant_id   BLOB NOT NULL,
    key         TEXT NOT NULL,
    fingerprint TEXT NOT NULL,
    resource_id BLOB NOT NULL,
    created_at  INTEGER NOT NULL,
    PRIMARY KEY (tenant_id, key)
);
