#include "pith/fuzzy.h"

typedef struct {
    bool matches;
    double score;
} PiFuzzyMatchCompat;

extern PiFuzzyMatchCompat pi_fuzzy_match(const char *query, const char *text);
extern size_t pi_fuzzy_filter(const void *items, size_t item_count, const char *query,
                              const char *(*get_text)(const void *item), const void ***out_items);
extern double pi_fuzzy_score_positions(const char *text_lower, const int *positions,
                                       size_t num_positions);

FuzzyMatch pith_fuzzy_match(const char *query, const char *text) {
    PiFuzzyMatchCompat native = pi_fuzzy_match(query, text);
    FuzzyMatch result;
    result.matches = native.matches;
    result.score = native.score;
    return result;
}

size_t pith_fuzzy_filter(const void *items, size_t item_count, const char *query,
                         const char *(*get_text)(const void *item), const void ***out_items) {
    return pi_fuzzy_filter(items, item_count, query, get_text, out_items);
}

double pith_fuzzy_score_positions(const char *text_lower, const int *positions, size_t num_positions) {
    return pi_fuzzy_score_positions(text_lower, positions, num_positions);
}
