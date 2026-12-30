/**
 * @file src/lib/pith_fuzzy.c
 * @brief Fuzzy matching utilities implementation.
 *
 * Inspired by @earendil-works/pi packages/tui/src/fuzzy.ts fuzzy matching:
 * - Anchor-based alignment from every occurrence of the query's leading
 *   run of letters or digits.
 * - Try swapped queries (e.g., "55opus" -> "opus55").
 * - Score contiguous occurrences and keep the best alignment.
 * - Reward consecutive matches and word boundary matches.
 * - Slight penalty for later matches.
 */

#define _GNU_SOURCE

#include "pith/pith_util.h"
#include "pith/fuzzy.h"

#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdbool.h>
#include <stdio.h>

/* ============================================================================
 * Internal helpers
 * ============================================================================ */

/**
 * Convert a string to lowercase in-place (or on a copy).
 * The caller is responsible for freeing the returned copy if different from
 * the input, or if the input was already heap-allocated, the caller may pass
 * it directly (it will be treated as read-only).
 *
 * @param s String to lowercase (must not be NULL)
 * @return Heap-allocated lowercased string, or NULL on failure
 */
static char *lowercase_dup(const char *s) {
    if (s == NULL) return NULL;
    size_t len = 0;
    while (s[len] != '\0') len++;
    char *result = (char *)malloc(len + 1);
    if (result == NULL) return NULL;
    for (size_t i = 0; i < len; i++) {
        result[i] = (char)tolower((unsigned char)s[i]);
    }
    result[len] = '\0';
    return result;
}

/**
 * Score positions of matched characters in the lowercased text.
 * Rewards consecutive matches and word boundary matches.
 * Penalties for gaps and later matches.
 *
 * Inspired by scorePositions in pi's fuzzy.ts.
 *
 * @param text_lower Lowercased text
 * @param positions Array of position indices where matches occurred
 * @param num_positions Number of positions
 * @return Double score (lower is better)
 */
static double score_positions(const char *text_lower, const int *positions, size_t num_positions) {
    if (num_positions == 0) return 0.0;

    double score = 0.0;
    int last_match_index = -1;
    int consecutive_matches = 0;

    for (size_t i = 0; i < num_positions; i++) {
        int pos = positions[i];

        // Reward consecutive matches
        if (last_match_index == pos - 1) {
            consecutive_matches++;
            score -= consecutive_matches * 5.0;
        } else {
            consecutive_matches = 0;
            // Penalize gaps between matches
            if (last_match_index >= 0) {
                int gap = pos - last_match_index - 1;
                score += gap * 2.0;
            }
        }

        // Reward word boundary matches
        // Word boundary: position 0 or preceded by whitespace/hyphen/period/colon/slash
        if (pos == 0) {
            score -= 10.0;
        } else {
            char prev = text_lower[pos - 1];
            if (prev == ' ' || prev == '-' || prev == '.' || prev == ':' || prev == '/') {
                score -= 10.0;
            }
        }

        // Slight penalty for later matches
        score += pos * 0.1;

        last_match_index = pos;
    }

    return score;
}

/**
 * Extract the "anchor" from a normalized (lowercased) query.
 * The anchor is the leading run of at least two letters or digits.
 * If the query has no such anchor, the whole query is used as the anchor.
 *
 * Inspired by the anchor logic in pi's fuzzy.ts (commit f2fd9fe).
 *
 * @param normalized_query Lowercased query string
 * @param anchor Output buffer for the anchor string (must be at least
 *               normalized_query_len + 1 bytes)
 * @param anchor_len Output: length of the anchor string
 * @param normalized_query_len Length of the normalized query
 * @return true if an anchor was found (at least 2 chars), false otherwise
 */
static bool extract_anchor(const char *normalized_query,
                           char *anchor, size_t anchor_len_max,
                           size_t *anchor_len,
                           size_t normalized_query_len) {
    if (normalized_query == NULL || anchor == NULL || anchor_len_max == 0) {
        return false;
    }

    size_t i = 0;

    // Match leading run of at least 2 lowercase letters
    if (i < normalized_query_len && ((unsigned char)normalized_query[i] >= 'a' && (unsigned char)normalized_query[i] <= 'z')) {
        i++;
        while (i < normalized_query_len && ((unsigned char)normalized_query[i] >= 'a' && (unsigned char)normalized_query[i] <= 'z')) {
            i++;
        }
        // If we got at least 2 letters, this is our anchor
        if (i >= 2 && i < normalized_query_len) {
            size_t copy_len = i < anchor_len_max ? i : anchor_len_max - 1;
            for (size_t j = 0; j < copy_len; j++) {
                anchor[j] = normalized_query[j];
            }
            anchor[copy_len] = '\0';
            *anchor_len = copy_len;
            return true;
        }
    }

    // Match leading run of at least 2 digits
    i = 0;
    if (i < normalized_query_len && ((unsigned char)normalized_query[i] >= '0' && (unsigned char)normalized_query[i] <= '9')) {
        i++;
        while (i < normalized_query_len && ((unsigned char)normalized_query[i] >= '0' && (unsigned char)normalized_query[i] <= '9')) {
            i++;
        }
        // If we got at least 2 digits, this is our anchor
        if (i >= 2 && i < normalized_query_len) {
            size_t copy_len = i < anchor_len_max ? i : anchor_len_max - 1;
            for (size_t j = 0; j < copy_len; j++) {
                anchor[j] = normalized_query[j];
            }
            anchor[copy_len] = '\0';
            *anchor_len = copy_len;
            return true;
        }
    }

    // No anchor found (either query too short or whole query is the anchor)
    *anchor_len = 0;
    return false;
}

/**
 * Greedy leftmost alignment: find the first occurrence of each query
 * character after the previous one. Returns positions array or NULL on failure.
 *
 * @param normalized_query Lowercased query string
 * @param text_lower Lowercased text string
 * @param positions Output array of position indices (must be freed by caller)
 * @param max_positions Maximum number of positions to store
 * @return Number of positions found, or -1 on failure
 */
static int greedy_align(const char *normalized_query, const char *text_lower,
                        int *positions, size_t max_positions) {
    if (normalized_query == NULL || text_lower == NULL || positions == NULL) {
        return -1;
    }

    size_t qlen = strlen(normalized_query);
    size_t tlen = strlen(text_lower);

    if (qlen == 0 || qlen > tlen) {
        return 0;
    }

    int last_index = -1;
    size_t found = 0;

    for (size_t qi = 0; qi < qlen && found < max_positions; qi++) {
        char qchar = normalized_query[qi];
        // Search for this character after last_index
        int found_at = -1;
        for (int i = last_index + 1; i < (int)tlen; i++) {
            if (text_lower[i] == qchar) {
                found_at = i;
                break;
            }
        }
        if (found_at == -1) {
            // Character not found; greedy alignment fails
            // Clear positions and return failure
            found = 0;
            last_index = -1;
            return -1;
        }
        positions[found++] = found_at;
        last_index = found_at;
    }

    return (int)found;
}

/**
 * Align from every occurrence of an anchor in the text.
 * The anchor is the query's leading run of at least 2 letters or digits.
 * For each occurrence of the anchor, we attempt to align the full query
 * starting from that position, and keep the best (lowest) score.
 *
 * Inspired by the anchored alignment in pi's fuzzy.ts (commit f2fd9fe).
 *
 * @param normalized_query Lowercased query string
 * @param text_lower Lowercased text string
 * @param positions Output array of position indices (must be freed by caller)
 * @param max_positions Maximum number of positions to store
 * @return Best score found, or -1 on failure
 */
static double align_from_anchor(const char *normalized_query,
                                const char *text_lower,
                                int *positions, size_t max_positions,
                                size_t *out_pos_count) {
    if (normalized_query == NULL || text_lower == NULL || positions == NULL) {
        return -1.0;
    }

    size_t qlen = strlen(normalized_query);
    size_t tlen = strlen(text_lower);

    if (qlen == 0 || qlen > tlen) {
        return 0.0;
    }

    // Extract the anchor from the query
    char anchor[64]; // sufficient for most queries
    size_t anchor_len = 0;
    bool has_anchor = extract_anchor(normalized_query, anchor, sizeof(anchor), &anchor_len, qlen);

    // Determine the anchor string to search for
    const char *search_anchor;
    if (has_anchor) {
        search_anchor = anchor;
    } else {
        // No anchor; use the whole query as the search term
        search_anchor = normalized_query;
    }

    double best_score = 1e100; // "infinity"
    *out_pos_count = 0;

    // Strategy: align from every occurrence of the anchor (or whole query)
    // Start searching from the beginning
    size_t start = 0;

    while (start < tlen) {
        // Find next occurrence of the anchor
        size_t pos = (size_t)strstr(text_lower + start, search_anchor) - (size_t)text_lower;
        if (pos == (size_t)-1 || pos >= tlen) {
            break; // No more occurrences
        }

        // Attempt to align the full query starting from this anchor position
        // Reset positions array
        size_t pos_count = 0;

        // Use greedy alignment starting from this position
        // We'll manually do the alignment: find each query char after the previous
        int local_positions[64]; // reasonable max for query length
        int last_index = (int)pos - 1;

        bool success = true;
        for (size_t qi = 0; qi < qlen; qi++) {
            char qchar = normalized_query[qi];
            // Search for this character after last_index
            int found_at = -1;
            for (int i = last_index + 1; i < (int)tlen; i++) {
                if (text_lower[i] == qchar) {
                    found_at = i;
                    break;
                }
            }
            if (found_at == -1) {
                // This alignment path fails; try next anchor occurrence
                success = false;
                break;
            }
            local_positions[pos_count++] = found_at;
            last_index = found_at;
        }

        if (success && pos_count > 0) {
            // Score this alignment
            double score = score_positions(text_lower, local_positions, pos_count);
            if (score < best_score) {
                best_score = score;
                // Copy the best positions
                *out_pos_count = pos_count;
                for (size_t i = 0; i < pos_count && i < max_positions; i++) {
                    positions[i] = local_positions[i];
                }
            }
        }

        // Move past this occurrence to find the next one
        start = pos + 1;
    }

    return best_score;
}

/* ============================================================================
 * Public API: pith_fuzzy_match
 * ============================================================================ */

FuzzyMatch pith_fuzzy_match(const char *query, const char *text) {
    FuzzyMatch result = { .matches = false, .score = 0.0 };

    if (query == NULL || text == NULL) {
        return result;
    }

    // Lowercase both strings
    char *query_lower = lowercase_dup(query);
    if (query_lower == NULL) return result;

    char *text_lower = lowercase_dup(text);
    if (text_lower == NULL) {
        free(query_lower);
        return result;
    }

    size_t qlen = strlen(query_lower);
    size_t tlen = strlen(text_lower);

    if (qlen == 0) {
        result.matches = true;
        result.score = 0.0;
        free(query_lower);
        free(text_lower);
        return result;
    }

    if (qlen > tlen) {
        free(query_lower);
        free(text_lower);
        result.matches = false;
        result.score = 0.0;
        return result;
    }

    // Allocate positions array (max query length)
    int *positions = (int *)malloc(qlen * sizeof(int));
    if (positions == NULL) {
        free(query_lower);
        free(text_lower);
        result.matches = false;
        result.score = 0.0;
        return result;
    }

    double best_score = 1e100;
    size_t best_pos_count = 0;

    // --- Strategy 1: Greedy leftmost alignment ---
    int greedy_count = greedy_align(query_lower, text_lower, positions, qlen);
    if (greedy_count >= (int)qlen) {
        // Full greedy match found
        double score = score_positions(text_lower, positions, (size_t)greedy_count);
        if (score < best_score) {
            best_score = score;
            best_pos_count = (size_t)greedy_count;
        }
    }

    // --- Strategy 2: Anchor-based alignment ---
    // Align from every occurrence of the query's leading anchor
    {
        int *anchor_positions = (int *)malloc(qlen * sizeof(int));
        if (anchor_positions != NULL) {
            size_t anchor_pos_count = 0;
            double anchor_score = align_from_anchor(query_lower, text_lower,
                                                     anchor_positions, qlen, &anchor_pos_count);
            if (anchor_score >= 0 && anchor_pos_count > 0 && anchor_pos_count <= qlen) {
                double score = score_positions(text_lower, anchor_positions, anchor_pos_count);
                if (score < best_score) {
                    best_score = score;
                    best_pos_count = anchor_pos_count;
                    // Positions already copied if anchor_score was best
                }
            }
            free(anchor_positions);
        }
    }

    // --- Strategy 3: Try swapped query (letters/digits reversed) ---
    // Check if query is of the form: letters followed by digits, or digits followed by letters
    char letters[64] = {0};
    char digits[64] = {0};
    size_t letters_len = 0;
    size_t digits_len = 0;

    // Try pattern: leading letters then trailing digits
    {
        size_t i = 0;
        while (i < qlen && ((unsigned char)query_lower[i] >= 'a' && (unsigned char)query_lower[i] <= 'z')) {
            letters[letters_len++] = query_lower[i];
            i++;
        }
        while (i < qlen && ((unsigned char)query_lower[i] >= '0' && (unsigned char)query_lower[i] <= '9')) {
            digits[digits_len++] = query_lower[i];
            i++;
        }
    }

    // Try pattern: leading digits then trailing letters
    size_t i = 0;
    while (i < qlen && ((unsigned char)query_lower[i] >= '0' && (unsigned char)query_lower[i] <= '9')) {
        digits[digits_len++] = query_lower[i];
        i++;
    }
    while (i < qlen && ((unsigned char)query_lower[i] >= 'a' && (unsigned char)query_lower[i] <= 'z')) {
        letters[letters_len++] = query_lower[i];
        i++;
    }

    if (letters_len > 0 && digits_len > 0) {
        // We have a valid alpha-numeric split; try the swapped version
        char swapped[128];
        size_t swapped_len = 0;

        // Swapped: digits first, then letters
        for (size_t j = 0; j < digits_len; j++) {
            swapped[swapped_len++] = digits[j];
        }
        for (size_t j = 0; j < letters_len; j++) {
            swapped[swapped_len++] = letters[j];
        }
        swapped[swapped_len] = '\0';

        // Perform fuzzy match on swapped query
        int *swapped_positions = (int *)malloc(qlen * sizeof(int));
        if (swapped_positions != NULL) {
            // Greedy align on swapped query
            int swapped_count = greedy_align(swapped, text_lower, swapped_positions, qlen);
            if (swapped_count >= (int)qlen) {
                double score = score_positions(text_lower, swapped_positions, (size_t)swapped_count);
                // Swapped match gets a +5 penalty (as in pi's fuzzy.ts)
                score += 5.0;
                if (score < best_score) {
                    best_score = score;
                    best_pos_count = (size_t)swapped_count;
                }
            }

            // Also try anchor-based on swapped query
            // align_from_anchor already extracts the anchor from the query internally
            if (true) { // always try anchor-based for swapped query
                int *swapped_anchor_positions = (int *)malloc(qlen * sizeof(int));
                if (swapped_anchor_positions != NULL) {
                    size_t swapped_anchor_pos_count = 0;
                    double swapped_anchor_score = align_from_anchor(swapped, text_lower,
                                                                   swapped_anchor_positions, qlen,
                                                                   &swapped_anchor_pos_count);
                    if (swapped_anchor_score >= 0 && swapped_anchor_pos_count > 0 &&
                        swapped_anchor_pos_count <= qlen) {
                        double score = score_positions(text_lower, swapped_anchor_positions,
                                                       swapped_anchor_pos_count);
                        score += 5.0; // swapped penalty
                        if (score < best_score) {
                            best_score = score;
                            best_pos_count = swapped_anchor_pos_count;
                            for (size_t j = 0; j < swapped_anchor_pos_count && j < qlen; j++) {
                                positions[j] = swapped_anchor_positions[j];
                            }
                        }
                    }
                    free(swapped_anchor_positions);
                }
            }

            free(swapped_positions);
        }
    }

    // --- Finalize result ---
    if (best_pos_count > 0 && best_pos_count <= qlen) {
        result.matches = true;
        result.score = best_score;
    } else {
        result.matches = false;
        result.score = 0.0;
    }

    free(query_lower);
    free(text_lower);
    free(positions);

    return result;
}

/* ============================================================================
 * Public API: pith_fuzzy_filter
 * ========================================================================== */

size_t pith_fuzzy_filter(const void *items, size_t item_count,
                         const char *query,
                         const char *(*get_text)(const void *item),
                         const void ***out_items) {
    if (items == NULL || query == NULL || get_text == NULL || out_items == NULL) {
        return 0;
    }

    if (item_count == 0) {
        *out_items = NULL;
        return 0;
    }

    // Trim whitespace from query
    char *query_trimmed = strdup(query);
    if (query_trimmed == NULL) {
        *out_items = NULL;
        return 0;
    }

    // Remove leading/trailing whitespace
    char *start = query_trimmed;
    while (*start != '\0' && (*start == ' ' || *start == '\t' || *start == '\n' || *start == '\r')) {
        start++;
    }
    if (*start == '\0') {
        free(query_trimmed);
        *out_items = NULL;
        return 0;
    }

    char *end = start + strlen(start) - 1;
    while (end > start && (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r')) {
        *end = '\0';
        end--;
    }

    // Split by whitespace and slashes into tokens
    // We'll process tokens one at a time
    size_t token_capacity = 16;
    size_t token_count = 0;
    char **tokens = (char **)malloc(token_capacity * sizeof(char *));
    if (tokens == NULL) {
        free(query_trimmed);
        *out_items = NULL;
        return 0;
    }

    // Parse tokens: split by one or more whitespace or slash characters
    char *copy = start;
    char *saveptr = NULL;
    char *token = strtok_r(copy, " \t\n\r/", &saveptr);

    while (token != NULL) {
        // Trim any remaining whitespace from token
        char *t_start = token;
        while (*t_start == ' ' || *t_start == '\t') t_start++;
        // Actually strtok already splits, but let's be safe

        if (token_count >= token_capacity) {
            token_capacity *= 2;
            tokens = (char **)realloc(tokens, token_capacity * sizeof(char *));
            if (tokens == NULL) {
                // Clean up existing tokens
                for (size_t i = 0; i < token_count; i++) {
                    free(tokens[i]);
                }
                free(tokens);
                free(query_trimmed);
                *out_items = NULL;
                return 0;
            }
        }

        // Skip empty tokens
        if (strlen(t_start) > 0) {
            tokens[token_count] = strdup(t_start);
            if (tokens[token_count] == NULL) {
                // Clean up
                for (size_t i = 0; i < token_count; i++) {
                    free(tokens[i]);
                }
                free(tokens);
                free(query_trimmed);
                *out_items = NULL;
                return 0;
            }
            token_count++;
        }

        token = strtok_r(NULL, " \t\n\r/", &saveptr);
    }

    free(query_trimmed);

    if (token_count == 0) {
        *out_items = NULL;
        return 0;
    }

    // For each item, compute total fuzzy match score
    // We'll collect matching items and their scores
    size_t match_capacity = item_count;
    size_t match_count = 0;
    double *scores = (double *)malloc(match_capacity * sizeof(double));
    const void **match_items = (const void **)malloc(match_capacity * sizeof(const void *));

    if (scores == NULL || match_items == NULL) {
        for (size_t i = 0; i < token_count; i++) {
            free(tokens[i]);
        }
        free(tokens);
        free(scores);
        free(match_items);
        *out_items = NULL;
        return 0;
    }

    for (size_t item_idx = 0; item_idx < item_count; item_idx++) {
        const void *item = (const char *)items + item_idx * sizeof(const void *);
        // Actually, items is void*, let's handle it properly
        // The items array is just a generic array; get_text gives us the search text
        const char *text = get_text(item);
        if (text == NULL) {
            scores[item_idx] = 1e100; // high score = no match
            continue;
        }

        // Lowercase the text for matching
        char *text_lower = lowercase_dup(text);
        if (text_lower == NULL) {
            scores[item_idx] = 1e100;
            continue;
        }

        double total_score = 0.0;
        bool all_match = true;

        for (size_t t = 0; t < token_count; t++) {
            const char *tok = tokens[t];
            if (tok == NULL) continue;

            // Fuzzy match token against text
            FuzzyMatch match = pith_fuzzy_match(tok, text_lower);
            if (!match.matches) {
                all_match = false;
                break;
            }
            total_score += match.score;
        }

        free(text_lower);

        if (all_match) {
            scores[item_idx] = total_score;
            match_items[match_count] = item;
            match_count++;

            if (match_count >= match_capacity) {
                match_capacity *= 2;
                scores = (double *)realloc(scores, match_capacity * sizeof(double));
                match_items = (const void **)realloc(match_items, match_capacity * sizeof(const void *));
                if (scores == NULL || match_items == NULL) {
                    // Clean up and return what we have
                    break;
                }
            }
        } else {
            scores[item_idx] = 1e100; // high score = filtered out
        }
    }

    // Sort matching items by score (lower = better)
    // Simple insertion sort for small arrays
    for (size_t i = 1; i < match_count; i++) {
        double key_score = scores[i];
        const void *key_item = match_items[i];
        size_t j = i - 1;
        while (j > 0 && scores[j] > key_score) {
            scores[j + 1] = scores[j];
            match_items[j + 1] = match_items[j];
            j--;
        }
        scores[j + 1] = key_score;
        match_items[j + 1] = key_item;
    }

    // Clean up tokens
    for (size_t i = 0; i < token_count; i++) {
        free(tokens[i]);
    }
    free(tokens);

    // Set output
    *out_items = match_items;

    // Return count of matching items
    // But we also need to return the count somehow... let's just return match_count
    // and set *out_items to the sorted array.
    // Actually, the function signature has out_items as const void ***, which points
    // to where we should write the array. The caller is responsible for freeing.
    // We also need to return the count... let's use a different approach.
    // Since we can't easily return both the count and the array through the
    // current signature, let's just set *out_items and return match_count.

    // Actually looking at the signature more carefully:
    // size_t pith_fuzzy_filter(const void *items, size_t item_count,
    //                          const char *query,
    //                          const char *(*get_text)(const void *item),
    //                          const void ***out_items)
    // The out_items returns the array of matching items, and we return the count.

    return match_count;
}

/* ============================================================================
 * Public API: pith_fuzzy_score_positions
 * ========================================================================== */

double pith_fuzzy_score_positions(const char *text_lower, const int *positions, size_t num_positions) {
    if (text_lower == NULL || positions == NULL) {
        return 1e100; // high score for invalid input
    }
    return score_positions(text_lower, positions, num_positions);
}