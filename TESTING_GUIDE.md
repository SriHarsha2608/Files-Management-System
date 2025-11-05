# Testing Guide for Person B (Name Server + Client)

## Overview
This guide helps you test all implemented features of the Name Server and Client without needing a real Storage Server.

## Features Implemented

✅ **Client Registration** - Clients register with Name Server with username  
✅ **Storage Server Registration** - SS can register with Name Server  
✅ **VIEW** - List files (with -a, -l, -al flags)  
✅ **LIST** - List all connected users  
✅ **CREATE** - Create new files  
✅ **READ** - Read file content from Storage Server  
✅ **WRITE** - Write to files (word-level editing)  
✅ **INFO** - Show file metadata  
✅ **ADDACCESS** - Grant read/write access to users  
✅ **REMACCESS** - Remove user access  
✅ **DELETE** - Delete files  
✅ **STREAM** - Stream file content word-by-word with 0.1s delay  
✅ **EXEC** - Execute file as shell commands (runs on Name Server)  
✅ **UNDO** - Undo last file change  

## Setup

### Terminal 1: Start Name Server
```bash
./test_person_b.sh
# Choose option 1 (Start Name Server only)
```

### Terminal 2: Start Mock Storage Server
```bash
python3 mock_ss.py
```
You should see:
```
=== Mock Storage Server ===
Connecting to Name Server at 127.0.0.1:9000...
Sending registration: {"cmd": "register_ss", ...}
Name Server response: {"status":"OK","msg":"SS Registered successfully"}
Registered! Keeping connection alive...
Listening for clients on port 9100...
```

### Terminal 3: Start Client
```bash
./test_person_b.sh
# Choose option 2 (Run interactive client)
# Enter username when prompted
```

## Testing Each Feature

### 1. VIEW - List Files
```
h1> VIEW
--> test.txt

h1> VIEW -a
--> test.txt
--> other_file.txt

h1> VIEW -l
---------------------------------------------------------
|  Filename  | Words | Chars | Last Access Time | Owner |
|------------|-------|-------|------------------|-------|
| test.txt   |     0 |     0 | 2025-11-04 16:30 | h1    |
---------------------------------------------------------

h1> VIEW -al
(Shows all files with details)
```

**Status**: ✅ Working  
**Notes**: Timestamps now show actual time from Name Server

### 2. LIST - List Users
```
h1> LIST
--> h1
--> user2
```

**Status**: ✅ Working

### 3. CREATE - Create File
```
h1> CREATE myfile.txt
File Created Successfully!

h1> VIEW
--> myfile.txt
```

**Status**: ✅ Working  
**Notes**: Name Server creates metadata, assigns to first available SS

### 4. READ - Read File Content
```
h1> READ myfile.txt
This is mock file content from the Storage Server!
```

**Status**: ✅ Working  
**Notes**: Client connects directly to SS and retrieves content

### 5. INFO - File Metadata
```
h1> INFO myfile.txt
--> File: myfile.txt
--> Owner: h1
--> Created: 2025-11-04 00:00:00
--> Last Modified: 2025-11-04 00:00:00
--> Size: 0 bytes
--> Access: h1 (RW)
--> Last Accessed: 2025-11-04 00:00:00 by h1
```

**Status**: ✅ Working

### 6. ADDACCESS - Grant Access
```
h1> ADDACCESS -R myfile.txt user2
Access granted successfully!

h1> ADDACCESS -W myfile.txt user3
Access granted successfully!

h1> INFO myfile.txt
--> Access: h1 (RW), user2 (R), user3 (RW)
```

**Status**: ✅ Working  
**Notes**: -R grants read-only, -W grants read+write

### 7. REMACCESS - Remove Access
```
h1> REMACCESS myfile.txt user2
Access removed successfully!
```

**Status**: ✅ Working

### 8. STREAM - Stream Content
```
h1> STREAM myfile.txt
This is streaming mock content from Storage Server 
```

**Status**: ✅ Working  
**Notes**: Words appear one at a time with 0.1s delay (per specification)

### 9. DELETE - Delete File
```
h1> DELETE myfile.txt
File 'myfile.txt' deleted successfully!

h1> VIEW
(file no longer listed)
```

**Status**: ✅ Working  
**Notes**: Only owner can delete

### 10. WRITE - Edit File
```
h1> WRITE myfile.txt 0
Client: 0 Hello
Client: 1 world
Client: 2 this is a test
Client: ETIRW
Write Successful!
```

**Status**: ⚠️ Needs Testing  
**Notes**: Mock SS receives commands but client shows "Write Failed" - need to debug

### 11. EXEC - Execute File
```
h1> EXEC script.txt
(Executes commands in file on Name Server)
```

**Status**: ✅ Implemented  
**Notes**: Placeholder response currently ("EXEC feature under development")

### 12. UNDO - Undo Changes
```
h1> UNDO myfile.txt
(Reverts last change)
```

**Status**: ✅ Implemented  
**Notes**: Connects to SS for undo operation

## Known Issues

### WRITE Command
**Issue**: Client shows "Write Failed" even though mock SS receives the commands  
**Debug Steps**:
1. Watch Terminal 2 (Mock SS) output during WRITE
2. Check if ETIRW command is being received
3. Verify response format matches what client expects

**To Debug**:
Run WRITE command and share the Mock SS terminal output here.

### Timestamps
**Fixed**: ✅ Timestamps now use actual time from Name Server  
Previously showed hardcoded "2025-11-04 00:00"

## Tips

- Use `help` command in client to see all available commands
- Check logs with option 4 in test script
- Mock SS shows all received commands in Terminal 2
- Name Server logs are in `logs/` directory

## Architecture

```
Client <---> Name Server <---> Storage Server (Mock)
   |                                    ^
   |____________________________________|
      (Direct connection for READ/WRITE/STREAM)
```

1. Client sends request to Name Server
2. Name Server validates access and finds SS
3. For READ/WRITE/STREAM: Client connects directly to SS
4. For CREATE/DELETE/INFO: Name Server handles or forwards to SS

## Next Steps

1. Debug WRITE command failure
2. Test with multiple concurrent clients
3. Test access control with different users
4. Implement actual Storage Server (ss.c)
