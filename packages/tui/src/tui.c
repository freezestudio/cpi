#if !defined(_WIN32)
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "pi/tui/pi_tui.h"
#include "pi/base/pi_util.h"

#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

const char *pi_key_name(pi_key_type_t type) {
    switch (type) {
        case PI_KEY_ENTER: return "enter";
        case PI_KEY_BACKSPACE: return "backspace";
        case PI_KEY_DELETE: return "delete";
        case PI_KEY_TAB: return "tab";
        case PI_KEY_ESCAPE: return "escape";
        case PI_KEY_UP: return "up";
        case PI_KEY_DOWN: return "down";
        case PI_KEY_LEFT: return "left";
        case PI_KEY_RIGHT: return "right";
        case PI_KEY_HOME: return "home";
        case PI_KEY_END: return "end";
        case PI_KEY_PAGE_UP: return "pageUp";
        case PI_KEY_PAGE_DOWN: return "pageDown";
        case PI_KEY_SHIFT_ENTER: return "shift+enter";
        case PI_KEY_ALT_ENTER: return "alt+enter";
        case PI_KEY_CTRL_A: return "ctrl+a";
        case PI_KEY_CTRL_C: return "ctrl+c";
        case PI_KEY_CTRL_D: return "ctrl+d";
        case PI_KEY_CTRL_E: return "ctrl+e";
        case PI_KEY_CTRL_F: return "ctrl+f";
        case PI_KEY_CTRL_G: return "ctrl+g";
        case PI_KEY_CTRL_J: return "ctrl+j";
        case PI_KEY_CTRL_K: return "ctrl+k";
        case PI_KEY_CTRL_L: return "ctrl+l";
        case PI_KEY_CTRL_N: return "ctrl+n";
        case PI_KEY_CTRL_O: return "ctrl+o";
        case PI_KEY_CTRL_P: return "ctrl+p";
        case PI_KEY_CTRL_Q: return "ctrl+q";
        case PI_KEY_CTRL_R: return "ctrl+r";
        case PI_KEY_CTRL_S: return "ctrl+s";
        case PI_KEY_CTRL_T: return "ctrl+t";
        case PI_KEY_CTRL_U: return "ctrl+u";
        case PI_KEY_CTRL_V: return "ctrl+v";
        case PI_KEY_CTRL_W: return "ctrl+w";
        case PI_KEY_CTRL_X: return "ctrl+x";
        case PI_KEY_CTRL_Y: return "ctrl+y";
        case PI_KEY_CTRL_Z: return "ctrl+z";
        default: return type == PI_KEY_CHAR ? "char" : "unknown";
    }
}

static pi_key_type_t ctrl_letter_type(int code) {
    switch (tolower(code)) {
        case 'a': return PI_KEY_CTRL_A;
        case 'c': return PI_KEY_CTRL_C;
        case 'd': return PI_KEY_CTRL_D;
        case 'e': return PI_KEY_CTRL_E;
        case 'f': return PI_KEY_CTRL_F;
        case 'g': return PI_KEY_CTRL_G;
        case 'j': return PI_KEY_CTRL_J;
        case 'k': return PI_KEY_CTRL_K;
        case 'l': return PI_KEY_CTRL_L;
        case 'n': return PI_KEY_CTRL_N;
        case 'o': return PI_KEY_CTRL_O;
        case 'p': return PI_KEY_CTRL_P;
        case 'q': return PI_KEY_CTRL_Q;
        case 'r': return PI_KEY_CTRL_R;
        case 's': return PI_KEY_CTRL_S;
        case 't': return PI_KEY_CTRL_T;
        case 'u': return PI_KEY_CTRL_U;
        case 'v': return PI_KEY_CTRL_V;
        case 'w': return PI_KEY_CTRL_W;
        case 'x': return PI_KEY_CTRL_X;
        case 'y': return PI_KEY_CTRL_Y;
        case 'z': return PI_KEY_CTRL_Z;
        default: return PI_KEY_UNKNOWN;
    }
}

static void apply_csi_modifiers(pi_key_event_t *event, const char *param) {
    const char *semi = strchr(param, ';');
    if (semi == NULL) return;
    int mod = atoi(semi + 1);
    if (mod <= 1) return;
    int bits = mod - 1;
    event->shift = (bits & 1) != 0;
    event->alt = (bits & 2) != 0;
    event->ctrl = (bits & 4) != 0;
}

size_t pi_key_parse(const char *data, size_t len, pi_key_event_t *events, size_t max_events, size_t *consumed) {
    size_t count = 0;
    size_t i = 0;
    if (consumed != NULL) *consumed = 0;
    while (i < len && count < max_events) {
        pi_key_event_t event;
        memset(&event, 0, sizeof(event));
        unsigned char c = (unsigned char)data[i];
        if (c == 0x1b) {
            if (i + 1 >= len) {
                event.type = PI_KEY_ESCAPE;
                i++;
                events[count++] = event;
                continue;
            }
            unsigned char next = (unsigned char)data[i + 1];
            if (next == '\r' || next == '\n') {
                event.type = PI_KEY_ALT_ENTER;
                i += 2;
                events[count++] = event;
                continue;
            }
            if (next == '[') {
                size_t j = i + 2;
                while (j < len && !(data[j] >= 0x40 && data[j] <= 0x7e)) j++;
                if (j >= len) break;
                char final = data[j];
                size_t param_len = j - (i + 2);
                char param[32];
                size_t copy = param_len < sizeof(param) - 1 ? param_len : sizeof(param) - 1;
                memcpy(param, data + i + 2, copy);
                param[copy] = '\0';
                if (final == 'A') event.type = PI_KEY_UP;
                else if (final == 'B') event.type = PI_KEY_DOWN;
                else if (final == 'C') event.type = PI_KEY_RIGHT;
                else if (final == 'D') event.type = PI_KEY_LEFT;
                else if (final == 'H') event.type = PI_KEY_HOME;
                else if (final == 'F') event.type = PI_KEY_END;
                else if (final == 'Z') { event.type = PI_KEY_TAB; event.shift = true; }
                else if (final == '~') {
                    int code = atoi(param);
                    if (code == 1 || code == 7) event.type = PI_KEY_HOME;
                    else if (code == 4 || code == 8) event.type = PI_KEY_END;
                    else if (code == 3) event.type = PI_KEY_DELETE;
                    else if (code == 5) event.type = PI_KEY_PAGE_UP;
                    else if (code == 6) event.type = PI_KEY_PAGE_DOWN;
                    else if (code == 2) event.type = PI_KEY_INSERT;
                    else if (code == 200) {
                        size_t end = i + 2;
                        while (end + 5 < len) {
                            if (data[end] == 0x1b && data[end + 1] == '[' && data[end + 2] == '2' &&
                                data[end + 3] == '0' && data[end + 4] == '1' && data[end + 5] == '~') break;
                            end++;
                        }
                        if (end + 5 >= len) break;
                        for (size_t p = i + 6; p < end && count < max_events; ++p) {
                            pi_key_event_t ch;
                            memset(&ch, 0, sizeof(ch));
                            ch.type = PI_KEY_CHAR;
                            ch.text[0] = data[p];
                            ch.text_len = 1;
                            events[count++] = ch;
                        }
                        i = end + 6;
                        continue;
                    } else event.type = PI_KEY_UNKNOWN;
                } else if (final == 'u') {
                    int code = atoi(param);
                    if (code == 13) {
                        int mod = 0;
                        const char *semi = strchr(param, ';');
                        if (semi != NULL) mod = atoi(semi + 1);
                        if (mod == 2) event.type = PI_KEY_SHIFT_ENTER;
                        else event.type = PI_KEY_ENTER;
                    } else if (code == 27) event.type = PI_KEY_ESCAPE;
                    else if (code == 127) event.type = PI_KEY_BACKSPACE;
                    else if (code >= 32 && code <= 126) {
                        event.type = PI_KEY_CHAR;
                        event.text[0] = (char)code;
                        event.text_len = 1;
                        const char *semi = strchr(param, ';');
                        if (semi != NULL) {
                            int mod = atoi(semi + 1);
                            if (mod > 1) {
                                int bits = mod - 1;
                                event.shift = (bits & 1) != 0;
                                event.alt = (bits & 2) != 0;
                                event.ctrl = (bits & 4) != 0;
                            }
                        }
                        if (event.ctrl && !event.alt && code < 128) {
                            pi_key_type_t ctrl_type = ctrl_letter_type(code);
                            if (ctrl_type != PI_KEY_UNKNOWN) event.type = ctrl_type;
                        }
                    } else event.type = PI_KEY_UNKNOWN;
                } else event.type = PI_KEY_UNKNOWN;
                if (final == 'A' || final == 'B' || final == 'C' || final == 'D' ||
                    final == 'H' || final == 'F') {
                    apply_csi_modifiers(&event, param);
                }
                i = j + 1;
                events[count++] = event;
                continue;
            }
            if (next == 'O' && i + 2 < len) {
                char final = data[i + 2];
                if (final == 'A') event.type = PI_KEY_UP;
                else if (final == 'B') event.type = PI_KEY_DOWN;
                else if (final == 'C') event.type = PI_KEY_RIGHT;
                else if (final == 'D') event.type = PI_KEY_LEFT;
                else if (final == 'H') event.type = PI_KEY_HOME;
                else if (final == 'F') event.type = PI_KEY_END;
                else event.type = PI_KEY_UNKNOWN;
                i += 3;
                events[count++] = event;
                continue;
            }
            event.type = PI_KEY_CHAR;
            event.alt = true;
            event.text_len = 1;
            event.text[0] = (char)next;
            i += 2;
            events[count++] = event;
            continue;
        }
        if (c == '\r') {
            event.type = PI_KEY_ENTER;
            i++;
            events[count++] = event;
            continue;
        }
        if (c == '\n') {
            event.type = PI_KEY_CTRL_J;
            i++;
            events[count++] = event;
            continue;
        }
        if (c == '\t') {
            event.type = PI_KEY_TAB;
            i++;
            events[count++] = event;
            continue;
        }
        if (c == 127 || c == 8) {
            event.type = PI_KEY_BACKSPACE;
            i++;
            events[count++] = event;
            continue;
        }
        if (c < 32) {
            switch (c) {
                case 1: event.type = PI_KEY_CTRL_A; break;
                case 3: event.type = PI_KEY_CTRL_C; break;
                case 4: event.type = PI_KEY_CTRL_D; break;
                case 5: event.type = PI_KEY_CTRL_E; break;
                case 6: event.type = PI_KEY_CTRL_F; break;
                case 7: event.type = PI_KEY_CTRL_G; break;
                case 10: event.type = PI_KEY_CTRL_J; break;
                case 11: event.type = PI_KEY_CTRL_K; break;
                case 12: event.type = PI_KEY_CTRL_L; break;
                case 14: event.type = PI_KEY_CTRL_N; break;
                case 15: event.type = PI_KEY_CTRL_O; break;
                case 16: event.type = PI_KEY_CTRL_P; break;
                case 17: event.type = PI_KEY_CTRL_Q; break;
                case 18: event.type = PI_KEY_CTRL_R; break;
                case 19: event.type = PI_KEY_CTRL_S; break;
                case 20: event.type = PI_KEY_CTRL_T; break;
                case 21: event.type = PI_KEY_CTRL_U; break;
                case 22: event.type = PI_KEY_CTRL_V; break;
                case 23: event.type = PI_KEY_CTRL_W; break;
                case 24: event.type = PI_KEY_CTRL_X; break;
                case 25: event.type = PI_KEY_CTRL_Y; break;
                case 26: event.type = PI_KEY_CTRL_Z; break;
                default: event.type = PI_KEY_CTRL_A; event.ctrl = true; event.text[0] = (char)c; event.text_len = 1; break;
            }
            event.ctrl = true;
            i++;
            events[count++] = event;
            continue;
        }
        size_t seq = 1;
        if ((c & 0xE0) == 0xC0) seq = 2;
        else if ((c & 0xF0) == 0xE0) seq = 3;
        else if ((c & 0xF8) == 0xF0) seq = 4;
        if (i + seq > len) break;
        event.type = PI_KEY_CHAR;
        memcpy(event.text, data + i, seq);
        event.text[seq] = '\0';
        event.text_len = seq;
        i += seq;
        events[count++] = event;
    }
    if (consumed != NULL) *consumed = i;
    return count;
}

int pi_terminal_open(pi_terminal_t *terminal, bool fullscreen) {
    memset(terminal, 0, sizeof(*terminal));
    terminal->input_fd = STDIN_FILENO;
    terminal->output_fd = STDOUT_FILENO;
    terminal->fullscreen = fullscreen;
    struct termios *saved = pi_malloc(sizeof(*saved));
    if (tcgetattr(terminal->input_fd, saved) == 0) {
        struct termios raw = *saved;
        raw.c_iflag &= (tcflag_t)~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
        raw.c_oflag &= (tcflag_t)~(OPOST);
        raw.c_cflag |= CS8;
        raw.c_lflag &= (tcflag_t)~(ECHO | ICANON | IEXTEN | ISIG);
        raw.c_cc[VMIN] = 0;
        raw.c_cc[VTIME] = 0;
        if (tcsetattr(terminal->input_fd, TCSAFLUSH, &raw) == 0) {
            terminal->raw_enabled = true;
            terminal->saved_termios = saved;
        } else {
            free(saved);
        }
    } else {
        free(saved);
    }
    terminal->active = true;
    if (fullscreen) pi_terminal_write(terminal, "\x1b[?1049h\x1b[?25l\x1b[2J\x1b[H");
    pi_terminal_write(terminal, "\x1b[?2004h");
    pi_terminal_update_size(terminal);
    return 0;
}

void pi_terminal_close(pi_terminal_t *terminal) {
    if (terminal == NULL || !terminal->active) return;
    pi_terminal_write(terminal, "\x1b[?2004l");
    if (terminal->fullscreen) pi_terminal_write(terminal, "\x1b[?25h\x1b[?1049l");
    if (terminal->raw_enabled && terminal->saved_termios != NULL) {
        tcsetattr(terminal->input_fd, TCSAFLUSH, (struct termios *)terminal->saved_termios);
    }
    free(terminal->saved_termios);
    terminal->saved_termios = NULL;
    terminal->active = false;
    terminal->pending_len = 0;
}

void pi_terminal_update_size(pi_terminal_t *terminal) {
    struct winsize ws;
    if (ioctl(terminal->output_fd, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        terminal->width = ws.ws_col;
        terminal->height = ws.ws_row;
    } else {
        terminal->width = 80;
        terminal->height = 24;
    }
}

void pi_terminal_write_n(const pi_terminal_t *terminal, const char *text, size_t len) {
    size_t written = 0;
    while (written < len) {
        ssize_t n = write(terminal->output_fd, text + written, len - written);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        written += (size_t)n;
    }
}

void pi_terminal_write(const pi_terminal_t *terminal, const char *text) {
    if (text != NULL) pi_terminal_write_n(terminal, text, strlen(text));
}

int pi_terminal_read_keys(pi_terminal_t *terminal, int timeout_ms,
                          pi_key_event_t *events, size_t max_events) {
    if (terminal == NULL || max_events == 0) return 0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (terminal->pending_len == 0) {
            struct pollfd pfd;
            pfd.fd = terminal->input_fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            int ready = poll(&pfd, 1, timeout_ms);
            if (ready <= 0) return 0;
            ssize_t n = read(terminal->input_fd, terminal->pending, sizeof(terminal->pending));
            if (n <= 0) return n == 0 ? -1 : 0;
            terminal->pending_len = (size_t)n;
        }
        size_t consumed = 0;
        size_t count = pi_key_parse(terminal->pending, terminal->pending_len, events, max_events, &consumed);
        if (consumed > 0) {
            memmove(terminal->pending, terminal->pending + consumed, terminal->pending_len - consumed);
            terminal->pending_len -= consumed;
        }
        if (count > 0) return (int)count;
        if (consumed == 0 && terminal->pending_len > 0 && attempt == 0 &&
            terminal->pending_len < sizeof(terminal->pending)) {
            struct pollfd pfd;
            pfd.fd = terminal->input_fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            if (poll(&pfd, 1, timeout_ms) <= 0) return 0;
            ssize_t n = read(terminal->input_fd, terminal->pending + terminal->pending_len,
                             sizeof(terminal->pending) - terminal->pending_len);
            if (n <= 0) return 0;
            terminal->pending_len += (size_t)n;
            continue;
        }
        return 0;
    }
    return 0;
}

int pi_screen_init(pi_screen_t *screen, pi_terminal_t *terminal) {
    memset(screen, 0, sizeof(*screen));
    screen->terminal = terminal;
    screen->fullscreen = terminal->fullscreen;
    screen->cursor_visible = true;
    screen->force_redraw = true;
    pi_screen_resize(screen, terminal->width > 0 ? terminal->width : 80,
                     terminal->height > 0 ? terminal->height : 24);
    return 0;
}

void pi_screen_free(pi_screen_t *screen) {
    if (screen == NULL) return;
    for (int i = 0; i < screen->height; ++i) {
        free(screen->lines[i]);
        free(screen->previous[i]);
    }
    free(screen->lines);
    free(screen->previous);
    screen->lines = NULL;
    screen->previous = NULL;
    screen->width = 0;
    screen->height = 0;
}

void pi_screen_resize(pi_screen_t *screen, int width, int height) {
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    for (int i = 0; i < screen->height; ++i) {
        free(screen->lines[i]);
        free(screen->previous[i]);
    }
    free(screen->lines);
    free(screen->previous);
    screen->width = width;
    screen->height = height;
    screen->lines = pi_malloc((size_t)height * sizeof(char *));
    screen->previous = pi_malloc((size_t)height * sizeof(char *));
    for (int i = 0; i < height; ++i) {
        screen->lines[i] = pi_strdup("");
        screen->previous[i] = pi_strdup("");
    }
    screen->force_redraw = true;
}

void pi_screen_clear(pi_screen_t *screen) {
    for (int i = 0; i < screen->height; ++i) {
        free(screen->lines[i]);
        screen->lines[i] = pi_strdup("");
    }
}

void pi_screen_set_line(pi_screen_t *screen, int row, const char *text) {
    if (row < 0 || row >= screen->height) return;
    free(screen->lines[row]);
    screen->lines[row] = pi_strdup(text != NULL ? text : "");
}

void pi_screen_append_history(pi_screen_t *screen, const char *text) {
    if (screen->height <= 0) return;
    free(screen->lines[0]);
    for (int i = 1; i < screen->height; ++i) screen->lines[i - 1] = screen->lines[i];
    char *last = text != NULL ? pi_strdup(text) : pi_strdup("");
    screen->lines[screen->height - 1] = last;
}

void pi_screen_set_cursor(pi_screen_t *screen, int x, int y, bool visible) {
    screen->cursor_x = x;
    screen->cursor_y = y;
    screen->cursor_visible = visible;
}

int pi_screen_flush(pi_screen_t *screen) {
    if (screen->terminal == NULL) return -1;
    pi_buf_t out;
    pi_buf_init(&out);
    if (!screen->fullscreen) {
        for (int i = 0; i < screen->height; ++i) {
            if (strcmp(screen->lines[i], screen->previous[i]) != 0) {
                pi_buf_append(&out, screen->lines[i]);
                pi_buf_append_char(&out, '\n');
                free(screen->previous[i]);
                screen->previous[i] = pi_strdup(screen->lines[i]);
            }
        }
    } else {
        if (screen->force_redraw) {
            pi_buf_append(&out, "\x1b[2J\x1b[H");
            for (int i = 0; i < screen->height; ++i) {
                free(screen->previous[i]);
                screen->previous[i] = pi_strdup("");
            }
            screen->force_redraw = false;
        }
        for (int i = 0; i < screen->height; ++i) {
            if (strcmp(screen->lines[i], screen->previous[i]) != 0) {
                pi_buf_appendf(&out, "\x1b[%d;1H\x1b[2K%s", i + 1, screen->lines[i]);
                free(screen->previous[i]);
                screen->previous[i] = pi_strdup(screen->lines[i]);
            }
        }
        if (screen->cursor_visible) {
            pi_buf_appendf(&out, "\x1b[%d;%dH\x1b[?25h", screen->cursor_y + 1, screen->cursor_x + 1);
        } else {
            pi_buf_append(&out, "\x1b[?25l");
        }
    }
    if (out.len > 0) pi_terminal_write_n(screen->terminal, out.data, out.len);
    pi_buf_free(&out);
    return 0;
}

static int parse_color_value(const char *text, int fallback) {
    if (text == NULL || text[0] == '\0') return fallback;
    if (text[0] == '#') {
        unsigned rgb = (unsigned)strtoul(text + 1, NULL, 16);
        unsigned r = (rgb >> 16) & 0xFF;
        unsigned g = (rgb >> 8) & 0xFF;
        unsigned b = rgb & 0xFF;
        if (r == g && g == b) {
            if (r < 8) return 16;
            if (r > 248) return 231;
            return 232 + (int)((r - 8) / 10);
        }
        int ri = (int)(r * 5 / 255);
        int gi = (int)(g * 5 / 255);
        int bi = (int)(b * 5 / 255);
        return 16 + 36 * ri + 6 * gi + bi;
    }
    if (strcmp(text, "black") == 0) return 0;
    if (strcmp(text, "red") == 0) return 1;
    if (strcmp(text, "green") == 0) return 2;
    if (strcmp(text, "yellow") == 0) return 3;
    if (strcmp(text, "blue") == 0) return 4;
    if (strcmp(text, "magenta") == 0) return 5;
    if (strcmp(text, "cyan") == 0) return 6;
    if (strcmp(text, "white") == 0) return 7;
    if (strcmp(text, "gray") == 0 || strcmp(text, "grey") == 0) return 244;
    return atoi(text);
}

void pi_theme_default(pi_theme_t *theme, bool dark) {
    memset(theme, 0, sizeof(*theme));
    strcpy(theme->name, dark ? "dark" : "light");
    theme->truecolor = false;
    if (dark) {
        theme->accent_fg = 208;
        theme->accent_bg = 236;
        theme->text_fg = 252;
        theme->muted_fg = 245;
        theme->error_fg = 203;
        theme->success_fg = 114;
        theme->warning_fg = 214;
        theme->border_fg = 240;
        theme->background = 235;
        theme->code_fg = 180;
        theme->code_bg = 236;
        theme->user_fg = 117;
        theme->assistant_fg = 252;
    } else {
        theme->accent_fg = 166;
        theme->accent_bg = 254;
        theme->text_fg = 235;
        theme->muted_fg = 244;
        theme->error_fg = 160;
        theme->success_fg = 28;
        theme->warning_fg = 172;
        theme->border_fg = 250;
        theme->background = 255;
        theme->code_fg = 94;
        theme->code_bg = 254;
        theme->user_fg = 25;
        theme->assistant_fg = 235;
    }
}

int pi_theme_load(pi_theme_t *theme, const char *path) {
    pi_theme_default(theme, true);
    if (path == NULL) return -1;
    char *error = NULL;
    pi_json *json = pi_read_json_file(path, &error);
    free(error);
    if (json == NULL) return -1;
    const char *name = pi_json_value_string(json, "name", theme->name);
    snprintf(theme->name, sizeof(theme->name), "%s", name);
    pi_json *colors = pi_json_object_get(json, "colors");
    if (colors == NULL) colors = pi_json_object_get(json, "vars");
    if (colors != NULL && colors->type == PI_JSON_OBJECT) {
        struct { const char *key; int *target; } map[] = {
            {"accent", &theme->accent_fg},
            {"text", &theme->text_fg},
            {"muted", &theme->muted_fg},
            {"dim", &theme->muted_fg},
            {"error", &theme->error_fg},
            {"success", &theme->success_fg},
            {"warning", &theme->warning_fg},
            {"border", &theme->border_fg},
            {"background", &theme->background},
            {"code", &theme->code_fg},
            {"userMessage", &theme->user_fg},
            {"assistantMessage", &theme->assistant_fg},
            {NULL, NULL}
        };
        for (size_t i = 0; map[i].key != NULL; ++i) {
            pi_json *value = pi_json_object_get(colors, map[i].key);
            if (value == NULL) continue;
            if (value->type == PI_JSON_STRING) *map[i].target = parse_color_value(value->u.string.ptr, *map[i].target);
            else if (value->type == PI_JSON_INT || value->type == PI_JSON_UINT) *map[i].target = (int)pi_json_value_int(colors, map[i].key, *map[i].target);
        }
    }
    pi_json_free(json);
    return 0;
}

char *pi_style_wrap(const char *text, const pi_theme_t *theme, int fg, int bg, int attrs) {
    (void)theme;
    pi_buf_t buf;
    pi_buf_init(&buf);
    pi_buf_append(&buf, "\x1b[");
    bool first = true;
    if (attrs & 1) { pi_buf_append(&buf, "1"); first = false; }
    if (attrs & 2) { if (!first) pi_buf_append_char(&buf, ';'); pi_buf_append(&buf, "3"); first = false; }
    if (attrs & 4) { if (!first) pi_buf_append_char(&buf, ';'); pi_buf_append(&buf, "4"); first = false; }
    if (fg >= 0) {
        if (!first) pi_buf_append_char(&buf, ';');
        pi_buf_appendf(&buf, "38;5;%d", fg);
        first = false;
    }
    if (bg >= 0) {
        if (!first) pi_buf_append_char(&buf, ';');
        pi_buf_appendf(&buf, "48;5;%d", bg);
        first = false;
    }
    if (first) pi_buf_append(&buf, "0");
    pi_buf_append(&buf, "m");
    pi_buf_append(&buf, text != NULL ? text : "");
    pi_buf_append(&buf, "\x1b[0m");
    return pi_buf_steal(&buf);
}

static void markdown_inline(pi_buf_t *out, const char *text, const pi_theme_t *theme) {
    size_t len = strlen(text);
    size_t i = 0;
    while (i < len) {
        if (text[i] == '`') {
            size_t j = i + 1;
            while (j < len && text[j] != '`') j++;
            if (j < len) {
                char *code = pi_strndup(text + i + 1, j - i - 1);
                char *styled = pi_style_wrap(code, theme, theme->code_fg, -1, 0);
                pi_buf_append(out, styled);
                free(styled);
                free(code);
                i = j + 1;
                continue;
            }
        }
        if (text[i] == '*' && i + 1 < len && text[i + 1] == '*') {
            size_t j = i + 2;
            while (j + 1 < len && !(text[j] == '*' && text[j + 1] == '*')) j++;
            if (j + 1 < len) {
                char *bold = pi_strndup(text + i + 2, j - i - 2);
                char *styled = pi_style_wrap(bold, theme, theme->text_fg, -1, 1);
                pi_buf_append(out, styled);
                free(styled);
                free(bold);
                i = j + 2;
                continue;
            }
        }
        if (text[i] == '[') {
            const char *close = strchr(text + i, ']');
            if (close != NULL && close[1] == '(') {
                const char *end = strchr(close + 2, ')');
                if (end != NULL) {
                    char *label = pi_strndup(text + i + 1, (size_t)(close - text - i - 1));
                    pi_buf_append(out, label);
                    free(label);
                    i = (size_t)(end - text) + 1;
                    continue;
                }
            }
        }
        if (text[i] == '_' && i + 1 < len) {
            size_t j = i + 1;
            while (j < len && text[j] != '_') j++;
            if (j < len && j > i + 1) {
                char *ital = pi_strndup(text + i + 1, j - i - 1);
                char *styled = pi_style_wrap(ital, theme, theme->text_fg, -1, 2);
                pi_buf_append(out, styled);
                free(styled);
                free(ital);
                i = j + 1;
                continue;
            }
        }
        pi_buf_append_char(out, text[i++]);
    }
}

char *pi_markdown_render(const char *markdown, int width, const pi_theme_t *theme) {
    if (markdown == NULL) return pi_strdup("");
    if (width <= 0) width = 80;
    pi_theme_t local;
    if (theme == NULL) {
        pi_theme_default(&local, true);
        theme = &local;
    }
    pi_buf_t out;
    pi_buf_init(&out);
    bool in_code = false;
    char code_lang[32] = "";
    pi_buf_t code_buf;
    pi_buf_init(&code_buf);
    pi_strlist_t lines = pi_str_split(markdown, "\n");
    for (size_t li = 0; li < lines.count; ++li) {
        const char *line = lines.items[li];
        if (pi_str_startswith(line, "```")) {
            if (!in_code) {
                in_code = true;
                snprintf(code_lang, sizeof(code_lang), "%s", line + 3);
                char *t = pi_str_trim(code_lang);
                memmove(code_lang, t, strlen(t) + 1);
                pi_buf_reset(&code_buf);
            } else {
                in_code = false;
                char *highlighted = pi_syntax_highlight(pi_buf_cstr(&code_buf), code_lang, theme);
                pi_buf_append(&out, highlighted);
                free(highlighted);
            }
            continue;
        }
        if (in_code) {
            pi_buf_append(&code_buf, line);
            pi_buf_append_char(&code_buf, '\n');
            continue;
        }
        if (line[0] == '#') {
            size_t level = 0;
            while (line[level] == '#') level++;
            const char *text = line + level;
            while (*text == ' ') text++;
            char *styled = pi_style_wrap(text, theme, theme->accent_fg, -1, 1 | 4);
            pi_buf_append(&out, styled);
            pi_buf_append_char(&out, '\n');
            free(styled);
        } else if (pi_str_startswith(line, "- ") || pi_str_startswith(line, "* ")) {
            pi_buf_append(&out, "  • ");
            markdown_inline(&out, line + 2, theme);
            pi_buf_append_char(&out, '\n');
        } else if (line[0] == '>') {
            const char *text = line + 1;
            while (*text == ' ') text++;
            pi_buf_append(&out, "  ");
            char *styled = pi_style_wrap(text, theme, theme->muted_fg, -1, 2);
            pi_buf_append(&out, styled);
            pi_buf_append_char(&out, '\n');
            free(styled);
        } else if (strncmp(line, "---", 3) == 0) {
            for (int i = 0; i < width && i < 80; ++i) pi_buf_append_char(&out, '-');
            pi_buf_append_char(&out, '\n');
        } else {
            markdown_inline(&out, line, theme);
            pi_buf_append_char(&out, '\n');
        }
    }
    if (in_code) {
        char *highlighted = pi_syntax_highlight(pi_buf_cstr(&code_buf), code_lang, theme);
        pi_buf_append(&out, highlighted);
        free(highlighted);
    }
    pi_buf_free(&code_buf);
    pi_strlist_free(&lines);
    return pi_buf_steal(&out);
}

char *pi_syntax_highlight(const char *code, const char *lang, const pi_theme_t *theme) {
    (void)lang;
    pi_theme_t local;
    if (theme == NULL) {
        pi_theme_default(&local, true);
        theme = &local;
    }
    pi_buf_t out;
    pi_buf_init(&out);
    if (code == NULL) return pi_strdup("");
    size_t len = strlen(code);
    size_t i = 0;
    while (i < len) {
        if (code[i] == '/' && i + 1 < len && code[i + 1] == '/') {
            size_t j = i;
            while (j < len && code[j] != '\n') j++;
            char *comment = pi_strndup(code + i, j - i);
            char *styled = pi_style_wrap(comment, theme, theme->muted_fg, -1, 2);
            pi_buf_append(&out, styled);
            free(styled);
            free(comment);
            i = j;
        } else if (code[i] == '"' || code[i] == '\'') {
            char quote = code[i];
            size_t j = i + 1;
            while (j < len && code[j] != quote) {
                if (code[j] == '\\' && j + 1 < len) j++;
                j++;
            }
            if (j < len) j++;
            char *str = pi_strndup(code + i, j - i);
            char *styled = pi_style_wrap(str, theme, theme->success_fg, -1, 0);
            pi_buf_append(&out, styled);
            free(styled);
            free(str);
            i = j;
        } else {
            pi_buf_append_char(&out, code[i++]);
        }
    }
    if (out.data == NULL) return pi_strdup("");
    return pi_buf_steal(&out);
}

static void input_reserve(pi_input_t *input, size_t extra) {
    if (input->len + extra + 1 <= input->cap) return;
    size_t cap = input->cap == 0 ? 64 : input->cap;
    while (cap < input->len + extra + 1) cap *= 2;
    input->text = pi_realloc(input->text, cap);
    input->cap = cap;
}

void pi_input_init(pi_input_t *input) {
    memset(input, 0, sizeof(*input));
    input_reserve(input, 0);
    input->text[0] = '\0';
    input->max_length = 0;
}

void pi_input_free(pi_input_t *input) {
    free(input->text);
    memset(input, 0, sizeof(*input));
}

void pi_input_set_text(pi_input_t *input, const char *text) {
    if (text == NULL) text = "";
    input->len = strlen(text);
    input_reserve(input, input->len);
    memcpy(input->text, text, input->len + 1);
    input->cursor = input->len;
    input->submitted = false;
    input->cancelled = false;
}

static void input_replace(pi_input_t *input, size_t start, size_t end, const char *text, size_t len) {
    if (end > input->len) end = input->len;
    if (start > end) start = end;
    if (input->max_length > 0 && input->len - (end - start) + len > input->max_length) return;
    input_reserve(input, input->len - (end - start) + len);
    memmove(input->text + start + len, input->text + end, input->len - end + 1);
    memcpy(input->text + start, text, len);
    input->len = input->len - (end - start) + len;
    input->cursor = start + len;
}

bool pi_input_handle_key(pi_input_t *input, const pi_key_event_t *key) {
    switch (key->type) {
        case PI_KEY_CHAR:
            input_replace(input, input->cursor, input->cursor, key->text, key->text_len);
            return true;
        case PI_KEY_BACKSPACE:
            if (input->cursor > 0) {
                size_t prev = input->cursor - 1;
                while (prev > 0 && ((unsigned char)input->text[prev] & 0xC0) == 0x80) prev--;
                input_replace(input, prev, input->cursor, "", 0);
            }
            return true;
        case PI_KEY_DELETE:
            if (input->cursor < input->len) {
                size_t next = input->cursor + 1;
                while (next < input->len && ((unsigned char)input->text[next] & 0xC0) == 0x80) next++;
                input_replace(input, input->cursor, next, "", 0);
            }
            return true;
        case PI_KEY_LEFT:
            if (input->cursor > 0) {
                input->cursor--;
                while (input->cursor > 0 && ((unsigned char)input->text[input->cursor] & 0xC0) == 0x80) input->cursor--;
            }
            return true;
        case PI_KEY_RIGHT:
            if (input->cursor < input->len) {
                input->cursor++;
                while (input->cursor < input->len && ((unsigned char)input->text[input->cursor] & 0xC0) == 0x80) input->cursor++;
            }
            return true;
        case PI_KEY_HOME:
        case PI_KEY_CTRL_A:
            input->cursor = 0;
            return true;
        case PI_KEY_END:
        case PI_KEY_CTRL_E:
            input->cursor = input->len;
            return true;
        case PI_KEY_CTRL_U:
            input_replace(input, 0, input->cursor, "", 0);
            return true;
        case PI_KEY_CTRL_K:
            input_replace(input, input->cursor, input->len, "", 0);
            return true;
        case PI_KEY_CTRL_W: {
            size_t pos = input->cursor;
            while (pos > 0 && isspace((unsigned char)input->text[pos - 1])) pos--;
            while (pos > 0 && !isspace((unsigned char)input->text[pos - 1])) pos--;
            input_replace(input, pos, input->cursor, "", 0);
            return true;
        }
        case PI_KEY_ENTER:
            input->submitted = true;
            return true;
        case PI_KEY_ESCAPE:
        case PI_KEY_CTRL_C:
            input->cancelled = true;
            return false;
        default:
            return true;
    }
}

char *pi_input_render(const pi_input_t *input, int width, bool focused, const pi_theme_t *theme) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    if (input->len == 0 && input->placeholder[0] != '\0') {
        char *muted = pi_style_wrap(input->placeholder, theme, theme ? theme->muted_fg : -1, -1, 2);
        pi_buf_append(&buf, "> ");
        pi_buf_append(&buf, muted);
        free(muted);
        return pi_buf_steal(&buf);
    }
    pi_buf_append(&buf, focused ? "> " : "  ");
    size_t budget = width > 2 ? (size_t)(width - 2) : 60;
    if (input->len <= budget) pi_buf_append_n(&buf, input->text, input->len);
    else {
        size_t start = input->scroll;
        if (input->cursor < start) start = input->cursor;
        if (input->cursor >= start + budget) start = input->cursor - budget + 1;
        if (start + budget > input->len) start = input->len > budget ? input->len - budget : 0;
        pi_buf_append_n(&buf, input->text + start, budget);
    }
    return pi_buf_steal(&buf);
}

static void editor_add_line(pi_editor_t *editor, const char *line) {
    if (editor->line_count == editor->line_cap) {
        size_t cap = editor->line_cap == 0 ? 8 : editor->line_cap * 2;
        editor->lines = pi_realloc(editor->lines, cap * sizeof(char *));
        editor->line_cap = cap;
    }
    editor->lines[editor->line_count++] = pi_strdup(line != NULL ? line : "");
}

void pi_editor_init(pi_editor_t *editor) {
    memset(editor, 0, sizeof(*editor));
    editor->width = 80;
    editor->max_height = 8;
    editor_add_line(editor, "");
}

void pi_editor_free(pi_editor_t *editor) {
    for (size_t i = 0; i < editor->line_count; ++i) free(editor->lines[i]);
    free(editor->lines);
    for (size_t i = 0; i < editor->history_count; ++i) free(editor->history[i]);
    free(editor->history);
    memset(editor, 0, sizeof(*editor));
}

void pi_editor_set_text(pi_editor_t *editor, const char *text) {
    for (size_t i = 0; i < editor->line_count; ++i) free(editor->lines[i]);
    editor->line_count = 0;
    if (text == NULL) text = "";
    const char *start = text;
    for (const char *p = text;; ++p) {
        if (*p == '\n' || *p == '\0') {
            char *line = pi_strndup(start, (size_t)(p - start));
            editor_add_line(editor, line);
            free(line);
            if (*p == '\0') break;
            start = p + 1;
        }
    }
    editor->row = editor->line_count > 0 ? editor->line_count - 1 : 0;
    editor->col = strlen(editor->lines[editor->row]);
    editor->submitted = false;
    editor->cancelled = false;
}

char *pi_editor_get_text(const pi_editor_t *editor) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    for (size_t i = 0; i < editor->line_count; ++i) {
        if (i > 0) pi_buf_append_char(&buf, '\n');
        pi_buf_append(&buf, editor->lines[i]);
    }
    return pi_buf_steal(&buf);
}

void pi_editor_push_history(pi_editor_t *editor) {
    char *text = pi_editor_get_text(editor);
    char *trimmed = pi_str_trim_dup(text);
    free(text);
    if (trimmed[0] == '\0' || (editor->history_count > 0 &&
        strcmp(editor->history[editor->history_count - 1], trimmed) == 0)) {
        free(trimmed);
        return;
    }
    if (editor->history_count == editor->history_cap) {
        size_t cap = editor->history_cap == 0 ? 16 : editor->history_cap * 2;
        editor->history = pi_realloc(editor->history, cap * sizeof(char *));
        editor->history_cap = cap;
    }
    editor->history[editor->history_count++] = trimmed;
    editor->history_index = editor->history_count;
}

static void line_insert(char **line, size_t *len, size_t col, const char *text, size_t tlen) {
    size_t new_len = *len + tlen;
    *line = pi_realloc(*line, new_len + 1);
    memmove(*line + col + tlen, *line + col, *len - col + 1);
    memcpy(*line + col, text, tlen);
    *len = new_len;
}

static void line_delete(char **line, size_t *len, size_t start, size_t end) {
    if (end > *len) end = *len;
    if (start >= end) return;
    memmove(*line + start, *line + end, *len - end + 1);
    *len -= end - start;
}

static size_t utf8_prev_boundary(const char *text, size_t pos) {
    if (pos == 0) return 0;
    pos--;
    while (pos > 0 && ((unsigned char)text[pos] & 0xC0) == 0x80) pos--;
    return pos;
}

static size_t utf8_next_boundary(const char *text, size_t len, size_t pos) {
    if (pos >= len) return len;
    pos++;
    while (pos < len && ((unsigned char)text[pos] & 0xC0) == 0x80) pos++;
    return pos;
}

static size_t word_boundary_backward(const char *text, size_t pos) {
    while (pos > 0 && isspace((unsigned char)text[pos - 1])) pos--;
    while (pos > 0 && !isspace((unsigned char)text[pos - 1])) pos--;
    return pos;
}

bool pi_editor_handle_key(pi_editor_t *editor, const pi_key_event_t *key) {
    if (editor->line_count == 0) {
        editor_add_line(editor, "");
        editor->row = 0;
        editor->col = 0;
    }
    char **line = &editor->lines[editor->row];
    size_t *len = &editor->col;
    (void)line;
    (void)len;
    size_t current_len = strlen(editor->lines[editor->row]);
    if (editor->col > current_len) editor->col = current_len;
    switch (key->type) {
        case PI_KEY_CHAR:
            line_insert(&editor->lines[editor->row], &current_len, editor->col, key->text, key->text_len);
            editor->col += key->text_len;
            return true;
        case PI_KEY_SHIFT_ENTER:
        case PI_KEY_CTRL_J: {
            const char *rest = editor->lines[editor->row] + editor->col;
            char *tail = pi_strdup(rest);
            editor->lines[editor->row][editor->col] = '\0';
            if (editor->line_count == editor->line_cap) {
                size_t cap = editor->line_cap == 0 ? 8 : editor->line_cap * 2;
                editor->lines = pi_realloc(editor->lines, cap * sizeof(char *));
                editor->line_cap = cap;
            }
            memmove(editor->lines + editor->row + 2, editor->lines + editor->row + 1,
                    (editor->line_count - editor->row - 1) * sizeof(char *));
            editor->lines[editor->row + 1] = tail;
            editor->line_count++;
            editor->row++;
            editor->col = 0;
            return true;
        }
        case PI_KEY_ENTER:
            if (key->shift) return pi_editor_handle_key(editor, &(pi_key_event_t){PI_KEY_SHIFT_ENTER, "", 0, false, false, false});
            editor->submitted = true;
            return true;
        case PI_KEY_ALT_ENTER:
            return true;
        case PI_KEY_BACKSPACE:
            if (editor->col > 0 && key->alt) {
                size_t prev = word_boundary_backward(editor->lines[editor->row], editor->col);
                line_delete(&editor->lines[editor->row], &current_len, prev, editor->col);
                editor->col = prev;
            } else if (editor->col > 0) {
                size_t prev = utf8_prev_boundary(editor->lines[editor->row], editor->col);
                line_delete(&editor->lines[editor->row], &current_len, prev, editor->col);
                editor->col = prev;
            } else if (editor->row > 0) {
                size_t prev_len = strlen(editor->lines[editor->row - 1]);
                char *joined = pi_asprintf("%s%s", editor->lines[editor->row - 1], editor->lines[editor->row]);
                free(editor->lines[editor->row - 1]);
                free(editor->lines[editor->row]);
                editor->lines[editor->row - 1] = joined;
                for (size_t i = editor->row + 1; i < editor->line_count; ++i) editor->lines[i - 1] = editor->lines[i];
                editor->line_count--;
                editor->row--;
                editor->col = prev_len;
            }
            return true;
        case PI_KEY_DELETE:
            if (editor->col < current_len) {
                size_t next = utf8_next_boundary(editor->lines[editor->row], current_len, editor->col);
                line_delete(&editor->lines[editor->row], &current_len, editor->col, next);
            }
            else if (editor->row + 1 < editor->line_count) {
                char *joined = pi_asprintf("%s%s", editor->lines[editor->row], editor->lines[editor->row + 1]);
                free(editor->lines[editor->row]);
                free(editor->lines[editor->row + 1]);
                editor->lines[editor->row] = joined;
                for (size_t i = editor->row + 2; i < editor->line_count; ++i) editor->lines[i - 1] = editor->lines[i];
                editor->line_count--;
            }
            return true;
        case PI_KEY_LEFT:
            if (editor->col > 0) editor->col = utf8_prev_boundary(editor->lines[editor->row], editor->col);
            else if (editor->row > 0) {
                editor->row--;
                editor->col = strlen(editor->lines[editor->row]);
            }
            return true;
        case PI_KEY_RIGHT:
            if (editor->col < current_len) editor->col = utf8_next_boundary(editor->lines[editor->row], current_len, editor->col);
            else if (editor->row + 1 < editor->line_count) {
                editor->row++;
                editor->col = 0;
            }
            return true;
        case PI_KEY_UP:
            if (editor->row > 0) {
                editor->row--;
                size_t l = strlen(editor->lines[editor->row]);
                if (editor->col > l) editor->col = l;
            } else if (editor->history_count > 0) {
                if (editor->history_index > 0) editor->history_index--;
                pi_editor_set_text(editor, editor->history[editor->history_index]);
            }
            return true;
        case PI_KEY_DOWN:
            if (editor->row + 1 < editor->line_count) {
                editor->row++;
                size_t l = strlen(editor->lines[editor->row]);
                if (editor->col > l) editor->col = l;
            } else if (editor->history_index + 1 < editor->history_count) {
                editor->history_index++;
                pi_editor_set_text(editor, editor->history[editor->history_index]);
            }
            return true;
        case PI_KEY_HOME:
        case PI_KEY_CTRL_A:
            editor->col = 0;
            return true;
        case PI_KEY_END:
        case PI_KEY_CTRL_E:
            editor->col = current_len;
            return true;
        case PI_KEY_CTRL_U:
            line_delete(&editor->lines[editor->row], &current_len, 0, editor->col);
            editor->col = 0;
            return true;
        case PI_KEY_CTRL_K:
            line_delete(&editor->lines[editor->row], &current_len, editor->col, current_len);
            return true;
        case PI_KEY_CTRL_W: {
            size_t prev = word_boundary_backward(editor->lines[editor->row], editor->col);
            line_delete(&editor->lines[editor->row], &current_len, prev, editor->col);
            editor->col = prev;
            return true;
        }
        case PI_KEY_CTRL_C:
        case PI_KEY_ESCAPE:
            editor->cancelled = true;
            return false;
        default:
            return true;
    }
}

char *pi_editor_render(const pi_editor_t *editor, const pi_theme_t *theme) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    size_t height = (size_t)(editor->max_height > 0 ? editor->max_height : 8);
    size_t start = editor->row >= height - 1 ? editor->row - (height - 1) : 0;
    size_t end = start + height;
    if (end > editor->line_count) end = editor->line_count;
    for (size_t i = start; i < end; ++i) {
        if (i > start) pi_buf_append_char(&buf, '\n');
        pi_buf_append(&buf, i == 0 ? "> " : "  ");
        pi_buf_append(&buf, editor->lines[i]);
    }
    (void)theme;
    return pi_buf_steal(&buf);
}

void pi_select_list_init(pi_select_list_t *list) {
    memset(list, 0, sizeof(*list));
    list->max_visible = 8;
}

void pi_select_list_free(pi_select_list_t *list) {
    for (size_t i = 0; i < list->count; ++i) {
        free(list->items[i].label);
        free(list->items[i].description);
        free(list->items[i].value);
    }
    free(list->items);
    free(list->filtered);
    memset(list, 0, sizeof(*list));
}

void pi_select_list_add(pi_select_list_t *list, const char *label, const char *description, const char *value) {
    if (list->count == list->cap) {
        size_t cap = list->cap == 0 ? 16 : list->cap * 2;
        list->items = pi_realloc(list->items, cap * sizeof(pi_select_item_t));
        list->cap = cap;
    }
    pi_select_item_t *item = &list->items[list->count++];
    item->label = pi_strdup(label != NULL ? label : "");
    item->description = pi_strdup(description != NULL ? description : "");
    item->value = pi_strdup(value != NULL ? value : item->label);
}

typedef struct filter_score {
    size_t index;
    double score;
} filter_score_t;

static int cmp_filter_score(const void *a, const void *b) {
    const filter_score_t *left = a;
    const filter_score_t *right = b;
    if (left->score < right->score) return -1;
    if (left->score > right->score) return 1;
    return left->index < right->index ? -1 : (left->index > right->index ? 1 : 0);
}

void pi_select_list_apply_filter(pi_select_list_t *list) {
    free(list->filtered);
    list->filtered = NULL;
    list->filtered_count = 0;
    if (list->filter[0] == '\0') {
        list->filtered_count = list->count;
        list->filtered = pi_malloc((list->count > 0 ? list->count : 1) * sizeof(int));
        for (size_t i = 0; i < list->count; ++i) list->filtered[i] = (int)i;
        return;
    }
    filter_score_t *scores = pi_malloc((list->count > 0 ? list->count : 1) * sizeof(filter_score_t));
    size_t found = 0;
    for (size_t i = 0; i < list->count; ++i) {
        char *combined = pi_asprintf("%s %s", list->items[i].label, list->items[i].description);
        FuzzyMatch match = pi_fuzzy_match(list->filter, combined);
        free(combined);
        if (match.matches) {
            scores[found].index = i;
            scores[found].score = match.score;
            found++;
        }
    }
    if (found > 1) qsort(scores, found, sizeof(filter_score_t), cmp_filter_score);
    list->filtered = pi_malloc((found > 0 ? found : 1) * sizeof(int));
    for (size_t i = 0; i < found; ++i) list->filtered[i] = (int)scores[i].index;
    list->filtered_count = found;
    free(scores);
    list->selected = 0;
    list->scroll = 0;
}

bool pi_select_list_handle_key(pi_select_list_t *list, const pi_key_event_t *key) {
    if (list->filtered == NULL && list->count > 0) pi_select_list_apply_filter(list);
    switch (key->type) {
        case PI_KEY_UP:
            if (list->selected > 0) list->selected--;
            return true;
        case PI_KEY_DOWN:
            if (list->selected + 1 < list->filtered_count) list->selected++;
            return true;
        case PI_KEY_PAGE_UP:
            if (list->selected >= 5) list->selected -= 5; else list->selected = 0;
            return true;
        case PI_KEY_PAGE_DOWN:
            list->selected += 5;
            if (list->selected >= list->filtered_count) list->selected = list->filtered_count > 0 ? list->filtered_count - 1 : 0;
            return true;
        case PI_KEY_CHAR: {
            size_t len = strlen(list->filter);
            if (len + key->text_len < sizeof(list->filter)) {
                memcpy(list->filter + len, key->text, key->text_len);
                list->filter[len + key->text_len] = '\0';
                pi_select_list_apply_filter(list);
            }
            return true;
        }
        case PI_KEY_BACKSPACE: {
            size_t len = strlen(list->filter);
            if (len > 0) {
                list->filter[len - 1] = '\0';
                pi_select_list_apply_filter(list);
            }
            return true;
        }
        case PI_KEY_ENTER:
            return true;
        case PI_KEY_ESCAPE:
        case PI_KEY_CTRL_C:
            return false;
        default:
            return true;
    }
}

const pi_select_item_t *pi_select_list_selected(const pi_select_list_t *list) {
    if (list->filtered == NULL) return list->count > 0 ? &list->items[list->selected] : NULL;
    if (list->selected >= list->filtered_count) return NULL;
    return &list->items[list->filtered[list->selected]];
}

char *pi_select_list_render(const pi_select_list_t *list, const pi_theme_t *theme) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    size_t visible = list->max_visible > 0 ? (size_t)list->max_visible : 8;
    size_t start = list->scroll;
    if (list->selected < start) start = list->selected;
    if (list->selected >= start + visible) start = list->selected - visible + 1;
    size_t count = list->filtered != NULL ? list->filtered_count : list->count;
    for (size_t i = start; i < count && i < start + visible; ++i) {
        if (i > start) pi_buf_append_char(&buf, '\n');
        int index = list->filtered != NULL ? list->filtered[i] : (int)i;
        const pi_select_item_t *item = &list->items[index];
        bool selected = i == list->selected;
        pi_buf_append(&buf, selected ? "> " : "  ");
        char *styled = pi_style_wrap(item->label, theme, selected && theme ? theme->accent_fg : (theme ? theme->text_fg : -1), -1, selected ? 1 : 0);
        pi_buf_append(&buf, styled);
        free(styled);
        if (item->description[0] != '\0') {
            pi_buf_append(&buf, "  ");
            char *desc = pi_style_wrap(item->description, theme, theme ? theme->muted_fg : -1, -1, 0);
            pi_buf_append(&buf, desc);
            free(desc);
        }
    }
    if (list->filter[0] != '\0') {
        if (buf.len > 0) pi_buf_append_char(&buf, '\n');
        pi_buf_appendf(&buf, "Filter: %s", list->filter);
    }
    return pi_buf_steal(&buf);
}

void pi_scroll_view_init(pi_scroll_view_t *view) {
    memset(view, 0, sizeof(*view));
    view->height = 10;
    view->follow = true;
}

void pi_scroll_view_free(pi_scroll_view_t *view) {
    for (size_t i = 0; i < view->count; ++i) free(view->lines[i]);
    free(view->lines);
    memset(view, 0, sizeof(*view));
}

void pi_scroll_view_add_line(pi_scroll_view_t *view, const char *line) {
    if (view->count == view->cap) {
        size_t cap = view->cap == 0 ? 32 : view->cap * 2;
        view->lines = pi_realloc(view->lines, cap * sizeof(char *));
        view->cap = cap;
    }
    view->lines[view->count++] = pi_strdup(line != NULL ? line : "");
    if (view->follow) {
        size_t height = view->height > 0 ? (size_t)view->height : 10;
        view->offset = view->count > height ? view->count - height : 0;
    }
}

void pi_scroll_view_scroll(pi_scroll_view_t *view, int delta) {
    view->follow = false;
    long long target = (long long)view->offset + delta;
    if (target < 0) target = 0;
    size_t height = view->height > 0 ? (size_t)view->height : 10;
    if ((size_t)target + height >= view->count) {
        view->offset = view->count > height ? view->count - height : 0;
        view->follow = true;
    } else {
        view->offset = (size_t)target;
    }
}

char *pi_scroll_view_render(const pi_scroll_view_t *view, int width) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    (void)width;
    size_t height = view->height > 0 ? (size_t)view->height : 10;
    size_t end = view->offset + height;
    if (end > view->count) end = view->count;
    for (size_t i = view->offset; i < end; ++i) {
        if (i > view->offset) pi_buf_append_char(&buf, '\n');
        pi_buf_append(&buf, view->lines[i]);
    }
    return pi_buf_steal(&buf);
}

char *pi_loader_frame(size_t frame, const char *label) {
    static const char *frames[] = {"⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"};
    return pi_asprintf("%s %s", frames[frame % 10], label != NULL ? label : "");
}
