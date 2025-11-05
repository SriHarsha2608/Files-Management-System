# Storage Server Enhancements Report

## Scope
This report covers the features implemented for Person A on Days 4-7 of the project plan: sentence-level locking, staged WRITE workflow, UNDO snapshot restore, and STREAM support.

## Key Changes
- **Session-oriented WRITE pipeline**: Added a per-client `WriteSession` structure to track lock ownership, the parsed sentence array, tokenized words, dirty state, and original file content for commit/rollback workflows.
- **Sentence-level locking**: Implemented a global lock table (`SentenceLock`) with acquisition and release helpers to ensure a single client edits a sentence at any time. Locks are automatically released when a client disconnects or a session resets.
- **WRITE begin/update/commit flow**:
  - `WRITE` now validates the filename and sentence index, acquires a lock, splits text into sentences/words, and returns `LOCKED` on success.
  - `UPDATE` applies in-session word replacements or appends using dynamic buffers, marking the session dirty.
  - `ETIRW` (commit) stitches words/sentences back together, snapshots the prior file, writes atomically via a temporary file, and returns `WRITE DONE`.
- **UNDO**: Restores the most recent snapshot if no active locks exist for the target file; returns `NO_SNAPSHOT` or `LOCKED` when appropriate.
- **STREAM**: Streams the file word-by-word with a 0.1s delay, finishing with a `STOP` sentinel. Reuses the new utility to write plain text lines safely.
- **Utilities and safety**:
  - Added JSON parsing helpers (`json_get_string`, `json_get_int`) and escaping for responses to avoid invalid JSON payloads.
  - Introduced dynamic split/join helpers, atomic save routine, and snapshot preservation before commits.
  - Implemented consistent OK/ERR helpers and ensured resources are freed after each session.

## Testing
- Built the storage server under WSL with `gcc ss.c -o ss` (no compilation errors).
- Manual runtime tests are pending integration; recommend exercising WRITE/UPDATE/ETIRW, UNDO, and STREAM commands via the client CLI once available.

## Follow-up Recommendations
1. Harden JSON parsing by migrating to a dedicated library or implementing full escaping in requests.
2. Extend logging and add unit/integration tests (e.g., scripted TCP sessions) to validate concurrency and error-handling paths.
3. Coordinate with Name Server and Client teams to align command payloads and error semantics before full integration.
