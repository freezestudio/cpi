#ifndef PI_COMPAT_WIN32_DIRENT_H
#define PI_COMPAT_WIN32_DIRENT_H

#include "pi/base/pi_compat.h"

#define PI_WIN32_DIRENT_NAME_MAX 1024

struct dirent {
    char d_name[PI_WIN32_DIRENT_NAME_MAX];
    unsigned char d_type;
};

typedef struct pi_win32_dir DIR;

#ifdef __cplusplus
extern "C" {
#endif

DIR *opendir(const char *path);
struct dirent *readdir(DIR *dir);
int closedir(DIR *dir);

#ifdef __cplusplus
}
#endif

#endif
