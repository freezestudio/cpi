#include "pi/tui/pi_fuzzy.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); failures++; } } while (0)
static int near(double a, double b) { return fabs(a - b) < 1e-9; }
static const char *item_text(const void *item) { return (const char *)item; }

int main(void) {
    FuzzyMatch m = pi_fuzzy_match("", "anything");
    CHECK(m.matches && near(m.score, 0.0), "empty query");
    CHECK(!pi_fuzzy_match("longquery", "short").matches, "too short");
    CHECK(pi_fuzzy_match("test", "test").matches && pi_fuzzy_match("test", "test").score < 0, "exact");
    CHECK(pi_fuzzy_match("abc", "aXbXc").matches && !pi_fuzzy_match("abc", "cba").matches, "order");
    CHECK(pi_fuzzy_match("ABC", "abc").matches && pi_fuzzy_match("abc", "ABC").matches, "case");
    CHECK(pi_fuzzy_match("foo", "foobar").score < pi_fuzzy_match("foo", "f_o_o_bar").score, "consecutive");
    CHECK(pi_fuzzy_match("fb", "foo-bar").score < pi_fuzzy_match("fb", "afbx").score, "boundary");
    CHECK(pi_fuzzy_match("codex52", "gpt-5.2-codex").matches, "swapped token");
    const char *items[] = {"claude-sonnet", "gpt-4o", "gemini-pro"};
    const void *ptrs[3] = {items[0], items[1], items[2]};
    const void **out = NULL;
    size_t count = pi_fuzzy_filter(ptrs, 3, "gem", item_text, &out);
    CHECK(count == 1 && strcmp((const char *)out[0], "gemini-pro") == 0, "filter");
    free(out);
    if (failures) return 1;
    printf("fuzzy tests passed\n");
    return 0;
}
