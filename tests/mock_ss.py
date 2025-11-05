#!/usr/bin/env python3
"""Mock Storage Server - Registers with Name Server and listens for client requests"""
import socket
import json
import sys
import threading
import time

def register_with_nm(nm_host='127.0.0.1', nm_port=9000, ss_ip='127.0.0.1', ss_nm_port=9100, ss_client_port=9100):
    """Register this mock SS with the Name Server"""
    try:
        print(f"Connecting to Name Server at {nm_host}:{nm_port}...")
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.connect((nm_host, nm_port))
        
        # Send register_ss command (lowercase to match Name Server)
        register_msg = {
            "cmd": "register_ss",
            "ip": ss_ip,
            "nm_port": ss_nm_port,
            "client_port": ss_client_port,
            "files": []  # Empty list for now
        }
        
        msg_json = json.dumps(register_msg)
        print(f"Sending registration: {msg_json}")
        s.send(msg_json.encode())
        
        # Wait for response
        response = s.recv(4096).decode()
        print(f"Name Server response: {response}")
        
        # Keep connection alive
        print("Registered! Keeping connection alive...")
        return s
    except Exception as e:
        print(f"Error registering with NM: {e}")
        return None

def handle_client(conn, addr):
    """Handle client requests"""
    print(f"\nClient connected from {addr}")
    try:
        while True:
            data = conn.recv(4096)
            if not data:
                break
            
            request = data.decode('utf-8', errors='ignore')
            print(f"Received: {request}")
            
            # Parse the command and send mock response
            try:
                req_json = json.loads(request)
                cmd = req_json.get("cmd", "")
                
                if cmd == "READ":
                    # For EXEC testing, return shell commands if filename suggests it
                    filename = req_json.get("filename", "")
                    if "script" in filename.lower() or "exec" in filename.lower():
                        # Return sample shell commands for testing EXEC
                        content = "echo 'Hello from EXEC!'\ndate\necho 'Done!'"
                    else:
                        content = "This is mock file content from the Storage Server!"
                    
                    response = json.dumps({
                        "status": "OK",
                        "content": content
                    }, separators=(',', ':'))
                    print(f"Sending: {response}")
                    conn.send(response.encode())
                    
                elif cmd == "WRITE":
                    # Initial WRITE request - respond OK so client can send updates
                    response = json.dumps({
                        "status": "OK",
                        "msg": "Ready for write updates"
                    }, separators=(',', ':'))
                    print(f"Sending: {response}")
                    conn.send(response.encode())
                    # Don't break - keep connection open for UPDATE commands
                    
                elif cmd == "UPDATE":
                    # Client is sending word updates during WRITE
                    word_index = req_json.get("word_index", 0)
                    content = req_json.get("content", "")
                    print(f"  UPDATE: word {word_index} = '{content}'")
                    # Don't send response, just acknowledge internally
                    
                elif cmd == "ETIRW":
                    # End of WRITE session
                    response = json.dumps({
                        "status": "OK",
                        "msg": "Write completed"
                    }, separators=(',', ':'))
                    print(f"Sending: {response}")
                    conn.send(response.encode())
                    time.sleep(0.1)  # Small delay to ensure client receives response
                    break  # Close connection after WRITE completes
                    
                elif cmd == "STREAM":
                    # Send words one at a time for streaming with 0.1s delay
                    # Client expects raw words followed by "STOP"
                    mock_content = "This is streaming mock content from Storage Server!"
                    words = mock_content.split()
                    
                    print(f"Streaming {len(words)} words...")
                    for word in words:
                        conn.send((word + " ").encode())
                        print(f"  Sent: {word}")
                        time.sleep(0.1)  # 0.1 second delay between words per spec
                    
                    conn.send(b"STOP")
                    print("  Sent: STOP")
                    break  # Close connection after streaming
                    
                else:
                    response = json.dumps({
                        "status": "OK",
                        "msg": f"Mock SS received: {cmd}"
                    }, separators=(',', ':'))
                    print(f"Sending: {response}")
                    conn.send(response.encode())
                
            except json.JSONDecodeError:
                # Not JSON, just echo back
                response = json.dumps({"status": "OK", "msg": "Received non-JSON data"}, separators=(',', ':'))
                conn.send(response.encode())
                
    except Exception as e:
        print(f"Error handling client: {e}")
    finally:
        conn.close()
        print(f"Client {addr} disconnected")

def listen_for_clients(port=9100):
    """Listen for client connections"""
    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind(('0.0.0.0', port))
    server.listen(5)
    
    print(f"\nListening for clients on port {port}...")
    
    while True:
        try:
            conn, addr = server.accept()
            # Handle each client in a separate thread
            client_thread = threading.Thread(target=handle_client, args=(conn, addr))
            client_thread.daemon = True
            client_thread.start()
        except KeyboardInterrupt:
            break
        except Exception as e:
            print(f"Error accepting connection: {e}")
    
    server.close()

def main():
    print("=== Mock Storage Server ===\n")
    
    # Parse arguments
    nm_port = 9000
    ss_port = 9100
    
    if len(sys.argv) > 1:
        ss_port = int(sys.argv[1])
    
    # Step 1: Register with Name Server
    nm_socket = register_with_nm(ss_client_port=ss_port)
    
    if not nm_socket:
        print("Failed to register with Name Server. Is it running?")
        print("Start it with: ./name_server/nm")
        return
    
    # Step 2: Listen for client connections
    try:
        listen_for_clients(ss_port)
    except KeyboardInterrupt:
        print("\n\nShutting down...")
    finally:
        if nm_socket:
            nm_socket.close()
        print("Mock Storage Server stopped.")

if __name__ == '__main__':
    main()
