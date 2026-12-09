-- API owns this connection, confined to the server thread.
-- No signing keys, session tokens, or raw request bodies are persisted here.
PRAGMA journal_mode=WAL;
PRAGMA synchronous=FULL;
CREATE TABLE IF NOT EXISTS api_meta(
    id INTEGER PRIMARY KEY CHECK(id=1),
    watermark INTEGER NOT NULL
);
CREATE TABLE IF NOT EXISTS api_nonces(
    principal TEXT NOT NULL,
    nonce TEXT NOT NULL,
    until_tick INTEGER NOT NULL,
    PRIMARY KEY(principal,nonce)
);
CREATE INDEX IF NOT EXISTS api_nonces_expiry ON api_nonces(until_tick);
-- state 0 = pending/uncertain: quarantined forever, never rerun automatically.
-- state 1 = completed and post-effect audit append succeeded.
-- state 2 = credential-free result durable, audit delivery pending; never rerun effect.
-- Fingerprint binds business params and actor, excludes bearer/timestamp/nonce.
CREATE TABLE IF NOT EXISTS api_commands(
    tenant TEXT NOT NULL,
    key TEXT NOT NULL,
    fingerprint BLOB NOT NULL,
    state INTEGER NOT NULL,
    response BLOB,
    PRIMARY KEY(tenant,key)
);
