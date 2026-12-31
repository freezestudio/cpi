#if !defined(_WIN32)
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "tui/pi_tui.h"
#include "base/pi_util.h"

#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include <math.h>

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
        case PI_KEY_MOUSE: return "mouse";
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

static void apply_modifier_value(pi_key_event_t *event, int mod) {
    if (mod <= 1) return;
    int bits = mod - 1;
    event->shift = (bits & 1) != 0;
    event->alt = (bits & 2) != 0;
    event->ctrl = (bits & 4) != 0;
    event->super = (bits & 8) != 0;
}

static int apply_csi_modifiers(pi_key_event_t *event, const char *param) {
    const char *semi = strchr(param, ';');
    if (semi == NULL) return 1;
    const char *field = semi + 1;
    const char *colon = strchr(field, ':');
    int mod = atoi(field);
    int event_type = colon != NULL ? atoi(colon + 1) : 1;
    apply_modifier_value(event, mod);
    return event_type;
}

static size_t encode_utf8_codepoint(unsigned int codepoint, char *out) {
    if (codepoint <= 0x7f) {
        out[0] = (char)codepoint;
        return 1;
    }
    if (codepoint <= 0x7ff) {
        out[0] = (char)(0xc0 | (codepoint >> 6));
        out[1] = (char)(0x80 | (codepoint & 0x3f));
        return 2;
    }
    if (codepoint <= 0xffff) {
        out[0] = (char)(0xe0 | (codepoint >> 12));
        out[1] = (char)(0x80 | ((codepoint >> 6) & 0x3f));
        out[2] = (char)(0x80 | (codepoint & 0x3f));
        return 3;
    }
    out[0] = (char)(0xf0 | (codepoint >> 18));
    out[1] = (char)(0x80 | ((codepoint >> 12) & 0x3f));
    out[2] = (char)(0x80 | ((codepoint >> 6) & 0x3f));
    out[3] = (char)(0x80 | (codepoint & 0x3f));
    return 4;
}

static void apply_kitty_key(pi_key_event_t *event, int codepoint, int shifted, int modifier) {
    apply_modifier_value(event, modifier);
    if (event->shift && shifted > 0) codepoint = shifted;
    else if (event->shift && codepoint >= 'a' && codepoint <= 'z') codepoint -= 32;
    if (codepoint == 13) {
        event->type = event->shift ? PI_KEY_SHIFT_ENTER : (event->alt ? PI_KEY_ALT_ENTER : PI_KEY_ENTER);
        return;
    }
    if (codepoint == 9) {
        event->type = PI_KEY_TAB;
        return;
    }
    if (codepoint == 27) {
        event->type = PI_KEY_ESCAPE;
        return;
    }
    if (codepoint == 127 || codepoint == 8) {
        event->type = PI_KEY_BACKSPACE;
        return;
    }
    if (codepoint < 32 || codepoint > 0x10ffff || (codepoint >= 0xd800 && codepoint <= 0xdfff)) {
        event->type = PI_KEY_UNKNOWN;
        return;
    }
    if (event->ctrl && !event->alt && codepoint < 128) {
        pi_key_type_t ctrl_type = ctrl_letter_type(codepoint);
        if (ctrl_type != PI_KEY_UNKNOWN) {
            event->type = ctrl_type;
            return;
        }
    }
    event->type = PI_KEY_CHAR;
    event->text_len = encode_utf8_codepoint((unsigned int)codepoint, event->text);
    event->text[event->text_len] = '\0';
}

static bool parse_sgr_mouse_event(const char *param, bool release, pi_key_event_t *event) {
    if (param[0] != '<') return false;
    int button = 0;
    int x = 0;
    int y = 0;
    if (sscanf(param + 1, "%d;%d;%d", &button, &x, &y) != 3) return false;
    if (x < 1 || y < 1) return false;
    event->type = PI_KEY_MOUSE;
    event->mouse_button = button & 3;
    event->mouse_release = release || ((button & 3) == 3);
    event->mouse_motion = (button & 32) != 0;
    event->mouse_wheel = (button & 64) != 0;
    if (event->mouse_wheel) {
        if ((button & 3) == 0) event->wheel_delta = 1;
        else if ((button & 3) == 1) event->wheel_delta = -1;
    }
    event->shift = (button & 4) != 0;
    event->alt = (button & 8) != 0;
    event->ctrl = (button & 16) != 0;
    event->mouse_x = x - 1;
    event->mouse_y = y - 1;
    return true;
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
            if (next == ']') {
                /* OSC replies (terminal colors, clipboard, titles) are not
                 * keyboard input; consume them silently. */
                size_t j = i + 2;
                bool complete = false;
                while (j < len) {
                    if (data[j] == '\a') { j++; complete = true; break; }
                    if (data[j] == 0x1b && j + 1 < len && data[j + 1] == '\\') {
                        j += 2;
                        complete = true;
                        break;
                    }
                    j++;
                }
                if (!complete) break;
                i = j;
                continue;
            }
            if (next == '[') {
                size_t j = i + 2;
                while (j < len && !(data[j] >= 0x40 && data[j] <= 0x7e)) j++;
                if (j >= len) break;
                char final = data[j];
                size_t param_len = j - (i + 2);
                char param[128];
                size_t copy = param_len < sizeof(param) - 1 ? param_len : sizeof(param) - 1;
                memcpy(param, data + i + 2, copy);
                param[copy] = '\0';
                bool discard = false;
                if (final == 'M' || final == 'm') {
                    if (parse_sgr_mouse_event(param, final == 'm', &event)) {
                        i = j + 1;
                        events[count++] = event;
                        continue;
                    }
                }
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
                    int event_type = apply_csi_modifiers(&event, param);
                    if (event_type == 3) discard = true;
                } else if (final == 'u') {
                    if (param[0] == '?') {
                        discard = true;
                    } else {
                        char copy_param[128];
                        snprintf(copy_param, sizeof(copy_param), "%s", param);
                        char *mod_field = strchr(copy_param, ';');
                        if (mod_field != NULL) *mod_field++ = '\0';
                        int shifted = 0;
                        char *key_colon = strchr(copy_param, ':');
                        if (key_colon != NULL) shifted = atoi(key_colon + 1);
                        int codepoint = atoi(copy_param);
                        int modifier = 1;
                        int event_type = 1;
                        if (mod_field != NULL) {
                            char *event_colon = strchr(mod_field, ':');
                            if (event_colon != NULL) {
                                event_type = atoi(event_colon + 1);
                                *event_colon = '\0';
                            }
                            modifier = atoi(mod_field);
                        }
                        if (event_type == 3) discard = true;
                        else apply_kitty_key(&event, codepoint, shifted, modifier);
                    }
                } else event.type = PI_KEY_UNKNOWN;
                if (final == 'A' || final == 'B' || final == 'C' || final == 'D' ||
                    final == 'H' || final == 'F' || final == 'Z') {
                    int event_type = apply_csi_modifiers(&event, param);
                    if (event_type == 3) discard = true;
                }
                if (discard) { i = j + 1; continue; }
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
    if (fullscreen) {
        pi_terminal_write(terminal, "\x1b[?1049h\x1b[?1000h\x1b[?1006h\x1b[?25l\x1b[2J\x1b[H");
    }
    pi_terminal_write(terminal, "\x1b[?2004h");
    pi_terminal_write(terminal, "\x1b[>7u");
    pi_terminal_update_size(terminal);
    return 0;
}

void pi_terminal_close(pi_terminal_t *terminal) {
    if (terminal == NULL || !terminal->active) return;
    pi_terminal_write(terminal, "\x1b[<u");
    if (terminal->fullscreen) pi_terminal_write(terminal, "\x1b[?1006l\x1b[?1000l");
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

static int terminal_hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool terminal_parse_hex_channel(const char *text, size_t len, int *out) {
    if (len == 0 || len > 4) return false;
    unsigned value = 0;
    for (size_t i = 0; i < len; ++i) {
        int digit = terminal_hex_digit(text[i]);
        if (digit < 0) return false;
        value = value * 16u + (unsigned)digit;
    }
    unsigned max = (1u << (4 * len)) - 1u;
    *out = (int)((value * 255u + max / 2u) / max);
    return true;
}

bool pi_terminal_parse_color_response(const char *data, size_t len, int *r, int *g, int *b) {
    const char marker[] = "\x1b]11;";
    const size_t marker_len = sizeof(marker) - 1;
    for (size_t start = 0; start + marker_len <= len; ++start) {
        if (memcmp(data + start, marker, marker_len) != 0) continue;
        size_t end = start + marker_len;
        while (end < len && data[end] != '\a' &&
               !(data[end] == 0x1b && end + 1 < len && data[end + 1] == '\\')) end++;
        if (end >= len) return false;
        const char *value = data + start + marker_len;
        size_t value_len = end - (start + marker_len);
        if (value_len == 0) return false;
        int cr = 0, cg = 0, cb = 0;
        if (value[0] == '#') {
            size_t hex_len = value_len - 1;
            if (hex_len == 6) {
                if (!terminal_parse_hex_channel(value + 1, 2, &cr) ||
                    !terminal_parse_hex_channel(value + 3, 2, &cg) ||
                    !terminal_parse_hex_channel(value + 5, 2, &cb)) return false;
            } else if (hex_len == 12) {
                if (!terminal_parse_hex_channel(value + 1, 4, &cr) ||
                    !terminal_parse_hex_channel(value + 5, 4, &cg) ||
                    !terminal_parse_hex_channel(value + 9, 4, &cb)) return false;
            } else return false;
        } else {
            const char *p = value;
            if (value_len >= 5 && memcmp(value, "rgba:", 5) == 0) p += 5;
            else if (value_len >= 4 && memcmp(value, "rgb:", 4) == 0) p += 4;
            else return false;
            const char *end_value = value + value_len;
            const char *slash1 = memchr(p, '/', (size_t)(end_value - p));
            if (slash1 == NULL) return false;
            const char *slash2 = memchr(slash1 + 1, '/', (size_t)(end_value - slash1 - 1));
            if (slash2 == NULL) return false;
            const char *third_end = memchr(slash2 + 1, '/', (size_t)(end_value - slash2 - 1));
            if (third_end == NULL) third_end = end_value;
            if (!terminal_parse_hex_channel(p, (size_t)(slash1 - p), &cr) ||
                !terminal_parse_hex_channel(slash1 + 1, (size_t)(slash2 - slash1 - 1), &cg) ||
                !terminal_parse_hex_channel(slash2 + 1, (size_t)(third_end - slash2 - 1), &cb)) return false;
        }
        if (r != NULL) *r = cr;
        if (g != NULL) *g = cg;
        if (b != NULL) *b = cb;
        return true;
    }
    return false;
}

bool pi_terminal_query_background_color(pi_terminal_t *terminal,
                                        int *r, int *g, int *b, int timeout_ms) {
    if (terminal == NULL || !terminal->active) return false;
    pi_terminal_write(terminal, "\x1b]11;?\x1b\\");
    long long deadline = pi_now_ms() + (timeout_ms > 0 ? timeout_ms : 0);
    for (;;) {
        size_t start = 0;
        bool found = false;
        while (start + 5 <= terminal->pending_len) {
            if (memcmp(terminal->pending + start, "\x1b]11;", 5) == 0) { found = true; break; }
            start++;
        }
        if (found) {
            size_t end = start + 5;
            while (end < terminal->pending_len && terminal->pending[end] != '\a' &&
                   !(terminal->pending[end] == 0x1b && end + 1 < terminal->pending_len &&
                     terminal->pending[end + 1] == '\\')) end++;
            if (end < terminal->pending_len) {
                size_t seq_end = end + (terminal->pending[end] == '\a' ? 1 : 2);
                bool ok = pi_terminal_parse_color_response(terminal->pending + start,
                                                          seq_end - start, r, g, b);
                memmove(terminal->pending + start, terminal->pending + seq_end,
                        terminal->pending_len - seq_end);
                terminal->pending_len -= seq_end - start;
                return ok;
            }
        }
        long long now = pi_now_ms();
        if (now >= deadline || terminal->pending_len >= sizeof(terminal->pending)) break;
        struct pollfd pfd;
        pfd.fd = terminal->input_fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        int wait = (int)(deadline - now);
        if (wait <= 0) break;
        int ready = poll(&pfd, 1, wait);
        if (ready <= 0) break;
        ssize_t n = read(terminal->input_fd, terminal->pending + terminal->pending_len,
                         sizeof(terminal->pending) - terminal->pending_len);
        if (n <= 0) break;
        terminal->pending_len += (size_t)n;
    }
    return false;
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

static int rgb_to_256(int r, int g, int b) {
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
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

static int parse_color_value(const char *text, int fallback) {
    if (text == NULL || text[0] == '\0') return fallback;
    if (text[0] == '#') {
        size_t len = strlen(text + 1);
        if (len == 3) {
            char expanded[7] = {text[1], text[1], text[2], text[2], text[3], text[3], '\0'};
            unsigned rgb = (unsigned)strtoul(expanded, NULL, 16);
            return rgb_to_256((int)((rgb >> 16) & 0xFF), (int)((rgb >> 8) & 0xFF), (int)(rgb & 0xFF));
        }
        unsigned rgb = (unsigned)strtoul(text + 1, NULL, 16);
        return rgb_to_256((int)((rgb >> 16) & 0xFF), (int)((rgb >> 8) & 0xFF), (int)(rgb & 0xFF));
    }
    double h = 0, s = 0, l = 0;
    if (pi_str_startswith(text, "okhsl(") || pi_str_startswith(text, "oklch(") || pi_str_startswith(text, "hsl(")) {
        /* Normalize the common functional forms to HSL degrees and percentages. */
        const char *p = strchr(text, '(');
        char tmp[128];
        snprintf(tmp, sizeof(tmp), "%s", p + 1);
        for (char *q = tmp; *q != '\0'; ++q) if (*q == '%' || *q == ',' || *q == ')') *q = ' ';
        h = s = l = 0;
        sscanf(tmp, "%lf %lf %lf", &h, &s, &l);
        if (s > 1.0) s /= 100.0;
        if (l > 1.0) l /= 100.0;
        double c = (1.0 - fabs(2.0 * l - 1.0)) * s;
        double hp = fmod(h < 0 ? h + 360.0 : h, 360.0) / 60.0;
        double x = c * (1.0 - fabs(fmod(hp, 2.0) - 1.0));
        double r1 = 0, g1 = 0, b1 = 0;
        if (hp < 1) { r1 = c; g1 = x; }
        else if (hp < 2) { r1 = x; g1 = c; }
        else if (hp < 3) { g1 = c; b1 = x; }
        else if (hp < 4) { g1 = x; b1 = c; }
        else if (hp < 5) { r1 = x; b1 = c; }
        else { r1 = c; b1 = x; }
        double m = l - c / 2.0;
        return rgb_to_256((int)((r1 + m) * 255.0), (int)((g1 + m) * 255.0), (int)((b1 + m) * 255.0));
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
    if (strcmp(text, "orange") == 0) return 208;
    if (strcmp(text, "purple") == 0) return 141;
    char *endp = NULL;
    long value = strtol(text, &endp, 10);
    if (endp != NULL && *endp == '\0' && endp != text) return (int)value;
    return fallback;
}

static bool parse_color_rgb_value(const char *text, int *r, int *g, int *b) {
    if (text == NULL || text[0] == '\0') return false;
    if (text[0] == '#') {
        size_t len = strlen(text + 1);
        if (len == 3) {
            char expanded[7] = {text[1], text[1], text[2], text[2], text[3], text[3], '\0'};
            unsigned rgb = (unsigned)strtoul(expanded, NULL, 16);
            *r = (int)((rgb >> 16) & 0xFF);
            *g = (int)((rgb >> 8) & 0xFF);
            *b = (int)(rgb & 0xFF);
            return true;
        }
        if (len == 6) {
            unsigned rgb = (unsigned)strtoul(text + 1, NULL, 16);
            *r = (int)((rgb >> 16) & 0xFF);
            *g = (int)((rgb >> 8) & 0xFF);
            *b = (int)(rgb & 0xFF);
            return true;
        }
        return false;
    }
    if (pi_str_startswith(text, "okhsl(") || pi_str_startswith(text, "oklch(") || pi_str_startswith(text, "hsl(")) {
        const char *p = strchr(text, '(');
        char tmp[128];
        snprintf(tmp, sizeof(tmp), "%s", p + 1);
        for (char *q = tmp; *q != '\0'; ++q) if (*q == '%' || *q == ',' || *q == ')') *q = ' ';
        double h = 0, s = 0, l = 0;
        sscanf(tmp, "%lf %lf %lf", &h, &s, &l);
        if (s > 1.0) s /= 100.0;
        if (l > 1.0) l /= 100.0;
        double c = (1.0 - fabs(2.0 * l - 1.0)) * s;
        double hp = fmod(h < 0 ? h + 360.0 : h, 360.0) / 60.0;
        double x = c * (1.0 - fabs(fmod(hp, 2.0) - 1.0));
        double r1 = 0, g1 = 0, b1 = 0;
        if (hp < 1) { r1 = c; g1 = x; }
        else if (hp < 2) { r1 = x; g1 = c; }
        else if (hp < 3) { g1 = c; b1 = x; }
        else if (hp < 4) { g1 = x; b1 = c; }
        else if (hp < 5) { r1 = x; b1 = c; }
        else { r1 = c; b1 = x; }
        double m = l - c / 2.0;
        *r = (int)((r1 + m) * 255.0);
        *g = (int)((g1 + m) * 255.0);
        *b = (int)((b1 + m) * 255.0);
        return true;
    }
    return false;
}

static bool resolve_theme_color_rgb(const char *text, const pi_json *vars,
                                    int *r, int *g, int *b, int depth) {
    if (text == NULL || text[0] == '\0') return false;
    if (vars != NULL && vars->type == PI_JSON_OBJECT && depth < 8 && !pi_str_startswith(text, "#") &&
        !pi_str_startswith(text, "okhsl(") && !pi_str_startswith(text, "oklch(") && !pi_str_startswith(text, "hsl(")) {
        const char *value = pi_json_value_string(vars, text, NULL);
        if (value != NULL) return resolve_theme_color_rgb(value, vars, r, g, b, depth + 1);
    }
    return parse_color_rgb_value(text, r, g, b);
}

static int resolve_theme_color(const char *text, const pi_json *vars, int fallback, int depth) {
    if (text == NULL || text[0] == '\0') return fallback;
    if (vars != NULL && vars->type == PI_JSON_OBJECT && depth < 8 && !pi_str_startswith(text, "#") &&
        !pi_str_startswith(text, "okhsl(") && !pi_str_startswith(text, "oklch(") && !pi_str_startswith(text, "hsl(")) {
        const char *value = pi_json_value_string(vars, text, NULL);
        if (value != NULL) return resolve_theme_color(value, vars, fallback, depth + 1);
    }
    return parse_color_value(text, fallback);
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
        theme->md_heading = 222;
        theme->md_link = 75;
        theme->md_link_url = 245;
        theme->md_code = 141;
        theme->md_code_block = 114;
        theme->md_code_block_border = 245;
        theme->md_quote = 245;
        theme->md_quote_border = 245;
        theme->md_hr = 245;
        theme->md_list_bullet = 141;
        theme->syntax_comment = 245;
        theme->syntax_keyword = 75;
        theme->syntax_function = 222;
        theme->syntax_variable = 74;
        theme->syntax_string = 185;
        theme->syntax_number = 114;
        theme->syntax_type = 141;
        theme->syntax_operator = 245;
        theme->syntax_punctuation = 245;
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
        theme->md_heading = 136;
        theme->md_link = 25;
        theme->md_link_url = 244;
        theme->md_code = 91;
        theme->md_code_block = 28;
        theme->md_code_block_border = 250;
        theme->md_quote = 244;
        theme->md_quote_border = 250;
        theme->md_hr = 250;
        theme->md_list_bullet = 91;
        theme->syntax_comment = 244;
        theme->syntax_keyword = 25;
        theme->syntax_function = 136;
        theme->syntax_variable = 31;
        theme->syntax_string = 130;
        theme->syntax_number = 28;
        theme->syntax_type = 91;
        theme->syntax_operator = 244;
        theme->syntax_punctuation = 244;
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
    const char *appearance = pi_json_value_string(json, "appearance", NULL);
    if (appearance != NULL && strcmp(appearance, "light") == 0) pi_theme_default(theme, false);
    snprintf(theme->name, sizeof(theme->name), "%s", name);
    pi_json *vars = pi_json_object_get(json, "vars");
    pi_json *colors = pi_json_object_get(json, "colors");
    if (colors == NULL) colors = vars;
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
            {"borderMuted", &theme->border_fg},
            {"background", &theme->background},
            {"code", &theme->code_fg},
            {"mdCode", &theme->code_fg},
            {"userMessage", &theme->user_fg},
            {"userMessageText", &theme->user_fg},
            {"userMessageBg", &theme->accent_bg},
            {"assistantMessage", &theme->assistant_fg},
            {"mdHeading", &theme->md_heading},
            {"mdLink", &theme->md_link},
            {"mdLinkUrl", &theme->md_link_url},
            {"mdCodeBlock", &theme->md_code_block},
            {"mdCodeBlockBorder", &theme->md_code_block_border},
            {"mdQuote", &theme->md_quote},
            {"mdQuoteBorder", &theme->md_quote_border},
            {"mdHr", &theme->md_hr},
            {"mdListBullet", &theme->md_list_bullet},
            {"syntaxComment", &theme->syntax_comment},
            {"syntaxKeyword", &theme->syntax_keyword},
            {"syntaxFunction", &theme->syntax_function},
            {"syntaxVariable", &theme->syntax_variable},
            {"syntaxString", &theme->syntax_string},
            {"syntaxNumber", &theme->syntax_number},
            {"syntaxType", &theme->syntax_type},
            {"syntaxOperator", &theme->syntax_operator},
            {"syntaxPunctuation", &theme->syntax_punctuation},
            {NULL, NULL}
        };
        for (size_t i = 0; map[i].key != NULL; ++i) {
            pi_json *value = pi_json_object_get(colors, map[i].key);
            if (value == NULL) continue;
            if (value->type == PI_JSON_STRING) *map[i].target = resolve_theme_color(value->u.string.ptr, vars, *map[i].target, 0);
            else if (value->type == PI_JSON_INT || value->type == PI_JSON_UINT) *map[i].target = (int)pi_json_value_int(colors, map[i].key, *map[i].target);
        }
        pi_json *md_code = pi_json_object_get(colors, "mdCode");
        if (md_code != NULL) {
            if (md_code->type == PI_JSON_STRING) theme->md_code = resolve_theme_color(md_code->u.string.ptr, vars, theme->md_code, 0);
            else if (md_code->type == PI_JSON_INT || md_code->type == PI_JSON_UINT) theme->md_code = (int)pi_json_value_int(colors, "mdCode", theme->md_code);
        }
        struct { const char *key; int slot; } rgb_map[] = {
            {"accent", PI_THEME_RGB_ACCENT_FG},
            {"text", PI_THEME_RGB_TEXT_FG},
            {"muted", PI_THEME_RGB_MUTED_FG},
            {"dim", PI_THEME_RGB_MUTED_FG},
            {"error", PI_THEME_RGB_ERROR_FG},
            {"success", PI_THEME_RGB_SUCCESS_FG},
            {"warning", PI_THEME_RGB_WARNING_FG},
            {"border", PI_THEME_RGB_BORDER_FG},
            {"borderMuted", PI_THEME_RGB_BORDER_FG},
            {"userMessageBg", PI_THEME_RGB_ACCENT_BG},
            {"mdHeading", PI_THEME_RGB_MD_HEADING},
            {"mdLink", PI_THEME_RGB_MD_LINK},
            {"mdCode", PI_THEME_RGB_MD_CODE},
            {"mdCodeBlock", PI_THEME_RGB_MD_CODE_BLOCK},
            {NULL, -1}
        };
        for (size_t i = 0; rgb_map[i].key != NULL; ++i) {
            pi_json *value = pi_json_object_get(colors, rgb_map[i].key);
            if (value == NULL || value->type != PI_JSON_STRING) continue;
            int cr = 0, cg = 0, cb = 0;
            if (!resolve_theme_color_rgb(value->u.string.ptr, vars, &cr, &cg, &cb, 0)) continue;
            int slot = rgb_map[i].slot;
            if (slot < 0 || slot >= PI_THEME_RGB_COUNT) continue;
            theme->rgb[slot][0] = cr;
            theme->rgb[slot][1] = cg;
            theme->rgb[slot][2] = cb;
            theme->rgb_valid[slot] = true;
            theme->truecolor = true;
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
    if (attrs & 8) { if (!first) pi_buf_append_char(&buf, ';'); pi_buf_append(&buf, "9"); first = false; }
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

static void append_styled_range(pi_buf_t *out, const char *text, size_t len,
                               const pi_theme_t *theme, int fg, int attrs) {
    if (len == 0) return;
    if (fg < 0 && attrs == 0) {
        pi_buf_append_n(out, text, len);
        return;
    }
    char *tmp = pi_strndup(text, len);
    char *styled = pi_style_wrap(tmp, theme, fg, -1, attrs);
    pi_buf_append(out, styled);
    free(styled);
    free(tmp);
}

static bool markdown_is_space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static long find_sequence(const char *text, size_t len, size_t start, const char *seq) {
    size_t sl = strlen(seq);
    if (sl == 0 || start + sl > len) return -1;
    for (size_t i = start; i + sl <= len; ++i) {
        if (memcmp(text + i, seq, sl) == 0) return (long)i;
    }
    return -1;
}

static void inline_render_len(pi_buf_t *out, const char *text, size_t len,
                              const pi_theme_t *theme, int base_fg, int base_attrs) {
    size_t i = 0;
    while (i < len) {
        char c = text[i];
        if (c == '\\' && i + 1 < len && !markdown_is_space(text[i + 1])) {
            append_styled_range(out, text + i + 1, 1, theme, base_fg, base_attrs);
            i += 2;
            continue;
        }
        if (c == '`') {
            size_t run = 1;
            while (i + run < len && text[i + run] == '`') run++;
            char delim[16];
            if (run > sizeof(delim) - 1) run = sizeof(delim) - 1;
            memset(delim, '`', run);
            delim[run] = '\0';
            long close = find_sequence(text, len, i + run, delim);
            if (close >= 0) {
                size_t start = i + run;
                size_t end = (size_t)close;
                append_styled_range(out, text + start, end - start, theme, theme->md_code, 0);
                i = end + run;
                continue;
            }
        }
        if (c == '!' && i + 1 < len && text[i + 1] == '[') {
            long close = find_sequence(text, len, i + 2, "]");
            if (close >= 0 && (size_t)close + 1 < len && text[(size_t)close + 1] == '(') {
                long endpar = find_sequence(text, len, (size_t)close + 2, ")");
                if (endpar >= 0) {
                    inline_render_len(out, text + i + 2, (size_t)close - (i + 2), theme, base_fg, base_attrs);
                    i = (size_t)endpar + 1;
                    continue;
                }
            }
        }
        if (c == '[') {
            long close = find_sequence(text, len, i + 1, "]");
            if (close >= 0 && (size_t)close + 1 < len && text[(size_t)close + 1] == '(') {
                long endpar = find_sequence(text, len, (size_t)close + 2, ")");
                if (endpar >= 0) {
                    const char *label = text + i + 1;
                    size_t label_len = (size_t)close - (i + 1);
                    const char *url = text + (size_t)close + 2;
                    size_t url_len = (size_t)endpar - ((size_t)close + 2);
                    while (url_len > 0 && (url[0] == ' ' || url[0] == '\t')) { url++; url_len--; }
                    inline_render_len(out, label, label_len, theme, theme->md_link, base_attrs | 4);
                    bool same = url_len == label_len && memcmp(url, label, url_len) == 0;
                    if (url_len > 0 && !same) {
                        pi_buf_append_char(out, ' ');
                        char *url_copy = pi_strndup(url, url_len);
                        char *target2 = pi_asprintf("(%s)", url_copy);
                        append_styled_range(out, target2, strlen(target2), theme, theme->md_link_url, 0);
                        free(target2);
                        free(url_copy);
                    }
                    i = (size_t)endpar + 1;
                    continue;
                }
            }
        }
        if (c == '<') {
            long close = find_sequence(text, len, i + 1, ">");
            if (close > (long)(i + 1)) {
                const char *inner = text + i + 1;
                size_t inner_len = (size_t)close - (i + 1);
                bool looks_url = (inner_len >= 7 && strncmp(inner, "http://", 7) == 0) ||
                                 (inner_len >= 8 && strncmp(inner, "https://", 8) == 0) ||
                                 (inner_len >= 7 && strncmp(inner, "mailto:", 7) == 0);
                if (looks_url) {
                    append_styled_range(out, inner, inner_len, theme, theme->md_link, base_attrs | 4);
                    i = (size_t)close + 1;
                    continue;
                }
            }
            if (len > i + 3 && strncmp(text + i, "<!--", 4) == 0) {
                long comment_close = find_sequence(text, len, i + 4, "-->");
                if (comment_close >= 0) { i = (size_t)comment_close + 3; continue; }
            }
        }
        if ((c == '*' || c == '_' || c == '~') && i + 1 < len) {
            bool double_mark = text[i + 1] == c;
            if (double_mark) {
                char delim[3] = {c, c, '\0'};
                long close = find_sequence(text, len, i + 2, delim);
                if (close > (long)(i + 2)) {
                    if (c == '~') {
                        inline_render_len(out, text + i + 2, (size_t)close - (i + 2), theme, base_fg, base_attrs | 8);
                    } else {
                        inline_render_len(out, text + i + 2, (size_t)close - (i + 2), theme, base_fg, base_attrs | 1);
                    }
                    i = (size_t)close + 2;
                    continue;
                }
            } else if (c != '~') {
                if (c == '_' && i > 0 && !markdown_is_space(text[i - 1]) && text[i - 1] != '(') {
                    append_styled_range(out, text + i, 1, theme, base_fg, base_attrs);
                    i++;
                    continue;
                }
                char delim[2] = {c, '\0'};
                long close = find_sequence(text, len, i + 1, delim);
                if (close > (long)(i + 1)) {
                    inline_render_len(out, text + i + 1, (size_t)close - (i + 1), theme, base_fg, base_attrs | 2);
                    i = (size_t)close + 1;
                    continue;
                }
            }
        }
        size_t start = i;
        while (i < len) {
            char ch = text[i];
            if (ch == '\\' || ch == '`' || ch == '[' || ch == '!' || ch == '<' || ch == '*' || ch == '_' || ch == '~') break;
            i++;
        }
        if (i == start) {
            append_styled_range(out, text + i, 1, theme, base_fg, base_attrs);
            i++;
        } else if (base_fg >= 0 || base_attrs != 0) {
            append_styled_range(out, text + start, i - start, theme, base_fg, base_attrs);
        } else {
            pi_buf_append_n(out, text + start, i - start);
        }
    }
}

static int visible_ansi_width(const char *text) {
    int width = 0;
    for (size_t i = 0; text != NULL && text[i] != '\0'; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c == 0x1b) {
            if (text[i + 1] == '[') {
                size_t j = i + 2;
                while (text[j] != '\0' && !(text[j] >= '@' && text[j] <= '~')) j++;
                i = text[j] != '\0' ? j : j - 1;
                continue;
            }
            if (text[i + 1] == ']') {
                size_t j = i + 2;
                while (text[j] != '\0' && text[j] != '\a' && !(text[j] == 0x1b && text[j + 1] == '\\')) j++;
                if (text[j] == 0x1b && text[j + 1] == '\\') j++;
                i = j;
                continue;
            }
        }
        if ((c & 0xC0) != 0x80) width++;
    }
    return width;
}

static void append_padding(pi_buf_t *out, int count) {
    for (int i = 0; i < count; ++i) pi_buf_append_char(out, ' ');
}

static const char *SYNTAX_KEYWORDS =
    "if else for while do switch case default break continue return yield try catch finally throw throws new delete "
    "class struct enum union interface trait impl type typedef typename namespace using package import from export "
    "public private protected static final const let var mut function func fn def lambda async await yield goto "
    "this self super extends implements where as in of is not and or with assert pass raise except global nonlocal "
    "volatile extern inline register sizeof alignof nullptr null nil none true false True False None NULL auto void "
    "fn let match mod pub use crate unsafe trait dyn ref move loop select chan defer go range map make var const "
    "fun val object override open internal sealed data companion init constructor destructor operator virtual friend "
    "template concept requires noexcept decltype constexpr consteval mutable explicit friend export module include "
    "define undef ifdef ifndef endif pragma error warning line";
static const char *SYNTAX_TYPES =
    "int char short long float double void bool boolean byte signed unsigned size_t ssize_t uint8_t uint16_t uint32_t "
    "uint64_t int8_t int16_t int32_t int64_t string str list dict tuple set frozenset bytes bytearray number integer "
    "any unknown never object Array Map Set Promise Record Partial Readonly Date Error RegExp Symbol BigInt usize "
    "isize i8 i16 i32 i64 i128 u8 u16 u32 u64 u128 f32 f64 real complex bool_ string_ vector pair unique_ptr shared_ptr "
    "String Integer Boolean Float Double Object Character Numeric Exception RuntimeException List ArrayList HashMap";

static bool syntax_word_in(const char *list, const char *start, size_t len) {
    const char *p = list;
    while (*p != '\0') {
        while (*p == ' ') p++;
        const char *word = p;
        while (*p != '\0' && *p != ' ') p++;
        size_t wl = (size_t)(p - word);
        if (wl == len && memcmp(word, start, len) == 0) return true;
    }
    return false;
}

static const char *syntax_lang_alias(const char *lang) {
    if (lang == NULL) return NULL;
    while (*lang == ' ') lang++;
    if (*lang == '\0') return NULL;
    if (pi_str_startswith(lang, "js") || pi_str_startswith(lang, "javascript")) return "javascript";
    if (pi_str_startswith(lang, "ts") || pi_str_startswith(lang, "typescript")) return "typescript";
    if (pi_str_startswith(lang, "py") || pi_str_startswith(lang, "python")) return "python";
    if (pi_str_startswith(lang, "sh") || pi_str_startswith(lang, "bash") || pi_str_startswith(lang, "zsh") || pi_str_startswith(lang, "shell")) return "bash";
    if (pi_str_startswith(lang, "c++") || pi_str_startswith(lang, "cpp") || pi_str_startswith(lang, "cc") || pi_str_startswith(lang, "cxx")) return "cpp";
    if (pi_str_startswith(lang, "c#") || pi_str_startswith(lang, "csharp")) return "csharp";
    if (strcmp(lang, "c") == 0 || pi_str_startswith(lang, "c ") || strcmp(lang, "h") == 0) return "c";
    if (pi_str_startswith(lang, "json")) return "json";
    if (pi_str_startswith(lang, "rust") || strcmp(lang, "rs") == 0) return "rust";
    if (pi_str_startswith(lang, "go")) return "go";
    if (pi_str_startswith(lang, "java")) return "java";
    if (pi_str_startswith(lang, "kotlin") || strcmp(lang, "kt") == 0) return "kotlin";
    if (pi_str_startswith(lang, "swift")) return "swift";
    if (pi_str_startswith(lang, "ruby") || strcmp(lang, "rb") == 0) return "ruby";
    if (pi_str_startswith(lang, "php")) return "php";
    if (pi_str_startswith(lang, "perl")) return "perl";
    if (pi_str_startswith(lang, "lua")) return "lua";
    if (pi_str_startswith(lang, "scala")) return "scala";
    if (pi_str_startswith(lang, "dart")) return "dart";
    if (pi_str_startswith(lang, "groovy")) return "groovy";
    if (pi_str_startswith(lang, "nix")) return "nix";
    if (pi_str_startswith(lang, "sql")) return "sql";
    if (pi_str_startswith(lang, "html") || pi_str_startswith(lang, "xml")) return "html";
    if (pi_str_startswith(lang, "css")) return "css";
    if (pi_str_startswith(lang, "yaml") || pi_str_startswith(lang, "yml")) return "yaml";
    if (pi_str_startswith(lang, "toml")) return "toml";
    if (pi_str_startswith(lang, "markdown") || strcmp(lang, "md") == 0) return "markdown";
    if (pi_str_startswith(lang, "dockerfile")) return "dockerfile";
    if (pi_str_startswith(lang, "makefile")) return "makefile";
    if (pi_str_startswith(lang, "cmake")) return "cmake";
    if (pi_str_startswith(lang, "powershell") || strcmp(lang, "ps1") == 0) return "powershell";
    if (pi_str_startswith(lang, "haskell")) return "haskell";
    if (pi_str_startswith(lang, "r")) return "r";
    if (pi_str_startswith(lang, "clojure")) return "clojure";
    if (pi_str_startswith(lang, "elixir")) return "elixir";
    if (pi_str_startswith(lang, "erlang")) return "erlang";
    if (pi_str_startswith(lang, "ocaml")) return "ocaml";
    if (pi_str_startswith(lang, "graphql")) return "graphql";
    if (pi_str_startswith(lang, "protobuf") || strcmp(lang, "proto") == 0) return "protobuf";
    if (pi_str_startswith(lang, "hcl") || strcmp(lang, "tf") == 0) return "hcl";
    if (pi_str_startswith(lang, "vim")) return "vim";
    return NULL;
}

static bool syntax_hash_comment_lang(const char *lang) {
    const char *langs[] = {"python","bash","ruby","perl","yaml","toml","nix","powershell","r","elixir","dockerfile","makefile","cmake","graphql","hcl",NULL};
    for (size_t i = 0; langs[i] != NULL; ++i) if (strcmp(lang, langs[i]) == 0) return true;
    return false;
}

static bool syntax_slash_comment_lang(const char *lang) {
    const char *langs[] = {"javascript","typescript","c","cpp","csharp","json","rust","go","java","kotlin","swift","php","scala","dart","groovy","proto","protobuf",NULL};
    const char *l = strcmp(lang, "protobuf") == 0 ? "proto" : lang;
    for (size_t i = 0; langs[i] != NULL; ++i) if (strcmp(l, langs[i]) == 0) return true;
    return false;
}

char *pi_syntax_highlight(const char *code, const char *lang, const pi_theme_t *theme) {
    pi_theme_t local;
    if (theme == NULL) {
        pi_theme_default(&local, true);
        theme = &local;
    }
    if (code == NULL) return pi_strdup("");
    const char *alias = syntax_lang_alias(lang);
    if (alias == NULL) {
        return pi_style_wrap(code, theme, theme->md_code_block, -1, 0);
    }
    bool hash_comment = syntax_hash_comment_lang(alias);
    bool slash_comment = syntax_slash_comment_lang(alias);
    pi_buf_t out;
    pi_buf_init(&out);
    size_t len = strlen(code);
    size_t i = 0;
    while (i < len) {
        char c = code[i];
        if (c == '\n') { pi_buf_append_char(&out, c); i++; continue; }
        if (c == ' ' || c == '\t' || c == '\r') { pi_buf_append_char(&out, c); i++; continue; }
        if ((slash_comment && c == '/' && i + 1 < len && code[i + 1] == '/') ||
            (hash_comment && c == '#')) {
            size_t start = i;
            while (i < len && code[i] != '\n') i++;
            append_styled_range(&out, code + start, i - start, theme, theme->syntax_comment, 0);
            continue;
        }
        if (slash_comment && c == '/' && i + 1 < len && code[i + 1] == '*') {
            size_t start = i;
            i += 2;
            while (i + 1 < len && !(code[i] == '*' && code[i + 1] == '/')) i++;
            if (i + 1 < len) i += 2; else i = len;
            append_styled_range(&out, code + start, i - start, theme, theme->syntax_comment, 0);
            continue;
        }
        if (c == '<' && i + 3 < len && strncmp(code + i, "<!--", 4) == 0) {
            size_t start = i;
            i += 4;
            while (i + 2 < len && strncmp(code + i, "-->", 3) != 0) i++;
            if (i + 2 < len) i += 3; else i = len;
            append_styled_range(&out, code + start, i - start, theme, theme->syntax_comment, 0);
            continue;
        }
        if ((alias[0] == 'l' && (strcmp(alias, "lua") == 0 || strcmp(alias, "sql") == 0 || strcmp(alias, "haskell") == 0)) &&
            c == '-' && i + 1 < len && code[i + 1] == '-') {
            size_t start = i;
            while (i < len && code[i] != '\n') i++;
            append_styled_range(&out, code + start, i - start, theme, theme->syntax_comment, 0);
            continue;
        }
        if (c == '"' || c == '\'' || (c == '`' && (strcmp(alias, "javascript") == 0 || strcmp(alias, "typescript") == 0 || strcmp(alias, "go") == 0))) {
            char quote = c;
            size_t start = i++;
            if (quote == '"' && i + 1 < len && code[i] == '"' && (strcmp(alias, "python") == 0 || strcmp(alias, "kotlin") == 0 || strcmp(alias, "scala") == 0)) {
                i++;
                while (i + 1 < len && !(code[i] == '"' && code[i + 1] == '"')) {
                    if (code[i] == '\\' && i + 1 < len) i++;
                    i++;
                }
                if (i + 1 < len) i += 2;
            } else {
                while (i < len && code[i] != quote) {
                    if (code[i] == '\\' && i + 1 < len) i++;
                    i++;
                }
                if (i < len) i++;
            }
            append_styled_range(&out, code + start, i - start, theme, theme->syntax_string, 0);
            continue;
        }
        if ((c >= '0' && c <= '9') || (c == '.' && i + 1 < len && code[i + 1] >= '0' && code[i + 1] <= '9')) {
            size_t start = i;
            if (c == '0' && i + 1 < len && (code[i + 1] == 'x' || code[i + 1] == 'X' || code[i + 1] == 'b' || code[i + 1] == 'B' || code[i + 1] == 'o' || code[i + 1] == 'O')) {
                i += 2;
                while (i < len && ((code[i] >= '0' && code[i] <= '9') || (code[i] >= 'a' && code[i] <= 'f') || (code[i] >= 'A' && code[i] <= 'F') || code[i] == '_')) i++;
            } else {
                while (i < len && ((code[i] >= '0' && code[i] <= '9') || code[i] == '.' || code[i] == '_')) i++;
                if (i < len && (code[i] == 'e' || code[i] == 'E')) {
                    i++;
                    if (i < len && (code[i] == '+' || code[i] == '-')) i++;
                    while (i < len && code[i] >= '0' && code[i] <= '9') i++;
                }
                if (i < len && (code[i] == 'u' || code[i] == 'U' || code[i] == 'l' || code[i] == 'L' || code[i] == 'f' || code[i] == 'F')) i++;
            }
            append_styled_range(&out, code + start, i - start, theme, theme->syntax_number, 0);
            continue;
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$') {
            size_t start = i;
            while (i < len && ((code[i] >= 'a' && code[i] <= 'z') || (code[i] >= 'A' && code[i] <= 'Z') || (code[i] >= '0' && code[i] <= '9') || code[i] == '_' || code[i] == '$')) i++;
            size_t wl = i - start;
            int fg = theme->text_fg;
            if (syntax_word_in(SYNTAX_KEYWORDS, code + start, wl)) fg = theme->syntax_keyword;
            else if (syntax_word_in(SYNTAX_TYPES, code + start, wl)) fg = theme->syntax_type;
            else {
                size_t j = i;
                while (j < len && (code[j] == ' ' || code[j] == '\t')) j++;
                if (j < len && code[j] == '(') fg = theme->syntax_function;
                else if (code[start] >= 'A' && code[start] <= 'Z') fg = theme->syntax_type;
                else {
                    if (start > 0 && code[start - 1] == '@') fg = theme->syntax_variable;
                }
            }
            append_styled_range(&out, code + start, wl, theme, fg, 0);
            continue;
        }
        if (strchr("+-*/%=<>!&|^~?:", c) != NULL) {
            append_styled_range(&out, code + i, 1, theme, theme->syntax_operator, 0);
            i++;
            continue;
        }
        if (strchr("(){}[];,." , c) != NULL) {
            append_styled_range(&out, code + i, 1, theme, theme->syntax_punctuation, 0);
            i++;
            continue;
        }
        append_styled_range(&out, code + i, 1, theme, theme->text_fg, 0);
        i++;
    }
    return pi_buf_steal(&out);
}

static void markdown_append_blank(pi_buf_t *out, bool *last_blank) {
    if (!*last_blank) {
        pi_buf_append_char(out, '\n');
        *last_blank = true;
    }
}

static void markdown_append_line(pi_buf_t *out, bool *last_blank) {
    pi_buf_append_char(out, '\n');
    *last_blank = false;
}

static bool md_line_blank(const char *line) {
    while (*line == ' ' || *line == '\t' || *line == '\r') line++;
    return *line == '\0';
}

static bool md_list_marker(const char *line, size_t *indent_out, const char **content_out, char *marker_out, size_t marker_cap) {
    size_t indent = 0;
    while (line[indent] == ' ') indent++;
    const char *p = line + indent;
    if ((p[0] == '-' || p[0] == '*' || p[0] == '+') && (p[1] == ' ' || p[1] == '\t')) {
        if (indent_out) *indent_out = indent;
        if (content_out) *content_out = p + 2;
        snprintf(marker_out, marker_cap, "%s ", (char[]){p[0], '\0'});
        return true;
    }
    if (p[0] >= '0' && p[0] <= '9') {
        const char *q = p;
        while (*q >= '0' && *q <= '9') q++;
        if ((*q == '.' || *q == ')') && (q[1] == ' ' || q[1] == '\t')) {
            if (indent_out) *indent_out = indent;
            if (content_out) *content_out = q + 2;
            snprintf(marker_out, marker_cap, "%.*s ", (int)(q - p + 1), p);
            return true;
        }
    }
    return false;
}

static bool md_table_delimiter(const char *line) {
    bool has_pipe = strchr(line, '|') != NULL;
    bool has_dash = false;
    for (const char *p = line; *p != '\0'; ++p) {
        if (*p == '-') has_dash = true;
        else if (*p != '|' && *p != ':' && *p != ' ' && *p != '\t' && *p != '\r') return false;
    }
    return has_dash && (has_pipe || strchr(line, '|') != NULL);
}

static int md_split_table_row(const char *line, char ***cells_out) {
    const char *start = line;
    const char *end = line + strlen(line);
    while (start < end && (*start == ' ' || *start == '\t')) start++;
    while (end > start && (end[-1] == '\r' || end[-1] == '\n' || end[-1] == ' ' || end[-1] == '\t')) end--;
    if (start < end && *start == '|') start++;
    if (end > start && end[-1] == '|') end--;
    char **cells = NULL;
    int count = 0;
    const char *p = start;
    for (;;) {
        const char *sep = p;
        while (sep < end && *sep != '|') sep++;
        const char *cs = p;
        const char *ce = sep;
        while (cs < ce && (*cs == ' ' || *cs == '\t')) cs++;
        while (ce > cs && (ce[-1] == ' ' || ce[-1] == '\t')) ce--;
        cells = pi_realloc(cells, (size_t)(count + 1) * sizeof(char *));
        cells[count++] = pi_strndup(cs, (size_t)(ce - cs));
        if (sep >= end) break;
        p = sep + 1;
    }
    *cells_out = cells;
    return count;
}

static char *md_render_inline_alloc(const char *text, const pi_theme_t *theme, int base_fg, int base_attrs) {
    pi_buf_t buf;
    pi_buf_init(&buf);
    inline_render_len(&buf, text, strlen(text), theme, base_fg, base_attrs);
    return pi_buf_steal(&buf);
}

static void md_render_table(pi_buf_t *out, bool *last_blank, char **lines, size_t line_count, size_t start,
                            const pi_theme_t *theme, int width) {
    char **header = NULL;
    int cols = md_split_table_row(lines[start], &header);
    size_t row_start = start + 2;
    size_t row_end = row_start;
    while (row_end < line_count && strchr(lines[row_end], '|') != NULL && !md_line_blank(lines[row_end]) && !md_table_delimiter(lines[row_end])) row_end++;
    int rows = (int)(row_end - row_start);
    char ***rendered = pi_malloc((size_t)(rows + 1) * sizeof(char **));
    int *counts = pi_malloc((size_t)(rows + 1) * sizeof(int));
    for (int r = 0; r < rows + 1; ++r) rendered[r] = pi_malloc((size_t)cols * sizeof(char *));
    for (int r = 0; r < rows + 1; ++r) {
        char **cells = r == 0 ? header : NULL;
        int n = r == 0 ? cols : md_split_table_row(lines[row_start + (size_t)r - 1], &cells);
        counts[r] = n;
        for (int c = 0; c < cols; ++c) {
            const char *cell = c < n ? cells[c] : "";
            rendered[r][c] = md_render_inline_alloc(cell, theme, -1, 0);
        }
        if (r > 0) {
            for (int c = 0; c < n; ++c) free(cells[c]);
            free(cells);
        }
    }
    int *widths = pi_malloc((size_t)cols * sizeof(int));
    for (int c = 0; c < cols; ++c) widths[c] = 1;
    for (int r = 0; r < rows + 1; ++r) {
        for (int c = 0; c < cols; ++c) {
            int w = visible_ansi_width(rendered[r][c]);
            if (w > widths[c]) widths[c] = w;
        }
    }
    int border_overhead = 3 * cols + 1;
    int total = border_overhead;
    for (int c = 0; c < cols; ++c) total += widths[c];
    while (total > width) {
        int widest = 0;
        for (int c = 1; c < cols; ++c) if (widths[c] > widths[widest]) widest = c;
        if (widths[widest] <= 1) break;
        widths[widest]--;
        total--;
    }
    pi_buf_t line;
    pi_buf_init(&line);
    pi_buf_append(&line, "┌─");
    for (int c = 0; c < cols; ++c) {
        for (int k = 0; k < widths[c]; ++k) pi_buf_append(&line, "─");
        pi_buf_append(&line, c + 1 < cols ? "─┬─" : "─┐");
    }
    pi_buf_append(out, pi_buf_cstr(&line));
    markdown_append_line(out, last_blank);
    pi_buf_reset(&line);
    for (int r = 0; r < rows + 1; ++r) {
        pi_buf_reset(&line);
        pi_buf_append(&line, "│ ");
        for (int c = 0; c < cols; ++c) {
            int w = visible_ansi_width(rendered[r][c]);
            if (w > widths[c]) {
                /* Truncate visible cells for narrow tables: keep whole rendered string when possible. */
                pi_buf_append(&line, rendered[r][c]);
            } else {
                if (r == 0) {
                    pi_buf_t padded;
                    pi_buf_init(&padded);
                    pi_buf_append(&padded, rendered[r][c]);
                    append_padding(&padded, widths[c] - w);
                    char *bold = pi_style_wrap(pi_buf_cstr(&padded), theme, -1, -1, 1);
                    pi_buf_append(&line, bold);
                    free(bold);
                    pi_buf_free(&padded);
                } else {
                    pi_buf_append(&line, rendered[r][c]);
                    append_padding(&line, widths[c] - w);
                }
            }
            pi_buf_append(&line, c + 1 < cols ? " │ " : " │");
        }
        pi_buf_append(out, pi_buf_cstr(&line));
        markdown_append_line(out, last_blank);
        if (r == 0) {
            pi_buf_reset(&line);
            pi_buf_append(&line, "├─");
            for (int c = 0; c < cols; ++c) {
                for (int k = 0; k < widths[c]; ++k) pi_buf_append(&line, "─");
                pi_buf_append(&line, c + 1 < cols ? "─┼─" : "─┤");
            }
            pi_buf_append(out, pi_buf_cstr(&line));
            markdown_append_line(out, last_blank);
        } else if (r < rows) {
            pi_buf_reset(&line);
            pi_buf_append(&line, "├─");
            for (int c = 0; c < cols; ++c) {
                for (int k = 0; k < widths[c]; ++k) pi_buf_append(&line, "─");
                pi_buf_append(&line, c + 1 < cols ? "─┼─" : "─┤");
            }
            pi_buf_append(out, pi_buf_cstr(&line));
            markdown_append_line(out, last_blank);
        }
    }
    pi_buf_reset(&line);
    pi_buf_append(&line, "└─");
    for (int c = 0; c < cols; ++c) {
        for (int k = 0; k < widths[c]; ++k) pi_buf_append(&line, "─");
        pi_buf_append(&line, c + 1 < cols ? "─┴─" : "─┘");
    }
    pi_buf_append(out, pi_buf_cstr(&line));
    markdown_append_line(out, last_blank);
    pi_buf_free(&line);
    for (int r = 0; r < rows + 1; ++r) {
        for (int c = 0; c < cols; ++c) free(rendered[r][c]);
        free(rendered[r]);
    }
    free(rendered);
    free(counts);
    for (int c = 0; c < cols; ++c) free(header[c]);
    free(header);
    free(widths);
    if (row_end < line_count && !md_line_blank(lines[row_end])) markdown_append_blank(out, last_blank);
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
    pi_strlist_t lines = pi_str_split(markdown, "\n");
    bool last_blank = true;
    size_t li = 0;
    while (li < lines.count) {
        const char *line = lines.items[li];
        if (md_line_blank(line)) {
            markdown_append_blank(&out, &last_blank);
            li++;
            continue;
        }
        const char *trimmed = line;
        while (*trimmed == ' ' || *trimmed == '\t') trimmed++;
        if (pi_str_startswith(trimmed, "```") || pi_str_startswith(trimmed, "~~~")) {
            char fence = trimmed[0];
            size_t flen = 0;
            while (trimmed[flen] == fence) flen++;
            char lang[64];
            snprintf(lang, sizeof(lang), "%s", trimmed + flen);
            char *tl = pi_str_trim(lang);
            memmove(lang, tl, strlen(tl) + 1);
            size_t code_start = ++li;
            while (li < lines.count) {
                const char *cl = lines.items[li];
                while (*cl == ' ') cl++;
                size_t run = 0;
                while (cl[run] == fence) run++;
                const char *rest = cl + run;
                while (*rest == ' ' || *rest == '\t' || *rest == '\r') rest++;
                if (run >= flen && *rest == '\0') break;
                li++;
            }
            size_t code_end = li;
            if (li < lines.count) li++;
            pi_buf_t fence_line;
            pi_buf_init(&fence_line);
            pi_buf_appendf(&fence_line, "%s%s", flen >= 3 ? "```" : "~~~", lang);
            append_styled_range(&out, pi_buf_cstr(&fence_line), fence_line.len, theme, theme->md_code_block_border, 0);
            markdown_append_line(&out, &last_blank);
            bool any_line = false;
            for (size_t c = code_start; c < code_end; ++c) {
                any_line = true;
                pi_buf_append(&out, "  ");
                if (syntax_lang_alias(lang) == NULL) {
                    append_styled_range(&out, lines.items[c], strlen(lines.items[c]), theme, theme->md_code_block, 0);
                } else {
                    char *hl = pi_syntax_highlight(lines.items[c], lang, theme);
                    pi_buf_append(&out, hl);
                    free(hl);
                }
                markdown_append_line(&out, &last_blank);
            }
            if (!any_line) {
                pi_buf_append(&out, "  ");
                markdown_append_line(&out, &last_blank);
            }
            append_styled_range(&out, flen >= 3 ? "```" : "~~~", flen >= 3 ? 3 : 3, theme, theme->md_code_block_border, 0);
            markdown_append_line(&out, &last_blank);
            if (li < lines.count && !md_line_blank(lines.items[li])) markdown_append_blank(&out, &last_blank);
            pi_buf_free(&fence_line);
            continue;
        }
        if (trimmed[0] == '#') {
            size_t level = 0;
            while (trimmed[level] == '#') level++;
            if (level >= 1 && level <= 6 && (trimmed[level] == ' ' || trimmed[level] == '\t' || trimmed[level] == '\0')) {
                const char *text = trimmed + level;
                while (*text == ' ' || *text == '\t') text++;
                char *copy = pi_strdup(text);
                size_t clen = strlen(copy);
                while (clen > 0 && (copy[clen - 1] == '#' || copy[clen - 1] == ' ')) copy[--clen] = '\0';
                int attrs = 1 | (level == 1 ? 4 : 0);
                pi_buf_t hbuf;
                pi_buf_init(&hbuf);
                if (level >= 3) {
                    char prefix[8];
                    snprintf(prefix, sizeof(prefix), "%s ", level == 3 ? "###" : level == 4 ? "####" : level == 5 ? "#####" : "######");
                    append_styled_range(&hbuf, prefix, strlen(prefix), theme, theme->md_heading, attrs);
                }
                pi_buf_t content;
                pi_buf_init(&content);
                inline_render_len(&content, copy, clen, theme, theme->md_heading, attrs);
                pi_buf_append(&hbuf, pi_buf_cstr(&content));
                pi_buf_free(&content);
                pi_buf_append(&out, pi_buf_cstr(&hbuf));
                pi_buf_free(&hbuf);
                markdown_append_line(&out, &last_blank);
                li++;
                if (li < lines.count && !md_line_blank(lines.items[li])) markdown_append_blank(&out, &last_blank);
                free(copy);
                continue;
            }
        }
        {
            bool hr = false;
            if (strlen(trimmed) >= 3) {
                char ch = trimmed[0];
                if (ch == '-' || ch == '*' || ch == '_') {
                    hr = true;
                    int count = 0;
                    for (const char *p = trimmed; *p != '\0'; ++p) {
                        if (*p == ch) count++;
                        else if (*p != ' ' && *p != '\t' && *p != '\r') { hr = false; break; }
                    }
                    if (count < 3) hr = false;
                }
            }
            if (hr) {
                int n = width < 80 ? width : 80;
                char *rule = pi_malloc((size_t)n * 3 + 1);
                rule[0] = '\0';
                for (int k = 0; k < n; ++k) strcat(rule, "─");
                append_styled_range(&out, rule, strlen(rule), theme, theme->md_hr, 0);
                free(rule);
                markdown_append_line(&out, &last_blank);
                li++;
                if (li < lines.count && !md_line_blank(lines.items[li])) markdown_append_blank(&out, &last_blank);
                continue;
            }
        }
        if (trimmed[0] == '>') {
            const char *text = trimmed + 1;
            if (*text == ' ') text++;
            append_styled_range(&out, "│ ", strlen("│ "), theme, theme->md_quote_border, 0);
            inline_render_len(&out, text, strlen(text), theme, theme->md_quote, 2);
            markdown_append_line(&out, &last_blank);
            li++;
            if (li >= lines.count || md_line_blank(lines.items[li]) || lines.items[li][0] != '>') {
                if (li < lines.count && !md_line_blank(lines.items[li])) markdown_append_blank(&out, &last_blank);
            }
            continue;
        }
        {
            size_t indent = 0;
            const char *content = NULL;
            char marker[32];
            if (md_list_marker(line, &indent, &content, marker, sizeof(marker))) {
                while (li < lines.count) {
                    const char *ll = lines.items[li];
                    size_t li_indent = 0;
                    const char *lcontent = NULL;
                    char lmarker[32];
                    if (!md_list_marker(ll, &li_indent, &lcontent, lmarker, sizeof(lmarker))) break;
                    size_t depth = li_indent / 2;
                    for (size_t d = 0; d < depth; ++d) pi_buf_append(&out, "    ");
                    const char *after = lcontent;
                    char task[8] = "";
                    if (after[0] == '[' && (after[1] == ' ' || after[1] == 'x' || after[1] == 'X') && after[2] == ']' && (after[3] == ' ' || after[3] == '\t')) {
                        snprintf(task, sizeof(task), "[%c] ", after[1] == ' ' ? ' ' : 'x');
                        after += 4;
                    }
                    char full_marker[48];
                    snprintf(full_marker, sizeof(full_marker), "%s%s", lmarker, task);
                    append_styled_range(&out, full_marker, strlen(full_marker), theme, theme->md_list_bullet, 0);
                    inline_render_len(&out, after, strlen(after), theme, -1, 0);
                    markdown_append_line(&out, &last_blank);
                    li++;
                }
                continue;
            }
        }
        if (strchr(line, '|') != NULL && li + 1 < lines.count && md_table_delimiter(lines.items[li + 1])) {
            md_render_table(&out, &last_blank, lines.items, lines.count, li, theme, width);
            while (li < lines.count && strchr(lines.items[li], '|') != NULL && !md_line_blank(lines.items[li])) li++;
            continue;
        }
        {
            pi_buf_t para;
            pi_buf_init(&para);
            bool first = true;
            size_t start_li = li;
            while (li < lines.count && !md_line_blank(lines.items[li])) {
                const char *pl = lines.items[li];
                const char *trimmed_pl = pl;
                while (*trimmed_pl == ' ' || *trimmed_pl == '\t') trimmed_pl++;
                if (li > start_li) {
                    if (pi_str_startswith(trimmed_pl, "```") || pi_str_startswith(trimmed_pl, "~~~") ||
                        trimmed_pl[0] == '#' || trimmed_pl[0] == '>') break;
                    size_t pi2 = 0; const char *pc = NULL; char pm[32];
                    if (md_list_marker(pl, &pi2, &pc, pm, sizeof(pm))) break;
                    if (strchr(pl, '|') != NULL && li + 1 < lines.count && md_table_delimiter(lines.items[li + 1])) break;
                }
                if (!first) pi_buf_append_char(&para, ' ');
                size_t plen = strlen(trimmed_pl);
                bool hard_break = plen >= 2 && trimmed_pl[plen - 1] == ' ' && trimmed_pl[plen - 2] == ' ';
                while (plen > 0 && (trimmed_pl[plen - 1] == ' ' || trimmed_pl[plen - 1] == '\t' || trimmed_pl[plen - 1] == '\r')) plen--;
                pi_buf_append_n(&para, trimmed_pl, plen);
                first = false;
                li++;
                if (hard_break) { pi_buf_append_char(&para, '\n'); first = true; }
            }
            inline_render_len(&out, pi_buf_cstr(&para), para.len, theme, -1, 0);
            pi_buf_free(&para);
            markdown_append_line(&out, &last_blank);
            if (li < lines.count && !md_line_blank(lines.items[li])) {
                size_t ni = 0; const char *nc = NULL; char nm[32];
                if (!md_list_marker(lines.items[li], &ni, &nc, nm, sizeof(nm))) {
                    markdown_append_blank(&out, &last_blank);
                }
            }
        }
    }
    pi_strlist_free(&lines);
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

void pi_editor_replace_range(pi_editor_t *editor, size_t row, size_t start,
                             size_t end, const char *text) {
    if (editor == NULL || row >= editor->line_count) return;
    char *line = editor->lines[row];
    size_t len = strlen(line);
    if (start > len) start = len;
    if (end > len) end = len;
    if (end < start) end = start;
    if (text == NULL) text = "";
    size_t text_len = strlen(text);
    char *next = pi_malloc(len - (end - start) + text_len + 1);
    memcpy(next, line, start);
    memcpy(next + start, text, text_len);
    memcpy(next + start + text_len, line + end, len - end + 1);
    free(line);
    editor->lines[row] = next;
    editor->row = row;
    editor->col = start + text_len;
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

static size_t word_boundary_forward(const char *text, size_t len, size_t pos) {
    if (pos > len) pos = len;
    while (pos < len && isspace((unsigned char)text[pos])) pos++;
    while (pos < len && !isspace((unsigned char)text[pos])) pos++;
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
            if (key->shift) return pi_editor_handle_key(editor, &(pi_key_event_t){.type = PI_KEY_SHIFT_ENTER});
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
            if (editor->col < current_len && key->alt) {
                size_t next = word_boundary_forward(editor->lines[editor->row], current_len, editor->col);
                line_delete(&editor->lines[editor->row], &current_len, editor->col, next);
            }
            else if (editor->col < current_len) {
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
            if (key->alt && editor->col > 0) {
                editor->col = word_boundary_backward(editor->lines[editor->row], editor->col);
            }
            else if (editor->col > 0) editor->col = utf8_prev_boundary(editor->lines[editor->row], editor->col);
            else if (editor->row > 0) {
                editor->row--;
                editor->col = strlen(editor->lines[editor->row]);
            }
            return true;
        case PI_KEY_RIGHT:
            if (key->alt && editor->col < current_len) {
                editor->col = word_boundary_forward(editor->lines[editor->row], current_len, editor->col);
            }
            else if (editor->col < current_len) editor->col = utf8_next_boundary(editor->lines[editor->row], current_len, editor->col);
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
