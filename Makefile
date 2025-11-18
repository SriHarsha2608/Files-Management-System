# Makefile for LangOS Document Collaboration System

CC = gcc
CFLAGS = -Wall -Wextra -pthread -g
LDFLAGS = -pthread

# Directories
CLIENT_DIR = client
NM_DIR = name_server
SS_DIR = storage_server

# Output binaries
CLIENT_BIN = $(CLIENT_DIR)/client
NM_BIN = $(NM_DIR)/nm
SS_BIN = $(SS_DIR)/ss

# Targets
all: $(CLIENT_BIN) $(NM_BIN) $(SS_BIN)

$(CLIENT_BIN): $(CLIENT_DIR)/client.c
	$(CC) $(CFLAGS) -o $(CLIENT_BIN) $(CLIENT_DIR)/client.c $(LDFLAGS)

$(NM_BIN): $(NM_DIR)/nm.c
	$(CC) $(CFLAGS) -o $(NM_BIN) $(NM_DIR)/nm.c $(LDFLAGS)

$(SS_BIN): $(SS_DIR)/ss.c
	$(CC) $(CFLAGS) -o $(SS_BIN) $(SS_DIR)/ss.c $(LDFLAGS)

# Convenience aliases
client: $(CLIENT_BIN)
nm: $(NM_BIN)
ss: $(SS_BIN)

clean:
	rm -f $(CLIENT_BIN) $(NM_BIN) $(SS_BIN)
	rm -rf $(NM_DIR)/logs/
	rm -rf $(SS_DIR)/logs/
	
run-nm:
	./$(NM_BIN)

run-client:
	./$(CLIENT_BIN)

run-ss:
	./$(SS_BIN) 9100

run-ss-port:
	@if [ -z "$(PORT)" ]; then \
		echo "Usage: make run-ss-port PORT=<port_number>"; \
	else \
		./$(SS_BIN) $(PORT); \
	fi

.PHONY: all clean run-nm run-client run-ss client nm ss
