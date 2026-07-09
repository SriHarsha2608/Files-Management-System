# Distributed Document Collaboration System

A high-performance, distributed document collaboration platform built entirely in C. This system provides a resilient, decentralized architecture that enables multiple users to seamlessly create, read, write, and stream documents concurrently while maintaining strict consistency, access controls, and data integrity.

## Key Features

- **Distributed Architecture:** Clean separation of concerns with dedicated Name Servers (metadata & routing) and Storage Servers (raw file I/O & data persistence).
- **Real-Time Streaming:** Stream file content directly from Storage Servers word-by-word or block-by-block with minimal latency.
- **Granular Editing & Revision:** Edit documents at a micro-level (word/sentence index) with built-in `UNDO` support for collaborative workflows.
- **Fine-Grained Access Control:** Secure user registration with custom read (`-R`) and write (`-W`) permission sharing mechanisms (`ADDACCESS` / `REMACCESS`).
- **High-Performance Caching:** Integrated LRU (Least Recently Used) cache within the Name Server for ultra-fast metadata resolution and directory operations.
- **Concurrent & Thread-Safe:** Fully multithreaded using POSIX threads (`pthread`) with robust locking mechanisms to prevent race conditions during concurrent file modifications.

## System Architecture

The architecture is built upon three primary components that communicate via optimized JSON-based TCP sockets:

1. **Name Server (NM):** 
   Acts as the centralized directory and authentication service. It maintains the system's metadata (stored persistently in `metadata_store.json`), manages user sessions, enforces access policies, and directs clients to the appropriate Storage Servers.
2. **Storage Server (SS):**
   Handles the heavy lifting of raw file operations. It manages persistent storage, ensures data consistency using granular file-locking, and processes direct read/write streams from clients.
3. **Client CLI:**
   A robust, interactive command-line interface allowing users to connect to the Name Server, authenticate, and perform various file operations.

## Build Instructions

The project uses a standard `Makefile` for compilation. 

### Prerequisites
- GCC (GNU Compiler Collection)
- Make
- POSIX-compliant OS (Linux/macOS)

### Compiling the Project

To build all components (Client, Name Server, Storage Server), run:
```bash
make all
```

*To build individual components:*
- Client: `make client`
- Name Server: `make nm`
- Storage Server: `make ss`

## Getting Started

The system is designed to run either on a single machine or across a distributed network.

### Local Simulation (Single Machine)

1. **Start the Name Server:**
   ```bash
   make run-nm
   ```
   *(Defaults to port 9000)*

2. **Start the Storage Server:**
   ```bash
   make run-ss
   ```
   *(Connects to the NM and binds to port 9100)*

3. **Start the Client:**
   ```bash
   make run-client
   ```
   *(Connects to localhost:9000)*

### Distributed Setup (Multiple Machines)

1. **Machine 1 (Name Server):**
   ```bash
   ./name_server/nm
   ```
2. **Machine 2 (Storage Server):**
   ```bash
   ./storage_server/ss <port> <name_server_ip>
   ```
3. **Machine 3 (Client):**
   ```bash
   ./client/client <name_server_ip>
   ```

## Usage & Commands

Once authenticated via the Client CLI, the following commands are available:

### File Management
- `CREATE <filename>`: Initialize a new empty file.
- `DELETE <filename>`: Remove a file from the system permanently.
- `VIEW <flags>`: View directory contents.
- `INFO <filename>`: Retrieve detailed file metadata (Owner, size, creation date, access logs, word/char counts).

### Collaboration & I/O
- `READ <filename>`: Read the complete contents of a file.
- `STREAM <filename>`: Stream the contents of a file efficiently.
- `WRITE <filename> <sentence_number>`: Enter interactive write mode to insert, append, or replace words. Finish with `ETIRW`.
- `UNDO <filename>`: Revert the most recent write operation on a file.

### Access Control
- `ADDACCESS -R/-W <filename> <username>`: Grant Read (`-R`) or Write (`-W`) access to another user.
- `REMACCESS <filename> <username>`: Revoke a user's access to a file.
- `LIST`: View a list of registered users in the ecosystem.

## System Internals & Resiliency

- **Network Protocol:** Communication is handled via stateful TCP connections exchanging lightweight JSON payloads.
- **Concurrency Control:** Storage Servers implement sophisticated file-level locking (`ss_locking.c`) to gracefully handle scenarios where multiple clients attempt to modify the same file simultaneously.
- **Fault Tolerance:** If a client crashes or disconnects abruptly, the Storage Server detects the closed socket and safely releases any active locks held by that client, preventing deadlocks.
