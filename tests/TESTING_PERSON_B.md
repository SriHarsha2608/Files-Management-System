# Testing Guide for Person B (NM + Client)

## Setup

1. **Compile the code:**
   ```bash
   make nm client
   ```

2. **Start the Name Server:**
   ```bash
   cd name_server
   ./nm
   ```

## Testing Without Storage Server (Using netcat stub)

Since Person A is still developing the Storage Server, you can test using netcat as a stub:

### Test 1: Client Registration and LIST

1. Start NM in one terminal
2. Start client in another terminal:
   ```bash
   cd client
   ./client
   ```
3. Enter username when prompted
4. Try command: `LIST`
5. Expected: Should show registered users

### Test 2: CREATE, VIEW, INFO

1. In client, run: `CREATE test.txt`
2. Run: `VIEW`
3. Expected: Should show test.txt
4. Run: `VIEW -a`
5. Expected: Should show all files (including test.txt)
6. Run: `INFO test.txt`
7. Expected: Should show file metadata

### Test 3: Access Control

1. Start another client with different username
2. In first client: `ADDACCESS -R test.txt <username2>`
3. Expected: "Access granted successfully!"
4. Run: `INFO test.txt`
5. Expected: Should show both users in access list
6. Run: `REMACCESS test.txt <username2>`
7. Expected: "Access removed successfully!"

### Test 4: File Operations (Will return SS info)

These commands will return Storage Server information, but won't execute until SS is ready:

1. `READ test.txt` - Should return SS IP and port
2. `WRITE test.txt 0` - Should return SS IP and port
3. `STREAM test.txt` - Should return SS IP and port

### Test 5: Simulating SS with netcat

To fully test the client-to-SS connection:

1. Start a netcat listener on port 9100:
   ```bash
   nc -l 9100
   ```

2. When client connects for READ, manually type:
   ```json
   {"status":"OK","content":"Hello World!"}
   ```

3. Client should display: "Hello World!"

## Testing Logs

Check the logs directory for comprehensive logging:
```bash
ls -la logs/
cat logs/nm_*.log
```

## Error Testing

Test error handling:

1. Try to access non-existent file: `READ notexist.txt`
   - Expected: "Error: FILE_NOT_FOUND"

2. Try to add access to someone else's file (as non-owner)
   - Expected: "Error: UNAUTHORIZED"

3. Try to create file that already exists
   - Expected: "Error: ALREADY_EXISTS"

## Integration with Person A

Once Person A completes the Storage Server:

1. Start SS on port 9100 (or configured port)
2. SS should register with NM
3. Then all file operations (READ, WRITE, STREAM, UNDO) will work end-to-end

## Protocol Verification

All messages follow the JSON formats defined in `protocol/message_formats.md`:

- Client → NM: Uses defined JSON structures
- NM → Client: Returns status codes and data
- Logs show all requests with timestamps, IPs, ports, and usernames

## Known Limitations (TO-DO for Integration)

1. EXEC command - needs to fetch file from SS and execute on NM
2. Persistent metadata storage - currently saves but doesn't load on restart
3. SS forwarding for CREATE/DELETE - needs actual SS communication
4. File statistics (words, chars) - needs SS to provide these
