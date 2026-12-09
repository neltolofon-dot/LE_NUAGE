-- AuditLog initializes these tables atomically only in a new journal.
-- No key material is stored. Checkpoint signatures require the external key.
-- The checkpoint also authenticates the ordered digest of all anomaly rows;
-- actor-origin baselines are derived directly from verified audit_events.
-- Whole-database rollback needs an external freshness anchor to detect.
CREATE TABLE audit_events (
 sequence INTEGER PRIMARY KEY, at INTEGER NOT NULL,
 tenant TEXT NOT NULL, actor TEXT NOT NULL, method TEXT NOT NULL,
 path TEXT NOT NULL, host TEXT NOT NULL, port INTEGER NOT NULL,
 result INTEGER NOT NULL, policyId TEXT NOT NULL, requestHash TEXT NOT NULL,
 previousHash TEXT NOT NULL, hash TEXT NOT NULL
);
CREATE INDEX audit_detection ON audit_events(tenant,host,at,result);
CREATE INDEX audit_query ON audit_events(tenant,at,sequence);
CREATE TABLE audit_head (
 singleton INTEGER PRIMARY KEY CHECK(singleton=1),
 count INTEGER NOT NULL, lastHash TEXT NOT NULL, signature TEXT NOT NULL
);
CREATE TABLE audit_anomalies (
 eventSequence INTEGER NOT NULL, kind INTEGER NOT NULL, at INTEGER NOT NULL,
 tenant TEXT NOT NULL, host TEXT NOT NULL, port INTEGER NOT NULL,
 detail TEXT NOT NULL, confidence INTEGER NOT NULL
);
CREATE INDEX audit_anomaly_tenant ON audit_anomalies(tenant,eventSequence);
-- Genesis head must be inserted by AuditLog with an externally supplied key.
