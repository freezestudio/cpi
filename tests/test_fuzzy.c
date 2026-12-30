/**
 * @file test_fuzzy.c
 * @brief Fuzzy matching tests ported from pi's packages/tui/test/fuzzy.test.ts.
 */

#include "pith/fuzzy.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

#define CHECK(cond, msg)                                                   \
    do {                                                                   \
        if (!(cond)) {                                                     \
            fprintf(stderr, "FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
            failures++;                                                    \
        }                                                                  \
    } while (0)

static int near(double a, double b) {
    return fabs(a - b) < 1e-9;
}

static const char *get_text(const void *item) {
    return (const char *)item;
}

static void test_match_basics(void) {
    FuzzyMatch m = pith_fuzzy_match("", "anything");
    CHECK(m.matches && near(m.score, 0.0), "empty query matches with score 0");

    m = pith_fuzzy_match("longquery", "short");
    CHECK(!m.matches, "query longer than text does not match");

    m = pith_fuzzy_match("test", "test");
    CHECK(m.matches && m.score < 0.0, "exact match has negative score");

    CHECK(pith_fuzzy_match("abc", "aXbXc").matches, "in-order match");
    CHECK(!pith_fuzzy_match("abc", "cba").matches, "out-of-order rejected");
    CHECK(pith_fuzzy_match("ABC", "abc").matches, "case-insensitive query");
    CHECK(pith_fuzzy_match("abc", "ABC").matches, "case-insensitive text");

    FuzzyMatch consecutive = pith_fuzzy_match("foo", "foobar");
    FuzzyMatch scattered = pith_fuzzy_match("foo", "f_o_o_bar");
    CHECK(consecutive.matches && scattered.matches &&
              consecutive.score < scattered.score,
          "consecutive matches beat scattered");

    FuzzyMatch boundary = pith_fuzzy_match("fb", "foo-bar");
    FuzzyMatch embedded = pith_fuzzy_match("fb", "afbx");
    CHECK(boundary.matches && embedded.matches &&
              boundary.score < embedded.score,
          "word boundary matches score better");
}

static void test_match_anchors_and_swaps(void) {
    FuzzyMatch opus = pith_fuzzy_match(
        "opus", "openrouter openrouter/anthropic/claude-opus-4.1");
    FuzzyMatch sonnet = pith_fuzzy_match(
        "opus", "openrouter openrouter/anthropic/claude-sonnet-4.5");
    FuzzyMatch gpt_oss = pith_fuzzy_match(
        "opus", "openrouter openrouter/openai/gpt-oss-120b");
    CHECK(opus.matches && sonnet.matches && gpt_oss.matches, "opus matches");
    CHECK(opus.score < sonnet.score, "contiguous opus beats sonnet");
    CHECK(opus.score < gpt_oss.score, "contiguous opus beats gpt-oss");

    FuzzyMatch embedded = pith_fuzzy_match("opus", "xxopus opus");
    FuzzyMatch boundary = pith_fuzzy_match("opus", "xxxxxx opus");
    CHECK(near(embedded.score, boundary.score),
          "best contiguous occurrence is not necessarily the first");

    CHECK(pith_fuzzy_match("codex52", "gpt-5.2-codex").matches,
          "swapped alpha-numeric token matches");

    const char *opus_text =
        "anthropic anthropic/claude-opus-5-5 anthropic claude-opus-5-5 "
        "Claude Opus 5.5";
    const char *sonnet_text =
        "anthropic anthropic/claude-sonnet-5-5 anthropic "
        "claude-sonnet-5-5 Claude Sonnet 5.5";
    const char *queries[] = {"opus55", "opus5"};
    for (size_t i = 0U; i < 2U; ++i) {
        CHECK(pith_fuzzy_match(queries[i], opus_text).score <
                  pith_fuzzy_match(queries[i], sonnet_text).score,
              "word followed by version ranks opus above sonnet");
    }

    FuzzyMatch swapped = pith_fuzzy_match("55opus", opus_text);
    double primary_like =
        pith_fuzzy_match("opus55", opus_text).score + 5.0;
    CHECK(near(swapped.score, primary_like),
          "55opus uses swapped query with +5 penalty");
    CHECK(swapped.score < pith_fuzzy_match("55opus", sonnet_text).score,
          "swapped query ranks opus above sonnet");
}

static void test_filter(void) {
    const char *items[] = {"apple", "banana", "cherry"};
    const void **out = NULL;

    size_t count = pith_fuzzy_filter(items, 3U, "", get_text, &out);
    CHECK(count == 3U && out != NULL && out[0] == items[0] &&
              out[1] == items[1] && out[2] == items[2],
          "empty query returns all items unchanged");
    free(out);

    out = NULL;
    count = pith_fuzzy_filter(items, 3U, "   ", get_text, &out);
    CHECK(count == 3U && out != NULL, "whitespace query returns all items");
    free(out);

    out = NULL;
    count = pith_fuzzy_filter(items, 3U, "an", get_text, &out);
    CHECK(count == 1U && out != NULL && out[0] == items[1],
          "filter removes non-matching items");
    free(out);

    const char *app_items[] = {"a_p_p", "app", "application"};
    out = NULL;
    count = pith_fuzzy_filter(app_items, 3U, "app", get_text, &out);
    CHECK(count == 3U && out != NULL && out[0] == app_items[1],
          "exact consecutive match sorted first");
    free(out);

    const char *cl_items[] = {"clone", "cl"};
    out = NULL;
    count = pith_fuzzy_filter(cl_items, 2U, "cl", get_text, &out);
    CHECK(count == 2U && out != NULL && out[0] == cl_items[1] &&
              out[1] == cl_items[0],
          "exact match prioritized over longer prefix");
    free(out);

    const char *radius_items[] = {
        "radius radius/gpt-5.4 radius gpt-5.4 GPT 5.4",
        "radius radius/agentic radius agentic Agentic",
        "radius radius/gpt-6-sol radius gpt-6-sol GPT 6 Sol",
        "radius radius/gpt-6-astra radius gpt-6-astra GPT 6 Astra",
    };
    out = NULL;
    count = pith_fuzzy_filter(radius_items, 4U, "astra", get_text, &out);
    CHECK(count == 4U && out != NULL && out[0] == radius_items[3],
          "astra ranks matching model above shared provider prefix");
    free(out);

    const char *model_items[] = {"gpt-5.5 openai-codex"};
    out = NULL;
    count = pith_fuzzy_filter(model_items, 1U, "openai-codex/gpt-5.5",
                              get_text, &out);
    CHECK(count == 1U && out != NULL && out[0] == model_items[0],
          "slash-separated query matches reordered text");
    free(out);

    const char *qwen_items[] = {
        "qwen3.8-27b-draft",
        "qwen3.8-27b",
        "llama-3b",
    };
    out = NULL;
    count = pith_fuzzy_filter(qwen_items, 3U, "qwen", get_text, &out);
    CHECK(count == 2U && out != NULL && out[0] == qwen_items[0] &&
              out[1] == qwen_items[1],
          "equal scores keep input order");
    free(out);

    out = NULL;
    count = pith_fuzzy_filter(items, 3U, "zzzz", get_text, &out);
    CHECK(count == 0U && out == NULL, "no matches returns zero and NULL");
}

typedef struct {
    const char *name;
    int id;
} custom_item_t;

static const char *get_custom_name(const void *item) {
    return ((const custom_item_t *)item)->name;
}

static void test_filter_custom_items(void) {
    custom_item_t foo = {"foo", 1};
    custom_item_t bar = {"bar", 2};
    custom_item_t foobar = {"foobar", 3};
    const void *items[] = {&foo, &bar, &foobar};
    const void **out = NULL;
    size_t count =
        pith_fuzzy_filter(items, 3U, "foo", get_custom_name, &out);
    CHECK(count == 2U && out != NULL, "custom item filter count");
    if (count == 2U && out != NULL) {
        int saw_foo = out[0] == &foo || out[1] == &foo;
        int saw_foobar = out[0] == &foobar || out[1] == &foobar;
        CHECK(saw_foo && saw_foobar, "custom item pointers preserved");
    }
    free(out);
}

int main(void) {
    test_match_basics();
    test_match_anchors_and_swaps();
    test_filter();
    test_filter_custom_items();

    if (failures == 0) {
        printf("All fuzzy tests passed!\n");
        return 0;
    }
    fprintf(stderr, "%d fuzzy test(s) failed!\n", failures);
    return 1;
}
