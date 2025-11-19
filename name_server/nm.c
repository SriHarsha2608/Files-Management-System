#define _XOPEN_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <ctype.h>
#include <libgen.h>

#define NM_PORT 9000
#define MAX_CLIENTS 100
#define MAX_STORAGE_SERVERS 10
#define MAX_FILES 1000
#define MAX_USERS 100
#define BUFFER_SIZE 8192
#define MAX_FILENAME 256
#define MAX_USERNAME 64
#define CACHE_SIZE 50

// Global path variables
char BASE_DIR[1024] = "./name_server";
char LOG_DIR[1024];
char METADATA_FILE[1024];

// LRU Cache structures
// Forward declaration so we can use pointers to FileMetadata before it's defined
typedef struct FileMetadata FileMetadata;
typedef struct CacheNode {
    char filename[MAX_FILENAME];
    FileMetadata *file;
    struct CacheNode *prev;
    struct CacheNode *next;
    time_t last_access;
} CacheNode;

typedef struct {
    CacheNode *head;
    CacheNode *tail;
    int size;
    pthread_mutex_t mutex;
} LRUCache;

// Structure definitions
typedef struct {
    char username[MAX_USERNAME];
    int socket_fd;
    char ip[INET_ADDRSTRLEN];
    int active;
    time_t connected_at;
} Client;

typedef struct {
    char ip[INET_ADDRSTRLEN];
    int nm_port;
    int client_port;
    int socket_fd;
    int active;
    char **files;
    int file_count;
    time_t connected_at;
} StorageServer;

typedef struct AccessEntry {
    char username[MAX_USERNAME];
    char mode[3]; // "R", "W", "RW"
    struct AccessEntry *next;
} AccessEntry;

/* Define the FileMetadata struct with a tag so the earlier forward-declaration
   `typedef struct FileMetadata FileMetadata;` refers to this type. */
struct FileMetadata {
    char filename[MAX_FILENAME];
    char owner[MAX_USERNAME];
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port;
    char backup_ss_ip[INET_ADDRSTRLEN];  // Backup storage server IP
    int backup_ss_port;                   // Backup storage server port
    AccessEntry *access_list;
    int active;
    time_t created_at;
    time_t last_modified;
    time_t last_accessed;
    char last_accessed_by[MAX_USERNAME];
    int words;
    int chars;
    int bytes;
};

typedef struct HashNode {
    char key[MAX_FILENAME];
    FileMetadata *file;
    struct HashNode *next;
} HashNode;

// Global state
Client clients[MAX_CLIENTS];
StorageServer storage_servers[MAX_STORAGE_SERVERS];
HashNode *file_hash_table[MAX_FILES];
LRUCache file_cache;
int client_count = 0;
int ss_count = 0;
pthread_mutex_t clients_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t ss_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t files_mutex = PTHREAD_MUTEX_INITIALIZER;
FILE *log_file = NULL;
pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;

// Function declarations
void init_name_server();
void *handle_connection(void *arg);
void log_message(const char *level, const char *message, const char *ip, int port, const char *username);
unsigned int hash_function(const char *str);
void init_cache();
void cache_put(const char *filename, FileMetadata *file);
FileMetadata *cache_get(const char *filename);
void cache_remove(const char *filename);
void move_to_front(CacheNode *node);
FileMetadata *lookup_file(const char *filename);
void insert_file(FileMetadata *file);
int check_access(FileMetadata *file, const char *username, const char *required_mode);
void handle_register_client(int client_fd, const char *request, const char *client_ip);
void handle_view(int client_fd, const char *request, const char *username);
void handle_list(int client_fd, const char *username);
void handle_create(int client_fd, const char *request, const char *username);
void handle_info(int client_fd, const char *request, const char *username);
void handle_addaccess(int client_fd, const char *request, const char *username);
void handle_remaccess(int client_fd, const char *request, const char *username);
void handle_file_operation(int client_fd, const char *request, const char *username);
void handle_delete(int client_fd, const char *request, const char *username);
void send_response(int fd, const char *response);
char *read_request(int fd);
void parse_json_string(const char *json, const char *key, char *value, int max_len);
int parse_json_int(const char *json, const char *key);
void save_metadata();
void load_metadata();
void handle_register_ss(int ss_fd, const char *request, const char *ss_ip);
void handle_exec(int client_fd, const char *request, const char *username);
static int request_file_stats(const char *ip, int port, const char *filename, int *words, int *chars, int *bytes);
static int request_file_stats(const char *ip, int port, const char *filename, int *words, int *chars, int *bytes) {
    if (!ip || !filename) {
        return 0;
    }

    int ss_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (ss_fd < 0) {
        return 0;
    }

    struct sockaddr_in ss_addr;
    memset(&ss_addr, 0, sizeof(ss_addr));
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ip, &ss_addr.sin_addr) <= 0) {
        close(ss_fd);
        return 0;
    }

    if (connect(ss_fd, (struct sockaddr *)&ss_addr, sizeof(ss_addr)) < 0) {
        close(ss_fd);
        return 0;
    }

    char stat_req[256];
    int len = snprintf(stat_req, sizeof(stat_req),
                       "{\"cmd\":\"STAT\",\"filename\":\"%s\"}\n",
                       filename);
    if (len <= 0) {
        close(ss_fd);
        return 0;
    }

    if (send(ss_fd, stat_req, len, 0) < 0) {
        close(ss_fd);
        return 0;
    }

    char stat_resp[512];
    int total = 0;
    int done = 0;
    while (!done && total < (int)sizeof(stat_resp) - 1) {
        int chunk = recv(ss_fd, stat_resp + total, (int)sizeof(stat_resp) - 1 - total, 0);
        if (chunk <= 0) {
            break;
        }
        total += chunk;
        for (int i = total - chunk; i < total; i++) {
            if (stat_resp[i] == '\n') {
                done = 1;
                total = i + 1;
                break;
            }
        }
    }
    close(ss_fd);

    if (total <= 0) {
        return 0;
    }

    stat_resp[total] = '\0';
    if (total > 0 && stat_resp[total - 1] == '\n') {
        stat_resp[total - 1] = '\0';
    }

    if (!strstr(stat_resp, "\"status\":\"OK\"")) {
        return 0;
    }

    if (words) *words = parse_json_int(stat_resp, "words");
    if (chars) *chars = parse_json_int(stat_resp, "chars");
    if (bytes) *bytes = parse_json_int(stat_resp, "bytes");
    return 1;
}

int main() {
    init_name_server();
    
    int server_fd, new_socket;
    struct sockaddr_in address;
    int addrlen = sizeof(address);
    
    // Create socket
    if ((server_fd = socket(AF_INET, SOCK_STREAM, 0)) == 0) {
        perror("Socket failed");
        exit(EXIT_FAILURE);
    }
    
    // Set socket options
    int opt = 1;
    if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt))) {
        perror("setsockopt failed");
        exit(EXIT_FAILURE);
    }
    
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = INADDR_ANY;
    address.sin_port = htons(NM_PORT);
    
    // Bind
    if (bind(server_fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        perror("Bind failed");
        exit(EXIT_FAILURE);
    }
    
    // Listen
    if (listen(server_fd, 10) < 0) {
        perror("Listen failed");
        exit(EXIT_FAILURE);
    }
    
    printf("Name Server started on port %d\n", NM_PORT);
    log_message("INFO", "Name Server started", "127.0.0.1", NM_PORT, "system");
    
    // Accept connections
    while (1) {
        if ((new_socket = accept(server_fd, (struct sockaddr *)&address, (socklen_t*)&addrlen)) < 0) {
            perror("Accept failed");
            continue;
        }
        
        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &address.sin_addr, client_ip, INET_ADDRSTRLEN);
        
        printf("New connection from %s:%d\n", client_ip, ntohs(address.sin_port));
        
        // Create thread to handle connection
        pthread_t thread_id;
        int *pclient = malloc(sizeof(int));
        *pclient = new_socket;
        
        if (pthread_create(&thread_id, NULL, handle_connection, pclient) != 0) {
            perror("Thread creation failed");
            free(pclient);
        }
        pthread_detach(thread_id);
    }
    
    return 0;
}

void init_name_server() {
    // Initialize paths
    snprintf(LOG_DIR, sizeof(LOG_DIR), "%s/logs", BASE_DIR);
    snprintf(METADATA_FILE, sizeof(METADATA_FILE), "%s/metadata_store.json", BASE_DIR);
    
    // Create logs directory if it doesn't exist
    mkdir(BASE_DIR, 0755);
    mkdir(LOG_DIR, 0755);
    
    // Open log file
    char log_filename[1024];
    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    snprintf(log_filename, sizeof(log_filename), "%s/nm_%04d%02d%02d_%02d%02d%02d.log",
             LOG_DIR, t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
             t->tm_hour, t->tm_min, t->tm_sec);
    
    log_file = fopen(log_filename, "w");
    if (!log_file) {
        perror("Failed to open log file");
        exit(EXIT_FAILURE);
    }
    
    // Initialize hash table
    memset(file_hash_table, 0, sizeof(file_hash_table));
    
    // Initialize LRU cache
    init_cache();
    
    // Initialize clients and storage servers
    memset(clients, 0, sizeof(clients));
    memset(storage_servers, 0, sizeof(storage_servers));
    
    // Load metadata
    load_metadata();
    
    printf("Name Server initialized with LRU cache (size: %d)\n", CACHE_SIZE);
}

void log_message(const char *level, const char *message, const char *ip, int port, const char *username) {
    pthread_mutex_lock(&log_mutex);
    
    time_t now = time(NULL);
    char timestamp[64];
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", localtime(&now));
    
    fprintf(log_file, "[%s] [%s] IP=%s PORT=%d USER=%s MSG=%s\n",
            timestamp, level, ip, port, username, message);
    fflush(log_file);
    
    // Also print to console for important messages
    if (strcmp(level, "ERROR") == 0 || strcmp(level, "INFO") == 0) {
        printf("[%s] [%s] %s\n", timestamp, level, message);
    }
    
    pthread_mutex_unlock(&log_mutex);
}

unsigned int hash_function(const char *str) {
    unsigned int hash = 5381;
    int c;
    while ((c = *str++))
        hash = ((hash << 5) + hash) + c;
    return hash % MAX_FILES;
}

// LRU Cache implementation
void init_cache() {
    file_cache.head = NULL;
    file_cache.tail = NULL;
    file_cache.size = 0;
    pthread_mutex_init(&file_cache.mutex, NULL);
}

void move_to_front(CacheNode *node) {
    if (node == file_cache.head) return;
    
    // Remove from current position
    if (node->prev) node->prev->next = node->next;
    if (node->next) node->next->prev = node->prev;
    if (node == file_cache.tail) file_cache.tail = node->prev;
    
    // Move to front
    node->prev = NULL;
    node->next = file_cache.head;
    if (file_cache.head) file_cache.head->prev = node;
    file_cache.head = node;
    if (!file_cache.tail) file_cache.tail = node;
}

FileMetadata *cache_get(const char *filename) {
    pthread_mutex_lock(&file_cache.mutex);
    
    CacheNode *current = file_cache.head;
    while (current) {
        if (strcmp(current->filename, filename) == 0) {
            current->last_access = time(NULL);
            move_to_front(current);
            pthread_mutex_unlock(&file_cache.mutex);
            return current->file;
        }
        current = current->next;
    }
    
    pthread_mutex_unlock(&file_cache.mutex);
    return NULL;
}

void cache_put(const char *filename, FileMetadata *file) {
    pthread_mutex_lock(&file_cache.mutex);
    
    // Check if already in cache
    CacheNode *current = file_cache.head;
    while (current) {
        if (strcmp(current->filename, filename) == 0) {
            current->file = file;
            current->last_access = time(NULL);
            move_to_front(current);
            pthread_mutex_unlock(&file_cache.mutex);
            return;
        }
        current = current->next;
    }
    
    // Create new node
    CacheNode *new_node = (CacheNode *)malloc(sizeof(CacheNode));
    strcpy(new_node->filename, filename);
    new_node->file = file;
    new_node->last_access = time(NULL);
    new_node->prev = NULL;
    new_node->next = file_cache.head;
    
    if (file_cache.head) {
        file_cache.head->prev = new_node;
    }
    file_cache.head = new_node;
    
    if (!file_cache.tail) {
        file_cache.tail = new_node;
    }
    
    file_cache.size++;
    
    // Evict LRU if cache is full
    if (file_cache.size > CACHE_SIZE) {
        CacheNode *lru = file_cache.tail;
        if (lru->prev) {
            lru->prev->next = NULL;
        }
        file_cache.tail = lru->prev;
        
    char log_msg[512];
    snprintf(log_msg, sizeof(log_msg), "Cache evicted (LRU): %s", lru->filename);
    log_message("INFO", log_msg, "0.0.0.0", 0, "cache");
        
        free(lru);
        file_cache.size--;
    }
    
    pthread_mutex_unlock(&file_cache.mutex);
}

void cache_remove(const char *filename) {
    pthread_mutex_lock(&file_cache.mutex);
    
    CacheNode *current = file_cache.head;
    while (current) {
        if (strcmp(current->filename, filename) == 0) {
            if (current->prev) current->prev->next = current->next;
            if (current->next) current->next->prev = current->prev;
            if (current == file_cache.head) file_cache.head = current->next;
            if (current == file_cache.tail) file_cache.tail = current->prev;
            
            free(current);
            file_cache.size--;
            break;
        }
        current = current->next;
    }
    
    pthread_mutex_unlock(&file_cache.mutex);
}

FileMetadata *lookup_file(const char *filename) {
    // First check cache
    FileMetadata *cached = cache_get(filename);
    if (cached && cached->active) {
        return cached;
    }
    
    // Cache miss - lookup in hash table
    unsigned int index = hash_function(filename);
    HashNode *node = file_hash_table[index];
    
    while (node) {
        if (strcmp(node->key, filename) == 0 && node->file->active) {
            // Add to cache
            cache_put(filename, node->file);
            return node->file;
        }
        node = node->next;
    }
    return NULL;
}

void insert_file(FileMetadata *file) {
    unsigned int index = hash_function(file->filename);
    
    HashNode *new_node = (HashNode *)malloc(sizeof(HashNode));
    strcpy(new_node->key, file->filename);
    new_node->file = file;
    new_node->next = file_hash_table[index];
    file_hash_table[index] = new_node;
    
    // Add to cache
    cache_put(file->filename, file);
}

int check_access(FileMetadata *file, const char *username, const char *required_mode) {
    // Owner has full access
    if (strcmp(file->owner, username) == 0) {
        return 1;
    }
    
    // Check access list
    AccessEntry *entry = file->access_list;
    while (entry) {
        if (strcmp(entry->username, username) == 0) {
            if (strcmp(required_mode, "R") == 0) {
                return (strstr(entry->mode, "R") != NULL || strstr(entry->mode, "W") != NULL);
            } else if (strcmp(required_mode, "W") == 0) {
                return (strstr(entry->mode, "W") != NULL);
            }
        }
        entry = entry->next;
    }
    return 0;
}

void *handle_connection(void *arg) {
    int socket_fd = *(int*)arg;
    free(arg);
    
    struct sockaddr_in addr;
    socklen_t addr_len = sizeof(addr);
    getpeername(socket_fd, (struct sockaddr*)&addr, &addr_len);
    char client_ip[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &addr.sin_addr, client_ip, INET_ADDRSTRLEN);
    
    char *request = read_request(socket_fd);
    if (!request) {
        close(socket_fd);
        return NULL;
    }
    
    // Parse command
    char cmd[64] = {0};
    parse_json_string(request, "cmd", cmd, sizeof(cmd));
    
    log_message("INFO", "Received command", client_ip, ntohs(addr.sin_port), cmd);
    
    if (strcmp(cmd, "register_client") == 0) {
        handle_register_client(socket_fd, request, client_ip);
    } else if (strcmp(cmd, "register_ss") == 0) {
        handle_register_ss(socket_fd, request, client_ip);
    } else {
        char username[MAX_USERNAME] = {0};
        parse_json_string(request, "username", username, sizeof(username));
        
        if (strcmp(cmd, "VIEW") == 0) {
            handle_view(socket_fd, request, username);
        } else if (strcmp(cmd, "LIST") == 0) {
            handle_list(socket_fd, username);
        } else if (strcmp(cmd, "CREATE") == 0) {
            handle_create(socket_fd, request, username);
        } else if (strcmp(cmd, "INFO") == 0) {
            handle_info(socket_fd, request, username);
        } else if (strcmp(cmd, "ADDACCESS") == 0) {
            handle_addaccess(socket_fd, request, username);
        } else if (strcmp(cmd, "REMACCESS") == 0) {
            handle_remaccess(socket_fd, request, username);
        } else if (strcmp(cmd, "DELETE") == 0) {
            handle_delete(socket_fd, request, username);
        } else if (strcmp(cmd, "READ") == 0 || strcmp(cmd, "WRITE") == 0 || 
                   strcmp(cmd, "STREAM") == 0 || strcmp(cmd, "UNDO") == 0) {
            handle_file_operation(socket_fd, request, username);
        } else if (strcmp(cmd, "EXEC") == 0) {
            handle_exec(socket_fd, request, username);
        } else {
            send_response(socket_fd, "{\"status\":\"ERR\",\"reason\":\"UNKNOWN_COMMAND\"}");
        }
    }
    
    free(request);
    close(socket_fd);
    return NULL;
}

void handle_register_client(int client_fd, const char *request, const char *client_ip) {
    char username[MAX_USERNAME] = {0};
    parse_json_string(request, "username", username, sizeof(username));
    
    pthread_mutex_lock(&clients_mutex);
    
    // Check if username already exists
    int existing_index = -1;
    for (int i = 0; i < client_count; i++) {
        if (strcmp(clients[i].username, username) == 0) {
            existing_index = i;
            break;
        }
    }
    
    if (existing_index >= 0) {
        // Update existing client entry
        strcpy(clients[existing_index].ip, client_ip);
        clients[existing_index].active = 1;
        clients[existing_index].connected_at = time(NULL);
        
        char log_msg[512];
        snprintf(log_msg, sizeof(log_msg), "Client re-registered: %s", username);
        log_message("INFO", log_msg, client_ip, 0, username);
        
        send_response(client_fd, "{\"status\":\"OK\",\"msg\":\"Registered successfully\"}");
    } else if (client_count < MAX_CLIENTS) {
        // Add new client
        strcpy(clients[client_count].username, username);
        clients[client_count].socket_fd = client_fd;
        strcpy(clients[client_count].ip, client_ip);
        clients[client_count].active = 1;
        clients[client_count].connected_at = time(NULL);
        client_count++;
        
        char log_msg[512];
        snprintf(log_msg, sizeof(log_msg), "Client registered: %s", username);
        log_message("INFO", log_msg, client_ip, 0, username);
        
        send_response(client_fd, "{\"status\":\"OK\",\"msg\":\"Registered successfully\"}");
    } else {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"MAX_CLIENTS_REACHED\"}");
    }
    
    pthread_mutex_unlock(&clients_mutex);
}

void handle_register_ss(int ss_fd, const char *request, const char *ss_ip) {
    char advertised_ip[INET_ADDRSTRLEN] = {0};
    parse_json_string(request, "ip", advertised_ip, sizeof(advertised_ip));
    int nm_port = parse_json_int(request, "nm_port");
    int client_port = parse_json_int(request, "client_port");

    // Decide which IP the name server should store for future connections.
    char resolved_ip[INET_ADDRSTRLEN] = {0};
    int advertised_valid = 0;
    if (advertised_ip[0] != '\0') {
        struct sockaddr_in tmp;
        advertised_valid = (inet_pton(AF_INET, advertised_ip, &tmp.sin_addr) == 1);
    }

    int use_observed_ip = 0;
    if (!advertised_valid || strcmp(advertised_ip, "0.0.0.0") == 0) {
        use_observed_ip = 1;
    } else if (strcmp(advertised_ip, "127.0.0.1") == 0 && ss_ip && strcmp(ss_ip, "127.0.0.1") != 0) {
        use_observed_ip = 1;
    } else if (strcmp(advertised_ip, "localhost") == 0 && ss_ip && strcmp(ss_ip, "127.0.0.1") != 0) {
        use_observed_ip = 1;
    }

    if (!use_observed_ip && advertised_valid) {
        strncpy(resolved_ip, advertised_ip, sizeof(resolved_ip) - 1);
    } else if (ss_ip && *ss_ip) {
        strncpy(resolved_ip, ss_ip, sizeof(resolved_ip) - 1);
    }

    if (resolved_ip[0] == '\0') {
        const char *fallback = advertised_ip[0] ? advertised_ip : "127.0.0.1";
        strncpy(resolved_ip, fallback, sizeof(resolved_ip) - 1);
    }
    resolved_ip[sizeof(resolved_ip) - 1] = '\0';

    int used_advertised_ip = (!use_observed_ip && advertised_valid);

    pthread_mutex_lock(&ss_mutex);
    
    // Check if this SS already exists (based on IP/port, considering both advertised and observed values)
    int existing_index = -1;
    for (int i = 0; i < ss_count; i++) {
        if (storage_servers[i].client_port != client_port) {
            continue;
        }
        if ((strcmp(storage_servers[i].ip, resolved_ip) == 0) ||
            (ss_ip && strcmp(storage_servers[i].ip, ss_ip) == 0) ||
            (advertised_ip[0] && strcmp(storage_servers[i].ip, advertised_ip) == 0)) {
            existing_index = i;
            break;
        }
    }
    
    int ss_index;
    if (existing_index >= 0) {
        // Update existing SS entry
        ss_index = existing_index;
        storage_servers[ss_index].nm_port = nm_port;
        storage_servers[ss_index].socket_fd = ss_fd;
        storage_servers[ss_index].active = 1;
        storage_servers[ss_index].connected_at = time(NULL);
        strncpy(storage_servers[ss_index].ip, resolved_ip, sizeof(storage_servers[ss_index].ip) - 1);
        storage_servers[ss_index].ip[sizeof(storage_servers[ss_index].ip) - 1] = '\0';
        
        // Free old files list
        if (storage_servers[ss_index].files) {
            for (int i = 0; i < storage_servers[ss_index].file_count; i++) {
                free(storage_servers[ss_index].files[i]);
            }
            free(storage_servers[ss_index].files);
            storage_servers[ss_index].files = NULL;
            storage_servers[ss_index].file_count = 0;
        }
    } else if (ss_count < MAX_STORAGE_SERVERS) {
        // Add new SS entry
        ss_index = ss_count;
        strncpy(storage_servers[ss_index].ip, resolved_ip, sizeof(storage_servers[ss_index].ip) - 1);
        storage_servers[ss_index].ip[sizeof(storage_servers[ss_index].ip) - 1] = '\0';
        storage_servers[ss_index].nm_port = nm_port;
        storage_servers[ss_index].client_port = client_port;
        storage_servers[ss_index].socket_fd = ss_fd;
        storage_servers[ss_index].active = 1;
        storage_servers[ss_index].connected_at = time(NULL);
        storage_servers[ss_index].files = NULL;
        storage_servers[ss_index].file_count = 0;
        ss_count++;
    } else {
        pthread_mutex_unlock(&ss_mutex);
        send_response(ss_fd, "{\"status\":\"ERR\",\"reason\":\"MAX_SS_REACHED\"}");
        return;
    }
    
    // Parse files list from JSON array
    const char *files_start = strstr(request, "\"files\":[");
    if (files_start) {
        files_start += 9; // Skip past "files":[

        const char *p = files_start;
        while (*p && *p != ']') {
            if (*p == '"') {
                p++;
                const char *start = p;
                while (*p && *p != '"') {
                    if (*p == '\\' && *(p + 1)) p++;
                    if (*p) p++;
                }
                size_t len = (size_t)(p - start);
                if (len > 0 && len < MAX_FILENAME) {
                    char *filename = (char *)malloc(len + 1);
                    if (filename) {
                        strncpy(filename, start, len);
                        filename[len] = '\0';

                        char **tmp = realloc(storage_servers[ss_index].files,
                                             sizeof(char *) * (storage_servers[ss_index].file_count + 1));
                        if (tmp) {
                            storage_servers[ss_index].files = tmp;
                            storage_servers[ss_index].files[storage_servers[ss_index].file_count++] = filename;
                        } else {
                            free(filename);
                        }
                    }
                }
            }
            if (*p) p++;
        }
    }
    
    if (!used_advertised_ip) {
        char warn_msg[512];
        snprintf(warn_msg, sizeof(warn_msg),
                 "Storage Server advertised '%s' but using observed IP %s",
                 advertised_ip[0] ? advertised_ip : "<none>", resolved_ip);
        log_message("INFO", warn_msg, resolved_ip, client_port, "SS");
    }

    char log_msg[512];
    if (existing_index >= 0) {
        snprintf(log_msg, sizeof(log_msg), "Storage Server re-registered: %s:%d (was offline)", resolved_ip, client_port);
        log_message("INFO", log_msg, resolved_ip, client_port, "SS");
        
        // Update all files that belong to this SS with new connection info
        pthread_mutex_lock(&files_mutex);
        int files_updated = 0;
        for (int i = 0; i < MAX_FILES; i++) {
            HashNode *node = file_hash_table[i];
            while (node) {
                FileMetadata *file = node->file;
                if (file->active && strcmp(file->ss_ip, resolved_ip) == 0 && file->ss_port == client_port) {
                    // File belongs to this SS - ensure it has the correct info
                    strcpy(file->ss_ip, resolved_ip);
                    file->ss_port = client_port;
                    
                    // Remove from cache to force fresh lookup
                    cache_remove(file->filename);
                    files_updated++;
                    
                    char update_msg[256];
                    snprintf(update_msg, sizeof(update_msg), "Updated file mapping: %s -> %s:%d", 
                             file->filename, resolved_ip, client_port);
                    log_message("INFO", update_msg, resolved_ip, client_port, "SS");
                }
                node = node->next;
            }
        }
        pthread_mutex_unlock(&files_mutex);
        
        snprintf(log_msg, sizeof(log_msg), "Re-registration complete: %d files updated", files_updated);
        log_message("INFO", log_msg, resolved_ip, client_port, "SS");
    } else {
        snprintf(log_msg, sizeof(log_msg), "Storage Server registered: %s:%d", resolved_ip, client_port);
        log_message("INFO", log_msg, resolved_ip, client_port, "SS");
    }
    
    send_response(ss_fd, "{\"status\":\"OK\",\"msg\":\"SS Registered successfully\"}");
    
    pthread_mutex_unlock(&ss_mutex);
}

void handle_view(int client_fd, const char *request, const char *username) {
    char flags[16] = {0};
    parse_json_string(request, "flags", flags, sizeof(flags));
    
    int show_all = (strstr(flags, "a") != NULL);
    int show_details = (strstr(flags, "l") != NULL);
    
    char response[BUFFER_SIZE] = {0};
    
    if (show_details) {
        strcpy(response, "{\"status\":\"OK\",\"files\":[");
    } else {
        strcpy(response, "{\"status\":\"OK\",\"files\":[");
    }
    
    pthread_mutex_lock(&files_mutex);
    
    int first = 1;
    for (int i = 0; i < MAX_FILES; i++) {
        HashNode *node = file_hash_table[i];
        while (node) {
            FileMetadata *file = node->file;
            if (file->active) {
                int has_access = show_all || check_access(file, username, "R");
                
                if (has_access) {
                    if (!first) strcat(response, ",");
                    first = 0;
                    
                    // Start with cached stats
                    int words = file->words;
                    int chars = file->chars;
                    int bytes = file->bytes;
                    
                    // Try to get fresh stats from SS, update if successful
                    int temp_words = 0, temp_chars = 0, temp_bytes = 0;
                    if (request_file_stats(file->ss_ip, file->ss_port, file->filename, &temp_words, &temp_chars, &temp_bytes)) {
                        words = temp_words;
                        chars = temp_chars;
                        bytes = temp_bytes;
                        file->words = words;
                        file->chars = chars;
                        file->bytes = bytes;
                    }

                    if (show_details) {
                        char entry[512];
                        struct tm *tm_info = localtime(&file->last_accessed);
                        char timestamp[32];
                        strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M", tm_info);

                        snprintf(entry, sizeof(entry),
                                "{\"filename\":\"%s\",\"owner\":\"%s\",\"words\":%d,\"chars\":%d,\"bytes\":%d,\"last_accessed\":\"%s\"}",
                                file->filename, file->owner, words, chars, bytes, timestamp);
                        strcat(response, entry);
                    } else {
                        char entry[300];
                        snprintf(entry, sizeof(entry), "\"%s\"", file->filename);
                        strcat(response, entry);
                    }
                }
            }
            node = node->next;
        }
    }
    
    strcat(response, "]}");
    
    pthread_mutex_unlock(&files_mutex);
    
    log_message("INFO", "VIEW command executed", "0.0.0.0", 0, username);
    send_response(client_fd, response);
}

void handle_list(int client_fd, const char *username) {
    char response[BUFFER_SIZE] = "{\"status\":\"OK\",\"users\":[";
    
    pthread_mutex_lock(&clients_mutex);
    
    int first = 1;
    for (int i = 0; i < client_count; i++) {
        // Show ALL registered users, not just currently active ones
        if (!first) strcat(response, ",");
        first = 0;
        
        char entry[128];
        snprintf(entry, sizeof(entry), "\"%s\"", clients[i].username);
        strcat(response, entry);
    }
    
    strcat(response, "]}");
    
    pthread_mutex_unlock(&clients_mutex);
    
    log_message("INFO", "LIST command executed", "0.0.0.0", 0, username);
    send_response(client_fd, response);
}

void handle_create(int client_fd, const char *request, const char *username) {
    char filename[MAX_FILENAME] = {0};
    parse_json_string(request, "filename", filename, sizeof(filename));
    if (strlen(filename) == 0) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"BAD_REQUEST\"}");
        return;
    }

    pthread_mutex_lock(&files_mutex);
    if (lookup_file(filename)) {
        pthread_mutex_unlock(&files_mutex);
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"ALREADY_EXISTS\"}");
        return;
    }
    pthread_mutex_unlock(&files_mutex);

    pthread_mutex_lock(&ss_mutex);
    if (ss_count == 0) {
        pthread_mutex_unlock(&ss_mutex);
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"NO_SS_AVAILABLE\"}");
        return;
    }

    // Try each available storage server in sequence until one succeeds
    char ss_ip[INET_ADDRSTRLEN] = {0};
    int ss_port = 0;
    int ss_fd = -1;
    int success = 0;
    char ss_response[512] = {0};
    
    static int next_ss_index = 0;  // Round-robin counter
    int start_index = next_ss_index;
    
    for (int attempt = 0; attempt < ss_count; attempt++) {
        int ss_index = (start_index + attempt) % ss_count;
        
        if (!storage_servers[ss_index].active) {
            continue;  // Skip inactive storage servers
        }
        
        strcpy(ss_ip, storage_servers[ss_index].ip);
        ss_port = storage_servers[ss_index].client_port;
        
        pthread_mutex_unlock(&ss_mutex);
        
        // Try to connect to this SS
        ss_fd = socket(AF_INET, SOCK_STREAM, 0);
        if (ss_fd < 0) {
            pthread_mutex_lock(&ss_mutex);
            continue;
        }

        struct sockaddr_in ss_addr;
        ss_addr.sin_family = AF_INET;
        ss_addr.sin_port = htons(ss_port);
        inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr);

        if (connect(ss_fd, (struct sockaddr *)&ss_addr, sizeof(ss_addr)) < 0) {
            close(ss_fd);
            ss_fd = -1;
            pthread_mutex_lock(&ss_mutex);
            continue;
        }

        // Send CREATE request
        char ss_request[512];
        int len = snprintf(ss_request, sizeof(ss_request),
                           "{\"cmd\":\"CREATE\",\"filename\":\"%s\",\"content\":\"\"}\n",
                           filename);
        send(ss_fd, ss_request, len, 0);

        // Receive response
        int bytes = recv(ss_fd, ss_response, sizeof(ss_response) - 1, 0);
        close(ss_fd);
        ss_fd = -1;
        
        if (bytes <= 0) {
            pthread_mutex_lock(&ss_mutex);
            continue;
        }
        
        ss_response[bytes] = '\0';

        if (strstr(ss_response, "\"status\":\"ERR\"")) {
            pthread_mutex_lock(&ss_mutex);
            continue;  // Try next SS
        }
        
        // Success! Update round-robin counter for next time
        next_ss_index = (ss_index + 1) % ss_count;
        success = 1;
        pthread_mutex_lock(&ss_mutex);
        break;
    }
    
    pthread_mutex_unlock(&ss_mutex);
    
    if (!success) {
        // All storage servers failed
        if (strlen(ss_response) > 0 && strstr(ss_response, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(ss_response, "reason", reason, sizeof(reason));
            if (strlen(reason) == 0) strcpy(reason, "ALL_SS_FAILED");
            char err[256];
            snprintf(err, sizeof(err), "{\"status\":\"ERR\",\"reason\":\"%s\"}", reason);
            send_response(client_fd, err);
        } else {
            send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"ALL_SS_DOWN\"}");
        }
        return;
    }

    FileMetadata *file = (FileMetadata *)malloc(sizeof(FileMetadata));
    if (!file) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"UNKNOWN\"}");
        return;
    }

    memset(file, 0, sizeof(*file));
    strcpy(file->filename, filename);
    strcpy(file->owner, username);
    strcpy(file->ss_ip, ss_ip);
    file->ss_port = ss_port;
    file->backup_ss_ip[0] = '\0';  // Initialize backup fields
    file->backup_ss_port = 0;
    file->access_list = NULL;
    file->active = 1;
    file->created_at = time(NULL);
    file->last_modified = file->created_at;
    file->last_accessed = file->created_at;
    strcpy(file->last_accessed_by, username);
    file->words = 0;
    file->chars = 0;
    file->bytes = 0;
    
    // Try to create backup on another SS
    pthread_mutex_lock(&ss_mutex);
    char debug_log[512];
    snprintf(debug_log, sizeof(debug_log), "Backup attempt: ss_count=%d for file %s", ss_count, filename);
    log_message("INFO", debug_log, "0.0.0.0", 0, "system");
    
    if (ss_count > 1) {
        // Find a different SS for backup
        for (int i = 0; i < ss_count; i++) {
            snprintf(debug_log, sizeof(debug_log), 
                    "Checking SS[%d]: active=%d, ip=%s:%d vs primary %s:%d", 
                    i, storage_servers[i].active, storage_servers[i].ip, 
                    storage_servers[i].client_port, ss_ip, ss_port);
            log_message("INFO", debug_log, "0.0.0.0", 0, "system");
            
            if (storage_servers[i].active && 
                (strcmp(storage_servers[i].ip, ss_ip) != 0 || storage_servers[i].client_port != ss_port)) {
                
                char backup_ip[INET_ADDRSTRLEN];
                int backup_port = storage_servers[i].client_port;
                strcpy(backup_ip, storage_servers[i].ip);
                
                snprintf(debug_log, sizeof(debug_log), 
                        "Attempting backup creation on %s:%d", backup_ip, backup_port);
                log_message("INFO", debug_log, "0.0.0.0", 0, "system");
                pthread_mutex_unlock(&ss_mutex);
                
                // Try to create backup
                int backup_fd = socket(AF_INET, SOCK_STREAM, 0);
                if (backup_fd >= 0) {
                    struct sockaddr_in backup_addr;
                    backup_addr.sin_family = AF_INET;
                    backup_addr.sin_port = htons(backup_port);
                    inet_pton(AF_INET, backup_ip, &backup_addr.sin_addr);
                    
                    if (connect(backup_fd, (struct sockaddr *)&backup_addr, sizeof(backup_addr)) == 0) {
                        char backup_request[512];
                        int len = snprintf(backup_request, sizeof(backup_request),
                                         "{\"cmd\":\"CREATE\",\"filename\":\"%s\",\"content\":\"\"}\n",
                                         filename);
                        send(backup_fd, backup_request, len, 0);
                        
                        char backup_resp[512];
                        int bytes = recv(backup_fd, backup_resp, sizeof(backup_resp) - 1, 0);
                        if (bytes > 0) {
                            backup_resp[bytes] = '\0';
                            if (strstr(backup_resp, "\"status\":\"OK\"")) {
                                strcpy(file->backup_ss_ip, backup_ip);
                                file->backup_ss_port = backup_port;
                                
                                char backup_log[512];
                                snprintf(backup_log, sizeof(backup_log), 
                                       "Backup created for %s on SS %s:%d", filename, backup_ip, backup_port);
                                log_message("INFO", backup_log, "0.0.0.0", 0, "system");
                            } else if (strstr(backup_resp, "ALREADY_EXISTS")) {
                                // File exists on backup SS, delete it first then retry
                                snprintf(debug_log, sizeof(debug_log), 
                                        "Backup file exists, deleting and retrying");
                                log_message("INFO", debug_log, "0.0.0.0", 0, "system");
                                
                                // Send DELETE command
                                char delete_req[512];
                                len = snprintf(delete_req, sizeof(delete_req),
                                             "{\"cmd\":\"DELETE\",\"filename\":\"%s\"}\n", filename);
                                send(backup_fd, delete_req, len, 0);
                                recv(backup_fd, backup_resp, sizeof(backup_resp) - 1, 0);
                                
                                // Retry CREATE
                                len = snprintf(backup_request, sizeof(backup_request),
                                             "{\"cmd\":\"CREATE\",\"filename\":\"%s\",\"content\":\"\"}\n",
                                             filename);
                                send(backup_fd, backup_request, len, 0);
                                bytes = recv(backup_fd, backup_resp, sizeof(backup_resp) - 1, 0);
                                
                                if (bytes > 0) {
                                    backup_resp[bytes] = '\0';
                                    if (strstr(backup_resp, "\"status\":\"OK\"")) {
                                        strcpy(file->backup_ss_ip, backup_ip);
                                        file->backup_ss_port = backup_port;
                                        
                                        char backup_log[512];
                                        snprintf(backup_log, sizeof(backup_log), 
                                               "Backup created for %s on SS %s:%d (after cleanup)", 
                                               filename, backup_ip, backup_port);
                                        log_message("INFO", backup_log, "0.0.0.0", 0, "system");
                                    }
                                }
                            } else {
                                snprintf(debug_log, sizeof(debug_log), 
                                        "Backup failed: response=%s", backup_resp);
                                log_message("INFO", debug_log, "0.0.0.0", 0, "system");
                            }
                        } else {
                            snprintf(debug_log, sizeof(debug_log), 
                                    "Backup failed: no response from SS");
                            log_message("INFO", debug_log, "0.0.0.0", 0, "system");
                        }
                        close(backup_fd);
                    } else {
                        snprintf(debug_log, sizeof(debug_log), 
                                "Backup failed: cannot connect to %s:%d", backup_ip, backup_port);
                        log_message("INFO", debug_log, "0.0.0.0", 0, "system");
                        close(backup_fd);
                    }
                } else {
                    snprintf(debug_log, sizeof(debug_log), 
                            "Backup failed: socket creation failed");
                    log_message("INFO", debug_log, "0.0.0.0", 0, "system");
                }
                pthread_mutex_lock(&ss_mutex);
                break;
            }
        }
    } else {
        snprintf(debug_log, sizeof(debug_log), 
                "Backup skipped: only %d storage server(s) available", ss_count);
        log_message("INFO", debug_log, "0.0.0.0", 0, "system");
    }
    pthread_mutex_unlock(&ss_mutex);

    pthread_mutex_lock(&files_mutex);
    if (lookup_file(filename)) {
        pthread_mutex_unlock(&files_mutex);
        free(file);
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"ALREADY_EXISTS\"}");
        return;
    }
    insert_file(file);
    pthread_mutex_unlock(&files_mutex);

    char response[256];
    snprintf(response, sizeof(response),
             "{\"status\":\"OK\",\"ss_ip\":\"%s\",\"ss_port\":%d}",
             ss_ip, ss_port);

    char log_msg[512];
    snprintf(log_msg, sizeof(log_msg), "File created: %s by %s on SS %s:%d", filename, username, ss_ip, ss_port);
    log_message("INFO", log_msg, "0.0.0.0", 0, username);

    save_metadata();
    send_response(client_fd, response);
}

void handle_info(int client_fd, const char *request, const char *username) {
    char filename[MAX_FILENAME] = {0};
    parse_json_string(request, "filename", filename, sizeof(filename));
    
    pthread_mutex_lock(&files_mutex);
    
    FileMetadata *file = lookup_file(filename);
    if (!file) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"FILE_NOT_FOUND\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    char access_json[1024];
    access_json[0] = '\0';
    strcat(access_json, "[");

    char temp[256];
    snprintf(temp, sizeof(temp), "{\"user\":\"%s\",\"mode\":\"RW\"}", file->owner);
    strcat(access_json, temp);

    AccessEntry *entry = file->access_list;
    while (entry) {
        snprintf(temp, sizeof(temp), ",{\"user\":\"%s\",\"mode\":\"%s\"}", entry->username, entry->mode);
        strcat(access_json, temp);
        entry = entry->next;
    }

    strcat(access_json, "]");

    char created_str[64], modified_str[64], accessed_str[64];
    struct tm *tm_info;

    tm_info = localtime(&file->created_at);
    strftime(created_str, sizeof(created_str), "%Y-%m-%d %H:%M:%S", tm_info);

    tm_info = localtime(&file->last_modified);
    strftime(modified_str, sizeof(modified_str), "%Y-%m-%d %H:%M:%S", tm_info);

    tm_info = localtime(&file->last_accessed);
    strftime(accessed_str, sizeof(accessed_str), "%Y-%m-%d %H:%M:%S", tm_info);

    char file_owner[MAX_USERNAME];
    char file_ss_ip[INET_ADDRSTRLEN];
    int file_ss_port = file->ss_port;
    char last_accessed_by[MAX_USERNAME];

    strcpy(file_owner, file->owner);
    strcpy(file_ss_ip, file->ss_ip);
    strcpy(last_accessed_by, file->last_accessed_by);
    
    // Get cached stats
    int words = file->words;
    int chars = file->chars;
    int bytes = file->bytes;

    pthread_mutex_unlock(&files_mutex);

    // Try to get fresh stats from SS, update cache if successful
    int temp_words = 0, temp_chars = 0, temp_bytes = 0;
    if (request_file_stats(file_ss_ip, file_ss_port, filename, &temp_words, &temp_chars, &temp_bytes)) {
        words = temp_words;
        chars = temp_chars;
        bytes = temp_bytes;
        
        // Update cache
        pthread_mutex_lock(&files_mutex);
        file->words = words;
        file->chars = chars;
        file->bytes = bytes;
        pthread_mutex_unlock(&files_mutex);
        save_metadata();
    }

    char response[BUFFER_SIZE];
    snprintf(response, sizeof(response),
            "{\"status\":\"OK\",\"filename\":\"%s\",\"owner\":\"%s\",\"created_at\":\"%s\",\"last_modified\":\"%s\",\"last_accessed\":\"%s\",\"last_accessed_by\":\"%s\",\"words\":%d,\"chars\":%d,\"bytes\":%d,\"access\":%s,\"ss_ip\":\"%s\",\"ss_port\":%d}",
            filename, file_owner, created_str, modified_str, accessed_str, last_accessed_by,
            words, chars, bytes, access_json, file_ss_ip, file_ss_port);

    log_message("INFO", "INFO command executed", "0.0.0.0", 0, username);
    send_response(client_fd, response);
}

void handle_addaccess(int client_fd, const char *request, const char *username) {
    char filename[MAX_FILENAME] = {0};
    char target[MAX_USERNAME] = {0};
    char mode[3] = {0};
    
    parse_json_string(request, "filename", filename, sizeof(filename));
    parse_json_string(request, "target", target, sizeof(target));
    parse_json_string(request, "mode", mode, sizeof(mode));
    
    pthread_mutex_lock(&files_mutex);
    
    FileMetadata *file = lookup_file(filename);
    if (!file) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"FILE_NOT_FOUND\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    // Check if requester is owner
    if (strcmp(file->owner, username) != 0) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"UNAUTHORIZED\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    // Check if access entry already exists
    AccessEntry *entry = file->access_list;
    while (entry) {
        if (strcmp(entry->username, target) == 0) {
            strcpy(entry->mode, mode);
            send_response(client_fd, "{\"status\":\"OK\",\"msg\":\"Access updated\"}");
            pthread_mutex_unlock(&files_mutex);
            save_metadata();
            return;
        }
        entry = entry->next;
    }
    
    // Add new access entry
    AccessEntry *new_entry = (AccessEntry *)malloc(sizeof(AccessEntry));
    strcpy(new_entry->username, target);
    strcpy(new_entry->mode, mode);
    new_entry->next = file->access_list;
    file->access_list = new_entry;
    
    pthread_mutex_unlock(&files_mutex);
    
    char log_msg[512];
    snprintf(log_msg, sizeof(log_msg), "Access added: %s to %s for %s", mode, target, filename);
    log_message("INFO", log_msg, "0.0.0.0", 0, username);
    
    save_metadata();
    send_response(client_fd, "{\"status\":\"OK\",\"msg\":\"Access granted\"}");
}

void handle_remaccess(int client_fd, const char *request, const char *username) {
    char filename[MAX_FILENAME] = {0};
    char target[MAX_USERNAME] = {0};
    
    parse_json_string(request, "filename", filename, sizeof(filename));
    parse_json_string(request, "target", target, sizeof(target));
    
    pthread_mutex_lock(&files_mutex);
    
    FileMetadata *file = lookup_file(filename);
    if (!file) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"FILE_NOT_FOUND\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    // Check if requester is owner
    if (strcmp(file->owner, username) != 0) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"UNAUTHORIZED\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    // Remove access entry
    AccessEntry **indirect = &file->access_list;
    while (*indirect) {
        if (strcmp((*indirect)->username, target) == 0) {
            AccessEntry *to_free = *indirect;
            *indirect = (*indirect)->next;
            free(to_free);
            send_response(client_fd, "{\"status\":\"OK\",\"msg\":\"Access removed\"}");
            pthread_mutex_unlock(&files_mutex);
            save_metadata();
            return;
        }
        indirect = &(*indirect)->next;
    }
    
    send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"ACCESS_NOT_FOUND\"}");
    pthread_mutex_unlock(&files_mutex);
}

void handle_file_operation(int client_fd, const char *request, const char *username) {
    char cmd[64] = {0};
    char filename[MAX_FILENAME] = {0};
    
    parse_json_string(request, "cmd", cmd, sizeof(cmd));
    parse_json_string(request, "filename", filename, sizeof(filename));
    
    pthread_mutex_lock(&files_mutex);
    
    FileMetadata *file = lookup_file(filename);
    if (!file) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"FILE_NOT_FOUND\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    // Check access
    const char *required_mode = (strcmp(cmd, "READ") == 0 || strcmp(cmd, "STREAM") == 0) ? "R" : "W";
    if (!check_access(file, username, required_mode)) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"UNAUTHORIZED\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    // Update last accessed timestamp and user
    file->last_accessed = time(NULL);
    strcpy(file->last_accessed_by, username);
    
    // If it's a write operation, also update last_modified
    if (strcmp(cmd, "WRITE") == 0 || strcmp(cmd, "UNDO") == 0) {
        file->last_modified = time(NULL);
    }
    
    // Check if primary SS is active, if not use backup
    char *ss_ip_to_use = file->ss_ip;
    int ss_port_to_use = file->ss_port;
    int using_backup = 0;
    
    // Check if primary SS is alive by trying to connect
    int primary_alive = 0;
    int test_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (test_fd >= 0) {
        struct sockaddr_in test_addr;
        test_addr.sin_family = AF_INET;
        test_addr.sin_port = htons(file->ss_port);
        inet_pton(AF_INET, file->ss_ip, &test_addr.sin_addr);
        
        // Set socket timeout to avoid long delays
        struct timeval timeout;
        timeout.tv_sec = 1;
        timeout.tv_usec = 0;
        setsockopt(test_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(test_fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        
        if (connect(test_fd, (struct sockaddr *)&test_addr, sizeof(test_addr)) == 0) {
            primary_alive = 1;
        }
        close(test_fd);
    }
    
    // If primary is dead and backup exists, use backup
    if (!primary_alive && file->backup_ss_ip[0] != '\0' && file->backup_ss_port != 0) {
        ss_ip_to_use = file->backup_ss_ip;
        ss_port_to_use = file->backup_ss_port;
        using_backup = 1;
        
        char log_msg[512];
        snprintf(log_msg, sizeof(log_msg), "Primary SS down for %s, using backup %s:%d", 
                 filename, ss_ip_to_use, ss_port_to_use);
        log_message("INFO", log_msg, "0.0.0.0", 0, username);
    }
    
    // Return SS information
    char response[256];
    snprintf(response, sizeof(response),
            "{\"status\":\"OK\",\"ss_ip\":\"%s\",\"ss_port\":%d}",
            ss_ip_to_use, ss_port_to_use);
    
    char log_msg[512];
    snprintf(log_msg, sizeof(log_msg), "%s operation: %s by %s (SS: %s:%d%s)", 
             cmd, filename, username, ss_ip_to_use, ss_port_to_use,
             using_backup ? " [BACKUP]" : "");
    log_message("INFO", log_msg, "0.0.0.0", 0, username);
    
    pthread_mutex_unlock(&files_mutex);
    
    save_metadata();
    send_response(client_fd, response);
}

void handle_delete(int client_fd, const char *request, const char *username) {
    char filename[MAX_FILENAME] = {0};
    parse_json_string(request, "filename", filename, sizeof(filename));
    
    pthread_mutex_lock(&files_mutex);
    
    FileMetadata *file = lookup_file(filename);
    if (!file) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"FILE_NOT_FOUND\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    // Check if requester is owner
    if (strcmp(file->owner, username) != 0) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"UNAUTHORIZED\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    // Mark file as inactive
    file->active = 0;
    
    // Remove from cache
    cache_remove(filename);
    
    // Save SS info before unlocking
    char ss_ip[INET_ADDRSTRLEN];
    char backup_ss_ip[INET_ADDRSTRLEN];
    int ss_port = file->ss_port;
    int backup_ss_port = file->backup_ss_port;
    strcpy(ss_ip, file->ss_ip);
    strcpy(backup_ss_ip, file->backup_ss_ip);
    
    pthread_mutex_unlock(&files_mutex);
    
    // Forward DELETE to primary SS
    int ss_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (ss_fd >= 0) {
        struct sockaddr_in ss_addr;
        ss_addr.sin_family = AF_INET;
        ss_addr.sin_port = htons(ss_port);
        inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr);
        
        if (connect(ss_fd, (struct sockaddr *)&ss_addr, sizeof(ss_addr)) == 0) {
            char ss_request[512];
            snprintf(ss_request, sizeof(ss_request),
                     "{\"cmd\":\"DELETE\",\"filename\":\"%s\"}\n",
                     filename);
            send(ss_fd, ss_request, strlen(ss_request), 0);
            
            // Wait for response (optional)
            char ss_response[BUFFER_SIZE];
            recv(ss_fd, ss_response, sizeof(ss_response) - 1, 0);
        }
        close(ss_fd);
    }
    
    // Forward DELETE to backup SS if it exists
    if (backup_ss_ip[0] != '\0' && backup_ss_port != 0) {
        int backup_fd = socket(AF_INET, SOCK_STREAM, 0);
        if (backup_fd >= 0) {
            struct sockaddr_in backup_addr;
            backup_addr.sin_family = AF_INET;
            backup_addr.sin_port = htons(backup_ss_port);
            inet_pton(AF_INET, backup_ss_ip, &backup_addr.sin_addr);
            
            if (connect(backup_fd, (struct sockaddr *)&backup_addr, sizeof(backup_addr)) == 0) {
                char backup_request[512];
                snprintf(backup_request, sizeof(backup_request),
                         "{\"cmd\":\"DELETE\",\"filename\":\"%s\"}\n",
                         filename);
                send(backup_fd, backup_request, strlen(backup_request), 0);
                
                // Wait for response (optional)
                char backup_response[BUFFER_SIZE];
                recv(backup_fd, backup_response, sizeof(backup_response) - 1, 0);
            }
            close(backup_fd);
        }
    }
    
    char log_msg[512];
    snprintf(log_msg, sizeof(log_msg), "File deleted: %s by %s", filename, username);
    log_message("INFO", log_msg, "0.0.0.0", 0, username);
    
    save_metadata();
    send_response(client_fd, "{\"status\":\"OK\",\"msg\":\"File deleted\"}");
}

void handle_exec(int client_fd, const char *request, const char *username) {
    char filename[MAX_FILENAME] = {0};
    parse_json_string(request, "filename", filename, sizeof(filename));
    
    pthread_mutex_lock(&files_mutex);
    
    FileMetadata *file = lookup_file(filename);
    if (!file) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"FILE_NOT_FOUND\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    // Check read access
    if (!check_access(file, username, "R")) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"UNAUTHORIZED\"}");
        pthread_mutex_unlock(&files_mutex);
        return;
    }
    
    // Update last accessed timestamp and user
    file->last_accessed = time(NULL);
    strcpy(file->last_accessed_by, username);
    
    char ss_ip[INET_ADDRSTRLEN];
    int ss_port = file->ss_port;
    strcpy(ss_ip, file->ss_ip);
    
    pthread_mutex_unlock(&files_mutex);
    
    // Connect to SS to get file content
    int ss_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (ss_fd < 0) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"SS_CONNECTION_FAILED\"}");
        return;
    }
    
    struct sockaddr_in ss_addr;
    ss_addr.sin_family = AF_INET;
    ss_addr.sin_port = htons(ss_port);
    inet_pton(AF_INET, ss_ip, &ss_addr.sin_addr);
    
    if (connect(ss_fd, (struct sockaddr *)&ss_addr, sizeof(ss_addr)) < 0) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"SS_CONNECTION_FAILED\"}");
        close(ss_fd);
        return;
    }
    
    // Request file content from SS
    char ss_request[512];
    snprintf(ss_request, sizeof(ss_request),
             "{\"cmd\":\"READ\",\"username\":\"%s\",\"filename\":\"%s\"}\n",
             username, filename);
    send(ss_fd, ss_request, strlen(ss_request), 0);
    
    // Receive file content
    char *ss_response = (char *)malloc(BUFFER_SIZE);
    if (!ss_response) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"MEMORY_ERROR\"}");
        close(ss_fd);
        return;
    }
    
    int bytes_read = recv(ss_fd, ss_response, BUFFER_SIZE - 1, 0);
    close(ss_fd);
    
    if (bytes_read <= 0) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"SS_READ_FAILED\"}");
        free(ss_response);
        return;
    }
    ss_response[bytes_read] = '\0';
    
    // Parse content from JSON response
    char content[BUFFER_SIZE] = {0};
    const char *content_start = strstr(ss_response, "\"content\":\"");
    if (content_start) {
        content_start += 11; // Skip past "content":"
        const char *content_end = strchr(content_start, '"');
        if (content_end) {
            int content_len = content_end - content_start;
            if (content_len < BUFFER_SIZE) {
                strncpy(content, content_start, content_len);
                content[content_len] = '\0';
            }
        }
    }
    
    free(ss_response);
    
    if (strlen(content) == 0) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"EMPTY_FILE\"}");
        return;
    }
    
    // Unescape the content (convert \n to actual newlines, etc.)
    char unescaped_content[BUFFER_SIZE];
    int j = 0;
    for (int i = 0; i < (int)strlen(content) && j < BUFFER_SIZE - 1; i++) {
        if (content[i] == '\\' && content[i+1] == 'n') {
            unescaped_content[j++] = '\n';
            i++;
        } else if (content[i] == '\\' && content[i+1] == 'r') {
            unescaped_content[j++] = '\r';
            i++;
        } else if (content[i] == '\\' && content[i+1] == 't') {
            unescaped_content[j++] = '\t';
            i++;
        } else if (content[i] == '\\' && content[i+1] == '\\') {
            unescaped_content[j++] = '\\';
            i++;
        } else if (content[i] == '\\' && content[i+1] == '"') {
            unescaped_content[j++] = '"';
            i++;
        } else {
            unescaped_content[j++] = content[i];
        }
    }
    unescaped_content[j] = '\0';
    
    // Execute commands and capture output
    char exec_output[BUFFER_SIZE * 2] = {0};
    FILE *pipe = popen(unescaped_content, "r");
    if (!pipe) {
        send_response(client_fd, "{\"status\":\"ERR\",\"reason\":\"EXEC_FAILED\"}");
        return;
    }
    
    char buffer[1024];
    while (fgets(buffer, sizeof(buffer), pipe) != NULL) {
        if (strlen(exec_output) + strlen(buffer) < sizeof(exec_output) - 1) {
            strcat(exec_output, buffer);
        }
    }
    
    int exit_code = pclose(pipe);
    
    // Escape output for JSON (simple escape for quotes and newlines)
    char escaped_output[BUFFER_SIZE * 2];
    int k = 0;
    for (int i = 0; i < (int)strlen(exec_output) && k < (int)sizeof(escaped_output) - 2; i++) {
        if (exec_output[i] == '"') {
            escaped_output[k++] = '\\';
            escaped_output[k++] = '"';
        } else if (exec_output[i] == '\n') {
            escaped_output[k++] = '\\';
            escaped_output[k++] = 'n';
        } else if (exec_output[i] == '\r') {
            escaped_output[k++] = '\\';
            escaped_output[k++] = 'r';
        } else if (exec_output[i] == '\t') {
            escaped_output[k++] = '\\';
            escaped_output[k++] = 't';
        } else if (exec_output[i] == '\\') {
            escaped_output[k++] = '\\';
            escaped_output[k++] = '\\';
        } else {
            escaped_output[k++] = exec_output[i];
        }
    }
    escaped_output[k] = '\0';
    
    // Send response with output
    char response[BUFFER_SIZE * 3];
    snprintf(response, sizeof(response),
             "{\"status\":\"OK\",\"output\":\"%s\",\"exit_code\":%d}",
             escaped_output, WEXITSTATUS(exit_code));
    send_response(client_fd, response);
    
    char log_msg[512];
    snprintf(log_msg, sizeof(log_msg), "EXEC: %s by %s (exit_code=%d)", 
             filename, username, WEXITSTATUS(exit_code));
    log_message("INFO", log_msg, "0.0.0.0", 0, username);
    
    save_metadata();
}

void send_response(int fd, const char *response) {
    int len = strlen(response);
    send(fd, response, len, 0);
}

char *read_request(int fd) {
    char *buffer = (char *)malloc(BUFFER_SIZE);
    if (!buffer) return NULL;
    
    int bytes_read = recv(fd, buffer, BUFFER_SIZE - 1, 0);
    if (bytes_read <= 0) {
        free(buffer);
        return NULL;
    }
    
    buffer[bytes_read] = '\0';
    return buffer;
}

void parse_json_string(const char *json, const char *key, char *value, int max_len) {
    char search_key[128];
    snprintf(search_key, sizeof(search_key), "\"%s\"", key);
    
    const char *pos = strstr(json, search_key);
    if (!pos) return;
    
    pos = strchr(pos, ':');
    if (!pos) return;
    pos++;
    
    while (*pos == ' ' || *pos == '\t') pos++;
    
    if (*pos == '"') {
        pos++;
        const char *end = strchr(pos, '"');
        if (end) {
            int len = end - pos;
            if (len >= max_len) len = max_len - 1;
            strncpy(value, pos, len);
            value[len] = '\0';
        }
    }
}

int parse_json_int(const char *json, const char *key) {
    char search_key[128];
    snprintf(search_key, sizeof(search_key), "\"%s\"", key);
    
    const char *pos = strstr(json, search_key);
    if (!pos) return 0;
    
    pos = strchr(pos, ':');
    if (!pos) return 0;
    pos++;
    
    while (*pos == ' ' || *pos == '\t') pos++;
    
    return atoi(pos);
}

void save_metadata() {
    FILE *fp = fopen(METADATA_FILE, "w");
    if (!fp) return;
    
    fprintf(fp, "{\n  \"users\": [");

    int first = 1;
    for (int i = 0; i < client_count; i++) {
        // Save ALL registered users, not just active ones
        if (!first) fprintf(fp, ",");
        first = 0;
        fprintf(fp, "\"%s\"", clients[i].username);
    }

    fprintf(fp, "],\n  \"files\": {\n");

    first = 1;
    for (int i = 0; i < MAX_FILES; i++) {
        HashNode *node = file_hash_table[i];
        while (node) {
            FileMetadata *file = node->file;
            if (file->active) {
                if (!first) fprintf(fp, ",\n");
                first = 0;

                // Format timestamps
                char created_str[64], modified_str[64], accessed_str[64];
                struct tm *tm_info;
                
                tm_info = localtime(&file->created_at);
                strftime(created_str, sizeof(created_str), "%Y-%m-%d %H:%M:%S", tm_info);
                
                tm_info = localtime(&file->last_modified);
                strftime(modified_str, sizeof(modified_str), "%Y-%m-%d %H:%M:%S", tm_info);
                
                tm_info = localtime(&file->last_accessed);
                strftime(accessed_str, sizeof(accessed_str), "%Y-%m-%d %H:%M:%S", tm_info);

                fprintf(fp, "    \"%s\": {\"owner\": \"%s\", \"ss_ip\": \"%s\", \"ss_port\": %d, \"backup_ss_ip\": \"%s\", \"backup_ss_port\": %d, \"created_at\": \"%s\", \"last_modified\": \"%s\", \"last_accessed\": \"%s\", \"last_accessed_by\": \"%s\", \"words\": %d, \"chars\": %d, \"bytes\": %d, \"access\": [",
                        file->filename, file->owner, file->ss_ip, file->ss_port, file->backup_ss_ip, file->backup_ss_port, created_str, modified_str, accessed_str, file->last_accessed_by, file->words, file->chars, file->bytes);

                AccessEntry *entry = file->access_list;
                int first_access = 1;
                while (entry) {
                    if (!first_access) {
                        fprintf(fp, ", ");
                    }
                    first_access = 0;
                    fprintf(fp, "{\"user\": \"%s\", \"mode\": \"%s\"}", entry->username, entry->mode);
                    entry = entry->next;
                }

                fprintf(fp, "]}");
            }
            node = node->next;
        }
    }

    fprintf(fp, "\n  }\n}\n");
    fclose(fp);
}

void load_metadata() {
    FILE *fp = fopen(METADATA_FILE, "r");
    if (!fp) {
        return;
    }

    if (fseek(fp, 0, SEEK_END) != 0) {
        fclose(fp);
        return;
    }
    long size = ftell(fp);
    if (size < 0) {
        fclose(fp);
        return;
    }
    rewind(fp);

    char *json = (char *)malloc((size_t)size + 1);
    if (!json) {
        fclose(fp);
        return;
    }

    size_t read_bytes = fread(json, 1, (size_t)size, fp);
    fclose(fp);
    json[read_bytes] = '\0';

    // Load users
    const char *users_section = strstr(json, "\"users\"");
    if (users_section) {
        const char *array_start = strchr(users_section, '[');
        if (array_start) {
            const char *cursor = array_start + 1;
            client_count = 0;
            
            while (*cursor && client_count < MAX_CLIENTS) {
                while (*cursor && (isspace((unsigned char)*cursor) || *cursor == ',')) cursor++;
                if (*cursor == ']' || *cursor == '\0') break;
                
                if (*cursor == '"') {
                    cursor++;
                    const char *name_end = strchr(cursor, '"');
                    if (name_end) {
                        size_t name_len = (size_t)(name_end - cursor);
                        if (name_len >= MAX_USERNAME) name_len = MAX_USERNAME - 1;
                        memcpy(clients[client_count].username, cursor, name_len);
                        clients[client_count].username[name_len] = '\0';
                        clients[client_count].active = 0;  // Not currently connected
                        client_count++;
                        cursor = name_end + 1;
                    } else {
                        break;
                    }
                } else {
                    cursor++;
                }
            }
        }
    }

    const char *files_section = strstr(json, "\"files\"");
    if (files_section) {
        const char *cursor = strchr(files_section, '{');
        if (cursor) {
            cursor++;
            while (*cursor) {
                while (*cursor && (isspace((unsigned char)*cursor) || *cursor == ',')) cursor++;
                if (*cursor == '}' || *cursor == '\0') break;
                if (*cursor != '"') {
                    cursor++;
                    continue;
                }
                cursor++;
                const char *fname_end = strchr(cursor, '"');
                if (!fname_end) break;
                char filename[MAX_FILENAME];
                size_t fname_len = (size_t)(fname_end - cursor);
                if (fname_len >= sizeof(filename)) fname_len = sizeof(filename) - 1;
                memcpy(filename, cursor, fname_len);
                filename[fname_len] = '\0';

                const char *entry_start = strchr(fname_end, '{');
                if (!entry_start) break;
                entry_start++;
                int brace_depth = 1;
                const char *entry_end = entry_start;
                while (*entry_end && brace_depth > 0) {
                    if (*entry_end == '{') brace_depth++;
                    else if (*entry_end == '}') brace_depth--;
                    entry_end++;
                }
                if (brace_depth != 0) break;
                size_t entry_len = (size_t)((entry_end - 1) - entry_start);
                if (entry_len >= 1024) entry_len = 1023;
                char entry_buf[1024];
                memcpy(entry_buf, entry_start, entry_len);
                entry_buf[entry_len] = '\0';

                FileMetadata *file = (FileMetadata *)malloc(sizeof(FileMetadata));
                if (!file) {
                    break;
                }
                memset(file, 0, sizeof(*file));
                strcpy(file->filename, filename);
                parse_json_string(entry_buf, "owner", file->owner, sizeof(file->owner));
                parse_json_string(entry_buf, "ss_ip", file->ss_ip, sizeof(file->ss_ip));
                file->ss_port = parse_json_int(entry_buf, "ss_port");
                parse_json_string(entry_buf, "backup_ss_ip", file->backup_ss_ip, sizeof(file->backup_ss_ip));
                file->backup_ss_port = parse_json_int(entry_buf, "backup_ss_port");
                file->active = 1;
                
                // Parse timestamps if available, otherwise use current time
                char created_str[64] = {0};
                char modified_str[64] = {0};
                char accessed_str[64] = {0};
                char accessed_by[MAX_USERNAME] = {0};
                
                parse_json_string(entry_buf, "created_at", created_str, sizeof(created_str));
                parse_json_string(entry_buf, "last_modified", modified_str, sizeof(modified_str));
                parse_json_string(entry_buf, "last_accessed", accessed_str, sizeof(accessed_str));
                parse_json_string(entry_buf, "last_accessed_by", accessed_by, sizeof(accessed_by));
                
                // Parse timestamps from strings or use defaults
                if (strlen(created_str) > 0) {
                    struct tm tm = {0};
                    strptime(created_str, "%Y-%m-%d %H:%M:%S", &tm);
                    file->created_at = mktime(&tm);
                } else {
                    file->created_at = time(NULL);
                }
                
                if (strlen(modified_str) > 0) {
                    struct tm tm = {0};
                    strptime(modified_str, "%Y-%m-%d %H:%M:%S", &tm);
                    file->last_modified = mktime(&tm);
                } else {
                    file->last_modified = file->created_at;
                }
                
                if (strlen(accessed_str) > 0) {
                    struct tm tm = {0};
                    strptime(accessed_str, "%Y-%m-%d %H:%M:%S", &tm);
                    file->last_accessed = mktime(&tm);
                } else {
                    file->last_accessed = file->created_at;
                }
                
                if (strlen(accessed_by) > 0) {
                    strcpy(file->last_accessed_by, accessed_by);
                } else {
                    strcpy(file->last_accessed_by, file->owner);
                }
                
                // Load cached stats
                file->words = parse_json_int(entry_buf, "words");
                file->chars = parse_json_int(entry_buf, "chars");
                file->bytes = parse_json_int(entry_buf, "bytes");
                
                file->access_list = NULL;

                AccessEntry *head = NULL;
                AccessEntry **tail = &head;

                const char *access_pos = strstr(entry_buf, "\"access\"");
                if (access_pos) {
                    const char *array_start = strchr(access_pos, '[');
                    if (array_start) {
                        array_start++;
                        while (*array_start) {
                            while (*array_start && (isspace((unsigned char)*array_start) || *array_start == ',')) array_start++;
                            if (*array_start == ']' || *array_start == '\0') break;
                            if (*array_start != '{') {
                                array_start++;
                                continue;
                            }

                            array_start++;
                            int obj_depth = 1;
                            const char *obj_cursor = array_start;
                            while (*obj_cursor && obj_depth > 0) {
                                if (*obj_cursor == '{') obj_depth++;
                                else if (*obj_cursor == '}') obj_depth--;
                                obj_cursor++;
                            }
                            if (obj_depth != 0) {
                                break;
                            }

                            size_t obj_len = (size_t)((obj_cursor - 1) - array_start);
                            if (obj_len >= 256) obj_len = 255;
                            char access_obj[256];
                            memcpy(access_obj, array_start, obj_len);
                            access_obj[obj_len] = '\0';

                            AccessEntry *new_entry = (AccessEntry *)malloc(sizeof(AccessEntry));
                            if (!new_entry) {
                                break;
                            }
                            memset(new_entry, 0, sizeof(*new_entry));
                            parse_json_string(access_obj, "user", new_entry->username, sizeof(new_entry->username));
                            parse_json_string(access_obj, "mode", new_entry->mode, sizeof(new_entry->mode));
                            if (new_entry->username[0] == '\0') {
                                free(new_entry);
                                array_start = obj_cursor;
                                continue;
                            }
                            if (new_entry->mode[0] == '\0') {
                                strcpy(new_entry->mode, "R");
                            }
                            new_entry->next = NULL;
                            *tail = new_entry;
                            tail = &new_entry->next;

                            array_start = obj_cursor;
                        }
                    }
                }

                file->access_list = head;

                insert_file(file);

                cursor = entry_end;
            }
        }
    }

    free(json);
}
