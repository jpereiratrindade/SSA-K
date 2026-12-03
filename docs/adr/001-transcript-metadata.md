# ADR-001 — Descriptive transcript metadata

Accepted 2026-12-03, dev profile. Domain state belongs to SSA-K.
GET/POST `/v1/transcripts/{id}/metadata` reads/replaces an owner-scoped
`ssak.transcript-metadata/1` record, separate from immutable transcript v0 and
text reviews. Missing metadata reads as version 0; saves require base_version,
return 409 METADATA_CONFLICT on stale writes and increment version atomically
under the core writer lock. No automatic conflict retry.

Fields: title, project, participants, location (512 UTF-8 bytes each), notes
(8000 bytes), tags (20 unique nonempty strings, 128 bytes each). Declared
participants are context, never voice identity confirmation. Unknown fields,
NUL and invalid types are rejected. Transcript listing adds source summary and
nullable metadata; capabilities advertises transcript_metadata.

Metadata records and dependencies use existing SQLite records, without schema
migration. API backups include them with the archive; restore follows the
existing stopped-instance procedure with credentials provisioned separately.
Deleting a transcript removes metadata and its dependency. All five transcript
exports intentionally retain their existing content and hashes: metadata is
available through its own endpoint, not inserted into research handoffs.
Old kernels cannot serve these fields; keep the newer kernel when rolling back
SSA. Never point an older writer at an archive containing new record kinds
without a separately validated kernel rollback.

Validation 2026-12-03: release build and all 3 CTests pass. SSA offline harness
with real CPU ASR and Chromium passed ACL, UTF-8 limits, concurrent 200/409,
unchanged original/five exports, integrity, restart and deletion. Consumer
records final pinned-SHA rerun and backup/restore evidence separately. F2/F3
and human voice identification remain blocked.
