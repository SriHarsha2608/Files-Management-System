#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/stat.h>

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
        write(client, "{ \"status\":\"ERR\", \"reason\":\"FILE_NOT_FOUND\" }\n", 55);
        return;
    }

    char response[MAX_MSG];
    snprintf(response, sizeof(response),
             "{ \"status\":\"OK\", \"content\":\"%s\" }\n",
             content);

    write(client, response, strlen(response));
    free(content);
}

void handle_write(int client, const char *filename, const char *newcontent) {
    char *old = load_file(filename);
    if (old) save_snapshot(filename, old);

    save_file(filename, newcontent);

    write(client, "{ \"status\":\"OK\", \"msg\":\"WRITE DONE\" }\n", 45);
}

//understand this part later
void parse_and_handle(int client, char *buf) {
    char cmd[32], filename[MAX_FILENAME], content[MAX_MSG];

    if (sscanf(buf, "{ \"cmd\":\"READ\", \"filename\":\"%[^\"]\" }", filename) == 1) {
        handle_read(client, filename);
        return;
    }

    if (sscanf(buf,
               "{ \"cmd\":\"WRITE\", \"filename\":\"%[^\"]\", \"content\":\"%[^\"]\" }",
               filename, content) == 2) {
        handle_write(client, filename, content);
        return;
    }

    write(client, "{ \"status\":\"ERR\", \"reason\":\"UNKNOWN_CMD\" }\n", 50);
}
//till here

void handle_client(int client_sock) {
    char buffer[MAX_MSG];
    while(1)
    {
        memset(buffer, 0, sizeof(buffer));
        int bytes_read = read(client_sock, buffer, sizeof(buffer) - 1);
        if(bytes_read<=0) break;
    }
    // buffer[strcspn(buffer, "\r\n")];
    read(client_sock, buffer, sizeof(buffer));
    printf("[SS] Received: %s\n", buffer);
    parse_and_handle(client_sock, buffer);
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
