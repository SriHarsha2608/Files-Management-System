#!/bin/bash

# Test script for Person B components
# This script helps test NM and Client without needing SS

echo "=== LangOS Testing Script for Person B ==="
echo ""

# Colors
GREEN='\033[0;32m'
RED='\033[0;31m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

# Check if binaries exist
if [ ! -f "name_server/nm" ]; then
    echo -e "${RED}Error: Name Server binary not found. Run 'make nm' first.${NC}"
    exit 1
fi

if [ ! -f "client/client" ]; then
    echo -e "${RED}Error: Client binary not found. Run 'make client' first.${NC}"
    exit 1
fi

# Function to start NM in background
start_nm() {
    echo -e "${YELLOW}Starting Name Server...${NC}"
    ./name_server/nm > /tmp/nm_output.log 2>&1 &
    NM_PID=$!
    sleep 2
    
    if ps -p $NM_PID > /dev/null; then
        echo -e "${GREEN}✓ Name Server started (PID: $NM_PID)${NC}"
        return 0
    else
        echo -e "${RED}✗ Name Server failed to start${NC}"
        cat /tmp/nm_output.log
        return 1
    fi
}

# Function to stop NM
stop_nm() {
    if [ ! -z "$NM_PID" ]; then
        echo -e "${YELLOW}Stopping Name Server...${NC}"
        kill $NM_PID 2>/dev/null
        wait $NM_PID 2>/dev/null
        echo -e "${GREEN}✓ Name Server stopped${NC}"
    fi
}

# Function to simulate SS
start_mock_ss() {
    echo -e "${YELLOW}Starting Mock Storage Server on port 9100...${NC}"
    echo "Use this in another terminal: nc -l 9100"
    echo "When client connects, manually type JSON responses like:"
    echo '  {"status":"OK","content":"Mock file content"}'
    echo ""
}

# Cleanup on exit
trap stop_nm EXIT

# Main menu
while true; do
    echo ""
    echo "Choose a test:"
    echo "1. Start Name Server only"
    echo "2. Run interactive client (requires NM running)"
    echo "3. Test basic commands (automated)"
    echo "4. Show logs"
    echo "5. Clean up (stop all, remove logs)"
    echo "6. Instructions for mock SS testing"
    echo "0. Exit"
    echo ""
    read -p "Enter choice: " choice
    
    case $choice in
        1)
            start_nm
            echo ""
            echo "Name Server is running. Press Ctrl+C or choose option 5 to stop."
            read -p "Press Enter to continue..."
            ;;
        2)
            echo -e "${YELLOW}Starting client...${NC}"
            echo "You will be prompted for a username."
            echo "Try commands like: VIEW, LIST, CREATE test.txt, INFO test.txt"
            echo ""
            ./client/client
            ;;
        3)
            echo -e "${YELLOW}Running automated tests...${NC}"
            
            # Check if NM is running
            if [ -z "$NM_PID" ] || ! ps -p $NM_PID > /dev/null; then
                start_nm
                if [ $? -ne 0 ]; then
                    echo -e "${RED}Cannot run tests without Name Server${NC}"
                    continue
                fi
            fi
            
            echo ""
            echo "Test 1: Multiple client connections"
            echo "This will test if NM handles multiple clients."
            echo "Run './client/client' in separate terminals and try LIST command."
            echo ""
            
            read -p "Press Enter when ready to continue..."
            ;;
        4)
            echo -e "${YELLOW}Recent logs:${NC}"
            echo ""
            if [ -d "logs" ]; then
                ls -lth logs/ | head -5
                echo ""
                LATEST_LOG=$(ls -t logs/nm_*.log 2>/dev/null | head -1)
                if [ ! -z "$LATEST_LOG" ]; then
                    echo "Latest log file: $LATEST_LOG"
                    echo "Last 20 lines:"
                    tail -20 "$LATEST_LOG"
                fi
            else
                echo "No logs found."
            fi
            ;;
        5)
            echo -e "${YELLOW}Cleaning up...${NC}"
            stop_nm
            echo "Removing logs..."
            rm -rf logs/
            rm -f /tmp/nm_output.log
            echo -e "${GREEN}✓ Cleanup complete${NC}"
            ;;
        6)
            echo ""
            echo "=== Mock Storage Server Testing ==="
            echo ""
            echo "To test client-to-SS communication without real SS:"
            echo ""
            echo "1. Start Name Server (option 1)"
            echo "2. In another terminal, run: nc -l 9100"
            echo "3. Start client (option 2) and register"
            echo "4. In client, run: CREATE test.txt"
            echo "5. Then run: READ test.txt"
            echo "6. Client will connect to your netcat (you'll see connection)"
            echo "7. In netcat terminal, type:"
            echo '   {"status":"OK","content":"Hello from mock SS!"}'
            echo "8. Client should display the content"
            echo ""
            echo "This proves the client-SS direct connection works!"
            echo ""
            read -p "Press Enter to continue..."
            ;;
        0)
            echo "Exiting..."
            break
            ;;
        *)
            echo -e "${RED}Invalid choice${NC}"
            ;;
    esac
done
