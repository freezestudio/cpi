#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

/**
 * @file pith.c
 * @brief Pith-C core implementation
 */

#include "pith/pith.h"
#include "pith/pith_error.h"
#include "pith/pith_util.h"
#include "pith/pith_platform.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <unistd.h>

/* ============================================================================
 * Version
 * ============================================================================ */

const char *pith_version_string(void) {
    static char version[32];
    snprintf(version, sizeof(version), "%d.%d.%d",
             PITH_VERSION_MAJOR, PITH_VERSION_MINOR, PITH_VERSION_PATCH);
    return version;
}

void pith_version(int *major, int *minor, int *patch) {
    if (major) *major = PITH_VERSION_MAJOR;
    if (minor) *minor = PITH_VERSION_MINOR;
    if (patch) *patch = PITH_VERSION_PATCH;
}

/* ============================================================================
 * Error Handling
 * ============================================================================ */

const char *pith_error_message(pith_error_code_t code) {
    switch (code) {
        case PITH_OK: return "Success";
        case PITH_ERR_INVALID_ARGS: return "Invalid arguments";
        case PITH_ERR_NO_MEMORY: return "Out of memory";
        case PITH_ERR_FILE_NOT_FOUND: return "File not found";
        case PITH_ERR_FILE_NOT_READABLE: return "File not readable";
        case PITH_ERR_FILE_NOT_WRITABLE: return "File not writable";
        case PITH_ERR_FILE_EXISTS: return "File exists";
        case PITH_ERR_INVALID_SESSION: return "Invalid session";
        case PITH_ERR_SESSION_NOT_FOUND: return "Session not found";
        case PITH_ERR_AGENT_NOT_FOUND: return "Agent not found";
        case PITH_ERR_TOOL_NOT_FOUND: return "Tool not found";
        case PITH_ERR_TOOL_PERMISSION_DENIED: return "Tool permission denied";
        case PITH_ERR_TOOL_TIMEOUT: return "Tool timeout";
        case PITH_ERR_NETWORK_ERROR: return "Network error";
        case PITH_ERR_HTTP_ERROR: return "HTTP error";
        case PITH_ERR_TLS_ERROR: return "TLS error";
        case PITH_ERR_MALFORMED_RESPONSE: return "Malformed response";
        case PITH_ERR_JSON_PARSE_ERROR: return "JSON parse error";
        case PITH_ERR_CONFIG_ERROR: return "Configuration error";
        case PITH_ERR_PLUGIN_ERROR: return "Plugin error";
        case PITH_ERR_MCP_ERROR: return "MCP error";
        case PITH_ERR_INTERNAL_ERROR: return "Internal error";
        default: return "Unknown error";
    }
}

pith_error_t *pith_error_create(pith_error_code_t code) {
    pith_error_t *error = NULL;
    
    error = (pith_error_t *)malloc(sizeof(pith_error_t));
    if (error == NULL) {
        return NULL;
    }
    
    error->code = code;
    error->message = pith_util_strdup(pith_error_message(code));
    error->file = __FILE__;
    error->line = __LINE__;
    
    return error;
}

void pith_error_free(pith_error_t *error) {
    if (error != NULL) {
        free((void *)error->message);
        free(error);
    }
}

/* ============================================================================
 * String Utilities
 * ============================================================================ */

size_t pith_utf8_width(const char *str, size_t len) {
    if (str == NULL || len == 0) {
        return 0;
    }
    
    size_t width = 0;
    const char *p = str;
    
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)p[i];
        
        if (c <= 0x7F) {
            width += 1;
        } else if ((c & 0xE0) == 0xC0) {
            width += 2;
        } else if ((c & 0xF0) == 0xE0) {
            width += 3;
        } else if ((c & 0xF8) == 0xF0) {
            width += 4;
        } else {
            width += 1;
        }
    }
    
    return width;
}

size_t pith_token_count(const char *str, size_t len) {
    if (str == NULL || len == 0) {
        return 0;
    }
    
    size_t count = 1;
    size_t i = 0;
    
    while (i < len) {
        unsigned char c = (unsigned char)str[i];
        
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            if (i > 0) {
                count++;
            }
        } else if (c >= 'a' && c <= 'z') {
            count++;
        } else if (c >= 'A' && c <= 'Z') {
            count++;
        } else if (c >= '0' && c <= '9') {
            count++;
        } else if (c == '.' || c == ',' || c == '(' || c == ')' ||
                   c == '[' || c == ']' || c == '{' || c == '}') {
            count++;
        }
        
        i++;
    }
    
    return count;
}

size_t pith_json_escape(const char *input, char *output, size_t output_size) {
    if (input == NULL || output == NULL || output_size == 0) {
        return 0;
    }
    
    size_t j = 0;
    
    for (size_t i = 0; i < strlen(input) && j < output_size - 1; i++) {
        char c = input[i];
        
        switch (c) {
            case '"':
                if (j < output_size - 2) {
                    output[j++] = '\\';
                    output[j++] = '"';
                }
                break;
            case '\\':
                if (j < output_size - 2) {
                    output[j++] = '\\';
                    output[j++] = '\\';
                }
                break;
            case '\b':
                if (j < output_size - 2) {
                    output[j++] = '\\';
                    output[j++] = 'b';
                }
                break;
            case '\f':
                if (j < output_size - 2) {
                    output[j++] = '\\';
                    output[j++] = 'f';
                }
                break;
            case '\n':
                if (j < output_size - 2) {
                    output[j++] = '\\';
                    output[j++] = 'n';
                }
                break;
            case '\r':
                if (j < output_size - 2) {
                    output[j++] = '\\';
                    output[j++] = 'r';
                }
                break;
            case '\t':
                if (j < output_size - 2) {
                    output[j++] = '\\';
                    output[j++] = 't';
                }
                break;
            default:
                if (c >= 0x20 && c < 0x7F) {
                    output[j++] = c;
                } else {
                    /* Unicode escape */
                    if (j + 7 <= output_size) {
                        snprintf(output + j, 7, "\\u%04x", (unsigned int)c);
                        j += 6;
                    }
                }
                break;
        }
    }
    
    output[j] = '\0';
    return j;
}

size_t pith_json_unescape(const char *input, char *output, size_t output_size) {
    if (input == NULL || output == NULL || output_size == 0) {
        return 0;
    }
    
    size_t j = 0;
    const char *p = input;
    
    while (*p && j < output_size - 1) {
        if (*p == '\\' && *(p + 1)) {
            p++;
            switch (*p) {
                case '"':
                    output[j++] = '"';
                    break;
                case '\\':
                    output[j++] = '\\';
                    break;
                case '/':
                    output[j++] = '/';
                    break;
                case 'b':
                    output[j++] = '\b';
                    break;
                case 'f':
                    output[j++] = '\f';
                    break;
                case 'n':
                    output[j++] = '\n';
                    break;
                case 'r':
                    output[j++] = '\r';
                    break;
                case 't':
                    output[j++] = '\t';
                    break;
                case 'u':
                    /* Unicode escape - simplified handling */
                    if (*(p + 1) && *(p + 2) && *(p + 3) && *(p + 4)) {
                        int codepoint = 0;
                        for (int k = 0; k < 4; k++) {
                            codepoint <<= 4;
                            codepoint |= (*++p - '0');
                        }
                        output[j++] = (char)codepoint;
                    } else {
                        output[j++] = 'u';
                    }
                    break;
                default:
                    output[j++] = *p;
                    break;
            }
        } else {
            output[j++] = *p;
        }
        p++;
    }
    
    output[j] = '\0';
    return j;
}

/* ============================================================================
 * Logging
 * ============================================================================ */

static pith_log_level_t s_log_level = PITH_LOG_INFO;

void pith_log_set_level(pith_log_level_t level) {
    s_log_level = level;
}

pith_log_level_t pith_log_get_level(void) {
    return s_log_level;
}

void pith_log(pith_log_level_t level, const char *format, ...) {
    if (level < s_log_level) {
        return;
    }
    
    const char *level_str;
    switch (level) {
        case PITH_LOG_DEBUG: level_str = "DEBUG"; break;
        case PITH_LOG_INFO:  level_str = "INFO";  break;
        case PITH_LOG_WARNING: level_str = "WARN"; break;
        case PITH_LOG_ERROR: level_str = "ERROR"; break;
        case PITH_LOG_FATAL: level_str = "FATAL"; break;
        default: level_str = "UNKNOWN";
    }
    
    printf("%s: ", level_str);
    va_list args;
    va_start(args, format);
    vfprintf(stdout, format, args);
    va_end(args);
    printf("\n");
}

void pith_log_with_context(pith_log_level_t level,
                           const char *context,
                           const char *format, ...) {
    if (level < s_log_level) {
        return;
    }
    
    char buffer[1024];
    snprintf(buffer, sizeof(buffer), "[%s] %s: ",
             pith_log_get_level() >= level ? "LOG" : "SUPPRESSED", context);
    
    printf("%s", buffer);
    va_list args;
    va_start(args, format);
    vfprintf(stdout, format, args);
    va_end(args);
    printf("\n");
}

/* ============================================================================
 * Utility Functions
 * ============================================================================ */

uint64_t pith_get_timestamp_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)(ts.tv_nsec / 1000000);
}

void pith_sleep_ms(uint64_t ms) {
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000);
    ts.tv_nsec = (long)((ms % 1000) * 1000000);
    nanosleep(&ts, NULL);
}

size_t pith_format_bytes(uint64_t bytes, char *buffer, size_t buffer_size) {
    if (buffer == NULL || buffer_size == 0) {
        return 0;
    }
    
    if (bytes < 1024) {
        snprintf(buffer, buffer_size, "%lu B", (unsigned long)bytes);
    } else if (bytes < 1024 * 1024) {
        snprintf(buffer, buffer_size, "%.2f KB", (double)bytes / 1024.0);
    } else if (bytes < 1024 * 1024 * 1024) {
        snprintf(buffer, buffer_size, "%.2f MB", (double)bytes / (1024.0 * 1024.0));
    } else {
        snprintf(buffer, buffer_size, "%.2f GB", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    }
    
    return strlen(buffer);
}

int pith_get_home_dir(char *buffer, size_t buffer_size) {
    if (buffer == NULL || buffer_size == 0) {
        return PITH_ERR_INVALID_ARGS;
    }
    
#ifdef _WIN32
    char *home = getenv("USERPROFILE");
    if (home == NULL) {
        return PITH_ERR_INTERNAL_ERROR;
    }
    strncpy(buffer, home, buffer_size - 1);
    buffer[buffer_size - 1] = '\0';
#else
    char *home = getenv("HOME");
    if (home == NULL) {
        return PITH_ERR_INTERNAL_ERROR;
    }
    strncpy(buffer, home, buffer_size - 1);
    buffer[buffer_size - 1] = '\0';
#endif
    
    return PITH_OK;
}

int pith_get_data_dir(char *buffer, size_t buffer_size) {
    if (buffer == NULL || buffer_size == 0) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    char home[4096];
    int ret = pith_get_home_dir(home, sizeof(home));
    if (ret != PITH_OK) {
        return ret;
    }
    
#ifdef _WIN32
    snprintf(buffer, buffer_size, "%s\\.pith", home);
#else
    snprintf(buffer, buffer_size, "%s/.pith", home);
#endif
    
    return PITH_OK;
}

int pith_get_cwd(char *buffer, size_t buffer_size) {
    if (buffer == NULL || buffer_size == 0) {
        return PITH_ERR_INVALID_ARGS;
    }
    
#ifdef _WIN32
    if (_getcwd(buffer, (unsigned int)buffer_size) == NULL) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#else
    if (getcwd(buffer, buffer_size) == NULL) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#endif
    
    return PITH_OK;
}

bool pith_path_is_absolute(const char *path) {
    if (path == NULL) {
        return false;
    }
    
#ifdef _WIN32
    if (path[0] == '\\' || path[0] == '/') {
        return true;
    }
    /* Check for drive letter before rejecting other relative paths. */
    if (strlen(path) >= 2 && path[1] == ':' &&
        ((path[0] >= 'A' && path[0] <= 'Z') ||
         (path[0] >= 'a' && path[0] <= 'z'))) {
        return true;
    }
    return false;
#else
    return path[0] == '/';
#endif
}

int pith_path_make_absolute(const char *path, char *output, size_t output_size) {
    if (path == NULL || output == NULL || output_size == 0) {
        return PITH_ERR_INVALID_ARGS;
    }
    size_t path_len = strlen(path);
    if (path_len >= output_size) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    char cwd[4096];
    int ret = pith_get_cwd(cwd, sizeof(cwd));
    if (ret != PITH_OK) {
        return ret;
    }
    
    if (pith_path_is_absolute(path)) {
        memcpy(output, path, path_len + 1U);
    } else {
        int written = snprintf(output, output_size, "%s/%s", cwd, path);
        if (written < 0 || (size_t)written >= output_size) {
            return PITH_ERR_INVALID_ARGS;
        }
    }
    
    return PITH_OK;
}

int pith_file_read(const char *path, char *contents, size_t contents_size,
                   size_t *out_size) {
    if (path == NULL || contents == NULL || contents_size == 0) {
        return PITH_ERR_INVALID_ARGS;
    }
    
#ifdef _WIN32
    FILE *fp = _wfopen(path, L"rb");
#else
    FILE *fp = fopen(path, "rb");
#endif
    
    if (fp == NULL) {
        return PITH_ERR_FILE_NOT_FOUND;
    }
    
    size_t bytes_read = fread(contents, 1, contents_size - 1, fp);
    contents[bytes_read] = '\0';
    
    if (out_size != NULL) {
        *out_size = bytes_read;
    }
    
    fclose(fp);
    return PITH_OK;
}

int pith_file_write(const char *path, const char *contents) {
    if (path == NULL || contents == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) {
        return PITH_ERR_FILE_NOT_WRITABLE;
    }
    
    size_t bytes_written = fwrite(contents, 1, strlen(contents), fp);
    fclose(fp);
    
    if (bytes_written != strlen(contents)) {
        return PITH_ERR_INTERNAL_ERROR;
    }
    
    return PITH_OK;
}

bool pith_file_exists(const char *path) {
    if (path == NULL) {
        return false;
    }
    
#ifdef _WIN32
    return _access(path, 0) == 0;
#else
    return access(path, F_OK) == 0;
#endif
}

bool pith_file_readable(const char *path) {
    if (path == NULL) {
        return false;
    }
    
#ifdef _WIN32
    return _access(path, 4) == 0;
#else
    return access(path, R_OK) == 0;
#endif
}

bool pith_file_writable(const char *path) {
    if (path == NULL) {
        return false;
    }
    
#ifdef _WIN32
    return _access(path, 2) == 0;
#else
    return access(path, W_OK) == 0;
#endif
}

bool pith_dir_exists(const char *path) {
    if (path == NULL) {
        return false;
    }
    
#ifdef _WIN32
    struct _stat st;
    return _stat(path, &st) == 0 && _S_ISDIR(st.st_mode);
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

int pith_dir_create(const char *path) {
    if (path == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
#ifdef _WIN32
    if (CreateDirectoryA(path, NULL) == 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#else
    if (mkdir(path, 0755) != 0) {
        if (errno != EEXIST) {
            return PITH_ERR_INTERNAL_ERROR;
        }
    }
#endif
    
    return PITH_OK;
}

int pith_file_remove(const char *path) {
    if (path == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
#ifdef _WIN32
    if (RemoveFileA(path) == 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#else
    if (remove(path) != 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#endif
    
    return PITH_OK;
}

int pith_dir_remove(const char *path) {
    if (path == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
#ifdef _WIN32
    if (_rmdir(path) != 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#else
    if (rmdir(path) != 0) {
        return PITH_ERR_INTERNAL_ERROR;
    }
#endif
    
    return PITH_OK;
}

int pith_dir_list(const char *path, char *entries, size_t entries_size,
                  size_t *count) {
    if (path == NULL || entries == NULL) {
        return PITH_ERR_INVALID_ARGS;
    }
    
    if (!pith_dir_exists(path)) {
        return PITH_ERR_FILE_NOT_FOUND;
    }
    
    DIR *dir = opendir(path);
    if (dir == NULL) {
        return PITH_ERR_FILE_NOT_FOUND;
    }
    
    size_t entry_count = 0;
    struct dirent *dirent = NULL;
    size_t slot_size = 4096;
    size_t max_entries = entries_size / slot_size;
    
    while (entry_count < max_entries &&
           (dirent = readdir(dir)) != NULL) {
        char *slot = entries + (entry_count * slot_size);
        strncpy(slot, dirent->d_name, slot_size - 1);
        slot[slot_size - 1] = '\0';
        entry_count++;
    }
    
    closedir(dir);
    
    if (count != NULL) {
        *count = entry_count;
    }
    
    return PITH_OK;
}

/* ============================================================================
 * Initialization
 * ============================================================================ */

static bool g_initialized = false;

int pith_init(void) {
    if (g_initialized) {
        return PITH_OK;
    }
    
    /* Initialize logging */
    pith_log_set_level(PITH_LOG_INFO);
    
    g_initialized = true;
    return PITH_OK;
}

int pith_shutdown(void) {
    if (!g_initialized) {
        return PITH_OK;
    }
    
    g_initialized = false;
    return PITH_OK;
}

bool pith_is_initialized(void) {
    return g_initialized;
}
