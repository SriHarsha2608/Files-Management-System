# Makefile for LangOS Document Collaboration System

CC = gcc
CFLAGS = -Wall -Wextra -pthread -g
LDFLAGS = -pthread

# Directories
CLIENT_DIR = client
NM_DIR = name_server
SS_DIR = storage_server

# Targets
all: client nm ss

client: $(CLIENT_DIR)/client.c
	$(CC) $(CFLAGS) -o $(CLIENT_DIR)/client $(CLIENT_DIR)/client.c $(LDFLAGS)

nm: $(NM_DIR)/nm.c
	$(CC) $(CFLAGS) -o $(NM_DIR)/nm $(NM_DIR)/nm.c $(LDFLAGS)

ss: $(SS_DIR)/ss.c
	$(CC) $(CFLAGS) -o $(SS_DIR)/ss $(SS_DIR)/ss.c $(LDFLAGS)

clean:
	rm -f $(CLIENT_DIR)/client $(NM_DIR)/nm $(SS_DIR)/ss
	rm -rf logs/

run-nm:
	./$(NM_DIR)/nm

run-client:
	./$(CLIENT_DIR)/client

run-ss:
	./$(SS_DIR)/ss

.PHONY: all clean run-nm run-client run-ss
