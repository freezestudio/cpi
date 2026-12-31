#ifndef PI_TUI_H
#define PI_TUI_H

#include <stdbool.h>
#include <stddef.h>

#include "base/json.h"
#include "tui/pi_fuzzy.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    PI_KEY_NONE = 0,
    PI_KEY_CTRL_A = 1,
    PI_KEY_CTRL_C = 3,
    PI_KEY_CTRL_D = 4,
    PI_KEY_CTRL_E = 5,
    PI_KEY_CTRL_F = 6,
    PI_KEY_CTRL_G = 7,
    PI_KEY_CTRL_J = 10,
    PI_KEY_CTRL_K = 11,
    PI_KEY_CTRL_L = 12,
    PI_KEY_CTRL_N = 14,
    PI_KEY_CTRL_O = 15,
    PI_KEY_CTRL_P = 16,
    PI_KEY_CTRL_Q = 17,
    PI_KEY_CTRL_R = 18,
    PI_KEY_CTRL_S = 19,
    PI_KEY_CTRL_T = 20,
    PI_KEY_CTRL_U = 21,
    PI_KEY_CTRL_V = 22,
    PI_KEY_CTRL_W = 23,
    PI_KEY_CTRL_X = 24,
    PI_KEY_CTRL_Y = 25,
    PI_KEY_CTRL_Z = 26,
    PI_KEY_CHAR = 1000,
    PI_KEY_ENTER,
    PI_KEY_BACKSPACE,
    PI_KEY_DELETE,
    PI_KEY_TAB,
    PI_KEY_ESCAPE,
    PI_KEY_UP,
    PI_KEY_DOWN,
    PI_KEY_LEFT,
    PI_KEY_RIGHT,
    PI_KEY_HOME,
    PI_KEY_END,
    PI_KEY_PAGE_UP,
    PI_KEY_PAGE_DOWN,
    PI_KEY_INSERT,
    PI_KEY_SHIFT_ENTER,
    PI_KEY_ALT_ENTER,
    PI_KEY_MOUSE,
    PI_KEY_UNKNOWN
} pi_key_type_t;

typedef struct pi_key_event {
    pi_key_type_t type;
    char text[8];
    size_t text_len;
    bool ctrl;
    bool alt;
    bool shift;
    bool super;
    bool mouse_release;
    bool mouse_wheel;
    bool mouse_motion;
    int mouse_button;
    int mouse_x;
    int mouse_y;
    int wheel_delta;
} pi_key_event_t;

typedef struct pi_terminal {
    int input_fd;
    int output_fd;
    bool raw_enabled;
    bool fullscreen;
    int width;
    int height;
    void *saved_termios;
    bool active;
    char pending[4096];
    size_t pending_len;
} pi_terminal_t;

int pi_terminal_open(pi_terminal_t *terminal, bool fullscreen);
void pi_terminal_close(pi_terminal_t *terminal);
void pi_terminal_update_size(pi_terminal_t *terminal);
void pi_terminal_write(const pi_terminal_t *terminal, const char *text);
void pi_terminal_write_n(const pi_terminal_t *terminal, const char *text, size_t len);
int pi_terminal_read_keys(pi_terminal_t *terminal, int timeout_ms,
                          pi_key_event_t *events, size_t max_events);
bool pi_terminal_query_background_color(pi_terminal_t *terminal,
                                        int *r, int *g, int *b, int timeout_ms);
bool pi_terminal_parse_color_response(const char *data, size_t len,
                                      int *r, int *g, int *b);
size_t pi_key_parse(const char *data, size_t len, pi_key_event_t *events, size_t max_events, size_t *consumed);
const char *pi_key_name(pi_key_type_t type);

typedef struct pi_screen {
    int width;
    int height;
    char **lines;
    char **previous;
    int cursor_x;
    int cursor_y;
    bool cursor_visible;
    bool force_redraw;
    bool fullscreen;
    pi_terminal_t *terminal;
} pi_screen_t;

int pi_screen_init(pi_screen_t *screen, pi_terminal_t *terminal);
void pi_screen_free(pi_screen_t *screen);
void pi_screen_resize(pi_screen_t *screen, int width, int height);
void pi_screen_clear(pi_screen_t *screen);
void pi_screen_set_line(pi_screen_t *screen, int row, const char *text);
void pi_screen_set_cursor(pi_screen_t *screen, int x, int y, bool visible);
int pi_screen_flush(pi_screen_t *screen);
void pi_screen_append_history(pi_screen_t *screen, const char *text);

enum {
    PI_THEME_RGB_ACCENT_FG = 0,
    PI_THEME_RGB_ACCENT_BG,
    PI_THEME_RGB_TEXT_FG,
    PI_THEME_RGB_MUTED_FG,
    PI_THEME_RGB_ERROR_FG,
    PI_THEME_RGB_SUCCESS_FG,
    PI_THEME_RGB_WARNING_FG,
    PI_THEME_RGB_BORDER_FG,
    PI_THEME_RGB_MD_HEADING,
    PI_THEME_RGB_MD_LINK,
    PI_THEME_RGB_MD_CODE,
    PI_THEME_RGB_MD_CODE_BLOCK,
    PI_THEME_RGB_COUNT
};

typedef struct pi_theme {
    char name[64];
    int accent_fg;
    int accent_bg;
    int text_fg;
    int muted_fg;
    int error_fg;
    int success_fg;
    int warning_fg;
    int border_fg;
    int background;
    int code_fg;
    int code_bg;
    int user_fg;
    int assistant_fg;
    int md_heading;
    int md_link;
    int md_link_url;
    int md_code;
    int md_code_block;
    int md_code_block_border;
    int md_quote;
    int md_quote_border;
    int md_hr;
    int md_list_bullet;
    int syntax_comment;
    int syntax_keyword;
    int syntax_function;
    int syntax_variable;
    int syntax_string;
    int syntax_number;
    int syntax_type;
    int syntax_operator;
    int syntax_punctuation;
    bool truecolor;
    bool rgb_valid[PI_THEME_RGB_COUNT];
    int rgb[PI_THEME_RGB_COUNT][3];
} pi_theme_t;

void pi_theme_default(pi_theme_t *theme, bool dark);
int pi_theme_load(pi_theme_t *theme, const char *path);
char *pi_style_wrap(const char *text, const pi_theme_t *theme, int fg, int bg, int attrs);
char *pi_markdown_render(const char *markdown, int width, const pi_theme_t *theme);
char *pi_syntax_highlight(const char *code, const char *lang, const pi_theme_t *theme);

typedef struct pi_input {
    char *text;
    size_t len;
    size_t cap;
    size_t cursor;
    size_t scroll;
    size_t max_length;
    char placeholder[128];
    bool submitted;
    bool cancelled;
} pi_input_t;

void pi_input_init(pi_input_t *input);
void pi_input_free(pi_input_t *input);
void pi_input_set_text(pi_input_t *input, const char *text);
bool pi_input_handle_key(pi_input_t *input, const pi_key_event_t *key);
char *pi_input_render(const pi_input_t *input, int width, bool focused, const pi_theme_t *theme);

typedef struct pi_editor {
    char **lines;
    size_t line_count;
    size_t line_cap;
    size_t row;
    size_t col;
    size_t scroll;
    int width;
    int max_height;
    bool submitted;
    bool cancelled;
    char **history;
    size_t history_count;
    size_t history_cap;
    size_t history_index;
} pi_editor_t;

void pi_editor_init(pi_editor_t *editor);
void pi_editor_free(pi_editor_t *editor);
void pi_editor_set_text(pi_editor_t *editor, const char *text);
char *pi_editor_get_text(const pi_editor_t *editor);
bool pi_editor_handle_key(pi_editor_t *editor, const pi_key_event_t *key);
void pi_editor_replace_range(pi_editor_t *editor, size_t row, size_t start,
                             size_t end, const char *text);
char *pi_editor_render(const pi_editor_t *editor, const pi_theme_t *theme);
void pi_editor_push_history(pi_editor_t *editor);

typedef struct pi_select_item {
    char *label;
    char *description;
    char *value;
} pi_select_item_t;

typedef struct pi_select_list {
    pi_select_item_t *items;
    size_t count;
    size_t cap;
    size_t selected;
    size_t scroll;
    int max_visible;
    char filter[256];
    bool filtering;
    int *filtered;
    size_t filtered_count;
} pi_select_list_t;

void pi_select_list_init(pi_select_list_t *list);
void pi_select_list_free(pi_select_list_t *list);
void pi_select_list_add(pi_select_list_t *list, const char *label, const char *description, const char *value);
void pi_select_list_apply_filter(pi_select_list_t *list);
bool pi_select_list_handle_key(pi_select_list_t *list, const pi_key_event_t *key);
char *pi_select_list_render(const pi_select_list_t *list, const pi_theme_t *theme);
const pi_select_item_t *pi_select_list_selected(const pi_select_list_t *list);

typedef struct pi_scroll_view {
    char **lines;
    size_t count;
    size_t cap;
    size_t offset;
    int height;
    bool follow;
} pi_scroll_view_t;

void pi_scroll_view_init(pi_scroll_view_t *view);
void pi_scroll_view_free(pi_scroll_view_t *view);
void pi_scroll_view_add_line(pi_scroll_view_t *view, const char *line);
void pi_scroll_view_scroll(pi_scroll_view_t *view, int delta);
char *pi_scroll_view_render(const pi_scroll_view_t *view, int width);

char *pi_loader_frame(size_t frame, const char *label);

#ifdef __cplusplus
}
#endif

#endif
