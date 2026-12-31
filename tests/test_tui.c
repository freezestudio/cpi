#include "tui/pi_tui.h"
#include "base/pi_util.h"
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
    n = pi_key_parse("\x1b[9;2u", sizeof("\x1b[9;2u") - 1, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_TAB && ev[0].shift, "shift tab kitty");
    n = pi_key_parse("\x1b[5;2~", sizeof("\x1b[5;2~") - 1, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_PAGE_UP && ev[0].shift, "modified page up");
    n = pi_key_parse("\x1b[97:65;2u", sizeof("\x1b[97:65;2u") - 1, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_CHAR && strcmp(ev[0].text, "A") == 0, "kitty shifted key");
    n = pi_key_parse("\x1b[97;1:2u", sizeof("\x1b[97;1:2u") - 1, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_CHAR && strcmp(ev[0].text, "a") == 0, "kitty repeat key");
    n = pi_key_parse("\x1b[97;1:3u", sizeof("\x1b[97;1:3u") - 1, ev, 8, &consumed);
    CHECK(n == 0 && consumed == sizeof("\x1b[97;1:3u") - 1, "kitty release ignored");
    n = pi_key_parse("\x1b[5;2:3~", sizeof("\x1b[5;2:3~") - 1, ev, 8, &consumed);
    CHECK(n == 0 && consumed == sizeof("\x1b[5;2:3~") - 1, "functional release ignored");
    n = pi_key_parse("\x1b[?7u", sizeof("\x1b[?7u") - 1, ev, 8, &consumed);
    CHECK(n == 0 && consumed == sizeof("\x1b[?7u") - 1, "kitty flag response ignored");
    n = pi_key_parse("\x1b[97;9u", sizeof("\x1b[97;9u") - 1, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_CHAR && ev[0].super, "kitty super modifier");
    n = pi_key_parse("\x1b[233u", sizeof("\x1b[233u") - 1, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_CHAR && ev[0].text_len == 2 &&
          (unsigned char)ev[0].text[0] == 0xc3 && (unsigned char)ev[0].text[1] == 0xa9,
          "kitty unicode key");
    n = pi_key_parse("\x1b[<64;10;5M", sizeof("\x1b[<64;10;5M") - 1, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_MOUSE && ev[0].mouse_wheel &&
          ev[0].wheel_delta == 1 && ev[0].mouse_x == 9 && ev[0].mouse_y == 4,
          "sgr wheel up");
    n = pi_key_parse("\x1b[<0;10;5m", sizeof("\x1b[<0;10;5m") - 1, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_MOUSE && ev[0].mouse_release, "sgr mouse release");
    n = pi_key_parse("\x1b[Z", 3, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_TAB && ev[0].shift, "shift tab");
    n = pi_key_parse("\n", 1, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_CTRL_J, "ctrl+j newline");
    n = pi_key_parse("\x1b\r", 2, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_ALT_ENTER, "alt+enter");
    n = pi_key_parse("\x10\x14\x13", 3, ev, 8, &consumed);
    CHECK(n == 3 && ev[0].type == PI_KEY_CTRL_P && ev[1].type == PI_KEY_CTRL_T && ev[2].type == PI_KEY_CTRL_S, "ctrl p/t/s");
    n = pi_key_parse("\x1b[1;3A", 6, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_UP && ev[0].alt, "alt+up csi modifier");
    n = pi_key_parse("\x1b[112;6u", 8, ev, 8, &consumed);
    CHECK(n == 1 && ev[0].type == PI_KEY_CTRL_P && ev[0].ctrl && ev[0].shift, "kitty ctrl+shift+p");
    int cr = 0, cg = 0, cb = 0;
    CHECK(pi_terminal_parse_color_response("\x1b]11;rgb:ffff/8080/0000\x07",
                                           sizeof("\x1b]11;rgb:ffff/8080/0000\x07") - 1,
                                           &cr, &cg, &cb) &&
          cr == 255 && cg == 128 && cb == 0, "osc 11 rgb response");
    CHECK(pi_terminal_parse_color_response("\x1b]11;#ff8000\x1b\\",
                                           sizeof("\x1b]11;#ff8000\x1b\\") - 1,
                                           &cr, &cg, &cb) &&
          cr == 255 && cg == 128 && cb == 0, "osc 11 hex response");
    CHECK(!pi_terminal_parse_color_response("\x1b]10;rgb:ffff/ffff/ffff\x07",
                                            sizeof("\x1b]10;rgb:ffff/ffff/ffff\x07") - 1,
                                            &cr, &cg, &cb), "osc 10 ignored");
    n = pi_key_parse("\x1b]11;rgb:0000/0000/0000\x1b\\",
                     sizeof("\x1b]11;rgb:0000/0000/0000\x1b\\") - 1, ev, 8, &consumed);
    CHECK(n == 0 && consumed == sizeof("\x1b]11;rgb:0000/0000/0000\x1b\\") - 1,
          "osc color response ignored");
    n = pi_key_parse("a\x1b]11;rgb:ffff/ffff/ffff\x07" "b",
                     sizeof("a\x1b]11;rgb:ffff/ffff/ffff\x07" "b") - 1, ev, 8, &consumed);
    CHECK(n == 2 && ev[0].type == PI_KEY_CHAR && ev[0].text[0] == 'a' &&
          ev[1].type == PI_KEY_CHAR && ev[1].text[0] == 'b', "osc response between keys");
    pi_input_t input;
    pi_input_init(&input);
    pi_input_set_text(&input, "abc");
    pi_key_event_t left = {.type = PI_KEY_LEFT};
    pi_input_handle_key(&input, &left);
    pi_key_event_t x = {.type = PI_KEY_CHAR, .text = "X", .text_len = 1};
    pi_input_handle_key(&input, &x);
    CHECK(strcmp(input.text, "abXc") == 0, "input insert");
    pi_input_free(&input);
    pi_editor_t editor;
    pi_editor_init(&editor);
    pi_editor_set_text(&editor, "line1\nline2");
    pi_key_event_t back = {.type = PI_KEY_BACKSPACE};
    pi_editor_handle_key(&editor, &back);
    char *text = pi_editor_get_text(&editor);
    CHECK(strcmp(text, "line1\nline") == 0, "editor edit");
    free(text);
    pi_editor_set_text(&editor, "hello");
    pi_key_event_t ctrl_j = {.type = PI_KEY_CTRL_J};
    pi_editor_handle_key(&editor, &ctrl_j);
    text = pi_editor_get_text(&editor);
    CHECK(strcmp(text, "hello\n") == 0, "editor ctrl+j newline");
    free(text);
    pi_editor_set_text(&editor, "hello");
    pi_key_event_t ctrl_o = {.type = PI_KEY_CTRL_O, .ctrl = true};
    pi_editor_handle_key(&editor, &ctrl_o);
    text = pi_editor_get_text(&editor);
    CHECK(strcmp(text, "hello") == 0, "editor ctrl+o does not insert newline");
    free(text);
    pi_editor_set_text(&editor, "a\xc3\xa9");
    pi_editor_handle_key(&editor, &left);
    pi_editor_handle_key(&editor, &x);
    text = pi_editor_get_text(&editor);
    CHECK(strcmp(text, "aX\xc3\xa9") == 0, "editor utf8 cursor");
    free(text);
    pi_editor_set_text(&editor, "one two");
    pi_key_event_t ctrl_w = {.type = PI_KEY_CTRL_W, .ctrl = true};
    pi_editor_handle_key(&editor, &ctrl_w);
    text = pi_editor_get_text(&editor);
    CHECK(strcmp(text, "one ") == 0, "editor delete word");
    free(text);
    pi_editor_set_text(&editor, "hello world");
    pi_editor_replace_range(&editor, 0, 6, 11, "there");
    text = pi_editor_get_text(&editor);
    CHECK(strcmp(text, "hello there") == 0, "editor replace range");
    CHECK(editor.col == 11, "editor replace range cursor");
    free(text);
    pi_editor_set_text(&editor, "file");
    pi_editor_replace_range(&editor, 0, 0, 4, "@packages/readme.md ");
    text = pi_editor_get_text(&editor);
    CHECK(strcmp(text, "@packages/readme.md ") == 0, "editor replace full line");
    free(text);
    pi_editor_free(&editor);
    pi_select_list_t list;
    pi_select_list_init(&list);
    pi_select_list_add(&list, "alpha", "first", "a");
    pi_select_list_add(&list, "beta", "second", "b");
    pi_select_list_apply_filter(&list);
    pi_select_list_handle_key(&list, &(pi_key_event_t){.type = PI_KEY_DOWN});
    CHECK(strcmp(pi_select_list_selected(&list)->value, "b") == 0, "select");
    free(pi_select_list_render(&list, NULL));
    pi_select_list_free(&list);
    pi_theme_t theme;
    pi_theme_default(&theme, true);
    char *md = pi_markdown_render("# Title\n\n**bold** and `code`\n\n```c\nint x; // hi\n```\n- item\n", 80, &theme);
    CHECK(md != NULL && strstr(md, "Title") != NULL && strstr(md, "item") != NULL, "markdown");
    free(md);
    char *rich = pi_markdown_render(
        "## Heading\n\n~~gone~~ [site](https://example.test)\n\n```python\ndef f(x):\n    return x\n```\n\n"
        "| a | b |\n|---|---|\n| 1 | 2 |\n\n> quoted\n\n---\n", 60, &theme);
    CHECK(rich != NULL && strstr(rich, "Heading") && strstr(rich, "example.test") &&
          strstr(rich, "```python") && strstr(rich, "┌─") && strstr(rich, "│ ") &&
          strstr(rich, "quoted") && strstr(rich, "────"), "rich markdown");
    free(rich);
    char *hl = pi_syntax_highlight("int main(void) { return 1; } // ok", "c", &theme);
    CHECK(hl != NULL && strstr(hl, "\x1b[") != NULL && strstr(hl, "main") && strstr(hl, "// ok"), "syntax highlight");
    free(hl);
    char *plain = pi_syntax_highlight("hello world", NULL, &theme);
    CHECK(plain != NULL && strstr(plain, "hello world"), "plain highlight");
    free(plain);
    char *loader = pi_loader_frame(0, "working");
    CHECK(strstr(loader, "working") != NULL, "loader");
    free(loader);
    char *trunc = pi_utf8_truncate("abcdefghij", 6, "...");
    CHECK(strcmp(trunc, "abc...") == 0, "utf8 truncate");
    free(trunc);
    printf("tui tests passed\n");
    return 0;
}
