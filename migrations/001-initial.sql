CREATE TABLE records(kind TEXT NOT NULL,id TEXT NOT NULL,owner TEXT NOT NULL,payload TEXT NOT NULL,PRIMARY KEY(kind,id));
CREATE INDEX lookup ON records(kind,owner,id);
CREATE TABLE idempotency(owner TEXT NOT NULL,key TEXT NOT NULL,payload TEXT NOT NULL,job TEXT NOT NULL,PRIMARY KEY(owner,key));
PRAGMA user_version=1;
