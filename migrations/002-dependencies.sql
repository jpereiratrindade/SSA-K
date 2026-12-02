CREATE TABLE dependencies(child_kind TEXT NOT NULL,child_id TEXT NOT NULL,parent_kind TEXT NOT NULL,parent_id TEXT NOT NULL,PRIMARY KEY(child_kind,child_id,parent_kind,parent_id),FOREIGN KEY(child_kind,child_id) REFERENCES records(kind,id) ON DELETE CASCADE,FOREIGN KEY(parent_kind,parent_id) REFERENCES records(kind,id) ON DELETE RESTRICT);
PRAGMA user_version=2;
