# Progress Report — Storage Server (Days 4-7)

## Implemented Features
- **Sentence-Level Locking**: Added a global lock table (`SentenceLock`) so only one client can edit a specific sentence at a time. Locks are automatically released on disconnect or session reset.
- **Session-Based WRITE Workflow**: Introduced per-client `WriteSession` state to manage `WRITE → UPDATE* → ETIRW` sequences, track edited words, and ensure consistent commits.
- **Atomic Commits with Snapshots**: Commits rebuild the full document, save a snapshot of the previous version, and persist via a temporary file to avoid partial writes.
- **UNDO Support**: Restores the latest snapshot when no active locks exist on the target file, returning appropriate error codes (`NO_SNAPSHOT`, `LOCKED`).
- **STREAM Command**: Streams file content word-by-word with a 100ms delay, terminating the sequence with `STOP`.
- **Robust JSON Handling**: Added helpers for parsing command payloads and escaping outbound responses to keep JSON well-formed.

## Testing Summary
- Compiled under WSL with `gcc ss.c -o ss -Wall -Wextra -pedantic`.
- Exercised the protocol flow via `nc localhost 9100`:
  - `READ` baseline file contents.
  - `WRITE` sentence acquisition followed by multiple `UPDATE` calls and `ETIRW` commit.
  - `UNDO` restoration after commit, verifying snapshots.
  - `STREAM` word-by-word output concluding with `STOP`.
  - Cross-client contention test producing `LOCKED` when a second client attempted to `WRITE` the same sentence.

## Next Steps
1. Integrate with Name Server and Client components to align message formats and error handling.
2. Add automated regression tests (scripted TCP sessions or unit tests) to cover the new workflows.
3. Extend logging/metrics for better observability during integration and concurrency testing.
