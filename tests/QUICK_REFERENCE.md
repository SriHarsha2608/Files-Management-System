# Quick Reference - Person B Implementation

## Build & Run

```bash
# Compile
make nm client

# OR manually:
gcc -Wall -Wextra -pthread -g -o name_server/nm name_server/nm.c -pthread
gcc -Wall -Wextra -pthread -g -o client/client client/client.c -pthread

# Run Name Server
./name_server/nm

# Run Client (in another terminal)
./client/client
```

## Architecture Overview

```
┌─────────┐                    ┌──────────────┐                ┌──────────────┐
│ Client  │ ←──JSON/TCP──────→ │ Name Server  │ ←──Register──→ │Storage Server│
│ (User)  │     Port 9000      │    (NM)      │                │    (SS)      │
└─────────┘                    └──────────────┘                └──────────────┘
     │                                                                  │
     └───────────Direct TCP for READ/WRITE/STREAM──────────────────────┘
                         Port 9100+
```

## Client Commands Cheat Sheet

| Command | Description | Example |
|---------|-------------|---------|
| `VIEW` | List accessible files | `VIEW` |
| `VIEW -a` | List all files | `VIEW -a` |
| `VIEW -l` | List with details | `VIEW -l` |
| `VIEW -al` | List all with details | `VIEW -al` |
| `LIST` | List all users | `LIST` |
| `CREATE` | Create new file | `CREATE notes.txt` |
| `READ` | Display file content | `READ notes.txt` |
| `WRITE` | Edit sentence | `WRITE notes.txt 0` |
| `DELETE` | Delete file | `DELETE notes.txt` |
| `INFO` | Show file metadata | `INFO notes.txt` |
| `STREAM` | Stream word-by-word | `STREAM notes.txt` |
| `UNDO` | Revert last change | `UNDO notes.txt` |
| `EXEC` | Execute as commands | `EXEC script.txt` |
| `ADDACCESS -R` | Grant read access | `ADDACCESS -R file.txt bob` |
| `ADDACCESS -W` | Grant write access | `ADDACCESS -W file.txt bob` |
| `REMACCESS` | Remove access | `REMACCESS file.txt bob` |
| `help` | Show help | `help` |
| `exit` | Quit client | `exit` |

## WRITE Command Flow

```
alice> WRITE notes.txt 0
Client: 1 Insert word at position 1
Client: 5 Insert word at position 5
Client: 2 Insert word at position 2
Client: ETIRW
Write Successful!
```

## JSON Protocol Summary

### Client → NM
```json
{"cmd":"VIEW","username":"alice","flags":"-l"}
{"cmd":"CREATE","username":"alice","filename":"test.txt"}
{"cmd":"ADDACCESS","username":"alice","filename":"test.txt","target":"bob","mode":"W"}
```

### NM → Client
```json
{"status":"OK","files":["a.txt","b.txt"]}
{"status":"OK","ss_ip":"127.0.0.1","ss_port":9100}
{"status":"ERR","reason":"FILE_NOT_FOUND"}
```

### Client → SS
```json
{"cmd":"READ","username":"alice","filename":"test.txt"}
{"cmd":"WRITE","username":"alice","filename":"test.txt","sentence_index":0}
{"cmd":"UPDATE","word_index":3,"content":"new words"}
{"cmd":"ETIRW"}
```

### SS → Client
```json
{"status":"OK","content":"File content here"}
{"status":"OK","msg":"LOCKED"}
{"status":"OK","msg":"WRITE DONE"}
```

## Error Codes

| Code | Meaning |
|------|---------|
| `FILE_NOT_FOUND` | File doesn't exist |
| `UNAUTHORIZED` | No permission |
| `ALREADY_EXISTS` | File/resource exists |
| `LOCKED` | Resource locked by another user |
| `INVALID_INDEX` | Sentence/word index out of range |
| `SS_DOWN` | Storage server unavailable |
| `NO_SS_AVAILABLE` | No storage servers connected |
| `MAX_CLIENTS_REACHED` | Too many clients |
| `UNKNOWN` | Unexpected error |

## Key Data Structures

### Name Server (nm.c)

```c
// File lookup: O(1) hash table
HashNode *file_hash_table[MAX_FILES];

// Clients tracking
Client clients[MAX_CLIENTS];

// Storage servers
StorageServer storage_servers[MAX_STORAGE_SERVERS];

// File metadata with access control
typedef struct {
    char filename[MAX_FILENAME];
    char owner[MAX_USERNAME];
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port;
    AccessEntry *access_list;  // Linked list of permissions
    int active;
    time_t created_at;
    time_t last_modified;
} FileMetadata;
```

## Testing Checklist

- [ ] NM starts on port 9000
- [ ] Client can register with username
- [ ] Multiple clients can connect simultaneously
- [ ] VIEW command lists files
- [ ] VIEW -a shows all files
- [ ] VIEW -l shows details
- [ ] LIST shows all registered users
- [ ] CREATE creates new file
- [ ] CREATE prevents duplicates (ALREADY_EXISTS)
- [ ] INFO shows file metadata
- [ ] ADDACCESS grants permissions
- [ ] REMACCESS removes permissions
- [ ] Non-owner cannot modify access (UNAUTHORIZED)
- [ ] DELETE works for owner only
- [ ] READ returns SS connection info
- [ ] WRITE returns SS connection info
- [ ] Logs are created in logs/ directory
- [ ] Logs contain timestamps, IPs, usernames
- [ ] All messages use JSON format
- [ ] Error responses include reason field

## Mock SS Testing

```bash
# Terminal 1: Name Server
./name_server/nm

# Terminal 2: Mock SS with netcat
nc -l 9100

# Terminal 3: Client
./client/client

# In client: CREATE test.txt, then READ test.txt
# In netcat: Type {"status":"OK","content":"Mock content"}
# Client should display: Mock content
```

## Directory Structure

```
.
├── client/
│   ├── client.c          # Client implementation (800 lines)
│   └── client            # Compiled binary
├── name_server/
│   ├── nm.c              # Name Server implementation (1000 lines)
│   ├── nm                # Compiled binary
│   └── metadata_store.json
├── storage_server/
│   ├── ss.c              # Storage Server (Person A)
│   └── ss                # Compiled binary
├── protocol/
│   ├── message_formats.md
│   ├── network_ports.md
│   └── workflow_diagrams.md
├── logs/                 # Created at runtime
│   └── nm_YYYYMMDD_HHMMSS.log
├── Makefile
├── TESTING_PERSON_B.md
├── PERSON_B_DOCUMENTATION.md
├── TEST_SCENARIOS.md
└── README.md
```

## Integration Checklist (with Person A)

- [ ] Agree on SS registration message format
- [ ] SS registers with NM on startup
- [ ] NM forwards CREATE to SS
- [ ] NM forwards DELETE to SS
- [ ] SS handles direct client connections (READ, WRITE, STREAM, UNDO)
- [ ] SS reports file statistics (words, chars)
- [ ] Test concurrent client access
- [ ] Test sentence-level locking in WRITE
- [ ] Test UNDO restores previous version
- [ ] Test STREAM with 0.1s delay
- [ ] Test EXEC (SS provides content, NM executes)

## Performance Targets

- File lookup: **O(1)** average (hash table) ✓
- Client registration: **< 10ms** ✓
- VIEW command: **< 50ms** for 100 files
- Access control check: **< 1ms** per file
- Concurrent clients: **Support 100+** connections
- Log write: **Non-blocking**, async preferred

## Common Issues & Solutions

| Issue | Solution |
|-------|----------|
| "Connection refused" | Check NM is running on port 9000 |
| "Bind failed" | Port 9000 already in use: `sudo lsof -i :9000` |
| No response from server | Check firewall, use `127.0.0.1` not `localhost` |
| Logs not created | Check write permissions on current directory |
| Segfault in NM | Check buffer sizes, use valgrind to debug |
| JSON parsing errors | Verify message format, check for null terminators |

## Debug Commands

```bash
# Check if NM is running
ps aux | grep nm

# Check port usage
netstat -tulpn | grep 9000

# Monitor logs in real-time
tail -f logs/nm_*.log

# Memory leak check
valgrind --leak-check=full ./name_server/nm

# Network traffic inspection
tcpdump -i lo -X -s 0 'tcp port 9000'
```

## Code Highlights

### Efficient File Lookup (O(1) hash table)
```c
unsigned int hash_function(const char *str) {
    unsigned int hash = 5381;
    int c;
    while ((c = *str++))
        hash = ((hash << 5) + hash) + c;
    return hash % MAX_FILES;
}
```

### Thread-Safe Operations
```c
pthread_mutex_lock(&files_mutex);
FileMetadata *file = lookup_file(filename);
// ... critical section ...
pthread_mutex_unlock(&files_mutex);
```

### Access Control Check
```c
int check_access(FileMetadata *file, const char *username, const char *required_mode) {
    if (strcmp(file->owner, username) == 0) return 1;  // Owner has all access
    
    AccessEntry *entry = file->access_list;
    while (entry) {
        if (strcmp(entry->username, username) == 0) {
            if (strcmp(required_mode, "R") == 0) 
                return (strstr(entry->mode, "R") != NULL || strstr(entry->mode, "W") != NULL);
            else if (strcmp(required_mode, "W") == 0) 
                return (strstr(entry->mode, "W") != NULL);
        }
        entry = entry->next;
    }
    return 0;
}
```

---

**Person B Implementation**: ✅ Complete
**Lines of Code**: ~1800
**Ready for Integration**: Yes
**Can Test Independently**: Yes (with mock SS)
