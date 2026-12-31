#if !defined(_WIN32)
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "coding_agent.h"
#include "base/pi_util.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ------------------------------------------------------------------ */
/* ANSI styling                                                        */
/* ------------------------------------------------------------------ */

typedef struct tui_color {
    int r, g, b;
    int c256;
} tui_color_t;

typedef struct tui_palette {
    tui_color_t text;
    tui_color_t muted;
    tui_color_t dim;
    tui_color_t accent;
    tui_color_t border;
    tui_color_t success;
    tui_color_t error;
    tui_color_t warning;
    tui_color_t coral;
    tui_color_t yellow;
    tui_color_t blue;
    tui_color_t green;
    tui_color_t violet;
    tui_color_t user_bg;
} tui_palette_t;

static const tui_palette_t TUI_DARK_PALETTE = {
    {224, 225, 231, 252}, {158, 161, 173, 245}, {112, 115, 131, 241},
    {199, 143, 222, 177}, {121, 125, 143, 243}, {124, 219, 176, 114},
    {228, 142, 126, 209}, {216, 215, 116, 185}, {228, 138, 122, 210},
    {234, 182, 93, 221}, {127, 155, 224, 111}, {124, 219, 176, 114},
    {201, 143, 226, 177}, {42, 53, 90, 60}
};

static const tui_palette_t TUI_LIGHT_PALETTE = {
    {59, 63, 65, 237}, {103, 113, 118, 242}, {135, 144, 149, 245},
    {116, 89, 180, 97}, {61, 142, 179, 67}, {51, 126, 88, 65},
    {200, 37, 61, 161}, {143, 104, 2, 94}, {200, 90, 80, 167},
    {143, 104, 2, 94}, {47, 120, 153, 30}, {51, 126, 88, 65},
    {116, 89, 180, 97}, {223, 231, 236, 254}
};

static tui_palette_t TUI_PALETTE = {
    {224, 225, 231, 252}, {158, 161, 173, 245}, {112, 115, 131, 241},
    {199, 143, 222, 177}, {121, 125, 143, 243}, {124, 219, 176, 114},
    {228, 142, 126, 209}, {216, 215, 116, 185}, {228, 138, 122, 210},
    {234, 182, 93, 221}, {127, 155, 224, 111}, {124, 219, 176, 114},
    {201, 143, 226, 177}, {42, 53, 90, 60}
};

#define TC_TEXT TUI_PALETTE.text
#define TC_MUTED TUI_PALETTE.muted
#define TC_DIM TUI_PALETTE.dim
#define TC_ACCENT TUI_PALETTE.accent
#define TC_BORDER TUI_PALETTE.border
#define TC_SUCCESS TUI_PALETTE.success
#define TC_ERROR TUI_PALETTE.error
#define TC_WARNING TUI_PALETTE.warning
#define TC_CORAL TUI_PALETTE.coral
#define TC_YELLOW TUI_PALETTE.yellow
#define TC_BLUE TUI_PALETTE.blue
#define TC_GREEN TUI_PALETTE.green
#define TC_VIOLET TUI_PALETTE.violet
#define TC_USER_BG TUI_PALETTE.user_bg

static int TUI_TERMINAL_LIGHT = -1;

static bool tui_terminal_is_light(void) {
    if (TUI_TERMINAL_LIGHT >= 0) return TUI_TERMINAL_LIGHT != 0;
    const char *value = getenv("COLORFGBG");
    if (value == NULL || value[0] == '\0') return false;
    const char *bg = strrchr(value, ';');
    bg = bg != NULL ? bg + 1 : value;
    char *end = NULL;
    long index = strtol(bg, &end, 10);
    if (end == bg || index < 0) return false;
    return index >= 7;
}

static void tui_set_terminal_background(int r, int g, int b) {
    double luminance = 0.2126 * (double)r + 0.7152 * (double)g + 0.0722 * (double)b;
    TUI_TERMINAL_LIGHT = luminance >= 128.0;
}

static void tui_apply_theme(bool light) {
    TUI_PALETTE = light ? TUI_LIGHT_PALETTE : TUI_DARK_PALETTE;
}

static void tui_color_from_xterm(int index, tui_color_t *color) {
    static const int base[16][3] = {
        {0, 0, 0}, {128, 0, 0}, {0, 128, 0}, {128, 128, 0},
        {0, 0, 128}, {128, 0, 128}, {0, 128, 128}, {192, 192, 192},
        {128, 128, 128}, {255, 0, 0}, {0, 255, 0}, {255, 255, 0},
        {0, 0, 255}, {255, 0, 255}, {0, 255, 255}, {255, 255, 255}
    };
    static const int levels[6] = {0, 95, 135, 175, 215, 255};
    if (index < 0) index = 0;
    if (index > 255) index = 255;
    color->c256 = index;
    if (index < 16) {
        color->r = base[index][0];
        color->g = base[index][1];
        color->b = base[index][2];
        return;
    }
    if (index < 232) {
        int value = index - 16;
        color->r = levels[value / 36];
        color->g = levels[(value / 6) % 6];
        color->b = levels[value % 6];
        return;
    }
    color->r = color->g = color->b = 8 + (index - 232) * 10;
}

static void tui_palette_color(const pi_theme_t *theme, int slot, int xterm, tui_color_t *color) {
    tui_color_from_xterm(xterm, color);
    if (theme != NULL && slot >= 0 && slot < PI_THEME_RGB_COUNT && theme->rgb_valid[slot]) {
        color->r = theme->rgb[slot][0];
        color->g = theme->rgb[slot][1];
        color->b = theme->rgb[slot][2];
    }
}

static void tui_apply_pi_theme(const pi_theme_t *theme) {
    tui_palette_t palette;
    tui_palette_color(theme, PI_THEME_RGB_TEXT_FG, theme->text_fg, &palette.text);
    tui_palette_color(theme, PI_THEME_RGB_MUTED_FG, theme->muted_fg, &palette.muted);
    tui_palette_color(theme, PI_THEME_RGB_MUTED_FG, theme->muted_fg, &palette.dim);
    tui_palette_color(theme, PI_THEME_RGB_ACCENT_FG, theme->accent_fg, &palette.accent);
    tui_palette_color(theme, PI_THEME_RGB_BORDER_FG, theme->border_fg, &palette.border);
    tui_palette_color(theme, PI_THEME_RGB_SUCCESS_FG, theme->success_fg, &palette.success);
    tui_palette_color(theme, PI_THEME_RGB_ERROR_FG, theme->error_fg, &palette.error);
    tui_palette_color(theme, PI_THEME_RGB_WARNING_FG, theme->warning_fg, &palette.warning);
    tui_palette_color(theme, PI_THEME_RGB_ERROR_FG, theme->error_fg, &palette.coral);
    tui_palette_color(theme, PI_THEME_RGB_MD_HEADING, theme->md_heading, &palette.yellow);
    tui_palette_color(theme, PI_THEME_RGB_MD_LINK, theme->md_link, &palette.blue);
    tui_palette_color(theme, PI_THEME_RGB_MD_CODE_BLOCK, theme->md_code_block, &palette.green);
    tui_palette_color(theme, PI_THEME_RGB_MD_CODE, theme->md_code, &palette.violet);
    tui_palette_color(theme, PI_THEME_RGB_ACCENT_BG, theme->accent_bg, &palette.user_bg);
    TUI_PALETTE = palette;
}

static bool tui_find_custom_theme(const pi_ca_resources_t *resources, const char *name, pi_theme_t *out) {
    if (name == NULL || name[0] == '\0') return false;
    if (pi_path_is_file(name)) return pi_theme_load(out, name) == 0;
    if (resources == NULL) return false;
    for (size_t i = 0; i < resources->themes.count; ++i) {
        const char *path = resources->themes.items[i];
        if (pi_path_is_dir(path)) {
            char *direct = pi_path_join(path, name);
            if (pi_path_is_file(direct) && pi_theme_load(out, direct) == 0) {
                free(direct);
                return true;
            }
            free(direct);
            char *json = pi_asprintf("%s/%s.json", path, name);
            if (pi_path_is_file(json) && pi_theme_load(out, json) == 0) {
                free(json);
                return true;
            }
            free(json);
            continue;
        }
        pi_theme_t candidate;
        if (pi_theme_load(&candidate, path) == 0 && strcmp(candidate.name, name) == 0) {
            *out = candidate;
            return true;
        }
    }
    return false;
}

static bool tui_apply_theme_name(const pi_ca_resources_t *resources, const char *name) {
    if (name == NULL || name[0] == '\0' || strcmp(name, "system") == 0) {
        tui_apply_theme(tui_terminal_is_light());
        return true;
    }
    if (strcmp(name, "light") == 0) {
        tui_apply_theme(true);
        return true;
    }
    if (strcmp(name, "dark") == 0) {
        tui_apply_theme(false);
        return true;
    }
    pi_theme_t custom;
    if (tui_find_custom_theme(resources, name, &custom)) {
        tui_apply_pi_theme(&custom);
        return true;
    }
    tui_apply_theme(tui_terminal_is_light());
    return false;
}

static char *tui_theme_setting_name(const char *setting) {
    if (setting == NULL || setting[0] == '\0') return pi_strdup("system");
    const char *slash = strchr(setting, '/');
    if (slash != NULL) {
        const char *chosen = tui_terminal_is_light() ? setting : slash + 1;
        size_t len = tui_terminal_is_light() ? (size_t)(slash - setting) : strlen(chosen);
        return pi_strndup(chosen, len);
    }
    return pi_strdup(setting);
}

static char *tui_theme_cycle_name(const pi_ca_resources_t *resources, const char *current) {
    pi_strlist_t names;
    pi_strlist_init(&names);
    pi_strlist_push(&names, "system");
    pi_strlist_push(&names, "light");
    pi_strlist_push(&names, "dark");
    pi_strlist_push(&names, "light/dark");
    if (resources != NULL) {
        for (size_t i = 0; i < resources->themes.count; ++i) {
            const char *path = resources->themes.items[i];
            if (pi_path_is_dir(path)) continue;
            pi_theme_t theme;
            if (pi_theme_load(&theme, path) != 0) continue;
            if (theme.name[0] == '\0' || strcmp(theme.name, "system") == 0 ||
                strcmp(theme.name, "light") == 0 || strcmp(theme.name, "dark") == 0 ||
                strcmp(theme.name, "light/dark") == 0) continue;
            if (!pi_strlist_contains(&names, theme.name)) pi_strlist_push(&names, theme.name);
        }
    }
    size_t next = 0;
    for (size_t i = 0; current != NULL && i < names.count; ++i) {
        if (strcmp(names.items[i], current) == 0) {
            next = (i + 1) % names.count;
            break;
        }
    }
    char *result = pi_strdup(names.items[next]);
    pi_strlist_free(&names);
    return result;
}

typedef enum tui_action {
    TUI_ACTION_INTERRUPT = 0,
    TUI_ACTION_CLEAR,
    TUI_ACTION_EXIT,
    TUI_ACTION_SUSPEND,
    TUI_ACTION_EDITOR_EXTERNAL,
    TUI_ACTION_MODEL_SELECT,
    TUI_ACTION_MODEL_CYCLE_FORWARD,
    TUI_ACTION_MODEL_CYCLE_BACKWARD,
    TUI_ACTION_MODELS_SAVE,
    TUI_ACTION_MODELS_ENABLE_ALL,
    TUI_ACTION_MODELS_CLEAR_ALL,
    TUI_ACTION_MODELS_TOGGLE_PROVIDER,
    TUI_ACTION_MODELS_REORDER_UP,
    TUI_ACTION_MODELS_REORDER_DOWN,
    TUI_ACTION_THINKING_CYCLE,
    TUI_ACTION_THINKING_SAVE,
    TUI_ACTION_THINKING_TOGGLE,
    TUI_ACTION_TOOLS_EXPAND,
    TUI_ACTION_MESSAGE_FOLLOW_UP,
    TUI_ACTION_MESSAGE_DEQUEUE,
    TUI_ACTION_MESSAGE_COPY,
    TUI_ACTION_PAGE_UP,
    TUI_ACTION_PAGE_DOWN,
    TUI_ACTION_SEARCH,
    TUI_ACTION_SESSION_NEW,
    TUI_ACTION_SESSION_TREE,
    TUI_ACTION_SESSION_FORK,
    TUI_ACTION_SESSION_RESUME,
    TUI_ACTION_SESSION_TOGGLE_NAMED_FILTER,
    TUI_ACTION_SESSION_TOGGLE_PATH,
    TUI_ACTION_SESSION_TOGGLE_SORT,
    TUI_ACTION_SESSION_RENAME,
    TUI_ACTION_SESSION_DELETE,
    TUI_ACTION_SESSION_DELETE_NONINVASIVE,
    TUI_ACTION_TREE_FILTER_DEFAULT,
    TUI_ACTION_TREE_FILTER_NO_TOOLS,
    TUI_ACTION_TREE_FILTER_USER_ONLY,
    TUI_ACTION_TREE_FILTER_LABELED_ONLY,
    TUI_ACTION_TREE_FILTER_ALL,
    TUI_ACTION_TREE_FILTER_CYCLE_FORWARD,
    TUI_ACTION_TREE_FILTER_CYCLE_BACKWARD,
    TUI_ACTION_TREE_FOLD_OR_UP,
    TUI_ACTION_TREE_UNFOLD_OR_DOWN,
    TUI_ACTION_TREE_EDIT_LABEL,
    TUI_ACTION_TREE_TOGGLE_LABEL_TIMESTAMP,
    TUI_ACTION_EDITOR_CURSOR_UP,
    TUI_ACTION_EDITOR_CURSOR_DOWN,
    TUI_ACTION_EDITOR_CURSOR_LEFT,
    TUI_ACTION_EDITOR_CURSOR_RIGHT,
    TUI_ACTION_EDITOR_CURSOR_WORD_LEFT,
    TUI_ACTION_EDITOR_CURSOR_WORD_RIGHT,
    TUI_ACTION_EDITOR_CURSOR_LINE_START,
    TUI_ACTION_EDITOR_CURSOR_LINE_END,
    TUI_ACTION_EDITOR_DELETE_CHAR_BACKWARD,
    TUI_ACTION_EDITOR_DELETE_CHAR_FORWARD,
    TUI_ACTION_EDITOR_DELETE_WORD_BACKWARD,
    TUI_ACTION_EDITOR_DELETE_WORD_FORWARD,
    TUI_ACTION_EDITOR_DELETE_TO_LINE_START,
    TUI_ACTION_EDITOR_DELETE_TO_LINE_END,
    TUI_ACTION_INPUT_NEW_LINE,
    TUI_ACTION_INPUT_SUBMIT,
    TUI_ACTION_COUNT
} tui_action_t;

typedef struct tui_action_override {
    bool overridden;
    pi_strlist_t keys;
} tui_action_override_t;

typedef struct tui_action_def {
    const char *id;
    const char *defaults;
} tui_action_def_t;

static const tui_action_def_t TUI_ACTIONS[] = {
    {"app.interrupt", "escape"},
    {"app.clear", "ctrl+c"},
    {"app.exit", "ctrl+d"},
    {"app.suspend", "ctrl+z"},
    {"app.editor.external", "ctrl+g"},
    {"app.model.select", "ctrl+l"},
    {"app.model.cycleForward", "ctrl+p"},
    {"app.model.cycleBackward", "shift+ctrl+p,alt+p"},
    {"app.models.save", "ctrl+s"},
    {"app.models.enableAll", "ctrl+a"},
    {"app.models.clearAll", "ctrl+x"},
    {"app.models.toggleProvider", "ctrl+p"},
    {"app.models.reorderUp", "alt+up"},
    {"app.models.reorderDown", "alt+down"},
    {"app.thinking.cycle", "shift+tab"},
    {"app.thinking.save", "ctrl+s"},
    {"app.thinking.toggle", "ctrl+t"},
    {"app.tools.expand", "ctrl+o"},
    {"app.message.followUp", "alt+enter,ctrl+q"},
    {"app.message.dequeue", "alt+up"},
    {"app.message.copy", "ctrl+x"},
    {"tui.altScreen.pageUp", "pageUp,ctrl+pageUp"},
    {"tui.altScreen.pageDown", "pageDown,ctrl+pageDown"},
    {"tui.altScreen.search", "ctrl+shift+f,ctrl+f"},
    {"app.session.new", ""},
    {"app.session.tree", ""},
    {"app.session.fork", ""},
    {"app.session.resume", ""},
    {"app.session.toggleNamedFilter", "ctrl+n"},
    {"app.session.togglePath", "ctrl+p"},
    {"app.session.toggleSort", "ctrl+s"},
    {"app.session.rename", "ctrl+r"},
    {"app.session.delete", "ctrl+d"},
    {"app.session.deleteNoninvasive", "ctrl+backspace"},
    {"app.tree.filter.default", "ctrl+d"},
    {"app.tree.filter.noTools", "ctrl+t"},
    {"app.tree.filter.userOnly", "ctrl+u"},
    {"app.tree.filter.labeledOnly", "ctrl+l"},
    {"app.tree.filter.all", "ctrl+a"},
    {"app.tree.filter.cycleForward", "ctrl+o"},
    {"app.tree.filter.cycleBackward", "shift+ctrl+o"},
    {"app.tree.foldOrUp", "alt+left,ctrl+left"},
    {"app.tree.unfoldOrDown", "alt+right,ctrl+right"},
    {"app.tree.editLabel", "shift+l"},
    {"app.tree.toggleLabelTimestamp", "shift+t"},
    {"tui.editor.cursorUp", "up"},
    {"tui.editor.cursorDown", "down"},
    {"tui.editor.cursorLeft", "left,ctrl+b"},
    {"tui.editor.cursorRight", "right,ctrl+f"},
    {"tui.editor.cursorWordLeft", "alt+left,ctrl+left,alt+b"},
    {"tui.editor.cursorWordRight", "alt+right,ctrl+right,alt+f"},
    {"tui.editor.cursorLineStart", "home,ctrl+a"},
    {"tui.editor.cursorLineEnd", "end,ctrl+e"},
    {"tui.editor.deleteCharBackward", "backspace,shift+backspace"},
    {"tui.editor.deleteCharForward", "delete,shift+delete,ctrl+d"},
    {"tui.editor.deleteWordBackward", "ctrl+w,alt+backspace"},
    {"tui.editor.deleteWordForward", "alt+d,alt+delete"},
    {"tui.editor.deleteToLineStart", "ctrl+u"},
    {"tui.editor.deleteToLineEnd", "ctrl+k"},
    {"tui.input.newLine", "shift+enter,ctrl+j"},
    {"tui.input.submit", "enter"},
};

_Static_assert(sizeof(TUI_ACTIONS) / sizeof(TUI_ACTIONS[0]) == TUI_ACTION_COUNT,
               "TUI action table and enum must stay in sync");

static int tui_key_event_char(const pi_key_event_t *key) {
    if (key->type == PI_KEY_CHAR && key->text_len == 1) return (unsigned char)key->text[0];
    switch (key->type) {
        case PI_KEY_CTRL_A: return 'a';
        case PI_KEY_CTRL_C: return 'c';
        case PI_KEY_CTRL_D: return 'd';
        case PI_KEY_CTRL_E: return 'e';
        case PI_KEY_CTRL_F: return 'f';
        case PI_KEY_CTRL_G: return 'g';
        case PI_KEY_CTRL_J: return 'j';
        case PI_KEY_CTRL_K: return 'k';
        case PI_KEY_CTRL_L: return 'l';
        case PI_KEY_CTRL_N: return 'n';
        case PI_KEY_CTRL_O: return 'o';
        case PI_KEY_CTRL_P: return 'p';
        case PI_KEY_CTRL_Q: return 'q';
        case PI_KEY_CTRL_R: return 'r';
        case PI_KEY_CTRL_S: return 's';
        case PI_KEY_CTRL_T: return 't';
        case PI_KEY_CTRL_U: return 'u';
        case PI_KEY_CTRL_V: return 'v';
        case PI_KEY_CTRL_W: return 'w';
        case PI_KEY_CTRL_X: return 'x';
        case PI_KEY_CTRL_Y: return 'y';
        case PI_KEY_CTRL_Z: return 'z';
        default: return -1;
    }
}

static bool tui_key_spec_matches(const pi_key_event_t *key, const char *spec) {
    if (key == NULL || spec == NULL || key->type == PI_KEY_MOUSE) return false;
    char *copy = pi_strdup(spec);
    char *p = pi_str_trim(copy);
    bool want_ctrl = false;
    bool want_alt = false;
    bool want_shift = false;
    bool want_super = false;
    for (;;) {
        char *plus = strchr(p, '+');
        if (plus == NULL) break;
        size_t len = (size_t)(plus - p);
        if (len == 0 || len >= 16) break;
        char token[16];
        memcpy(token, p, len);
        token[len] = '\0';
        if (pi_str_iequals(token, "ctrl")) want_ctrl = true;
        else if (pi_str_iequals(token, "alt")) want_alt = true;
        else if (pi_str_iequals(token, "shift")) want_shift = true;
        else if (pi_str_iequals(token, "super")) want_super = true;
        else break;
        p = plus + 1;
    }
    bool ev_shift = key->shift || key->type == PI_KEY_SHIFT_ENTER;
    bool ev_alt = key->alt || key->type == PI_KEY_ALT_ENTER;
    if (key->ctrl != want_ctrl || ev_alt != want_alt || ev_shift != want_shift ||
        key->super != want_super) {
        free(copy);
        return false;
    }
    bool matched = false;
    size_t len = strlen(p);
    if (len == 1) {
        int event_char = tui_key_event_char(key);
        matched = event_char >= 0 &&
                  tolower((unsigned char)event_char) == tolower((unsigned char)p[0]);
    } else if (pi_str_iequals(p, "escape") || pi_str_iequals(p, "esc")) {
        matched = key->type == PI_KEY_ESCAPE;
    } else if (pi_str_iequals(p, "enter") || pi_str_iequals(p, "return")) {
        matched = key->type == PI_KEY_ENTER || key->type == PI_KEY_SHIFT_ENTER || key->type == PI_KEY_ALT_ENTER;
    } else if (pi_str_iequals(p, "tab")) {
        matched = key->type == PI_KEY_TAB;
    } else if (pi_str_iequals(p, "space")) {
        matched = key->type == PI_KEY_CHAR && key->text_len == 1 && key->text[0] == ' ';
    } else if (pi_str_iequals(p, "up")) {
        matched = key->type == PI_KEY_UP;
    } else if (pi_str_iequals(p, "down")) {
        matched = key->type == PI_KEY_DOWN;
    } else if (pi_str_iequals(p, "left")) {
        matched = key->type == PI_KEY_LEFT;
    } else if (pi_str_iequals(p, "right")) {
        matched = key->type == PI_KEY_RIGHT;
    } else if (pi_str_iequals(p, "home")) {
        matched = key->type == PI_KEY_HOME;
    } else if (pi_str_iequals(p, "end")) {
        matched = key->type == PI_KEY_END;
    } else if (pi_str_iequals(p, "pageup")) {
        matched = key->type == PI_KEY_PAGE_UP;
    } else if (pi_str_iequals(p, "pagedown")) {
        matched = key->type == PI_KEY_PAGE_DOWN;
    } else if (pi_str_iequals(p, "backspace")) {
        matched = key->type == PI_KEY_BACKSPACE;
    } else if (pi_str_iequals(p, "delete")) {
        matched = key->type == PI_KEY_DELETE;
    } else if (pi_str_iequals(p, "insert")) {
        matched = key->type == PI_KEY_INSERT;
    }
    free(copy);
    return matched;
}

static bool tui_key_spec_list_matches(const pi_strlist_t *keys, const pi_key_event_t *key) {
    if (keys == NULL || key == NULL) return false;
    for (size_t i = 0; i < keys->count; ++i) {
        if (tui_key_spec_matches(key, keys->items[i])) return true;
    }
    return false;
}

static bool tui_key_defaults_match(const char *defaults, const pi_key_event_t *key) {
    if (defaults == NULL || defaults[0] == '\0' || key == NULL) return false;
    pi_strlist_t specs = pi_str_split(defaults, ",");
    bool matched = tui_key_spec_list_matches(&specs, key);
    pi_strlist_free(&specs);
    return matched;
}

#define TUI_ATTR_BOLD 1
#define TUI_ATTR_ITALIC 2
#define TUI_ATTR_DIM 4
#define TUI_ATTR_UNDERLINE 8
#define TUI_ATTR_REVERSE 16

static bool tui_truecolor(void) {
    static int cached = -1;
    if (cached < 0) {
        const char *ct = getenv("COLORTERM");
        cached = ct != NULL && (strstr(ct, "truecolor") != NULL || strstr(ct, "24bit") != NULL);
    }
    return cached != 0;
}

static void tui_emit_fg(pi_buf_t *buf, tui_color_t color) {
    if (tui_truecolor()) pi_buf_appendf(buf, "\x1b[38;2;%d;%d;%dm", color.r, color.g, color.b);
    else pi_buf_appendf(buf, "\x1b[38;5;%dm", color.c256);
}

static void tui_emit_bg(pi_buf_t *buf, tui_color_t color) {
    if (tui_truecolor()) pi_buf_appendf(buf, "\x1b[48;2;%d;%d;%dm", color.r, color.g, color.b);
    else pi_buf_appendf(buf, "\x1b[48;5;%dm", color.c256);
}

static void tui_emit_attrs(pi_buf_t *buf, int attrs) {
    if (attrs & TUI_ATTR_BOLD) pi_buf_append(buf, "\x1b[1m");
    if (attrs & TUI_ATTR_ITALIC) pi_buf_append(buf, "\x1b[3m");
    if (attrs & TUI_ATTR_DIM) pi_buf_append(buf, "\x1b[2m");
    if (attrs & TUI_ATTR_UNDERLINE) pi_buf_append(buf, "\x1b[4m");
    if (attrs & TUI_ATTR_REVERSE) pi_buf_append(buf, "\x1b[7m");
}

static void tui_begin_style(pi_buf_t *buf, const tui_color_t *fg, const tui_color_t *bg, int attrs) {
    pi_buf_append(buf, "\x1b[0m");
    if (fg != NULL) tui_emit_fg(buf, *fg);
    if (bg != NULL) tui_emit_bg(buf, *bg);
    tui_emit_attrs(buf, attrs);
}

static void tui_reset_style(pi_buf_t *buf) {
    pi_buf_append(buf, "\x1b[0m");
}

static void tui_append_styled(pi_buf_t *buf, const char *text, const tui_color_t *fg,
                             const tui_color_t *bg, int attrs) {
    if (text == NULL) return;
    tui_begin_style(buf, fg, bg, attrs);
    pi_buf_append(buf, text);
    tui_reset_style(buf);
}

static void tui_append_styled_n(pi_buf_t *buf, const char *text, size_t len, const tui_color_t *fg,
                               const tui_color_t *bg, int attrs) {
    if (text == NULL || len == 0) return;
    tui_begin_style(buf, fg, bg, attrs);
    pi_buf_append_n(buf, text, len);
    tui_reset_style(buf);
}

/* ------------------------------------------------------------------ */
/* Width, wrapping and line buffers                                    */
/* ------------------------------------------------------------------ */

static size_t tui_ansi_width(const char *text) {
    if (text == NULL) return 0;
    size_t width = 0;
    size_t i = 0;
    size_t len = strlen(text);
    while (i < len) {
        unsigned char c = (unsigned char)text[i];
        if (c == 0x1b) {
            if (i + 1 < len && text[i + 1] == '[') {
                i += 2;
                while (i < len && !(text[i] >= 0x40 && text[i] <= 0x7e)) i++;
                if (i < len) i++;
                continue;
            }
            if (i + 1 < len && text[i + 1] == ']') {
                i += 2;
                while (i < len) {
                    if (text[i] == 7) { i++; break; }
                    if (text[i] == 0x1b && i + 1 < len && text[i + 1] == '\\') { i += 2; break; }
                    i++;
                }
                continue;
            }
            i += 2;
            continue;
        }
        size_t seq = 1;
        if ((c & 0xE0) == 0xC0) seq = 2;
        else if ((c & 0xF0) == 0xE0) seq = 3;
        else if ((c & 0xF8) == 0xF0) seq = 4;
        if (i + seq > len) seq = len - i;
        width += pi_utf8_width(text + i, seq);
        i += seq;
    }
    return width;
}

static char *tui_truncate_ansi(const char *raw, int max_width) {
    if (max_width < 0) max_width = 0;
    pi_buf_t out;
    pi_buf_init(&out);
    size_t i = 0;
    size_t len = raw != NULL ? strlen(raw) : 0;
    size_t width = 0;
    bool truncated = false;
    bool styled = false;
    while (i < len) {
        unsigned char c = (unsigned char)raw[i];
        if (c == 0x1b) {
            size_t start = i;
            if (i + 1 < len && raw[i + 1] == '[') {
                i += 2;
                while (i < len && !(raw[i] >= 0x40 && raw[i] <= 0x7e)) i++;
                if (i < len) i++;
            } else if (i + 1 < len && raw[i + 1] == ']') {
                i += 2;
                while (i < len) {
                    if (raw[i] == 7) { i++; break; }
                    if (raw[i] == 0x1b && i + 1 < len && raw[i + 1] == '\\') { i += 2; break; }
                    i++;
                }
            } else {
                i += 2;
            }
            pi_buf_append_n(&out, raw + start, i - start);
            styled = true;
            continue;
        }
        size_t seq = 1;
        if ((c & 0xE0) == 0xC0) seq = 2;
        else if ((c & 0xF0) == 0xE0) seq = 3;
        else if ((c & 0xF8) == 0xF0) seq = 4;
        if (i + seq > len) seq = len - i;
        size_t cw = pi_utf8_width(raw + i, seq);
        if (width + cw > (size_t)max_width) { truncated = true; break; }
        pi_buf_append_n(&out, raw + i, seq);
        width += cw;
        i += seq;
    }
    if (truncated && styled) pi_buf_append(&out, "\x1b[0m");
    return pi_buf_steal(&out);
}

static char *tui_fit_ansi(const char *raw, int width) {
    if (width < 0) width = 0;
    char *truncated = tui_truncate_ansi(raw, width);
    size_t vis = tui_ansi_width(truncated);
    pi_buf_t out;
    pi_buf_init(&out);
    pi_buf_append(&out, truncated);
    free(truncated);
    for (size_t i = vis; i < (size_t)width; ++i) pi_buf_append_char(&out, ' ');
    return pi_buf_steal(&out);
}

typedef struct tui_lines {
    char **items;
    size_t count;
    size_t cap;
} tui_lines_t;

static void tui_lines_init(tui_lines_t *lines) {
    memset(lines, 0, sizeof(*lines));
}

static void tui_lines_clear(tui_lines_t *lines) {
    for (size_t i = 0; i < lines->count; ++i) free(lines->items[i]);
    lines->count = 0;
}

static void tui_lines_free(tui_lines_t *lines) {
    tui_lines_clear(lines);
    free(lines->items);
    memset(lines, 0, sizeof(*lines));
}

static void tui_lines_add_owned(tui_lines_t *lines, char *text) {
    if (lines->count == lines->cap) {
        size_t cap = lines->cap == 0 ? 32 : lines->cap * 2;
        lines->items = pi_realloc(lines->items, cap * sizeof(char *));
        lines->cap = cap;
    }
    lines->items[lines->count++] = text != NULL ? text : pi_strdup("");
}

static void tui_lines_add_full(tui_lines_t *lines, int width, const char *raw) {
    tui_lines_add_owned(lines, tui_fit_ansi(raw, width));
}

static char **tui_wrap_plain(const char *text, int width, size_t *count_out) {
    char **result = NULL;
    size_t count = 0, cap = 0;
    if (width < 1) width = 1;
    const char *p = text != NULL ? text : "";
    for (;;) {
        const char *nl = strchr(p, '\n');
        size_t line_len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        if (line_len == 0) {
            if (count == cap) {
                cap = cap == 0 ? 8 : cap * 2;
                result = pi_realloc(result, cap * sizeof(char *));
            }
            result[count++] = pi_strdup("");
        } else {
            size_t start = 0;
            while (start < line_len) {
                while (start < line_len && p[start] == ' ') start++;
                if (start >= line_len) break;
                size_t pos = start;
                size_t w = 0;
                size_t last_space = (size_t)-1;
                while (pos < line_len) {
                    unsigned char c = (unsigned char)p[pos];
                    size_t seq = 1;
                    if ((c & 0xE0) == 0xC0) seq = 2;
                    else if ((c & 0xF0) == 0xE0) seq = 3;
                    else if ((c & 0xF8) == 0xF0) seq = 4;
                    if (pos + seq > line_len) seq = line_len - pos;
                    size_t cw = pi_utf8_width(p + pos, seq);
                    if (w + cw > (size_t)width) break;
                    if (seq == 1 && p[pos] == ' ') last_space = pos;
                    w += cw;
                    pos += seq;
                }
                size_t break_pos = pos;
                if (pos < line_len && last_space != (size_t)-1 && last_space > start) break_pos = last_space;
                if (break_pos == start) break_pos = pos > start ? pos : start + 1;
                size_t end = break_pos;
                while (end > start && p[end - 1] == ' ') end--;
                if (count == cap) {
                    cap = cap == 0 ? 8 : cap * 2;
                    result = pi_realloc(result, cap * sizeof(char *));
                }
                result[count++] = pi_strndup(p + start, end - start);
                start = break_pos;
                if (start < line_len && p[start] == ' ') start++;
            }
        }
        if (nl == NULL) break;
        p = nl + 1;
    }
    if (count_out != NULL) *count_out = count;
    return result;
}

static void tui_free_lines_array(char **lines, size_t count) {
    for (size_t i = 0; i < count; ++i) free(lines[i]);
    free(lines);
}

/* Add a styled buffer as a full-width line. */
static void tui_add_padded(tui_lines_t *out, const char *raw, int width, int pad,
                           const tui_color_t *bg) {
    int avail = width - pad * 2;
    if (avail < 1) avail = 1;
    char *body = tui_truncate_ansi(raw != NULL ? raw : "", avail);
    size_t vis = tui_ansi_width(body);
    pi_buf_t buf;
    pi_buf_init(&buf);
    if (bg != NULL) {
        tui_begin_style(&buf, NULL, bg, 0);
        for (int i = 0; i < pad; ++i) pi_buf_append_char(&buf, ' ');
        tui_reset_style(&buf);
        pi_buf_append(&buf, body);
        tui_begin_style(&buf, NULL, bg, 0);
        for (int i = 0; i < pad; ++i) pi_buf_append_char(&buf, ' ');
        size_t used = (size_t)(pad * 2) + vis;
        while (used < (size_t)width) { pi_buf_append_char(&buf, ' '); used++; }
        tui_reset_style(&buf);
    } else {
        for (int i = 0; i < pad; ++i) pi_buf_append_char(&buf, ' ');
        pi_buf_append(&buf, body);
        size_t used = (size_t)pad + vis;
        while (used < (size_t)width) { pi_buf_append_char(&buf, ' '); used++; }
    }
    free(body);
    tui_lines_add_owned(out, pi_buf_steal(&buf));
}

static void tui_add_blank_line(tui_lines_t *out, int width, int pad, const tui_color_t *bg) {
    tui_add_padded(out, "", width, pad, bg);
}

/* Inline markdown styling (bold, code, italic, links). */
static void tui_inline_markdown(pi_buf_t *out, const char *text, const tui_color_t *fg,
                                const tui_color_t *bg, int attrs) {
    size_t len = strlen(text);
    size_t i = 0;
    size_t run = 0;
    while (i < len) {
        if (i + 1 < len && text[i] == '*' && text[i + 1] == '*') {
            const char *close = strstr(text + i + 2, "**");
            if (close != NULL) {
                if (i > run) tui_append_styled_n(out, text + run, i - run, fg, bg, attrs);
                tui_append_styled_n(out, text + i + 2, (size_t)(close - (text + i + 2)), fg, bg, attrs | TUI_ATTR_BOLD);
                i = (size_t)(close - text) + 2;
                run = i;
                continue;
            }
        }
        if (text[i] == '`') {
            const char *close = strchr(text + i + 1, '`');
            if (close != NULL) {
                if (i > run) tui_append_styled_n(out, text + run, i - run, fg, bg, attrs);
                tui_append_styled_n(out, text + i + 1, (size_t)(close - (text + i + 1)), &TC_VIOLET, bg, attrs);
                i = (size_t)(close - text) + 1;
                run = i;
                continue;
            }
        }
        if (text[i] == '[') {
            const char *close = strchr(text + i, ']');
            if (close != NULL && close[1] == '(') {
                const char *end = strchr(close + 2, ')');
                if (end != NULL) {
                    if (i > run) tui_append_styled_n(out, text + run, i - run, fg, bg, attrs);
                    tui_append_styled_n(out, text + i + 1, (size_t)(close - (text + i + 1)), &TC_BLUE, bg,
                                        attrs | TUI_ATTR_UNDERLINE);
                    i = (size_t)(end - text) + 1;
                    run = i;
                    continue;
                }
            }
        }
        if (text[i] == '*' && i + 1 < len && text[i + 1] != ' ') {
            const char *close = strchr(text + i + 1, '*');
            if (close != NULL && close > text + i + 1) {
                if (i > run) tui_append_styled_n(out, text + run, i - run, fg, bg, attrs);
                tui_append_styled_n(out, text + i + 1, (size_t)(close - (text + i + 1)), fg, bg, attrs | TUI_ATTR_ITALIC);
                i = (size_t)(close - text) + 1;
                run = i;
                continue;
            }
        }
        i++;
    }
    if (len > run) tui_append_styled_n(out, text + run, len - run, fg, bg, attrs);
}

static void tui_markdown_block(tui_lines_t *out, const char *markdown, int width,
                               int pad, const tui_color_t *bg, const tui_color_t *fg) {
    int avail = width - pad * 2;
    if (avail < 1) avail = 1;
    bool in_code = false;
    char lang[32] = "";
    const char *p = markdown != NULL ? markdown : "";
    while (*p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t ll = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char *line = pi_strndup(p, ll);
        p = nl != NULL ? nl + 1 : p + ll;
        if (pi_str_startswith(line, "```")) {
            if (!in_code) {
                in_code = true;
                snprintf(lang, sizeof(lang), "%s", line + 3);
                char *trimmed = pi_str_trim(lang);
                memmove(lang, trimmed, strlen(trimmed) + 1);
                pi_buf_t b; pi_buf_init(&b);
                tui_append_styled(&b, "```", &TC_DIM, bg, 0);
                if (lang[0] != '\0') tui_append_styled(&b, lang, &TC_GREEN, bg, 0);
                tui_add_padded(out, pi_buf_cstr(&b), width, pad, bg);
                pi_buf_free(&b);
            } else {
                in_code = false;
                pi_buf_t b; pi_buf_init(&b);
                tui_append_styled(&b, "```", &TC_DIM, bg, 0);
                tui_add_padded(out, pi_buf_cstr(&b), width, pad, bg);
                pi_buf_free(&b);
                lang[0] = '\0';
            }
            free(line);
            continue;
        }
        if (in_code) {
            pi_buf_t b; pi_buf_init(&b);
            pi_buf_append(&b, "  ");
            tui_append_styled(&b, line, &TC_GREEN, bg, 0);
            tui_add_padded(out, pi_buf_cstr(&b), width, pad, bg);
            pi_buf_free(&b);
            free(line);
            continue;
        }
        size_t line_len = strlen(line);
        if (line_len == 0) {
            tui_add_blank_line(out, width, pad, bg);
            free(line);
            continue;
        }
        bool heading = line[0] == '#';
        size_t heading_level = 0;
        if (heading) {
            while (heading_level < line_len && line[heading_level] == '#') heading_level++;
            if (heading_level < line_len && line[heading_level] == ' ') heading_level++;
        }
        bool bullet = (pi_str_startswith(line, "- ") || pi_str_startswith(line, "* ") || pi_str_startswith(line, "+ "));
        bool quote = line[0] == '>' && (line[1] == ' ' || line[1] == '\0');
        bool rule = line_len >= 3 && line[0] == '-' && line[1] == '-' && line[2] == '-';
        size_t number_marker = 0;
        if (!bullet && isdigit((unsigned char)line[0])) {
            size_t k = 0;
            while (k < line_len && isdigit((unsigned char)line[k])) k++;
            if (k < line_len && line[k] == '.' && k + 1 < line_len && line[k + 1] == ' ') number_marker = k + 2;
        }
        if (rule) {
            pi_buf_t b; pi_buf_init(&b);
            tui_append_styled(&b, "────────────────────────────────────────────────────────────────────────────────", &TC_DIM, bg, 0);
            tui_add_padded(out, pi_buf_cstr(&b), width, pad, bg);
            pi_buf_free(&b);
            free(line);
            continue;
        }
        const char *content = line;
        const char *prefix = NULL;
        char marker[32] = "";
        size_t wrap_width = (size_t)avail;
        if (heading) {
            content = line + heading_level;
            wrap_width = (size_t)avail;
        } else if (bullet) {
            content = line + 2;
            prefix = "- ";
            wrap_width = (size_t)(avail > 2 ? avail - 2 : 1);
        } else if (number_marker > 0) {
            snprintf(marker, sizeof(marker), "%.*s", (int)number_marker, line);
            content = line + number_marker;
            prefix = marker;
            wrap_width = (size_t)(avail > (int)number_marker ? avail - (int)number_marker : 1);
        } else if (quote) {
            content = line[1] == ' ' ? line + 2 : line + 1;
            prefix = "│ ";
            wrap_width = (size_t)(avail > 2 ? avail - 2 : 1);
        }
        size_t wrapped_count = 0;
        char **wrapped = tui_wrap_plain(content, (int)wrap_width, &wrapped_count);
        for (size_t wi = 0; wi < wrapped_count; ++wi) {
            pi_buf_t b; pi_buf_init(&b);
            if (heading) {
                tui_inline_markdown(&b, wrapped[wi], &TC_WARNING, bg, TUI_ATTR_BOLD);
            } else if (prefix != NULL) {
                tui_append_styled(&b, wi == 0 ? prefix : (quote ? "│ " : (bullet ? "  " : (number_marker > 0 ? (marker[0] ? "   " : "  ") : "  "))),
                                  quote ? &TC_DIM : &TC_ACCENT, bg, 0);
                tui_inline_markdown(&b, wrapped[wi], quote ? &TC_MUTED : fg, bg, quote ? TUI_ATTR_ITALIC : 0);
            } else {
                tui_inline_markdown(&b, wrapped[wi], fg, bg, 0);
            }
            tui_add_padded(out, pi_buf_cstr(&b), width, pad, bg);
            pi_buf_free(&b);
        }
        tui_free_lines_array(wrapped, wrapped_count);
        free(line);
    }
    if (in_code) {
        pi_buf_t b; pi_buf_init(&b);
        tui_append_styled(&b, "```", &TC_DIM, bg, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, pad, bg);
        pi_buf_free(&b);
    }
    (void)lang;
}

/* ------------------------------------------------------------------ */
/* Event queue and core state                                          */
/* ------------------------------------------------------------------ */

typedef struct tui_event_node {
    char *type;
    pi_json *event;
    struct tui_event_node *next;
} tui_event_node_t;

typedef struct tui_command {
    char *name;
    char *description;
    char *arg_hint;
    bool builtin;
} tui_command_t;

typedef struct tui_item {
    char *label;
    char *secondary;
    char *detail;
    char *value;
    bool checked;
    bool unavailable;
    bool exact_id;
} tui_item_t;

typedef struct tui_file_match {
    char *label;
    char *description;
    char *value;
    bool is_dir;
    double score;
    int depth;
} tui_file_match_t;

typedef enum tui_overlay_kind {
    TUI_OVERLAY_NONE = 0,
    TUI_OVERLAY_MODEL,
    TUI_OVERLAY_SCOPED_MODELS,
    TUI_OVERLAY_THINKING,
    TUI_OVERLAY_MODEL_THINKING,
    TUI_OVERLAY_SETTINGS,
    TUI_OVERLAY_SESSIONS,
    TUI_OVERLAY_FORK,
    TUI_OVERLAY_TREE,
    TUI_OVERLAY_SEARCH,
    TUI_OVERLAY_MISSING_CWD,
    TUI_OVERLAY_CONFIRM_DELETE,
    TUI_OVERLAY_AUTH,
    TUI_OVERLAY_AUTH_INPUT,
    TUI_OVERLAY_TREE_LABEL
} tui_overlay_kind_t;

typedef enum tui_session_sort {
    TUI_SESSION_SORT_THREADED = 0,
    TUI_SESSION_SORT_RECENT,
    TUI_SESSION_SORT_RELEVANCE
} tui_session_sort_t;

typedef enum tui_tree_filter {
    TUI_TREE_FILTER_DEFAULT = 0,
    TUI_TREE_FILTER_NO_TOOLS,
    TUI_TREE_FILTER_USER_ONLY,
    TUI_TREE_FILTER_LABELED_ONLY,
    TUI_TREE_FILTER_ALL
} tui_tree_filter_t;

typedef struct tui_overlay {
    tui_overlay_kind_t kind;
    tui_item_t *items;
    size_t count;
    size_t cap;
    size_t *filtered;
    size_t filtered_count;
    size_t selected;
    char *filter;
    size_t filter_len;
    size_t filter_cap;
    char *note;
    int max_visible;
    int hit_first_line;
    int hit_top_y;
    size_t hit_start;
    size_t hit_count;
} tui_overlay_t;

typedef struct tui_stats {
    long long user_messages;
    long long assistant_messages;
    long long tool_calls;
    long long tool_results;
    long long total_messages;
    long long input;
    long long output;
    long long cache_read;
    long long cache_write;
    double cost;
    double cache_hit_rate;
    bool has_cache_hit;
    long long context_tokens;
    long long context_window;
    int available_providers;
} tui_stats_t;

typedef struct tui_ui {
    pi_ca_runtime_t *runtime;
    pi_terminal_t terminal;
    pi_screen_t screen;
    pi_editor_t editor;
    tui_lines_t transcript;
    pi_json *messages;
    pi_strlist_t notices;
    pthread_mutex_t event_mutex;
    tui_event_node_t *event_head;
    tui_event_node_t *event_tail;
    tui_command_t *commands;
    size_t command_count;
    size_t command_cap;
    size_t *ac_matches;
    size_t ac_match_count;
    size_t ac_match_cap;
    size_t ac_selected;
    bool ac_open;
    bool ac_dismissed;
    tui_file_match_t *file_ac_matches;
    size_t file_ac_count;
    size_t file_ac_cap;
    size_t file_ac_selected;
    size_t file_ac_row;
    size_t file_ac_start;
    size_t file_ac_end;
    bool file_ac_open;
    bool file_ac_dismissed;
    bool file_ac_quoted;
    size_t *search_lines;
    size_t search_count;
    size_t search_cap;
    size_t search_selected;
    bool sessions_all;
    bool sessions_show_path;
    bool sessions_named_only;
    tui_session_sort_t sessions_sort;
    bool sessions_renaming;
    char *sessions_rename_path;
    char *sessions_delete_path;
    tui_tree_filter_t tree_filter;
    pi_strlist_t tree_folded;
    bool tree_show_label_timestamps;
    char *tree_label_target;
    char *pending_session_path;
    bool auth_logout;
    char *auth_provider;
    tui_action_override_t keybindings[TUI_ACTION_COUNT];
    int autocomplete_max;
    tui_overlay_t overlay;
    tui_stats_t stats;
    bool busy;
    bool expanded_header;
    bool hide_thinking;
    bool skill_commands;
    bool quiet_startup;
    bool show_hardware_cursor;
    bool show_images;
    long long image_width;
    bool auto_resize_images;
    bool block_images;
    int editor_padding_x;
    int output_pad;
    char *live_text;
    size_t live_text_len;
    size_t live_text_cap;
    char *live_thinking;
    size_t live_thinking_len;
    size_t live_thinking_cap;
    char *active_tool;
    char *error_text;
    char *status_text;
    long long last_ctrl_c_ms;
    bool ctrl_c_armed;
    size_t frame;
    size_t chat_scroll;
    bool first_prompt_done;
    char *double_escape_action;
    long long last_escape_ms;
    bool escape_armed;
} tui_ui_t;

static void tui_event_callback(const char *type, const pi_json *event, void *user_data) {
    tui_ui_t *ui = user_data;
    if (ui == NULL) return;
    tui_event_node_t *node = pi_malloc(sizeof(*node));
    memset(node, 0, sizeof(*node));
    node->type = pi_strdup(type != NULL ? type : "");
    node->event = event != NULL ? pi_json_copy(event) : pi_json_new_object();
    pthread_mutex_lock(&ui->event_mutex);
    if (ui->event_tail != NULL) ui->event_tail->next = node;
    else ui->event_head = node;
    ui->event_tail = node;
    pthread_mutex_unlock(&ui->event_mutex);
}

static void tui_enqueue_synthetic(tui_ui_t *ui, const char *type, const char *message) {
    pi_json *event = pi_json_new_object();
    if (message != NULL) pi_json_object_set_cstr(event, "message", message);
    tui_event_callback(type, event, ui);
    pi_json_free(event);
}

static void tui_event_queue_clear(tui_ui_t *ui) {
    pthread_mutex_lock(&ui->event_mutex);
    tui_event_node_t *node = ui->event_head;
    ui->event_head = NULL;
    ui->event_tail = NULL;
    pthread_mutex_unlock(&ui->event_mutex);
    while (node != NULL) {
        tui_event_node_t *next = node->next;
        free(node->type);
        pi_json_free(node->event);
        free(node);
        node = next;
    }
}

/* Forward declarations. */
static void tui_rebuild_transcript(tui_ui_t *ui);
static void tui_search_update(tui_ui_t *ui, bool reset_selection);
static void tui_apply_runtime_settings(tui_ui_t *ui);
static void tui_keybindings_clear(tui_ui_t *ui);
static void tui_keybindings_load(tui_ui_t *ui);
static bool tui_action_matches(tui_ui_t *ui, int action, const pi_key_event_t *key);
static void tui_refresh_stats(tui_ui_t *ui);
static void tui_load_messages(tui_ui_t *ui);
static void tui_ac_refresh(tui_ui_t *ui);
static void tui_rebuild_commands(tui_ui_t *ui);
static void tui_overlay_clear(tui_ui_t *ui);

/* ------------------------------------------------------------------ */
/* Runtime helpers                                                     */
/* ------------------------------------------------------------------ */

static const char *TUI_THINKING_LEVELS[] = {
    "off", "minimal", "low", "medium", "high", "xhigh", "max", NULL
};

static bool tui_valid_thinking_level(const char *level) {
    if (level == NULL) return false;
    for (size_t i = 0; TUI_THINKING_LEVELS[i] != NULL; ++i) {
        if (strcmp(level, TUI_THINKING_LEVELS[i]) == 0) return true;
    }
    return false;
}

static size_t tui_available_thinking_levels(const pi_ai_model_t *model, const char **out, size_t max) {
    if (model == NULL) {
        if (max > 0) out[0] = "off";
        return max > 0 ? 1 : 0;
    }
    if (!model->reasoning) {
        if (max > 0) out[0] = "off";
        return max > 0 ? 1 : 0;
    }
    size_t count = 0;
    for (size_t i = 0; TUI_THINKING_LEVELS[i] != NULL && count < max; ++i) {
        const char *level = TUI_THINKING_LEVELS[i];
        bool extended = strcmp(level, "xhigh") == 0 || strcmp(level, "max") == 0;
        pi_json *mapped = model->thinking_level_map != NULL && model->thinking_level_map->type == PI_JSON_OBJECT
            ? pi_json_object_get(model->thinking_level_map, level) : NULL;
        if (mapped != NULL && mapped->type == PI_JSON_NULL) continue;
        if (extended && mapped == NULL) continue;
        out[count++] = level;
    }
    if (count == 0 && max > 0) out[count++] = "off";
    return count;
}

static const char *tui_clamp_thinking(const pi_ai_model_t *model, const char *level) {
    const char *levels[8];
    size_t count = tui_available_thinking_levels(model, levels, 8);
    if (level != NULL) {
        for (size_t i = 0; i < count; ++i) if (strcmp(levels[i], level) == 0) return levels[i];
    }
    int requested = -1;
    for (size_t i = 0; TUI_THINKING_LEVELS[i] != NULL; ++i) {
        if (level != NULL && strcmp(TUI_THINKING_LEVELS[i], level) == 0) { requested = (int)i; break; }
    }
    if (requested < 0) return count > 0 ? levels[0] : "off";
    for (size_t i = (size_t)requested; TUI_THINKING_LEVELS[i] != NULL; ++i) {
        for (size_t j = 0; j < count; ++j) if (strcmp(levels[j], TUI_THINKING_LEVELS[i]) == 0) return levels[j];
    }
    for (int i = requested - 1; i >= 0; --i) {
        for (size_t j = 0; j < count; ++j) if (strcmp(levels[j], TUI_THINKING_LEVELS[i]) == 0) return levels[j];
    }
    return count > 0 ? levels[0] : "off";
}

static bool tui_provider_available(tui_ui_t *ui, const char *provider) {
    if (provider == NULL) return false;
    char *key = pi_ca_catalog_api_key(&ui->runtime->catalog, provider, NULL);
    bool available = key != NULL && key[0] != '\0';
    free(key);
    if (!available && ui->runtime->options->api_key != NULL && ui->runtime->options->api_key[0] != '\0') {
        if (ui->runtime->model != NULL && strcmp(ui->runtime->model->provider, provider) == 0) available = true;
        else if (ui->runtime->options->provider != NULL && strcmp(ui->runtime->options->provider, provider) == 0) available = true;
    }
    return available;
}

static bool tui_model_available(tui_ui_t *ui, const pi_ai_model_t *model) {
    return model != NULL && tui_provider_available(ui, model->provider);
}

static size_t tui_collect_models(tui_ui_t *ui, const pi_ai_model_t ***out, bool apply_scope) {
    const pi_ai_model_t **items = NULL;
    size_t count = 0, cap = 0;
    pi_ca_runtime_t *runtime = ui->runtime;
    const pi_ai_model_t **candidates = NULL;
    size_t candidate_count = 0;
    bool scoped = apply_scope && runtime->models_scope != NULL && runtime->models_scope[0] != '\0';
    if (scoped) {
        candidate_count = pi_ca_runtime_scoped_models(runtime, &candidates);
    } else {
        for (size_t i = 0; i < runtime->catalog.models.count; ++i) {
            const pi_ai_model_t *model = &runtime->catalog.models.items[i];
            if (!tui_model_available(ui, model)) continue;
            if (count == cap) {
                cap = cap == 0 ? 32 : cap * 2;
                items = pi_realloc(items, cap * sizeof(*items));
            }
            items[count++] = model;
        }
        *out = items;
        return count;
    }
    for (size_t i = 0; i < candidate_count; ++i) {
        const pi_ai_model_t *model = candidates[i];
        if (!tui_model_available(ui, model)) continue;
        if (count == cap) {
            cap = cap == 0 ? 32 : cap * 2;
            items = pi_realloc(items, cap * sizeof(*items));
        }
        items[count++] = model;
    }
    free(candidates);
    *out = items;
    return count;
}

static void tui_refresh_stats(tui_ui_t *ui) {
    pi_ca_runtime_t *runtime = ui->runtime;
    memset(&ui->stats, 0, sizeof(ui->stats));
    const pi_json *entries = pi_ca_session_entries(runtime->session);
    for (size_t i = 0; entries != NULL && i < entries->u.array.count; ++i) {
        const pi_json *entry = entries->u.array.items[i];
        const char *etype = pi_json_value_string(entry, "type", "");
        const pi_json *usage = NULL;
        if (strcmp(etype, "usage") == 0) usage = pi_json_object_get(entry, "usage");
        else if (strcmp(etype, "compaction") == 0 || strcmp(etype, "branch_summary") == 0) {
            usage = pi_json_object_get(entry, "usage");
        } else if (strcmp(etype, "message") == 0) {
            const pi_json *msg = pi_json_object_get(entry, "message");
            if (msg == NULL) continue;
            ui->stats.total_messages++;
            const char *role = pi_json_value_string(msg, "role", "");
            if (strcmp(role, "user") == 0) ui->stats.user_messages++;
            else if (strcmp(role, "assistant") == 0) {
                ui->stats.assistant_messages++;
                const pi_json *content = pi_json_object_get(msg, "content");
                if (content != NULL && content->type == PI_JSON_ARRAY) {
                    for (size_t j = 0; j < content->u.array.count; ++j) {
                        if (strcmp(pi_json_value_string(content->u.array.items[j], "type", ""), "toolCall") == 0) ui->stats.tool_calls++;
                    }
                }
                usage = pi_json_object_get(msg, "usage");
            } else if (strcmp(role, "toolResult") == 0) {
                ui->stats.tool_results++;
                usage = pi_json_object_get(msg, "usage");
            }
        }
        if (usage != NULL && usage->type == PI_JSON_OBJECT) {
            ui->stats.input += pi_json_value_int(usage, "input", 0);
            ui->stats.output += pi_json_value_int(usage, "output", 0);
            ui->stats.cache_read += pi_json_value_int(usage, "cacheRead", 0);
            ui->stats.cache_write += pi_json_value_int(usage, "cacheWrite", 0);
            const pi_json *cost = pi_json_object_get(usage, "cost");
            if (cost != NULL) ui->stats.cost += pi_json_value_double(cost, "total", 0);
        }
        if (strcmp(etype, "message") == 0) {
            const pi_json *msg = pi_json_object_get(entry, "message");
            if (msg != NULL && strcmp(pi_json_value_string(msg, "role", ""), "assistant") == 0) {
                const pi_json *usage2 = pi_json_object_get(msg, "usage");
                if (usage2 != NULL) {
                    long long prompt = pi_json_value_int(usage2, "input", 0) + pi_json_value_int(usage2, "cacheRead", 0) +
                                       pi_json_value_int(usage2, "cacheWrite", 0);
                    if (prompt > 0) {
                        ui->stats.cache_hit_rate = (double)pi_json_value_int(usage2, "cacheRead", 0) * 100.0 / (double)prompt;
                        ui->stats.has_cache_hit = true;
                    }
                }
            }
        }
    }
    ui->stats.context_window = runtime->model != NULL ? runtime->model->context_window : 0;
    ui->stats.context_tokens = runtime->model != NULL && runtime->model->context_window > 0
        ? pi_ca_runtime_context_tokens(runtime) : 0;
    pi_strlist_t providers;
    pi_strlist_init(&providers);
    for (size_t i = 0; i < runtime->catalog.models.count; ++i) {
        pi_ai_model_t *model = &runtime->catalog.models.items[i];
        if (pi_strlist_contains(&providers, model->provider)) continue;
        if (tui_provider_available(ui, model->provider)) pi_strlist_push(&providers, model->provider);
    }
    ui->stats.available_providers = (int)providers.count;
    pi_strlist_free(&providers);
}

static char *tui_git_branch(const char *cwd) {
    char *dir = pi_strdup(cwd != NULL ? cwd : ".");
    for (;;) {
        char *git = pi_path_join(dir, ".git");
        char *head_path = pi_path_join(git, "HEAD");
        if (pi_path_is_file(head_path)) {
            char *head = pi_read_file(head_path, NULL);
            char *branch = NULL;
            if (head != NULL) {
                char *trimmed = pi_str_trim_dup(head);
                const char *prefix = "ref: refs/heads/";
                if (pi_str_startswith(trimmed, prefix)) branch = pi_strdup(trimmed + strlen(prefix));
                else if (trimmed[0] != '\0') branch = pi_strndup(trimmed, 8);
                free(trimmed);
                free(head);
            }
            free(head_path);
            free(git);
            free(dir);
            return branch;
        }
        free(head_path);
        free(git);
        size_t len = strlen(dir);
        if (len <= 1) break;
        if (dir[len - 1] == '/') dir[--len] = '\0';
        char *slash = strrchr(dir, '/');
        if (slash == NULL) break;
        if (slash == dir) dir[1] = '\0';
        else *slash = '\0';
    }
    free(dir);
    return NULL;
}

static char *tui_cwd_for_footer(const char *cwd) {
    const char *home = getenv("HOME");
    if (home == NULL || home[0] == '\0' || cwd == NULL) return pi_strdup(cwd != NULL ? cwd : "");
    size_t hlen = strlen(home);
    while (hlen > 1 && home[hlen - 1] == '/') hlen--;
    if (strncmp(cwd, home, hlen) == 0 && (cwd[hlen] == '\0' || cwd[hlen] == '/')) {
        if (cwd[hlen] == '\0') return pi_strdup("~");
        return pi_asprintf("~%s", cwd + hlen);
    }
    return pi_strdup(cwd);
}

static char *tui_format_tokens(long long count) {
    if (count < 1000) return pi_asprintf("%lld", count);
    if (count < 10000) return pi_asprintf("%.1fk", (double)count / 1000.0);
    if (count < 1000000) return pi_asprintf("%.0fk", (double)count / 1000.0);
    if (count < 10000000) return pi_asprintf("%.1fM", (double)count / 1000000.0);
    return pi_asprintf("%.0fM", (double)count / 1000000.0);
}

/* ------------------------------------------------------------------ */
/* Settings persistence                                                */
/* ------------------------------------------------------------------ */

static pi_json *tui_load_json_object(const char *path) {
    if (path != NULL && pi_path_exists(path)) {
        char *error = NULL;
        pi_json *value = pi_read_json_file(path, &error);
        free(error);
        if (value != NULL && value->type == PI_JSON_OBJECT) return value;
        pi_json_free(value);
    }
    return pi_json_new_object();
}

static bool tui_json_set_path(pi_json *root, const char *path, pi_json *value) {
    if (root == NULL || path == NULL) { pi_json_free(value); return false; }
    char *copy = pi_strdup(path);
    char *save = NULL;
    pi_json *current = root;
    char *last = NULL;
    for (char *token = strtok_r(copy, ".", &save); token != NULL; token = strtok_r(NULL, ".", &save)) {
        if (last != NULL) current = pi_json_object_ensure(current, last);
        last = token;
    }
    if (last == NULL || current == NULL) { free(copy); pi_json_free(value); return false; }
    bool ok = pi_json_object_set(current, last, value);
    if (!ok) pi_json_free(value);
    free(copy);
    return ok;
}

static void tui_save_setting_value(tui_ui_t *ui, const char *key, const pi_json *value) {
    if (ui == NULL || key == NULL || value == NULL) return;
    pi_ca_runtime_t *runtime = ui->runtime;
    char *path = pi_path_join(runtime->agent_dir, "settings.json");
    pi_json *disk = tui_load_json_object(path);
    tui_json_set_path(disk, key, pi_json_copy(value));
    pi_write_json_file(path, disk);
    pi_json_free(disk);
    free(path);
    if (runtime->settings.merged != NULL) {
        tui_json_set_path(runtime->settings.merged, key, pi_json_copy(value));
    }
}

static void tui_remove_setting_value(tui_ui_t *ui, const char *key) {
    if (ui == NULL || key == NULL) return;
    pi_ca_runtime_t *runtime = ui->runtime;
    char *path = pi_path_join(runtime->agent_dir, "settings.json");
    pi_json *disk = tui_load_json_object(path);
    pi_json_object_remove(disk, key);
    pi_write_json_file(path, disk);
    pi_json_free(disk);
    free(path);
    if (runtime->settings.merged != NULL) pi_json_object_remove(runtime->settings.merged, key);
}

/* ------------------------------------------------------------------ */
/* Model and thinking selection                                        */
/* ------------------------------------------------------------------ */

static void tui_append_notice(tui_ui_t *ui, const char *text);

static void tui_set_model_object(tui_ui_t *ui, const pi_ai_model_t *model) {
    pi_ca_runtime_t *runtime = ui->runtime;
    if (model == NULL) return;
    bool changed = runtime->model == NULL || strcmp(runtime->model->provider, model->provider) != 0 ||
                   strcmp(runtime->model->id, model->id) != 0;
    char *old_provider = runtime->model != NULL ? pi_strdup(runtime->model->provider) : NULL;
    pi_ai_model_free(runtime->model);
    runtime->model = pi_ai_model_copy(model);
    bool same_provider = old_provider != NULL && strcmp(old_provider, model->provider) == 0;
    if (!(runtime->options->api_key != NULL && runtime->options->api_key[0] != '\0' &&
          (same_provider || old_provider == NULL))) {
        free(runtime->api_key);
        runtime->api_key = pi_ca_catalog_api_key(&runtime->catalog, model->provider, NULL);
    }
    free(old_provider);
    char *preferred = pi_ca_model_switch_thinking(&runtime->settings, runtime->model->provider,
                                                  runtime->model->id, runtime->thinking_level);
    const char *effective = tui_clamp_thinking(runtime->model, preferred);
    free(preferred);
    bool thinking_changed = runtime->thinking_level == NULL || strcmp(runtime->thinking_level, effective) != 0;
    if (thinking_changed) {
        free(runtime->thinking_level);
        runtime->thinking_level = pi_strdup(effective);
    }
    if (runtime->agent == NULL) {
        pi_ca_runtime_reload_agent(runtime);
    } else {
        pi_agent_set_model(runtime->agent, runtime->model);
        pi_agent_set_thinking_level(runtime->agent, runtime->thinking_level);
        pi_ca_runtime_reload_agent(runtime);
    }
    if (changed) pi_ca_session_append_model_change(runtime->session, runtime->model->provider, runtime->model->id);
    if (thinking_changed) pi_ca_session_append_thinking_change(runtime->session, runtime->thinking_level);
    tui_refresh_stats(ui);
}

static void tui_set_thinking_level(tui_ui_t *ui, const char *level) {
    pi_ca_runtime_t *runtime = ui->runtime;
    const char *effective = tui_clamp_thinking(runtime->model, level);
    if (runtime->thinking_level != NULL && strcmp(runtime->thinking_level, effective) == 0) return;
    free(runtime->thinking_level);
    runtime->thinking_level = pi_strdup(effective);
    if (runtime->agent != NULL) pi_agent_set_thinking_level(runtime->agent, effective);
    pi_ca_session_append_thinking_change(runtime->session, effective);
}

static void tui_cycle_thinking(tui_ui_t *ui) {
    const char *levels[8];
    size_t count = tui_available_thinking_levels(ui->runtime->model, levels, 8);
    if (count <= 1) return;
    size_t current = 0;
    for (size_t i = 0; i < count; ++i) {
        if (ui->runtime->thinking_level != NULL && strcmp(ui->runtime->thinking_level, levels[i]) == 0) { current = i; break; }
    }
    tui_set_thinking_level(ui, levels[(current + 1) % count]);
    tui_refresh_stats(ui);
}

static void tui_cycle_model(tui_ui_t *ui, int direction) {
    pi_ca_runtime_t *runtime = ui->runtime;
    const pi_ai_model_t **models = NULL;
    size_t count = tui_collect_models(ui, &models, true);
    if (count == 0) { free(models); return; }
    size_t current = 0;
    for (size_t i = 0; i < count; ++i) {
        if (runtime->model != NULL && strcmp(models[i]->provider, runtime->model->provider) == 0 &&
            strcmp(models[i]->id, runtime->model->id) == 0) { current = i; break; }
    }
    size_t next = direction >= 0 ? (current + 1) % count : (current + count - 1) % count;
    tui_set_model_object(ui, models[next]);
    free(models);
}

static void tui_set_model_value(tui_ui_t *ui, const char *value) {
    if (value == NULL) return;
    const char *slash = strchr(value, '/');
    if (slash == NULL) return;
    char *provider = pi_strndup(value, (size_t)(slash - value));
    const char *id = slash + 1;
    pi_ai_model_t *model = pi_ai_model_find_exact(&ui->runtime->catalog.models, provider, id);
    if (model != NULL) tui_set_model_object(ui, model);
    free(provider);
}

/* ------------------------------------------------------------------ */
/* Commands used by slash autocomplete                                 */
/* ------------------------------------------------------------------ */

typedef struct tui_builtin_command {
    const char *name;
    const char *description;
    const char *arg_hint;
} tui_builtin_command_t;

static const tui_builtin_command_t TUI_BUILTIN_COMMANDS[] = {
    {"settings", "Open settings menu", NULL},
    {"model", "Select model (opens selector UI)", "<provider/model>"},
    {"tree", "Navigate session tree (switch branches)", NULL},
    {"thinking", "Set thinking level", "<level>"},
    {"scoped-models", "Enable/disable models for Ctrl+P cycling", NULL},
    {"export", "Export session (HTML default, or specify path: .html/.jsonl)", NULL},
    {"import", "Import a JSONL session, preserving its ID and working directory", NULL},
    {"share", "Share session via a Radius artifact or a GitHub gist", NULL},
    {"bug", "Report a bug to the Pi developers", "<description>"},
    {"copy", "Copy last agent message to clipboard", NULL},
    {"name", "Set session display name", NULL},
    {"session", "Show session info and stats", NULL},
    {"changelog", "Show changelog entries", NULL},
    {"hotkeys", "Show all keyboard shortcuts", NULL},
    {"fork", "Create a new fork from a previous user message", NULL},
    {"clone", "Duplicate the current session at the current position", NULL},
    {"trust", "Save project trust decision for future sessions", NULL},
    {"login", "Configure provider authentication", "<provider>"},
    {"logout", "Remove provider authentication", NULL},
    {"new", "Start a new session", NULL},
    {"compact", "Manually compact the session context", NULL},
    {"resume", "Resume another session", NULL},
    {"reload", "Reload keybindings, extensions, skills, prompts, themes, and context files", NULL},
    {"quit", "Quit pi", NULL},
    {NULL, NULL, NULL}
};

static void tui_command_clear(tui_ui_t *ui) {
    for (size_t i = 0; i < ui->command_count; ++i) {
        free(ui->commands[i].name);
        free(ui->commands[i].description);
        free(ui->commands[i].arg_hint);
    }
    free(ui->commands);
    ui->commands = NULL;
    ui->command_count = 0;
    ui->command_cap = 0;
}

static void tui_command_add(tui_ui_t *ui, const char *name, const char *description,
                            const char *arg_hint, bool builtin) {
    if (name == NULL || name[0] == '\0') return;
    if (ui->command_count == ui->command_cap) {
        size_t cap = ui->command_cap == 0 ? 32 : ui->command_cap * 2;
        ui->commands = pi_realloc(ui->commands, cap * sizeof(*ui->commands));
        ui->command_cap = cap;
    }
    tui_command_t *cmd = &ui->commands[ui->command_count++];
    memset(cmd, 0, sizeof(*cmd));
    cmd->name = pi_strdup(name);
    cmd->description = pi_strdup(description != NULL ? description : "");
    cmd->arg_hint = arg_hint != NULL ? pi_strdup(arg_hint) : NULL;
    cmd->builtin = builtin;
}

static void tui_rebuild_commands(tui_ui_t *ui) {
    tui_command_clear(ui);
    for (size_t i = 0; TUI_BUILTIN_COMMANDS[i].name != NULL; ++i) {
        tui_command_add(ui, TUI_BUILTIN_COMMANDS[i].name, TUI_BUILTIN_COMMANDS[i].description,
                        TUI_BUILTIN_COMMANDS[i].arg_hint, true);
    }
    pi_ca_runtime_t *runtime = ui->runtime;
    if (!runtime->options->no_mcp && pi_strlist_contains(&runtime->resources.extensions, "builtin:mcp")) {
        tui_command_add(ui, "mcp", "Manage MCP servers: sign in, reconnect, enable or disable, and change exposure", NULL, true);
    }
    for (size_t i = 0; i < runtime->resources.template_count; ++i) {
        const pi_ca_prompt_template_t *tpl = &runtime->resources.templates[i];
        tui_command_add(ui, tpl->name, tpl->description, NULL, false);
    }
    if (ui->skill_commands) {
        for (size_t i = 0; i < runtime->resources.skill_count; ++i) {
            const pi_ca_skill_t *skill = &runtime->resources.skills[i];
            char *name = pi_asprintf("skill:%s", skill->name);
            tui_command_add(ui, name, skill->description, NULL, false);
            free(name);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Transcript rendering                                                */
/* ------------------------------------------------------------------ */

static void tui_render_thinking_lines(tui_lines_t *out, const char *text, int width, int pad,
                                      const tui_color_t *bg, bool hidden) {
    if (text == NULL || text[0] == '\0') return;
    if (hidden) {
        pi_buf_t b; pi_buf_init(&b);
        tui_append_styled(&b, "Thinking...", &TC_MUTED, bg, TUI_ATTR_ITALIC);
        tui_add_padded(out, pi_buf_cstr(&b), width, pad, bg);
        pi_buf_free(&b);
        return;
    }
    int avail = width - pad * 2;
    if (avail < 1) avail = 1;
    size_t count = 0;
    char **lines = tui_wrap_plain(text, avail, &count);
    for (size_t i = 0; i < count; ++i) {
        pi_buf_t b; pi_buf_init(&b);
        tui_append_styled(&b, lines[i], &TC_DIM, bg, TUI_ATTR_ITALIC);
        tui_add_padded(out, pi_buf_cstr(&b), width, pad, bg);
        pi_buf_free(&b);
    }
    tui_free_lines_array(lines, count);
}

static void tui_render_user_message(tui_ui_t *ui, tui_lines_t *out, const pi_json *msg) {
    int width = ui->screen.width;
    int pad = ui->output_pad;
    char *text = pi_ai_content_text_alloc(pi_json_object_get(msg, "content"));
    if (text == NULL || text[0] == '\0') { free(text); return; }
    tui_add_blank_line(out, width, pad, &TC_USER_BG);
    tui_markdown_block(out, text, width, pad, &TC_USER_BG, &TC_TEXT);
    tui_add_blank_line(out, width, pad, &TC_USER_BG);
    free(text);
}

static void tui_render_assistant_message(tui_ui_t *ui, tui_lines_t *out, const pi_json *msg) {
    int width = ui->screen.width;
    int pad = ui->output_pad;
    bool have_block = false;
    tui_add_blank_line(out, width, pad, NULL);
    const pi_json *content = pi_json_object_get(msg, "content");
    if (content != NULL && content->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < content->u.array.count; ++i) {
            const pi_json *block = content->u.array.items[i];
            const char *type = pi_json_value_string(block, "type", "");
            if (strcmp(type, "text") == 0) {
                const pi_json *value = pi_json_object_get(block, "text");
                if (value == NULL || value->type != PI_JSON_STRING || value->u.string.len == 0) continue;
                if (have_block) tui_add_blank_line(out, width, pad, NULL);
                tui_markdown_block(out, value->u.string.ptr, width, pad, NULL, &TC_TEXT);
                have_block = true;
            } else if (strcmp(type, "thinking") == 0) {
                const pi_json *value = pi_json_object_get(block, "thinking");
                if (value == NULL || value->type != PI_JSON_STRING || value->u.string.len == 0) continue;
                if (have_block) tui_add_blank_line(out, width, pad, NULL);
                tui_render_thinking_lines(out, value->u.string.ptr, width, pad, NULL, ui->hide_thinking);
                have_block = true;
            } else if (strcmp(type, "toolCall") == 0) {
                if (have_block) tui_add_blank_line(out, width, pad, NULL);
                const char *name = pi_json_value_string(block, "name", "tool");
                const pi_json *args = pi_json_object_get(block, "arguments");
                char *args_text = args != NULL ? pi_json_dump(args, -1, NULL) : pi_strdup("{}");
                pi_buf_t b; pi_buf_init(&b);
                tui_append_styled(&b, "→ ", &TC_ACCENT, NULL, TUI_ATTR_BOLD);
                tui_append_styled(&b, name, &TC_TEXT, NULL, TUI_ATTR_BOLD);
                if (args_text != NULL) {
                    pi_buf_append_char(&b, ' ');
                    tui_append_styled(&b, args_text, &TC_MUTED, NULL, 0);
                }
                tui_add_padded(out, pi_buf_cstr(&b), width, pad, NULL);
                pi_buf_free(&b);
                free(args_text);
                have_block = true;
            }
        }
    }
    const char *error = pi_json_value_string(msg, "errorMessage", NULL);
    if (error != NULL && error[0] != '\0') {
        if (have_block) tui_add_blank_line(out, width, pad, NULL);
        int avail = width - pad * 2; if (avail < 1) avail = 1;
        size_t count = 0;
        char **lines = tui_wrap_plain(error, avail, &count);
        for (size_t i = 0; i < count; ++i) {
            pi_buf_t b; pi_buf_init(&b);
            tui_append_styled(&b, i == 0 ? "Error: " : "  ", &TC_ERROR, NULL, TUI_ATTR_BOLD);
            tui_append_styled(&b, lines[i], &TC_ERROR, NULL, 0);
            tui_add_padded(out, pi_buf_cstr(&b), width, pad, NULL);
            pi_buf_free(&b);
        }
        tui_free_lines_array(lines, count);
        have_block = true;
    }
    if (!have_block) {
        pi_buf_t b; pi_buf_init(&b);
        tui_append_styled(&b, "(empty response)", &TC_DIM, NULL, TUI_ATTR_ITALIC);
        tui_add_padded(out, pi_buf_cstr(&b), width, pad, NULL);
        pi_buf_free(&b);
    }
    tui_add_blank_line(out, width, pad, NULL);
}

static void tui_render_tool_result(tui_ui_t *ui, tui_lines_t *out, const pi_json *msg) {
    int width = ui->screen.width;
    int pad = ui->output_pad;
    bool error = pi_json_value_bool(msg, "isError", 0);
    const char *name = pi_json_value_string(msg, "toolName", "tool");
    tui_add_blank_line(out, width, pad, NULL);
    pi_buf_t b; pi_buf_init(&b);
    tui_append_styled(&b, error ? "✗ " : "✓ ", error ? &TC_ERROR : &TC_SUCCESS, NULL, TUI_ATTR_BOLD);
    tui_append_styled(&b, name, &TC_TEXT, NULL, TUI_ATTR_BOLD);
    if (error) tui_append_styled(&b, " (error)", &TC_ERROR, NULL, 0);
    tui_add_padded(out, pi_buf_cstr(&b), width, pad, NULL);
    pi_buf_free(&b);
    char *text = pi_ai_content_text_alloc(pi_json_object_get(msg, "content"));
    if (text != NULL && text[0] != '\0') {
        int avail = width - pad * 2; if (avail < 1) avail = 1;
        const char *p = text;
        while (*p != '\0') {
            const char *nl = strchr(p, '\n');
            size_t len = nl != NULL ? (size_t)(nl - p) : strlen(p);
            char *line = pi_strndup(p, len);
            int inner = avail - 2; if (inner < 1) inner = 1;
            size_t count = 0;
            char **wrapped = tui_wrap_plain(line, inner, &count);
            for (size_t i = 0; i < count; ++i) {
                pi_buf_t lb; pi_buf_init(&lb);
                tui_append_styled(&lb, "  ", &TC_DIM, NULL, 0);
                tui_append_styled(&lb, wrapped[i], error ? &TC_ERROR : &TC_MUTED, NULL, 0);
                tui_add_padded(out, pi_buf_cstr(&lb), width, pad, NULL);
                pi_buf_free(&lb);
            }
            tui_free_lines_array(wrapped, count);
            free(line);
            if (nl == NULL) break;
            p = nl + 1;
        }
    }
    free(text);
    tui_add_blank_line(out, width, pad, NULL);
}

static void tui_render_bash_message(tui_ui_t *ui, tui_lines_t *out, const pi_json *msg) {
    int width = ui->screen.width;
    int pad = ui->output_pad;
    const char *command = pi_json_value_string(msg, "command", "");
    const char *output = pi_json_value_string(msg, "output", "");
    pi_buf_t line; pi_buf_init(&line);
    tui_begin_style(&line, &TC_BORDER, NULL, 0);
    for (int i = 0; i < width; ++i) pi_buf_append(&line, "─");
    tui_reset_style(&line);
    tui_add_blank_line(out, width, pad, NULL);
    tui_lines_add_full(out, width, pi_buf_cstr(&line));
    pi_buf_free(&line);
    pi_buf_t cmd; pi_buf_init(&cmd);
    tui_append_styled(&cmd, " $", &TC_SUCCESS, NULL, TUI_ATTR_BOLD);
    pi_buf_append_char(&cmd, ' ');
    tui_append_styled(&cmd, command, &TC_TEXT, NULL, 0);
    tui_add_padded(out, pi_buf_cstr(&cmd), width, pad, NULL);
    pi_buf_free(&cmd);
    tui_add_blank_line(out, width, pad, NULL);
    if (output != NULL && output[0] != '\0') {
        int avail = width - pad * 2; if (avail < 1) avail = 1;
        const char *p = output;
        while (*p != '\0') {
            const char *nl = strchr(p, '\n');
            size_t len = nl != NULL ? (size_t)(nl - p) : strlen(p);
            char *row = pi_strndup(p, len);
            size_t count = 0;
            char **wrapped = tui_wrap_plain(row, avail, &count);
            for (size_t i = 0; i < count; ++i) {
                pi_buf_t ob; pi_buf_init(&ob);
                tui_append_styled(&ob, wrapped[i], &TC_TEXT, NULL, 0);
                tui_add_padded(out, pi_buf_cstr(&ob), width, pad, NULL);
                pi_buf_free(&ob);
            }
            tui_free_lines_array(wrapped, count);
            free(row);
            if (nl == NULL) break;
            p = nl + 1;
        }
    }
    tui_add_blank_line(out, width, pad, NULL);
    pi_buf_t bottom; pi_buf_init(&bottom);
    tui_begin_style(&bottom, &TC_BORDER, NULL, 0);
    for (int i = 0; i < width; ++i) pi_buf_append(&bottom, "─");
    tui_reset_style(&bottom);
    tui_lines_add_full(out, width, pi_buf_cstr(&bottom));
    pi_buf_free(&bottom);
}

static void tui_render_summary_message(tui_ui_t *ui, tui_lines_t *out, const pi_json *msg, const char *label) {
    int width = ui->screen.width;
    int pad = ui->output_pad;
    char *text = pi_ai_content_text_alloc(pi_json_object_get(msg, "content"));
    if (text == NULL || text[0] == '\0') {
        free(text);
        const char *summary = pi_json_value_string(msg, "summary", NULL);
        text = pi_strdup(summary != NULL ? summary : "");
    }
    tui_add_blank_line(out, width, pad, NULL);
    pi_buf_t b; pi_buf_init(&b);
    tui_append_styled(&b, label, &TC_ACCENT, NULL, TUI_ATTR_BOLD);
    tui_add_padded(out, pi_buf_cstr(&b), width, pad, NULL);
    pi_buf_free(&b);
    if (text[0] != '\0') tui_markdown_block(out, text, width, pad, NULL, &TC_TEXT);
    tui_add_blank_line(out, width, pad, NULL);
    free(text);
}

static void tui_rebuild_transcript(tui_ui_t *ui) {
    int width = ui->screen.width > 0 ? ui->screen.width : 80;
    int pad = ui->output_pad;
    if (pad < 0) pad = 0;
    if (pad * 2 >= width) pad = 0;
    tui_lines_clear(&ui->transcript);
    if (ui->messages != NULL && ui->messages->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < ui->messages->u.array.count; ++i) {
            const pi_json *msg = ui->messages->u.array.items[i];
            const char *role = pi_json_value_string(msg, "role", "");
            if (strcmp(role, "system") == 0) continue;
            if (strcmp(role, "user") == 0) tui_render_user_message(ui, &ui->transcript, msg);
            else if (strcmp(role, "assistant") == 0) tui_render_assistant_message(ui, &ui->transcript, msg);
            else if (strcmp(role, "toolResult") == 0) tui_render_tool_result(ui, &ui->transcript, msg);
            else if (strcmp(role, "bashExecution") == 0) tui_render_bash_message(ui, &ui->transcript, msg);
            else if (strcmp(role, "compactionSummary") == 0) tui_render_summary_message(ui, &ui->transcript, msg, "Compacted history");
            else if (strcmp(role, "branchSummary") == 0) tui_render_summary_message(ui, &ui->transcript, msg, "Branch summary");
            else if (strcmp(role, "custom") == 0) {
                char *text = pi_ai_content_text_alloc(pi_json_object_get(msg, "content"));
                if (text[0] != '\0') {
                    tui_add_blank_line(&ui->transcript, width, pad, NULL);
                    tui_markdown_block(&ui->transcript, text, width, pad, NULL, &TC_MUTED);
                    tui_add_blank_line(&ui->transcript, width, pad, NULL);
                }
                free(text);
            }
        }
    }
    if (ui->busy && ((ui->live_text != NULL && ui->live_text[0] != '\0') ||
                     (ui->live_thinking != NULL && ui->live_thinking[0] != '\0'))) {
        tui_add_blank_line(&ui->transcript, width, pad, NULL);
        if (ui->live_thinking != NULL && ui->live_thinking[0] != '\0') {
            tui_render_thinking_lines(&ui->transcript, ui->live_thinking, width, pad, NULL, ui->hide_thinking);
            if (ui->live_text != NULL && ui->live_text[0] != '\0') tui_add_blank_line(&ui->transcript, width, pad, NULL);
        }
        if (ui->live_text != NULL && ui->live_text[0] != '\0') {
            tui_markdown_block(&ui->transcript, ui->live_text, width, pad, NULL, &TC_TEXT);
        }
        tui_add_blank_line(&ui->transcript, width, pad, NULL);
    }
    if (ui->error_text != NULL && ui->error_text[0] != '\0') {
        tui_add_blank_line(&ui->transcript, width, pad, NULL);
        int avail = width - pad * 2; if (avail < 1) avail = 1;
        size_t count = 0;
        char **lines = tui_wrap_plain(ui->error_text, avail, &count);
        for (size_t i = 0; i < count; ++i) {
            pi_buf_t b; pi_buf_init(&b);
            tui_append_styled(&b, lines[i], &TC_ERROR, NULL, 0);
            tui_add_padded(&ui->transcript, pi_buf_cstr(&b), width, pad, NULL);
            pi_buf_free(&b);
        }
        tui_free_lines_array(lines, count);
        tui_add_blank_line(&ui->transcript, width, pad, NULL);
    }
    if (ui->notices.count > 0) {
        tui_add_blank_line(&ui->transcript, width, pad, NULL);
        int avail = width - pad * 2; if (avail < 1) avail = 1;
        for (size_t i = 0; i < ui->notices.count; ++i) {
            const char *note = ui->notices.items[i];
            if (note == NULL || note[0] == '\0') { tui_add_blank_line(&ui->transcript, width, pad, NULL); continue; }
            size_t count = 0;
            char **lines = tui_wrap_plain(note, avail, &count);
            for (size_t j = 0; j < count; ++j) {
                pi_buf_t b; pi_buf_init(&b);
                tui_append_styled(&b, lines[j], &TC_MUTED, NULL, 0);
                tui_add_padded(&ui->transcript, pi_buf_cstr(&b), width, pad, NULL);
                pi_buf_free(&b);
            }
            tui_free_lines_array(lines, count);
        }
    }
    if (ui->overlay.kind == TUI_OVERLAY_SEARCH) tui_search_update(ui, false);
}

static char *tui_strip_ansi(const char *text) {
    pi_buf_t out;
    pi_buf_init(&out);
    if (text == NULL) return pi_buf_steal(&out);
    for (const char *p = text; *p != '\0';) {
        if ((unsigned char)*p != 0x1b) {
            pi_buf_append_char(&out, *p++);
            continue;
        }
        p++;
        if (*p == '[') {
            p++;
            while (*p != '\0' && (*p < 0x40 || *p > 0x7e)) p++;
            if (*p != '\0') p++;
        } else if (*p == ']') {
            p++;
            while (*p != '\0' && *p != '\a') {
                if (*p == '\x1b' && p[1] == '\\') { p += 2; break; }
                p++;
            }
            if (*p == '\a') p++;
        } else if (*p != '\0') {
            p++;
        }
    }
    return pi_buf_steal(&out);
}

static char *tui_highlight_search_line(const char *line, const char *query, bool current) {
    if (line == NULL || query == NULL || query[0] == '\0') return pi_strdup(line != NULL ? line : "");
    char *plain = tui_strip_ansi(line);
    char *lower_plain = pi_str_lower(plain);
    char *lower_query = pi_str_lower(query);
    size_t qlen = lower_query != NULL ? strlen(lower_query) : 0;
    size_t plen = plain != NULL ? strlen(plain) : 0;
    bool *mask = (plen > 0 && qlen > 0) ? pi_malloc(plen * sizeof(*mask)) : NULL;
    if (mask != NULL) memset(mask, 0, plen * sizeof(*mask));
    bool any = false;
    if (mask != NULL && lower_plain != NULL) {
        const char *scan = lower_plain;
        while (*scan != '\0') {
            const char *hit = strstr(scan, lower_query);
            if (hit == NULL) break;
            size_t offset = (size_t)(hit - lower_plain);
            for (size_t i = 0; i < qlen && offset + i < plen; ++i) mask[offset + i] = true;
            any = true;
            scan = hit + qlen;
        }
    }
    free(lower_plain);
    free(lower_query);
    free(plain);
    if (!any) {
        free(mask);
        return pi_strdup(line);
    }
    const char *start_code = current ? "\x1b[1;7m" : "\x1b[4m";
    const char *end_code = current ? "\x1b[22;27m" : "\x1b[24m";
    pi_buf_t out;
    pi_buf_init(&out);
    bool inside = false;
    size_t pidx = 0;
    for (const char *p = line; *p != '\0';) {
        if ((unsigned char)*p == 0x1b) {
            if (inside) { pi_buf_append(&out, end_code); inside = false; }
            const char *start = p;
            p++;
            if (*p == '[') {
                p++;
                while (*p != '\0' && (*p < 0x40 || *p > 0x7e)) p++;
                if (*p != '\0') p++;
            } else if (*p == ']') {
                p++;
                while (*p != '\0' && *p != '\a') {
                    if (*p == '\x1b' && p[1] == '\\') { p += 2; break; }
                    p++;
                }
                if (*p == '\a') p++;
            } else if (*p != '\0') {
                p++;
            }
            pi_buf_append_n(&out, start, (size_t)(p - start));
            continue;
        }
        bool matched = pidx < plen && mask[pidx];
        if (matched && !inside) { pi_buf_append(&out, start_code); inside = true; }
        else if (!matched && inside) { pi_buf_append(&out, end_code); inside = false; }
        pi_buf_append_char(&out, *p);
        pidx++;
        p++;
    }
    if (inside) pi_buf_append(&out, end_code);
    free(mask);
    return pi_buf_steal(&out);
}

static void tui_search_clear(tui_ui_t *ui) {
    free(ui->search_lines);
    ui->search_lines = NULL;
    ui->search_count = 0;
    ui->search_cap = 0;
    ui->search_selected = 0;
}

static void tui_search_scroll_to(tui_ui_t *ui, size_t line) {
    size_t total = ui->transcript.count;
    if (total == 0) return;
    if (line >= total) line = total - 1;
    size_t visible = (size_t)(ui->screen.height > 0 ? ui->screen.height / 2 : 10);
    if (visible < 3) visible = 3;
    size_t end = total > ui->chat_scroll ? total - ui->chat_scroll : 0;
    size_t start = end > visible ? end - visible : 0;
    if (line >= start && line < end) return;
    size_t desired_end = line + (visible > 2 ? visible - 2 : 1);
    if (desired_end > total) desired_end = total;
    ui->chat_scroll = total - desired_end;
}

static void tui_search_update(tui_ui_t *ui, bool reset_selection) {
    ui->search_count = 0;
    const char *query = ui->overlay.filter != NULL ? ui->overlay.filter : "";
    if (query[0] == '\0') {
        ui->search_selected = 0;
        return;
    }
    char *needle = pi_str_lower(query);
    for (size_t i = 0; needle != NULL && i < ui->transcript.count; ++i) {
        char *plain = tui_strip_ansi(ui->transcript.items[i]);
        char *lower = pi_str_lower(plain);
        bool match = lower != NULL && strstr(lower, needle) != NULL;
        free(lower);
        free(plain);
        if (!match) continue;
        if (ui->search_count == ui->search_cap) {
            size_t cap = ui->search_cap == 0 ? 16 : ui->search_cap * 2;
            ui->search_lines = pi_realloc(ui->search_lines, cap * sizeof(size_t));
            ui->search_cap = cap;
        }
        ui->search_lines[ui->search_count++] = i;
    }
    free(needle);
    if (ui->search_count == 0) {
        ui->search_selected = 0;
        return;
    }
    if (reset_selection || ui->search_selected >= ui->search_count) ui->search_selected = 0;
    tui_search_scroll_to(ui, ui->search_lines[ui->search_selected]);
}

static void tui_search_move(tui_ui_t *ui, int direction) {
    if (ui->search_count == 0) return;
    if (direction > 0) ui->search_selected = (ui->search_selected + 1) % ui->search_count;
    else ui->search_selected = (ui->search_selected + ui->search_count - 1) % ui->search_count;
    tui_search_scroll_to(ui, ui->search_lines[ui->search_selected]);
}

static char *tui_search_current_preview(tui_ui_t *ui) {
    if (ui->search_count == 0 || ui->search_selected >= ui->search_count) return pi_strdup("");
    size_t line = ui->search_lines[ui->search_selected];
    if (line >= ui->transcript.count) return pi_strdup("");
    char *plain = tui_strip_ansi(ui->transcript.items[line]);
    char *trimmed = pi_str_trim_dup(plain);
    free(plain);
    return trimmed;
}

static void tui_load_messages(tui_ui_t *ui) {
    pi_json_free(ui->messages);
    ui->messages = pi_ca_session_context_messages(ui->runtime->session);
    if (ui->messages == NULL) ui->messages = pi_json_new_array();
    tui_rebuild_transcript(ui);
}

static void tui_append_notice(tui_ui_t *ui, const char *text) {
    if (ui == NULL || text == NULL) return;
    if (ui->notices.count > 0) pi_strlist_push(&ui->notices, "");
    const char *p = text;
    while (true) {
        const char *nl = strchr(p, '\n');
        size_t len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char *line = pi_strndup(p, len);
        pi_strlist_push_owned(&ui->notices, line);
        if (nl == NULL) break;
        p = nl + 1;
    }
    tui_rebuild_transcript(ui);
}

/* ------------------------------------------------------------------ */
/* Slash autocomplete                                                  */
/* ------------------------------------------------------------------ */

static void tui_ac_refresh(tui_ui_t *ui) {
    ui->ac_match_count = 0;
    ui->ac_open = false;
    if (ui->ac_dismissed) return;
    char *text = pi_editor_get_text(&ui->editor);
    size_t len = strlen(text);
    if (len == 0 || text[0] != '/' || ui->editor.row != 0 || ui->editor.col != len) {
        free(text);
        return;
    }
    for (size_t i = 0; i < len; ++i) {
        if (isspace((unsigned char)text[i])) { free(text); return; }
    }
    char *query = pi_str_lower(text + 1);
    for (size_t i = 0; i < ui->command_count; ++i) {
        tui_command_t *cmd = &ui->commands[i];
        char *lower = pi_str_lower(cmd->name);
        bool match = query[0] == '\0' || strstr(lower, query) != NULL || pi_fuzzy_match(query, lower).matches;
        free(lower);
        if (!match) continue;
        if (ui->ac_match_count == ui->ac_match_cap) {
            size_t cap = ui->ac_match_cap == 0 ? 32 : ui->ac_match_cap * 2;
            ui->ac_matches = pi_realloc(ui->ac_matches, cap * sizeof(size_t));
            ui->ac_match_cap = cap;
        }
        ui->ac_matches[ui->ac_match_count++] = i;
    }
    free(query);
    free(text);
    if (ui->ac_match_count > 0) {
        ui->ac_open = true;
        if (ui->ac_selected >= ui->ac_match_count) ui->ac_selected = ui->ac_match_count - 1;
    }
}

static tui_command_t *tui_ac_selected_command(tui_ui_t *ui) {
    if (!ui->ac_open || ui->ac_selected >= ui->ac_match_count) return NULL;
    size_t index = ui->ac_matches[ui->ac_selected];
    return index < ui->command_count ? &ui->commands[index] : NULL;
}

static int tui_ac_visible_limit(tui_ui_t *ui) {
    int limit = ui->autocomplete_max;
    if (limit < 3) limit = 3;
    if (limit > 20) limit = 20;
    return limit;
}

static void tui_ac_render(tui_ui_t *ui, tui_lines_t *out, int width) {
    if (!ui->ac_open || ui->ac_match_count == 0) return;
    int max_visible = tui_ac_visible_limit(ui);
    size_t start = ui->ac_selected >= (size_t)max_visible ? ui->ac_selected - (size_t)max_visible + 1 : 0;
    size_t end = start + (size_t)max_visible;
    if (end > ui->ac_match_count) end = ui->ac_match_count;
    if (end - start < (size_t)max_visible) start = end >= (size_t)max_visible ? end - (size_t)max_visible : 0;
    size_t primary_width = 0;
    for (size_t i = 0; i < ui->ac_match_count; ++i) {
        tui_command_t *cmd = &ui->commands[ui->ac_matches[i]];
        size_t w = strlen(cmd->name);
        if (w > primary_width) primary_width = w;
    }
    primary_width += 2;
    for (size_t i = start; i < end; ++i) {
        tui_command_t *cmd = &ui->commands[ui->ac_matches[i]];
        bool selected = i == ui->ac_selected;
        pi_buf_t b; pi_buf_init(&b);
        if (selected) tui_begin_style(&b, &TC_ACCENT, NULL, 0);
        else tui_begin_style(&b, &TC_TEXT, NULL, 0);
        pi_buf_append(&b, selected ? "→ " : "  ");
        pi_buf_append(&b, cmd->name);
        size_t name_w = strlen(cmd->name);
        for (size_t p = name_w; p < primary_width; ++p) pi_buf_append_char(&b, ' ');
        char *desc = NULL;
        if (cmd->arg_hint != NULL && cmd->arg_hint[0] != '\0') {
            desc = pi_asprintf("%s — %s", cmd->arg_hint, cmd->description != NULL ? cmd->description : "");
        } else {
            desc = pi_strdup(cmd->description != NULL ? cmd->description : "");
        }
        if (selected) {
            pi_buf_append(&b, desc);
            tui_reset_style(&b);
        } else {
            tui_reset_style(&b);
            tui_begin_style(&b, &TC_MUTED, NULL, 0);
            pi_buf_append(&b, desc);
            tui_reset_style(&b);
        }
        free(desc);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
    }
    if (ui->ac_match_count > (size_t)max_visible) {
        char *scroll = pi_asprintf("  (%zu/%zu)", ui->ac_selected + 1, ui->ac_match_count);
        pi_buf_t b; pi_buf_init(&b);
        tui_append_styled(&b, scroll, &TC_MUTED, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        free(scroll);
    }
}

/* ------------------------------------------------------------------ */
/* @file autocomplete                                                  */
/* ------------------------------------------------------------------ */

typedef struct tui_file_candidate {
    const char *relative;
    bool is_dir;
    double score;
    int depth;
    size_t length;
} tui_file_candidate_t;

static void tui_file_ac_clear(tui_ui_t *ui) {
    for (size_t i = 0; i < ui->file_ac_count; ++i) {
        free(ui->file_ac_matches[i].label);
        free(ui->file_ac_matches[i].description);
        free(ui->file_ac_matches[i].value);
    }
    free(ui->file_ac_matches);
    ui->file_ac_matches = NULL;
    ui->file_ac_count = 0;
    ui->file_ac_cap = 0;
}

static bool tui_file_ac_token(const tui_ui_t *ui, size_t *row_out, size_t *start_out,
                              size_t *end_out, char **query_out, bool *quoted_out) {
    if (ui->editor.line_count == 0 || ui->editor.row >= ui->editor.line_count) return false;
    const char *line = ui->editor.lines[ui->editor.row];
    if (line == NULL) line = "";
    size_t len = strlen(line);
    size_t end = ui->editor.col <= len ? ui->editor.col : len;
    if (end == 0) return false;
    bool in_quotes = false;
    size_t quote_start = 0;
    for (size_t i = 0; i < end; ++i) {
        if (line[i] != '"') continue;
        in_quotes = !in_quotes;
        if (in_quotes) quote_start = i;
    }
    size_t start = end;
    size_t query_start = end;
    bool quoted = false;
    if (in_quotes) {
        if (quote_start == 0 || line[quote_start - 1] != '@') return false;
        size_t at = quote_start - 1;
        if (at > 0) {
            unsigned char prev = (unsigned char)line[at - 1];
            if (!(isspace(prev) || prev == '(' || prev == '[' || prev == '{' ||
                  prev == '\'' || prev == '`' || prev == ',' || prev == ';')) return false;
        }
        start = at;
        query_start = quote_start + 1;
        quoted = true;
    } else {
        while (start > 0) {
            unsigned char c = (unsigned char)line[start - 1];
            if (isspace(c) || c == '(' || c == '[' || c == '{' || c == '"' ||
                c == '\'' || c == '`' || c == ',' || c == ';') {
                break;
            }
            start--;
        }
        if (line[start] != '@' || start + 1 > end) return false;
        for (size_t i = start + 1; i < end; ++i) {
            if (line[i] == '"' || line[i] == '\'') return false;
        }
        query_start = start + 1;
    }
    if (query_start > end) query_start = end;
    if (query_out != NULL) *query_out = pi_strndup(line + query_start, end - query_start);
    if (row_out != NULL) *row_out = ui->editor.row;
    if (start_out != NULL) *start_out = start;
    if (end_out != NULL) *end_out = end;
    if (quoted_out != NULL) *quoted_out = quoted;
    return true;
}

static int tui_file_candidate_cmp(const void *left, const void *right) {
    const tui_file_candidate_t *a = left;
    const tui_file_candidate_t *b = right;
    if (a->score > b->score) return -1;
    if (a->score < b->score) return 1;
    if (a->depth != b->depth) return a->depth < b->depth ? -1 : 1;
    if (a->length != b->length) return a->length < b->length ? -1 : 1;
    return strcmp(a->relative, b->relative);
}

static double tui_file_candidate_score(const char *basename, const char *query, bool is_dir) {
    if (query[0] == '\0') return 1.0;
    char *base_lower = pi_str_lower(basename);
    char *query_lower = pi_str_lower(query);
    double score = 0.0;
    if (base_lower != NULL && query_lower != NULL) {
        if (strcmp(base_lower, query_lower) == 0) score = 100.0;
        else if (strncmp(base_lower, query_lower, strlen(query_lower)) == 0) score = 80.0;
        else if (strstr(base_lower, query_lower) != NULL) score = 50.0;
        else {
            FuzzyMatch match = pi_fuzzy_match(query, basename);
            if (match.matches) score = 10.0;
        }
    }
    if (is_dir && score > 0.0) score += 10.0;
    free(base_lower);
    free(query_lower);
    return score;
}

static void tui_file_ac_build(tui_ui_t *ui, const char *query) {
    pi_ca_runtime_t *runtime = ui->runtime;
    const char *last_slash = strrchr(query, '/');
    char *display_base = NULL;
    char *suffix = NULL;
    char *root = NULL;
    if (last_slash != NULL) {
        display_base = pi_strndup(query, (size_t)(last_slash - query) + 1);
        suffix = pi_strdup(last_slash + 1);
        if (display_base[0] == '~' || display_base[0] == '/') root = pi_path_expand_home(display_base);
        else root = pi_path_join(runtime->cwd, display_base);
    } else if (query[0] == '~' && query[1] == '\0') {
        display_base = pi_strdup("~/");
        suffix = pi_strdup("");
        root = pi_path_expand_home("~/");
    } else {
        display_base = pi_strdup("");
        suffix = pi_strdup(query);
        root = pi_strdup(runtime->cwd);
    }
    if (root == NULL || !pi_path_is_dir(root)) {
        free(display_base);
        free(suffix);
        free(root);
        return;
    }

    pi_strlist_t paths;
    pi_strlist_init(&paths);
    pi_ca_collect_files(root, &paths, 20000);
    tui_file_candidate_t *candidates = NULL;
    size_t candidate_count = 0;
    if (paths.count > 0) candidates = pi_malloc(paths.count * sizeof(*candidates));
    for (size_t i = 0; i < paths.count; ++i) {
        const char *relative = paths.items[i];
        char *basename = pi_path_basename(relative);
        char *full = pi_path_join(root, relative);
        struct stat st;
        bool is_dir = stat(full, &st) == 0 && S_ISDIR(st.st_mode);
        double score = tui_file_candidate_score(basename, suffix, is_dir);
        if (score > 0.0) {
            tui_file_candidate_t *candidate = &candidates[candidate_count++];
            candidate->relative = relative;
            candidate->is_dir = is_dir;
            candidate->score = score;
            candidate->length = strlen(relative);
            candidate->depth = 1;
            for (const char *p = relative; *p != '\0'; ++p) {
                if (*p == '/') candidate->depth++;
            }
        }
        free(basename);
        free(full);
    }
    if (candidate_count > 1) {
        qsort(candidates, candidate_count, sizeof(*candidates), tui_file_candidate_cmp);
    }
    size_t limit = candidate_count > 20 ? 20 : candidate_count;
    for (size_t i = 0; i < limit; ++i) {
        const tui_file_candidate_t *candidate = &candidates[i];
        const char *relative = candidate->relative;
        char *basename = pi_path_basename(relative);
        char *display = pi_asprintf("%s%s", display_base, relative);
        if (ui->file_ac_count == ui->file_ac_cap) {
            size_t cap = ui->file_ac_cap == 0 ? 8 : ui->file_ac_cap * 2;
            ui->file_ac_matches = pi_realloc(ui->file_ac_matches, cap * sizeof(*ui->file_ac_matches));
            ui->file_ac_cap = cap;
        }
        tui_file_match_t *match = &ui->file_ac_matches[ui->file_ac_count++];
        memset(match, 0, sizeof(*match));
        match->label = candidate->is_dir ? pi_asprintf("%s/", basename) : pi_strdup(basename);
        match->description = pi_strdup(display);
        match->value = candidate->is_dir ? pi_asprintf("%s/", display) : pi_strdup(display);
        match->is_dir = candidate->is_dir;
        match->score = candidate->score;
        match->depth = candidate->depth;
        free(basename);
        free(display);
    }
    free(candidates);
    pi_strlist_free(&paths);
    free(display_base);
    free(suffix);
    free(root);
}

static void tui_file_ac_refresh(tui_ui_t *ui) {
    ui->file_ac_open = false;
    tui_file_ac_clear(ui);
    if (ui->file_ac_dismissed || ui->ac_open) return;
    size_t row = 0, start = 0, end = 0;
    bool quoted = false;
    char *query = NULL;
    if (!tui_file_ac_token(ui, &row, &start, &end, &query, &quoted)) return;
    tui_file_ac_build(ui, query);
    free(query);
    if (ui->file_ac_count == 0) return;
    if (ui->file_ac_selected >= ui->file_ac_count) ui->file_ac_selected = ui->file_ac_count - 1;
    ui->file_ac_row = row;
    ui->file_ac_start = start;
    ui->file_ac_end = end;
    ui->file_ac_quoted = quoted;
    ui->file_ac_open = true;
}

static bool tui_file_ac_accept(tui_ui_t *ui) {
    if (!ui->file_ac_open || ui->file_ac_selected >= ui->file_ac_count) return false;
    const tui_file_match_t *match = &ui->file_ac_matches[ui->file_ac_selected];
    bool quoted = ui->file_ac_quoted || strpbrk(match->value, " \t\n") != NULL;
    const char *line = ui->editor.line_count > 0 && ui->editor.row < ui->editor.line_count
        ? ui->editor.lines[ui->editor.row] : "";
    size_t line_len = line != NULL ? strlen(line) : 0;
    size_t end = ui->file_ac_end;
    bool consume_closing = quoted && end < line_len && line[end] == '"';
    pi_buf_t replacement;
    pi_buf_init(&replacement);
    pi_buf_append(&replacement, quoted ? "@\"" : "@");
    pi_buf_append(&replacement, match->value);
    if (quoted) pi_buf_append_char(&replacement, '"');
    if (!match->is_dir) pi_buf_append_char(&replacement, ' ');
    pi_editor_replace_range(&ui->editor, ui->file_ac_row, ui->file_ac_start,
                            consume_closing ? end + 1 : end, pi_buf_cstr(&replacement));
    if (quoted && match->is_dir && replacement.len > 0) {
        /* Keep the cursor inside the closing quote so typed characters continue
         * completing the same quoted path. */
        ui->editor.col = ui->file_ac_start + replacement.len - 1;
    }
    pi_buf_free(&replacement);
    ui->file_ac_open = false;
    ui->file_ac_dismissed = true;
    ui->file_ac_selected = 0;
    return true;
}

static void tui_file_ac_render(tui_ui_t *ui, tui_lines_t *out, int width) {
    if (!ui->file_ac_open || ui->file_ac_count == 0) return;
    int max_visible = tui_ac_visible_limit(ui);
    size_t start = ui->file_ac_selected >= (size_t)max_visible
        ? ui->file_ac_selected - (size_t)max_visible + 1 : 0;
    size_t end = start + (size_t)max_visible;
    if (end > ui->file_ac_count) end = ui->file_ac_count;
    if (end - start < (size_t)max_visible) {
        start = end >= (size_t)max_visible ? end - (size_t)max_visible : 0;
    }
    size_t primary_width = 0;
    for (size_t i = start; i < end; ++i) {
        size_t w = strlen(ui->file_ac_matches[i].label);
        if (w > primary_width) primary_width = w;
    }
    primary_width += 2;
    for (size_t i = start; i < end; ++i) {
        const tui_file_match_t *match = &ui->file_ac_matches[i];
        bool selected = i == ui->file_ac_selected;
        pi_buf_t b;
        pi_buf_init(&b);
        if (selected) tui_begin_style(&b, &TC_ACCENT, NULL, 0);
        else tui_begin_style(&b, &TC_TEXT, NULL, 0);
        pi_buf_append(&b, selected ? "→ " : "  ");
        pi_buf_append(&b, match->label);
        for (size_t p = strlen(match->label); p < primary_width; ++p) pi_buf_append_char(&b, ' ');
        if (selected) {
            pi_buf_append(&b, match->description);
            tui_reset_style(&b);
        } else {
            tui_reset_style(&b);
            tui_begin_style(&b, &TC_MUTED, NULL, 0);
            pi_buf_append(&b, match->description);
            tui_reset_style(&b);
        }
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
    }
    if (ui->file_ac_count > (size_t)max_visible) {
        char *scroll = pi_asprintf("  (%zu/%zu)", ui->file_ac_selected + 1, ui->file_ac_count);
        pi_buf_t b;
        pi_buf_init(&b);
        tui_append_styled(&b, scroll, &TC_MUTED, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        free(scroll);
    }
}

/* ------------------------------------------------------------------ */
/* Overlay helpers and model/thinking/session selectors                */
/* ------------------------------------------------------------------ */

static void tui_item_free(tui_item_t *item) {
    free(item->label);
    free(item->secondary);
    free(item->detail);
    free(item->value);
    memset(item, 0, sizeof(*item));
}

static void tui_overlay_clear(tui_ui_t *ui) {
    tui_overlay_t *ov = &ui->overlay;
    if (ov->kind == TUI_OVERLAY_SEARCH) tui_search_clear(ui);
    if (ov->kind == TUI_OVERLAY_MISSING_CWD) {
        free(ui->pending_session_path);
        ui->pending_session_path = NULL;
    }
    if (ov->kind == TUI_OVERLAY_CONFIRM_DELETE) {
        free(ui->sessions_delete_path);
        ui->sessions_delete_path = NULL;
    }
    if (ov->kind == TUI_OVERLAY_AUTH_INPUT) {
        free(ui->auth_provider);
        ui->auth_provider = NULL;
    }
    if (ov->kind == TUI_OVERLAY_TREE_LABEL) {
        free(ui->tree_label_target);
        ui->tree_label_target = NULL;
    }
    for (size_t i = 0; i < ov->count; ++i) tui_item_free(&ov->items[i]);
    free(ov->items);
    free(ov->filtered);
    free(ov->filter);
    free(ov->note);
    memset(ov, 0, sizeof(*ov));
    ov->kind = TUI_OVERLAY_NONE;
}

static void tui_overlay_add_item(tui_ui_t *ui, const char *label, const char *secondary,
                                 const char *detail, const char *value, bool checked) {
    tui_overlay_t *ov = &ui->overlay;
    if (ov->count == ov->cap) {
        size_t cap = ov->cap == 0 ? 32 : ov->cap * 2;
        ov->items = pi_realloc(ov->items, cap * sizeof(*ov->items));
        ov->cap = cap;
    }
    tui_item_t *item = &ov->items[ov->count++];
    memset(item, 0, sizeof(*item));
    item->label = pi_strdup(label != NULL ? label : "");
    item->secondary = secondary != NULL ? pi_strdup(secondary) : NULL;
    item->detail = detail != NULL ? pi_strdup(detail) : NULL;
    item->value = value != NULL ? pi_strdup(value) : NULL;
    item->checked = checked;
}

static char *tui_single_line(const char *text, size_t max_width) {
    if (text == NULL) return pi_strdup("");
    char *copy = pi_strdup(text);
    for (char *p = copy; *p != '\0'; ++p) {
        unsigned char c = (unsigned char)*p;
        if (c == '\n' || c == '\r' || c == '\t' || c < 32) *p = ' ';
    }
    char *trimmed = pi_str_trim_dup(copy);
    free(copy);
    char *result = pi_utf8_truncate(trimmed, max_width, "");
    free(trimmed);
    return result;
}

static bool tui_item_match_score(const tui_item_t *item, const char *query,
                                 bool label_only, bool include_detail, double *score_out) {
    if (score_out != NULL) *score_out = 0.0;
    if (query == NULL || query[0] == '\0') return true;
    const char *fields[3] = {item->label, item->secondary, include_detail ? item->detail : NULL};
    int limit = label_only ? 1 : (include_detail ? 3 : 2);
    bool found = false;
    double best = 0.0;
    for (int i = 0; i < limit; ++i) {
        if (fields[i] == NULL || fields[i][0] == '\0') continue;
        char *lower = pi_str_lower(fields[i]);
        FuzzyMatch match = pi_fuzzy_match(query, lower);
        free(lower);
        if (!match.matches) continue;
        if (!found || match.score < best) best = match.score;
        found = true;
    }
    if (found && score_out != NULL) *score_out = best;
    return found;
}

static void tui_overlay_refilter(tui_ui_t *ui, bool reset_selected) {
    tui_overlay_t *ov = &ui->overlay;
    free(ov->filtered);
    ov->filtered = ov->count > 0 ? pi_malloc(ov->count * sizeof(size_t)) : NULL;
    ov->filtered_count = 0;
    bool label_only = ov->kind == TUI_OVERLAY_SETTINGS;
    bool include_detail = ov->kind != TUI_OVERLAY_SETTINGS && ov->kind != TUI_OVERLAY_SESSIONS;
    /* Session searches rank results by fuzzy score in every sort mode so a
     * direct name/message match is never outranked by a cwd-only match. The
     * persisted sort order (Threaded/Recent/Relevance) selects the ordering
     * of unfiltered lists. */
    bool relevance = ov->kind == TUI_OVERLAY_SESSIONS &&
                     ov->filter != NULL && ov->filter[0] != '\0';
    double *scores = relevance && ov->count > 0 ? pi_malloc(ov->count * sizeof(double)) : NULL;
    for (size_t i = 0; i < ov->count; ++i) {
        double score = 0.0;
        if (tui_item_match_score(&ov->items[i], ov->filter, label_only, include_detail, &score)) {
            if (scores != NULL) scores[i] = score;
            ov->filtered[ov->filtered_count++] = i;
        }
    }
    if (scores != NULL) {
        for (size_t i = 1; i < ov->filtered_count; ++i) {
            size_t item = ov->filtered[i];
            double score = scores[item];
            size_t j = i;
            while (j > 0 && scores[ov->filtered[j - 1]] > score) {
                ov->filtered[j] = ov->filtered[j - 1];
                j--;
            }
            ov->filtered[j] = item;
        }
        free(scores);
    }
    if (reset_selected) ov->selected = 0;
    if (ov->filtered_count == 0) ov->selected = 0;
    else if (ov->selected >= ov->filtered_count) ov->selected = ov->filtered_count - 1;
}

static tui_item_t *tui_overlay_selected(tui_ui_t *ui) {
    tui_overlay_t *ov = &ui->overlay;
    if (ov->filtered_count == 0 || ov->selected >= ov->filtered_count) return NULL;
    return &ov->items[ov->filtered[ov->selected]];
}

static void tui_overlay_move(tui_ui_t *ui, int delta) {
    tui_overlay_t *ov = &ui->overlay;
    if (ov->filtered_count == 0) return;
    long long next = (long long)ov->selected + delta;
    long long count = (long long)ov->filtered_count;
    while (next < 0) next += count;
    while (next >= count) next -= count;
    ov->selected = (size_t)next;
}

static void tui_open_model_selector(tui_ui_t *ui) {
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_MODEL;
    ui->overlay.max_visible = 10;
    const pi_ai_model_t **models = NULL;
    size_t count = tui_collect_models(ui, &models, false);
    size_t *order = count > 0 ? pi_malloc(count * sizeof(size_t)) : NULL;
    size_t order_count = 0;
    size_t current_index = SIZE_MAX;
    size_t default_index = SIZE_MAX;
    const char *default_provider = pi_ca_settings_string(&ui->runtime->settings, "defaultProvider", NULL);
    const char *default_model = pi_ca_settings_string(&ui->runtime->settings, "defaultModel", NULL);
    for (size_t i = 0; i < count; ++i) {
        if (ui->runtime->model != NULL && strcmp(ui->runtime->model->provider, models[i]->provider) == 0 &&
            strcmp(ui->runtime->model->id, models[i]->id) == 0) current_index = i;
        if (default_provider != NULL && default_model != NULL &&
            strcmp(default_provider, models[i]->provider) == 0 && strcmp(default_model, models[i]->id) == 0) default_index = i;
    }
    if (current_index != SIZE_MAX) order[order_count++] = current_index;
    if (default_index != SIZE_MAX && default_index != current_index) order[order_count++] = default_index;
    for (size_t i = 0; i < count; ++i) {
        if (i == current_index || i == default_index) continue;
        order[order_count++] = i;
    }
    for (size_t k = 0; k < order_count; ++k) {
        const pi_ai_model_t *model = models[order[k]];
        bool current = ui->runtime->model != NULL && strcmp(ui->runtime->model->provider, model->provider) == 0 &&
                       strcmp(ui->runtime->model->id, model->id) == 0;
        char *value = pi_asprintf("%s/%s", model->provider, model->id);
        char *detail = pi_asprintf("Model Name: %s", model->name != NULL ? model->name : model->id);
        tui_overlay_add_item(ui, model->id, model->provider, detail, value, current);
        free(value); free(detail);
    }
    free(order);
    free(models);
    tui_overlay_refilter(ui, true);
    ui->overlay.selected = 0;
    ui->overlay.note = pi_strdup("Model catalogs refreshed.");
}

static void tui_scoped_models_count(const tui_overlay_t *ov, size_t *available_out,
                                    size_t *enabled_out, size_t *unavailable_out) {
    size_t available = 0, enabled = 0, unavailable = 0;
    for (size_t i = 0; i < ov->count; ++i) {
        const tui_item_t *item = &ov->items[i];
        if (item->unavailable) {
            if (item->checked) unavailable++;
            continue;
        }
        available++;
        if (item->checked) enabled++;
    }
    if (available_out != NULL) *available_out = available;
    if (enabled_out != NULL) *enabled_out = enabled;
    if (unavailable_out != NULL) *unavailable_out = unavailable;
}

static void tui_scoped_models_update_note(tui_ui_t *ui) {
    tui_overlay_t *ov = &ui->overlay;
    size_t available = 0, enabled = 0, unavailable = 0;
    tui_scoped_models_count(ov, &available, &enabled, &unavailable);
    free(ov->note);
    if (available == 0 && unavailable == 0) {
        ov->note = pi_strdup("No models available. Use /login to add providers.");
    } else if (available > 0 && enabled == available && unavailable == 0) {
        ov->note = pi_strdup("All available models enabled · session-only · Ctrl+S saves to settings.");
    } else if (unavailable > 0) {
        ov->note = pi_asprintf("%zu/%zu models enabled · %zu unavailable · session-only · Ctrl+S saves to settings.",
                               enabled, available, unavailable);
    } else {
        ov->note = pi_asprintf("%zu/%zu models enabled · session-only · Ctrl+S saves to settings.",
                               enabled, available);
    }
}

static void tui_scoped_models_sync(tui_ui_t *ui) {
    tui_overlay_t *ov = &ui->overlay;
    pi_ca_runtime_t *runtime = ui->runtime;
    size_t available = 0, enabled = 0, unavailable = 0;
    tui_scoped_models_count(ov, &available, &enabled, &unavailable);
    (void)unavailable;
    if (enabled == 0 || (available > 0 && enabled == available)) {
        free(runtime->models_scope);
        runtime->models_scope = NULL;
    } else {
        pi_buf_t scope;
        pi_buf_init(&scope);
        for (size_t i = 0; i < ov->count; ++i) {
            const tui_item_t *item = &ov->items[i];
            if (!item->checked || item->value == NULL || item->value[0] == '\0') continue;
            if (scope.len > 0) pi_buf_append_char(&scope, ',');
            if (!(item->unavailable && !item->exact_id)) pi_buf_append_char(&scope, '=');
            pi_buf_append(&scope, item->value);
        }
        free(runtime->models_scope);
        runtime->models_scope = scope.len > 0 ? pi_buf_steal(&scope) : NULL;
        pi_buf_free(&scope);
    }
    tui_scoped_models_update_note(ui);
}

static void tui_scoped_models_toggle(tui_ui_t *ui) {
    tui_item_t *item = tui_overlay_selected(ui);
    if (item == NULL) return;
    item->checked = !item->checked;
    tui_scoped_models_sync(ui);
}

static void tui_scoped_models_set_matching(tui_ui_t *ui, bool checked) {
    tui_overlay_t *ov = &ui->overlay;
    if (ov->filter != NULL && ov->filter[0] != '\0') {
        for (size_t k = 0; k < ov->filtered_count; ++k) ov->items[ov->filtered[k]].checked = checked;
    } else {
        for (size_t i = 0; i < ov->count; ++i) ov->items[i].checked = checked;
    }
    tui_scoped_models_sync(ui);
}

static void tui_scoped_models_enable_all(tui_ui_t *ui) { tui_scoped_models_set_matching(ui, true); }
static void tui_scoped_models_clear_all(tui_ui_t *ui) { tui_scoped_models_set_matching(ui, false); }

static void tui_scoped_models_toggle_provider(tui_ui_t *ui) {
    tui_overlay_t *ov = &ui->overlay;
    tui_item_t *selected = tui_overlay_selected(ui);
    if (selected == NULL || selected->unavailable || selected->value == NULL) return;
    const char *slash = strchr(selected->value, '/');
    if (slash == NULL) return;
    size_t prefix_len = (size_t)(slash - selected->value) + 1;
    char *prefix = pi_strndup(selected->value, prefix_len);
    bool all_enabled = true;
    for (size_t i = 0; i < ov->count; ++i) {
        tui_item_t *item = &ov->items[i];
        if (item->unavailable || item->value == NULL || strncmp(item->value, prefix, prefix_len) != 0) continue;
        if (!item->checked) { all_enabled = false; break; }
    }
    for (size_t i = 0; i < ov->count; ++i) {
        tui_item_t *item = &ov->items[i];
        if (item->unavailable || item->value == NULL || strncmp(item->value, prefix, prefix_len) != 0) continue;
        item->checked = !all_enabled;
    }
    free(prefix);
    tui_scoped_models_sync(ui);
}

static void tui_scoped_models_move(tui_ui_t *ui, int delta) {
    tui_overlay_t *ov = &ui->overlay;
    pi_ca_runtime_t *runtime = ui->runtime;
    if (runtime->models_scope == NULL || runtime->models_scope[0] == '\0') return;
    tui_item_t *selected = tui_overlay_selected(ui);
    if (selected == NULL || !selected->checked || ov->selected >= ov->filtered_count) return;
    size_t item_index = ov->filtered[ov->selected];
    long next = (long)item_index + delta;
    while (next >= 0 && (size_t)next < ov->count && !ov->items[next].checked) next += delta;
    if (next < 0 || (size_t)next >= ov->count) return;
    tui_item_t tmp = ov->items[item_index];
    ov->items[item_index] = ov->items[(size_t)next];
    ov->items[(size_t)next] = tmp;
    tui_overlay_refilter(ui, false);
    for (size_t k = 0; k < ov->filtered_count; ++k) {
        if (ov->filtered[k] == (size_t)next) { ov->selected = k; break; }
    }
    tui_scoped_models_sync(ui);
}

static void tui_save_scoped_models(tui_ui_t *ui) {
    tui_overlay_t *ov = &ui->overlay;
    if (ov->count == 0) {
        free(ov->note);
        ov->note = pi_strdup("No models available to save.");
        return;
    }
    size_t available = 0, enabled = 0, unavailable = 0;
    tui_scoped_models_count(ov, &available, &enabled, &unavailable);
    if (available > 0 && enabled == available && unavailable == 0) {
        tui_remove_setting_value(ui, "enabledModels");
    } else {
        pi_json *array = pi_json_new_array();
        for (size_t i = 0; i < ov->count; ++i) {
            const tui_item_t *item = &ov->items[i];
            if (item->checked && item->value != NULL && item->value[0] != '\0') {
                pi_json_array_push_cstr(array, item->value);
            }
        }
        tui_save_setting_value(ui, "enabledModels", array);
        pi_json_free(array);
    }
    free(ov->note);
    ov->note = pi_strdup("Model selection saved to settings.");
}

static void tui_scoped_models_add_model_item(tui_ui_t *ui, const pi_ai_model_t *model, bool checked) {
    char *value = pi_asprintf("%s/%s", model->provider, model->id);
    char *detail = pi_asprintf("Model Name: %s", model->name != NULL ? model->name : model->id);
    tui_overlay_add_item(ui, model->id, model->provider, detail, value, checked);
    tui_overlay_t *ov = &ui->overlay;
    tui_item_t *item = &ov->items[ov->count - 1];
    item->unavailable = false;
    item->exact_id = true;
    free(value);
    free(detail);
}

static void tui_scoped_models_add_unavailable_item(tui_ui_t *ui, const char *token) {
    bool exact = token[0] == '=';
    const char *display = exact ? token + 1 : token;
    char *value = pi_strdup(display);
    tui_overlay_add_item(ui, display, "unavailable", "Model unavailable", value, true);
    tui_overlay_t *ov = &ui->overlay;
    tui_item_t *item = &ov->items[ov->count - 1];
    item->unavailable = true;
    item->exact_id = exact;
    free(value);
}

static void tui_open_scoped_models_selector(tui_ui_t *ui) {
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_SCOPED_MODELS;
    ui->overlay.max_visible = 10;
    const pi_ai_model_t **available = NULL;
    size_t available_count = tui_collect_models(ui, &available, false);
    bool *added = available_count > 0 ? pi_malloc(available_count * sizeof(*added)) : NULL;
    for (size_t i = 0; i < available_count; ++i) added[i] = false;
    const char *scope = ui->runtime->models_scope;
    bool unscoped = scope == NULL || scope[0] == '\0';
    if (!unscoped) {
        pi_strlist_t tokens;
        pi_strlist_init(&tokens);
        pi_glob_split_patterns(scope, &tokens);
        for (size_t t = 0; t < tokens.count; ++t) {
            bool matches_any = false;
            for (size_t i = 0; i < available_count; ++i) {
                if (!pi_ca_model_matches_scope_token(available[i], tokens.items[t])) continue;
                matches_any = true;
                if (added[i]) continue;
                added[i] = true;
                tui_scoped_models_add_model_item(ui, available[i], true);
            }
            if (!matches_any) tui_scoped_models_add_unavailable_item(ui, tokens.items[t]);
        }
        pi_strlist_free(&tokens);
    }
    for (size_t i = 0; i < available_count; ++i) {
        if (!added[i]) tui_scoped_models_add_model_item(ui, available[i], unscoped);
    }
    free(added);
    free(available);
    tui_overlay_refilter(ui, true);
    ui->overlay.selected = 0;
    tui_scoped_models_update_note(ui);
}
static char *tui_auth_path(tui_ui_t *ui) {
    return pi_path_join(ui->runtime->agent_dir, "auth.json");
}

static pi_json *tui_auth_load_object(const char *path, char **error) {
    if (error != NULL) *error = NULL;
    if (path == NULL || !pi_path_exists(path)) return pi_json_new_object();
    char *read_error = NULL;
    pi_json *value = pi_read_json_file(path, &read_error);
    if (value == NULL || value->type != PI_JSON_OBJECT) {
        pi_json_free(value);
        if (error != NULL) {
            *error = read_error != NULL ? read_error : pi_strdup("auth.json is not a JSON object");
        } else {
            free(read_error);
        }
        return NULL;
    }
    free(read_error);
    return value;
}

static void tui_auth_add_provider(pi_strlist_t *providers, const char *provider) {
    if (provider == NULL || provider[0] == '\0') return;
    if (!pi_strlist_contains(providers, provider)) pi_strlist_push(providers, provider);
}

static void tui_auth_sort_providers(pi_strlist_t *providers) {
    for (size_t i = 1; i < providers->count; ++i) {
        char *value = providers->items[i];
        size_t j = i;
        while (j > 0) {
            const char *left_name = pi_ca_provider_display_name(providers->items[j - 1]);
            const char *value_name = pi_ca_provider_display_name(value);
            int cmp = strcmp(left_name, value_name);
            if (cmp == 0) cmp = strcmp(providers->items[j - 1], value);
            if (cmp <= 0) break;
            providers->items[j] = providers->items[j - 1];
            j--;
        }
        providers->items[j] = value;
    }
}

static bool tui_auth_provider_configured(tui_ui_t *ui, const char *provider) {
    char *key = pi_ca_catalog_api_key(&ui->runtime->catalog, provider, NULL);
    bool configured = key != NULL && key[0] != '\0';
    free(key);
    return configured;
}

static void tui_open_auth_selector(tui_ui_t *ui, bool logout) {
    char *auth_path = tui_auth_path(ui);
    char *error = NULL;
    pi_json *auth = tui_auth_load_object(auth_path, &error);
    if (auth == NULL && logout) {
        tui_append_notice(ui, "Could not read auth.json.");
        free(error);
        free(auth_path);
        return;
    }
    if (auth == NULL) auth = pi_json_new_object();
    free(error);
    pi_strlist_t providers;
    pi_strlist_init(&providers);
    if (logout) {
        for (size_t i = 0; i < auth->u.object.count; ++i) {
            tui_auth_add_provider(&providers, auth->u.object.pairs[i].key);
        }
        if (providers.count == 0) {
            tui_append_notice(ui, "No stored credentials. Use /login first.");
            pi_strlist_free(&providers);
            pi_json_free(auth);
            free(auth_path);
            return;
        }
    } else {
        for (size_t i = 0; i < ui->runtime->catalog.models.count; ++i) {
            tui_auth_add_provider(&providers, ui->runtime->catalog.models.items[i].provider);
        }
        for (size_t i = 0; i < auth->u.object.count; ++i) {
            tui_auth_add_provider(&providers, auth->u.object.pairs[i].key);
        }
    }
    tui_auth_sort_providers(&providers);
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_AUTH;
    ui->overlay.max_visible = 10;
    ui->auth_logout = logout;
    for (size_t i = 0; i < providers.count; ++i) {
        const char *provider = providers.items[i];
        char *secondary = NULL;
        if (logout) {
            pi_json *entry = pi_json_object_get(auth, provider);
            const char *type = pi_json_value_string(entry, "type", "api_key");
            secondary = pi_asprintf("%s · %s", provider,
                                    type != NULL && strcmp(type, "oauth") == 0 ? "OAuth" : "API key");
        } else {
            secondary = pi_asprintf("%s · %s", provider,
                                    tui_auth_provider_configured(ui, provider) ? "configured" : "not configured");
        }
        tui_overlay_add_item(ui, pi_ca_provider_display_name(provider), secondary, NULL, provider, false);
        free(secondary);
    }
    ui->overlay.note = pi_strdup(logout ? "Stored credentials are removed from auth.json."
                                        : "Select a provider to save an API key.");
    pi_strlist_free(&providers);
    pi_json_free(auth);
    free(auth_path);
    tui_overlay_refilter(ui, true);
}

static void tui_open_auth_input(tui_ui_t *ui, const char *provider) {
    if (provider == NULL || provider[0] == '\0') return;
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_AUTH_INPUT;
    ui->overlay.max_visible = 10;
    ui->auth_logout = false;
    ui->auth_provider = pi_strdup(provider);
    tui_overlay_refilter(ui, true);
}

static int tui_auth_save_api_key(tui_ui_t *ui, const char *provider, const char *key, char **error_out) {
    if (error_out != NULL) *error_out = NULL;
    char *path = tui_auth_path(ui);
    char *error = NULL;
    pi_json *auth = tui_auth_load_object(path, &error);
    if (auth == NULL) {
        if (error_out != NULL) *error_out = error;
        else free(error);
        free(path);
        return -1;
    }
    pi_json *entry = pi_json_new_object();
    pi_json_object_set_cstr(entry, "type", "api_key");
    pi_json_object_set_cstr(entry, "key", key);
    pi_json_object_set(auth, provider, entry);
    char *dir = pi_path_dirname(path);
    pi_mkdir_p(dir);
    free(dir);
    int rc = pi_write_json_file(path, auth) == 0 ? 0 : -1;
    if (rc == 0) chmod(path, 0600);
    else if (error_out != NULL) *error_out = pi_strdup("could not write auth.json");
    pi_json_free(auth);
    free(path);
    return rc;
}

static int tui_auth_remove_provider(tui_ui_t *ui, const char *provider, char **type_out,
                                    bool *found_out, char **error_out) {
    if (type_out != NULL) *type_out = NULL;
    if (found_out != NULL) *found_out = false;
    if (error_out != NULL) *error_out = NULL;
    char *path = tui_auth_path(ui);
    char *error = NULL;
    pi_json *auth = tui_auth_load_object(path, &error);
    if (auth == NULL) {
        if (error_out != NULL) *error_out = error;
        else free(error);
        free(path);
        return -1;
    }
    pi_json *entry = pi_json_object_get(auth, provider);
    if (entry == NULL) {
        pi_json_free(auth);
        free(path);
        return 0;
    }
    if (found_out != NULL) *found_out = true;
    if (type_out != NULL) *type_out = pi_strdup(pi_json_value_string(entry, "type", "api_key"));
    pi_json_object_remove(auth, provider);
    int rc = pi_write_json_file(path, auth) == 0 ? 0 : -1;
    if (rc != 0 && error_out != NULL) *error_out = pi_strdup("could not write auth.json");
    pi_json_free(auth);
    free(path);
    return rc;
}

static void tui_auth_refresh_runtime_key(tui_ui_t *ui, const char *provider) {
    pi_ca_runtime_t *runtime = ui->runtime;
    if (runtime->model == NULL || runtime->model->provider == NULL || provider == NULL) return;
    if (strcmp(runtime->model->provider, provider) != 0) return;
    free(runtime->api_key);
    runtime->api_key = pi_ca_catalog_api_key(&runtime->catalog, provider, runtime->options->api_key);
}

static void tui_auth_finish_login(tui_ui_t *ui) {
    char *key = pi_str_trim_dup(ui->overlay.filter != NULL ? ui->overlay.filter : "");
    if (key[0] == '\0') {
        free(ui->overlay.note);
        ui->overlay.note = pi_strdup("API key is required.");
        free(key);
        return;
    }
    char *provider = ui->auth_provider != NULL ? pi_strdup(ui->auth_provider) : NULL;
    char *error = NULL;
    int rc = provider != NULL ? tui_auth_save_api_key(ui, provider, key, &error) : -1;
    char *message = NULL;
    if (rc == 0) {
        char *path = tui_auth_path(ui);
        message = pi_asprintf("Saved API key for %s. Credentials saved to %s",
                              pi_ca_provider_display_name(provider), path);
        free(path);
        tui_auth_refresh_runtime_key(ui, provider);
    } else {
        message = pi_asprintf("Could not save credentials%s%s",
                              error != NULL ? ": " : "", error != NULL ? error : "");
    }
    tui_overlay_clear(ui);
    if (message != NULL) tui_append_notice(ui, message);
    free(message);
    free(error);
    free(provider);
    free(key);
}

static void tui_auth_logout_provider(tui_ui_t *ui, const char *provider) {
    if (provider == NULL || provider[0] == '\0') return;
    char *type = NULL;
    bool found = false;
    char *error = NULL;
    int rc = tui_auth_remove_provider(ui, provider, &type, &found, &error);
    char *message = NULL;
    if (rc != 0) {
        message = pi_asprintf("Could not remove credentials%s%s",
                              error != NULL ? ": " : "", error != NULL ? error : "");
    } else if (!found) {
        message = pi_asprintf("No stored credentials for %s. Environment variables and models.json config are unchanged.",
                              pi_ca_provider_display_name(provider));
    } else if (type != NULL && strcmp(type, "oauth") == 0) {
        message = pi_asprintf("Logged out of %s.", pi_ca_provider_display_name(provider));
    } else {
        message = pi_asprintf("Removed stored API key for %s. Environment variables and models.json config are unchanged.",
                              pi_ca_provider_display_name(provider));
    }
    if (rc == 0 && found) tui_auth_refresh_runtime_key(ui, provider);
    tui_overlay_clear(ui);
    if (message != NULL) tui_append_notice(ui, message);
    free(message);
    free(error);
    free(type);
}

static char *tui_mask_secret(const char *text) {
    size_t len = text != NULL ? strlen(text) : 0;
    char *masked = pi_malloc(len + 1);
    size_t out = 0;
    for (size_t i = 0; i < len; ++i) {
        if (((unsigned char)text[i] & 0xC0) != 0x80) masked[out++] = '*';
    }
    masked[out] = '\0';
    return masked;
}

static void tui_open_thinking_selector(tui_ui_t *ui) {
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_THINKING;
    ui->overlay.max_visible = 10;
    const char *levels[8];
    size_t count = tui_available_thinking_levels(ui->runtime->model, levels, 8);
    const char *current = ui->runtime->thinking_level != NULL ? ui->runtime->thinking_level : "off";
    for (size_t i = 0; i < count; ++i) {
        tui_overlay_add_item(ui, levels[i], NULL, NULL, levels[i], strcmp(levels[i], current) == 0);
    }
    tui_overlay_refilter(ui, true);
    for (size_t i = 0; i < ui->overlay.filtered_count; ++i) {
        if (ui->overlay.items[ui->overlay.filtered[i]].checked) { ui->overlay.selected = i; break; }
    }
}

typedef enum tui_setting_type { TUI_SETTING_BOOL, TUI_SETTING_INT, TUI_SETTING_ENUM } tui_setting_type_t;
typedef enum tui_setting_field {
    TUI_SET_AUTO_COMPACT,
    TUI_SET_SHOW_IMAGES,
    TUI_SET_IMAGE_WIDTH,
    TUI_SET_AUTO_RESIZE_IMAGES,
    TUI_SET_BLOCK_IMAGES,
    TUI_SET_SKILL_COMMANDS,
    TUI_SET_HARDWARE_CURSOR,
    TUI_SET_EDITOR_PADDING,
    TUI_SET_OUTPUT_PADDING,
    TUI_SET_AUTOCOMPLETE_MAX,
    TUI_SET_HIDE_THINKING,
    TUI_SET_STEERING_MODE,
    TUI_SET_FOLLOW_UP_MODE,
    TUI_SET_QUIET_STARTUP,
    TUI_SET_DOUBLE_ESCAPE,
    TUI_SET_HTTP_TIMEOUT,
    TUI_SET_THEME,
    TUI_SET_GENERIC
} tui_setting_field_t;

typedef struct tui_setting_def {
    const char *name;
    const char *key;
    const char *description;
    tui_setting_type_t type;
    tui_setting_field_t field;
    long long min;
    long long max;
    long long step;
    const char *const *values;
    const char *default_value;
} tui_setting_def_t;

static const char *const TUI_VALUES_BOOL[] = {"true", "false", NULL};
static const char *const TUI_VALUES_STEERING[] = {"one-at-a-time", "all", NULL};
static const char *const TUI_VALUES_TRANSPORT[] = {"sse", "websocket", "websocket-cached", "auto", NULL};
static const char *const TUI_VALUES_SHARE[] = {"auto", "gist", "radius", NULL};
static const char *const TUI_VALUES_HTTP_TIMEOUT[] = {"300000", "600000", "0", NULL};
static const char *const TUI_VALUES_CACHE_WARMING[] = {"off", "streaming", "idle", NULL};
static const char *const TUI_VALUES_IMAGE_WIDTH[] = {"60", "80", "120", NULL};
static const char *const TUI_VALUES_MERMAID[] = {"off", "final", "streaming", NULL};
static const char *const TUI_VALUES_QUIET_STARTUP[] = {"true", "header", "false", NULL};
static const char *const TUI_VALUES_PROJECT_TRUST[] = {"ask", "always", "never", NULL};
static const char *const TUI_VALUES_DOUBLE_ESCAPE[] = {"tree", "fork", "none", NULL};
static const char *const TUI_VALUES_TREE_FILTER[] = {"default", "no-tools", "user-only", "labeled-only", "all", NULL};
static const char *const TUI_VALUES_CONFIGURE[] = {"configure", NULL};
static const char *const TUI_VALUES_TUI_MODE[] = {"regular", "fullscreen", NULL};
static const char *const TUI_VALUES_EXIT_OUTPUT[] = {"transcript", "resume-hint", NULL};
static const char *const TUI_VALUES_SCROLLBAR[] = {"auto", "always", "hidden", NULL};
static const char *const TUI_VALUES_WHEEL[] = {"auto", "1", "2", "3", "5", "10", NULL};
static const char *const TUI_VALUES_THEME[] = {"system", "light", "dark", "light/dark", NULL};

static const tui_setting_def_t TUI_SETTING_DEFS[] = {
    {"Auto-compact", "compaction.enabled", "Automatically compact context when it gets too large", TUI_SETTING_BOOL, TUI_SET_AUTO_COMPACT, 0, 0, 0, NULL, NULL},
    {"Show images", "terminal.showImages", "Render images inline in terminal", TUI_SETTING_BOOL, TUI_SET_SHOW_IMAGES, 0, 0, 0, NULL, NULL},
    {"Image width", "terminal.imageWidthCells", "Preferred inline image width in terminal cells", TUI_SETTING_ENUM, TUI_SET_IMAGE_WIDTH, 0, 0, 0, TUI_VALUES_IMAGE_WIDTH, "60"},
    {"Auto-resize images", "images.autoResize", "Resize large images to 2000x2000 max for better model compatibility", TUI_SETTING_BOOL, TUI_SET_AUTO_RESIZE_IMAGES, 0, 0, 0, NULL, NULL},
    {"Block images", "images.blockImages", "Prevent images from being sent to LLM providers", TUI_SETTING_BOOL, TUI_SET_BLOCK_IMAGES, 0, 0, 0, NULL, NULL},
    {"Skill commands", "enableSkillCommands", "Register skills as /skill:name commands", TUI_SETTING_BOOL, TUI_SET_SKILL_COMMANDS, 0, 0, 0, NULL, NULL},
    {"Show hardware cursor", "showHardwareCursor", "Use the terminal cursor instead of Pi's drawn cursor", TUI_SETTING_BOOL, TUI_SET_HARDWARE_CURSOR, 0, 0, 0, NULL, NULL},
    {"Editor padding", "editorPaddingX", "Horizontal padding for input editor (0-3)", TUI_SETTING_INT, TUI_SET_EDITOR_PADDING, 0, 3, 1, NULL, NULL},
    {"Output padding", "outputPad", "Horizontal padding for messages, tool output, and command output", TUI_SETTING_INT, TUI_SET_OUTPUT_PADDING, 0, 1, 1, NULL, NULL},
    {"Autocomplete max items", "autocompleteMaxVisible", "Max visible items in autocomplete dropdown (3-20)", TUI_SETTING_INT, TUI_SET_AUTOCOMPLETE_MAX, 3, 20, 1, NULL, NULL},
    {"Clear on shrink", "terminal.clearOnShrink", "Clear empty rows when content shrinks (may cause flicker)", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_BOOL, "false"},
    {"Terminal progress", "terminal.showTerminalProgress", "Show OSC 9;4 progress indicators in the terminal tab bar", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_BOOL, "false"},
    {"Steering mode", "steeringMode", "Enter while streaming queues steering messages. 'one-at-a-time': deliver one, wait for response. 'all': deliver all at once.", TUI_SETTING_ENUM, TUI_SET_STEERING_MODE, 0, 0, 0, TUI_VALUES_STEERING, "one-at-a-time"},
    {"Follow-up mode", "followUpMode", "Option+Enter queues follow-up messages until agent stops. 'one-at-a-time': deliver one, wait for response. 'all': deliver all at once.", TUI_SETTING_ENUM, TUI_SET_FOLLOW_UP_MODE, 0, 0, 0, TUI_VALUES_STEERING, "one-at-a-time"},
    {"Transport", "transport", "Preferred transport for providers that support multiple transports", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_TRANSPORT, "auto"},
    {"Session share destination", "sessionShareDestination", "Where to upload sessions with /share (auto prefers Radius when authenticated, otherwise GitHub Gist)", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_SHARE, "auto"},
    {"HTTP idle timeout", "httpIdleTimeoutMs", "Maximum idle gap while waiting for HTTP headers or body chunks. Disable for local models that pause longer than five minutes.", TUI_SETTING_ENUM, TUI_SET_HTTP_TIMEOUT, 0, 0, 0, TUI_VALUES_HTTP_TIMEOUT, "300000"},
    {"Cache warming", "cacheWarming", "off; streaming while the agent runs; idle also between runs while continuation stays profitable", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_CACHE_WARMING, "idle"},
    {"Hide thinking", "hideThinkingBlock", "Hide thinking blocks in assistant responses", TUI_SETTING_BOOL, TUI_SET_HIDE_THINKING, 0, 0, 0, NULL, NULL},
    {"Mermaid diagrams", "markdown.mermaid", "Render Mermaid code blocks as Unicode diagrams", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_MERMAID, "streaming"},
    {"Show link URLs", "markdown.showLinkUrls", "Print link targets after link text, also when the terminal makes links clickable", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_BOOL, "false"},
    {"Collapse changelog", "collapseChangelog", "Show condensed changelog after updates", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_BOOL, "false"},
    {"Quiet startup", "quietStartup", "Disable verbose printing at startup", TUI_SETTING_ENUM, TUI_SET_QUIET_STARTUP, 0, 0, 0, TUI_VALUES_QUIET_STARTUP, "false"},
    {"Default project trust", "defaultProjectTrust", "Fallback behavior when no extension or saved trust decision decides project trust", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_PROJECT_TRUST, "ask"},
    {"Double-escape action", "doubleEscapeAction", "Action when pressing Escape twice with empty editor", TUI_SETTING_ENUM, TUI_SET_DOUBLE_ESCAPE, 0, 0, 0, TUI_VALUES_DOUBLE_ESCAPE, "tree"},
    {"Tree filter mode", "treeFilterMode", "Default filter when opening /tree", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_TREE_FILTER, "default"},
    {"Warnings", "warnings", "Enable or disable individual warnings", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_CONFIGURE, "configure"},
    {"Notices", "notices", "Notices about cache misses, cache warming, compaction costs and dropped reasoning", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_CONFIGURE, "configure"},
    {"Default thinking level per model", "modelThinkingLevels", "Override the default thinking level for specific models.", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_CONFIGURE, "configure"},
    {"TUI mode", "tuiMode", "Interface layout; regular mode uses the terminal's normal scrollback", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_TUI_MODE, "fullscreen"},
    {"Fullscreen exit output", "fullscreenExitOutput", "Print the transcript or only a session resume hint when exiting fullscreen mode", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_EXIT_OUTPUT, "transcript"},
    {"Fullscreen scrollbar", "fullscreenScrollbar", "Scrollbar behavior in fullscreen mode; has no effect in regular mode", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_SCROLLBAR, "auto"},
    {"Fullscreen copy on select", "fullscreenCopyOnSelect", "Automatically copy selected text in fullscreen mode", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_BOOL, "true"},
    {"Fullscreen wheel scrolling", "fullscreenWheelScrollLines", "Lines per mouse-wheel event in fullscreen mode", TUI_SETTING_ENUM, TUI_SET_GENERIC, 0, 0, 0, TUI_VALUES_WHEEL, "auto"},
    {"Theme", "theme", "Color theme for the interface", TUI_SETTING_ENUM, TUI_SET_THEME, 0, 0, 0, TUI_VALUES_THEME, "system"},
    {NULL, NULL, NULL, 0, 0, 0, 0, 0, NULL, NULL}
};

static long long tui_setting_current(tui_ui_t *ui, const tui_setting_def_t *def) {
    switch (def->field) {
        case TUI_SET_AUTO_COMPACT: return ui->runtime->auto_compaction ? 1 : 0;
        case TUI_SET_SHOW_IMAGES: return ui->show_images ? 1 : 0;
        case TUI_SET_AUTO_RESIZE_IMAGES: return ui->auto_resize_images ? 1 : 0;
        case TUI_SET_BLOCK_IMAGES: return ui->block_images ? 1 : 0;
        case TUI_SET_SKILL_COMMANDS: return ui->skill_commands ? 1 : 0;
        case TUI_SET_HARDWARE_CURSOR: return ui->show_hardware_cursor ? 1 : 0;
        case TUI_SET_EDITOR_PADDING: return ui->editor_padding_x;
        case TUI_SET_OUTPUT_PADDING: return ui->output_pad;
        case TUI_SET_AUTOCOMPLETE_MAX: return ui->autocomplete_max;
        case TUI_SET_HIDE_THINKING: return ui->hide_thinking ? 1 : 0;
        default: return 0;
    }
}

static void tui_setting_current_string(tui_ui_t *ui, const tui_setting_def_t *def, char *buf, size_t size) {
    const char *current = NULL;
    switch (def->field) {
        case TUI_SET_IMAGE_WIDTH: snprintf(buf, size, "%lld", ui->image_width); return;
        case TUI_SET_STEERING_MODE: current = ui->runtime->steering_mode; break;
        case TUI_SET_FOLLOW_UP_MODE: current = ui->runtime->follow_up_mode; break;
        case TUI_SET_QUIET_STARTUP: current = pi_ca_settings_string(&ui->runtime->settings, def->key, def->default_value); break;
        case TUI_SET_DOUBLE_ESCAPE: current = ui->double_escape_action; break;
        case TUI_SET_HTTP_TIMEOUT: {
            long long timeout = pi_ca_settings_int(&ui->runtime->settings, def->key, 300000);
            snprintf(buf, size, "%lld", timeout);
            return;
        }
        default:
            if (def->values == TUI_VALUES_BOOL) {
                bool value = pi_ca_settings_bool(&ui->runtime->settings, def->key, def->default_value != NULL && strcmp(def->default_value, "true") == 0);
                snprintf(buf, size, "%s", value ? "true" : "false");
                return;
            }
            current = pi_ca_settings_string(&ui->runtime->settings, def->key, def->default_value);
            break;
    }
    if (current == NULL) current = def->default_value != NULL ? def->default_value : "";
    snprintf(buf, size, "%s", current);
}

static void tui_setting_format(tui_ui_t *ui, const tui_setting_def_t *def, char *buf, size_t size) {
    if (def->type == TUI_SETTING_ENUM) {
        tui_setting_current_string(ui, def, buf, size);
        return;
    }
    long long value = tui_setting_current(ui, def);
    if (def->type == TUI_SETTING_BOOL) snprintf(buf, size, "%s", value ? "true" : "false");
    else snprintf(buf, size, "%lld", value);
}

static void tui_setting_apply(tui_ui_t *ui, const tui_setting_def_t *def) {
    pi_json *json_value = NULL;
    if (def->field == TUI_SET_THEME) {
        char current[128];
        tui_setting_current_string(ui, def, current, sizeof(current));
        char *next = tui_theme_cycle_name(&ui->runtime->resources, current);
        tui_apply_theme_name(&ui->runtime->resources, next);
        pi_json *saved = pi_json_new_cstr(next);
        tui_save_setting_value(ui, def->key, saved);
        pi_json_free(saved);
        free(next);
        tui_rebuild_transcript(ui);
        return;
    }
    if (def->type == TUI_SETTING_ENUM) {
        char current[128];
        tui_setting_current_string(ui, def, current, sizeof(current));
        size_t count = 0;
        while (def->values != NULL && def->values[count] != NULL) count++;
        if (count <= 1) return;
        const char *next_value = def->values != NULL && count > 0 ? def->values[0] : "";
        for (size_t i = 0; i < count; ++i) {
            if (strcmp(def->values[i], current) == 0) { next_value = def->values[(i + 1) % count]; break; }
        }
        switch (def->field) {
            case TUI_SET_IMAGE_WIDTH: ui->image_width = atoll(next_value); break;
            case TUI_SET_STEERING_MODE:
                free(ui->runtime->steering_mode);
                ui->runtime->steering_mode = pi_strdup(next_value);
                if (ui->runtime->agent != NULL) pi_agent_set_queue_modes(ui->runtime->agent, next_value, NULL);
                break;
            case TUI_SET_FOLLOW_UP_MODE:
                free(ui->runtime->follow_up_mode);
                ui->runtime->follow_up_mode = pi_strdup(next_value);
                if (ui->runtime->agent != NULL) pi_agent_set_queue_modes(ui->runtime->agent, NULL, next_value);
                break;
            case TUI_SET_QUIET_STARTUP: ui->quiet_startup = strcmp(next_value, "false") != 0; break;
            case TUI_SET_DOUBLE_ESCAPE:
                free(ui->double_escape_action);
                ui->double_escape_action = pi_strdup(next_value);
                break;
            default: break;
        }
        if (def->field == TUI_SET_HTTP_TIMEOUT || def->field == TUI_SET_IMAGE_WIDTH) json_value = pi_json_new_int(atoll(next_value));
        else if (def->values == TUI_VALUES_BOOL) json_value = pi_json_new_bool(strcmp(next_value, "true") == 0);
        else json_value = pi_json_new_cstr(next_value);
    } else {
        long long value = tui_setting_current(ui, def);
        if (def->type == TUI_SETTING_BOOL) {
            value = value ? 0 : 1;
            json_value = pi_json_new_bool(value != 0);
        } else {
            value += def->step > 0 ? def->step : 1;
            if (value > def->max) value = def->min;
            json_value = pi_json_new_int(value);
        }
        switch (def->field) {
            case TUI_SET_AUTO_COMPACT: ui->runtime->auto_compaction = value != 0; break;
            case TUI_SET_SHOW_IMAGES: ui->show_images = value != 0; break;
            case TUI_SET_AUTO_RESIZE_IMAGES: ui->auto_resize_images = value != 0; break;
            case TUI_SET_BLOCK_IMAGES: ui->block_images = value != 0; break;
            case TUI_SET_SKILL_COMMANDS: ui->skill_commands = value != 0; tui_rebuild_commands(ui); tui_ac_refresh(ui); break;
            case TUI_SET_HARDWARE_CURSOR: ui->show_hardware_cursor = value != 0; break;
            case TUI_SET_EDITOR_PADDING: ui->editor_padding_x = (int)value; break;
            case TUI_SET_OUTPUT_PADDING: ui->output_pad = (int)value; tui_rebuild_transcript(ui); break;
            case TUI_SET_AUTOCOMPLETE_MAX: ui->autocomplete_max = (int)value; break;
            case TUI_SET_HIDE_THINKING: ui->hide_thinking = value != 0; tui_rebuild_transcript(ui); break;
            default: break;
        }
    }
    tui_save_setting_value(ui, def->key, json_value);
    pi_json_free(json_value);
}

static void tui_open_settings(tui_ui_t *ui) {
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_SETTINGS;
    ui->overlay.max_visible = 10;
    for (size_t i = 0; TUI_SETTING_DEFS[i].name != NULL; ++i) {
        const tui_setting_def_t *def = &TUI_SETTING_DEFS[i];
        char value[128];
        tui_setting_format(ui, def, value, sizeof(value));
        tui_overlay_add_item(ui, def->name, value, def->description, def->key, false);
    }
    tui_overlay_refilter(ui, true);
}

static bool tui_apply_session_object(tui_ui_t *ui, pi_ca_session_t *loaded, const char *notice) {
    if (loaded == NULL) { tui_append_notice(ui, "Could not load session."); return false; }
    pi_ca_runtime_t *runtime = ui->runtime;
    pi_ca_session_free(runtime->session);
    runtime->session = loaded;
    const pi_json *entries = pi_ca_session_entries(runtime->session);
    const char *recorded_provider = NULL;
    const char *recorded_model = NULL;
    const char *recorded_thinking = NULL;
    for (size_t i = 0; entries != NULL && i < entries->u.array.count; ++i) {
        const pi_json *entry = entries->u.array.items[i];
        const char *etype = pi_json_value_string(entry, "type", "");
        if (strcmp(etype, "model_change") == 0) {
            recorded_provider = pi_json_value_string(entry, "provider", NULL);
            recorded_model = pi_json_value_string(entry, "modelId", NULL);
        } else if (strcmp(etype, "thinking_level_change") == 0) {
            recorded_thinking = pi_json_value_string(entry, "thinkingLevel", NULL);
        }
    }
    if (recorded_provider != NULL && recorded_model != NULL) {
        pi_ai_model_t *model = pi_ai_model_find_exact(&runtime->catalog.models, recorded_provider, recorded_model);
        if (model != NULL) {
            pi_ai_model_free(runtime->model);
            runtime->model = pi_ai_model_copy(model);
        }
    }
    const char *effective_thinking = tui_clamp_thinking(runtime->model, recorded_thinking != NULL ? recorded_thinking : runtime->thinking_level);
    free(runtime->thinking_level);
    runtime->thinking_level = pi_strdup(effective_thinking);
    tui_apply_runtime_settings(ui);
    pi_ca_runtime_reload_session_state(runtime);
    pi_ca_runtime_reload_agent(runtime);
    if (runtime->agent != NULL) {
        pi_json *messages = pi_ca_session_context_messages(runtime->session);
        pi_agent_set_messages(runtime->agent, messages);
        pi_json_free(messages);
    }
    free(ui->error_text); ui->error_text = NULL;
    ui->live_text[0] = '\0'; ui->live_text_len = 0;
    ui->live_thinking[0] = '\0'; ui->live_thinking_len = 0;
    pi_strlist_free(&ui->notices); pi_strlist_init(&ui->notices);
    ui->chat_scroll = 0;
    tui_rebuild_commands(ui);
    tui_load_messages(ui);
    tui_refresh_stats(ui);
    tui_rebuild_transcript(ui);
    if (notice != NULL) tui_append_notice(ui, notice);
    return true;
}

static bool tui_switch_session_path(tui_ui_t *ui, const char *path, const char *notice,
                                    const char *cwd_override) {
    pi_ca_runtime_t *runtime = ui->runtime;
    pi_ca_session_t *loaded = pi_ca_session_load(path, cwd_override);
    if (loaded == NULL) { tui_append_notice(ui, "Could not load session."); return false; }
    const char *target_cwd = pi_ca_session_cwd(loaded);
    if (target_cwd != NULL && target_cwd[0] != '\0' &&
        (runtime->cwd == NULL || strcmp(target_cwd, runtime->cwd) != 0)) {
        char *error = NULL;
        if (pi_ca_runtime_rebind_cwd(runtime, target_cwd, &error) != 0) {
            char *message = pi_asprintf("Could not resume session: %s",
                                        error != NULL ? error : "working directory unavailable");
            tui_append_notice(ui, message);
            free(message);
            free(error);
            pi_ca_session_free(loaded);
            return false;
        }
        free(error);
    }
    return tui_apply_session_object(ui, loaded, notice);
}

static bool tui_fork_session_from_path(tui_ui_t *ui, const char *path) {
    pi_ca_runtime_t *runtime = ui->runtime;
    pi_ca_session_t *source = pi_ca_session_load(path, NULL);
    if (source == NULL) { tui_append_notice(ui, "Could not load session."); return false; }
    char *error = NULL;
    pi_ca_session_t *forked = pi_ca_session_fork(source, runtime->cwd, runtime->session_dir,
                                                 runtime->agent_dir, NULL, NULL, &error);
    pi_ca_session_free(source);
    if (forked == NULL) {
        char *message = pi_asprintf("Could not fork session: %s",
                                    error != NULL ? error : "unknown error");
        tui_append_notice(ui, message);
        free(message);
        free(error);
        return false;
    }
    free(error);
    const char *id = pi_ca_session_id(forked);
    char *notice = pi_asprintf("Forked into new session %s in %s",
                               id != NULL ? id : "unknown", runtime->cwd);
    bool applied = tui_apply_session_object(ui, forked, notice);
    free(notice);
    return applied;
}

static void tui_open_missing_cwd_selector(tui_ui_t *ui, const char *path, const char *session_cwd) {
    pi_ca_runtime_t *runtime = ui->runtime;
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_MISSING_CWD;
    ui->overlay.max_visible = 10;
    ui->pending_session_path = pi_strdup(path);
    char *continue_label = pi_asprintf("Continue in %s (asks again next time)", runtime->cwd);
    char *fork_label = pi_asprintf("Fork into %s (new session ID, original kept)", runtime->cwd);
    tui_overlay_add_item(ui, continue_label, NULL, session_cwd, "continue", false);
    tui_overlay_add_item(ui, fork_label, NULL, session_cwd, "fork", false);
    tui_overlay_add_item(ui, "Cancel", NULL, session_cwd, "cancel", false);
    free(continue_label);
    free(fork_label);
    ui->overlay.note = pi_asprintf("Session cwd does not exist: %s", session_cwd);
    tui_overlay_refilter(ui, true);
}

static void tui_resume_session_from_picker(tui_ui_t *ui, const char *path) {
    pi_ca_session_t *probe = pi_ca_session_load(path, NULL);
    if (probe == NULL) { tui_append_notice(ui, "Could not load session."); return; }
    char *session_cwd = pi_strdup(pi_ca_session_cwd(probe));
    pi_ca_session_free(probe);
    if (session_cwd != NULL && session_cwd[0] != '\0' && !pi_path_is_dir(session_cwd)) {
        tui_open_missing_cwd_selector(ui, path, session_cwd);
    } else {
        tui_switch_session_path(ui, path, "Resumed session.", NULL);
    }
    free(session_cwd);
}

typedef struct tui_session_tree_entry {
    const pi_json *item;
    const char *path;
    const char *parent;
    bool used;
} tui_session_tree_entry_t;

static void tui_reset_session_picker_state(tui_ui_t *ui) {
    ui->sessions_all = false;
    ui->sessions_show_path = false;
    ui->sessions_named_only = false;
    ui->sessions_sort = TUI_SESSION_SORT_THREADED;
    ui->sessions_renaming = false;
    free(ui->sessions_rename_path);
    ui->sessions_rename_path = NULL;
    free(ui->sessions_delete_path);
    ui->sessions_delete_path = NULL;
}

static bool tui_session_tree_parent_exists(const tui_session_tree_entry_t *entries, size_t count,
                                           const char *parent) {
    if (parent == NULL || parent[0] == '\0') return false;
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(entries[i].path, parent) == 0) return true;
    }
    return false;
}

static void tui_session_tree_visit(tui_session_tree_entry_t *entries, size_t count,
                                   const char *parent, int depth, const pi_json **order,
                                   int *depths, size_t *out_count) {
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].used) continue;
        if (entries[i].parent == NULL || strcmp(entries[i].parent, parent) != 0) continue;
        entries[i].used = true;
        order[*out_count] = entries[i].item;
        depths[*out_count] = depth;
        (*out_count)++;
        tui_session_tree_visit(entries, count, entries[i].path, depth + 1, order, depths, out_count);
    }
}

static size_t tui_session_tree_order(tui_session_tree_entry_t *entries, size_t count,
                                     const pi_json **order, int *depths) {
    size_t out_count = 0;
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].used) continue;
        if (tui_session_tree_parent_exists(entries, count, entries[i].parent)) continue;
        entries[i].used = true;
        order[out_count] = entries[i].item;
        depths[out_count] = 0;
        out_count++;
        tui_session_tree_visit(entries, count, entries[i].path, 1, order, depths, &out_count);
    }
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].used) continue;
        entries[i].used = true;
        order[out_count] = entries[i].item;
        depths[out_count] = 0;
        out_count++;
        tui_session_tree_visit(entries, count, entries[i].path, 1, order, depths, &out_count);
    }
    return out_count;
}

static void tui_open_sessions_selector(tui_ui_t *ui) {
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_SESSIONS;
    ui->overlay.max_visible = 10;
    pi_ca_runtime_t *runtime = ui->runtime;
    bool all = ui->sessions_all;
    char *session_dir = runtime->session_dir != NULL ? pi_strdup(runtime->session_dir)
        : (all ? NULL : pi_ca_default_session_dir(runtime->cwd, runtime->agent_dir));
    pi_json *sessions = pi_ca_session_list(runtime->agent_dir, session_dir, all);
    free(session_dir);
    tui_session_tree_entry_t *entries = NULL;
    size_t entry_count = 0;
    if (sessions != NULL && sessions->type == PI_JSON_ARRAY) {
        entries = sessions->u.array.count > 0
            ? pi_malloc(sessions->u.array.count * sizeof(*entries)) : NULL;
        for (size_t i = 0; i < sessions->u.array.count; ++i) {
            const pi_json *item = sessions->u.array.items[i];
            const char *name = pi_json_value_string(item, "name", NULL);
            if (ui->sessions_named_only && (name == NULL || name[0] == '\0')) continue;
            entries[entry_count].item = item;
            entries[entry_count].path = pi_json_value_string(item, "path", "");
            entries[entry_count].parent = pi_json_value_string(item, "parentSession", NULL);
            entries[entry_count].used = false;
            entry_count++;
        }
    }
    const pi_json **order = NULL;
    int *depths = NULL;
    size_t order_count = 0;
    if (entry_count > 0) {
        order = pi_malloc(entry_count * sizeof(*order));
        depths = pi_malloc(entry_count * sizeof(*depths));
        if (ui->sessions_sort == TUI_SESSION_SORT_THREADED) {
            order_count = tui_session_tree_order(entries, entry_count, order, depths);
        } else {
            for (size_t i = 0; i < entry_count; ++i) {
                order[i] = entries[i].item;
                depths[i] = 0;
            }
            order_count = entry_count;
        }
    }
    for (size_t k = 0; k < order_count; ++k) {
            const pi_json *item = order[k];
            const char *path = pi_json_value_string(item, "path", "");
            const char *id = pi_json_value_string(item, "id", "");
            const char *name = pi_json_value_string(item, "name", NULL);
            const char *first = pi_json_value_string(item, "firstMessage", NULL);
            const char *cwd = pi_json_value_string(item, "cwd", "");
            long long count = pi_json_value_int(item, "messageCount", 0);
            char *first_line = tui_single_line(first != NULL && first[0] != '\0' ? first : NULL, 72);
            bool named = name != NULL && name[0] != '\0';
            char *label = named ? pi_strdup(name)
                : (first_line[0] != '\0' ? pi_strdup(first_line) : pi_strndup(id, 12));
            pi_buf_t label_extra;
            pi_buf_init(&label_extra);
            if (ui->sessions_sort == TUI_SESSION_SORT_THREADED && depths[k] > 0) {
                for (int d = 1; d < depths[k]; ++d) pi_buf_append(&label_extra, "  ");
                pi_buf_append(&label_extra, "└─ ");
            }
            pi_buf_append(&label_extra, label);
            char *full_label = pi_buf_steal(&label_extra);
            pi_buf_t secondary_buf;
            pi_buf_init(&secondary_buf);
            if (named && first_line[0] != '\0') {
                pi_buf_append(&secondary_buf, first_line);
                pi_buf_append(&secondary_buf, " · ");
            }
            pi_buf_appendf(&secondary_buf, "%lld messages", count);
            if (all && cwd[0] != '\0') {
                char *cwd_short = tui_cwd_for_footer(cwd);
                if (cwd_short[0] != '\0') {
                    pi_buf_append(&secondary_buf, " · ");
                    pi_buf_append(&secondary_buf, cwd_short);
                }
                free(cwd_short);
            }
            if (ui->sessions_show_path && path[0] != '\0') {
                char *path_short = tui_cwd_for_footer(path);
                if (path_short[0] != '\0') {
                    pi_buf_append(&secondary_buf, " · ");
                    pi_buf_append(&secondary_buf, path_short);
                }
                free(path_short);
            }
            char *secondary = pi_buf_steal(&secondary_buf);
            tui_overlay_add_item(ui, full_label, secondary, path, path, false);
            free(first_line); free(label); free(full_label); free(secondary);
    }
    static const char *const sort_names[] = {"Threaded", "Recent", "Relevance"};
    int sort_index = (int)ui->sessions_sort;
    if (sort_index < 0 || sort_index > 2) sort_index = 0;
    bool relevance_idle = ui->sessions_sort == TUI_SESSION_SORT_RELEVANCE &&
                          (ui->overlay.filter == NULL || ui->overlay.filter[0] == '\0');
    ui->overlay.note = pi_asprintf("Sort: %s%s · Name: %s · Path: %s",
                                   sort_names[sort_index],
                                   relevance_idle ? " (type to search)" : "",
                                   ui->sessions_named_only ? "Named" : "All",
                                   ui->sessions_show_path ? "on" : "off");
    free(entries);
    free(order);
    free(depths);
    pi_json_free(sessions);
    tui_overlay_refilter(ui, true);
}

static void tui_sessions_set_filter(tui_ui_t *ui, const char *text) {
    tui_overlay_t *ov = &ui->overlay;
    if (text == NULL) text = "";
    size_t len = strlen(text);
    if (len + 1 > ov->filter_cap) {
        size_t cap = ov->filter_cap == 0 ? 64 : ov->filter_cap * 2;
        while (cap < len + 1) cap *= 2;
        ov->filter = pi_realloc(ov->filter, cap);
        ov->filter_cap = cap;
    }
    memcpy(ov->filter, text, len + 1);
    ov->filter_len = len;
}

static void tui_sessions_begin_rename(tui_ui_t *ui) {
    tui_item_t *item = tui_overlay_selected(ui);
    if (item == NULL || item->value == NULL || item->value[0] == '\0') return;
    pi_ca_session_t *session = pi_ca_session_load(item->value, NULL);
    const char *name = session != NULL ? pi_ca_session_name(session) : "";
    free(ui->sessions_rename_path);
    ui->sessions_rename_path = pi_strdup(item->value);
    ui->sessions_renaming = true;
    tui_sessions_set_filter(ui, name != NULL ? name : "");
    pi_ca_session_free(session);
}

static void tui_sessions_finish_rename(tui_ui_t *ui) {
    char *name = pi_str_trim_dup(ui->overlay.filter != NULL ? ui->overlay.filter : "");
    if (name[0] == '\0') {
        free(name);
        return;
    }
    char *path = ui->sessions_rename_path != NULL ? pi_strdup(ui->sessions_rename_path) : NULL;
    int rc = -1;
    if (path != NULL) {
        const char *current = pi_ca_session_path(ui->runtime->session);
        if (current != NULL && current[0] != '\0' && strcmp(current, path) == 0) {
            rc = pi_ca_session_append_session_info(ui->runtime->session, name);
        } else {
            pi_ca_session_t *session = pi_ca_session_load(path, NULL);
            if (session != NULL) {
                rc = pi_ca_session_append_session_info(session, name);
                pi_ca_session_free(session);
            }
        }
    }
    free(ui->sessions_rename_path);
    ui->sessions_rename_path = NULL;
    ui->sessions_renaming = false;
    tui_open_sessions_selector(ui);
    if (rc == 0) tui_append_notice(ui, "Session renamed.");
    else tui_append_notice(ui, "Could not rename session.");
    free(path);
    free(name);
}

static void tui_sessions_request_delete(tui_ui_t *ui) {
    tui_item_t *item = tui_overlay_selected(ui);
    if (item == NULL || item->value == NULL || item->value[0] == '\0') return;
    const char *current = pi_ca_session_path(ui->runtime->session);
    if (current != NULL && current[0] != '\0' && strcmp(current, item->value) == 0) {
        tui_append_notice(ui, "Cannot delete the currently active session.");
        return;
    }
    char *path = pi_strdup(item->value);
    free(ui->sessions_delete_path);
    ui->sessions_delete_path = pi_strdup(path);
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_CONFIRM_DELETE;
    ui->overlay.max_visible = 10;
    tui_overlay_add_item(ui, "Delete session", NULL, path, "delete", false);
    tui_overlay_add_item(ui, "Cancel", NULL, path, "cancel", false);
    ui->overlay.note = pi_asprintf("Delete session file: %s", path);
    tui_overlay_refilter(ui, true);
    free(path);
}

static void tui_sessions_finish_delete(tui_ui_t *ui, bool confirm) {
    char *path = ui->sessions_delete_path != NULL ? pi_strdup(ui->sessions_delete_path) : NULL;
    tui_overlay_clear(ui);
    int rc = -1;
    if (confirm && path != NULL) {
        const char *current = pi_ca_session_path(ui->runtime->session);
        if (current == NULL || strcmp(current, path) != 0) rc = remove(path) == 0 ? 0 : -1;
    }
    tui_open_sessions_selector(ui);
    if (confirm) {
        if (rc == 0) tui_append_notice(ui, "Session deleted.");
        else tui_append_notice(ui, "Could not delete session.");
    }
    free(path);
}

static void tui_sessions_cycle_sort(tui_ui_t *ui) {
    ui->sessions_sort = (tui_session_sort_t)(((int)ui->sessions_sort + 1) % 3);
    tui_open_sessions_selector(ui);
}

static void tui_sessions_toggle_path(tui_ui_t *ui) {
    ui->sessions_show_path = !ui->sessions_show_path;
    tui_open_sessions_selector(ui);
}

static void tui_sessions_toggle_named(tui_ui_t *ui) {
    ui->sessions_named_only = !ui->sessions_named_only;
    tui_open_sessions_selector(ui);
}

static void tui_open_fork_selector(tui_ui_t *ui) {
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_FORK;
    ui->overlay.max_visible = 10;
    const pi_json *entries = pi_ca_session_entries(ui->runtime->session);
    for (size_t i = 0; entries != NULL && i < entries->u.array.count; ++i) {
        const pi_json *entry = entries->u.array.items[i];
        if (strcmp(pi_json_value_string(entry, "type", ""), "message") != 0) continue;
        const pi_json *msg = pi_json_object_get(entry, "message");
        if (msg == NULL || strcmp(pi_json_value_string(msg, "role", ""), "user") != 0) continue;
        char *text = pi_ai_content_text_alloc(pi_json_object_get(msg, "content"));
        char *label = tui_single_line(text[0] != '\0' ? text : "(empty message)", 80);
        char *detail = tui_single_line(text, 160);
        const char *id = pi_json_value_string(entry, "id", "");
        char *secondary = pi_asprintf("message %zu", i + 1);
        tui_overlay_add_item(ui, label, secondary, detail, id, false);
        free(text); free(label); free(detail); free(secondary);
    }
    tui_overlay_refilter(ui, true);
    if (ui->overlay.filtered_count > 0) ui->overlay.selected = ui->overlay.filtered_count - 1;
}

static const char *tui_entry_summary(const pi_json *entry, char **text_out) {
    *text_out = NULL;
    const char *type = pi_json_value_string(entry, "type", "");
    if (strcmp(type, "message") == 0) {
        const pi_json *msg = pi_json_object_get(entry, "message");
        const char *role = pi_json_value_string(msg, "role", "message");
        char *text = pi_ai_content_text_alloc(pi_json_object_get(msg, "content"));
        *text_out = text;
        if (strcmp(role, "user") == 0) return "user";
        if (strcmp(role, "assistant") == 0) return "assistant";
        if (strcmp(role, "toolResult") == 0) return "tool";
        if (strcmp(role, "bashExecution") == 0) return "bash";
        return role;
    }
    if (strcmp(type, "compaction") == 0) { *text_out = pi_strdup("Compacted history"); return "compaction"; }
    if (strcmp(type, "branch_summary") == 0) { *text_out = pi_strdup("Branch summary"); return "summary"; }
    if (strcmp(type, "session_info") == 0) { *text_out = pi_strdup(pi_json_value_string(entry, "name", "")); return "name"; }
    if (strcmp(type, "model_change") == 0) {
        *text_out = pi_asprintf("%s/%s", pi_json_value_string(entry, "provider", ""), pi_json_value_string(entry, "modelId", ""));
        return "model";
    }
    if (strcmp(type, "thinking_level_change") == 0) {
        *text_out = pi_strdup(pi_json_value_string(entry, "thinkingLevel", ""));
        return "thinking";
    }
    if (strcmp(type, "custom") == 0) { *text_out = pi_strdup(pi_json_value_string(entry, "customType", "custom")); return "custom"; }
    return type;
}

static const char *const TUI_TREE_FILTER_NAMES[] = {"default", "no-tools", "user-only", "labeled-only", "all", NULL};

static tui_tree_filter_t tui_tree_filter_from_string(const char *value) {
    if (value == NULL) return TUI_TREE_FILTER_DEFAULT;
    for (int i = 0; TUI_TREE_FILTER_NAMES[i] != NULL; ++i) {
        if (strcmp(TUI_TREE_FILTER_NAMES[i], value) == 0) return (tui_tree_filter_t)i;
    }
    return TUI_TREE_FILTER_DEFAULT;
}

static const char *tui_tree_filter_status(tui_tree_filter_t filter) {
    switch (filter) {
        case TUI_TREE_FILTER_NO_TOOLS: return " [no-tools]";
        case TUI_TREE_FILTER_USER_ONLY: return " [user]";
        case TUI_TREE_FILTER_LABELED_ONLY: return " [labeled]";
        case TUI_TREE_FILTER_ALL: return " [all]";
        default: return "";
    }
}

static bool tui_tree_message_has_text(const pi_json *message) {
    const pi_json *content = pi_json_object_get(message, "content");
    if (content == NULL) return false;
    if (content->type == PI_JSON_STRING) return content->u.string.ptr != NULL && content->u.string.ptr[0] != '\0';
    if (content->type == PI_JSON_ARRAY) {
        for (size_t i = 0; i < content->u.array.count; ++i) {
            const pi_json *block = content->u.array.items[i];
            if (strcmp(pi_json_value_string(block, "type", ""), "text") != 0) continue;
            const char *text = pi_json_value_string(block, "text", "");
            if (text[0] != '\0') return true;
        }
    }
    return false;
}

static bool tui_tree_entry_is_settings(const char *type, const pi_json *entry) {
    (void)entry;
    return strcmp(type, "label") == 0 || strcmp(type, "context_edit") == 0 ||
           strcmp(type, "custom") == 0 || strcmp(type, "model_change") == 0 ||
           strcmp(type, "thinking_level_change") == 0 || strcmp(type, "session_info") == 0;
}

static bool tui_tree_entry_visible(const pi_json *node, const char *leaf_id, tui_tree_filter_t filter) {
    const pi_json *entry = pi_json_object_get(node, "entry");
    if (entry == NULL || entry->type != PI_JSON_OBJECT) return false;
    const char *type = pi_json_value_string(entry, "type", "");
    const char *id = pi_json_value_string(entry, "id", "");
    if (strcmp(type, "usage") == 0) return false;
    if (strcmp(type, "message") == 0) {
        const pi_json *message = pi_json_object_get(entry, "message");
        const char *role = pi_json_value_string(message, "role", "");
        bool is_leaf = leaf_id != NULL && strcmp(id, leaf_id) == 0;
        if (strcmp(role, "assistant") == 0 && !is_leaf) {
            const char *stop = pi_json_value_string(message, "stopReason", NULL);
            bool error_or_aborted = stop != NULL && strcmp(stop, "stop") != 0 && strcmp(stop, "toolUse") != 0;
            if (!tui_tree_message_has_text(message) && !error_or_aborted) return false;
        }
    }
    bool settings = tui_tree_entry_is_settings(type, entry);
    switch (filter) {
        case TUI_TREE_FILTER_USER_ONLY:
            if (strcmp(type, "message") != 0) return false;
            return strcmp(pi_json_value_string(pi_json_object_get(entry, "message"), "role", ""), "user") == 0;
        case TUI_TREE_FILTER_NO_TOOLS:
            if (settings) return false;
            if (strcmp(type, "message") == 0 &&
                strcmp(pi_json_value_string(pi_json_object_get(entry, "message"), "role", ""), "toolResult") == 0) return false;
            return true;
        case TUI_TREE_FILTER_LABELED_ONLY: {
            const char *label = pi_json_value_string(node, "label", NULL);
            return label != NULL && label[0] != '\0';
        }
        case TUI_TREE_FILTER_ALL:
            return true;
        default:
            return !settings;
    }
}

static void tui_tree_add_children(tui_ui_t *ui, const pi_json *nodes, int depth, const char *leaf_id,
                                  tui_tree_filter_t filter, size_t *selectable) {
    if (nodes == NULL || nodes->type != PI_JSON_ARRAY || depth > 128) return;
    for (size_t i = 0; i < nodes->u.array.count; ++i) {
        const pi_json *node = nodes->u.array.items[i];
        if (node == NULL || node->type != PI_JSON_OBJECT) continue;
        const pi_json *entry = pi_json_object_get(node, "entry");
        const char *id = entry != NULL ? pi_json_value_string(entry, "id", "") : "";
        bool visible = tui_tree_entry_visible(node, leaf_id, filter);
        if (visible && entry != NULL) {
            char *text = NULL;
            const char *kind = tui_entry_summary(entry, &text);
            if (text == NULL) text = pi_strdup("");
            char *single = tui_single_line(text, 90);
            pi_buf_t label_buf;
            pi_buf_init(&label_buf);
            for (int d = 0; d < depth; ++d) pi_buf_append(&label_buf, "  ");
            if (depth > 0) pi_buf_append(&label_buf, "└─ ");
            const char *label = pi_json_value_string(node, "label", NULL);
            if (label != NULL && label[0] != '\0') {
                pi_buf_appendf(&label_buf, "[%s]", label);
                const char *label_ts = pi_json_value_string(node, "labelTimestamp", NULL);
                if (ui->tree_show_label_timestamps && label_ts != NULL && label_ts[0] != '\0') {
                    pi_buf_appendf(&label_buf, " @%s", label_ts);
                }
                pi_buf_append_char(&label_buf, ' ');
            }
            pi_buf_appendf(&label_buf, "%s: %s", kind, single);
            char *label_text = pi_buf_steal(&label_buf);
            char *detail = tui_single_line(text, 160);
            bool current = leaf_id != NULL && strcmp(id, leaf_id) == 0;
            tui_overlay_add_item(ui, label_text, id, detail, id, current);
            (*selectable)++;
            if (current) ui->overlay.selected = *selectable - 1;
            free(single); free(label_text); free(detail); free(text);
        }
        bool folded = id[0] != '\0' && pi_strlist_contains(&ui->tree_folded, id) != 0;
        const pi_json *children = pi_json_object_get(node, "children");
        if (!folded) {
            tui_tree_add_children(ui, children, visible ? depth + 1 : depth, leaf_id, filter, selectable);
        }
    }
}

static void tui_open_tree_selector_with_filter(tui_ui_t *ui, tui_tree_filter_t filter) {
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_TREE;
    ui->overlay.max_visible = 10;
    ui->tree_filter = filter;
    const char *leaf_id = pi_ca_session_leaf(ui->runtime->session);
    pi_json *tree = pi_ca_session_get_tree(ui->runtime->session);
    const pi_json *nodes = pi_json_object_get(tree, "tree");
    size_t selectable = 0;
    tui_tree_add_children(ui, nodes, 0, leaf_id, filter, &selectable);
    pi_json_free(tree);
    tui_overlay_refilter(ui, false);
    if (ui->overlay.filtered_count > 0 && ui->overlay.selected >= ui->overlay.filtered_count) {
        ui->overlay.selected = ui->overlay.filtered_count - 1;
    }
    free(ui->overlay.note);
    if (ui->tree_folded.count > 0) {
        ui->overlay.note = pi_asprintf("Tree filter%s · %zu folded · Ctrl+D default · Ctrl+T no-tools · Ctrl+U user-only · Ctrl+L labeled · Ctrl+A all · Ctrl+O cycle",
                                       tui_tree_filter_status(filter), ui->tree_folded.count);
    } else {
        ui->overlay.note = pi_asprintf("Tree filter%s · Ctrl+D default · Ctrl+T no-tools · Ctrl+U user-only · Ctrl+L labeled · Ctrl+A all · Ctrl+O cycle",
                                       tui_tree_filter_status(filter));
    }
}

static void tui_open_tree_selector(tui_ui_t *ui) {
    pi_strlist_free(&ui->tree_folded);
    pi_strlist_init(&ui->tree_folded);
    ui->tree_show_label_timestamps = false;
    tui_tree_filter_t filter = tui_tree_filter_from_string(
        pi_ca_settings_string(&ui->runtime->settings, "treeFilterMode", "default"));
    tui_open_tree_selector_with_filter(ui, filter);
}


static void tui_tree_rebuild_preserving(tui_ui_t *ui, const char *selected_id) {
    tui_tree_filter_t filter = ui->tree_filter;
    tui_open_tree_selector_with_filter(ui, filter);
    if (selected_id == NULL || selected_id[0] == '\0') return;
    for (size_t i = 0; i < ui->overlay.filtered_count; ++i) {
        const tui_item_t *item = &ui->overlay.items[ui->overlay.filtered[i]];
        if (item->value != NULL && strcmp(item->value, selected_id) == 0) {
            ui->overlay.selected = i;
            break;
        }
    }
}

static bool tui_tree_node_has_children(const pi_ca_session_t *session, const char *id) {
    if (session == NULL || id == NULL || id[0] == '\0') return false;
    const pi_json *entries = pi_ca_session_entries(session);
    for (size_t i = 0; entries != NULL && i < entries->u.array.count; ++i) {
        const pi_json *entry = entries->u.array.items[i];
        if (strcmp(pi_json_value_string(entry, "parentId", ""), id) == 0) return true;
    }
    return false;
}

static char *tui_tree_label_for(const pi_ca_session_t *session, const char *target_id) {
    char *result = NULL;
    const pi_json *entries = session != NULL ? pi_ca_session_entries(session) : NULL;
    for (size_t i = 0; entries != NULL && i < entries->u.array.count; ++i) {
        const pi_json *entry = entries->u.array.items[i];
        if (strcmp(pi_json_value_string(entry, "type", ""), "label") != 0) continue;
        if (strcmp(pi_json_value_string(entry, "targetId", ""), target_id) != 0) continue;
        const char *label = pi_json_value_string(entry, "label", NULL);
        free(result);
        result = label != NULL ? pi_strdup(label) : NULL;
    }
    return result;
}

static void tui_tree_fold_remove(tui_ui_t *ui, const char *id) {
    if (id == NULL) return;
    for (size_t i = 0; i < ui->tree_folded.count; ++i) {
        if (strcmp(ui->tree_folded.items[i], id) != 0) continue;
        free(ui->tree_folded.items[i]);
        for (size_t j = i + 1; j < ui->tree_folded.count; ++j) {
            ui->tree_folded.items[j - 1] = ui->tree_folded.items[j];
        }
        ui->tree_folded.count--;
        return;
    }
}

static void tui_tree_fold_or_up(tui_ui_t *ui) {
    tui_item_t *selected = tui_overlay_selected(ui);
    if (selected == NULL || selected->value == NULL) return;
    char *id = pi_strdup(selected->value);
    bool folded = pi_strlist_contains(&ui->tree_folded, id) != 0;
    if (!folded && tui_tree_node_has_children(ui->runtime->session, id)) {
        pi_strlist_push(&ui->tree_folded, id);
        tui_tree_rebuild_preserving(ui, id);
    } else {
        tui_overlay_move(ui, -1);
    }
    free(id);
}

static void tui_tree_unfold_or_down(tui_ui_t *ui) {
    tui_item_t *selected = tui_overlay_selected(ui);
    if (selected == NULL || selected->value == NULL) return;
    char *id = pi_strdup(selected->value);
    if (pi_strlist_contains(&ui->tree_folded, id) != 0) {
        tui_tree_fold_remove(ui, id);
        tui_tree_rebuild_preserving(ui, id);
    } else {
        tui_overlay_move(ui, 1);
    }
    free(id);
}

static void tui_tree_begin_label_edit(tui_ui_t *ui) {
    tui_item_t *selected = tui_overlay_selected(ui);
    if (selected == NULL || selected->value == NULL || selected->value[0] == '\0') return;
    char *id = pi_strdup(selected->value);
    char *label = tui_tree_label_for(ui->runtime->session, id);
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_TREE_LABEL;
    ui->overlay.max_visible = 10;
    ui->tree_label_target = pi_strdup(id);
    tui_sessions_set_filter(ui, label != NULL ? label : "");
    ui->overlay.note = pi_strdup("Enter save · Esc cancel · empty clears the label");
    free(label);
    free(id);
}

static void tui_tree_finish_label_edit(tui_ui_t *ui) {
    char *name = pi_str_trim_dup(ui->overlay.filter != NULL ? ui->overlay.filter : "");
    if (ui->tree_label_target != NULL && ui->tree_label_target[0] != '\0') {
        pi_ca_session_append_label(ui->runtime->session, ui->tree_label_target,
                                   name[0] != '\0' ? name : NULL);
    }
    free(name);
    free(ui->tree_label_target);
    ui->tree_label_target = NULL;
    tui_open_tree_selector_with_filter(ui, ui->tree_filter);
}

static void tui_sync_agent_messages(tui_ui_t *ui) {
    if (ui->runtime->agent == NULL) return;
    pi_json *messages = pi_ca_session_context_messages(ui->runtime->session);
    pi_agent_set_messages(ui->runtime->agent, messages);
    pi_json_free(messages);
}

static void tui_reset_live_state(tui_ui_t *ui) {
    ui->live_text[0] = '\0'; ui->live_text_len = 0;
    ui->live_thinking[0] = '\0'; ui->live_thinking_len = 0;
    free(ui->error_text); ui->error_text = NULL;
    ui->chat_scroll = 0;
}

static bool tui_fork_at_entry(tui_ui_t *ui, const char *entry_id, const char *notice) {
    char *error = NULL;
    pi_ca_session_t *forked = pi_ca_session_fork_at(ui->runtime->session, entry_id,
                                                    ui->runtime->session_dir, ui->runtime->agent_dir, &error);
    if (forked == NULL) {
        char *message = pi_asprintf("Could not fork session: %s", error != NULL ? error : "unknown error");
        tui_append_notice(ui, message);
        free(message); free(error);
        return false;
    }
    free(error);
    pi_ca_session_free(ui->runtime->session);
    ui->runtime->session = forked;
    tui_sync_agent_messages(ui);
    tui_reset_live_state(ui);
    pi_strlist_free(&ui->notices); pi_strlist_init(&ui->notices);
    tui_load_messages(ui);
    tui_refresh_stats(ui);
    tui_rebuild_transcript(ui);
    if (notice != NULL) tui_append_notice(ui, notice);
    return true;
}

static void tui_save_default_model(tui_ui_t *ui) {
    tui_item_t *item = tui_overlay_selected(ui);
    if (item == NULL || item->value == NULL) return;
    const char *slash = strchr(item->value, '/');
    if (slash == NULL) return;
    char *provider = pi_strndup(item->value, (size_t)(slash - item->value));
    const char *model = slash + 1;
    pi_json *pv = pi_json_new_cstr(provider);
    pi_json *mv = pi_json_new_cstr(model);
    tui_save_setting_value(ui, "defaultProvider", pv);
    tui_save_setting_value(ui, "defaultModel", mv);
    pi_json_free(pv); pi_json_free(mv);
    free(ui->overlay.note);
    ui->overlay.note = pi_asprintf("Saved default model: %s/%s", provider, model);
    free(provider);
}

static char *tui_model_thinking_get(tui_ui_t *ui, const char *full_id) {
    pi_json *per_model = pi_ca_settings_get(&ui->runtime->settings, "modelThinkingLevels");
    const char *level = per_model != NULL && per_model->type == PI_JSON_OBJECT
        ? pi_json_value_string(per_model, full_id, NULL) : NULL;
    char *result = level != NULL && level[0] != '\0' ? pi_strdup(level) : NULL;
    pi_json_free(per_model);
    return result;
}

static void tui_model_thinking_set(tui_ui_t *ui, const char *full_id, const char *level) {
    pi_ca_runtime_t *runtime = ui->runtime;
    char *path = pi_path_join(runtime->agent_dir, "settings.json");
    pi_json *disk = tui_load_json_object(path);
    pi_json *levels = pi_json_object_get(disk, "modelThinkingLevels");
    if (level != NULL) {
        if (levels == NULL || levels->type != PI_JSON_OBJECT) {
            levels = pi_json_new_object();
            pi_json_object_set(disk, "modelThinkingLevels", levels);
        }
        pi_json_object_set_cstr(levels, full_id, level);
    } else if (levels != NULL && levels->type == PI_JSON_OBJECT) {
        pi_json_object_remove(levels, full_id);
        if (levels->u.object.count == 0) pi_json_object_remove(disk, "modelThinkingLevels");
    }
    pi_write_json_file(path, disk);
    pi_json_free(disk);
    free(path);
    pi_json *merged = runtime->settings.merged;
    if (merged != NULL && merged->type == PI_JSON_OBJECT) {
        pi_json *merged_levels = pi_json_object_get(merged, "modelThinkingLevels");
        if (level != NULL) {
            if (merged_levels == NULL || merged_levels->type != PI_JSON_OBJECT) {
                merged_levels = pi_json_new_object();
                pi_json_object_set(merged, "modelThinkingLevels", merged_levels);
            }
            pi_json_object_set_cstr(merged_levels, full_id, level);
        } else if (merged_levels != NULL && merged_levels->type == PI_JSON_OBJECT) {
            pi_json_object_remove(merged_levels, full_id);
            if (merged_levels->u.object.count == 0) pi_json_object_remove(merged, "modelThinkingLevels");
        }
    }
}

static void tui_model_thinking_update_secondary(tui_ui_t *ui, tui_item_t *item) {
    if (item == NULL || item->value == NULL) return;
    char *override = tui_model_thinking_get(ui, item->value);
    char *secondary = pi_strdup(override != NULL ? override : "default");
    free(item->secondary);
    item->secondary = secondary;
    free(override);
}

static void tui_open_model_thinking_selector(tui_ui_t *ui) {
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_MODEL_THINKING;
    ui->overlay.max_visible = 10;
    pi_ca_runtime_t *runtime = ui->runtime;
    for (size_t i = 0; i < runtime->catalog.models.count; ++i) {
        const pi_ai_model_t *model = &runtime->catalog.models.items[i];
        char *value = pi_asprintf("%s/%s", model->provider, model->id);
        char *override = tui_model_thinking_get(ui, value);
        char *secondary = pi_strdup(override != NULL ? override : "default");
        char *detail = pi_asprintf("Model Name: %s", model->name != NULL ? model->name : model->id);
        tui_overlay_add_item(ui, value, secondary, detail, value, false);
        free(detail);
        free(secondary);
        free(override);
        free(value);
    }
    tui_overlay_refilter(ui, true);
    if (runtime->model != NULL) {
        char *current = pi_asprintf("%s/%s", runtime->model->provider, runtime->model->id);
        for (size_t i = 0; i < ui->overlay.filtered_count; ++i) {
            tui_item_t *item = &ui->overlay.items[ui->overlay.filtered[i]];
            if (item->value != NULL && strcmp(item->value, current) == 0) {
                ui->overlay.selected = i;
                break;
            }
        }
        free(current);
    }
    ui->overlay.note = pi_strdup("Enter cycles thinking levels; default removes the per-model override.");
}

static void tui_model_thinking_cycle(tui_ui_t *ui) {
    pi_ca_runtime_t *runtime = ui->runtime;
    tui_item_t *item = tui_overlay_selected(ui);
    if (item == NULL || item->value == NULL) return;
    char *full = pi_strdup(item->value);
    const char *slash = strchr(full, '/');
    if (slash == NULL) { free(full); return; }
    char *provider = pi_strndup(full, (size_t)(slash - full));
    const char *id = slash + 1;
    pi_ai_model_t *model = pi_ai_model_find_exact(&runtime->catalog.models, provider, id);
    if (model == NULL) { free(provider); free(full); return; }
    const char *levels[8];
    size_t count = tui_available_thinking_levels(model, levels, 8);
    char *current = tui_model_thinking_get(ui, full);
    const char *next = count > 0 ? levels[0] : NULL;
    for (size_t i = 0; current != NULL && i < count; ++i) {
        if (strcmp(levels[i], current) == 0) {
            next = i + 1 < count ? levels[i + 1] : NULL;
            break;
        }
    }
    tui_model_thinking_set(ui, full, next);
    bool current_model = runtime->model != NULL && runtime->model->provider != NULL &&
                         strcmp(provider, runtime->model->provider) == 0 &&
                         strcmp(id, runtime->model->id) == 0;
    if (current_model) {
        if (next != NULL) tui_set_thinking_level(ui, next);
        else {
            const char *fallback = pi_ca_settings_string(&runtime->settings, "defaultThinkingLevel", "medium");
            tui_set_thinking_level(ui, fallback);
        }
        tui_refresh_stats(ui);
    }
    tui_model_thinking_update_secondary(ui, item);
    free(ui->overlay.note);
    ui->overlay.note = pi_asprintf("Thinking level for %s: %s", full, next != NULL ? next : "default");
    free(current);
    free(provider);
    free(full);
}

static void tui_save_default_thinking(tui_ui_t *ui) {
    tui_item_t *item = tui_overlay_selected(ui);
    if (item == NULL || item->value == NULL || item->value[0] == '\0') return;
    pi_json *value = pi_json_new_cstr(item->value);
    tui_save_setting_value(ui, "defaultThinkingLevel", value);
    pi_json_free(value);
    free(ui->overlay.note);
    ui->overlay.note = pi_asprintf("Saved default thinking level: %s", item->value);
}

static void tui_overlay_confirm(tui_ui_t *ui) {
    tui_overlay_t *ov = &ui->overlay;
    tui_item_t *item = tui_overlay_selected(ui);
    if (item == NULL) {
        if (ov->kind == TUI_OVERLAY_SETTINGS) return;
        tui_overlay_clear(ui);
        return;
    }
    if (ov->kind == TUI_OVERLAY_SCOPED_MODELS) {
        tui_scoped_models_toggle(ui);
    } else if (ov->kind == TUI_OVERLAY_MODEL) {
        char *value = pi_strdup(item->value);
        tui_overlay_clear(ui);
        tui_set_model_value(ui, value);
        free(value);
    } else if (ov->kind == TUI_OVERLAY_THINKING) {
        char *value = pi_strdup(item->value);
        tui_overlay_clear(ui);
        tui_set_thinking_level(ui, value);
        tui_refresh_stats(ui);
        free(value);
    } else if (ov->kind == TUI_OVERLAY_SETTINGS) {
        const tui_setting_def_t *def = NULL;
        for (size_t i = 0; TUI_SETTING_DEFS[i].name != NULL; ++i) {
            if (strcmp(TUI_SETTING_DEFS[i].key, item->value) == 0) { def = &TUI_SETTING_DEFS[i]; break; }
        }
        if (def == NULL) return;
        if (strcmp(def->key, "modelThinkingLevels") == 0) {
            tui_open_model_thinking_selector(ui);
            return;
        }
        size_t selected_before = ov->selected;
        tui_setting_apply(ui, def);
        char value[32];
        tui_setting_format(ui, def, value, sizeof(value));
        free(item->secondary);
        item->secondary = pi_strdup(value);
        if (ov->filter != NULL && ov->filter[0] != '\0') {
            tui_overlay_refilter(ui, false);
            ov->selected = selected_before;
            if (ov->selected >= ov->filtered_count && ov->filtered_count > 0) ov->selected = ov->filtered_count - 1;
        }
    } else if (ov->kind == TUI_OVERLAY_SESSIONS) {
        char *path = pi_strdup(item->value);
        tui_overlay_clear(ui);
        tui_resume_session_from_picker(ui, path);
        free(path);
    } else if (ov->kind == TUI_OVERLAY_AUTH) {
        char *provider = pi_strdup(item->value != NULL ? item->value : "");
        if (ui->auth_logout) {
            ui->auth_logout = false;
            tui_auth_logout_provider(ui, provider);
        } else {
            tui_open_auth_input(ui, provider);
        }
        free(provider);
    } else if (ov->kind == TUI_OVERLAY_MISSING_CWD) {
        char *value = pi_strdup(item->value != NULL ? item->value : "cancel");
        char *path = ui->pending_session_path != NULL ? pi_strdup(ui->pending_session_path) : NULL;
        tui_overlay_clear(ui);
        if (path != NULL && strcmp(value, "continue") == 0) {
            char *notice = pi_asprintf("Resumed session in %s", ui->runtime->cwd);
            tui_switch_session_path(ui, path, notice, ui->runtime->cwd);
            free(notice);
        } else if (path != NULL && strcmp(value, "fork") == 0) {
            tui_fork_session_from_path(ui, path);
        } else {
            tui_append_notice(ui, "Resume cancelled.");
        }
        free(path);
        free(value);
    } else if (ov->kind == TUI_OVERLAY_CONFIRM_DELETE) {
        char *value = pi_strdup(item->value != NULL ? item->value : "cancel");
        tui_sessions_finish_delete(ui, strcmp(value, "delete") == 0);
        free(value);
    } else if (ov->kind == TUI_OVERLAY_FORK) {
        char *id = pi_strdup(item->value);
        tui_overlay_clear(ui);
        tui_fork_at_entry(ui, id, "Forked to new session.");
        free(id);
    } else if (ov->kind == TUI_OVERLAY_TREE) {
        char *id = pi_strdup(item->value);
        tui_overlay_clear(ui);
        if (pi_ca_session_set_leaf(ui->runtime->session, id) == 0) {
            tui_sync_agent_messages(ui);
            tui_reset_live_state(ui);
            tui_load_messages(ui);
            tui_refresh_stats(ui);
            tui_rebuild_transcript(ui);
            tui_append_notice(ui, "Switched branch.");
        } else {
            tui_append_notice(ui, "Could not switch branch.");
        }
        free(id);
    } else if (ov->kind == TUI_OVERLAY_MODEL_THINKING) {
        tui_model_thinking_cycle(ui);
    }
}

static void tui_open_search(tui_ui_t *ui) {
    tui_overlay_clear(ui);
    ui->overlay.kind = TUI_OVERLAY_SEARCH;
    ui->overlay.max_visible = 10;
    ui->ac_open = false;
    ui->ac_dismissed = false;
    ui->file_ac_open = false;
    ui->file_ac_dismissed = false;
    tui_file_ac_clear(ui);
    tui_search_update(ui, true);
}

static void tui_overlay_handle_key(tui_ui_t *ui, const pi_key_event_t *key, bool *running) {
    tui_overlay_t *ov = &ui->overlay;
    (void)running;
    if (ov->kind == TUI_OVERLAY_SEARCH) {
        if (key->type == PI_KEY_ESCAPE || key->type == PI_KEY_CTRL_C) {
            tui_overlay_clear(ui);
            return;
        }
        if (key->type == PI_KEY_ENTER || key->type == PI_KEY_SHIFT_ENTER) {
            tui_search_move(ui, key->type == PI_KEY_SHIFT_ENTER || key->shift ? -1 : 1);
            return;
        }
        if (key->type == PI_KEY_CTRL_G) {
            tui_search_move(ui, key->shift ? -1 : 1);
            return;
        }
        if (key->type == PI_KEY_BACKSPACE || key->type == PI_KEY_DELETE) {
            if (ov->filter_len > 0) {
                size_t pos = ov->filter_len;
                while (pos > 0 && ((unsigned char)ov->filter[pos - 1] & 0xC0) == 0x80) pos--;
                if (pos > 0) pos--;
                ov->filter_len = pos;
                ov->filter[pos] = '\0';
                tui_search_update(ui, true);
            }
            return;
        }
        if (key->type == PI_KEY_CHAR && key->text_len > 0 &&
            memchr(key->text, '\n', key->text_len) == NULL &&
            memchr(key->text, '\r', key->text_len) == NULL) {
            if (ov->filter_len + key->text_len + 1 > ov->filter_cap) {
                size_t cap = ov->filter_cap == 0 ? 64 : ov->filter_cap * 2;
                while (cap < ov->filter_len + key->text_len + 1) cap *= 2;
                ov->filter = pi_realloc(ov->filter, cap);
                ov->filter_cap = cap;
            }
            memcpy(ov->filter + ov->filter_len, key->text, key->text_len);
            ov->filter_len += key->text_len;
            ov->filter[ov->filter_len] = '\0';
            tui_search_update(ui, true);
        }
        return;
    }
    if (ov->kind == TUI_OVERLAY_TREE_LABEL) {
        if (key->type == PI_KEY_ESCAPE || key->type == PI_KEY_CTRL_C) {
            free(ui->tree_label_target);
            ui->tree_label_target = NULL;
            tui_open_tree_selector_with_filter(ui, ui->tree_filter);
            return;
        }
        if (key->type == PI_KEY_ENTER) {
            tui_tree_finish_label_edit(ui);
            return;
        }
        if (key->type == PI_KEY_BACKSPACE || key->type == PI_KEY_DELETE) {
            if (ov->filter_len > 0) {
                size_t pos = ov->filter_len;
                while (pos > 0 && ((unsigned char)ov->filter[pos - 1] & 0xC0) == 0x80) pos--;
                if (pos > 0) pos--;
                ov->filter_len = pos;
                ov->filter[pos] = '\0';
            }
            return;
        }
        if (key->type == PI_KEY_CHAR && key->text_len > 0 &&
            memchr(key->text, '\n', key->text_len) == NULL &&
            memchr(key->text, '\r', key->text_len) == NULL) {
            if (ov->filter_len + key->text_len + 1 > ov->filter_cap) {
                size_t cap = ov->filter_cap == 0 ? 64 : ov->filter_cap * 2;
                while (cap < ov->filter_len + key->text_len + 1) cap *= 2;
                ov->filter = pi_realloc(ov->filter, cap);
                ov->filter_cap = cap;
            }
            memcpy(ov->filter + ov->filter_len, key->text, key->text_len);
            ov->filter_len += key->text_len;
            ov->filter[ov->filter_len] = '\0';
        }
        return;
    }
    if (ov->kind == TUI_OVERLAY_SESSIONS && ui->sessions_renaming) {
        if (key->type == PI_KEY_ESCAPE || key->type == PI_KEY_CTRL_C) {
            free(ui->sessions_rename_path);
            ui->sessions_rename_path = NULL;
            ui->sessions_renaming = false;
            tui_open_sessions_selector(ui);
            return;
        }
        if (key->type == PI_KEY_ENTER) {
            tui_sessions_finish_rename(ui);
            return;
        }
        if (key->type == PI_KEY_BACKSPACE || key->type == PI_KEY_DELETE) {
            if (ov->filter_len > 0) {
                size_t pos = ov->filter_len;
                while (pos > 0 && ((unsigned char)ov->filter[pos - 1] & 0xC0) == 0x80) pos--;
                if (pos > 0) pos--;
                ov->filter_len = pos;
                ov->filter[pos] = '\0';
            }
            return;
        }
        if (key->type == PI_KEY_CHAR && key->text_len > 0 &&
            memchr(key->text, '\n', key->text_len) == NULL &&
            memchr(key->text, '\r', key->text_len) == NULL) {
            if (ov->filter_len + key->text_len + 1 > ov->filter_cap) {
                size_t cap = ov->filter_cap == 0 ? 64 : ov->filter_cap * 2;
                while (cap < ov->filter_len + key->text_len + 1) cap *= 2;
                ov->filter = pi_realloc(ov->filter, cap);
                ov->filter_cap = cap;
            }
            memcpy(ov->filter + ov->filter_len, key->text, key->text_len);
            ov->filter_len += key->text_len;
            ov->filter[ov->filter_len] = '\0';
        }
        return;
    }
    if (ov->kind == TUI_OVERLAY_AUTH_INPUT) {
        if (key->type == PI_KEY_ESCAPE || key->type == PI_KEY_CTRL_C) {
            tui_open_auth_selector(ui, false);
            return;
        }
        if (key->type == PI_KEY_ENTER) {
            tui_auth_finish_login(ui);
            return;
        }
        if (key->type == PI_KEY_BACKSPACE || key->type == PI_KEY_DELETE) {
            if (ov->filter_len > 0) {
                size_t pos = ov->filter_len;
                while (pos > 0 && ((unsigned char)ov->filter[pos - 1] & 0xC0) == 0x80) pos--;
                if (pos > 0) pos--;
                ov->filter_len = pos;
                ov->filter[pos] = '\0';
            }
            return;
        }
        if (key->type == PI_KEY_CHAR && key->text_len > 0 &&
            memchr(key->text, '\n', key->text_len) == NULL &&
            memchr(key->text, '\r', key->text_len) == NULL) {
            if (ov->filter_len + key->text_len + 1 > ov->filter_cap) {
                size_t cap = ov->filter_cap == 0 ? 64 : ov->filter_cap * 2;
                while (cap < ov->filter_len + key->text_len + 1) cap *= 2;
                ov->filter = pi_realloc(ov->filter, cap);
                ov->filter_cap = cap;
            }
            memcpy(ov->filter + ov->filter_len, key->text, key->text_len);
            ov->filter_len += key->text_len;
            ov->filter[ov->filter_len] = '\0';
        }
        return;
    }
    if (ov->kind == TUI_OVERLAY_MODEL &&
        tui_action_matches(ui, TUI_ACTION_MODELS_SAVE, key)) {
        tui_save_default_model(ui);
        return;
    }
    if (ov->kind == TUI_OVERLAY_SCOPED_MODELS) {
        if (tui_action_matches(ui, TUI_ACTION_MODELS_SAVE, key)) { tui_save_scoped_models(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_MODELS_ENABLE_ALL, key)) { tui_scoped_models_enable_all(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_MODELS_CLEAR_ALL, key)) { tui_scoped_models_clear_all(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_MODELS_TOGGLE_PROVIDER, key)) { tui_scoped_models_toggle_provider(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_MODELS_REORDER_UP, key)) { tui_scoped_models_move(ui, -1); return; }
        if (tui_action_matches(ui, TUI_ACTION_MODELS_REORDER_DOWN, key)) { tui_scoped_models_move(ui, 1); return; }
    }
    if (ov->kind == TUI_OVERLAY_THINKING &&
        tui_action_matches(ui, TUI_ACTION_THINKING_SAVE, key)) {
        tui_save_default_thinking(ui);
        return;
    }
    if (ov->kind == TUI_OVERLAY_SESSIONS) {
        if (tui_action_matches(ui, TUI_ACTION_SESSION_TOGGLE_SORT, key)) { tui_sessions_cycle_sort(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_SESSION_TOGGLE_NAMED_FILTER, key)) { tui_sessions_toggle_named(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_SESSION_TOGGLE_PATH, key)) { tui_sessions_toggle_path(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_SESSION_RENAME, key)) { tui_sessions_begin_rename(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_SESSION_DELETE, key)) { tui_sessions_request_delete(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_SESSION_DELETE_NONINVASIVE, key) &&
            (ov->filter == NULL || ov->filter[0] == '\0')) {
            tui_sessions_request_delete(ui);
            return;
        }
    }
    if (ov->kind == TUI_OVERLAY_CONFIRM_DELETE &&
        (key->type == PI_KEY_ESCAPE || key->type == PI_KEY_CTRL_C)) {
        tui_sessions_finish_delete(ui, false);
        return;
    }
    if (ov->kind == TUI_OVERLAY_TREE) {
        if (tui_action_matches(ui, TUI_ACTION_TREE_FOLD_OR_UP, key)) { tui_tree_fold_or_up(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_TREE_UNFOLD_OR_DOWN, key)) { tui_tree_unfold_or_down(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_TREE_EDIT_LABEL, key)) { tui_tree_begin_label_edit(ui); return; }
        if (tui_action_matches(ui, TUI_ACTION_TREE_TOGGLE_LABEL_TIMESTAMP, key)) {
            ui->tree_show_label_timestamps = !ui->tree_show_label_timestamps;
            tui_item_t *selected = tui_overlay_selected(ui);
            char *selected_id = selected != NULL && selected->value != NULL ? pi_strdup(selected->value) : NULL;
            tui_tree_rebuild_preserving(ui, selected_id);
            free(selected_id);
            return;
        }
        tui_tree_filter_t next = ui->tree_filter;
        bool changed = true;
        if (tui_action_matches(ui, TUI_ACTION_TREE_FILTER_DEFAULT, key)) next = TUI_TREE_FILTER_DEFAULT;
        else if (tui_action_matches(ui, TUI_ACTION_TREE_FILTER_NO_TOOLS, key))
            next = ui->tree_filter == TUI_TREE_FILTER_NO_TOOLS ? TUI_TREE_FILTER_DEFAULT : TUI_TREE_FILTER_NO_TOOLS;
        else if (tui_action_matches(ui, TUI_ACTION_TREE_FILTER_USER_ONLY, key))
            next = ui->tree_filter == TUI_TREE_FILTER_USER_ONLY ? TUI_TREE_FILTER_DEFAULT : TUI_TREE_FILTER_USER_ONLY;
        else if (tui_action_matches(ui, TUI_ACTION_TREE_FILTER_LABELED_ONLY, key))
            next = ui->tree_filter == TUI_TREE_FILTER_LABELED_ONLY ? TUI_TREE_FILTER_DEFAULT : TUI_TREE_FILTER_LABELED_ONLY;
        else if (tui_action_matches(ui, TUI_ACTION_TREE_FILTER_ALL, key))
            next = ui->tree_filter == TUI_TREE_FILTER_ALL ? TUI_TREE_FILTER_DEFAULT : TUI_TREE_FILTER_ALL;
        else if (tui_action_matches(ui, TUI_ACTION_TREE_FILTER_CYCLE_FORWARD, key))
            next = (tui_tree_filter_t)(((int)ui->tree_filter + 1) % 5);
        else if (tui_action_matches(ui, TUI_ACTION_TREE_FILTER_CYCLE_BACKWARD, key))
            next = (tui_tree_filter_t)(((int)ui->tree_filter + 4) % 5);
        else changed = false;
        if (changed) {
            pi_strlist_free(&ui->tree_folded);
            pi_strlist_init(&ui->tree_folded);
            tui_open_tree_selector_with_filter(ui, next);
            return;
        }
    }
    switch (key->type) {
        case PI_KEY_ESCAPE:
        case PI_KEY_CTRL_C:
            tui_overlay_clear(ui);
            return;
        case PI_KEY_TAB:
            if (ov->kind == TUI_OVERLAY_SESSIONS) {
                ui->sessions_all = !ui->sessions_all;
                tui_open_sessions_selector(ui);
            }
            return;
        case PI_KEY_UP:
            tui_overlay_move(ui, -1);
            return;
        case PI_KEY_DOWN:
            tui_overlay_move(ui, 1);
            return;
        case PI_KEY_PAGE_UP:
            tui_overlay_move(ui, -(ov->max_visible > 0 ? ov->max_visible : 10));
            return;
        case PI_KEY_PAGE_DOWN:
            tui_overlay_move(ui, ov->max_visible > 0 ? ov->max_visible : 10);
            return;
        case PI_KEY_ENTER:
            tui_overlay_confirm(ui);
            return;
        case PI_KEY_BACKSPACE:
        case PI_KEY_DELETE:
            if (ov->filter_len > 0) {
                size_t pos = ov->filter_len;
                while (pos > 0 && ((unsigned char)ov->filter[pos - 1] & 0xC0) == 0x80) pos--;
                if (pos > 0) pos--;
                ov->filter_len = pos;
                ov->filter[pos] = '\0';
                tui_overlay_refilter(ui, true);
            }
            return;
        case PI_KEY_CHAR:
            if (key->text_len == 1 && key->text[0] == ' ' && ov->kind == TUI_OVERLAY_SETTINGS && ov->filter_len == 0) {
                tui_overlay_confirm(ui);
                return;
            }
            if (ov->filter_len + key->text_len + 1 > ov->filter_cap) {
                size_t cap = ov->filter_cap == 0 ? 64 : ov->filter_cap * 2;
                while (cap < ov->filter_len + key->text_len + 1) cap *= 2;
                ov->filter = pi_realloc(ov->filter, cap);
                ov->filter_cap = cap;
            }
            memcpy(ov->filter + ov->filter_len, key->text, key->text_len);
            ov->filter_len += key->text_len;
            ov->filter[ov->filter_len] = '\0';
            tui_overlay_refilter(ui, true);
            return;
        default:
            return;
    }
}

static void tui_add_rule(tui_lines_t *out, int width, const tui_color_t *color) {
    pi_buf_t b; pi_buf_init(&b);
    tui_begin_style(&b, color, NULL, 0);
    for (int i = 0; i < width; ++i) pi_buf_append(&b, "─");
    tui_reset_style(&b);
    tui_lines_add_full(out, width, pi_buf_cstr(&b));
    pi_buf_free(&b);
}

static void tui_overlay_render_line(tui_ui_t *ui, tui_lines_t *out, int width, const tui_item_t *item,
                                    bool selected, size_t label_width) {
    tui_overlay_kind_t kind = ui->overlay.kind;
    pi_buf_t b; pi_buf_init(&b);
    if (selected) tui_begin_style(&b, &TC_ACCENT, NULL, 0);
    else tui_begin_style(&b, &TC_TEXT, NULL, 0);
    pi_buf_append(&b, selected ? "→ " : "  ");
    if (kind == TUI_OVERLAY_MODEL || kind == TUI_OVERLAY_SCOPED_MODELS) {
        if (kind == TUI_OVERLAY_SCOPED_MODELS && item->unavailable) pi_buf_append(&b, "  ");
        else pi_buf_append(&b, item->checked ? "✓ " : "  ");
        pi_buf_append(&b, item->label);
        if (item->secondary != NULL) {
            char *provider = pi_asprintf(" [%s]", item->secondary);
            if (selected) pi_buf_append(&b, provider);
            else { tui_reset_style(&b); tui_begin_style(&b, &TC_MUTED, NULL, 0); pi_buf_append(&b, provider); }
            free(provider);
        }
    } else if (kind == TUI_OVERLAY_THINKING) {
        pi_buf_append(&b, item->checked ? "✓ " : "  ");
        pi_buf_append(&b, item->label);
    } else if (kind == TUI_OVERLAY_SETTINGS) {
        pi_buf_append(&b, item->label);
        size_t lw = strlen(item->label);
        while (lw < label_width) { pi_buf_append_char(&b, ' '); lw++; }
        if (selected) pi_buf_append(&b, item->secondary != NULL ? item->secondary : "");
        else {
            tui_reset_style(&b);
            tui_begin_style(&b, &TC_MUTED, NULL, 0);
            pi_buf_append(&b, item->secondary != NULL ? item->secondary : "");
        }
    } else {
        pi_buf_append(&b, item->label);
        if (item->secondary != NULL && item->secondary[0] != '\0') {
            if (selected) pi_buf_appendf(&b, "  %s", item->secondary);
            else {
                tui_reset_style(&b);
                tui_begin_style(&b, &TC_MUTED, NULL, 0);
                pi_buf_appendf(&b, "  %s", item->secondary);
            }
        }
    }
    tui_reset_style(&b);
    tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
    pi_buf_free(&b);
}

static void tui_overlay_render(tui_ui_t *ui, tui_lines_t *out, int width) {
    tui_overlay_t *ov = &ui->overlay;
    ov->hit_first_line = 0;
    ov->hit_top_y = 0;
    ov->hit_start = 0;
    ov->hit_count = 0;
    if (ov->kind == TUI_OVERLAY_SESSIONS && ui->sessions_renaming) {
        tui_add_rule(out, width, &TC_BORDER);
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t b;
        pi_buf_init(&b);
        tui_append_styled(&b, "Rename Session", &TC_ACCENT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        if (ui->sessions_rename_path != NULL) {
            pi_buf_init(&b);
            char *line = tui_single_line(ui->sessions_rename_path, (size_t)(width > 4 ? width - 4 : 1));
            tui_append_styled(&b, line, &TC_MUTED, NULL, 0);
            free(line);
            tui_add_padded(out, pi_buf_cstr(&b), width, 2, NULL);
            pi_buf_free(&b);
        }
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_init(&b);
        tui_append_styled(&b, "> ", &TC_ACCENT, NULL, 0);
        if (ov->filter != NULL && ov->filter[0] != '\0') tui_append_styled(&b, ov->filter, &TC_TEXT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_init(&b);
        tui_append_styled(&b, "Enter save · Esc cancel", &TC_DIM, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 2, NULL);
        pi_buf_free(&b);
        tui_add_rule(out, width, &TC_BORDER);
        return;
    }
    if (ov->kind == TUI_OVERLAY_TREE_LABEL) {
        tui_add_rule(out, width, &TC_BORDER);
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t b;
        pi_buf_init(&b);
        tui_append_styled(&b, "Edit Label", &TC_ACCENT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        if (ui->tree_label_target != NULL && ui->tree_label_target[0] != '\0') {
            pi_buf_init(&b);
            tui_append_styled(&b, ui->tree_label_target, &TC_MUTED, NULL, 0);
            tui_add_padded(out, pi_buf_cstr(&b), width, 2, NULL);
            pi_buf_free(&b);
        }
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_init(&b);
        tui_append_styled(&b, "> ", &TC_ACCENT, NULL, 0);
        if (ov->filter != NULL && ov->filter[0] != '\0') tui_append_styled(&b, ov->filter, &TC_TEXT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_init(&b);
        tui_append_styled(&b, "Enter save · Esc cancel", &TC_DIM, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 2, NULL);
        pi_buf_free(&b);
        if (ov->note != NULL && ov->note[0] != '\0') {
            tui_add_blank_line(out, width, 0, NULL);
            pi_buf_init(&b);
            tui_append_styled(&b, ov->note, &TC_MUTED, NULL, 0);
            tui_add_padded(out, pi_buf_cstr(&b), width, 2, NULL);
            pi_buf_free(&b);
        }
        tui_add_rule(out, width, &TC_BORDER);
        return;
    }

    if (ov->kind == TUI_OVERLAY_SEARCH) {
        tui_add_rule(out, width, &TC_BORDER);
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t b;
        pi_buf_init(&b);
        tui_append_styled(&b, "Search transcript", &TC_ACCENT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_init(&b);
        tui_append_styled(&b, "> ", &TC_ACCENT, NULL, 0);
        if (ov->filter != NULL && ov->filter[0] != '\0') {
            tui_append_styled(&b, ov->filter, &TC_TEXT, NULL, 0);
        }
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_init(&b);
        if (ov->filter == NULL || ov->filter[0] == '\0') {
            tui_append_styled(&b, "  Type to search the transcript", &TC_MUTED, NULL, 0);
        } else if (ui->search_count == 0) {
            tui_append_styled(&b, "  No matches", &TC_MUTED, NULL, 0);
        } else {
            char *status = pi_asprintf("  %zu/%zu", ui->search_selected + 1, ui->search_count);
            tui_append_styled(&b, status, &TC_MUTED, NULL, 0);
            free(status);
            char *preview = tui_search_current_preview(ui);
            if (preview[0] != '\0') {
                char *line = tui_single_line(preview, (size_t)(width > 6 ? width - 6 : 1));
                tui_append_styled(&b, "  ", &TC_MUTED, NULL, 0);
                tui_append_styled(&b, line, &TC_TEXT, NULL, 0);
                free(line);
            }
            free(preview);
        }
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_init(&b);
        tui_append_styled(&b, "Enter next · Shift+Enter previous · Esc close", &TC_DIM, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 2, NULL);
        pi_buf_free(&b);
        tui_add_rule(out, width, &TC_BORDER);
        return;
    }
    if (ov->kind == TUI_OVERLAY_AUTH_INPUT) {
        tui_add_rule(out, width, &TC_BORDER);
        tui_add_blank_line(out, width, 0, NULL);
        char *title = pi_asprintf("Sign in to %s", pi_ca_provider_display_name(ui->auth_provider));
        pi_buf_t b;
        pi_buf_init(&b);
        tui_append_styled(&b, title, &TC_ACCENT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        free(title);
        char *subtitle = pi_asprintf("%s · API key", ui->auth_provider != NULL ? ui->auth_provider : "");
        pi_buf_init(&b);
        tui_append_styled(&b, subtitle, &TC_MUTED, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 2, NULL);
        pi_buf_free(&b);
        free(subtitle);
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_init(&b);
        tui_append_styled(&b, "> ", &TC_ACCENT, NULL, 0);
        char *masked = tui_mask_secret(ov->filter);
        if (masked[0] != '\0') tui_append_styled(&b, masked, &TC_TEXT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
        free(masked);
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_init(&b);
        tui_append_styled(&b, "Enter save · Esc cancel", &TC_DIM, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 2, NULL);
        pi_buf_free(&b);
        if (ov->note != NULL && ov->note[0] != '\0') {
            tui_add_blank_line(out, width, 0, NULL);
            pi_buf_init(&b);
            tui_append_styled(&b, ov->note, &TC_WARNING, NULL, 0);
            tui_add_padded(out, pi_buf_cstr(&b), width, 2, NULL);
            pi_buf_free(&b);
        }
        tui_add_rule(out, width, &TC_BORDER);
        return;
    }
    tui_add_rule(out, width, &TC_BORDER);
    if (ov->kind == TUI_OVERLAY_SCOPED_MODELS) {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t title;
        pi_buf_init(&title);
        tui_append_styled(&title, "Model Configuration", &TC_ACCENT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&title), width, 0, NULL);
        pi_buf_free(&title);
        pi_buf_t subtitle;
        pi_buf_init(&subtitle);
        tui_append_styled(&subtitle, "Enable or disable models for Ctrl+P cycling.", &TC_MUTED, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&subtitle), width, 0, NULL);
        pi_buf_free(&subtitle);
        tui_add_blank_line(out, width, 0, NULL);
    }
    if (ov->kind == TUI_OVERLAY_MODEL_THINKING) {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t title;
        pi_buf_init(&title);
        tui_append_styled(&title, "Default thinking level per model", &TC_ACCENT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&title), width, 0, NULL);
        pi_buf_free(&title);
        pi_buf_t subtitle;
        pi_buf_init(&subtitle);
        tui_append_styled(&subtitle, "Override the default thinking level for specific models.", &TC_MUTED, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&subtitle), width, 0, NULL);
        pi_buf_free(&subtitle);
        tui_add_blank_line(out, width, 0, NULL);
    }
    if (ov->kind == TUI_OVERLAY_SESSIONS) {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t title;
        pi_buf_init(&title);
        tui_append_styled(&title, ui->sessions_all ? "Resume Session (All)" : "Resume Session (Current Folder)",
                          &TC_ACCENT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&title), width, 0, NULL);
        pi_buf_free(&title);
        tui_add_blank_line(out, width, 0, NULL);
    } else if (ov->kind == TUI_OVERLAY_MISSING_CWD) {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t title;
        pi_buf_init(&title);
        tui_append_styled(&title, "Session working directory does not exist", &TC_WARNING, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&title), width, 0, NULL);
        pi_buf_free(&title);
        tui_add_blank_line(out, width, 0, NULL);
    } else if (ov->kind == TUI_OVERLAY_CONFIRM_DELETE) {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t title;
        pi_buf_init(&title);
        tui_append_styled(&title, "Delete Session?", &TC_WARNING, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&title), width, 0, NULL);
        pi_buf_free(&title);
        tui_add_blank_line(out, width, 0, NULL);
    } else if (ov->kind == TUI_OVERLAY_AUTH) {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t title;
        pi_buf_init(&title);
        tui_append_styled(&title, ui->auth_logout ? "Select provider to logout:"
                                                   : "Select provider to configure:",
                          &TC_ACCENT, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&title), width, 0, NULL);
        pi_buf_free(&title);
        tui_add_blank_line(out, width, 0, NULL);
    }
    if (ov->kind == TUI_OVERLAY_MODEL) {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t info; pi_buf_init(&info);
        tui_append_styled(&info, "Only showing models from configured providers. Use /login to add providers.", &TC_MUTED, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&info), width, 0, NULL);
        pi_buf_free(&info);
        tui_add_blank_line(out, width, 0, NULL);
    }
    pi_buf_t search; pi_buf_init(&search);
    tui_append_styled(&search, "> ", &TC_ACCENT, NULL, 0);
    if (ov->filter != NULL && ov->filter[0] != '\0') tui_append_styled(&search, ov->filter, &TC_TEXT, NULL, 0);
    tui_add_padded(out, pi_buf_cstr(&search), width, 0, NULL);
    pi_buf_free(&search);
    tui_add_blank_line(out, width, 0, NULL);
    int max_visible = ov->max_visible > 0 ? ov->max_visible : 10;
    size_t label_width = 0;
    if (ov->kind == TUI_OVERLAY_SETTINGS) {
        for (size_t i = 0; i < ov->count; ++i) {
            size_t lw = strlen(ov->items[i].label);
            if (lw > label_width) label_width = lw;
        }
        label_width += 2;
    }
    if (ov->filtered_count == 0) {
        pi_buf_t b; pi_buf_init(&b);
        const char *empty = "  No matching items";
        if (ov->kind == TUI_OVERLAY_SESSIONS && (ov->filter == NULL || ov->filter[0] == '\0')) {
            if (ui->sessions_named_only) empty = "  No named sessions. Press Ctrl+N to show all.";
            else if (ui->sessions_all) empty = "  No sessions found";
            else empty = "  No sessions in current folder. Press Tab to view all.";
        }
        tui_append_styled(&b, empty, &TC_MUTED, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
    } else {
        size_t start = ov->selected >= (size_t)max_visible ? ov->selected - (size_t)max_visible + 1 : 0;
        size_t end = start + (size_t)max_visible;
        if (end > ov->filtered_count) end = ov->filtered_count;
        if (end - start < (size_t)max_visible) start = end >= (size_t)max_visible ? end - (size_t)max_visible : 0;
        ov->hit_first_line = (int)out->count;
        ov->hit_start = start;
        ov->hit_count = end - start;
        for (size_t i = start; i < end; ++i) {
            const tui_item_t *item = &ov->items[ov->filtered[i]];
            tui_overlay_render_line(ui, out, width, item, i == ov->selected, label_width);
        }
        if (ov->filtered_count > (size_t)max_visible) {
            char *scroll = pi_asprintf("  (%zu/%zu)", ov->selected + 1, ov->filtered_count);
            pi_buf_t b; pi_buf_init(&b);
            tui_append_styled(&b, scroll, &TC_MUTED, NULL, 0);
            tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
            pi_buf_free(&b);
            free(scroll);
        }
    }
    const tui_item_t *sel = tui_overlay_selected(ui);
    const char *detail = sel != NULL ? sel->detail : NULL;
    if (ov->kind == TUI_OVERLAY_MODEL && sel != NULL) detail = sel->detail;
    if (detail != NULL && detail[0] != '\0') {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t b; pi_buf_init(&b);
        if (ov->kind == TUI_OVERLAY_SETTINGS) tui_append_styled(&b, "  ", &TC_MUTED, NULL, 0);
        else tui_append_styled(&b, "  ", &TC_MUTED, NULL, 0);
        char *detail_line = tui_single_line(detail, (size_t)(width > 4 ? width - 4 : 1));
        tui_append_styled(&b, detail_line, ov->kind == TUI_OVERLAY_MODEL ? &TC_TEXT : &TC_MUTED, NULL, 0);
        free(detail_line);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
    } else if (ov->kind == TUI_OVERLAY_MODEL) {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t b; pi_buf_init(&b);
        tui_append_styled(&b, "  No models available. Use /login to add providers.", &TC_MUTED, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
    }
    if (ov->note != NULL && ov->note[0] != '\0') {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t b; pi_buf_init(&b);
        tui_append_styled(&b, "  ", &TC_MUTED, NULL, 0);
        tui_append_styled(&b, ov->note, &TC_MUTED, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
    }
    const char *hint = "Enter to select · Escape/Ctrl+C to cancel";
    if (ov->kind == TUI_OVERLAY_MODEL) hint = "Enter to select · Ctrl+S to set as default · Escape/Ctrl+C to cancel";
    else if (ov->kind == TUI_OVERLAY_SCOPED_MODELS) hint = "Enter toggles · Ctrl+A enable all · Ctrl+X clear all · Ctrl+P provider · Alt+Up/Down reorder · Ctrl+S save · Escape/Ctrl+C to cancel";
    else if (ov->kind == TUI_OVERLAY_SETTINGS) hint = "Type to search · enter/space to change · escape/ctrl+c to cancel";
    else if (ov->kind == TUI_OVERLAY_SESSIONS) hint = "Enter resume · Tab scope · Ctrl+S sort · Ctrl+N named · Ctrl+P path";
    else if (ov->kind == TUI_OVERLAY_MISSING_CWD) hint = "Enter to choose · Escape/Ctrl+C to cancel";
    else if (ov->kind == TUI_OVERLAY_CONFIRM_DELETE) hint = "Enter confirm · Escape/Ctrl+C cancel";
    else if (ov->kind == TUI_OVERLAY_FORK) hint = "Enter to fork · Escape/Ctrl+C to cancel";
    else if (ov->kind == TUI_OVERLAY_TREE) hint = "Enter to switch branch · Escape/Ctrl+C to cancel";
    else if (ov->kind == TUI_OVERLAY_MODEL_THINKING) hint = "Enter cycles thinking level · type to search · Escape/Ctrl+C cancel";
    tui_add_blank_line(out, width, 0, NULL);
    pi_buf_t hb; pi_buf_init(&hb);
    tui_append_styled(&hb, hint, &TC_DIM, NULL, 0);
    tui_add_padded(out, pi_buf_cstr(&hb), width, 2, NULL);
    pi_buf_free(&hb);
    if (ov->kind == TUI_OVERLAY_SESSIONS) {
        tui_add_blank_line(out, width, 0, NULL);
        pi_buf_t hb2;
        pi_buf_init(&hb2);
        tui_append_styled(&hb2, "Ctrl+R rename · Ctrl+D delete · Esc cancel", &TC_DIM, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&hb2), width, 2, NULL);
        pi_buf_free(&hb2);
    }
    tui_add_rule(out, width, &TC_BORDER);
}

/* ------------------------------------------------------------------ */
/* Header, warnings, footer and editor                                 */
/* ------------------------------------------------------------------ */

static bool tui_supports_logo(void) {
    const char *term = getenv("TERM_PROGRAM");
    return term == NULL || strcmp(term, "Apple_Terminal") != 0;
}

static void tui_append_hint(pi_buf_t *b, const char *key, const char *description) {
    tui_append_styled(b, key, &TC_DIM, NULL, 0);
    pi_buf_append_char(b, ' ');
    tui_append_styled(b, description, &TC_MUTED, NULL, 0);
}

static void tui_append_logo_top(pi_buf_t *b) {
    tui_begin_style(b, &TC_CORAL, &TC_BLUE, 0);
    pi_buf_append(b, "▀");
    tui_reset_style(b);
    tui_append_styled(b, "▀█", &TC_CORAL, NULL, 0);
    pi_buf_append_char(b, ' ');
}

static void tui_append_logo_bottom(pi_buf_t *b) {
    tui_append_styled(b, "█▀", &TC_BLUE, NULL, 0);
    pi_buf_append_char(b, ' ');
    tui_append_styled(b, "█", &TC_YELLOW, NULL, 0);
}

static void tui_append_compact_hints(pi_buf_t *b) {
    tui_append_hint(b, "escape", "interrupt");
    tui_append_styled(b, " · ", &TC_MUTED, NULL, 0);
    tui_append_hint(b, "ctrl+c/ctrl+d", "clear/exit");
    tui_append_styled(b, " · ", &TC_MUTED, NULL, 0);
    tui_append_hint(b, "/", "commands");
    tui_append_styled(b, " · ", &TC_MUTED, NULL, 0);
    tui_append_hint(b, "!", "bash");
    tui_append_styled(b, " · ", &TC_MUTED, NULL, 0);
    tui_append_hint(b, "ctrl+o", "more");
}

static const char *TUI_EXPANDED_KEYS[] = {
    "escape", "ctrl+c", "ctrl+c twice", "ctrl+d", "ctrl+z", "ctrl+k", "shift+tab",
    "ctrl+p/shift+ctrl+p", "ctrl+l", "ctrl+o", "ctrl+t", "ctrl+g", "/", "!", "!!",
    "option+enter", "option+up", "ctrl+v", "drop files"
};
static const char *TUI_EXPANDED_DESC[] = {
    "to interrupt", "to clear", "to exit", "to exit (empty)", "to suspend", "to delete to end",
    "to cycle thinking level", "to cycle models", "to select model", "to expand tools",
    "to expand thinking", "for external editor", "for commands", "to run bash",
    "to run bash (no context)", "to queue follow-up", "to edit all queued messages",
    "to paste files on macOS, images, or text", "to attach"
};

static void tui_build_header(tui_ui_t *ui, tui_lines_t *out, int width) {
    if (ui->quiet_startup) return;
    tui_add_blank_line(out, width, 0, NULL);
    bool logo = tui_supports_logo();
    pi_buf_t b; pi_buf_init(&b);
    pi_buf_append_char(&b, ' ');
    if (logo) {
        tui_append_logo_top(&b);
        pi_buf_append_char(&b, ' ');
        tui_append_styled(&b, "v" PI_VERSION, &TC_DIM, NULL, 0);
    } else {
        tui_append_styled(&b, "P", &TC_CORAL, NULL, 0);
        tui_append_styled(&b, "i", &TC_YELLOW, NULL, 0);
        pi_buf_append_char(&b, ' ');
        tui_append_styled(&b, "v" PI_VERSION, &TC_DIM, NULL, 0);
    }
    tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
    pi_buf_free(&b);
    pi_buf_init(&b);
    pi_buf_append_char(&b, ' ');
    if (logo) {
        tui_append_logo_bottom(&b);
        pi_buf_append_char(&b, ' ');
    }
    if (!ui->expanded_header) tui_append_compact_hints(&b);
    else tui_append_hint(&b, TUI_EXPANDED_KEYS[0], TUI_EXPANDED_DESC[0]);
    tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
    pi_buf_free(&b);
    if (ui->expanded_header) {
        size_t count = sizeof(TUI_EXPANDED_KEYS) / sizeof(TUI_EXPANDED_KEYS[0]);
        for (size_t i = 1; i < count; ++i) {
            pi_buf_init(&b);
            pi_buf_append_char(&b, ' ');
            tui_append_hint(&b, TUI_EXPANDED_KEYS[i], TUI_EXPANDED_DESC[i]);
            tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
            pi_buf_free(&b);
        }
    } else {
        pi_buf_init(&b);
        pi_buf_append_char(&b, ' ');
        tui_append_styled(&b, "Press ctrl+o to show full startup help and loaded resources.", &TC_DIM, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
        pi_buf_free(&b);
    }
    tui_add_blank_line(out, width, 0, NULL);
    pi_buf_init(&b);
    pi_buf_append_char(&b, ' ');
    tui_append_styled(&b, "Pi can explain its own features and look up its docs. Ask it how to use or extend Pi.",
                      &TC_DIM, NULL, 0);
    tui_add_padded(out, pi_buf_cstr(&b), width, 0, NULL);
    pi_buf_free(&b);
    tui_add_blank_line(out, width, 0, NULL);
}

static void tui_add_wrapped_notice_line(tui_lines_t *out, const char *text, int width, int pad,
                                        const tui_color_t *color) {
    int avail = width - pad * 2; if (avail < 1) avail = 1;
    size_t count = 0;
    char **lines = tui_wrap_plain(text, avail, &count);
    for (size_t i = 0; i < count; ++i) {
        pi_buf_t b; pi_buf_init(&b);
        tui_append_styled(&b, lines[i], color, NULL, 0);
        tui_add_padded(out, pi_buf_cstr(&b), width, pad, NULL);
        pi_buf_free(&b);
    }
    tui_free_lines_array(lines, count);
}

static void tui_build_warnings(tui_ui_t *ui, tui_lines_t *out, int width) {
    if (ui->runtime->model != NULL) return;
    tui_add_blank_line(out, width, 0, NULL);
    tui_add_wrapped_notice_line(out,
        "Warning: No models available. Use /login to log into a provider via OAuth or API key. See:",
        width, 1, &TC_WARNING);
    const char *pkg = getenv("PI_PACKAGE_DIR");
    char *p1 = pkg != NULL && pkg[0] != '\0' ? pi_asprintf("%s/docs/providers.md", pkg) : pi_strdup("docs/providers.md");
    char *p2 = pkg != NULL && pkg[0] != '\0' ? pi_asprintf("%s/docs/models.md", pkg) : pi_strdup("docs/models.md");
    tui_add_wrapped_notice_line(out, p1, width, 1, &TC_MUTED);
    tui_add_wrapped_notice_line(out, p2, width, 1, &TC_MUTED);
    free(p1); free(p2);
}

static void tui_build_footer(tui_ui_t *ui, tui_lines_t *out, int width) {
    pi_ca_runtime_t *runtime = ui->runtime;
    char *pwd = tui_cwd_for_footer(runtime->cwd);
    char *branch = tui_git_branch(runtime->cwd);
    char *pwd_line = NULL;
    if (branch != NULL && branch[0] != '\0') {
        if (pi_ca_session_name(runtime->session)[0] != '\0')
            pwd_line = pi_asprintf("%s (%s) • %s", pwd, branch, pi_ca_session_name(runtime->session));
        else pwd_line = pi_asprintf("%s (%s)", pwd, branch);
    } else if (pi_ca_session_name(runtime->session)[0] != '\0') {
        pwd_line = pi_asprintf("%s • %s", pwd, pi_ca_session_name(runtime->session));
    } else {
        pwd_line = pi_strdup(pwd);
    }
    free(pwd); free(branch);
    pi_buf_t b; pi_buf_init(&b);
    tui_append_styled(&b, pwd_line, &TC_MUTED, NULL, TUI_ATTR_DIM);
    tui_lines_add_full(out, width, pi_buf_cstr(&b));
    pi_buf_free(&b);
    free(pwd_line);
    pi_buf_t left; pi_buf_init(&left);
    bool have = false;
    if (ui->stats.input > 0) { char *v = tui_format_tokens(ui->stats.input); pi_buf_appendf(&left, "↑%s", v); free(v); have = true; }
    if (ui->stats.output > 0) { char *v = tui_format_tokens(ui->stats.output); if (have) pi_buf_append_char(&left, ' '); pi_buf_appendf(&left, "↓%s", v); free(v); have = true; }
    if (ui->stats.cache_read > 0) { char *v = tui_format_tokens(ui->stats.cache_read); if (have) pi_buf_append_char(&left, ' '); pi_buf_appendf(&left, "R%s", v); free(v); have = true; }
    if (ui->stats.cache_write > 0) { char *v = tui_format_tokens(ui->stats.cache_write); if (have) pi_buf_append_char(&left, ' '); pi_buf_appendf(&left, "W%s", v); free(v); have = true; }
    if ((ui->stats.cache_read > 0 || ui->stats.cache_write > 0) && ui->stats.has_cache_hit) {
        if (have) pi_buf_append_char(&left, ' ');
        pi_buf_appendf(&left, "CH%.1f%%", ui->stats.cache_hit_rate);
        have = true;
    }
    if (ui->stats.cost > 0) { if (have) pi_buf_append_char(&left, ' '); pi_buf_appendf(&left, "$%.3f", ui->stats.cost); have = true; }
    char *win = tui_format_tokens(ui->stats.context_window);
    double pct = ui->stats.context_window > 0
        ? (double)ui->stats.context_tokens * 100.0 / (double)ui->stats.context_window : 0.0;
    if (have) pi_buf_append_char(&left, ' ');
    pi_buf_appendf(&left, "%.1f%%/%s%s", pct, win, runtime->auto_compaction ? " (auto)" : "");
    free(win);
    char *left_text = pi_buf_steal(&left);
    char *right_text = NULL;
    if (runtime->model != NULL) {
        bool reasoning = runtime->model->reasoning;
        const char *level = runtime->thinking_level != NULL ? runtime->thinking_level : "off";
        if (reasoning) {
            if (strcmp(level, "off") == 0) right_text = pi_asprintf("%s • thinking off", runtime->model->id);
            else right_text = pi_asprintf("%s • %s", runtime->model->id, level);
        } else {
            right_text = pi_strdup(runtime->model->id);
        }
        if (ui->stats.available_providers > 1) {
            char *with_provider = pi_asprintf("(%s) %s", runtime->model->provider, right_text);
            free(right_text);
            right_text = with_provider;
        }
    } else {
        right_text = pi_strdup("unknown");
    }
    if ((int)tui_ansi_width(left_text) > width) {
        char *trunc = pi_utf8_truncate(left_text, (size_t)width, "...");
        free(left_text); left_text = trunc;
    }
    size_t lw = tui_ansi_width(left_text);
    size_t rw = tui_ansi_width(right_text);
    char *line2 = NULL;
    if (lw + 2 + rw <= (size_t)width) {
        line2 = pi_asprintf("%s%*s%s", left_text, (int)((size_t)width - lw - rw), "", right_text);
    } else {
        size_t avail_right = width > (int)lw + 2 ? (size_t)width - lw - 2 : 0;
        if (avail_right > 0) {
            char *trunc = pi_utf8_truncate(right_text, avail_right, "");
            free(right_text); right_text = trunc;
            rw = tui_ansi_width(right_text);
            line2 = pi_asprintf("%s%*s%s", left_text, (int)((size_t)width - lw - rw), "", right_text);
        } else {
            line2 = pi_strdup(left_text);
        }
    }
    free(left_text); free(right_text);
    pi_buf_init(&b);
    tui_append_styled(&b, line2, &TC_MUTED, NULL, TUI_ATTR_DIM);
    tui_lines_add_full(out, width, pi_buf_cstr(&b));
    pi_buf_free(&b);
    free(line2);
}

static char *tui_slice_cols(const char *line, int start_col, int max_cols) {
    if (line == NULL) return pi_strdup("");
    pi_buf_t b; pi_buf_init(&b);
    size_t i = 0;
    size_t len = strlen(line);
    int col = 0;
    int used = 0;
    while (i < len) {
        unsigned char c = (unsigned char)line[i];
        size_t seq = 1;
        if ((c & 0xE0) == 0xC0) seq = 2;
        else if ((c & 0xF0) == 0xE0) seq = 3;
        else if ((c & 0xF8) == 0xF0) seq = 4;
        if (i + seq > len) seq = len - i;
        int cw = (int)pi_utf8_width(line + i, seq);
        int next = col + cw;
        if (next <= start_col) { col = next; i += seq; continue; }
        if (used + cw > max_cols) break;
        pi_buf_append_n(&b, line + i, seq);
        used += cw;
        col = next;
        i += seq;
    }
    return pi_buf_steal(&b);
}

static int tui_build_bottom(tui_ui_t *ui, tui_lines_t *bottom, int *cursor_x, bool *cursor_visible) {
    int width = ui->screen.width;
    int height = ui->screen.height;
    *cursor_x = 0;
    *cursor_visible = true;
    if (ui->overlay.kind != TUI_OVERLAY_NONE) {
        tui_overlay_render(ui, bottom, width);
        if (ui->overlay.kind == TUI_OVERLAY_AUTH_INPUT) {
            char *masked = tui_mask_secret(ui->overlay.filter);
            *cursor_x = 2 + (int)tui_ansi_width(masked);
            free(masked);
            return 5;
        }
        *cursor_x = 2 + (int)tui_ansi_width(ui->overlay.filter != NULL ? ui->overlay.filter : "");
        return 1;
    }
    int pad = ui->editor_padding_x;
    if (pad < 0) pad = 0;
    if (pad * 2 >= width) pad = 0;
    int max_visible = height * 3 / 10;
    if (max_visible < 5) max_visible = 5;
    size_t line_count = ui->editor.line_count;
    if (line_count == 0) line_count = 1;
    size_t current_row = ui->editor.row < line_count ? ui->editor.row : line_count - 1;
    size_t start = current_row >= (size_t)max_visible ? current_row - (size_t)max_visible + 1 : 0;
    size_t end = start + (size_t)max_visible;
    if (end > line_count) end = line_count;
    bool bash_mode = ui->editor.line_count > 0 && ui->editor.lines[0] != NULL && ui->editor.lines[0][0] == '!';
    const tui_color_t *border_color = bash_mode ? &TC_SUCCESS : &TC_BORDER;
    if (ui->busy) {
        char *frame = pi_loader_frame(ui->frame, "Working");
        size_t flen = strlen(frame);
        size_t spin_len = 1;
        if (flen > 0 && ((unsigned char)frame[0] & 0xE0) == 0xC0) spin_len = 2;
        else if (flen > 0 && ((unsigned char)frame[0] & 0xF0) == 0xE0) spin_len = 3;
        else if (flen > 0 && ((unsigned char)frame[0] & 0xF8) == 0xF0) spin_len = 4;
        char *spinner = pi_strndup(frame, spin_len);
        const char *label = frame + spin_len;
        while (*label == ' ') label++;
        int used = 3 + 1 + 1 + (int)strlen(label) + 1;
        int dashes = width > used ? width - used : 0;
        pi_buf_t b; pi_buf_init(&b);
        tui_begin_style(&b, border_color, NULL, 0); pi_buf_append(&b, "── "); tui_reset_style(&b);
        tui_append_styled(&b, spinner, &TC_ACCENT, NULL, 0);
        pi_buf_append_char(&b, ' ');
        tui_append_styled(&b, label, &TC_MUTED, NULL, 0);
        if (dashes > 0) {
            pi_buf_append_char(&b, ' ');
            tui_begin_style(&b, border_color, NULL, 0);
            for (int i = 0; i < dashes; ++i) pi_buf_append(&b, "─");
            tui_reset_style(&b);
        }
        tui_lines_add_full(bottom, width, pi_buf_cstr(&b));
        pi_buf_free(&b);
        free(spinner); free(frame);
    } else {
        tui_add_rule(bottom, width, border_color);
    }
    int cursor_rel_row = 0;
    for (size_t r = start; r < end; ++r) {
        const char *line = (r < ui->editor.line_count && ui->editor.lines[r] != NULL) ? ui->editor.lines[r] : "";
        size_t line_len = strlen(line);
        size_t cursor_byte = ui->editor.col <= line_len ? ui->editor.col : line_len;
        bool is_cursor_line = ui->editor.row == r;
        int cursor_vis = is_cursor_line ? (int)pi_utf8_width(line, cursor_byte) : 0;
        int avail = width - pad * 2; if (avail < 1) avail = 1;
        int offset = 0;
        if (is_cursor_line && cursor_vis >= avail) offset = cursor_vis - (avail - 1);
        char *slice = tui_slice_cols(line, offset, avail);
        tui_add_padded(bottom, slice, width, pad, NULL);
        free(slice);
        if (is_cursor_line) {
            cursor_rel_row = (int)bottom->count - 1;
            *cursor_x = pad + cursor_vis - offset;
            if (*cursor_x >= width) *cursor_x = width - 1;
        }
    }
    tui_add_rule(bottom, width, border_color);
    tui_ac_render(ui, bottom, width);
    tui_file_ac_render(ui, bottom, width);
    return cursor_rel_row;
}

static void tui_render_frame(tui_ui_t *ui) {
    int width = ui->screen.width;
    int height = ui->screen.height;
    if (width < 1) width = 1;
    if (height < 1) height = 1;
    pi_screen_clear(&ui->screen);
    tui_lines_t header, warnings, footer, bottom;
    tui_lines_init(&header); tui_lines_init(&warnings); tui_lines_init(&footer); tui_lines_init(&bottom);
    tui_build_header(ui, &header, width);
    tui_build_warnings(ui, &warnings, width);
    tui_build_footer(ui, &footer, width);
    int cursor_x = 0;
    bool cursor_visible = true;
    int rel_cursor = tui_build_bottom(ui, &bottom, &cursor_x, &cursor_visible);
    int footer_h = (int)footer.count;
    if (footer_h > height) footer_h = height;
    int bottom_limit = height - footer_h;
    if (bottom_limit < 0) bottom_limit = 0;
    int bottom_count = (int)bottom.count;
    if (bottom_count > bottom_limit) bottom_count = bottom_limit;
    int bottom_top = bottom_limit - bottom_count;
    if (bottom_top < 0) bottom_top = 0;
    if (ui->overlay.kind != TUI_OVERLAY_NONE) {
        ui->overlay.hit_top_y = bottom_top + ui->overlay.hit_first_line;
        int available = ui->overlay.hit_top_y < bottom_limit ? bottom_limit - ui->overlay.hit_top_y : 0;
        if (available < 0) available = 0;
        if (ui->overlay.hit_count > (size_t)available) ui->overlay.hit_count = (size_t)available;
    }
    size_t top_total = header.count + warnings.count;
    size_t top_drop = top_total > (size_t)bottom_top ? top_total - (size_t)bottom_top : 0;
    size_t top_used = top_total > top_drop ? top_total - top_drop : 0;
    if (top_used > (size_t)bottom_top) top_used = (size_t)bottom_top;
    for (size_t i = top_drop; i < top_total; ++i) {
        size_t idx = i - top_drop;
        if (idx >= (size_t)bottom_top) break;
        const char *line = i < header.count ? header.items[i] : warnings.items[i - header.count];
        pi_screen_set_line(&ui->screen, (int)idx, line);
    }
    int chat_top = (int)top_used;
    if (chat_top > bottom_top) chat_top = bottom_top;
    size_t chat_rows = bottom_top > chat_top ? (size_t)(bottom_top - chat_top) : 0;
    size_t total = ui->transcript.count;
    size_t scroll = ui->chat_scroll;
    if (scroll > total) scroll = total;
    size_t end = total > scroll ? total - scroll : 0;
    size_t start = end > chat_rows ? end - chat_rows : 0;
    const char *search_query = ui->overlay.kind == TUI_OVERLAY_SEARCH &&
        ui->overlay.filter != NULL && ui->overlay.filter[0] != '\0' ? ui->overlay.filter : NULL;
    size_t current_search_line = SIZE_MAX;
    if (search_query != NULL && ui->search_count > 0 && ui->search_selected < ui->search_count) {
        current_search_line = ui->search_lines[ui->search_selected];
    }
    for (size_t i = 0; i < chat_rows; ++i) {
        size_t idx = start + i;
        if (idx < end) {
            const char *source = ui->transcript.items[idx];
            char *highlighted = search_query != NULL
                ? tui_highlight_search_line(source, search_query, idx == current_search_line) : NULL;
            pi_screen_set_line(&ui->screen, chat_top + (int)i, highlighted != NULL ? highlighted : source);
            free(highlighted);
        }
    }
    for (int i = 0; i < bottom_count; ++i) {
        pi_screen_set_line(&ui->screen, bottom_top + i, bottom.items[i]);
    }
    int footer_top = height - footer_h;
    for (int i = 0; i < footer_h; ++i) {
        pi_screen_set_line(&ui->screen, footer_top + i, footer.items[i]);
    }
    if (rel_cursor >= 0 && rel_cursor < bottom_count) {
        int y = bottom_top + rel_cursor;
        if (y >= 0 && y < height) pi_screen_set_cursor(&ui->screen, cursor_x, y, cursor_visible);
        else pi_screen_set_cursor(&ui->screen, 0, 0, false);
    } else {
        pi_screen_set_cursor(&ui->screen, 0, 0, false);
    }
    pi_screen_flush(&ui->screen);
    tui_lines_free(&header); tui_lines_free(&warnings); tui_lines_free(&footer); tui_lines_free(&bottom);
}

/* ------------------------------------------------------------------ */
/* Prompt worker and input submission                                  */
/* ------------------------------------------------------------------ */

typedef struct tui_prompt_job {
    pi_ca_runtime_t *runtime;
    tui_ui_t *ui;
    pi_json *content;
} tui_prompt_job_t;

static void *tui_prompt_worker(void *arg) {
    tui_prompt_job_t *job = arg;
    pi_ca_runtime_t *runtime = job->runtime;
    tui_ui_t *ui = job->ui;
    size_t before = pi_ca_session_entry_count(runtime->session);
    pi_json *last = NULL;
    char *error = NULL;
    int rc = pi_ca_runtime_prompt(runtime, job->content, &last, &error);
    size_t after = pi_ca_session_entry_count(runtime->session);
    if ((rc != 0 || (error != NULL && error[0] != '\0')) && after == before) {
        tui_enqueue_synthetic(ui, "tui_prompt_error", error != NULL ? error : "Agent run failed");
    }
    pi_json_free(last);
    free(error);
    pi_json_free(job->content);
    free(job);
    tui_enqueue_synthetic(ui, "tui_prompt_done", NULL);
    pthread_mutex_lock(&runtime->state_mutex);
    runtime->rpc_worker_active = false;
    runtime->rpc_worker_done = true;
    pthread_cond_broadcast(&runtime->state_cond);
    pthread_mutex_unlock(&runtime->state_mutex);
    return NULL;
}

static void tui_wait_for_worker(tui_ui_t *ui) {
    pi_ca_runtime_t *runtime = ui->runtime;
    pthread_mutex_lock(&runtime->state_mutex);
    while (runtime->rpc_worker_active) pthread_cond_wait(&runtime->state_cond, &runtime->state_mutex);
    pthread_mutex_unlock(&runtime->state_mutex);
}

static void tui_start_prompt(tui_ui_t *ui, const char *text) {
    pi_ca_runtime_t *runtime = ui->runtime;
    if (text == NULL || text[0] == '\0') return;
    if (runtime->model == NULL) {
        tui_append_notice(ui, "No model selected. Use /login or /model to choose one.");
        return;
    }
    if (ui->busy) return;
    tui_prompt_job_t *job = pi_malloc(sizeof(*job));
    memset(job, 0, sizeof(*job));
    job->runtime = runtime;
    job->ui = ui;
    job->content = pi_json_new_cstr(text);
    ui->busy = true;
    ui->live_text[0] = '\0'; ui->live_text_len = 0;
    ui->live_thinking[0] = '\0'; ui->live_thinking_len = 0;
    free(ui->error_text); ui->error_text = NULL;
    runtime->abort_requested = false;
    pthread_mutex_lock(&runtime->state_mutex);
    runtime->rpc_worker_active = true;
    runtime->rpc_worker_done = false;
    runtime->rpc_worker_go = true;
    pthread_mutex_unlock(&runtime->state_mutex);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t thread;
    int rc = pthread_create(&thread, &attr, tui_prompt_worker, job);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        pthread_mutex_lock(&runtime->state_mutex);
        runtime->rpc_worker_active = false;
        runtime->rpc_worker_done = true;
        pthread_cond_broadcast(&runtime->state_cond);
        pthread_mutex_unlock(&runtime->state_mutex);
        ui->busy = false;
        pi_json_free(job->content);
        free(job);
        tui_append_notice(ui, "Could not start prompt worker.");
    }
}

static void tui_queue_busy_message(tui_ui_t *ui, const char *text, bool follow_up) {
    pi_ca_runtime_t *runtime = ui->runtime;
    if (runtime->agent == NULL) {
        tui_append_notice(ui, "Agent is not ready yet.");
        return;
    }
    bool expanded = false;
    char *expanded_text = pi_ca_expand_prompt_template(&runtime->resources, text, &expanded);
    const char *effective = expanded && expanded_text != NULL ? expanded_text : text;
    if (follow_up) pi_agent_follow_up(runtime->agent, effective);
    else pi_agent_steer(runtime->agent, effective);
    char *label = pi_asprintf("%s: %s", follow_up ? "Queued follow-up" : "Queued steering", effective);
    if (strlen(label) > 120) label[120] = '\0';
    tui_append_notice(ui, label);
    free(label);
    free(expanded_text);
}

static void tui_abort_prompt(tui_ui_t *ui) {
    pi_ca_runtime_t *runtime = ui->runtime;
    if (!ui->busy) return;
    runtime->abort_requested = true;
    if (runtime->agent != NULL) pi_agent_abort(runtime->agent);
    tui_append_notice(ui, "Interrupting current request...");
}

static void tui_run_bash_input(tui_ui_t *ui, const char *trimmed) {
    pi_ca_runtime_t *runtime = ui->runtime;
    bool exclude = trimmed[1] == '!';
    const char *command = trimmed + (exclude ? 2 : 1);
    while (*command == ' ') command++;
    if (*command == '\0') return;
    pi_json *args = pi_json_new_object();
    pi_json_object_set_cstr(args, "command", command);
    pi_ca_tool_context_t ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.cwd = runtime->cwd;
    pi_ca_tool_result_t tool_result;
    memset(&tool_result, 0, sizeof(tool_result));
    char *tool_error = NULL;
    pi_ca_tools_execute("bash", args, &ctx, &tool_result, &tool_error);
    pi_json *structured = tool_result.details != NULL ? pi_json_object_get(tool_result.details, "structuredContent") : NULL;
    const char *output = structured != NULL ? pi_json_value_string(structured, "output", "") : "";
    long long exit_code = structured != NULL ? pi_json_value_int(structured, "exit_code", -1) : -1;
    bool truncated = structured != NULL ? pi_json_value_bool(structured, "truncated", false) : false;
    pi_json *message = pi_json_new_object();
    pi_json_object_set_cstr(message, "role", "bashExecution");
    pi_json_object_set_cstr(message, "command", command);
    pi_json_object_set_cstr(message, "output", output);
    pi_json_object_set_int(message, "exitCode", exit_code);
    pi_json_object_set_bool(message, "cancelled", 0);
    pi_json_object_set_bool(message, "truncated", truncated);
    if (exclude) pi_json_object_set_bool(message, "excludeFromContext", 1);
    pi_json_object_set_int(message, "timestamp", (long long)pi_now_ms());
    pi_ca_session_append_message(runtime->session, message);
    pi_json_free(message);
    tui_sync_agent_messages(ui);
    tui_load_messages(ui);
    tui_refresh_stats(ui);
    tui_rebuild_transcript(ui);
    if (tool_error != NULL && tool_error[0] != '\0') tui_append_notice(ui, tool_error);
    pi_json_free(args);
    pi_ca_tool_result_free(&tool_result);
    free(tool_error);
}

/* ------------------------------------------------------------------ */
/* Slash command implementations                                       */
/* ------------------------------------------------------------------ */

static void tui_new_session(tui_ui_t *ui) {
    pi_ca_runtime_t *runtime = ui->runtime;
    pi_ca_session_options_t options;
    memset(&options, 0, sizeof(options));
    options.no_session = !runtime->persist_session;
    options.session_dir = runtime->session_dir;
    options.agent_dir = runtime->agent_dir;
    options.cwd = runtime->cwd;
    pi_ca_session_t *session = pi_ca_session_new(&options);
    if (session == NULL) { tui_append_notice(ui, "Could not create a new session."); return; }
    pi_ca_session_free(runtime->session);
    runtime->session = session;
    pi_ca_runtime_reload_agent(runtime);
    tui_sync_agent_messages(ui);
    tui_reset_live_state(ui);
    pi_strlist_free(&ui->notices); pi_strlist_init(&ui->notices);
    ui->editor.cancelled = false;
    tui_load_messages(ui);
    tui_refresh_stats(ui);
    tui_rebuild_transcript(ui);
    tui_append_notice(ui, "Started a new session.");
}

static void tui_reload_resources(tui_ui_t *ui) {
    pi_ca_runtime_t *runtime = ui->runtime;
    const pi_ca_cli_options_t *options = runtime->options;
    pi_ca_resources_free(&runtime->resources);
    pi_ca_resources_init(&runtime->resources);
    pi_ca_resources_load(&runtime->resources, runtime->cwd, runtime->agent_dir, &runtime->settings,
                         options->no_context_files, options->no_skills, options->no_prompt_templates,
                         options->no_extensions, &options->skills, &options->prompt_templates,
                         &options->extensions, &options->theme_paths);
    if (options->no_themes) {
        pi_strlist_free(&runtime->resources.themes);
        pi_strlist_init(&runtime->resources.themes);
    }
    tui_apply_runtime_settings(ui);
    if (runtime->model != NULL) pi_ca_runtime_reload_agent(runtime);
    tui_rebuild_commands(ui);
    ui->ac_dismissed = false;
    tui_ac_refresh(ui);
    tui_rebuild_transcript(ui);
    tui_append_notice(ui, "Reloaded keybindings, extensions, skills, prompts, themes, and context files.");
}

static bool tui_copy_to_clipboard(const char *text) {
    if (text == NULL) return false;
#if defined(__APPLE__)
    FILE *pipe = popen("pbcopy", "w");
#else
    FILE *pipe = popen("wl-copy 2>/dev/null || xclip -selection clipboard 2>/dev/null", "w");
#endif
    if (pipe == NULL) return false;
    fwrite(text, 1, strlen(text), pipe);
    int rc = pclose(pipe);
    return rc == 0;
}

static void tui_export_session(tui_ui_t *ui, const char *args) {
    pi_ca_runtime_t *runtime = ui->runtime;
    char *dest = NULL;
    if (args != NULL && args[0] != '\0') {
        char *expanded = pi_path_expand_home(args);
        dest = pi_path_absolute(expanded);
        free(expanded);
    } else {
        dest = pi_asprintf("pi-session-%s.html", pi_ca_session_id(runtime->session));
    }
    char *error = NULL;
    if (strlen(dest) > 6 && strcmp(dest + strlen(dest) - 6, ".jsonl") == 0) {
        pi_buf_t out; pi_buf_init(&out);
        const pi_json *header = pi_ca_session_header(runtime->session);
        if (header != NULL) {
            char *line = pi_json_dump(header, -1, NULL);
            if (line != NULL) { pi_buf_append(&out, line); pi_buf_append_char(&out, '\n'); free(line); }
        }
        pi_json *path = pi_ca_session_active_path(runtime->session);
        for (size_t i = 0; path != NULL && i < path->u.array.count; ++i) {
            char *line = pi_json_dump(path->u.array.items[i], -1, NULL);
            if (line != NULL) { pi_buf_append(&out, line); pi_buf_append_char(&out, '\n'); free(line); }
        }
        pi_json_free(path);
        if (pi_write_file(dest, pi_buf_cstr(&out), out.len) != 0) error = pi_strdup("Could not write session file");
        pi_buf_free(&out);
    } else if (pi_ca_session_export_html(runtime->session, dest, &error) != 0) {
        if (error == NULL) error = pi_strdup("Could not export session");
    }
    if (error != NULL) {
        char *message = pi_asprintf("Export failed: %s", error);
        tui_append_notice(ui, message);
        free(message); free(error);
    } else {
        char *message = pi_asprintf("Exported to: %s", dest);
        tui_append_notice(ui, message);
        free(message);
    }
    free(dest);
}

static void tui_show_session_info(tui_ui_t *ui) {
    pi_ca_runtime_t *runtime = ui->runtime;
    tui_refresh_stats(ui);
    pi_json *msgs = pi_ca_session_context_messages(runtime->session);
    size_t msg_count = msgs != NULL && msgs->type == PI_JSON_ARRAY ? msgs->u.array.count : 0;
    pi_json_free(msgs);
    char *win = tui_format_tokens(ui->stats.context_window);
    double pct = ui->stats.context_window > 0
        ? (double)ui->stats.context_tokens * 100.0 / (double)ui->stats.context_window : 0.0;
    const char *name = pi_ca_session_name(runtime->session);
    const char *path = pi_ca_session_path(runtime->session);
    char *text = pi_asprintf(
        "Session ID: %s\n"
        "File: %s\n"
        "Name: %s\n"
        "Directory: %s\n"
        "Messages: %zu (user %lld, assistant %lld, tool calls %lld, tool results %lld)\n"
        "Tokens: ↑%lld ↓%lld R%lld W%lld\n"
        "Cost: $%.3f\n"
        "Context: %.1f%%/%s%s\n"
        "Model: %s",
        pi_ca_session_id(runtime->session),
        path[0] != '\0' ? path : "(in-memory)",
        name[0] != '\0' ? name : "(none)",
        runtime->cwd,
        msg_count, ui->stats.user_messages, ui->stats.assistant_messages, ui->stats.tool_calls, ui->stats.tool_results,
        ui->stats.input, ui->stats.output, ui->stats.cache_read, ui->stats.cache_write,
        ui->stats.cost, pct, win, runtime->auto_compaction ? " (auto)" : "",
        runtime->model != NULL ? runtime->model->id : "no-model");
    free(win);
    tui_append_notice(ui, text);
    free(text);
}

static void tui_show_hotkeys(tui_ui_t *ui) {
    size_t count = sizeof(TUI_EXPANDED_KEYS) / sizeof(TUI_EXPANDED_KEYS[0]);
    pi_buf_t b; pi_buf_init(&b);
    pi_buf_append(&b, "Keyboard shortcuts:");
    for (size_t i = 0; i < count; ++i) {
        pi_buf_appendf(&b, "\n%s  %s", TUI_EXPANDED_KEYS[i], TUI_EXPANDED_DESC[i]);
    }
    pi_buf_append(&b, "\nctrl+j  new line\nctrl+w  delete word\nalt+p  cycle model backward");
    tui_append_notice(ui, pi_buf_cstr(&b));
    pi_buf_free(&b);
}

static void tui_show_mcp(tui_ui_t *ui) {
    pi_ca_runtime_t *runtime = ui->runtime;
    if (runtime->mcp_count == 0) { tui_append_notice(ui, "No MCP servers connected."); return; }
    pi_buf_t b; pi_buf_init(&b);
    pi_buf_append(&b, "MCP servers:");
    for (size_t i = 0; i < runtime->mcp_count; ++i) {
        pi_ca_mcp_connection_t *conn = &runtime->mcp[i];
        pi_buf_appendf(&b, "\n  %s (%s)", conn->name != NULL ? conn->name : "", conn->exposure != NULL ? conn->exposure : "codemode");
        if (conn->tools != NULL && conn->tools->type == PI_JSON_ARRAY) {
            for (size_t j = 0; j < conn->tools->u.array.count; ++j) {
                const char *tool = pi_json_value_string(conn->tools->u.array.items[j], "name", "");
                if (tool[0] != '\0') pi_buf_appendf(&b, "\n    - %s", tool);
            }
        }
    }
    tui_append_notice(ui, pi_buf_cstr(&b));
    pi_buf_free(&b);
}

static void tui_show_changelog(tui_ui_t *ui) {
    size_t len = 0;
    char *text = pi_read_file("CHANGES.md", &len);
    if (text == NULL || len == 0) {
        free(text);
        tui_append_notice(ui, "Changelog not found.");
        return;
    }
    size_t take = len > 4000 ? 4000 : len;
    char *cut = pi_strndup(text, take);
    char *message = pi_asprintf("Changelog (CHANGES.md):\n%s%s", cut, len > take ? "\n..." : "");
    tui_append_notice(ui, message);
    free(message); free(cut); free(text);
}

static void tui_show_help(tui_ui_t *ui) {
    pi_buf_t b; pi_buf_init(&b);
    pi_buf_append(&b, "Commands:");
    for (size_t i = 0; i < ui->command_count; ++i) {
        pi_buf_appendf(&b, "\n/%s  %s", ui->commands[i].name, ui->commands[i].description);
    }
    pi_buf_append(&b, "\n\nType / to search commands, ! to run bash, !! to run bash without context.");
    tui_append_notice(ui, pi_buf_cstr(&b));
    pi_buf_free(&b);
}

static void tui_set_model_from_pattern(tui_ui_t *ui, const char *args) {
    pi_ca_runtime_t *runtime = ui->runtime;
    char *pattern = pi_strdup(args != NULL ? args : "");
    char *thinking = NULL;
    char *colon = strrchr(pattern, ':');
    if (colon != NULL && tui_valid_thinking_level(colon + 1)) {
        thinking = pi_strdup(colon + 1);
        *colon = '\0';
    }
    char *error = NULL;
    pi_ai_model_t *model = pi_ca_catalog_find(&runtime->catalog, pattern, runtime->options->provider,
                                              runtime->api_key, NULL, &error);
    if (model == NULL) {
        char *message = pi_asprintf("Model error: %s", error != NULL ? error : "not found");
        tui_append_notice(ui, message);
        free(message);
    } else {
        tui_set_model_object(ui, model);
        if (thinking != NULL) { tui_set_thinking_level(ui, thinking); tui_refresh_stats(ui); }
    }
    free(error); free(thinking); free(pattern);
}

static void tui_submit_editor(tui_ui_t *ui, bool follow_up, bool *running);

static void tui_dispatch_command(tui_ui_t *ui, const char *text, bool *running) {
    pi_ca_runtime_t *runtime = ui->runtime;
    const char *p = text + 1;
    const char *space = strchr(p, ' ');
    size_t name_len = space != NULL ? (size_t)(space - p) : strlen(p);
    char *name = pi_strndup(p, name_len);
    char *args = space != NULL ? pi_str_trim_dup(space + 1) : pi_strdup("");
    if (ui->busy && strcmp(name, "quit") != 0 && strcmp(name, "exit") != 0 &&
        strcmp(name, "help") != 0 && strcmp(name, "hotkeys") != 0) {
        tui_append_notice(ui, "Agent is running. Press Esc to abort before running commands.");
        free(name); free(args);
        return;
    }
    if (strcmp(name, "quit") == 0 || strcmp(name, "exit") == 0) {
        *running = false;
    } else if (strcmp(name, "help") == 0) {
        tui_show_help(ui);
    } else if (strcmp(name, "hotkeys") == 0) {
        tui_show_hotkeys(ui);
    } else if (strcmp(name, "settings") == 0) {
        tui_open_settings(ui);
    } else if (strcmp(name, "model") == 0) {
        if (args[0] == '\0') tui_open_model_selector(ui);
        else tui_set_model_from_pattern(ui, args);
    } else if (strcmp(name, "thinking") == 0) {
        if (args[0] == '\0') tui_open_thinking_selector(ui);
        else if (!tui_valid_thinking_level(args)) tui_append_notice(ui, "Invalid thinking level.");
        else { tui_set_thinking_level(ui, args); tui_refresh_stats(ui); }
    } else if (strcmp(name, "tree") == 0) {
        tui_open_tree_selector(ui);
    } else if (strcmp(name, "fork") == 0) {
        tui_open_fork_selector(ui);
    } else if (strcmp(name, "clone") == 0) {
        const char *leaf = pi_ca_session_leaf(runtime->session);
        if (leaf == NULL || leaf[0] == '\0') tui_append_notice(ui, "Cannot clone session: no current entry selected");
        else tui_fork_at_entry(ui, leaf, "Cloned session.");
    } else if (strcmp(name, "new") == 0) {
        tui_new_session(ui);
    } else if (strcmp(name, "name") == 0) {
        if (args[0] == '\0') {
            const char *current = pi_ca_session_name(runtime->session);
            char *message = pi_asprintf("Session name: %s", current[0] != '\0' ? current : "(none)");
            tui_append_notice(ui, message);
            free(message);
        } else {
            pi_ca_session_append_session_info(runtime->session, args);
            char *message = pi_asprintf("Session name set: %s", args);
            tui_append_notice(ui, message);
            free(message);
        }
    } else if (strcmp(name, "session") == 0) {
        tui_show_session_info(ui);
    } else if (strcmp(name, "compact") == 0) {
        pi_json *result = NULL;
        char *error = NULL;
        if (pi_ca_runtime_compact(runtime, "manual", args[0] != '\0' ? args : NULL, &result, &error) != 0) {
            char *message = pi_asprintf("Compaction failed: %s", error != NULL ? error : "unknown error");
            tui_append_notice(ui, message);
            free(message);
        } else {
            pi_ca_runtime_reload_agent(runtime);
            tui_sync_agent_messages(ui);
            tui_reset_live_state(ui);
            tui_load_messages(ui);
            tui_refresh_stats(ui);
            tui_rebuild_transcript(ui);
            tui_append_notice(ui, "Conversation compacted.");
        }
        pi_json_free(result); free(error);
    } else if (strcmp(name, "export") == 0) {
        tui_export_session(ui, args);
    } else if (strcmp(name, "import") == 0) {
        if (args[0] == '\0') tui_append_notice(ui, "Usage: /import <path>");
        else {
            char *expanded = pi_path_expand_home(args);
            tui_switch_session_path(ui, expanded, "Imported session.", NULL);
            free(expanded);
        }
    } else if (strcmp(name, "copy") == 0) {
        char *last = pi_ca_runtime_last_text(runtime);
        if (last == NULL || last[0] == '\0') tui_append_notice(ui, "No assistant message to copy.");
        else if (tui_copy_to_clipboard(last)) tui_append_notice(ui, "Copied last assistant message to clipboard.");
        else tui_append_notice(ui, "Could not copy to clipboard.");
        free(last);
    } else if (strcmp(name, "resume") == 0) {
        tui_reset_session_picker_state(ui);
        tui_open_sessions_selector(ui);
    } else if (strcmp(name, "reload") == 0) {
        tui_reload_resources(ui);
    } else if (strcmp(name, "mcp") == 0) {
        tui_show_mcp(ui);
    } else if (strcmp(name, "changelog") == 0) {
        tui_show_changelog(ui);
    } else if (strcmp(name, "trust") == 0) {
        runtime->settings.project_trusted = true;
        tui_append_notice(ui, "Project trusted for this session.");
    } else if (strcmp(name, "login") == 0) {
        if (args[0] == '\0') {
            tui_open_auth_selector(ui, false);
        } else if (pi_ca_catalog_has_provider(&runtime->catalog, args)) {
            tui_open_auth_input(ui, args);
        } else {
            char *message = pi_asprintf("Unknown provider \"%s\".", args);
            tui_append_notice(ui, message);
            free(message);
        }
    } else if (strcmp(name, "logout") == 0) {
        if (args[0] == '\0') tui_open_auth_selector(ui, true);
        else tui_auth_logout_provider(ui, args);
    } else if (strcmp(name, "scoped-models") == 0) {
        tui_open_scoped_models_selector(ui);
    } else if (strcmp(name, "share") == 0 || strcmp(name, "bug") == 0) {
        tui_append_notice(ui, "This command is not available in this build.");
    } else {
        bool expanded = false;
        char *expanded_text = pi_ca_expand_prompt_template(&runtime->resources, text, &expanded);
        if (expanded && expanded_text != NULL) {
            tui_start_prompt(ui, expanded_text);
        } else {
            char *message = pi_asprintf("Unknown command: /%s", name);
            tui_append_notice(ui, message);
            free(message);
        }
        free(expanded_text);
    }
    free(name);
    free(args);
}

static void tui_submit_editor(tui_ui_t *ui, bool follow_up, bool *running) {
    char *text = pi_editor_get_text(&ui->editor);
    char *trimmed = pi_str_trim_dup(text != NULL ? text : "");
    free(text);
    ui->editor.submitted = false;
    if (trimmed[0] == '\0') { free(trimmed); return; }
    ui->file_ac_open = false;
    ui->file_ac_dismissed = false;
    tui_file_ac_clear(ui);
    pi_editor_push_history(&ui->editor);
    pi_editor_set_text(&ui->editor, "");
    ui->ac_open = false;
    ui->ac_dismissed = false;
    ui->ac_selected = 0;
    if (trimmed[0] == '!') {
        if (ui->busy) tui_append_notice(ui, "Agent is running. Press Esc to abort before running bash.");
        else tui_run_bash_input(ui, trimmed);
        free(trimmed);
        return;
    }
    if (trimmed[0] == '/') {
        tui_dispatch_command(ui, trimmed, running);
        free(trimmed);
        return;
    }
    if (ui->busy) {
        tui_queue_busy_message(ui, trimmed, follow_up);
    } else {
        bool expanded = false;
        char *expanded_text = pi_ca_expand_prompt_template(&ui->runtime->resources, trimmed, &expanded);
        const char *effective = expanded && expanded_text != NULL ? expanded_text : trimmed;
        tui_start_prompt(ui, effective);
        free(expanded_text);
    }
    free(trimmed);
}

/* ------------------------------------------------------------------ */
/* Streaming event processing                                          */
/* ------------------------------------------------------------------ */

static void tui_append_live(char **buffer, size_t *len, size_t *cap, const char *delta) {
    if (delta == NULL) return;
    size_t dlen = strlen(delta);
    if (*len + dlen + 1 > *cap) {
        size_t new_cap = *cap == 0 ? 256 : *cap;
        while (new_cap < *len + dlen + 1) new_cap *= 2;
        *buffer = pi_realloc(*buffer, new_cap);
        *cap = new_cap;
    }
    memcpy(*buffer + *len, delta, dlen);
    *len += dlen;
    (*buffer)[*len] = '\0';
}

static void tui_process_event(tui_ui_t *ui, const char *type, const pi_json *event) {
    if (strcmp(type, "tui_prompt_error") == 0) {
        const char *message = pi_json_value_string(event, "message", "Agent run failed");
        free(ui->error_text);
        ui->error_text = pi_strdup(message);
    } else if (strcmp(type, "tui_prompt_done") == 0) {
        ui->busy = false;
        ui->live_text[0] = '\0'; ui->live_text_len = 0;
        ui->live_thinking[0] = '\0'; ui->live_thinking_len = 0;
        free(ui->active_tool); ui->active_tool = NULL;
        pi_json_free(ui->messages);
        ui->messages = pi_ca_session_context_messages(ui->runtime->session);
        if (ui->messages == NULL) ui->messages = pi_json_new_array();
        if (ui->error_text != NULL) {
            size_t count = ui->messages->u.array.count;
            if (count > 0) {
                const pi_json *last = ui->messages->u.array.items[count - 1];
                if (strcmp(pi_json_value_string(last, "role", ""), "assistant") == 0 &&
                    strcmp(pi_json_value_string(last, "stopReason", ""), "error") != 0) {
                    free(ui->error_text); ui->error_text = NULL;
                }
            }
        }
        tui_refresh_stats(ui);
        tui_rebuild_transcript(ui);
        ui->first_prompt_done = true;
        return;
    }
    if (strcmp(type, "message_start") == 0) {
        const pi_json *message = pi_json_object_get(event, "message");
        const char *role = pi_json_value_string(message, "role", "");
        if (strcmp(role, "assistant") == 0) {
            ui->live_text[0] = '\0'; ui->live_text_len = 0;
            ui->live_thinking[0] = '\0'; ui->live_thinking_len = 0;
            free(ui->active_tool); ui->active_tool = NULL;
        }
        return;
    }
    if (strcmp(type, "message_update") == 0) {
        const pi_json *inner = pi_json_object_get(event, "assistantMessageEvent");
        const char *etype = pi_json_value_string(inner, "type", "");
        if (strcmp(etype, "text_delta") == 0) {
            tui_append_live(&ui->live_text, &ui->live_text_len, &ui->live_text_cap, pi_json_value_string(inner, "delta", ""));
            tui_rebuild_transcript(ui);
        } else if (strcmp(etype, "thinking_delta") == 0) {
            tui_append_live(&ui->live_thinking, &ui->live_thinking_len, &ui->live_thinking_cap, pi_json_value_string(inner, "delta", ""));
            tui_rebuild_transcript(ui);
        }
        return;
    }
    if (strcmp(type, "message_end") == 0) {
        const pi_json *message = pi_json_object_get(event, "message");
        const char *role = pi_json_value_string(message, "role", "");
        if (strcmp(role, "user") == 0 || strcmp(role, "assistant") == 0 || strcmp(role, "toolResult") == 0) {
            pi_json_array_push(ui->messages, pi_json_copy(message));
            if (strcmp(role, "assistant") == 0) {
                ui->live_text[0] = '\0'; ui->live_text_len = 0;
                ui->live_thinking[0] = '\0'; ui->live_thinking_len = 0;
            }
            tui_rebuild_transcript(ui);
        }
        return;
    }
    if (strcmp(type, "tool_execution_start") == 0) {
        const char *name = pi_json_value_string(event, "toolName", NULL);
        free(ui->active_tool);
        ui->active_tool = name != NULL ? pi_strdup(name) : NULL;
        return;
    }
    if (strcmp(type, "tool_execution_end") == 0) {
        free(ui->active_tool); ui->active_tool = NULL;
        return;
    }
    if (strcmp(type, "auto_retry_start") == 0) {
        tui_append_notice(ui, "Request failed; retrying...");
    }
}

static void tui_drain_events(tui_ui_t *ui) {
    pthread_mutex_lock(&ui->event_mutex);
    tui_event_node_t *node = ui->event_head;
    ui->event_head = NULL;
    ui->event_tail = NULL;
    pthread_mutex_unlock(&ui->event_mutex);
    while (node != NULL) {
        tui_event_node_t *next = node->next;
        tui_process_event(ui, node->type, node->event);
        free(node->type);
        pi_json_free(node->event);
        free(node);
        node = next;
    }
}

/* ------------------------------------------------------------------ */
/* Terminal helpers and key handling                                   */
/* ------------------------------------------------------------------ */

static void tui_reopen_terminal(tui_ui_t *ui) {
    pi_terminal_open(&ui->terminal, true);
    ui->screen.terminal = &ui->terminal;
    pi_terminal_update_size(&ui->terminal);
    if (ui->screen.width != ui->terminal.width || ui->screen.height != ui->terminal.height) {
        pi_screen_resize(&ui->screen, ui->terminal.width, ui->terminal.height);
    } else {
        ui->screen.force_redraw = true;
    }
}

static void tui_external_editor(tui_ui_t *ui) {
#if !defined(_WIN32)
    char path[] = "/tmp/pi-editor-XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0) { tui_append_notice(ui, "Could not create temporary editor file."); return; }
    char *text = pi_editor_get_text(&ui->editor);
    if (text != NULL) {
        size_t len = strlen(text);
        size_t written = 0;
        while (written < len) {
            ssize_t n = write(fd, text + written, len - written);
            if (n <= 0) break;
            written += (size_t)n;
        }
    }
    free(text);
    close(fd);
    const char *editor = getenv("VISUAL");
    if (editor == NULL || editor[0] == '\0') editor = getenv("EDITOR");
    if (editor == NULL || editor[0] == '\0') editor = "vi";
    char *command = pi_asprintf("%s '%s'", editor, path);
    pi_terminal_close(&ui->terminal);
    int rc = system(command);
    free(command);
    tui_reopen_terminal(ui);
    if (rc == 0) {
        char *edited = pi_read_file(path, NULL);
        if (edited != NULL) {
            pi_editor_set_text(&ui->editor, edited);
            free(edited);
            ui->ac_dismissed = false;
        }
    } else {
        tui_append_notice(ui, "External editor exited with an error.");
    }
    unlink(path);
#else
    (void)ui;
#endif
}

static void tui_suspend_process(tui_ui_t *ui) {
#if !defined(_WIN32)
    pi_terminal_close(&ui->terminal);
    signal(SIGTSTP, SIG_DFL);
    raise(SIGTSTP);
    tui_reopen_terminal(ui);
#else
    (void)ui;
#endif
}

static bool tui_ac_accept(tui_ui_t *ui) {
    tui_command_t *cmd = tui_ac_selected_command(ui);
    if (cmd == NULL) return false;
    bool has_args = cmd->arg_hint != NULL && cmd->arg_hint[0] != '\0';
    char *text = pi_asprintf("/%s%s", cmd->name, has_args ? " " : "");
    pi_editor_set_text(&ui->editor, text);
    free(text);
    ui->ac_open = false;
    ui->ac_dismissed = true;
    return true;
}

static bool tui_handle_mouse(tui_ui_t *ui, const pi_key_event_t *key) {
    if (key->type != PI_KEY_MOUSE) return false;
    if (key->mouse_wheel) {
        if (key->mouse_release || key->wheel_delta == 0) return true;
        if (ui->overlay.kind != TUI_OVERLAY_NONE) {
            int step = key->alt ? 5 : 1;
            tui_overlay_move(ui, key->wheel_delta > 0 ? -step : step);
        } else {
            size_t step = key->alt ? 15 : 3;
            if (key->wheel_delta > 0) {
                ui->chat_scroll += step;
                if (ui->chat_scroll > ui->transcript.count) ui->chat_scroll = ui->transcript.count;
            } else {
                ui->chat_scroll = ui->chat_scroll > step ? ui->chat_scroll - step : 0;
            }
        }
        return true;
    }
    if (key->mouse_motion) return true;
    if (ui->overlay.kind != TUI_OVERLAY_NONE) {
        if (key->mouse_button == 0) {
            int first = ui->overlay.hit_top_y;
            if (key->mouse_y >= first && (size_t)(key->mouse_y - first) < ui->overlay.hit_count) {
                size_t index = ui->overlay.hit_start + (size_t)(key->mouse_y - first);
                if (index < ui->overlay.filtered_count) {
                    ui->overlay.selected = index;
                    if (key->mouse_release) tui_overlay_confirm(ui);
                }
            }
        }
        return true;
    }
    return true;
}

static void tui_keybindings_clear(tui_ui_t *ui) {
    if (ui == NULL) return;
    for (size_t i = 0; i < TUI_ACTION_COUNT; ++i) {
        pi_strlist_free(&ui->keybindings[i].keys);
        pi_strlist_init(&ui->keybindings[i].keys);
        ui->keybindings[i].overridden = false;
    }
}

static void tui_keybindings_load(tui_ui_t *ui) {
    if (ui == NULL) return;
    tui_keybindings_clear(ui);
    if (ui->runtime == NULL || ui->runtime->agent_dir == NULL) return;
    char *path = pi_path_join(ui->runtime->agent_dir, "keybindings.json");
    char *error = NULL;
    pi_json *json = pi_read_json_file(path, &error);
    free(error);
    free(path);
    if (json == NULL || json->type != PI_JSON_OBJECT) {
        pi_json_free(json);
        return;
    }
    for (size_t i = 0; i < TUI_ACTION_COUNT; ++i) {
        pi_json *value = pi_json_object_get(json, TUI_ACTIONS[i].id);
        if (value == NULL) continue;
        tui_action_override_t *override = &ui->keybindings[i];
        override->overridden = true;
        if (value->type == PI_JSON_STRING) {
            if (value->u.string.ptr != NULL && value->u.string.ptr[0] != '\0') {
                pi_strlist_push(&override->keys, value->u.string.ptr);
            }
        } else if (value->type == PI_JSON_ARRAY) {
            for (size_t k = 0; k < value->u.array.count; ++k) {
                pi_json *item = value->u.array.items[k];
                if (item != NULL && item->type == PI_JSON_STRING &&
                    item->u.string.ptr != NULL && item->u.string.ptr[0] != '\0') {
                    pi_strlist_push(&override->keys, item->u.string.ptr);
                }
            }
        }
    }
    pi_json_free(json);
}

static bool tui_action_is_overlay_only(int action) {
    return (action >= TUI_ACTION_MODELS_SAVE && action <= TUI_ACTION_MODELS_REORDER_DOWN) ||
           action == TUI_ACTION_THINKING_SAVE ||
           (action >= TUI_ACTION_SESSION_TOGGLE_NAMED_FILTER &&
            action <= TUI_ACTION_SESSION_DELETE_NONINVASIVE) ||
           (action >= TUI_ACTION_TREE_FILTER_DEFAULT &&
            action <= TUI_ACTION_TREE_TOGGLE_LABEL_TIMESTAMP) ||
           (action >= TUI_ACTION_EDITOR_CURSOR_UP && action <= TUI_ACTION_INPUT_SUBMIT);
}

static int tui_action_for_key(tui_ui_t *ui, const pi_key_event_t *key) {
    for (size_t i = 0; i < TUI_ACTION_COUNT; ++i) {
        if (tui_action_is_overlay_only((int)i)) continue;
        tui_action_override_t *override = &ui->keybindings[i];
        if (override->overridden && tui_key_spec_list_matches(&override->keys, key)) return (int)i;
    }
    for (size_t i = 0; i < TUI_ACTION_COUNT; ++i) {
        if (tui_action_is_overlay_only((int)i)) continue;
        tui_action_override_t *override = &ui->keybindings[i];
        if (!override->overridden && tui_key_defaults_match(TUI_ACTIONS[i].defaults, key)) return (int)i;
    }
    return -1;
}

static bool tui_action_matches(tui_ui_t *ui, int action, const pi_key_event_t *key) {
    if (ui == NULL || key == NULL || action < 0 || action >= TUI_ACTION_COUNT) return false;
    tui_action_override_t *override = &ui->keybindings[action];
    if (override->overridden) return tui_key_spec_list_matches(&override->keys, key);
    return tui_key_defaults_match(TUI_ACTIONS[action].defaults, key);
}

static bool tui_execute_action(tui_ui_t *ui, int action, const pi_key_event_t *key, bool *running) {
    switch (action) {
        case TUI_ACTION_INTERRUPT: {
            if (ui->ac_open) {
                ui->ac_open = false;
                ui->ac_dismissed = true;
                return true;
            }
            if (ui->file_ac_open) {
                ui->file_ac_open = false;
                ui->file_ac_dismissed = true;
                return true;
            }
            if (ui->busy) {
                tui_abort_prompt(ui);
                return true;
            }
            char *text = pi_editor_get_text(&ui->editor);
            bool empty = text == NULL || text[0] == '\0';
            free(text);
            if (empty && key->type == PI_KEY_ESCAPE) {
                long long now = (long long)pi_now_ms();
                if (ui->escape_armed && now - ui->last_escape_ms <= 600) {
                    ui->escape_armed = false;
                    if (ui->double_escape_action != NULL && strcmp(ui->double_escape_action, "tree") == 0) tui_open_tree_selector(ui);
                    else if (ui->double_escape_action != NULL && strcmp(ui->double_escape_action, "fork") == 0) tui_open_fork_selector(ui);
                } else {
                    ui->escape_armed = true;
                    ui->last_escape_ms = now;
                }
            }
            return true;
        }
        case TUI_ACTION_CLEAR: {
            if (ui->busy) {
                tui_abort_prompt(ui);
                return true;
            }
            char *text = pi_editor_get_text(&ui->editor);
            bool empty = text == NULL || text[0] == '\0';
            free(text);
            if (!empty) {
                pi_editor_set_text(&ui->editor, "");
                ui->ctrl_c_armed = false;
                ui->ac_open = false;
                ui->ac_dismissed = false;
                ui->file_ac_open = false;
                ui->file_ac_dismissed = false;
                tui_file_ac_clear(ui);
                return true;
            }
            long long now = (long long)pi_now_ms();
            if (ui->ctrl_c_armed && now - ui->last_ctrl_c_ms <= 2000) {
                *running = false;
                return true;
            }
            ui->ctrl_c_armed = true;
            ui->last_ctrl_c_ms = now;
            tui_append_notice(ui, "Press ctrl+c again to exit.");
            return true;
        }
        case TUI_ACTION_EXIT: {
            char *text = pi_editor_get_text(&ui->editor);
            bool empty = text == NULL || text[0] == '\0';
            free(text);
            if (empty) {
                *running = false;
                return true;
            }
            return key->type != PI_KEY_CTRL_D;
        }
        case TUI_ACTION_SUSPEND:
            tui_suspend_process(ui);
            return true;
        case TUI_ACTION_EDITOR_EXTERNAL:
            if (!ui->busy) tui_external_editor(ui);
            return true;
        case TUI_ACTION_MODEL_SELECT:
            if (!ui->busy) {
                ui->ac_open = false;
                tui_open_model_selector(ui);
            }
            return true;
        case TUI_ACTION_MODEL_CYCLE_FORWARD:
            if (!ui->busy) tui_cycle_model(ui, 1);
            return true;
        case TUI_ACTION_MODEL_CYCLE_BACKWARD:
            if (!ui->busy) tui_cycle_model(ui, -1);
            return true;
        case TUI_ACTION_THINKING_CYCLE:
            if (!ui->busy) {
                tui_cycle_thinking(ui);
                tui_refresh_stats(ui);
            }
            return true;
        case TUI_ACTION_THINKING_TOGGLE:
            ui->hide_thinking = !ui->hide_thinking;
            tui_rebuild_transcript(ui);
            return true;
        case TUI_ACTION_TOOLS_EXPAND:
            ui->expanded_header = !ui->expanded_header;
            tui_append_notice(ui, ui->expanded_header ? "Tool output: expanded" : "Tool output: collapsed");
            return true;
        case TUI_ACTION_MESSAGE_FOLLOW_UP:
            tui_submit_editor(ui, true, running);
            return true;
        case TUI_ACTION_MESSAGE_DEQUEUE:
            if (ui->runtime->agent != NULL) {
                pi_json *queue = pi_agent_clear_queue(ui->runtime->agent);
                pi_buf_t restored;
                pi_buf_init(&restored);
                size_t restored_count = 0;
                const char *keys[2] = {"steering", "followUp"};
                for (int k = 0; k < 2; ++k) {
                    pi_json *list = pi_json_object_get(queue, keys[k]);
                    for (size_t i = 0; list != NULL && list->type == PI_JSON_ARRAY && i < list->u.array.count; ++i) {
                        const char *text = pi_json_value_string(list->u.array.items[i], "", "");
                        if (restored.len > 0) pi_buf_append_char(&restored, '\n');
                        pi_buf_append(&restored, text);
                        restored_count++;
                    }
                }
                pi_json_free(queue);
                if (restored.len > 0) {
                    char *existing = pi_editor_get_text(&ui->editor);
                    if (existing != NULL && existing[0] != '\0') {
                        char *joined = pi_asprintf("%s\n%s", existing, pi_buf_cstr(&restored));
                        pi_editor_set_text(&ui->editor, joined);
                        free(joined);
                    } else {
                        pi_editor_set_text(&ui->editor, pi_buf_cstr(&restored));
                    }
                    free(existing);
                    char *message = pi_asprintf("Restored %zu queued message%s to the editor.",
                                                 restored_count, restored_count == 1 ? "" : "s");
                    tui_append_notice(ui, message);
                    free(message);
                }
                pi_buf_free(&restored);
            }
            return true;
        case TUI_ACTION_MESSAGE_COPY: {
            char *last = pi_ca_runtime_last_text(ui->runtime);
            if (last == NULL || last[0] == '\0') tui_append_notice(ui, "No assistant message to copy.");
            else if (tui_copy_to_clipboard(last)) tui_append_notice(ui, "Copied last assistant message to clipboard.");
            else tui_append_notice(ui, "Could not copy to clipboard.");
            free(last);
            return true;
        }
        case TUI_ACTION_PAGE_UP:
        case TUI_ACTION_PAGE_DOWN: {
            if (ui->file_ac_open) {
                size_t step = (size_t)tui_ac_visible_limit(ui);
                if (action == TUI_ACTION_PAGE_UP) {
                    ui->file_ac_selected = ui->file_ac_selected > step ? ui->file_ac_selected - step : 0;
                } else {
                    ui->file_ac_selected += step;
                    if (ui->file_ac_selected >= ui->file_ac_count) ui->file_ac_selected = ui->file_ac_count - 1;
                }
                return true;
            }
            size_t page = ui->screen.height > 10 ? (size_t)ui->screen.height - 10 : 5;
            if (action == TUI_ACTION_PAGE_UP) {
                ui->chat_scroll += page;
                if (ui->chat_scroll > ui->transcript.count) ui->chat_scroll = ui->transcript.count;
            } else if (ui->chat_scroll > page) {
                ui->chat_scroll -= page;
            } else {
                ui->chat_scroll = 0;
            }
            return true;
        }
        case TUI_ACTION_SEARCH:
            tui_open_search(ui);
            return true;
        case TUI_ACTION_SESSION_NEW:
            if (ui->busy) {
                tui_append_notice(ui, "Agent is running. Press Esc to abort before running commands.");
                return true;
            }
            tui_new_session(ui);
            return true;
        case TUI_ACTION_SESSION_TREE:
            if (ui->busy) {
                tui_append_notice(ui, "Agent is running. Press Esc to abort before running commands.");
                return true;
            }
            tui_open_tree_selector(ui);
            return true;
        case TUI_ACTION_SESSION_FORK:
            if (ui->busy) {
                tui_append_notice(ui, "Agent is running. Press Esc to abort before running commands.");
                return true;
            }
            tui_open_fork_selector(ui);
            return true;
        case TUI_ACTION_SESSION_RESUME:
            if (ui->busy) {
                tui_append_notice(ui, "Agent is running. Press Esc to abort before running commands.");
                return true;
            }
            tui_reset_session_picker_state(ui);
            tui_open_sessions_selector(ui);
            return true;
        default:
            return false;
    }
}

static bool tui_editor_action_canonical(int action, pi_key_event_t *event) {
    memset(event, 0, sizeof(*event));
    switch (action) {
        case TUI_ACTION_EDITOR_CURSOR_UP: event->type = PI_KEY_UP; return true;
        case TUI_ACTION_EDITOR_CURSOR_DOWN: event->type = PI_KEY_DOWN; return true;
        case TUI_ACTION_EDITOR_CURSOR_LEFT: event->type = PI_KEY_LEFT; return true;
        case TUI_ACTION_EDITOR_CURSOR_RIGHT: event->type = PI_KEY_RIGHT; return true;
        case TUI_ACTION_EDITOR_CURSOR_WORD_LEFT: event->type = PI_KEY_LEFT; event->alt = true; return true;
        case TUI_ACTION_EDITOR_CURSOR_WORD_RIGHT: event->type = PI_KEY_RIGHT; event->alt = true; return true;
        case TUI_ACTION_EDITOR_CURSOR_LINE_START: event->type = PI_KEY_HOME; return true;
        case TUI_ACTION_EDITOR_CURSOR_LINE_END: event->type = PI_KEY_END; return true;
        case TUI_ACTION_EDITOR_DELETE_CHAR_BACKWARD: event->type = PI_KEY_BACKSPACE; return true;
        case TUI_ACTION_EDITOR_DELETE_CHAR_FORWARD: event->type = PI_KEY_DELETE; return true;
        case TUI_ACTION_EDITOR_DELETE_WORD_BACKWARD: event->type = PI_KEY_CTRL_W; event->ctrl = true; return true;
        case TUI_ACTION_EDITOR_DELETE_WORD_FORWARD: event->type = PI_KEY_DELETE; event->alt = true; return true;
        case TUI_ACTION_EDITOR_DELETE_TO_LINE_START: event->type = PI_KEY_CTRL_U; event->ctrl = true; return true;
        case TUI_ACTION_EDITOR_DELETE_TO_LINE_END: event->type = PI_KEY_CTRL_K; event->ctrl = true; return true;
        case TUI_ACTION_INPUT_NEW_LINE: event->type = PI_KEY_SHIFT_ENTER; return true;
        case TUI_ACTION_INPUT_SUBMIT: event->type = PI_KEY_ENTER; return true;
        default: return false;
    }
}

/* Returns 0 when the key is unhandled, 1 when mapped into `out`, and 2 when
 * the key is the suppressed default of an overridden editor action. */
static int tui_editor_map_key(tui_ui_t *ui, const pi_key_event_t *key, pi_key_event_t *out) {
    bool swallow = false;
    for (int action = TUI_ACTION_EDITOR_CURSOR_UP; action <= TUI_ACTION_INPUT_SUBMIT; ++action) {
        tui_action_override_t *override = &ui->keybindings[action];
        if (override->overridden) {
            if (tui_key_spec_list_matches(&override->keys, key)) {
                if (tui_editor_action_canonical(action, out)) return 1;
            }
            if (tui_key_defaults_match(TUI_ACTIONS[action].defaults, key)) swallow = true;
        } else if (tui_key_defaults_match(TUI_ACTIONS[action].defaults, key)) {
            if (tui_editor_action_canonical(action, out)) return 1;
        }
    }
    return swallow ? 2 : 0;
}

static void tui_handle_key(tui_ui_t *ui, const pi_key_event_t *key, bool *running) {
    if (key->type == PI_KEY_MOUSE) {
        tui_handle_mouse(ui, key);
        return;
    }
    if (ui->overlay.kind != TUI_OVERLAY_NONE) {
        if (key->super) return;
        tui_overlay_handle_key(ui, key, running);
        return;
    }
    int action = tui_action_for_key(ui, key);
    if (action != TUI_ACTION_INTERRUPT || key->type != PI_KEY_ESCAPE) ui->escape_armed = false;
    if (action != TUI_ACTION_CLEAR) ui->ctrl_c_armed = false;
    if (action >= 0 && tui_execute_action(ui, action, key, running)) return;
    if (key->super) return;
    if (ui->file_ac_open) {
        if (key->type == PI_KEY_UP) {
            if (ui->file_ac_count > 0) {
                ui->file_ac_selected = (ui->file_ac_selected + ui->file_ac_count - 1) % ui->file_ac_count;
            }
            return;
        }
        if (key->type == PI_KEY_DOWN) {
            if (ui->file_ac_count > 0) {
                ui->file_ac_selected = (ui->file_ac_selected + 1) % ui->file_ac_count;
            }
            return;
        }
        if (key->type == PI_KEY_TAB || key->type == PI_KEY_ENTER) {
            tui_file_ac_accept(ui);
            return;
        }
    }
    if (ui->ac_open) {
        if (key->type == PI_KEY_UP) {
            if (ui->ac_match_count > 0) ui->ac_selected = (ui->ac_selected + ui->ac_match_count - 1) % ui->ac_match_count;
            return;
        }
        if (key->type == PI_KEY_DOWN) {
            if (ui->ac_match_count > 0) ui->ac_selected = (ui->ac_selected + 1) % ui->ac_match_count;
            return;
        }
        if (key->type == PI_KEY_PAGE_UP || key->type == PI_KEY_PAGE_DOWN) return;
        if (key->type == PI_KEY_TAB) { tui_ac_accept(ui); return; }
        if (key->type == PI_KEY_ENTER) {
            tui_command_t *cmd = tui_ac_selected_command(ui);
            char *current = pi_editor_get_text(&ui->editor);
            char *exact = cmd != NULL ? pi_asprintf("/%s", cmd->name) : NULL;
            bool is_exact = cmd != NULL && current != NULL && strcmp(current, exact) == 0;
            free(exact); free(current);
            if (!is_exact) { tui_ac_accept(ui); return; }
            ui->ac_open = false;
            ui->ac_dismissed = true;
        }
    }
    pi_key_event_t mapped = *key;
    int editor_map = tui_editor_map_key(ui, key, &mapped);
    if (editor_map == 2) return;
    if (editor_map == 0) {
        if (mapped.type == PI_KEY_CTRL_D) mapped.type = PI_KEY_DELETE;
        if (mapped.type == PI_KEY_CHAR && mapped.text_len == 1 &&
            (mapped.text[0] == '\n' || mapped.text[0] == '\r')) {
            mapped.type = PI_KEY_CTRL_J;
            mapped.text_len = 0;
            mapped.text[0] = '\0';
        }
    }
    char *before = pi_editor_get_text(&ui->editor);
    bool was_open = ui->ac_open;
    pi_editor_handle_key(&ui->editor, &mapped);
    char *after = pi_editor_get_text(&ui->editor);
    if (before != NULL && after != NULL && strcmp(before, after) != 0) {
        ui->ac_dismissed = false;
        ui->ac_selected = 0;
        ui->file_ac_dismissed = false;
        ui->file_ac_selected = 0;
    }
    free(before);
    free(after);
    if (!ui->ac_dismissed || was_open) tui_ac_refresh(ui);
    tui_file_ac_refresh(ui);
    if (ui->editor.submitted) tui_submit_editor(ui, false, running);
}

/* ------------------------------------------------------------------ */
/* Initialization, cleanup, and main loop                              */
/* ------------------------------------------------------------------ */

static void tui_apply_runtime_settings(tui_ui_t *ui) {
    pi_ca_runtime_t *runtime = ui->runtime;
    const pi_ca_settings_t *settings = &runtime->settings;
    ui->output_pad = (int)pi_ca_settings_int(settings, "outputPad", 1);
    if (ui->output_pad < 0) ui->output_pad = 0;
    if (ui->output_pad > 4) ui->output_pad = 4;
    ui->editor_padding_x = (int)pi_ca_settings_int(settings, "editorPaddingX", 0);
    if (ui->editor_padding_x < 0) ui->editor_padding_x = 0;
    if (ui->editor_padding_x > 8) ui->editor_padding_x = 8;
    ui->autocomplete_max = (int)pi_ca_settings_int(settings, "autocompleteMaxVisible", 5);
    if (ui->autocomplete_max < 3) ui->autocomplete_max = 3;
    if (ui->autocomplete_max > 20) ui->autocomplete_max = 20;
    ui->hide_thinking = pi_ca_settings_bool(settings, "hideThinkingBlock", false);
    ui->skill_commands = pi_ca_settings_bool(settings, "enableSkillCommands", true);
    const char *quiet_mode = pi_ca_settings_string(settings, "quietStartup", "false");
    ui->quiet_startup = quiet_mode != NULL && strcmp(quiet_mode, "false") != 0;
    ui->show_hardware_cursor = pi_ca_settings_bool(settings, "showHardwareCursor", false);
    ui->show_images = pi_ca_settings_bool(settings, "terminal.showImages", true);
    ui->image_width = pi_ca_settings_int(settings, "terminal.imageWidthCells", 60);
    ui->auto_resize_images = pi_ca_settings_bool(settings, "images.autoResize", true);
    ui->block_images = pi_ca_settings_bool(settings, "images.blockImages", false);
    free(ui->double_escape_action);
    ui->double_escape_action = pi_strdup(pi_ca_settings_string(settings, "doubleEscapeAction", "tree"));
    const char *theme = runtime->options->use_theme != NULL && runtime->options->use_theme[0] != '\0'
        ? runtime->options->use_theme
        : pi_ca_settings_string(settings, "theme", "system");
    char *theme_name = tui_theme_setting_name(theme);
    tui_apply_theme_name(&runtime->resources, theme_name);
    free(theme_name);
    tui_keybindings_load(ui);
}

static void tui_init_state(tui_ui_t *ui, pi_ca_runtime_t *runtime) {
    memset(ui, 0, sizeof(*ui));
    ui->runtime = runtime;
    pthread_mutex_init(&ui->event_mutex, NULL);
    pi_editor_init(&ui->editor);
    tui_lines_init(&ui->transcript);
    pi_strlist_init(&ui->notices);
    pi_strlist_init(&ui->tree_folded);
    ui->messages = pi_json_new_array();
    ui->live_text_cap = 256;
    ui->live_text = pi_malloc(ui->live_text_cap);
    ui->live_text[0] = '\0';
    ui->live_thinking_cap = 256;
    ui->live_thinking = pi_malloc(ui->live_thinking_cap);
    ui->live_thinking[0] = '\0';
    tui_apply_runtime_settings(ui);
    ui->overlay.kind = TUI_OVERLAY_NONE;
}

static void tui_free_state(tui_ui_t *ui) {
    tui_event_queue_clear(ui);
    tui_overlay_clear(ui);
    tui_command_clear(ui);
    tui_file_ac_clear(ui);
    tui_search_clear(ui);
    free(ui->ac_matches);
    pi_strlist_free(&ui->notices);
    pi_strlist_free(&ui->tree_folded);
    pi_json_free(ui->messages);
    tui_lines_free(&ui->transcript);
    pi_editor_free(&ui->editor);
    free(ui->live_text);
    free(ui->live_thinking);
    free(ui->active_tool);
    free(ui->error_text);
    free(ui->status_text);
    free(ui->double_escape_action);
    free(ui->pending_session_path);
    free(ui->sessions_rename_path);
    free(ui->sessions_delete_path);
    free(ui->auth_provider);
    free(ui->tree_label_target);
    tui_keybindings_clear(ui);
    pthread_mutex_destroy(&ui->event_mutex);
}

static void tui_start_initial_prompt(tui_ui_t *ui) {
    pi_ca_runtime_t *runtime = ui->runtime;
    const pi_ca_cli_options_t *options = runtime->options;
    if (options->messages.count == 0 && options->file_args.count == 0) return;
    pi_buf_t combined; pi_buf_init(&combined);
    for (size_t i = 0; i < options->file_args.count; ++i) {
        char *expanded = pi_path_expand_home(options->file_args.items[i]);
        char *path = pi_path_is_absolute(expanded) ? pi_strdup(expanded) : pi_path_join(runtime->cwd, expanded);
        free(expanded);
        if (!pi_path_is_file(path)) {
            char *message = pi_asprintf("File not found: %s", path);
            tui_append_notice(ui, message);
            free(message); free(path);
            continue;
        }
        struct stat st;
        if (stat(path, &st) == 0 && st.st_size == 0) { free(path); continue; }
        const char *mime = pi_mime_type(path);
        if (pi_str_startswith(mime, "image/")) {
            pi_buf_appendf(&combined, "<file name=\"%s\"></file>\n", path);
        } else {
            char *content = pi_read_file(path, NULL);
            if (content != NULL) {
                if (pi_str_startswith(content, "\xEF\xBB\xBF")) memmove(content, content + 3, strlen(content + 3) + 1);
                pi_buf_appendf(&combined, "<file name=\"%s\">\n%s\n</file>\n", path, content);
                free(content);
            } else {
                char *message = pi_asprintf("Could not read file: %s", path);
                tui_append_notice(ui, message);
                free(message);
            }
        }
        free(path);
    }
    if (options->messages.count > 0) pi_buf_append(&combined, options->messages.items[0]);
    if (combined.len > 0) {
        bool expanded = false;
        char *expanded_text = pi_ca_expand_prompt_template(&runtime->resources, pi_buf_cstr(&combined), &expanded);
        const char *effective = expanded && expanded_text != NULL ? expanded_text : pi_buf_cstr(&combined);
        tui_start_prompt(ui, effective);
        free(expanded_text);
    }
    pi_buf_free(&combined);
}

int pi_ca_runtime_interactive(pi_ca_runtime_t *runtime) {
    tui_ui_t ui;
    tui_init_state(&ui, runtime);
    pi_terminal_open(&ui.terminal, true);
    int bg_r = 0, bg_g = 0, bg_b = 0;
    if (pi_terminal_query_background_color(&ui.terminal, &bg_r, &bg_g, &bg_b, 100)) {
        tui_set_terminal_background(bg_r, bg_g, bg_b);
        tui_apply_runtime_settings(&ui);
    }
    pi_screen_init(&ui.screen, &ui.terminal);
    runtime->ui_event_cb = tui_event_callback;
    runtime->ui_event_user = &ui;
    tui_rebuild_commands(&ui);
    tui_refresh_stats(&ui);
    tui_load_messages(&ui);
    if (runtime->options->resume_session && runtime->options->session_arg == NULL) {
        tui_open_sessions_selector(&ui);
    } else {
        tui_start_initial_prompt(&ui);
    }
    bool running = true;
    size_t frame = 0;
    while (running) {
        tui_drain_events(&ui);
        pi_terminal_update_size(&ui.terminal);
        if (ui.terminal.width != ui.screen.width || ui.terminal.height != ui.screen.height) {
            pi_screen_resize(&ui.screen, ui.terminal.width, ui.terminal.height);
            tui_rebuild_transcript(&ui);
        }
        ui.frame = frame++;
        tui_render_frame(&ui);
        pi_key_event_t keys[128];
        int timeout = ui.busy ? 50 : 100;
        int count = pi_terminal_read_keys(&ui.terminal, timeout, keys, 128);
        if (count < 0) break;
        for (int i = 0; i < count && running; ++i) {
            tui_handle_key(&ui, &keys[i], &running);
            if (i + 1 == count) tui_drain_events(&ui);
        }
    }
    runtime->ui_event_cb = NULL;
    runtime->ui_event_user = NULL;
    if (ui.busy) {
        runtime->abort_requested = true;
        if (runtime->agent != NULL) pi_agent_abort(runtime->agent);
        tui_wait_for_worker(&ui);
    }
    pi_screen_free(&ui.screen);
    pi_terminal_close(&ui.terminal);
    tui_free_state(&ui);
    return 0;
}
