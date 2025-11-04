#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/stat.h>
#include <errno.h>

#define DATA_DIR "./data/"
#define SNAP_DIR "./snapshots/"
#define MAX_FILENAME 256
#define MAX_MSG 4096

int CLIENT_PORT = 9100;

void ensure_directories() {
    mkdir(DATA_DIR, 0777);
    mkdir(SNAP_DIR, 0777);
}

void build_filepath(char *dest, const char *filename) {
    snprintf(dest, 512, "%s%s", DATA_DIR, filename);
}

void build_snapshot_path(char *dest, const char *filename) {
    snprintf(dest, 512, "%s%s.bak", SNAP_DIR, filename);
}

int file_exists(const char *path) {
    return access(path, F_OK) == 0;
}

void send_json(int client, const char* json)
{
    char msg[MAX_MSG];
    int n=snprintf(msg, sizeof(msg), "%s\n", json);
    if(n>0)
    {
        ssize_t w=write(client, msg, n);
        (void)w;
    }
}

char *load_file(const char *filename) {
    char path[512];
    build_filepath(path, filename);

    FILE *f = fopen(path, "r");
    if (!f) return NULL;

    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    rewind(f);

    char *buf = malloc(size + 1);
    fread(buf, 1, size, f);
    buf[size] = '\0';
    fclose(f);
    return buf;
}

void save_file(const char *filename, const char *content) {
    char path[512];
    build_filepath(path, filename);

    FILE *f = fopen(path, "w");
    fprintf(f, "%s", content);
    fclose(f);
}

void save_snapshot(const char *filename, const char *content) {
    char path[512];
    build_snapshot_path(path, filename);

    FILE *f = fopen(path, "w");
    fprintf(f, "%s", content);
    fclose(f);
}

void handle_read(int client, const char *filename) {
    char *content = load_file(filename);
    if (!content) {
        send_json(client, "{ \"status\":\"ERR\", \"reason\":\"FILE_NOT_FOUND\" }");
        return;
    }


    char response[MAX_MSG];
    snprintf(response, sizeof(response),
             "{ \"status\":\"OK\", \"content\":\"%s\" }\n",
             content);

    send_json(client, response);
    free(content);
}

// void handle_write(int client, const char *filename, const char *newcontent) {
//     char *old = load_file(filename);
//     if (old) save_snapshot(filename, old);

//     save_file(filename, newcontent);

//     send_json(client, "{ \"status\":\"OK\", \"msg\":\"WRITE DONE\" }");
// }

void handle_write(int client, const char *filename, int sentence_index, const char *new_sentence) {
    char *content = load_file(filename);
    if (!content) {
        send_json(client, "{ \"status\":\"ERR\", \"reason\":\"FILE_NOT_FOUND\" }");
        return;
    }

    // Save snapshot before modifying
    save_snapshot(filename, content);
    // ---- Split into sentences (keeping punctuation AND following spaces) ----
    char *sentences[512];
    int count = 0;
    char *p = content;
    char *start = p;
    while (*p) {
        if (*p == '.' || *p == '!' || *p == '?') {
            p++; 
            while (*p == ' ')
            {
                p++;
            }
            int length = p - start;
            sentences[count] = malloc(length + 1);
            strncpy(sentences[count], start, length);
            sentences[count][length] = '\0';

            count++;
            start = p;
        } else {
            p++;
        }
    }
    // Validate index
    if (sentence_index < 0 || sentence_index >= count) {
        send_json(client, "{ \"status\":\"ERR\", \"reason\":\"INVALID_SENTENCE_INDEX\" }");
        free(content);
        return;
    }
    // ---- Replace target sentence ----
    free(sentences[sentence_index]);

    // Ensure replaced sentence ends with a space unless it's the last sentence
    char formatted[MAX_MSG];
    if (sentence_index == count - 1) {
        snprintf(formatted, sizeof(formatted), "%s", new_sentence); // last sentence → no forced space
    } else {
        snprintf(formatted, sizeof(formatted), "%s ", new_sentence); // middle sentences → keep trailing space
    }
    sentences[sentence_index] = strdup(formatted);
    // ---- Rebuild entire file exactly ----
    char new_file[MAX_MSG] = "";
    for (int i = 0; i < count; i++) {
        strcat(new_file, sentences[i]);
        free(sentences[i]);
    }
    save_file(filename, new_file);
    free(content);
    send_json(client, "{ \"status\":\"OK\", \"msg\":\"WRITE DONE\" }");
}



void parse_and_handle(int client, char *buf) {
    char filename[MAX_FILENAME], content[MAX_MSG];
    int sentence_index;
    // READ
    if (sscanf(buf,
               "{ \"cmd\":\"READ\", \"filename\":\"%[^\"]\" }",
               filename) == 1) {
        handle_read(client, filename);
        return;
    }
    // WRITE with sentence index
    if (sscanf(buf,
               "{ \"cmd\":\"WRITE\", \"filename\":\"%[^\"]\", \"sentence\": %d, \"content\":\"%[^\"]\" }",
               filename, &sentence_index, content) == 3) {
        handle_write(client, filename, sentence_index, content);
        return;
    }
    // Unknown command
    send_json(client, "{ \"status\":\"ERR\", \"reason\":\"UNKNOWN_CMD\" }");
}


void handle_client(int client_sock) {
    char buffer[MAX_MSG];
    ssize_t bytes_read;

    // Buffer to hold leftover data from previous reads
    char workbuf[MAX_MSG];
    size_t worklen = 0;
    workbuf[0] = '\0';

    while (1) {
        memset(buffer, 0, sizeof(buffer));
        bytes_read = read(client_sock, buffer, sizeof(buffer) - 1);

        if (bytes_read <= 0) {
            // Client closed connection or error
            break;
        }

        // Append received data to work buffer
        if (worklen + (size_t)bytes_read >= sizeof(workbuf) - 1) {
            // Prevent overflow (reset if too big)
            worklen = 0;
        }

        memcpy(workbuf + worklen, buffer, bytes_read);
        worklen += bytes_read;
        workbuf[worklen] = '\0';

        // Process complete lines (commands end with newline)
        char *line_start = workbuf;
        while (1) {
            char *nl = strchr(line_start, '\n');
            if (!nl) break; // No complete command yet

            *nl = '\0'; // End the command string here

            // Remove trailing carriage return if present
            size_t len = strlen(line_start);
            if (len > 0 && line_start[len - 1] == '\r') {
                line_start[len - 1] = '\0';
            }

            if (strlen(line_start) > 0) {
                printf("[SS] Received: %s\n", line_start);
                parse_and_handle(client_sock, line_start);
            }

            // Move to next part of buffer (after processed line)
            line_start = nl + 1;
        }

        // Move leftover partial data to start of buffer
        size_t remaining = strlen(line_start);
        memmove(workbuf, line_start, remaining + 1);
        worklen = remaining;
    }
}


int main() {
    ensure_directories();

    int server_sock, client_sock;
    struct sockaddr_in server_addr, client_addr;
    socklen_t addr_size;

    server_sock = socket(AF_INET, SOCK_STREAM, 0);

    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(CLIENT_PORT);
    server_addr.sin_addr.s_addr = INADDR_ANY;

    bind(server_sock, (struct sockaddr*)&server_addr, sizeof(server_addr));
    listen(server_sock, 5);

    printf("[SS] Storage Server ready on port %d\n", CLIENT_PORT);

    while(1) {
        addr_size = sizeof(client_addr);
        client_sock = accept(server_sock, (struct sockaddr*)&client_addr, &addr_size);
        handle_client(client_sock);
        close(client_sock);
    }

    return 0;
}
