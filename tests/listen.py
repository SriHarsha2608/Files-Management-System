#!/usr/bin/env python3
"""Simple TCP listener - netcat replacement for testing"""
import socket
import sys

def listen(port):
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    
    try:
        s.bind(('0.0.0.0', port))
        s.listen(1)
        print(f'Listening on port {port}...')
        
        conn, addr = s.accept()
        print(f'Connection from {addr}')
        
        while True:
            data = conn.recv(4096)
            if not data:
                break
            print(data.decode('utf-8', errors='ignore'), end='')
            sys.stdout.flush()
        
        conn.close()
    except KeyboardInterrupt:
        print('\nShutting down...')
    finally:
        s.close()

if __name__ == '__main__':
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 9100
    listen(port)
