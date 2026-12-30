/**
 * @file pith/fuzzy.h
 * @brief Fuzzy matching utilities for terminal UI search.
 * Matches if all query characters appear in order (not necessarily consecutive).
 * Lower score = better match.
 *
 * Alignment strategy inspired by @earendil-works/pi fuzzy matching:
 * - Anchor-based: align from every occurrence of the query's leading
 *   run of letters or digits (the "anchor").
 * - Try swapped queries (e.g., "55opus" -> "opus55").
 * - Score contiguous occurrences and keep the best alignment.
 */

#ifndef PITH_FUZZY_H
#define PITH_FUZZY_H

#include <stdbool.h>

/**
 * Result of a fuzzy match.
 * Lower score is better. matches == true means a match was found.
 */
typedef struct {
    bool matches;
    double score;
} FuzzyMatch;

/**
 * Perform fuzzy matching of a query string against text.
 * Characters of the query must appear in order within the text,
 * but not necessarily consecutively.
 *
 * The matching follows the pi repository's strategy:
 * 1. Greedy leftmost alignment (each query char at first occurrence after previous)
 * 2. Anchor-based: align from every occurrence of the query's leading
 *    run of 2+ letters or digits (the "anchor"), keeping the best score
 * 3. Try swapped query (letters/digits reversed), keep if better score
 *
 * @param query The search query string
 * @param text The text to search within (lowercased internally)
 * @return FuzzyMatch result with matches flag and score
 */
FuzzyMatch pith_fuzzy_match(const char *query, const char *text);

/**
 * Filter and sort items by fuzzy match quality (best matches first).
 * Supports whitespace- and slash-separated tokens: all tokens must match.
 *
 * @param items Array of items to filter
 * @param item_count Number of items in the array
 * @param query The search query string
 * @param get_text Callback that returns the searchable text for each item
 * @param out_count Output: number of matching items returned
 * @return Array of matching items (caller does not own, points to internal data)
 */
size_t pith_fuzzy_filter(const void *items, size_t item_count,
                         const char *query,
                         const char *(*get_text)(const void *item),
                         const void ***out_items);

/**
 * Score positions of matched characters in the text.
 * Used internally by the fuzzy matching algorithm.
 *
 * @param text_lower Lowercased text to score against
 * @param positions Array of position indices where matches occurred
 * @param num_positions Number of positions in the array
 * @return Lower score = better match
 */
double pith_fuzzy_score_positions(const char *text_lower, const int *positions, size_t num_positions);

#endif // PITH_FUZZY_H