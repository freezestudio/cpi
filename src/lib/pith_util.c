/**
 * @file pith_util.c
 * @brief Portable utility functions implementation
 */

#include "pith/pith_util.h"

#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <sys/stat.h>

void *pith_util_memchr(const void *s, int c, size_t n) {
    const unsigned char *p = (const unsigned char *)s;
    unsigned char target = (unsigned char)c;

    while (n-- > 0) {
        if (*p == target) {
            return (void *)p;
        }
        p++;
    }
    return NULL;
}

size_t pith_util_memlen(const void *s) {
    const char *p = (const char *)s;
    size_t len = 0;
    while (p[len] != '\0') {
        len++;
    }
    return len;
}

void *pith_util_memmove(void *dest, const void *src, size_t n) {
    unsigned char *d = (unsigned char *)dest;
    const unsigned char *s = (const unsigned char *)src;

    if (d == s || n == 0) {
        return dest;
    }

    if (d < s) {
        for (size_t i = 0; i < n; i++) {
            d[i] = s[i];
        }
    } else {
        for (size_t i = n; i > 0; i--) {
            d[i - 1] = s[i - 1];
        }
    }
    return dest;
}

void *pith_util_memset(void *s, int c, size_t n) {
    unsigned char *p = (unsigned char *)s;
    unsigned char value = (unsigned char)c;

    while (n-- > 0) {
        *p++ = value;
    }
    return s;
}

char *pith_util_strdup(const char *s) {
    if (s == NULL) {
        return NULL;
    }

    size_t len = pith_util_memlen(s) + 1;
    char *result = (char *)malloc(len);
    if (result != NULL) {
        memcpy(result, s, len);
    }
    return result;
}

int pith_util_strncmp(const char *s1, const char *s2, size_t n) {
    if (n == 0) {
        return 0;
    }

    while (n > 0 && *s1 != '\0' && *s1 == *s2) {
        s1++;
        s2++;
        n--;
    }

    if (n == 0) {
        return 0;
    }

    return (int)(unsigned char)*s1 - (int)(unsigned char)*s2;
}

char *pith_util_strtok_r(char *s, const char *delim, char **saveptr) {
    char *start;
    char *end;

    if (s == NULL) {
        if (saveptr == NULL || *saveptr == NULL) {
            return NULL;
        }
        s = *saveptr;
    }

    /* Skip leading delimiters */
    start = s;
    while (*start != '\0' && strchr(delim, *start) != NULL) {
        start++;
    }

    if (*start == '\0') {
        if (saveptr != NULL) {
            *saveptr = start;
        }
        return NULL;
    }

    /* Find end of token */
    end = start;
    while (*end != '\0' && strchr(delim, *end) == NULL) {
        end++;
    }

    if (*end != '\0') {
        *end = '\0';
        if (saveptr != NULL) {
            *saveptr = end + 1;
        }
    } else {
        if (saveptr != NULL) {
            *saveptr = end;
        }
    }

    return start;
}

int pith_util_strcasecmp(const char *s1, const char *s2) {
    while (*s1 != '\0' && *s2 != '\0') {
        int c1 = tolower((unsigned char)*s1);
        int c2 = tolower((unsigned char)*s2);
        if (c1 != c2) {
            return c1 - c2;
        }
        s1++;
        s2++;
    }
    return tolower((unsigned char)*s1) - tolower((unsigned char)*s2);
}

int pith_util_strcmp(const char *s1, const char *s2) {
    if (s1 == NULL || s2 == NULL) {
        return -1;
    }
    return strncmp(s1, s2, pith_util_memlen(s2) + 1);
}

int pith_util_is_dir(const char *path) {
    struct stat st;
    if (path == NULL || stat(path, &st) != 0) {
        return 0;
    }
    return S_ISDIR(st.st_mode);
}

int pith_util_is_file(const char *path) {
    struct stat st;
    if (path == NULL || stat(path, &st) != 0) {
        return 0;
    }
    return S_ISREG(st.st_mode);
}
