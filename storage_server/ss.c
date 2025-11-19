#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <errno.h>
#include <ctype.h>
#include <stdbool.h>
#include <time.h>

// Global path variables
char BASE_DIR[1024] = "./storage_server";
char DATA_DIR[1024];
char SNAP_DIR[1024];
char LOG_DIR[1024];

char NM_IP[INET_ADDRSTRLEN] = "127.0.0.1";  // Default, can be overridden by command-line
char ADVERTISE_IP[INET_ADDRSTRLEN] = "";  // Optional: explicitly set IP to advertise
#define NM_PORT 9000
#define MAX_FILENAME 256
#define MAX_MSG 4096
#define MAX_LOCKS 128
#define MAX_USERNAME 64

int CLIENT_PORT = 9100;

typedef struct {
    bool active;
    char filename[MAX_FILENAME];
    int sentence_index;
    int owner_fd;
} SentenceLock;

typedef struct {
    bool active;
    int owner_fd;
    int lock_slot;
    char filename[MAX_FILENAME];
    int sentence_index;
    int original_sentence_index;
    bool append_mode;
    char username[MAX_USERNAME];
    char **sentences;
    int sentence_count;
    char **words;
    int word_count;
    int word_capacity;
    char trailing_punct;
    char *original_content;
    bool dirty;
} WriteSession;

typedef struct {
    int socket_fd;
    struct sockaddr_in addr;
} ClientThreadArg;

static SentenceLock g_sentence_locks[MAX_LOCKS];
static pthread_mutex_t g_lock_mutex = PTHREAD_MUTEX_INITIALIZER;
static FILE *g_log_file = NULL;
static pthread_mutex_t g_log_mutex = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    char ip[INET_ADDRSTRLEN];
    int port;
    char username[MAX_USERNAME];
    char cmd[32];
} ClientLogContext;

static __thread ClientLogContext g_log_ctx;

static void send_error(int client, const char *reason);
static void send_ok_message(int client, const char *msg);
static void send_plain_line(int client, const char *line, size_t len);
static int json_get_string(const char *json, const char *key, char *out, size_t out_size);
static int json_get_int(const char *json, const char *key, int *out);
static int acquire_sentence_lock(const char *filename, int sentence_index, int owner_fd);
static void release_sentence_lock_slot(int slot);
static void release_sentence_locks_for_owner(int owner_fd);
static void session_reset(WriteSession *session);
static int split_into_sentences(const char *content, char ***out_sentences, int *out_count);
static int split_sentence_into_words(const char *sentence, char ***out_words, int *out_count, int *out_capacity, char *punctuation);
static void free_string_array(char **arr, int count);
static char *join_words(char **words, int word_count, char punctuation);
static char *join_sentences(char **sentences, int count);
static char *json_escape(const char *src);
static int save_file_atomic(const char *filename, const char *content);
static bool file_has_active_lock(const char *filename);
static void register_with_nm(void);
static void handle_create_file(int client, const char *filename, const char *initial_content);
static void init_logging(void);
static void log_event(const char *level, const char *ip, int port, const char *username, const char *cmd, const char *payload);
static char *build_files_manifest(void);
static void refresh_trailing_punctuation(WriteSession *session);
static int find_sentence_index_with_hint(char **sentences, int count, const char *target, int hint_index);
static int choose_non_loopback_ipv4(char *out, size_t out_size);
static int is_loopback_address(const char *ip);

void ensure_directories() {
    // Initialize path variables
    snprintf(DATA_DIR, sizeof(DATA_DIR), "%s/data/", BASE_DIR);
    snprintf(SNAP_DIR, sizeof(SNAP_DIR), "%s/snapshots/", BASE_DIR);
    snprintf(LOG_DIR, sizeof(LOG_DIR), "%s/logs", BASE_DIR);
    
    mkdir(BASE_DIR, 0777);
    mkdir(DATA_DIR, 0777);
    mkdir(SNAP_DIR, 0777);
    mkdir(LOG_DIR, 0755);
}

static int is_loopback_address(const char *ip) {
    if (!ip || !*ip) return 1;
    return (strcmp(ip, "127.0.0.1") == 0 || strcmp(ip, "0.0.0.0") == 0);
}

static int choose_non_loopback_ipv4(char *out, size_t out_size) {
    if (!out || out_size == 0) return 0;

    struct ifaddrs *ifaddr = NULL;
    if (getifaddrs(&ifaddr) == -1) {
        return 0;
    }

    int found = 0;
    for (struct ifaddrs *ifa = ifaddr; ifa != NULL; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) {
            continue;
        }
        if (ifa->ifa_flags & IFF_LOOPBACK) {
            continue;
        }

        struct sockaddr_in *sa = (struct sockaddr_in *)ifa->ifa_addr;
        char candidate[INET_ADDRSTRLEN];
        if (!inet_ntop(AF_INET, &sa->sin_addr, candidate, sizeof(candidate))) {
            continue;
        }

        if (is_loopback_address(candidate)) {
            continue;
        }

        strncpy(out, candidate, out_size - 1);
        out[out_size - 1] = '\0';
        found = 1;
        break;
    }

    freeifaddrs(ifaddr);
    return found;
}

void build_filepath(char *dest, const char *filename) {
    snprintf(dest, 512, "%s%s", DATA_DIR, filename);
}

void build_snapshot_path(char *dest, const char *filename) {
    snprintf(dest, 1024, "%s%s.bak", SNAP_DIR, filename);
}

int file_exists(const char *path) {
    return access(path, F_OK) == 0;
}

static int append_sentence(char ***arr, int *count, int *capacity, const char *src) {
    if (!arr || !count || !capacity) return 0;
    if (*count >= *capacity) {
        int new_capacity = (*capacity == 0) ? 4 : (*capacity * 2);
        char **tmp = (char **)realloc(*arr, sizeof(char *) * new_capacity);
        if (!tmp) {
            return 0;
        }
        *arr = tmp;
        *capacity = new_capacity;
    }

    (*arr)[*count] = strdup(src ? src : "");
    if (!(*arr)[*count]) {
        return 0;
    }
    (*count)++;
    return 1;
}

static void init_logging(void) {
    pthread_mutex_lock(&g_log_mutex);
    if (g_log_file) {
        pthread_mutex_unlock(&g_log_mutex);
        return;
    }

    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    char filename[1024];
    if (tm_info) {
        strftime(filename, sizeof(filename), "ss_%Y%m%d_%H%M%S.log", tm_info);
        char full_path[1024];
        snprintf(full_path, sizeof(full_path), "%s/%s", LOG_DIR, filename);
        g_log_file = fopen(full_path, "a");
    } else {
        char full_path[1024];
        snprintf(full_path, sizeof(full_path), "%s/ss.log", LOG_DIR);
        g_log_file = fopen(full_path, "a");
    }

    if (!g_log_file) {
        pthread_mutex_unlock(&g_log_mutex);
        return;
    }

    setvbuf(g_log_file, NULL, _IONBF, 0);
    pthread_mutex_unlock(&g_log_mutex);
}

static void log_event(const char *level, const char *ip, int port, const char *username, const char *cmd, const char *payload) {
    if (!g_log_file) {
        return;
    }

    pthread_mutex_lock(&g_log_mutex);
    time_t now = time(NULL);
    char timestamp[64];
    struct tm *tm_info = localtime(&now);
    if (tm_info) {
        strftime(timestamp, sizeof(timestamp), "%Y-%m-%d %H:%M:%S", tm_info);
    } else {
        strcpy(timestamp, "unknown");
    }

    fprintf(g_log_file, "[%s] [%s] IP=%s PORT=%d USER=%s CMD=%s MSG=%s\n",
            timestamp,
            level ? level : "INFO",
            ip ? ip : "-",
            port,
            (username && *username) ? username : "-",
            (cmd && *cmd) ? cmd : "-",
            payload ? payload : "-");
    pthread_mutex_unlock(&g_log_mutex);
}

static char *build_files_manifest(void) {
    DIR *dir = opendir(DATA_DIR);
    if (!dir) {
        return strdup("[]");
    }

    size_t capacity = 256;
    char *buffer = (char *)malloc(capacity);
    if (!buffer) {
        closedir(dir);
        return strdup("[]");
    }
    buffer[0] = '\0';
    strcat(buffer, "[");

    struct dirent *entry;
    int first = 1;
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        char path[1024];
        snprintf(path, sizeof(path), "%s%s", DATA_DIR, entry->d_name);
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
            continue;
        }

        size_t needed = strlen(buffer) + strlen(entry->d_name) + 5;
        if (needed >= capacity) {
            capacity *= 2;
            char *tmp = (char *)realloc(buffer, capacity);
            if (!tmp) {
                free(buffer);
                closedir(dir);
                return strdup("[]");
            }
            buffer = tmp;
        }

        if (!first) {
            strcat(buffer, ",");
        }
        first = 0;

        strcat(buffer, "\"");
        strcat(buffer, entry->d_name);
        strcat(buffer, "\"");
    }

    strcat(buffer, "]");
    closedir(dir);
    return buffer;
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
    log_event("RESPONSE", g_log_ctx.ip, g_log_ctx.port, g_log_ctx.username, g_log_ctx.cmd, json);
}

static void send_error(int client, const char *reason) {
    char buf[MAX_MSG];
    snprintf(buf, sizeof(buf), "{ \"status\":\"ERR\", \"reason\":\"%s\" }", reason);
    send_json(client, buf);
}

static void send_ok_message(int client, const char *msg) {
    if (msg && *msg) {
        char buf[MAX_MSG];
        snprintf(buf, sizeof(buf), "{ \"status\":\"OK\", \"msg\":\"%s\" }", msg);
        send_json(client, buf);
    } else {
        send_json(client, "{ \"status\":\"OK\" }");
    }
}

static void send_plain_line(int client, const char *line, size_t len) {
    if (!line) return;
    if (len == (size_t)-1) {
        len = strlen(line);
    }
    if (len > 0) {
        write(client, line, len);
        char preview[128];
        size_t copy_len = len < (sizeof(preview) - 1) ? len : (sizeof(preview) - 1);
        memcpy(preview, line, copy_len);
        preview[copy_len] = '\0';
        log_event("RESPONSE", g_log_ctx.ip, g_log_ctx.port, g_log_ctx.username, g_log_ctx.cmd, preview);
    } else {
        log_event("RESPONSE", g_log_ctx.ip, g_log_ctx.port, g_log_ctx.username, g_log_ctx.cmd, "");
    }
    write(client, "", 1);
}

static const char *skip_spaces(const char *p) {
    while (p && *p && isspace((unsigned char)*p)) {
        p++;
    }
    return p;
}

static int json_get_string(const char *json, const char *key, char *out, size_t out_size) {
    if (!json || !key || !out || out_size == 0) return 0;

    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *p = strstr(json, pattern);
    if (!p) return 0;

    p += strlen(pattern);
    p = skip_spaces(p);
    if (!p || *p != ':') return 0;
    p++;
    p = skip_spaces(p);
    if (!p || *p != '"') return 0;
    p++;

    const char *start = p;
    while (*p && *p != '"') {
        if (*p == '\\' && *(p + 1)) {
            p += 2;
            continue;
        }
        p++;
    }
    if (*p != '"') return 0;

    // Now unescape the string properly
    size_t idx = 0;
    p = start;
    while (*p && *p != '"' && idx < out_size - 1) {
        if (*p == '\\' && *(p + 1)) {
            p++; // Skip the backslash
            switch (*p) {
                case 'n':  out[idx++] = '\n'; break;
                case 'r':  out[idx++] = '\r'; break;
                case 't':  out[idx++] = '\t'; break;
                case '\\': out[idx++] = '\\'; break;
                case '"':  out[idx++] = '"'; break;
                case '/':  out[idx++] = '/'; break;
                default:   out[idx++] = *p; break; // Keep other escaped chars as-is
            }
            p++;
        } else {
            out[idx++] = *p++;
        }
    }
    out[idx] = '\0';
    return 1;
}

static int json_get_int(const char *json, const char *key, int *out) {
    if (!json || !key || !out) return 0;

    char pattern[128];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *p = strstr(json, pattern);
    if (!p) return 0;

    p += strlen(pattern);
    p = skip_spaces(p);
    if (!p || *p != ':') return 0;
    p++;
    p = skip_spaces(p);
    if (!p) return 0;

    char *endptr = NULL;
    long val = strtol(p, &endptr, 10);
    if (p == endptr) return 0;
    *out = (int)val;
    return 1;
}

static int acquire_sentence_lock(const char *filename, int sentence_index, int owner_fd) {
    int result = -1;

    pthread_mutex_lock(&g_lock_mutex);

    for (int i = 0; i < MAX_LOCKS; i++) {
        SentenceLock *lock = &g_sentence_locks[i];
        if (lock->active && lock->sentence_index == sentence_index && strcmp(lock->filename, filename) == 0) {
            if (lock->owner_fd == owner_fd) {
                result = i;
            }
            pthread_mutex_unlock(&g_lock_mutex);
            return result;
        }
    }

    for (int i = 0; i < MAX_LOCKS; i++) {
        SentenceLock *lock = &g_sentence_locks[i];
        if (!lock->active) {
            lock->active = true;
            lock->sentence_index = sentence_index;
            lock->owner_fd = owner_fd;
            strncpy(lock->filename, filename, sizeof(lock->filename) - 1);
            lock->filename[sizeof(lock->filename) - 1] = '\0';
            result = i;
            break;
        }
    }

    pthread_mutex_unlock(&g_lock_mutex);
    return result;
}

static void release_sentence_lock_slot(int slot) {
    if (slot < 0 || slot >= MAX_LOCKS) return;

    pthread_mutex_lock(&g_lock_mutex);
    g_sentence_locks[slot].active = false;
    g_sentence_locks[slot].filename[0] = '\0';
    g_sentence_locks[slot].sentence_index = 0;
    g_sentence_locks[slot].owner_fd = -1;
    pthread_mutex_unlock(&g_lock_mutex);
}

static void release_sentence_locks_for_owner(int owner_fd) {
    pthread_mutex_lock(&g_lock_mutex);
    for (int i = 0; i < MAX_LOCKS; i++) {
        if (g_sentence_locks[i].active && g_sentence_locks[i].owner_fd == owner_fd) {
            g_sentence_locks[i].active = false;
            g_sentence_locks[i].filename[0] = '\0';
            g_sentence_locks[i].sentence_index = 0;
            g_sentence_locks[i].owner_fd = -1;
        }
    }
    pthread_mutex_unlock(&g_lock_mutex);
}

static void free_string_array(char **arr, int count) {
    if (!arr) return;
    for (int i = 0; i < count; i++) {
        free(arr[i]);
    }
    free(arr);
}

static int split_into_sentences(const char *content, char ***out_sentences, int *out_count) {
    if (!content || !out_sentences || !out_count) return 0;

    int capacity = 8;
    int count = 0;
    char **sentences = malloc(sizeof(char *) * capacity);
    if (!sentences) return 0;

    const char *p = content;
    const char *start = content;
    while (*p) {
        if (*p == '.' || *p == '!' || *p == '?') {
            size_t len = (size_t)(p - start + 1);
            char *sentence = malloc(len + 1);
            if (!sentence) {
                free_string_array(sentences, count);
                return 0;
            }
            memcpy(sentence, start, len);
            sentence[len] = '\0';

            if (count == capacity) {
                capacity *= 2;
                char **tmp = realloc(sentences, sizeof(char *) * capacity);
                if (!tmp) {
                    free(sentence);
                    free_string_array(sentences, count);
                    return 0;
                }
                sentences = tmp;
            }
            sentences[count++] = sentence;
            p++;
            while (*p && isspace((unsigned char)*p)) {
                p++;
            }
            start = p;
            continue;
        }
        p++;
    }

    if (start && *start) {
        size_t len = (size_t)(p - start);
        char *sentence = malloc(len + 1);
        if (!sentence) {
            free_string_array(sentences, count);
            return 0;
        }
        memcpy(sentence, start, len);
        sentence[len] = '\0';
        if (count == capacity) {
            capacity *= 2;
            char **tmp = realloc(sentences, sizeof(char *) * capacity);
            if (!tmp) {
                free(sentence);
                free_string_array(sentences, count);
                return 0;
            }
            sentences = tmp;
        }
        sentences[count++] = sentence;
    }

    *out_sentences = sentences;
    *out_count = count;
    return 1;
}

static int split_sentence_into_words(const char *sentence, char ***out_words, int *out_count, int *out_capacity, char *punctuation) {
    if (!sentence || !out_words || !out_count || !out_capacity || !punctuation) return 0;

    size_t len = strlen(sentence);
    char punct = 0;
    if (len > 0) {
        char last = sentence[len - 1];
        if (last == '.' || last == '!' || last == '?') {
            punct = last;
        }
    }

    char *copy = strdup(sentence);
    if (!copy) return 0;

    int capacity = 8;
    int count = 0;
    char **words = malloc(sizeof(char *) * capacity);
    if (!words) {
        free(copy);
        return 0;
    }

    char *token = copy;
    while (*token) {
        token = (char *)skip_spaces(token);
        if (!*token) break;

        char *end = token;
        while (*end && !isspace((unsigned char)*end)) {
            end++;
        }

        size_t wlen = (size_t)(end - token);
        char *word = malloc(wlen + 1);
        if (!word) {
            free_string_array(words, count);
            free(copy);
            return 0;
        }
        memcpy(word, token, wlen);
        word[wlen] = '\0';

        if (count == capacity) {
            capacity *= 2;
            char **tmp = realloc(words, sizeof(char *) * capacity);
            if (!tmp) {
                free(word);
                free_string_array(words, count);
                free(copy);
                return 0;
            }
            words = tmp;
        }

        words[count++] = word;
        token = end;
    }

    // Remove trailing punctuation from the last word if it matches the sentence punctuation
    if (count > 0 && punct != 0) {
        char *last_word = words[count - 1];
        size_t last_len = strlen(last_word);
        if (last_len > 0 && last_word[last_len - 1] == punct) {
            last_word[last_len - 1] = '\0';
        }
    }

    free(copy);
    *out_words = words;
    *out_count = count;
    *out_capacity = capacity;
    *punctuation = punct;
    return 1;
}

static char *join_words(char **words, int word_count, char punctuation) {
    size_t total = 0;
    for (int i = 0; i < word_count; i++) {
        total += strlen(words[i]);
        if (i != word_count - 1) total += 1;
    }

    int append_punct = 0;
    if (punctuation) {
        if (word_count == 0) {
            append_punct = 1;
        } else {
            char *last = words[word_count - 1];
            size_t len = strlen(last);
            if (len == 0 || last[len - 1] != punctuation) {
                append_punct = 1;
            }
        }
    }

    if (append_punct) {
        total += 1;
    }

    char *sentence = malloc(total + 1);
    if (!sentence) return NULL;

    sentence[0] = '\0';
    for (int i = 0; i < word_count; i++) {
        strcat(sentence, words[i]);
        if (i != word_count - 1) strcat(sentence, " ");
    }

    if (append_punct) {
        size_t len = strlen(sentence);
        sentence[len] = punctuation;
        sentence[len + 1] = '\0';
    }

    return sentence;
}

static char *join_sentences(char **sentences, int count) {
    size_t total = 0;
    for (int i = 0; i < count; i++) {
        total += strlen(sentences[i]);
        if (i != count - 1) total += 1;
    }
    char *result = malloc(total + 1);
    if (!result) return NULL;
    result[0] = '\0';
    for (int i = 0; i < count; i++) {
        strcat(result, sentences[i]);
        if (i != count - 1) strcat(result, " ");
    }
    return result;
}

static void refresh_trailing_punctuation(WriteSession *session) {
    if (!session) return;

    // Check if the last word has punctuation attached
    // Only update trailing_punct if we find one, don't reset to 0
    while (session->word_count > 0) {
        char *last = session->words[session->word_count - 1];
        if (!last) {
            session->word_count--;
            continue;
        }

        size_t len = strlen(last);
        if (len == 0) {
            free(last);
            session->words[session->word_count - 1] = NULL;
            session->word_count--;
            continue;
        }

        char ch = last[len - 1];
        if (ch == '.' || ch == '!' || ch == '?') {
            session->trailing_punct = ch;
        }
        // Don't reset to 0 - preserve original sentence punctuation
        break;
    }
}

static int find_sentence_index_with_hint(char **sentences, int count, const char *target, int hint_index) {
    if (!sentences || !target || *target == '\0') {
        return -1;
    }

    if (hint_index >= 0 && hint_index < count && strcmp(sentences[hint_index], target) == 0) {
        return hint_index;
    }

    if (hint_index < 0 || hint_index >= count) {
        for (int i = 0; i < count; i++) {
            if (strcmp(sentences[i], target) == 0) {
                return i;
            }
        }
        return -1;
    }

    for (int offset = 1; offset < count; offset++) {
        int forward = hint_index + offset;
        if (forward < count && strcmp(sentences[forward], target) == 0) {
            return forward;
        }
        int backward = hint_index - offset;
        if (backward >= 0 && strcmp(sentences[backward], target) == 0) {
            return backward;
        }
    }
    return -1;
}

static void session_reset(WriteSession *session) {
    if (!session) return;
    if (session->lock_slot >= 0) {
        release_sentence_lock_slot(session->lock_slot);
    }
    free_string_array(session->words, session->word_count);
    free_string_array(session->sentences, session->sentence_count);
    free(session->original_content);
    memset(session, 0, sizeof(*session));
    session->lock_slot = -1;
    session->owner_fd = -1;
    session->original_sentence_index = -1;
}

static int save_file_atomic(const char *filename, const char *content) {
    if (!filename || !content) return -1;

    char path[1024];
    char tmp_path[1024];
    build_filepath(path, filename);
    snprintf(tmp_path, sizeof(tmp_path), "%s%s.tmp", DATA_DIR, filename);

    FILE *tmp = fopen(tmp_path, "w");
    if (!tmp) return -1;

    size_t len = strlen(content);
    size_t written = fwrite(content, 1, len, tmp);
    fflush(tmp);
    if (fclose(tmp) != 0 || written != len) {
        remove(tmp_path);
        return -1;
    }

    if (remove(path) != 0 && errno != ENOENT) {
        remove(tmp_path);
        return -1;
    }

    if (rename(tmp_path, path) != 0) {
        remove(tmp_path);
        return -1;
    }
    return 0;
}

static char *json_escape(const char *src) {
    if (!src) {
        char *empty = malloc(1);
        if (empty) empty[0] = '\0';
        return empty;
    }

    size_t extra = 0;
    for (const char *p = src; *p; p++) {
        switch (*p) {
            case '\\':
            case '"':
            case '\n':
            case '\r':
            case '\t':
                extra++;
                break;
            default:
                if ((unsigned char)*p < 0x20) {
                    extra += 5;
                }
                break;
        }
    }

    size_t len = strlen(src);
    char *out = malloc(len + extra + 1);
    if (!out) return NULL;

    char *w = out;
    for (const char *p = src; *p; p++) {
        unsigned char ch = (unsigned char)*p;
        switch (ch) {
            case '\\': *w++ = '\\'; *w++ = '\\'; break;
            case '"': *w++ = '\\'; *w++ = '"'; break;
            case '\n': *w++ = '\\'; *w++ = 'n'; break;
            case '\r': *w++ = '\\'; *w++ = 'r'; break;
            case '\t': *w++ = '\\'; *w++ = 't'; break;
            default:
                if (ch < 0x20) {
                    sprintf(w, "\\u%04x", ch);
                    w += 6;
                } else {
                    *w++ = (char)ch;
                }
                break;
        }
    }
    *w = '\0';
    return out;
}

char *load_file(const char *filename) {
    char path[1024];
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
    char path[1024];
    build_filepath(path, filename);

    FILE *f = fopen(path, "w");
    fprintf(f, "%s", content);
    fclose(f);
}

void save_snapshot(const char *filename, const char *content) {
    char path[1024];
    build_snapshot_path(path, filename);

    FILE *f = fopen(path, "w");
    fprintf(f, "%s", content);
    fclose(f);
}

static void handle_create_file(int client, const char *filename, const char *initial_content) {
    if (!filename || !*filename) {
        send_error(client, "BAD_REQUEST");
        return;
    }

    char path[1024];
    build_filepath(path, filename);

    if (file_exists(path)) {
        send_error(client, "ALREADY_EXISTS");
        return;
    }

    const char *content = initial_content ? initial_content : "";
    if (save_file_atomic(filename, content) != 0) {
        send_error(client, "UNKNOWN");
        return;
    }

    send_ok_message(client, "CREATED");
}

void handle_read(int client, const char *filename) {
    char *content = load_file(filename);
    if (!content) {
        send_error(client, "FILE_NOT_FOUND");
        return;
    }

    char *escaped = json_escape(content);
    if (!escaped) {
        free(content);
        send_error(client, "UNKNOWN");
        return;
    }

    char response[MAX_MSG];
    snprintf(response, sizeof(response),
             "{ \"status\":\"OK\", \"content\":\"%s\" }",
             escaped);

    send_json(client, response);
    free(escaped);
    free(content);
}

static void register_with_nm(void) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) {
        perror("[SS] socket");
        return;
    }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(NM_PORT);
    if (inet_pton(AF_INET, NM_IP, &addr.sin_addr) <= 0) {
        perror("[SS] inet_pton");
        close(sock);
        return;
    }

    // Set socket timeout for both send and receive
    struct timeval timeout;
    timeout.tv_sec = 5;
    timeout.tv_usec = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

    if (connect(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("[SS] connect NM");
        close(sock);
        return;
    }
    
    printf("[SS] Connected to Name Server successfully\n");

    // Determine our IP to advertise to clients
    char local_ip[INET_ADDRSTRLEN];
    
    // If user provided explicit IP, use that
    if (ADVERTISE_IP[0] != '\0') {
        strncpy(local_ip, ADVERTISE_IP, sizeof(local_ip));
        local_ip[sizeof(local_ip) - 1] = '\0';
    } else {
        // Auto-detect: use the local address from the socket connected to NM
        struct sockaddr_in local_addr;
        socklen_t local_len = sizeof(local_addr);
        if (getsockname(sock, (struct sockaddr *)&local_addr, &local_len) == 0) {
            if (inet_ntop(AF_INET, &local_addr.sin_addr, local_ip, sizeof(local_ip)) == NULL) {
                strncpy(local_ip, "127.0.0.1", sizeof(local_ip));
            }
        } else {
            strncpy(local_ip, "127.0.0.1", sizeof(local_ip));
        }

        if (is_loopback_address(local_ip)) {
            char detected[INET_ADDRSTRLEN];
            if (choose_non_loopback_ipv4(detected, sizeof(detected))) {
                strncpy(local_ip, detected, sizeof(local_ip) - 1);
                local_ip[sizeof(local_ip) - 1] = '\0';
                printf("[SS] Detected non-loopback IP %s for advertisement\n", local_ip);
            } else {
                printf("[SS] WARNING: Unable to find non-loopback interface, advertising %s\n", local_ip);
            }
        }
    }
    
    printf("[SS] Registering with NM using IP: %s (port: %d)\n", local_ip, CLIENT_PORT);

    char *files_json = build_files_manifest();
    if (!files_json) {
        files_json = strdup("[]");
    }

    size_t payload_len = strlen(files_json) + 200;
    char *msg = (char *)malloc(payload_len);
    if (!msg) {
        free(files_json);
        close(sock);
        return;
    }

    int n = snprintf(msg, payload_len,
                     "{ \"cmd\":\"register_ss\", \"ip\":\"%s\", \"nm_port\":%d, \"client_port\":%d, \"files\":%s }\n",
                     local_ip, NM_PORT, CLIENT_PORT, files_json);
    free(files_json);

    if (n > 0) {
        char preview[256];
        size_t copy_len = (size_t)n < sizeof(preview) - 1 ? (size_t)n : sizeof(preview) - 1;
        memcpy(preview, msg, copy_len);
        preview[copy_len] = '\0';
        char *newline = strchr(preview, '\n');
        if (newline) *newline = '\0';
        log_event("REQUEST", "127.0.0.1", NM_PORT, "-", "REGISTER_SS", preview);
        if (write(sock, msg, (size_t)n) < 0) {
            perror("[SS] register send");
            free(msg);
            close(sock);
            return;
        }
    }
    free(msg);

    printf("[SS] Waiting for NM response...\n");
    char buf[256];
    ssize_t r = read(sock, buf, sizeof(buf) - 1);
    if (r > 0) {
        buf[r] = '\0';
        printf("[SS] NM reply: %s\n", buf);
        log_event("RESPONSE", "127.0.0.1", NM_PORT, "-", "REGISTER_SS", buf);
    } else if (r == 0) {
        printf("[SS] WARNING: Name Server closed connection without response\n");
        log_event("ERROR", "127.0.0.1", NM_PORT, "-", "REGISTER_SS", "Connection closed");
    } else {
        perror("[SS] read NM response");
        log_event("ERROR", "127.0.0.1", NM_PORT, "-", "REGISTER_SS", "Read timeout or error");
    }

    close(sock);
}

static bool file_has_active_lock(const char *filename) {
    bool locked = false;

    pthread_mutex_lock(&g_lock_mutex);
    for (int i = 0; i < MAX_LOCKS; i++) {
        if (g_sentence_locks[i].active && strcmp(g_sentence_locks[i].filename, filename) == 0) {
            locked = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_lock_mutex);
    return locked;
}

static void handle_write_begin(int client, const char *filename, int sentence_index, WriteSession *session, const char *username) {
    if (!session) {
        send_error(client, "UNKNOWN");
        return;
    }

    if (sentence_index < 0) {
        send_error(client, "INVALID_INDEX");
        return;
    }

    if (session->active) {
        send_error(client, "SENTENCE LOCKED");
        return;
    }

    char *content = load_file(filename);
    if (!content) {
        send_error(client, "FILE_NOT_FOUND");
        return;
    }

    char **sentences = NULL;
    int sentence_count = 0;
    if (!split_into_sentences(content, &sentences, &sentence_count)) {
        free(content);
        send_error(client, "INVALID_INDEX");
        return;
    }

    int requested_index = sentence_index;
    bool append_mode = false;

    // Handle empty file case - allow writing to index 0
    if (sentence_count == 0 && sentence_index == 0) {
        append_mode = true;
        char **tmp = (char **)realloc(sentences, sizeof(char *) * 1);
        if (!tmp) {
            free_string_array(sentences, sentence_count);
            free(content);
            send_error(client, "UNKNOWN");
            return;
        }
        sentences = tmp;
        sentences[0] = strdup("");
        if (!sentences[0]) {
            free_string_array(sentences, sentence_count);
            free(content);
            send_error(client, "UNKNOWN");
            return;
        }
        sentence_count = 1;
    }
    // For non-empty files, check if we're trying to add a new sentence
    else if (sentence_index == sentence_count) {
        // Check if the previous sentence ends with proper punctuation
        if (sentence_count > 0) {
            const char *prev_sentence = sentences[sentence_count - 1];
            size_t len = strlen(prev_sentence);
            if (len == 0 || (prev_sentence[len - 1] != '.' && prev_sentence[len - 1] != '!' && prev_sentence[len - 1] != '?')) {
                free_string_array(sentences, sentence_count);
                free(content);
                send_error(client, "INVALID_INDEX");
                return;
            }
        }
        
        // Previous sentence has proper punctuation, allow adding new sentence
        append_mode = true;
        char **tmp = (char **)realloc(sentences, sizeof(char *) * (sentence_count + 1));
        if (!tmp) {
            free_string_array(sentences, sentence_count);
            free(content);
            send_error(client, "UNKNOWN");
            return;
        }
        sentences = tmp;
        sentences[sentence_count] = strdup("");
        if (!sentences[sentence_count]) {
            free_string_array(sentences, sentence_count);
            free(content);
            send_error(client, "UNKNOWN");
            return;
        }
        sentence_count++;
    }
    // Reject if index is beyond the next possible sentence
    else if (sentence_index > sentence_count) {
        free_string_array(sentences, sentence_count);
        free(content);
        send_error(client, "INVALID_INDEX");
        return;
    }
    // Reject if trying to edit beyond existing sentences (and not adding new one)
    else if (sentence_index >= sentence_count) {
        free_string_array(sentences, sentence_count);
        free(content);
        send_error(client, "INVALID_INDEX");
        return;
    }

    int slot = acquire_sentence_lock(filename, sentence_index, client);
    if (slot < 0) {
        free_string_array(sentences, sentence_count);
        free(content);
        send_error(client, "SENTENCE LOCKED");
        return;
    }

    char **words = NULL;
    int word_count = 0;
    int word_capacity = 0;
    char punctuation = 0;
    if (!split_sentence_into_words(sentences[sentence_index], &words, &word_count, &word_capacity, &punctuation)) {
        release_sentence_lock_slot(slot);
        free_string_array(sentences, sentence_count);
        free(content);
        send_error(client, "UNKNOWN");
        return;
    }

    session_reset(session);
    session->active = true;
    session->owner_fd = client;
    session->lock_slot = slot;
    strncpy(session->filename, filename, sizeof(session->filename) - 1);
    session->filename[sizeof(session->filename) - 1] = '\0';
    session->sentence_index = sentence_index;
    session->original_sentence_index = requested_index;
    session->append_mode = append_mode;
    session->sentences = sentences;
    session->sentence_count = sentence_count;
    session->words = words;
    session->word_count = word_count;
    session->word_capacity = word_capacity;
    session->trailing_punct = punctuation;
    session->original_content = content;
    session->dirty = false;
    if (username) {
        strncpy(session->username, username, sizeof(session->username) - 1);
        session->username[sizeof(session->username) - 1] = '\0';
    } else {
        session->username[0] = '\0';
    }

    send_ok_message(client, "LOCKED");
}

static void handle_update(int client, int word_index, const char *content, WriteSession *session, int replace_word) {
    if (!session || !session->active) {
        send_error(client, "NO_ACTIVE_WRITE");
        return;
    }

    if (word_index < 0) {
        send_error(client, "INVALID_INDEX");
        return;
    }

    if (!content) content = "";
    
    // Split content into individual words
    char **new_words = NULL;
    int new_word_count = 0;
    int new_word_capacity = 0;
    char content_punct = 0;
    
    if (!split_sentence_into_words(content, &new_words, &new_word_count, &new_word_capacity, &content_punct)) {
        send_error(client, "UNKNOWN");
        return;
    }
    
    // If the content has punctuation, update the session's trailing punctuation
    if (content_punct != 0) {
        session->trailing_punct = content_punct;
    }
    
    // If no words parsed from content, treat as empty
    if (new_word_count == 0 && !replace_word) {
        free_string_array(new_words, new_word_count);
        send_error(client, "BAD_REQUEST");
        return;
    }

    if (replace_word) {
        // Replace mode: replace one word with the new words
        if (word_index >= session->word_count) {
            free_string_array(new_words, new_word_count);
            send_error(client, "INVALID_INDEX");
            return;
        }
        
        // Calculate new total word count
        int new_total = session->word_count - 1 + new_word_count;
        int required_capacity = new_total;
        
        // Expand capacity if needed
        if (required_capacity > session->word_capacity) {
            int new_capacity = session->word_capacity > 0 ? session->word_capacity : 4;
            while (new_capacity < required_capacity) {
                new_capacity *= 2;
            }
            char **tmp = realloc(session->words, sizeof(char *) * new_capacity);
            if (!tmp) {
                free_string_array(new_words, new_word_count);
                send_error(client, "UNKNOWN");
                return;
            }
            session->words = tmp;
            session->word_capacity = new_capacity;
        }
        
        // Free the old word being replaced
        free(session->words[word_index]);
        
        if (new_word_count == 1) {
            // Simple replacement
            session->words[word_index] = new_words[0];
            free(new_words);
        } else if (new_word_count == 0) {
            // Remove the word (shift left)
            memmove(&session->words[word_index],
                    &session->words[word_index + 1],
                    sizeof(char *) * (session->word_count - word_index - 1));
            session->word_count--;
            free(new_words);
        } else {
            // Replace with multiple words
            // Shift right to make space
            memmove(&session->words[word_index + new_word_count],
                    &session->words[word_index + 1],
                    sizeof(char *) * (session->word_count - word_index - 1));
            
            // Insert new words
            for (int i = 0; i < new_word_count; i++) {
                session->words[word_index + i] = new_words[i];
            }
            session->word_count = new_total;
            free(new_words);
        }
    } else {
        // Insert mode: insert new words at the specified position
        if (word_index > session->word_count) {
            free_string_array(new_words, new_word_count);
            send_error(client, "INVALID_INDEX");
            return;
        }
        
        int new_total = session->word_count + new_word_count;
        int required_capacity = new_total;
        
        // Expand capacity if needed
        if (required_capacity > session->word_capacity) {
            int new_capacity = session->word_capacity > 0 ? session->word_capacity : 4;
            while (new_capacity < required_capacity) {
                new_capacity *= 2;
            }
            char **tmp = realloc(session->words, sizeof(char *) * new_capacity);
            if (!tmp) {
                free_string_array(new_words, new_word_count);
                send_error(client, "UNKNOWN");
                return;
            }
            session->words = tmp;
            session->word_capacity = new_capacity;
        }

        // Shift existing words to make room
        if (word_index < session->word_count) {
            memmove(&session->words[word_index + new_word_count],
                    &session->words[word_index],
                    sizeof(char *) * (session->word_count - word_index));
        }
        
        // Insert new words
        for (int i = 0; i < new_word_count; i++) {
            session->words[word_index + i] = new_words[i];
        }
        session->word_count = new_total;
        free(new_words);
    }

    refresh_trailing_punctuation(session);

    session->dirty = true;
    send_ok_message(client, "UPDATED");
}

static void handle_commit(int client, WriteSession *session) {
    if (!session || !session->active) {
        send_error(client, "NO_ACTIVE_WRITE");
        return;
    }

    refresh_trailing_punctuation(session);

    char *updated_text = join_words(session->words, session->word_count, session->trailing_punct);
    if (!updated_text) {
        send_error(client, "UNKNOWN");
        session_reset(session);
        return;
    }

    char **replacement = NULL;
    int replacement_count = 0;
    int replacement_capacity = 0;

    if (!split_into_sentences(updated_text, &replacement, &replacement_count) || replacement_count == 0) {
        // Treat as a single sentence if splitter returned nothing
        free_string_array(replacement, replacement_count);
        replacement = NULL;
        replacement_count = 0;
        replacement_capacity = 0;
        if (!append_sentence(&replacement, &replacement_count, &replacement_capacity, updated_text)) {
            free(updated_text);
            send_error(client, "UNKNOWN");
            session_reset(session);
            return;
        }
    }
    free(updated_text);

    char *latest_content = load_file(session->filename);
    if (!latest_content) {
        free_string_array(replacement, replacement_count);
        send_error(client, "FILE_NOT_FOUND");
        session_reset(session);
        return;
    }

    char **current_sentences = NULL;
    int current_count = 0;
    if (!split_into_sentences(latest_content, &current_sentences, &current_count)) {
        free(latest_content);
        free_string_array(replacement, replacement_count);
        send_error(client, "UNKNOWN");
        session_reset(session);
        return;
    }
    free(latest_content);

    int target_index = -1;
    if (session->append_mode) {
        target_index = current_count;
    } else {
        const char *baseline = NULL;
        if (session->sentences && session->original_sentence_index >= 0 &&
            session->original_sentence_index < session->sentence_count) {
            baseline = session->sentences[session->original_sentence_index];
        }

        if (baseline && *baseline) {
            target_index = find_sentence_index_with_hint(current_sentences, current_count, baseline, session->original_sentence_index);
        }

        if (target_index < 0) {
            target_index = session->original_sentence_index;
        }
        if (target_index < 0) {
            target_index = 0;
        }
        if (target_index > current_count) {
            target_index = current_count;
        }
    }

    int merged_capacity = current_count + replacement_count + 4;
    char **merged = (char **)malloc(sizeof(char *) * merged_capacity);
    if (!merged) {
        free_string_array(current_sentences, current_count);
        free_string_array(replacement, replacement_count);
        send_error(client, "UNKNOWN");
        session_reset(session);
        return;
    }
    int merged_count = 0;

    // Copy sentences before the target index
    int copy_limit = (target_index < current_count) ? target_index : current_count;
    for (int i = 0; i < copy_limit; i++) {
        if (!append_sentence(&merged, &merged_count, &merged_capacity, current_sentences[i])) {
            free_string_array(current_sentences, current_count);
            free_string_array(replacement, replacement_count);
            free_string_array(merged, merged_count);
            send_error(client, "UNKNOWN");
            session_reset(session);
            return;
        }
    }

    // Insert replacement sentences
    for (int i = 0; i < replacement_count; i++) {
        if (!append_sentence(&merged, &merged_count, &merged_capacity, replacement[i])) {
            free_string_array(current_sentences, current_count);
            free_string_array(replacement, replacement_count);
            free_string_array(merged, merged_count);
            send_error(client, "UNKNOWN");
            session_reset(session);
            return;
        }
    }

    // Copy remaining sentences after the replaced index
    int start_index = current_count;
    if (!session->append_mode) {
        if (target_index < current_count) {
            start_index = target_index + 1;
        }
    }
    for (int i = start_index; i < current_count; i++) {
        if (!append_sentence(&merged, &merged_count, &merged_capacity, current_sentences[i])) {
            free_string_array(current_sentences, current_count);
            free_string_array(replacement, replacement_count);
            free_string_array(merged, merged_count);
            send_error(client, "UNKNOWN");
            session_reset(session);
            return;
        }
    }

    char *new_content = join_sentences(merged, merged_count);
    if (!new_content) {
        free_string_array(current_sentences, current_count);
        free_string_array(replacement, replacement_count);
        free_string_array(merged, merged_count);
        send_error(client, "UNKNOWN");
        session_reset(session);
        return;
    }

    if (session->original_content) {
        save_snapshot(session->filename, session->original_content);
    }

    if (save_file_atomic(session->filename, new_content) != 0) {
        free(new_content);
        free_string_array(current_sentences, current_count);
        free_string_array(replacement, replacement_count);
        free_string_array(merged, merged_count);
        send_error(client, "UNKNOWN");
        session_reset(session);
        return;
    }

    free(new_content);
    free_string_array(current_sentences, current_count);
    free_string_array(replacement, replacement_count);
    free_string_array(merged, merged_count);

    send_ok_message(client, "WRITE DONE");
    session_reset(session);
}

static void handle_undo(int client, const char *filename) {
    if (file_has_active_lock(filename)) {
        send_error(client, "LOCKED");
        return;
    }

    char path[1024];
    build_snapshot_path(path, filename);
    FILE *f = fopen(path, "r");
    if (!f) {
        send_error(client, "NO_SNAPSHOT");
        return;
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        send_error(client, "UNKNOWN");
        return;
    }
    long size = ftell(f);
    if (size < 0) {
        fclose(f);
        send_error(client, "UNKNOWN");
        return;
    }
    rewind(f);

    char *content = malloc((size_t)size + 1);
    if (!content) {
        fclose(f);
        send_error(client, "UNKNOWN");
        return;
    }
    size_t read = fread(content, 1, (size_t)size, f);
    fclose(f);
    content[read] = '\0';

    if (save_file_atomic(filename, content) != 0) {
        free(content);
        send_error(client, "UNKNOWN");
        return;
    }

    free(content);
    send_ok_message(client, NULL);
}

static void handle_stream(int client, const char *filename) {
    char *content = load_file(filename);
    if (!content) {
        send_error(client, "FILE_NOT_FOUND");
        return;
    }

    const char *p = content;
    while (*p) {
        while (*p && isspace((unsigned char)*p)) {
            p++;
        }
        if (!*p) break;
        const char *start = p;
        while (*p && !isspace((unsigned char)*p)) {
            p++;
        }
        size_t len = (size_t)(p - start);
        if (len > 0) {
            send_plain_line(client, start, len);
            usleep(100000);
        }
    }

    send_plain_line(client, "STOP", 4);
    free(content);
}

static void handle_stat(int client, const char *filename) {
    char *content = load_file(filename);
    if (!content) {
        send_error(client, "FILE_NOT_FOUND");
        return;
    }

    // Count words and characters (excluding whitespace for chars)
    int word_count = 0;
    int char_count = 0;
    const char *p = content;
    int in_word = 0;

    while (*p) {
        if (isspace((unsigned char)*p)) {
            if (in_word) {
                word_count++;
                in_word = 0;
            }
        } else {
            char_count++;
            in_word = 1;
        }
        p++;
    }
    if (in_word) {
        word_count++;
    }

    size_t byte_count = strlen(content);
    free(content);

    char response[256];
    snprintf(response, sizeof(response),
             "{\"status\":\"OK\",\"words\":%d,\"chars\":%d,\"bytes\":%zu}",
             word_count, char_count, byte_count);
    send_json(client, response);
}

static void parse_and_handle(int client, char *buf, WriteSession *session) {
    char cmd[32];
    if (!json_get_string(buf, "cmd", cmd, sizeof(cmd))) {
        g_log_ctx.cmd[0] = '\0';
        g_log_ctx.username[0] = '\0';
        log_event("REQUEST", g_log_ctx.ip, g_log_ctx.port, g_log_ctx.username, "UNKNOWN", buf);
        send_error(client, "UNKNOWN_CMD");
        return;
    }

    char username[MAX_USERNAME] = {0};
    json_get_string(buf, "username", username, sizeof(username));
    if (username[0] != '\0') {
        strncpy(g_log_ctx.username, username, sizeof(g_log_ctx.username) - 1);
        g_log_ctx.username[sizeof(g_log_ctx.username) - 1] = '\0';
    } else if (session && session->username[0] != '\0') {
        strncpy(g_log_ctx.username, session->username, sizeof(g_log_ctx.username) - 1);
        g_log_ctx.username[sizeof(g_log_ctx.username) - 1] = '\0';
    } else {
        g_log_ctx.username[0] = '\0';
    }

    strncpy(g_log_ctx.cmd, cmd, sizeof(g_log_ctx.cmd) - 1);
    g_log_ctx.cmd[sizeof(g_log_ctx.cmd) - 1] = '\0';
    log_event("REQUEST", g_log_ctx.ip, g_log_ctx.port, g_log_ctx.username, g_log_ctx.cmd, buf);

    if (strcmp(cmd, "READ") == 0) {
        char filename[MAX_FILENAME];
        if (!json_get_string(buf, "filename", filename, sizeof(filename))) {
            send_error(client, "BAD_REQUEST");
            return;
        }
        handle_read(client, filename);
        return;
    }

    if (strcmp(cmd, "CREATE") == 0) {
        char filename[MAX_FILENAME];
        if (!json_get_string(buf, "filename", filename, sizeof(filename))) {
            send_error(client, "BAD_REQUEST");
            return;
        }
        char content[MAX_MSG];
        if (!json_get_string(buf, "content", content, sizeof(content))) {
            content[0] = '\0';
        }
        handle_create_file(client, filename, content);
        return;
    }

    if (strcmp(cmd, "WRITE") == 0) {
        char filename[MAX_FILENAME];
        if (!json_get_string(buf, "filename", filename, sizeof(filename))) {
            send_error(client, "BAD_REQUEST");
            return;
        }
        int sentence_index = 0;
        if (!json_get_int(buf, "sentence_index", &sentence_index)) {
            send_error(client, "BAD_REQUEST");
            return;
        }
        handle_write_begin(client, filename, sentence_index, session, g_log_ctx.username);
        return;
    }

    if (strcmp(cmd, "UPDATE") == 0) {
        int word_index = 0;
        if (!json_get_int(buf, "word_index", &word_index)) {
            send_error(client, "BAD_REQUEST");
            return;
        }
        char content[MAX_MSG];
        if (!json_get_string(buf, "content", content, sizeof(content))) {
            send_error(client, "BAD_REQUEST");
            return;
        }
        char mode[16] = {0};
        int replace_word = 0;
        if (json_get_string(buf, "mode", mode, sizeof(mode))) {
            if (strcmp(mode, "replace") == 0) {
                replace_word = 1;
            }
        }
        handle_update(client, word_index, content, session, replace_word);
        return;
    }

    if (strcmp(cmd, "ETIRW") == 0) {
        handle_commit(client, session);
        return;
    }

    if (strcmp(cmd, "UNDO") == 0) {
        char filename[MAX_FILENAME];
        if (!json_get_string(buf, "filename", filename, sizeof(filename))) {
            send_error(client, "BAD_REQUEST");
            return;
        }
        handle_undo(client, filename);
        return;
    }

    if (strcmp(cmd, "STREAM") == 0) {
        char filename[MAX_FILENAME];
        if (!json_get_string(buf, "filename", filename, sizeof(filename))) {
            send_error(client, "BAD_REQUEST");
            return;
        }
        handle_stream(client, filename);
        return;
    }

    if (strcmp(cmd, "STAT") == 0) {
        char filename[MAX_FILENAME];
        if (!json_get_string(buf, "filename", filename, sizeof(filename))) {
            send_error(client, "BAD_REQUEST");
            return;
        }
        handle_stat(client, filename);
        return;
    }

    if (strcmp(cmd, "DELETE") == 0) {
        char filename[MAX_FILENAME];
        if (!json_get_string(buf, "filename", filename, sizeof(filename))) {
            send_error(client, "BAD_REQUEST");
            return;
        }
        char filepath[1024];
        snprintf(filepath, sizeof(filepath), "%s/%s", DATA_DIR, filename);
        if (remove(filepath) == 0) {
            // Also remove snapshot if it exists
            char snappath[1024];
            snprintf(snappath, sizeof(snappath), "%s/%s.bak", SNAP_DIR, filename);
            remove(snappath);  // Ignore errors if snapshot doesn't exist
            send_ok_message(client, NULL);
        } else {
            send_error(client, "FILE_NOT_FOUND");
        }
        return;
    }

    send_error(client, "UNKNOWN_CMD");
}


void handle_client(int client_sock) {
    char buffer[MAX_MSG];
    ssize_t bytes_read;

    // Buffer to hold leftover data from previous reads
    char workbuf[MAX_MSG];
    size_t worklen = 0;
    workbuf[0] = '\0';

    WriteSession session;
    memset(&session, 0, sizeof(session));
    session.lock_slot = -1;
    session.owner_fd = client_sock;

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
                log_event("INFO", g_log_ctx.ip, g_log_ctx.port, g_log_ctx.username, g_log_ctx.cmd, line_start);
                parse_and_handle(client_sock, line_start, &session);
            }

            // Move to next part of buffer (after processed line)
            line_start = nl + 1;
        }

        // Move leftover partial data to start of buffer
        size_t remaining = strlen(line_start);
        memmove(workbuf, line_start, remaining + 1);
        worklen = remaining;
    }

    session_reset(&session);
    release_sentence_locks_for_owner(client_sock);
}


static void *client_thread(void *arg) {
    ClientThreadArg *ctx = (ClientThreadArg *)arg;
    if (!ctx) return NULL;

    int client_sock = ctx->socket_fd;
    struct sockaddr_in addr = ctx->addr;
    free(ctx);

    if (!inet_ntop(AF_INET, &addr.sin_addr, g_log_ctx.ip, sizeof(g_log_ctx.ip))) {
        strncpy(g_log_ctx.ip, "unknown", sizeof(g_log_ctx.ip) - 1);
        g_log_ctx.ip[sizeof(g_log_ctx.ip) - 1] = '\0';
    }
    g_log_ctx.port = ntohs(addr.sin_port);
    g_log_ctx.username[0] = '\0';
    g_log_ctx.cmd[0] = '\0';

    log_event("INFO", g_log_ctx.ip, g_log_ctx.port, g_log_ctx.username, "CONNECT", "Client connected");

    handle_client(client_sock);
    close(client_sock);

    log_event("INFO", g_log_ctx.ip, g_log_ctx.port, g_log_ctx.username, "DISCONNECT", "Client disconnected");
    return NULL;
}


int main(int argc, char *argv[]) {
    // Parse command line arguments
    // Usage: ./ss [port] [nm_ip] [advertise_ip]
    if (argc > 1) {
        int port = atoi(argv[1]);
        if (port > 0 && port < 65536) {
            CLIENT_PORT = port;
        } else {
            fprintf(stderr, "Invalid port number. Using default port %d\n", CLIENT_PORT);
        }
    }
    
    if (argc > 2) {
        strncpy(NM_IP, argv[2], INET_ADDRSTRLEN - 1);
        NM_IP[INET_ADDRSTRLEN - 1] = '\0';
        printf("[SS] Connecting to Name Server at %s:%d\n", NM_IP, NM_PORT);
    } else {
        printf("[SS] Usage: %s [port] [nm_ip] [advertise_ip]\n", argv[0]);
        printf("[SS] Using default Name Server IP: %s\n", NM_IP);
    }
    
    if (argc > 3) {
        strncpy(ADVERTISE_IP, argv[3], INET_ADDRSTRLEN - 1);
        ADVERTISE_IP[INET_ADDRSTRLEN - 1] = '\0';
        printf("[SS] Will advertise IP: %s\n", ADVERTISE_IP);
    }

    ensure_directories();
    init_logging();
    log_event("INFO", "0.0.0.0", CLIENT_PORT, "-", "START", "Storage server starting");

    int server_sock, client_sock;
    struct sockaddr_in server_addr, client_addr;
    socklen_t addr_size;

    server_sock = socket(AF_INET, SOCK_STREAM, 0);
    if (server_sock < 0) {
        perror("[SS] Socket creation failed");
        return 1;
    }

    // Set SO_REUSEADDR to allow immediate reuse of the port
    int opt = 1;
    if (setsockopt(server_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        perror("[SS] setsockopt failed");
        close(server_sock);
        return 1;
    }

    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(CLIENT_PORT);
    server_addr.sin_addr.s_addr = INADDR_ANY;

    if (bind(server_sock, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        perror("[SS] Bind failed");
        close(server_sock);
        return 1;
    }
    
    if (listen(server_sock, 5) < 0) {
        perror("[SS] Listen failed");
        close(server_sock);
        return 1;
    }

    printf("[SS] Storage Server ready on port %d\n", CLIENT_PORT);
    
    register_with_nm();

    while(1) {
        addr_size = sizeof(client_addr);
        client_sock = accept(server_sock, (struct sockaddr*)&client_addr, &addr_size);
        if (client_sock < 0) {
            continue;
        }

        ClientThreadArg *arg = (ClientThreadArg *)malloc(sizeof(ClientThreadArg));
        if (!arg) {
            close(client_sock);
            continue;
        }
        arg->socket_fd = client_sock;
        memcpy(&arg->addr, &client_addr, sizeof(client_addr));

        pthread_t tid;
        if (pthread_create(&tid, NULL, client_thread, arg) != 0) {
            free(arg);
            close(client_sock);
            continue;
        }
        pthread_detach(tid);
    }

    return 0;
}
