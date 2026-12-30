/**
 * @file pith/fuzzy.h
 * @brief Fuzzy matching utilities compatible with pi's fuzzy matcher.
 *
 * Matches if all query characters appear in order (not necessarily
 * consecutive). Lower score is better.
 *
 * Alignment strategy mirrors packages/tui/src/fuzzy.ts from
 * @earendil-works/pi:
 * - Greedy leftmost alignment.
 * - Anchor-based alignment from every occurrence of the query's leading run
 *   of at least two letters or digits.
 * - Swapped alpha-numeric queries (e.g. "55opus" -> "opus55") with a +5
 *   score penalty.
 */

#ifndef PITH_FUZZY_H
#define PITH_FUZZY_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Result of a fuzzy match. Lower score is better.
 */
typedef struct {
    bool matches;
    double score;
} FuzzyMatch;

/**
 * @brief Perform fuzzy matching of a query string against text.
 *
 * Characters of the query must appear in order within the text, but not
 * necessarily consecutively. Matching is ASCII case-insensitive.
 *
 * @param query Search query.
 * @param text  Text to search within.
 * @return Match flag and score (0 when there is no match).
 */
FuzzyMatch pith_fuzzy_match(const char *query, const char *text);

/**
 * @brief Filter and sort items by fuzzy match quality (best matches first).
 *
 * The query is trimmed and split on whitespace and `/`; every token must
 * match the item text. An empty/whitespace-only query returns all items in
 * their original order.
 *
 * @param items      Array of `const void *` element pointers.
 * @param item_count Number of pointers in @p items.
 * @param query      Search query.
 * @param get_text   Callback returning the searchable text for an element.
 * @param out_items  Receives a malloc'd array of matching element pointers.
 *                   The caller owns the array (but not the elements) and frees
 *                   it with free(). On failure or no matches it is set to NULL.
 * @return Number of matching items.
 */
size_t pith_fuzzy_filter(const void *items, size_t item_count,
                         const char *query,
                         const char *(*get_text)(const void *item),
                         const void ***out_items);

/**
 * @brief Score matched character positions in already-lowercased text.
 *
 * Exposed primarily for testing and reuse. Rewards consecutive matches and
 * word boundaries, penalizes gaps and later matches.
 */
double pith_fuzzy_score_positions(const char *text_lower,
                                  const int *positions,
                                  size_t num_positions);

#ifdef __cplusplus
}
#endif

#endif /* PITH_FUZZY_H */
