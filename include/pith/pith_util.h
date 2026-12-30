/**
 * @file pith_util.h
 * @brief Utility functions header
 */

#ifndef PITH_UTIL_H
#define PITH_UTIL_H

#include <stddef.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Memory utilities */
void *pith_util_memchr(const void *s, int c, size_t n);
size_t pith_util_memlen(const void *s);
void *pith_util_memmove(void *dest, const void *src, size_t n);
void *pith_util_memset(void *s, int c, size_t n);

/* String utilities */
char *pith_util_strdup(const char *s);
int pith_util_strncmp(const char *s1, const char *s2, size_t n);
char *pith_util_strtok_r(char *s, const char *delim, char **saveptr);
int pith_util_strcasecmp(const char *s1, const char *s2);
int pith_util_strcmp(const char *s1, const char *s2);

/* Platform utilities */
int pith_util_is_dir(const char *path);
int pith_util_is_file(const char *path);

#ifdef __cplusplus
}
#endif

#endif /* PITH_UTIL_H */
