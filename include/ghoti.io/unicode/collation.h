/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Unicode.
 *
 * Ghoti.io Unicode is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Unicode is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY
 * or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public
 * License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */


/**
 * @file
 *
 * Collation: the order of two strings, by the Unicode Collation Algorithm
 * (UTS #10) with the settings and the extensions of LDML (UTS #35 Part 5).
 *
 * **This library ships no collation data.** The caller passes a table, a range
 * of bytes in the format documentation/collation-table.md specifies, and may
 * pass a second one, a tailoring, that is layered on it. Nothing here is a
 * default order.
 *
 *     GUNI_CollationTable root;
 *     GUNI_CollationOptions options;
 *     GUNI_Collator collator;
 *     int order;
 *     guni_collation_table_open(&root, bytes, size, NULL);
 *     guni_collation_table_options(&root, &options);
 *     guni_collator_init(&collator, &root, &options);
 *     guni_collate_utf16(&collator, a, a_len, b, b_len, NULL, NULL, &order);
 *
 * A table and a collator are plain structures the caller owns. Neither is
 * written to after it is made, so any number of threads may use one, and
 * neither needs freeing.
 */

#ifndef GHOTI_IO_GUNI_COLLATION_H
#define GHOTI_IO_GUNI_COLLATION_H

#include <ghoti.io/unicode/allocator.h>
#include <ghoti.io/unicode/core.h>
#include <ghoti.io/unicode/macros.h>
#include <ghoti.io/unicode/utf.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// --------------------------------------------------------------------------
// Settings
// --------------------------------------------------------------------------

/// How many levels a comparison looks at. LDML `ks`.
typedef enum {
  GUNI_COLLATION_PRIMARY = 1, ///< Base characters.
  GUNI_COLLATION_SECONDARY,   ///< And accents.
  GUNI_COLLATION_TERTIARY,    ///< And case and variants.
  GUNI_COLLATION_QUATERNARY,  ///< And what `alternate` shifted.
  GUNI_COLLATION_IDENTICAL    ///< And the codepoints of the NFD form.
} GUNI_CollationStrength;

/// What variable characters - spaces, punctuation - weigh. LDML `ka`.
typedef enum {
  GUNI_COLLATION_NON_IGNORABLE = 0, ///< What the table says.
  GUNI_COLLATION_SHIFTED ///< Nothing, except at the quaternary level.
} GUNI_CollationAlternate;

/// The last group whose characters are variable. LDML `kv`.
typedef enum {
  GUNI_COLLATION_MAX_SPACE = 0,
  GUNI_COLLATION_MAX_PUNCTUATION,
  GUNI_COLLATION_MAX_SYMBOL,
  GUNI_COLLATION_MAX_CURRENCY
} GUNI_CollationMaxVariable;

/// Which case comes first, before other tertiary differences. LDML `kf`.
typedef enum {
  GUNI_COLLATION_CASE_FIRST_OFF = 0,
  GUNI_COLLATION_CASE_FIRST_LOWER,
  GUNI_COLLATION_CASE_FIRST_UPPER
} GUNI_CollationCaseFirst;

/**
 * The code of a script in a reordering, from its four letters in ISO 15924
 * spelling: `GUNI_COLLATION_SCRIPT('G', 'r', 'e', 'k')`.
 */
#define GUNI_COLLATION_SCRIPT(a, b, c, d) \
  (((uint32_t)(uint8_t)(a) << 24) | ((uint32_t)(uint8_t)(b) << 16) \
      | ((uint32_t)(uint8_t)(c) << 8) | (uint32_t)(uint8_t)(d))

/// The codes of a reordering that are not scripts.
#define GUNI_COLLATION_GROUP_SPACE UINT32_C(1)
#define GUNI_COLLATION_GROUP_PUNCTUATION UINT32_C(2)
#define GUNI_COLLATION_GROUP_SYMBOL UINT32_C(3)
#define GUNI_COLLATION_GROUP_CURRENCY UINT32_C(4)
#define GUNI_COLLATION_GROUP_DIGIT UINT32_C(5)
/// Every script the list does not name. The script code Zzzz means the same.
#define GUNI_COLLATION_GROUP_OTHERS UINT32_C(6)

/**
 * @brief How to compare.
 *
 * There is no switch for normalization (LDML `kk`): canonically equivalent
 * strings are equal at every strength, whatever order their marks are in.
 *
 * Start from guni_collation_table_options(), which is what the table's own
 * rules set, and change what the user asked to change.
 */
typedef struct {
  GUNI_CollationStrength strength;
  GUNI_CollationAlternate alternate;
  GUNI_CollationMaxVariable max_variable;
  GUNI_CollationCaseFirst case_first;
  /// Compare case on a level of its own, between the secondary and the
  /// tertiary. With GUNI_COLLATION_PRIMARY: base characters and case. `kc`.
  bool case_level;
  /// Compare a run of decimal digits by its value, however long it is. `kn`.
  bool numeric;
  /// Compare accents from the end of the text, as Canadian French does. `kb`.
  bool backward_secondary;
  /**
   * The order of the groups, as `kr` gives it; borrowed until
   * guni_collator_init() returns. No codes is what the table's rules set,
   * which is usually nothing.
   */
  const uint32_t * reorder;
  size_t reorder_count;
} GUNI_CollationOptions;

/**
 * @brief The CLDR root settings: tertiary, non-ignorable, punctuation, and
 * everything else off.
 *
 * @param options Structure to fill. NULL is ignored.
 */
GUNI_API void guni_collation_options_default(GUNI_CollationOptions * options);

// --------------------------------------------------------------------------
// Tables
// --------------------------------------------------------------------------

/// The version of the table format this library reads.
#define GUNI_COLLATION_FORMAT_VERSION 1

/**
 * @brief An opened table: a checked view of bytes the caller keeps.
 *
 * Filled by guni_collation_table_open(). The members are the library's.
 */
typedef struct GUNI_CollationTable {
  const uint8_t * bytes;                    ///< Private.
  const struct GUNI_CollationTable * base;  ///< Private.
  const uint8_t * section[8];               ///< Private.
  uint32_t count[8];                        ///< Private.
  uint32_t numeric_primary;                 ///< Private.
  uint32_t weight_bounds[4];                ///< Private.
  uint8_t max_contraction;                  ///< Private.
  bool has_quaternary;                      ///< Private.
} GUNI_CollationTable;

/**
 * @brief Open a table.
 *
 * The bytes are untrusted. Every offset, count, index, codepoint and weight is
 * checked here, in time proportional to the size, so that no later call can be
 * made to read outside them or to loop, and so that a contraction the
 * comparison would mishandle is refused and not mis-sorted. What cannot be
 * checked is whether the order is the one somebody wanted.
 *
 * @param table Filled in on success, and unspecified otherwise.
 * @param bytes The table. Any alignment. Must outlive @p table and every
 *        collator made from it, unchanged.
 * @param size How many bytes; exactly the table's own size.
 * @param base NULL for a root table. For a tailoring, the opened table it was
 *        built on, which must outlive @p table.
 * @return GUNI_OK; GUNI_ERR_INVALID for a NULL argument;
 *         GUNI_ERR_FORMAT when the bytes are not a collation table;
 *         GUNI_ERR_UNSUPPORTED for a format version this library does not
 *         read, or a table for another version of Unicode than
 *         guni_ucd_version(), whose decompositions it would not match;
 *         GUNI_ERR_CORRUPT when the contents break the format, or when a
 *         tailoring is given no base, or another base than its own.
 */
GUNI_API GUNI_Result guni_collation_table_open(GUNI_CollationTable * table,
    const void * bytes, size_t size, const GUNI_CollationTable * base);

/**
 * @brief The settings a table's own rules give.
 *
 * @param options Filled in, with no `reorder`: a reordering the table's rules
 *        set is applied by guni_collator_init() when `reorder_count` is 0. To
 *        ask for the natural order of a table that reorders, pass the one code
 *        GUNI_COLLATION_GROUP_OTHERS.
 * @return GUNI_OK or GUNI_ERR_INVALID.
 */
GUNI_API GUNI_Result guni_collation_table_options(
    const GUNI_CollationTable * table, GUNI_CollationOptions * options);

// --------------------------------------------------------------------------
// Collators
// --------------------------------------------------------------------------

/// The most groups a table may have.
#define GUNI_COLLATION_MAX_GROUPS 256

/**
 * @brief A table and settings, resolved.
 *
 * It holds the address of the table and copies everything else. The members
 * are the library's.
 */
typedef struct {
  const GUNI_CollationTable * table;                 ///< Private.
  uint32_t variable_limit;                           ///< Private.
  uint32_t range_count;                              ///< Private.
  uint32_t range_limit[GUNI_COLLATION_MAX_GROUPS + 1];  ///< Private.
  uint32_t range_offset[GUNI_COLLATION_MAX_GROUPS + 1]; ///< Private.
  uint8_t strength;                                  ///< Private.
  uint8_t case_first;                                ///< Private.
  bool shifted;                                      ///< Private.
  bool case_level;                                   ///< Private.
  bool numeric;                                      ///< Private.
  bool backward;                                     ///< Private.
} GUNI_Collator;

/**
 * @brief Make a collator.
 *
 * @param collator Filled in on success.
 * @param table An opened table, which must outlive the collator.
 * @param options NULL means guni_collation_table_options().
 * @return GUNI_OK, or GUNI_ERR_INVALID for a NULL argument, a setting outside
 *         its enumeration, or a reordering that names a code twice or a code
 *         the table has no group for (two scripts that sort as one, such as
 *         Hira and Kana, are one code).
 */
GUNI_API GUNI_Result guni_collator_init(GUNI_Collator * collator,
    const GUNI_CollationTable * table, const GUNI_CollationOptions * options);

// --------------------------------------------------------------------------
// Comparing
// --------------------------------------------------------------------------

/**
 * @brief Compare two strings of UTF-16 code units.
 *
 * The result is a total preorder of all strings of code units. **An unpaired
 * surrogate is a character of its own**, with the weights the table gives its
 * codepoint (documentation/collation-table.md, "Implicit weights"), so strings
 * that differ only in one are unequal, and nothing is replaced.
 *
 * @param collator From guni_collator_init().
 * @param a May be NULL only when @p a_len is 0; so may @p b.
 * @param a_len In code units.
 * @param limits `max_text_bytes` bounds each string, at two bytes a code unit.
 *        NULL means the defaults.
 * @param allocator Used only when a string has a run of marks too long for a
 *        small buffer on the stack. NULL means the default.
 * @param order Receives a negative number, 0, or a positive number, as @p a
 *        sorts before, with, or after @p b.
 * @return GUNI_OK, GUNI_ERR_INVALID, GUNI_ERR_LIMIT or GUNI_ERR_OOM. @p order
 *         is 0 unless GUNI_OK.
 */
GUNI_API GUNI_Result guni_collate_utf16(const GUNI_Collator * collator,
    const uint16_t * a, size_t a_len, const uint16_t * b, size_t b_len,
    const GUNI_Limits * limits, const GUNI_Allocator * allocator, int * order);

/**
 * @brief Compare two strings of UTF-8.
 *
 * The same order as guni_collate_utf16() gives the same text.
 *
 * @param policy What to do with bytes that are not UTF-8. REFUSE returns
 *        GUNI_ERR_INVALID when either string has any, wherever they are and
 *        whatever the order would have been.
 */
GUNI_API GUNI_Result guni_collate_utf8(const GUNI_Collator * collator,
    const char * a, size_t a_len, const char * b, size_t b_len,
    GUNI_Invalid policy, const GUNI_Limits * limits,
    const GUNI_Allocator * allocator, int * order);

/**
 * How far past its budget one step of a comparison may go. It is more than
 * GUNI_STREAM_MAX_OVERRUN because finding one contraction is not interrupted.
 */
#define GUNI_COLLATION_MAX_OVERRUN 4096

/// One string of a comparison in progress. The members are the library's.
typedef struct {
  size_t position;       ///< Private: the next code unit to read.
  size_t limit;          ///< Private: where to stop reading.
  size_t head;           ///< Private: the next character to look up.
  size_t tail;           ///< Private: the end of the characters held.
  size_t ready;          ///< Private: the end of those in final order.
  size_t run;            ///< Private: where the unfinished run starts.
  size_t long_start;     ///< Private: the last long run of marks.
  size_t long_end;       ///< Private.
  size_t cursor;         ///< Private.
  size_t digits;         ///< Private: digits left of a number.
  size_t scan;           ///< Private.
  uint64_t element;      ///< Private.
  uint32_t next_element; ///< Private.
  uint32_t elements;     ///< Private: elements left of a mapping.
  uint32_t number;       ///< Private.
  uint32_t weight;       ///< Private.
  uint8_t last_class;    ///< Private.
  uint8_t fill;          ///< Private.
  uint8_t numeric;       ///< Private.
  uint8_t gathered;      ///< Private.
  bool from_base;        ///< Private.
  bool unordered;        ///< Private.
  bool ended;            ///< Private.
  bool after_variable;   ///< Private.
  bool have_weight;      ///< Private.
} GUNI_CollationSide;

/**
 * @brief A comparison that can stop and go on.
 *
 * It holds no pointer, so the strings, the collator and the working buffer may
 * move between steps. The members marked private are the library's.
 */
typedef struct {
  bool done;          ///< Set by the step that decides.
  int order;          ///< The answer, once `done`.
  size_t work;        ///< What the last step did, in units of work.
  size_t work_needed; ///< The capacity to offer, after GUNI_ERR_LIMIT.
  size_t length[2];   ///< Private: in code units.
  size_t start;       ///< Private: where the strings may first differ.
  size_t segment[2];  ///< Private.
  size_t weights[2];  ///< Private.
  size_t work_cap;    ///< Private: the last step's.
  GUNI_CollationSide side[2]; ///< Private.
  int difference;     ///< Private.
  int longer;         ///< Private.
  uint8_t phase;      ///< Private.
  uint8_t level;      ///< Private.
  uint8_t encoding;   ///< Private.
  size_t counts[256]; ///< Private: of the combining classes in a long run.
} GUNI_CollationStream;

/**
 * @brief Begin comparing two strings of UTF-16.
 *
 * @return GUNI_OK, GUNI_ERR_INVALID, or GUNI_ERR_LIMIT when a string is longer
 *         than `max_text_bytes`, counted as two bytes a code unit.
 */
GUNI_API GUNI_Result guni_collation_stream_init(GUNI_CollationStream * stream,
    size_t a_len, size_t b_len, const GUNI_Limits * limits);

/**
 * @brief Do a bounded amount more.
 *
 * Call until `stream->done`; `stream->order` is then what guni_collate_utf16()
 * gives.
 *
 * One unit of work is one code unit read, or one character held or element of
 * the table looked at. A step does no more than
 * `max_work + GUNI_COLLATION_MAX_OVERRUN`, whatever the text, and makes
 * progress unless it returns GUNI_ERR_LIMIT.
 *
 * **The working buffer** holds the characters that have to be looked at
 * together, for both strings: a few, and as many as the text has when it is
 * one run of marks. A step that needs more than @p work_cap returns
 * GUNI_ERR_LIMIT with `stream->work_needed` set; give the next step a buffer
 * at least that large whose first @p work_cap elements are those of this one,
 * as realloc() does, and nothing is lost. A caller may begin with no buffer;
 * 512 serve nearly all text.
 *
 * @param collator The same settings at every step.
 * @param a The same code units at every step, and so @p b.
 * @param work The working buffer, preserved between steps.
 * @param work_cap How many elements it holds; never less than the step before.
 * @param max_work The budget, at least 1.
 * @return GUNI_OK, GUNI_ERR_INVALID, or GUNI_ERR_LIMIT as above.
 */
GUNI_API GUNI_Result guni_collation_stream_step(GUNI_CollationStream * stream,
    const GUNI_Collator * collator, const uint16_t * a, const uint16_t * b,
    uint32_t * work, size_t work_cap, size_t max_work);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GUNI_COLLATION_H
