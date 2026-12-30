#include "pi/tui/pi_tui.h"
#include "pi/base/pi_util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); return 1; } } while (0)

int main(void) {
    pi_key_event_t ev[8];
    size_t consumed = 0;
    size_t n = pi_key_parse("\x1b[A", 3, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_UP, "arrow up");
    n = pi_key_parse("a\x7f\r", 3, ev, 8, &consumed);
    CHECK(n == 3 && ev[0].type == PI_KEY_CHAR && ev[1].type == PI_KEY_BACKSPACE && ev[2].type == PI_KEY_ENTER, "chars");
    n = pi_key_parse("\x1b[13;2u", 7, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_SHIFT_ENTER, "shift enter kitty");
    pi_input_t input;
    pi_input_init(&input);
    pi_input_set_text(&input, "abc");
    pi_key_event_t left = {PI_KEY_LEFT, "", 0, false, false, false};
    pi_input_handle_key(&input, &left);
    pi_key_event_t x = {PI_KEY_CHAR, "X", 1, false, false, false};
    pi_input_handle_key(&input, &x);
    CHECK(strcmp(input.text, "abXc") == 0, "input insert");
    pi_input_free(&input);
    pi_editor_t editor;
    pi_editor_init(&editor);
    pi_editor_set_text(&editor, "line1\nline2");
    pi_key_event_t back = {PI_KEY_BACKSPACE, "", 0, false, false, false};
    pi_editor_handle_key(&editor, &back);
    char *text = pi_editor_get_text(&editor);
    CHECK(strcmp(text, "line1\nline") == 0, "editor edit");
    free(text);
    pi_editor_free(&editor);
    pi_select_list_t list;
    pi_select_list_init(&list);
    pi_select_list_add(&list, "alpha", "first", "a");
    pi_select_list_add(&list, "beta", "second", "b");
    pi_select_list_apply_filter(&list);
    pi_select_list_handle_key(&list, &(pi_key_event_t){PI_KEY_DOWN, "", 0, false, false, false});
    CHECK(strcmp(pi_select_list_selected(&list)->value, "b") == 0, "select");
    free(pi_select_list_render(&list, NULL));
    pi_select_list_free(&list);
    pi_theme_t theme;
    pi_theme_default(&theme, true);
    char *md = pi_markdown_render("# Title\n\n**bold** and `code`\n\n```c\nint x; // hi\n```\n- item\n", 80, &theme);
    CHECK(md != NULL && strstr(md, "Title") != NULL && strstr(md, "item") != NULL, "markdown");
    free(md);
    char *loader = pi_loader_frame(0, "working");
    CHECK(strstr(loader, "working") != NULL, "loader");
    free(loader);
    char *trunc = pi_utf8_truncate("abcdefghij", 6, "...");
    CHECK(strcmp(trunc, "abc...") == 0, "utf8 truncate");
    free(trunc);
    printf("tui tests passed\n");
    return 0;
}
