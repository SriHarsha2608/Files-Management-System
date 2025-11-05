# Integration TODO List - Person A & Person B

## Pre-Integration Checklist

### Person B (COMPLETE ✅)
- [x] Name Server implementation
- [x] Client implementation
- [x] JSON protocol defined
- [x] Error codes standardized
- [x] Documentation written
- [x] Independent testing done
- [x] Code compiles without errors
- [x] Makefile created

### Person A (In Progress 🔄)
- [ ] Storage Server basic structure
- [ ] File storage implementation
- [ ] Sentence parsing and locking
- [ ] READ operation
- [ ] WRITE operation with sentence locks
- [ ] STREAM operation (word-by-word)
- [ ] UNDO operation
- [ ] CREATE/DELETE handlers
- [ ] Data persistence
- [ ] SS registration with NM

## Integration Meeting Agenda

### 1. Protocol Verification (15 min)
- [ ] Review `protocol/message_formats.md` together
- [ ] Verify all message formats match expectations
- [ ] Agree on any missing fields
- [ ] Confirm error codes are sufficient

### 2. SS Registration (15 min)
- [ ] Test SS registration message format
- [ ] Verify NM correctly stores SS information
- [ ] Test multiple SS registrations
- [ ] Test dynamic SS addition (SS joins after NM start)

Questions to resolve:
- [ ] How should SS report file list? (Simple array or with metadata?)
- [ ] Should SS send periodic heartbeats to NM?
- [ ] What happens if SS disconnects? Should NM mark files unavailable?

### 3. File Operations Routing (20 min)
- [ ] Test CREATE flow: Client → NM → SS → NM → Client
- [ ] Test DELETE flow: Client → NM → SS → NM → Client
- [ ] Verify NM waits for SS ACK before confirming to client
- [ ] Test error handling if SS doesn't respond

Questions to resolve:
- [ ] Should CREATE be synchronous (wait for SS) or async?
- [ ] Timeout values for SS operations?
- [ ] Retry logic if SS fails?

### 4. Direct Client-SS Communication (30 min)
- [ ] Test READ: Client → NM (get info) → SS (get data)
- [ ] Test WRITE: Client → NM → SS (interactive editing)
- [ ] Test STREAM: word-by-word with 0.1s delay
- [ ] Test UNDO: restore previous version
- [ ] Test concurrent reads
- [ ] Test concurrent writes to different sentences
- [ ] Test write to same sentence (should lock)

Questions to resolve:
- [ ] How does SS validate client username?
- [ ] Should SS check permissions or trust NM?
- [ ] What if client disconnects mid-WRITE?

### 5. File Statistics (10 min)
- [ ] How should SS calculate word count?
- [ ] How should SS calculate character count?
- [ ] When should statistics be updated?
- [ ] Should NM cache statistics or query SS each time?

Options:
- [ ] Option A: SS sends stats with each file operation response
- [ ] Option B: NM queries SS when INFO command is issued
- [ ] Option C: SS pushes updates to NM after each modification

### 6. EXEC Command (15 min)
- [ ] Should NM fetch file from SS then execute?
- [ ] Or should SS send file content to NM?
- [ ] Where should execution happen? (NM)
- [ ] How to handle execution errors?
- [ ] Security considerations?

Proposed flow:
```
Client → NM (EXEC request)
NM → SS (get file content)
SS → NM (file content)
NM executes commands
NM → Client (execution output)
```

## Integration Testing Plan

### Phase 1: Basic Connectivity (Day 1)
- [ ] Start NM, verify it listens on port 9000
- [ ] Start SS, verify it registers with NM
- [ ] Check NM logs show SS registration
- [ ] Verify NM stores SS information correctly

### Phase 2: File Creation (Day 2)
- [ ] Client CREATE command
- [ ] NM forwards to SS
- [ ] SS creates file
- [ ] SS sends ACK to NM
- [ ] NM confirms to client
- [ ] Verify file appears in VIEW
- [ ] Verify INFO shows correct metadata

### Phase 3: Read Operations (Day 2-3)
- [ ] Client READ command
- [ ] NM returns SS info
- [ ] Client connects to SS directly
- [ ] SS returns file content
- [ ] Client displays content
- [ ] Test with multiple files
- [ ] Test with large files

### Phase 4: Write Operations (Day 3-4)
- [ ] Client WRITE command
- [ ] SS locks sentence
- [ ] Client sends multiple UPDATEs
- [ ] Client sends ETIRW
- [ ] SS applies changes atomically
- [ ] SS unlocks sentence
- [ ] Verify READ shows updated content

### Phase 5: Concurrent Access (Day 4-5)
- [ ] Multiple clients READ same file simultaneously
- [ ] Multiple clients WRITE to different sentences
- [ ] Two clients try to WRITE same sentence (one should wait/fail)
- [ ] Test sentence locking mechanism
- [ ] Test for race conditions
- [ ] Test for deadlocks

### Phase 6: Advanced Features (Day 5-6)
- [ ] Test STREAM operation
- [ ] Test UNDO operation
- [ ] Test DELETE operation
- [ ] Test access control enforcement
- [ ] Test EXEC operation
- [ ] Test with special characters in filenames
- [ ] Test with large files (>1MB)

### Phase 7: Error Handling (Day 6-7)
- [ ] Test file not found errors
- [ ] Test unauthorized access errors
- [ ] Test invalid sentence index
- [ ] Test SS disconnection during operation
- [ ] Test network timeout scenarios
- [ ] Test corrupted file recovery

### Phase 8: Stress Testing (Day 7-8)
- [ ] 10 concurrent clients
- [ ] 50 concurrent clients
- [ ] 100 files in system
- [ ] 1000 files in system
- [ ] Large file (10MB+) operations
- [ ] Rapid CREATE/DELETE cycles
- [ ] Memory leak testing (valgrind)
- [ ] Performance profiling

## Known Issues to Address

### From Person B (NM + Client)
1. **Metadata Loading**
   - Current: `load_metadata()` not implemented
   - Need: JSON parser to reload on NM restart
   - Priority: Medium
   - Effort: 2-3 hours

2. **SS Forwarding for CREATE/DELETE**
   - Current: NM doesn't actually forward to SS
   - Need: TCP connection, send command, wait for ACK
   - Priority: High
   - Effort: 2-3 hours

3. **File Statistics**
   - Current: Always shows 0 words/chars
   - Need: Get from SS or calculate
   - Priority: Medium
   - Effort: 1-2 hours

4. **EXEC Implementation**
   - Current: Returns placeholder
   - Need: Full fetch → execute → return pipeline
   - Priority: Low
   - Effort: 3-4 hours

5. **Caching**
   - Current: No caching
   - Need: Cache recent file lookups, SS info
   - Priority: Low (optimization)
   - Effort: 2-3 hours

### From Person A (SS) - Expected Issues
1. **Sentence Parsing**
   - Challenge: Handling delimiters (. ! ?) correctly
   - Test cases: "e.g." should be one sentence or three?
   - Priority: High

2. **Concurrent Write Locking**
   - Challenge: Per-sentence locks, not file-level
   - Test: Multiple clients editing different sentences
   - Priority: High

3. **UNDO Snapshot**
   - Challenge: When to create snapshot? After each WRITE?
   - Storage: Keep only last version or multiple?
   - Priority: Medium

4. **Word-by-Word Streaming**
   - Challenge: Timing (exactly 0.1s between words)
   - Challenge: What if client disconnects mid-stream?
   - Priority: Medium

## Integration Workflow

### Step 1: Initial Connection Test
```bash
# Terminal 1: Start NM
./name_server/nm

# Terminal 2: Start SS
./storage_server/ss

# Terminal 3: Check NM logs
tail -f logs/nm_*.log
# Should see: "Storage Server registered: 127.0.0.1:9100"
```

### Step 2: Simple File Operation
```bash
# Terminal 4: Start Client
./client/client
# Username: alice
alice> CREATE test.txt
# Expected: "File Created Successfully!"

# Check SS to see if file was actually created
# Check NM logs for operation flow
```

### Step 3: Read File
```bash
alice> READ test.txt
# Expected: Should display file content from SS
# If fails, check each step:
# - Did NM return SS info?
# - Did client connect to SS?
# - Did SS respond with content?
```

### Step 4: Write File
```bash
alice> WRITE test.txt 0
Client: 1 Hello world
Client: ETIRW
# Expected: "Write Successful!"

alice> READ test.txt
# Expected: "Hello world"
```

### Step 5: Multi-User Test
```bash
# Terminal 5: Second client
./client/client
# Username: bob

# In alice's terminal:
alice> ADDACCESS -W test.txt bob

# In bob's terminal:
bob> READ test.txt
# Should work

bob> WRITE test.txt 0
Client: 3 from bob
Client: ETIRW

# In alice's terminal:
alice> READ test.txt
# Expected: "Hello world from bob"
```

## Debugging Tools

### Network Debugging
```bash
# Monitor NM traffic
sudo tcpdump -i lo -X -s 0 'tcp port 9000'

# Monitor SS traffic
sudo tcpdump -i lo -X -s 0 'tcp port 9100'

# Check who's listening
netstat -tulpn | grep -E '9000|9100'

# Check established connections
netstat -an | grep -E '9000|9100'
```

### Memory Debugging
```bash
# Check for memory leaks in NM
valgrind --leak-check=full --show-leak-kinds=all ./name_server/nm

# Check for memory leaks in SS
valgrind --leak-check=full --show-leak-kinds=all ./storage_server/ss

# Check for memory leaks in Client
valgrind --leak-check=full ./client/client
```

### Log Analysis
```bash
# Watch logs in real-time
tail -f logs/nm_*.log logs/ss_*.log

# Search for errors
grep "ERROR" logs/*.log

# Search for specific file operations
grep "test.txt" logs/nm_*.log

# Count operations
grep "READ operation" logs/nm_*.log | wc -l
```

## Performance Targets

| Metric | Target | How to Measure |
|--------|--------|----------------|
| File lookup | < 1ms | Profile `lookup_file()` |
| CREATE operation | < 50ms | Time from client command to success |
| READ small file (<1KB) | < 100ms | Time from command to display |
| WRITE operation | < 200ms | Time from ETIRW to success |
| Concurrent clients | 100+ | Stress test with multiple clients |
| Files in system | 1000+ | Create many files, test VIEW performance |

## Documentation Tasks

After integration:
- [ ] Update README.md with complete setup instructions
- [ ] Add end-to-end examples with screenshots
- [ ] Document any protocol changes made during integration
- [ ] Create troubleshooting guide
- [ ] Add performance benchmarks
- [ ] Document known limitations
- [ ] Create user manual for clients
- [ ] Create admin manual for NM/SS operators

## Final Testing Checklist

Before declaring "DONE":
- [ ] All 15 user functionalities work
- [ ] All 40 points of system requirements met
- [ ] No memory leaks (valgrind clean)
- [ ] No race conditions
- [ ] All error codes tested
- [ ] Logging is comprehensive
- [ ] Data persists across restarts
- [ ] Concurrent access works correctly
- [ ] Stress test passes (100 clients, 1000 files)
- [ ] Code is well-commented
- [ ] Documentation is complete
- [ ] README has clear instructions
- [ ] Demo video recorded (optional)

## Contact & Communication

### Daily Standup Questions
1. What did you complete yesterday?
2. What will you work on today?
3. Any blockers?

### Communication Channels
- In-person meetings: For protocol decisions
- Messages: For quick questions
- Shared document: For tracking progress
- Git commits: For code integration

### Code Integration Strategy
- Person A: Works in `storage_server/` directory
- Person B: Works in `name_server/` and `client/` directories
- No conflicts expected!
- Both can commit independently
- Integration happens through network protocol, not code

## Timeline

| Day | Person A | Person B |
|-----|----------|----------|
| 1-3 | SS basic implementation | NM + Client (DONE ✅) |
| 4-5 | SS file operations | Testing with stubs |
| 6-7 | SS sentence locking | Fix any NM issues found |
| 8   | Integration meeting | Integration meeting |
| 9-10| Integration testing | Integration testing |
| 11-12| Bug fixes | Bug fixes |
| 13-14| Advanced features | Advanced features |
| 15  | Final testing | Final testing |

---

**Current Status**: 
- Person B: ✅ READY FOR INTEGRATION
- Person A: 🔄 IN PROGRESS
- Integration: ⏳ WAITING FOR PERSON A

**Next Step**: Person A completes SS, then integration meeting
