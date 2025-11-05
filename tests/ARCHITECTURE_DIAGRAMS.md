# Architecture & Flow Diagrams

## System Architecture

```
┌─────────────────────────────────────────────────────────────────┐
│                    LangOS Document Collaboration                 │
└─────────────────────────────────────────────────────────────────┘

    ┌──────────┐         ┌──────────┐         ┌──────────┐
    │ Client 1 │         │ Client 2 │         │ Client N │
    │ (alice)  │         │  (bob)   │         │ (user)   │
    └────┬─────┘         └────┬─────┘         └────┬─────┘
         │                    │                     │
         │    JSON/TCP        │                     │
         │    Port 9000       │                     │
         └────────┬───────────┴─────────────────────┘
                  │
                  ▼
         ┌────────────────┐
         │  Name Server   │  ← Person B Implementation
         │  (Coordinator) │
         │                │  • File routing
         │  - Users       │  • Access control
         │  - Files       │  • Metadata storage
         │  - Access List │  • Logging
         │  - Hash Table  │  • Efficient lookup
         └────────┬───────┘
                  │
         Register │ & Forward
                  │
         ┌────────┴────────────────────────┐
         │                                  │
         ▼                                  ▼
  ┌─────────────┐                   ┌─────────────┐
  │ Storage     │                   │ Storage     │  ← Person A
  │ Server 1    │                   │ Server 2    │     Implementation
  │             │                   │             │
  │ Port 9100   │                   │ Port 9101   │
  └──────┬──────┘                   └──────┬──────┘
         │                                  │
         │  Direct TCP for data transfer    │
         │  (after getting SS info from NM) │
         └──────────────┬───────────────────┘
                        │
                        │ READ/WRITE/STREAM/UNDO
                        │
         ┌──────────────┴──────────────┐
         │                             │
         ▼                             ▼
    ┌──────────┐                 ┌──────────┐
    │ Client 1 │                 │ Client 2 │
    └──────────┘                 └──────────┘
```

## Data Flow: CREATE Operation

```
Client                 Name Server              Storage Server
  │                         │                         │
  │  1. CREATE test.txt     │                         │
  ├────────────────────────>│                         │
  │     JSON Request        │                         │
  │                         │                         │
  │                         │  2. Assign to SS        │
  │                         │     Store metadata      │
  │                         │                         │
  │                         │  3. Forward CREATE      │
  │                         ├────────────────────────>│
  │                         │                         │
  │                         │  4. ACK                 │
  │                         │<────────────────────────┤
  │                         │                         │
  │  5. Success + SS info   │                         │
  │<────────────────────────┤                         │
  │     {"status":"OK",     │                         │
  │      "ss_ip":"...",     │                         │
  │      "ss_port":9100}    │                         │
  │                         │                         │
```

## Data Flow: READ Operation

```
Client                 Name Server              Storage Server
  │                         │                         │
  │  1. READ test.txt       │                         │
  ├────────────────────────>│                         │
  │                         │                         │
  │                         │  2. Check access        │
  │                         │     Lookup file         │
  │                         │     Find SS location    │
  │                         │                         │
  │  3. Return SS info      │                         │
  │<────────────────────────┤                         │
  │     {"ss_ip":"127.0.0.1",                        │
  │      "ss_port":9100}    │                         │
  │                         │                         │
  │  4. Direct connection   │                         │
  ├─────────────────────────┼────────────────────────>│
  │     READ request        │                         │
  │                         │                         │
  │  5. File content        │                         │
  │<────────────────────────┼─────────────────────────┤
  │     {"content":"..."}   │                         │
  │                         │                         │
```

## Data Flow: WRITE Operation

```
Client                 Name Server              Storage Server
  │                         │                         │
  │  1. WRITE test.txt 0    │                         │
  ├────────────────────────>│                         │
  │                         │                         │
  │                         │  2. Check write access  │
  │                         │     Return SS info      │
  │                         │                         │
  │  3. SS connection info  │                         │
  │<────────────────────────┤                         │
  │                         │                         │
  │  4. WRITE begin         │                         │
  ├─────────────────────────┼────────────────────────>│
  │     (sentence 0)        │                         │
  │                         │                         │
  │                         │                    5. Lock sentence 0
  │                         │                    6. Create swap file
  │                         │                         │
  │  7. LOCKED ACK          │                         │
  │<────────────────────────┼─────────────────────────┤
  │                         │                         │
  │  8. UPDATE word 1 "..."  │                        │
  ├─────────────────────────┼────────────────────────>│
  │                         │                         │
  │  9. UPDATE word 3 "..."  │                        │
  ├─────────────────────────┼────────────────────────>│
  │                         │                         │
  │  10. ETIRW (commit)     │                         │
  ├─────────────────────────┼────────────────────────>│
  │                         │                         │
  │                         │                    11. Apply changes
  │                         │                    12. Unlock sentence
  │                         │                         │
  │  13. WRITE DONE         │                         │
  │<────────────────────────┼─────────────────────────┤
  │                         │                         │
```

## Access Control Flow

```
┌─────────────────────────────────────────────────────┐
│              File Access Decision Tree              │
└─────────────────────────────────────────────────────┘

                    User requests file operation
                              │
                              ▼
                    ┌─────────────────┐
                    │ File exists?    │
                    └────┬────────────┘
                         │
                    YES ─┤        NO → Return FILE_NOT_FOUND
                         │
                         ▼
                    ┌─────────────────┐
                    │ User is owner?  │
                    └────┬────────────┘
                         │
                    YES ─┤─→ ALLOW (full access)
                         │
                    NO   │
                         ▼
                    ┌─────────────────┐
                    │ Check access    │
                    │ list for user   │
                    └────┬────────────┘
                         │
                    ┌────┴────┐
                    │         │
              FOUND │         │ NOT FOUND
                    │         │
                    ▼         ▼
            ┌───────────┐  Return
            │ Mode: R/W │  UNAUTHORIZED
            └─────┬─────┘
                  │
        ┌─────────┴─────────┐
        │                   │
    READ op?            WRITE op?
        │                   │
        ▼                   ▼
    R or W?              W only?
        │                   │
    ALLOW               ALLOW/DENY
```

## Name Server Internal Structure

```
┌───────────────────────────────────────────────────┐
│              Name Server Components               │
└───────────────────────────────────────────────────┘

┌─────────────────────────────────────────────────────┐
│  Thread Pool                                        │
│  ┌──────┐  ┌──────┐  ┌──────┐       ┌──────┐      │
│  │Thread│  │Thread│  │Thread│  ...  │Thread│      │
│  │  1   │  │  2   │  │  3   │       │  N   │      │
│  └───┬──┘  └───┬──┘  └───┬──┘       └───┬──┘      │
│      │         │         │               │         │
└──────┼─────────┼─────────┼───────────────┼─────────┘
       │         │         │               │
       └─────────┴─────────┴───────────────┘
                         │
                         ▼
       ┌─────────────────────────────────┐
       │      Mutex-Protected Data       │
       ├─────────────────────────────────┤
       │                                 │
       │  ┌────────────────────────┐    │
       │  │  Hash Table (Files)    │    │
       │  │  Index 0: Node→Node    │    │
       │  │  Index 1: Node→Node    │    │
       │  │  ...                   │    │
       │  │  Index 999: Node       │    │
       │  └────────────────────────┘    │
       │                                 │
       │  ┌────────────────────────┐    │
       │  │  Clients Array         │    │
       │  │  [0]: {username, fd}   │    │
       │  │  [1]: {username, fd}   │    │
       │  │  ...                   │    │
       │  └────────────────────────┘    │
       │                                 │
       │  ┌────────────────────────┐    │
       │  │  Storage Servers       │    │
       │  │  [0]: {ip, ports}      │    │
       │  │  [1]: {ip, ports}      │    │
       │  └────────────────────────┘    │
       │                                 │
       └─────────────────────────────────┘
                         │
                         ▼
       ┌─────────────────────────────────┐
       │      Logging Subsystem          │
       │  (Writes to logs/nm_*.log)      │
       └─────────────────────────────────┘
```

## File Metadata Structure

```
FileMetadata
├── filename: "notes.txt"
├── owner: "alice"
├── ss_ip: "127.0.0.1"
├── ss_port: 9100
├── active: true
├── created_at: timestamp
├── last_modified: timestamp
├── last_accessed: timestamp
├── last_accessed_by: "alice"
└── access_list: → ┌─────────────┐
                    │ AccessEntry │
                    ├─────────────┤
                    │ username: "bob"
                    │ mode: "R"
                    │ next: ─────────→ ┌─────────────┐
                    └─────────────┘    │ AccessEntry │
                                       ├─────────────┤
                                       │ username: "carol"
                                       │ mode: "W"
                                       │ next: NULL
                                       └─────────────┘
```

## Client State Machine

```
┌─────────┐
│  Start  │
└────┬────┘
     │
     ▼
┌──────────────┐
│ Enter        │
│ Username     │
└────┬─────────┘
     │
     ▼
┌──────────────┐       ┌──────────────┐
│ Register     │──────>│ Registration │
│ with NM      │       │ Failed       │
└────┬─────────┘       └──────────────┘
     │                        │
     │ Success                │ Exit
     ▼                        ▼
┌──────────────┐         ┌────────┐
│ Command Loop │         │  End   │
│              │         └────────┘
│ user>        │
└────┬─────────┘
     │
     ├──────> VIEW ──────> Send to NM ──> Display files
     │
     ├──────> CREATE ────> Send to NM ──> Show result
     │
     ├──────> READ ──┬───> Send to NM ──> Get SS info
     │               │
     │               └───> Connect to SS ─> Get content
     │
     ├──────> WRITE ─┬───> Send to NM ──> Get SS info
     │               │
     │               └───> Connect to SS ─> Interactive edit
     │                                      (word_index content)
     │                                      ...
     │                                      ETIRW
     │
     ├──────> DELETE ────> Send to NM ──> Show result
     │
     └──────> exit ──────────────────────> End
```

## Hash Table Collision Resolution

```
Hash Table (example with MAX_FILES = 10)

Index 0:  [Node] -> [Node] -> NULL
          file1     file6
          
Index 1:  NULL

Index 2:  [Node] -> NULL
          file2
          
Index 3:  [Node] -> [Node] -> [Node] -> NULL
          file3     file8     file9
          
Index 4:  NULL

Index 5:  [Node] -> NULL
          file5
          
Index 6:  NULL

Index 7:  [Node] -> NULL
          file7
          
Index 8:  NULL

Index 9:  [Node] -> NULL
          file10

Lookup "file3":
  1. hash("file3") = 3
  2. Go to index 3
  3. Traverse linked list
  4. Compare each node's key
  5. Return when match found
  
  Average: O(1)
  Worst: O(N) if all hash to same index
```

## Logging Flow

```
┌─────────────┐
│  Operation  │
│   Occurs    │
└──────┬──────┘
       │
       ▼
┌──────────────┐
│ log_message()│
│              │
│ Parameters:  │
│ - level      │
│ - message    │
│ - ip         │
│ - port       │
│ - username   │
└──────┬───────┘
       │
       ▼
┌──────────────┐
│ Acquire      │
│ log_mutex    │
└──────┬───────┘
       │
       ▼
┌──────────────┐
│ Format:      │
│ [timestamp]  │
│ [level]      │
│ IP=x.x.x.x   │
│ PORT=xxxx    │
│ USER=xxx     │
│ MSG=xxx      │
└──────┬───────┘
       │
       ▼
┌──────────────┐
│ Write to     │
│ log file     │
└──────┬───────┘
       │
       ▼
┌──────────────┐
│ fflush()     │
└──────┬───────┘
       │
       ▼
┌──────────────┐
│ If ERROR/    │
│ INFO: also   │
│ print to     │
│ console      │
└──────┬───────┘
       │
       ▼
┌──────────────┐
│ Release      │
│ log_mutex    │
└──────────────┘
```

## Network Protocol Layers

```
┌────────────────────────────────────┐
│     Application Layer (JSON)       │
│  {"cmd":"READ","filename":"..."}   │
└────────────────┬───────────────────┘
                 │
                 ▼
┌────────────────────────────────────┐
│     Transport Layer (TCP)          │
│  - Reliable delivery               │
│  - Connection-oriented             │
│  - Port: 9000 (NM), 9100+ (SS)    │
└────────────────┬───────────────────┘
                 │
                 ▼
┌────────────────────────────────────┐
│     Network Layer (IP)             │
│  - Routing                         │
│  - IP: 127.0.0.1 (localhost)      │
└────────────────┬───────────────────┘
                 │
                 ▼
┌────────────────────────────────────┐
│     Link Layer (Ethernet)          │
│  - MAC addressing                  │
│  - Local network                   │
└────────────────────────────────────┘
```

---

These diagrams illustrate the complete architecture and data flows for Person B's implementation!
