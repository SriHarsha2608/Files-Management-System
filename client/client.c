#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <time.h>
#include <ctype.h>

char NM_IP[INET_ADDRSTRLEN] = "127.0.0.1";  // Default, can be overridden by command-line
#define NM_PORT 9000
#define BUFFER_SIZE 8192
#define MAX_USERNAME 64
#define MAX_FILENAME 256

char current_username[MAX_USERNAME];

// Function declarations
int connect_to_nm();
int connect_to_ss(const char *ip, int port);
void send_message(int fd, const char *message);
char *receive_message(int fd);
void parse_json_string(const char *json, const char *key, char *value, int max_len);
int parse_json_int(const char *json, const char *key);
void handle_view(const char *flags);
void handle_list();
void handle_create(const char *filename);
void handle_info(const char *filename);
void handle_addaccess(const char *filename, const char *target, const char *mode);
void handle_remaccess(const char *filename, const char *target);
void handle_read(const char *filename);
void handle_write(const char *filename, int sentence_index);
void handle_stream(const char *filename);
void handle_undo(const char *filename);
void handle_delete(const char *filename);
void handle_exec(const char *filename);
void print_help();
void print_view_response(const char *response, const char *flags);

int main(int argc, char *argv[]) {
    // Parse command line argument for name server IP
    if (argc > 1) {
        strncpy(NM_IP, argv[1], INET_ADDRSTRLEN - 1);
        NM_IP[INET_ADDRSTRLEN - 1] = '\0';
        printf("Connecting to Name Server at %s:%d\n", NM_IP, NM_PORT);
    } else {
        printf("Usage: %s [name_server_ip]\n", argv[0]);
        printf("Using default Name Server IP: %s\n", NM_IP);
    }
    
    printf("Enter username: ");
    if (!fgets(current_username, sizeof(current_username), stdin)) {
        fprintf(stderr, "Failed to read username\n");
        return 1;
    }
    current_username[strcspn(current_username, "\n")] = 0;
    if (strlen(current_username) == 0) {
        fprintf(stderr, "Username cannot be empty\n");
        return 1;
    }

    int nm_fd = connect_to_nm();
    if (nm_fd < 0) {
        fprintf(stderr, "Error: Could not connect to Name Server\n");
        return 1;
    }

    struct sockaddr_in local_addr = {0};
    socklen_t addr_len = sizeof(local_addr);
    char client_ip[INET_ADDRSTRLEN] = "127.0.0.1";
    if (getsockname(nm_fd, (struct sockaddr *)&local_addr, &addr_len) == 0) {
        inet_ntop(AF_INET, &local_addr.sin_addr, client_ip, INET_ADDRSTRLEN);
    }

    char register_msg[512];
    snprintf(register_msg, sizeof(register_msg),
             "{\"cmd\":\"register_client\",\"username\":\"%s\",\"ip\":\"%s\",\"nm_port\":%d,\"ss_port\":%d}",
             current_username, client_ip, NM_PORT, NM_PORT + 100);

    send_message(nm_fd, register_msg);
    char *response = receive_message(nm_fd);

    if (response && strstr(response, "\"status\":\"OK\"")) {
        printf("Successfully registered as '%s'\n\n", current_username);
    } else {
        fprintf(stderr, "Registration failed\n");
        if (response) free(response);
        close(nm_fd);
        return 1;
    }

    if (response) free(response);
    close(nm_fd);

    printf("Type 'help' for available commands\n\n");

    char input[1024];
    while (1) {
        printf("%s> ", current_username);
        if (!fgets(input, sizeof(input), stdin)) {
            break;
        }

        input[strcspn(input, "\n")] = 0;
        if (strlen(input) == 0) {
            continue;
        }

        char cmd[64] = {0};
        sscanf(input, "%s", cmd);

        if (strcmp(cmd, "help") == 0) {
            print_help();
        } else if (strcmp(cmd, "VIEW") == 0) {
            char flags[16] = {0};
            sscanf(input, "VIEW %s", flags);
            handle_view(flags);
        } else if (strcmp(cmd, "LIST") == 0) {
            handle_list();
        } else if (strcmp(cmd, "CREATE") == 0) {
            char filename[MAX_FILENAME];
            if (sscanf(input, "CREATE %s", filename) == 1) {
                handle_create(filename);
            } else {
                printf("Usage: CREATE <filename>\n");
            }
        } else if (strcmp(cmd, "INFO") == 0) {
            char filename[MAX_FILENAME];
            if (sscanf(input, "INFO %s", filename) == 1) {
                handle_info(filename);
            } else {
                printf("Usage: INFO <filename>\n");
            }
        } else if (strcmp(cmd, "ADDACCESS") == 0) {
            char mode_flag[4];
            char filename[MAX_FILENAME];
            char target[MAX_USERNAME];
            if (sscanf(input, "ADDACCESS %s %s %s", mode_flag, filename, target) == 3) {
                char mode[3] = {0};
                if (strcmp(mode_flag, "-R") == 0) {
                    strcpy(mode, "R");
                } else if (strcmp(mode_flag, "-W") == 0) {
                    strcpy(mode, "W");
                } else {
                    printf("Invalid mode. Use -R or -W\n");
                    continue;
                }
                handle_addaccess(filename, target, mode);
            } else {
                printf("Usage: ADDACCESS -R/-W <filename> <username>\n");
            }
        } else if (strcmp(cmd, "REMACCESS") == 0) {
            char filename[MAX_FILENAME];
            char target[MAX_USERNAME];
            if (sscanf(input, "REMACCESS %s %s", filename, target) == 2) {
                handle_remaccess(filename, target);
            } else {
                printf("Usage: REMACCESS <filename> <username>\n");
            }
        } else if (strcmp(cmd, "READ") == 0) {
            char filename[MAX_FILENAME];
            if (sscanf(input, "READ %s", filename) == 1) {
                handle_read(filename);
            } else {
                printf("Usage: READ <filename>\n");
            }
        } else if (strcmp(cmd, "WRITE") == 0) {
            char filename[MAX_FILENAME];
            int sentence_index = 0;
            if (sscanf(input, "WRITE %s %d", filename, &sentence_index) == 2) {
                handle_write(filename, sentence_index);
            } else {
                printf("Usage: WRITE <filename> <sentence_number>\n");
            }
        } else if (strcmp(cmd, "STREAM") == 0) {
            char filename[MAX_FILENAME];
            if (sscanf(input, "STREAM %s", filename) == 1) {
                handle_stream(filename);
            } else {
                printf("Usage: STREAM <filename>\n");
            }
        } else if (strcmp(cmd, "UNDO") == 0) {
            char filename[MAX_FILENAME];
            if (sscanf(input, "UNDO %s", filename) == 1) {
                handle_undo(filename);
            } else {
                printf("Usage: UNDO <filename>\n");
            }
        } else if (strcmp(cmd, "DELETE") == 0) {
            char filename[MAX_FILENAME];
            if (sscanf(input, "DELETE %s", filename) == 1) {
                handle_delete(filename);
            } else {
                printf("Usage: DELETE <filename>\n");
            }
        } else if (strcmp(cmd, "EXEC") == 0) {
            char filename[MAX_FILENAME];
            if (sscanf(input, "EXEC %s", filename) == 1) {
                handle_exec(filename);
            } else {
                printf("Usage: EXEC <filename>\n");
            }
        } else if (strcmp(cmd, "exit") == 0 || strcmp(cmd, "quit") == 0) {
            printf("Goodbye!\n");
            break;
        } else {
            printf("Unknown command. Type 'help' for available commands.\n");
        }
    }

    return 0;
}

int connect_to_nm() {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("Socket creation failed");
        return -1;
    }
    
    struct sockaddr_in server_addr;
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(NM_PORT);
    
    if (inet_pton(AF_INET, NM_IP, &server_addr.sin_addr) <= 0) {
        perror("Invalid address");
        close(sock);
        return -1;
    }
    
    if (connect(sock, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("Connection to Name Server failed");
        close(sock);
        return -1;
    }
    
    return sock;
}

int connect_to_ss(const char *ip, int port) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("Socket creation failed");
        return -1;
    }
    
    struct sockaddr_in server_addr;
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port);
    
    if (inet_pton(AF_INET, ip, &server_addr.sin_addr) <= 0) {
        perror("Invalid address");
        close(sock);
        return -1;
    }
    
    if (connect(sock, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("Connection to Storage Server failed");
        close(sock);
        return -1;
    }
    
    return sock;
}

void send_message(int fd, const char *message) {
    size_t len = strlen(message);
    char *payload = (char *)malloc(len + 2);
    if (!payload) {
        send(fd, message, len, 0);
        return;
    }
    memcpy(payload, message, len);
    payload[len] = '\n';
    payload[len + 1] = '\0';
    send(fd, payload, len + 1, 0);
    free(payload);
}

char *receive_message(int fd) {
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
        // Find the end quote, handling escaped quotes
        const char *end = pos;
        while (*end) {
            if (*end == '\\' && *(end + 1)) {
                end += 2; // Skip escaped character
            } else if (*end == '"') {
                break; // Found unescaped closing quote
            } else {
                end++;
            }
        }
        
        if (*end == '"') {
            // Unescape the string while copying
            int idx = 0;
            const char *p = pos;
            while (p < end && idx < max_len - 1) {
                if (*p == '\\' && (p + 1) < end) {
                    p++; // Skip the backslash
                    switch (*p) {
                        case 'n':  value[idx++] = '\n'; break;
                        case 'r':  value[idx++] = '\r'; break;
                        case 't':  value[idx++] = '\t'; break;
                        case '\\': value[idx++] = '\\'; break;
                        case '"':  value[idx++] = '"'; break;
                        case '/':  value[idx++] = '/'; break;
                        default:   value[idx++] = *p; break;
                    }
                    p++;
                } else {
                    value[idx++] = *p++;
                }
            }
            value[idx] = '\0';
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

void handle_view(const char *flags) {
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[256];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"VIEW\",\"username\":\"%s\",\"flags\":\"%s\"}",
             current_username, flags);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (response) {
        print_view_response(response, flags);
        free(response);
    } else {
        printf("Error: No response from server\n");
    }
    
    close(nm_fd);
}

void print_view_response(const char *response, const char *flags) {
    if (strstr(response, "\"status\":\"ERR\"")) {
        char reason[128] = {0};
        parse_json_string(response, "reason", reason, sizeof(reason));
        printf("Error: %s\n", reason);
        return;
    }
    
    int show_details = (strstr(flags, "l") != NULL);
    
    if (show_details) {
        // Parse detailed view - iterate through the files array
    printf("-------------------------------------------------------------------------------\n");
    printf("|  Filename  | Words | Chars | Bytes | Last Access Time    | Owner       |\n");
    printf("|------------|-------|-------|-------|---------------------|-------------|\n");
        
        // Find the files array in the response
        const char *files_start = strstr(response, "\"files\":[");
        if (files_start) {
            const char *cursor = strchr(files_start, '[');
            if (cursor) {
                cursor++; // Move past '['
                
                // Iterate through each file object in the array
                while (*cursor) {
                    // Skip whitespace and commas
                    while (*cursor && (isspace((unsigned char)*cursor) || *cursor == ',')) cursor++;
                    
                    // Check if we've reached the end of the array
                    if (*cursor == ']' || *cursor == '\0') break;
                    
                    // Find the file object
                    if (*cursor == '{') {
                        cursor++; // Move past '{'
                        
                        // Find the end of this object
                        int depth = 1;
                        const char *obj_start = cursor;
                        const char *obj_end = cursor;
                        while (*obj_end && depth > 0) {
                            if (*obj_end == '{') depth++;
                            else if (*obj_end == '}') depth--;
                            obj_end++;
                        }
                        
                        if (depth != 0) break; // Malformed JSON
                        
                        // Extract the object
                        size_t obj_len = (size_t)((obj_end - 1) - obj_start);
                        if (obj_len >= 512) obj_len = 511;
                        char file_obj[512];
                        memcpy(file_obj, obj_start, obj_len);
                        file_obj[obj_len] = '\0';
                        
                        // Parse the file object
                        char filename[MAX_FILENAME] = {0};
                        char owner[MAX_USERNAME] = {0};
                        char last_accessed[64] = {0};
                        int words = 0;
                        int chars = 0;
                        int bytes = 0;
                        
                        parse_json_string(file_obj, "filename", filename, sizeof(filename));
                        parse_json_string(file_obj, "owner", owner, sizeof(owner));
                        parse_json_string(file_obj, "last_accessed", last_accessed, sizeof(last_accessed));
                        words = parse_json_int(file_obj, "words");
                        chars = parse_json_int(file_obj, "chars");
                        bytes = parse_json_int(file_obj, "bytes");
                        
                        // Print the row
                        if (strlen(filename) > 0) {
                const char *access_display = strlen(last_accessed) > 0 ? last_accessed : "N/A";
                printf("| %-10.10s | %5d | %5d | %5d | %-19.19s | %-11.11s |\n",
                    filename, words, chars, bytes, access_display, owner);
                        }
                        
                        cursor = obj_end; // Move to the next object
                    } else {
                        cursor++;
                    }
                }
            }
        }
    printf("-------------------------------------------------------------------------------\n");
    } else {
        // Simple list
        const char *pos = strstr(response, "\"files\":[");
        if (pos) {
            pos += 9;
            while (*pos && *pos != ']') {
                if (*pos == '"') {
                    pos++;
                    const char *end = strchr(pos, '"');
                    if (end) {
                        char filename[MAX_FILENAME];
                        int len = end - pos;
                        strncpy(filename, pos, len);
                        filename[len] = '\0';
                        printf("--> %s\n", filename);
                        pos = end + 1;
                    }
                }
                pos++;
            }
        }
    }
}

void handle_list() {
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[256];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"LIST\",\"username\":\"%s\"}",
             current_username);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (response) {
        if (strstr(response, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(response, "reason", reason, sizeof(reason));
            printf("Error: %s\n", reason);
        } else {
            const char *pos = strstr(response, "\"users\":[");
            if (pos) {
                pos += 9;
                while (*pos && *pos != ']') {
                    if (*pos == '"') {
                        pos++;
                        const char *end = strchr(pos, '"');
                        if (end) {
                            char username[MAX_USERNAME];
                            int len = end - pos;
                            strncpy(username, pos, len);
                            username[len] = '\0';
                            printf("--> %s\n", username);
                            pos = end + 1;
                        }
                    }
                    pos++;
                }
            }
        }
        free(response);
    }
    
    close(nm_fd);
}

void handle_create(const char *filename) {
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[512];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"CREATE\",\"username\":\"%s\",\"filename\":\"%s\"}",
             current_username, filename);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (response) {
        if (strstr(response, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(response, "reason", reason, sizeof(reason));
            printf("Error: %s\n", reason);
        } else {
            printf("File Created Successfully!\n");
        }
        free(response);
    }
    
    close(nm_fd);
}

void handle_info(const char *filename) {
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[512];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"INFO\",\"username\":\"%s\",\"filename\":\"%s\"}",
             current_username, filename);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (response) {
        if (strstr(response, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(response, "reason", reason, sizeof(reason));
            printf("Error: %s\n", reason);
        } else {
            char fname[MAX_FILENAME] = {0};
            char owner[MAX_USERNAME] = {0};
            char created[64] = {0};
            char modified[64] = {0};
            char accessed[64] = {0};
            char accessed_by[MAX_USERNAME] = {0};
            
            parse_json_string(response, "filename", fname, sizeof(fname));
            parse_json_string(response, "owner", owner, sizeof(owner));
            parse_json_string(response, "created_at", created, sizeof(created));
            parse_json_string(response, "last_modified", modified, sizeof(modified));
            parse_json_string(response, "last_accessed", accessed, sizeof(accessed));
            parse_json_string(response, "last_accessed_by", accessed_by, sizeof(accessed_by));

            printf("--> File: %s\n", fname);
            printf("--> Owner: %s\n", owner);
            printf("--> Created: %s\n", strlen(created) > 0 ? created : "N/A");
            printf("--> Last Modified: %s\n", strlen(modified) > 0 ? modified : "N/A");
            int stat_words = parse_json_int(response, "words");
            int stat_chars = parse_json_int(response, "chars");
            int stat_bytes = parse_json_int(response, "bytes");

            printf("--> Words: %d\n", stat_words);
            printf("--> Characters: %d\n", stat_chars);
            printf("--> Size: %d bytes\n", stat_bytes);
            printf("--> Access:\n");
            printf("    %s (RW)\n", owner);

            const char *access_section = strstr(response, "\"access\"");
            if (access_section) {
                const char *cursor = strchr(access_section, '[');
                if (cursor) {
                    cursor++;
                    while (*cursor) {
                        while (*cursor && (isspace((unsigned char)*cursor) || *cursor == ',')) cursor++;
                        if (*cursor == ']' || *cursor == '\0') break;
                        if (*cursor != '{') {
                            cursor++;
                            continue;
                        }

                        cursor++;
                        int depth = 1;
                        const char *obj_start = cursor;
                        const char *obj_end = obj_start;
                        while (*obj_end && depth > 0) {
                            if (*obj_end == '{') depth++;
                            else if (*obj_end == '}') depth--;
                            obj_end++;
                        }
                        if (depth != 0) break;

                        size_t obj_len = (size_t)((obj_end - 1) - obj_start);
                        if (obj_len >= 256) obj_len = 255;
                        char access_obj[256];
                        memcpy(access_obj, obj_start, obj_len);
                        access_obj[obj_len] = '\0';

                        char shared_user[MAX_USERNAME] = {0};
                        char shared_mode[8] = {0};
                        parse_json_string(access_obj, "user", shared_user, sizeof(shared_user));
                        parse_json_string(access_obj, "mode", shared_mode, sizeof(shared_mode));

                        if (shared_user[0] != '\0' && strcmp(shared_user, owner) != 0) {
                            const char *mode_to_print = (shared_mode[0] != '\0') ? shared_mode : "R";
                            printf("    %s (%s)\n", shared_user, mode_to_print);
                        }

                        cursor = obj_end;
                    }
                }
            }

            printf("--> Last Accessed: %s by %s\n", 
                   strlen(accessed) > 0 ? accessed : "N/A",
                   strlen(accessed_by) > 0 ? accessed_by : owner);
        }
        free(response);
    }
    
    close(nm_fd);
}

void handle_addaccess(const char *filename, const char *target, const char *mode) {
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[512];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"ADDACCESS\",\"username\":\"%s\",\"filename\":\"%s\",\"target\":\"%s\",\"mode\":\"%s\"}",
             current_username, filename, target, mode);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (response) {
        if (strstr(response, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(response, "reason", reason, sizeof(reason));
            printf("Error: %s\n", reason);
        } else {
            printf("Access granted successfully!\n");
        }
        free(response);
    }
    
    close(nm_fd);
}

void handle_remaccess(const char *filename, const char *target) {
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[512];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"REMACCESS\",\"username\":\"%s\",\"filename\":\"%s\",\"target\":\"%s\"}",
             current_username, filename, target);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (response) {
        if (strstr(response, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(response, "reason", reason, sizeof(reason));
            printf("Error: %s\n", reason);
        } else {
            printf("Access removed successfully!\n");
        }
        free(response);
    }
    
    close(nm_fd);
}

void handle_read(const char *filename) {
    // First, get SS info from NM
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[512];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"READ\",\"username\":\"%s\",\"filename\":\"%s\"}",
             current_username, filename);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (!response) {
        close(nm_fd);
        return;
    }
    
    if (strstr(response, "\"status\":\"ERR\"")) {
        char reason[128] = {0};
        parse_json_string(response, "reason", reason, sizeof(reason));
        printf("Error: %s\n", reason);
        free(response);
        close(nm_fd);
        return;
    }
    
    char ss_ip[INET_ADDRSTRLEN] = {0};
    int ss_port = 0;
    parse_json_string(response, "ss_ip", ss_ip, sizeof(ss_ip));
    ss_port = parse_json_int(response, "ss_port");
    
    free(response);
    close(nm_fd);
    
    // Connect to SS
    int ss_fd = connect_to_ss(ss_ip, ss_port);
    if (ss_fd < 0) {
        printf("Error: Could not connect to Storage Server\n");
        return;
    }
    
    char ss_request[512];
    snprintf(ss_request, sizeof(ss_request),
             "{\"cmd\":\"READ\",\"username\":\"%s\",\"filename\":\"%s\"}",
             current_username, filename);
    
    send_message(ss_fd, ss_request);
    char *ss_response = receive_message(ss_fd);
    
    if (ss_response) {
        if (strstr(ss_response, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(ss_response, "reason", reason, sizeof(reason));
            printf("Error: %s\n", reason);
        } else {
            char content[BUFFER_SIZE] = {0};
            parse_json_string(ss_response, "content", content, sizeof(content));
            printf("%s\n", content);
        }
        free(ss_response);
    }
    
    close(ss_fd);
}

void handle_write(const char *filename, int sentence_index) {
    // Get SS info from NM
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[512];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"WRITE\",\"username\":\"%s\",\"filename\":\"%s\"}",
             current_username, filename);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (!response) {
        close(nm_fd);
        return;
    }
    
    if (strstr(response, "\"status\":\"ERR\"")) {
        char reason[128] = {0};
        parse_json_string(response, "reason", reason, sizeof(reason));
        printf("Error: %s\n", reason);
        free(response);
        close(nm_fd);
        return;
    }
    
    char ss_ip[INET_ADDRSTRLEN] = {0};
    int ss_port = 0;
    parse_json_string(response, "ss_ip", ss_ip, sizeof(ss_ip));
    ss_port = parse_json_int(response, "ss_port");
    
    free(response);
    close(nm_fd);
    
    // Connect to SS
    int ss_fd = connect_to_ss(ss_ip, ss_port);
    if (ss_fd < 0) {
        printf("Error: Could not connect to Storage Server\n");
        return;
    }
    
    // Send WRITE begin
    char ss_request[512];
    snprintf(ss_request, sizeof(ss_request),
             "{\"cmd\":\"WRITE\",\"username\":\"%s\",\"filename\":\"%s\",\"sentence_index\":%d}",
             current_username, filename, sentence_index);
    
    send_message(ss_fd, ss_request);
    char *ss_response = receive_message(ss_fd);
    
    if (!ss_response || strstr(ss_response, "\"status\":\"ERR\"")) {
        if (ss_response) {
            char reason[128] = {0};
            parse_json_string(ss_response, "reason", reason, sizeof(reason));
            printf("Error: %s\n", reason);
            free(ss_response);
        }
        close(ss_fd);
        return;
    }
    
    free(ss_response);
    
    // Get updates from user
    printf("Client: ");
    char input[1024];
    while (fgets(input, sizeof(input), stdin)) {
        input[strcspn(input, "\n")] = 0;
        
        if (strcmp(input, "ETIRW") == 0) {
            send_message(ss_fd, "{\"cmd\":\"ETIRW\"}");
            ss_response = receive_message(ss_fd);
            if (ss_response) {
                if (strstr(ss_response, "\"status\":\"OK\"")) {
                    printf("Write Successful!\n");
                } else {
                    printf("Write Failed: %s\n", ss_response);
                }
                free(ss_response);
            } else {
                printf("Write Failed: No response from server\n");
            }
            break;
        }
        
        // Parse word_index and content
        int word_index;
        char content[512];
        char index_token[32];
        
        // First, find the first space to separate index from content
        const char *space_pos = strchr(input, ' ');
        if (!space_pos || space_pos == input) {
            printf("Invalid input. Use '<index>[!] <words>'.\n");
            printf("Client: ");
            continue;
        }
        
        // Extract index token
        size_t idx_len = (size_t)(space_pos - input);
        if (idx_len >= sizeof(index_token)) {
            printf("Invalid input. Use '<index>[!] <words>'.\n");
            printf("Client: ");
            continue;
        }
        memcpy(index_token, input, idx_len);
        index_token[idx_len] = '\0';
        
        // Extract content (everything after the first space)
        const char *content_start = space_pos + 1;
        strncpy(content, content_start, sizeof(content) - 1);
        content[sizeof(content) - 1] = '\0';
        
        // Check for replace mode (!)
        int replace_word = 0;
        size_t token_len = strlen(index_token);
        
        // Only treat '!' as replace flag if ALL other characters are digits
        int all_digits_before = 1;
        for (size_t i = 0; i < token_len - 1; i++) {
            if (!isdigit((unsigned char)index_token[i])) {
                all_digits_before = 0;
                break;
            }
        }
        
        if (token_len > 1 && index_token[token_len - 1] == '!' && all_digits_before) {
            replace_word = 1;
            index_token[token_len - 1] = '\0';
            token_len--;
        }

        if (token_len == 0) {
            printf("Invalid input. Use '<index>[!] <words>'.\n");
            printf("Client: ");
            continue;
        }

        int valid_index = 1;
        for (size_t i = 0; i < token_len; i++) {
            if (!isdigit((unsigned char)index_token[i])) {
                valid_index = 0;
                break;
            }
        }

        if (!valid_index) {
            printf("Invalid input. Use '<index>[!] <words>'.\n");
            printf("Client: ");
            continue;
        }

        word_index = atoi(index_token);
        
        // Escape the content for JSON
        char escaped_content[1024];
        size_t j = 0;
        for (size_t i = 0; i < strlen(content) && j < sizeof(escaped_content) - 2; i++) {
            char ch = content[i];
            if (ch == '\\') {
                escaped_content[j++] = '\\';
                escaped_content[j++] = '\\';
            } else if (ch == '"') {
                escaped_content[j++] = '\\';
                escaped_content[j++] = '"';
            } else if (ch == '\n') {
                escaped_content[j++] = '\\';
                escaped_content[j++] = 'n';
            } else if (ch == '\r') {
                escaped_content[j++] = '\\';
                escaped_content[j++] = 'r';
            } else if (ch == '\t') {
                escaped_content[j++] = '\\';
                escaped_content[j++] = 't';
            } else {
                escaped_content[j++] = ch;
            }
        }
        escaped_content[j] = '\0';

        char update[2048];
        if (replace_word) {
            snprintf(update, sizeof(update),
                     "{\"cmd\":\"UPDATE\",\"word_index\":%d,\"content\":\"%s\",\"mode\":\"replace\"}",
                     word_index, escaped_content);
        } else {
            snprintf(update, sizeof(update),
                     "{\"cmd\":\"UPDATE\",\"word_index\":%d,\"content\":\"%s\"}",
                     word_index, escaped_content);
        }

        send_message(ss_fd, update);
        ss_response = receive_message(ss_fd);
        if (ss_response) {
            if (strstr(ss_response, "\"status\":\"ERR\"")) {
                char reason[128] = {0};
                parse_json_string(ss_response, "reason", reason, sizeof(reason));
                printf("Update Failed: %s\n", reason);
            } else {
                printf("Update acknowledged.\n");
            }
            free(ss_response);
        } else {
            printf("Update Failed: No response from server\n");
            break;
        }
        
        printf("Client: ");
    }
    
    close(ss_fd);
}

void handle_stream(const char *filename) {
    // Get SS info from NM
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[512];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"STREAM\",\"username\":\"%s\",\"filename\":\"%s\"}",
             current_username, filename);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (!response) {
        close(nm_fd);
        return;
    }
    
    if (strstr(response, "\"status\":\"ERR\"")) {
        char reason[128] = {0};
        parse_json_string(response, "reason", reason, sizeof(reason));
        printf("Error: %s\n", reason);
        free(response);
        close(nm_fd);
        return;
    }
    
    char ss_ip[INET_ADDRSTRLEN] = {0};
    int ss_port = 0;
    parse_json_string(response, "ss_ip", ss_ip, sizeof(ss_ip));
    ss_port = parse_json_int(response, "ss_port");
    
    free(response);
    close(nm_fd);
    
    // Connect to SS
    int ss_fd = connect_to_ss(ss_ip, ss_port);
    if (ss_fd < 0) {
        printf("Error: Could not connect to Storage Server\n");
        return;
    }
    
    char ss_request[512];
    snprintf(ss_request, sizeof(ss_request),
             "{\"cmd\":\"STREAM\",\"filename\":\"%s\"}",
             filename);
    
    send_message(ss_fd, ss_request);

    char buffer[256];
    char word[256];
    size_t word_len = 0;
    int stop_received = 0;
    int server_error = 0;
    int printed_words = 0;

    while (1) {
        int bytes_read = recv(ss_fd, buffer, sizeof(buffer), 0);
        if (bytes_read <= 0) {
            break;
        }

        for (int i = 0; i < bytes_read; i++) {
            char ch = buffer[i];
            if (ch == '\0' || ch == '\n') {
                if (word_len == 0) {
                    continue;
                }

                word[word_len] = '\0';
                word_len = 0;

                if (strcmp(word, "STOP") == 0) {
                    stop_received = 1;
                    break;
                }

                if (word[0] == '{') {
                    if (strstr(word, "\"status\":\"ERR\"")) {
                        char reason[128] = {0};
                        parse_json_string(word, "reason", reason, sizeof(reason));
                        if (strlen(reason) == 0) {
                            strcpy(reason, "STREAM_FAILED");
                        }
                        printf("Error: %s\n", reason);
                    }
                    server_error = 1;
                    break;
                }

                printf("%s ", word);
                fflush(stdout);
                usleep(100000);  // 0.1 second delay (100,000 microseconds)
                printed_words = 1;
            } else if ((unsigned char)ch >= 32 || ch == '\t') {
                if (word_len < sizeof(word) - 1) {
                    word[word_len++] = ch;
                }
            }
        }

        if (stop_received || server_error) {
            break;
        }
    }

    if (!server_error && !stop_received && word_len > 0) {
        word[word_len] = '\0';
        if (strcmp(word, "STOP") == 0) {
            stop_received = 1;
        } else if (word[0] == '{' && strstr(word, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(word, "reason", reason, sizeof(reason));
            if (strlen(reason) == 0) {
                strcpy(reason, "STREAM_FAILED");
            }
            printf("Error: %s\n", reason);
            server_error = 1;
        } else if (word[0] != '\0') {
            printf("%s ", word);
            fflush(stdout);
            usleep(100000);  // 0.1 second delay
            printed_words = 1;
        }
    }

    if (!server_error) {
        if (stop_received) {
            printf("\n");
        } else {
            if (printed_words) {
                printf("\n");
            }
            printf("Error: storage server disconnected mid-stream.\n");
        }
    }

    
    close(ss_fd);
}

void handle_undo(const char *filename) {
    // Get SS info from NM
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[512];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"UNDO\",\"username\":\"%s\",\"filename\":\"%s\"}",
             current_username, filename);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (!response) {
        close(nm_fd);
        return;
    }
    
    if (strstr(response, "\"status\":\"ERR\"")) {
        char reason[128] = {0};
        parse_json_string(response, "reason", reason, sizeof(reason));
        printf("Error: %s\n", reason);
        free(response);
        close(nm_fd);
        return;
    }
    
    char ss_ip[INET_ADDRSTRLEN] = {0};
    int ss_port = 0;
    parse_json_string(response, "ss_ip", ss_ip, sizeof(ss_ip));
    ss_port = parse_json_int(response, "ss_port");
    
    free(response);
    close(nm_fd);
    
    // Connect to SS
    int ss_fd = connect_to_ss(ss_ip, ss_port);
    if (ss_fd < 0) {
        printf("Error: Could not connect to Storage Server\n");
        return;
    }
    
    char ss_request[512];
    snprintf(ss_request, sizeof(ss_request),
             "{\"cmd\":\"UNDO\",\"filename\":\"%s\"}",
             filename);
    
    send_message(ss_fd, ss_request);
    char *ss_response = receive_message(ss_fd);
    
    if (ss_response) {
        if (strstr(ss_response, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(ss_response, "reason", reason, sizeof(reason));
            printf("Error: %s\n", reason);
        } else {
            printf("Undo Successful!\n");
        }
        free(ss_response);
    }
    
    close(ss_fd);
}

void handle_delete(const char *filename) {
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[512];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"DELETE\",\"username\":\"%s\",\"filename\":\"%s\"}",
             current_username, filename);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (response) {
        if (strstr(response, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(response, "reason", reason, sizeof(reason));
            printf("Error: %s\n", reason);
        } else {
            printf("File '%s' deleted successfully!\n", filename);
        }
        free(response);
    }
    
    close(nm_fd);
}

void handle_exec(const char *filename) {
    int nm_fd = connect_to_nm();
    if (nm_fd < 0) return;
    
    char request[512];
    snprintf(request, sizeof(request),
             "{\"cmd\":\"EXEC\",\"username\":\"%s\",\"filename\":\"%s\"}",
             current_username, filename);
    
    send_message(nm_fd, request);
    char *response = receive_message(nm_fd);
    
    if (response) {
        if (strstr(response, "\"status\":\"ERR\"")) {
            char reason[128] = {0};
            parse_json_string(response, "reason", reason, sizeof(reason));
            printf("Error: %s\n", reason);
        } else {
            char output[BUFFER_SIZE] = {0};
            parse_json_string(response, "output", output, sizeof(output));
            
            // Unescape newlines for proper display
            char unescaped[BUFFER_SIZE];
            int j = 0;
            for (int i = 0; i < (int)strlen(output) && j < BUFFER_SIZE - 1; i++) {
                if (output[i] == '\\' && output[i+1] == 'n') {
                    unescaped[j++] = '\n';
                    i++;
                } else if (output[i] == '\\' && output[i+1] == 'r') {
                    unescaped[j++] = '\r';
                    i++;
                } else if (output[i] == '\\' && output[i+1] == 't') {
                    unescaped[j++] = '\t';
                    i++;
                } else if (output[i] == '\\' && output[i+1] == '\\') {
                    unescaped[j++] = '\\';
                    i++;
                } else if (output[i] == '\\' && output[i+1] == '"') {
                    unescaped[j++] = '"';
                    i++;
                } else {
                    unescaped[j++] = output[i];
                }
            }
            unescaped[j] = '\0';
            
            printf("%s", unescaped);
            if (unescaped[strlen(unescaped)-1] != '\n') {
                printf("\n");
            }
        }
        free(response);
    }
    
    close(nm_fd);
}

void print_help() {
    printf("\n=== Available Commands ===\n\n");
    printf("File Operations:\n");
    printf("  VIEW [-a] [-l] [-al]     - List files (use -a for all, -l for details)\n");
    printf("  CREATE <filename>        - Create a new file\n");
    printf("  READ <filename>          - Display file content\n");
    printf("  WRITE <filename> <sent#> - Edit a sentence in the file\n");
    printf("  DELETE <filename>        - Delete a file\n");
    printf("  INFO <filename>          - Show file metadata\n");
    printf("  STREAM <filename>        - Stream file content word-by-word\n");
    printf("  UNDO <filename>          - Undo last change to file\n");
    printf("  EXEC <filename>          - Execute file as shell commands\n\n");
    printf("Access Control:\n");
    printf("  ADDACCESS -R <file> <user>  - Grant read access\n");
    printf("  ADDACCESS -W <file> <user>  - Grant write access\n");
    printf("  REMACCESS <file> <user>     - Remove access\n\n");
    printf("Other:\n");
    printf("  LIST                     - List all users\n");
    printf("  help                     - Show this help\n");
    printf("  exit/quit                - Exit client\n\n");
}
