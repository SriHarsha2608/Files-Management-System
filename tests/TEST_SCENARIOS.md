# Sample Test Scenarios for Person B Components

## Scenario 1: Basic File Management

### Setup
```bash
# Terminal 1: Start Name Server
cd name_server
./nm

# Terminal 2: Start Client as alice
cd client
./client
# Enter username: alice
```

### Commands to test:
```
# Create some files
CREATE notes.txt
CREATE tasks.txt
CREATE project.md

# View files
VIEW
VIEW -a
VIEW -l
VIEW -al

# Get info about a file
INFO notes.txt

# Try to view non-existent file
INFO nonexistent.txt
# Expected: Error: FILE_NOT_FOUND
```

## Scenario 2: Multi-User Access Control

### Setup
```bash
# Terminal 1: Name Server (already running)

# Terminal 2: Client as alice
./client
# Username: alice

# Terminal 3: Client as bob
./client
# Username: bob
```

### Test Access Control:

**In Alice's terminal:**
```
CREATE document.txt
VIEW
# Should see document.txt

INFO document.txt
# Should show owner: alice, access: alice (RW)

# Grant read access to bob
ADDACCESS -R document.txt bob

INFO document.txt
# Should show: alice (RW), bob (R)

# Upgrade bob to write access
ADDACCESS -W document.txt bob

INFO document.txt
# Should show: alice (RW), bob (RW)
```

**In Bob's terminal:**
```
VIEW
# Should see document.txt (has access)

# Try to grant access (should fail - not owner)
ADDACCESS -R document.txt charlie
# Expected: Error: UNAUTHORIZED

# Try to delete (should fail - not owner)
DELETE document.txt
# Expected: Error: UNAUTHORIZED
```

**Back in Alice's terminal:**
```
# Remove bob's access
REMACCESS document.txt bob

INFO document.txt
# Should show only alice (RW)
```

**In Bob's terminal:**
```
VIEW
# document.txt should not appear now

INFO document.txt
# Expected: Error: UNAUTHORIZED or FILE_NOT_FOUND
```

## Scenario 3: List Users

### Setup
Start 3 clients with different usernames:
- alice
- bob
- charlie

### Test:
In any client:
```
LIST
```

Expected output:
```
--> alice
--> bob
--> charlie
```

## Scenario 4: File Operations (with Mock SS)

### Setup
```bash
# Terminal 1: Name Server
./name_server/nm

# Terminal 2: Mock Storage Server
nc -l 9100

# Terminal 3: Client
./client/client
# Username: testuser
```

### Test READ:

**In Client:**
```
CREATE test.txt
READ test.txt
```

**In netcat (Terminal 2):**
You should see a connection. Type:
```json
{"status":"OK","content":"This is the file content from mock SS!"}
```

**In Client:**
Should display:
```
This is the file content from mock SS!
```

### Test WRITE:

**In Client:**
```
WRITE test.txt 0
```

**In netcat:**
When connection comes, type:
```json
{"status":"OK","msg":"LOCKED"}
```

**In Client:**
```
Client: 1 Hello world
```

Type `ETIRW` to end:
```
Client: ETIRW
```

**In netcat:**
Type:
```json
{"status":"OK","msg":"WRITE DONE"}
```

**In Client:**
Should show:
```
Write Successful!
```

## Scenario 5: Error Handling

### Test various error conditions:

```
# Try to create duplicate file
CREATE test.txt
CREATE test.txt
# Expected: Error: ALREADY_EXISTS

# Try to access non-existent file
READ nonexistent.txt
# Expected: Error: FILE_NOT_FOUND

# Try to delete file you don't own
# (as bob, try to delete alice's file)
DELETE alice_file.txt
# Expected: Error: UNAUTHORIZED

# Try to add access to file you don't own
ADDACCESS -R alice_file.txt charlie
# Expected: Error: UNAUTHORIZED
```

## Scenario 6: Stress Test

### Multiple concurrent operations:

Open 5 client terminals simultaneously and execute commands:

**Client 1-5 (simultaneously):**
```
VIEW
LIST
```

**Client 1:**
```
CREATE file1.txt
CREATE file2.txt
CREATE file3.txt
```

**Clients 2-5:**
```
VIEW
# Should all see the new files
```

**All clients:**
```
INFO file1.txt
# All should get consistent information
```

## Scenario 7: Check Logs

After running tests:

```bash
cd logs
ls -l
cat nm_*.log
```

Verify log contains:
- Timestamps
- IP addresses
- Port numbers
- Usernames
- Command names
- INFO/ERROR levels

Expected log entries:
```
[2025-11-04 12:00:00] [INFO] IP=127.0.0.1 PORT=12345 USER=alice MSG=Client registered: alice
[2025-11-04 12:00:05] [INFO] IP=0.0.0.0 PORT=0 USER=alice MSG=VIEW command executed
[2025-11-04 12:00:10] [INFO] IP=0.0.0.0 PORT=0 USER=alice MSG=File created: test.txt by alice
[2025-11-04 12:00:15] [INFO] IP=0.0.0.0 PORT=0 USER=alice MSG=READ operation: test.txt by alice
```

## Scenario 8: Protocol Compliance

Use tcpdump or Wireshark to inspect network traffic:

```bash
# Capture traffic on loopback
sudo tcpdump -i lo -A -s 0 'tcp port 9000'
```

Then run client commands and verify:
- All messages are JSON
- All requests contain required fields
- All responses have "status" field
- Error responses have "reason" field

## Expected Results Summary

| Test | Expected Result |
|------|----------------|
| CREATE new file | "File Created Successfully!" |
| CREATE duplicate | "Error: ALREADY_EXISTS" |
| VIEW (owner) | Shows owned and accessible files |
| VIEW -a | Shows all files in system |
| INFO existing file | Shows metadata |
| INFO nonexistent | "Error: FILE_NOT_FOUND" |
| ADDACCESS (owner) | "Access granted successfully!" |
| ADDACCESS (non-owner) | "Error: UNAUTHORIZED" |
| REMACCESS (owner) | "Access removed successfully!" |
| DELETE (owner) | "File deleted successfully!" |
| DELETE (non-owner) | "Error: UNAUTHORIZED" |
| LIST | Shows all registered users |
| READ with mock SS | Displays mock content |
| WRITE with mock SS | Interactive edit session |

## Performance Testing

### Measure response times:

```bash
# Use time command
time ./client/client << EOF
testuser
VIEW
LIST
CREATE perf_test.txt
INFO perf_test.txt
exit
EOF
```

Expected: All operations < 100ms on localhost

### Concurrent clients:

```bash
# Start 10 clients simultaneously
for i in {1..10}; do
  (echo "user$i"; echo "VIEW"; echo "LIST"; sleep 1; echo "exit") | ./client/client &
done
wait
```

All should complete successfully without crashes or deadlocks.

## Known Issues to Document

1. **Metadata persistence**: Files don't reload after NM restart
2. **File statistics**: Words/chars always show 0 (needs SS)
3. **EXEC command**: Returns placeholder message
4. **SS forwarding**: CREATE/DELETE don't actually forward to SS yet

These are expected limitations until integration with Person A's SS.
