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
 * Comparing two strings: UTS #10 section 3 and UTS #35 Part 5, without sort
 * keys.
 *
 * What the strings have in common at the start is skipped, back to a character
 * nothing before can affect. Then there is one pass over both strings for each
 * level. A pass draws the next non-zero weight of that level from each string
 * and stops at the first pair that differs.
 *
 * Weights come from a window of characters that are decomposed and in
 * canonical order. The window is extended a character at a time, and a run of
 * marks is final once the character after it has been seen. Everything can
 * stop between two characters, except one lookup, whose cost has a bound that
 * does not depend on the text:
 *
 *   - a contiguous match reads at most GUNI_COLL_MAX_DEPTH characters;
 *   - a discontiguous one considers one mark of each combining class, and
 *     finds the next class by bisection when the run is long. Marks that a
 *     contraction took are at the start of what is left of their class, and
 *     the first of them says how many to step over. Without these two, a text
 *     of n marks could cost n squared.
 */

#include "collate_internal.h"
#include <ghoti.io/unicode/char.h>
#include <stddef.h>
#include <string.h>
#include "../norm/norm_internal.h"

/*
 * A character in the window: the codepoint, its combining class from bit 21,
 * and the two marks below. A mark that a contraction has taken is TAKEN: the
 * first of several in a row holds their number in place of the codepoint, and
 * the last the distance back to the first, and is LAST as well.
 */
#define CP_MASK 0x1FFFFFu
#define CLASS_SHIFT 21
#define TAKEN 0x80000000u
#define LAST 0x40000000u

/** What is kept before the head, for prefixes to be matched against. */
#define BEHIND GUNI_COLL_MAX_PREFIX
/** The window moves down when it is this far in and this little is in it. */
#define MOVE_AT 64

#define STACK_WORK 512

enum { UTF16 = 0, UTF8_REPLACE, UTF8_SKIP };

enum { PHASE_SKIP = 0, PHASE_BACK, PHASE_LEVEL, PHASE_WEIGHTS,
  PHASE_SEGMENT, PHASE_COUNT, PHASE_WALK };

enum { LEVEL_PRIMARY = 0, LEVEL_SECONDARY, LEVEL_CASE, LEVEL_TERTIARY,
  LEVEL_QUATERNARY, LEVEL_IDENTICAL, LEVEL_COUNT };

enum { FILL_READ = 0, FILL_COUNT, FILL_PLACE, FILL_COPY };

enum { NUMBER_NONE = 0, NUMBER_ZEROS, NUMBER_COUNT, NUMBER_LEAD,
  NUMBER_HIGH, NUMBER_LOW, NUMBER_PACK };

/** What trying to do something came to. */
typedef enum {
  GOT = 0, ///< It is done.
  MORE,    ///< The window has to be extended first.
  NOTHING, ///< There is none, or the string has ended.
  LARGER   ///< The working buffer is too small.
} Outcome;

/** One string, for the length of one step. */
typedef struct {
  GUNI_CollationStream * stream;
  GUNI_CollationSide * side;
  const GUNI_Collator * collator;
  const void * text;
  uint32_t * window;
  size_t cap;
  size_t * spent;
} Half;

/**
 * Read one character. Returns the code units it takes; @p present is false
 * for ill-formed UTF-8 that is being skipped.
 */
static size_t read_character(uint8_t encoding, const void * text,
    size_t position, size_t limit, uint32_t * cp, bool * present) {
  *present = true;
  if (encoding == UTF16) {
    return guni_utf16_decode(
        (const uint16_t *)text + position, limit - position, cp);
  }
  bool valid = true;
  size_t length = guni_utf8_decode(
      (const char *)text + position, limit - position, cp, &valid);
  *present = valid || encoding != UTF8_SKIP;
  return length;
}

static uint8_t class_of(uint32_t entry) {
  return (uint8_t)(entry >> CLASS_SHIFT);
}

/** The value of a decimal digit, or -1. */
static int digit_value(uint32_t cp) {
  if (cp < 0x80) {
    return cp >= '0' && cp <= '9' ? (int)(cp - '0') : -1;
  }
  int64_t numerator = 0;
  uint32_t denominator = 1;
  if (guni_numeric_type(cp) != GUNI_NT_DECIMAL
      || !guni_numeric_value(cp, &numerator, &denominator)) {
    return -1;
  }
  return (int)numerator;
}

static uint32_t reordered(const GUNI_Collator * collator, uint32_t primary) {
  if (collator->range_count == 0
      || primary >= collator->range_limit[collator->range_count - 1]) {
    return primary;
  }
  uint32_t low = 0;
  uint32_t high = collator->range_count - 1;
  while (low < high) {
    uint32_t middle = low + (high - low) / 2;
    if (primary < collator->range_limit[middle]) {
      high = middle;
    }
    else {
      low = middle + 1;
    }
  }
  return primary + collator->range_offset[low];
}

/** Begin a pass over part of a string. */
static void restart(GUNI_CollationSide * side, size_t position, size_t limit) {
  memset(side, 0, sizeof(*side));
  side->position = position;
  side->limit = limit;
}

/* ----------------------------------------------------------------------- */
/* The window                                                              */
/* ----------------------------------------------------------------------- */

/** A run of marks is in its final order. */
static void run_finished(GUNI_CollationSide * side) {
  side->unordered = false;
  if (side->tail - side->run > GUNI_NORM_SHORT_RUN) {
    side->long_start = side->run;
    side->long_end = side->tail;
  }
}

/** Put the last run of marks into canonical order, or start to. */
static Outcome order_run(Half * half) {
  GUNI_CollationSide * side = half->side;
  size_t length = side->tail - side->run;
  if (length <= GUNI_NORM_SHORT_RUN) {
    uint32_t * run = half->window + side->run;
    for (size_t index = 1; index < length; ++index) {
      uint32_t entry = run[index];
      size_t to = index;
      while (to > 0 && class_of(run[to - 1]) > class_of(entry)) {
        run[to] = run[to - 1];
        --to;
      }
      run[to] = entry;
    }
    *half->spent += length;
    side->unordered = false;
    return GOT;
  }
  if (length > half->cap - side->tail) {
    half->stream->work_needed = side->tail + length;
    return LARGER;
  }
  memset(half->stream->counts, 0, sizeof(half->stream->counts));
  *half->spent += 256;
  side->cursor = side->run;
  side->fill = FILL_COUNT;
  return GOT;
}

/** A stable sort by counting, one mark at a time. */
static void sort_more(Half * half) {
  GUNI_CollationSide * side = half->side;
  uint32_t * window = half->window;
  size_t * counts = half->stream->counts;
  ++*half->spent;
  if (side->cursor < side->tail) {
    uint32_t entry = window[side->cursor];
    if (side->fill == FILL_COUNT) {
      ++counts[class_of(entry)];
    }
    else if (side->fill == FILL_PLACE) {
      window[side->tail + counts[class_of(entry)]++] = entry;
    }
    else {
      window[side->cursor] = window[side->tail + (side->cursor - side->run)];
    }
    ++side->cursor;
    return;
  }
  side->cursor = side->run;
  if (side->fill == FILL_COUNT) {
    size_t total = 0;
    for (size_t index = 0; index < 256; ++index) {
      size_t here = counts[index];
      counts[index] = total;
      total += here;
    }
    *half->spent += 256;
    side->fill = FILL_PLACE;
  }
  else if (side->fill == FILL_PLACE) {
    side->fill = FILL_COPY;
  }
  else {
    side->fill = FILL_READ;
    side->unordered = false;
  }
}

/** Take the window one small piece of work further. */
static Outcome extend(Half * half) {
  GUNI_CollationSide * side = half->side;
  if (side->fill != FILL_READ) {
    sort_more(half);
    return GOT;
  }
  if (side->position >= side->limit) {
    if (side->unordered) {
      return order_run(half);
    }
    run_finished(side);
    side->ready = side->tail;
    side->ended = true;
    return GOT;
  }
  uint32_t cp = 0;
  bool present = true;
  size_t units = read_character(half->stream->encoding, half->text,
      side->position, side->limit, &cp, &present);
  *half->spent += units;
  if (!present) {
    side->position += units;
    return GOT;
  }
  uint32_t parts[GUNI_NORM_MAX_EXPANSION_NFKD];
  size_t count = 1;
  parts[0] = cp;
  if (cp >= 0xC0) {
    count = guni_norm_decompose_into(cp, false, parts);
  }
  if (cp < 0x300 || guni_combining_class(parts[0]) == 0) {
    if (side->unordered) {
      return order_run(half);
    }
    size_t keep = side->head > BEHIND ? side->head - BEHIND : 0;
    if (keep >= MOVE_AT && side->tail - keep <= MOVE_AT) {
      memmove(half->window, half->window + keep,
          (side->tail - keep) * sizeof(uint32_t));
      *half->spent += side->tail - keep;
      side->head -= keep;
      side->ready -= keep;
      side->tail -= keep;
      side->run = side->run > keep ? side->run - keep : 0;
      side->long_start = 0;
      side->long_end = 0;
    }
  }
  if (count > half->cap - side->tail) {
    half->stream->work_needed = side->tail + count;
    return LARGER;
  }
  for (size_t part = 0; part < count; ++part) {
    uint8_t combining = parts[part] < 0x300 ? 0
                                            : guni_combining_class(parts[part]);
    if (combining == 0) {
      run_finished(side);
      side->ready = side->tail;
      side->run = side->tail + 1;
    }
    else if (side->last_class > combining) {
      side->unordered = true;
    }
    side->last_class = combining;
    half->window[side->tail++] =
        parts[part] | ((uint32_t)combining << CLASS_SHIFT);
  }
  *half->spent += count;
  side->position += units;
  return GOT;
}

/** The first character at or after @p index that is still there. */
static size_t skip_taken(const Half * half, size_t index) {
  while (index < half->side->ready && (half->window[index] & TAKEN) != 0) {
    index += half->window[index] & CP_MASK;
    ++*half->spent;
  }
  return index;
}

/**
 * Whether the character at @p index can be looked at. The one at `ready` can,
 * when it is a starter: only the marks after it are unsettled.
 */
static Outcome visible(const Half * half, size_t index) {
  const GUNI_CollationSide * side = half->side;
  if (index < side->ready) {
    return GOT;
  }
  if (side->ended) {
    return NOTHING;
  }
  return index < side->tail && class_of(half->window[index]) == 0 ? GOT : MORE;
}

/** Remove a mark that is the first one left of its class. */
static void take(Half * half, size_t index) {
  uint32_t * window = half->window;
  uint32_t kept = window[index] & (0xFFu << CLASS_SHIFT);
  if (index > 0 && (window[index - 1] & TAKEN) != 0
      && class_of(window[index - 1]) == class_of(window[index])) {
    size_t first = index - 1;
    if ((window[first] & LAST) != 0) {
      first -= window[first] & CP_MASK;
    }
    size_t count = window[first] & CP_MASK;
    if (count < CP_MASK) {
      ++window[first];
      window[index] = TAKEN | LAST | kept | (uint32_t)count;
      return;
    }
  }
  window[index] = TAKEN | kept | 1u;
}

/* ----------------------------------------------------------------------- */
/* Lookup                                                                  */
/* ----------------------------------------------------------------------- */

static bool find_child(const Half * half, const GUNI_CollationTable * table,
    const GuniCollNode * node, uint32_t cp, GuniCollNode * child) {
  uint32_t low = 0;
  uint32_t high = node->child_count;
  while (low < high) {
    uint32_t middle = low + (high - low) / 2;
    *child = guni_coll_node(table, node->first_child + middle);
    ++*half->spent;
    if (child->cp == cp) {
      return true;
    }
    if (child->cp < cp) {
      low = middle + 1;
    }
    else {
      high = middle;
    }
  }
  return false;
}

/** The first mark in the run after @p index whose class is @p least or more. */
static size_t next_class(const Half * half, size_t index, unsigned least) {
  const GUNI_CollationSide * side = half->side;
  if (index >= side->long_start && index < side->long_end) {
    size_t low = index;
    size_t high = side->long_end;
    while (low < high) {
      size_t middle = low + (high - low) / 2;
      ++*half->spent;
      if (class_of(half->window[middle]) < least) {
        low = middle + 1;
      }
      else {
        high = middle;
      }
    }
    return low;
  }
  while (index < side->ready) {
    uint8_t combining = class_of(half->window[index]);
    if (combining == 0 || combining >= least) {
      break;
    }
    ++*half->spent;
    ++index;
  }
  return index;
}

/** The least class of a child of @p node that is over @p over; 256 if none. */
static unsigned child_class(const Half * half,
    const GUNI_CollationTable * table, const GuniCollNode * node,
    unsigned over) {
  if (node->child_count > 16) {
    return over + 1;
  }
  unsigned least = 256;
  for (uint32_t index = 0; index < node->child_count; ++index) {
    unsigned combining = guni_combining_class(
        guni_coll_node(table, node->first_child + index).cp);
    if (combining > over && combining < least) {
      least = combining;
    }
  }
  *half->spent += node->child_count;
  return least;
}

/**
 * UTS #10 S2.1: the longest match of a contraction tree at the head.
 *
 * On GOT, @p value is its value and the head is past what was contiguous.
 * Nothing is changed otherwise.
 */
static Outcome match_contraction(Half * half,
    const GUNI_CollationTable * table, uint32_t root, uint32_t * value) {
  GUNI_CollationSide * side = half->side;
  GuniCollNode node = guni_coll_node(table, root);
  GuniCollNode best = node;
  bool found = (node.value & GUNI_COLL_TAG_MASK) != GUNI_COLL_NONE;
  size_t end = side->head + 1;
  size_t index = end;
  while (node.child_count != 0) {
    index = skip_taken(half, index);
    Outcome seen = visible(half, index);
    if (seen == MORE) {
      return MORE;
    }
    GuniCollNode child;
    if (seen == NOTHING
        || !find_child(half, table, &node, half->window[index] & CP_MASK,
            &child)) {
      break;
    }
    if (index >= side->ready) {
      return MORE;
    }
    node = child;
    ++index;
    if ((node.value & GUNI_COLL_TAG_MASK) != GUNI_COLL_NONE) {
      found = true;
      best = node;
      end = index;
    }
  }
  if (!found) {
    return NOTHING;
  }

  /* S2.1.1 to S2.1.3: marks that nothing blocks. The run is final, or it
   * would not be before `ready`. A mark that does not match blocks the rest of
   * its class and no other. */
  index = end;
  while (best.child_count != 0) {
    index = skip_taken(half, index);
    if (index >= side->ready || class_of(half->window[index]) == 0) {
      break;
    }
    GuniCollNode child;
    unsigned combining = class_of(half->window[index]);
    if (find_child(half, table, &best, half->window[index] & CP_MASK, &child)
        && (child.value & GUNI_COLL_TAG_MASK) != GUNI_COLL_NONE) {
      best = child;
      take(half, index);
      ++index;
      continue;
    }
    unsigned least = child_class(half, table, &best, combining);
    if (least > 255) {
      break;
    }
    index = next_class(half, index, least);
  }
  side->head = end;
  *value = best.value;
  return GOT;
}

/** Take a value that is not a tree as the current mapping. */
static void take_value(Half * half, const GUNI_CollationTable * table,
    uint32_t value, uint32_t cp) {
  GUNI_CollationSide * side = half->side;
  side->elements = 1;
  side->next_element = UINT32_MAX;
  switch (value & GUNI_COLL_TAG_MASK) {
    case GUNI_COLL_PRIMARY:
      side->element = ((uint64_t)(value & ~UINT32_C(15)) << 32)
          | GUNI_COLL_COMMON;
      break;
    case GUNI_COLL_CES:
      side->from_base = table != half->collator->table;
      side->next_element = value >> 9;
      side->elements = (value >> 4) & 31u;
      break;
    case GUNI_COLL_SEPARATOR:
      side->element = GUNI_COLL_SEPARATOR_CE;
      break;
    default:
      side->element =
          ((uint64_t)guni_coll_implicit(half->collator->table, cp) << 32)
          | GUNI_COLL_COMMON;
      break;
  }
}

/** Find the mapping of what is at the head, and move past it. */
static Outcome look_up(Half * half) {
  GUNI_CollationSide * side = half->side;
  side->head = skip_taken(half, side->head);
  if (side->head >= side->ready) {
    return side->ended ? NOTHING : MORE;
  }
  uint32_t cp = half->window[side->head] & CP_MASK;
  if (half->collator->numeric && digit_value(cp) >= 0) {
    side->numeric = NUMBER_ZEROS;
    return GOT;
  }
  ++*half->spent;
  const GUNI_CollationTable * table = half->collator->table;
  uint32_t value = guni_coll_value(table, cp);
  if ((value & GUNI_COLL_TAG_MASK) == GUNI_COLL_INHERIT
      && table->base != NULL) {
    table = table->base;
    value = guni_coll_value(table, cp);
  }
  unsigned tag = value & GUNI_COLL_TAG_MASK;
  if (tag == GUNI_COLL_PREFIX) {
    /* The values of the prefixes that match, shortest first. */
    uint32_t values[GUNI_COLL_MAX_PREFIX + 1];
    size_t count = 0;
    GuniCollNode node = guni_coll_node(table, value >> 4);
    values[count++] = node.value;
    for (size_t index = side->head; index > 0; --index) {
      uint32_t before = half->window[index - 1];
      GuniCollNode child;
      if ((before & TAKEN) != 0
          || !find_child(half, table, &node, before & CP_MASK, &child)) {
        break;
      }
      node = child;
      if ((node.value & GUNI_COLL_TAG_MASK) != GUNI_COLL_NONE) {
        values[count++] = node.value;
      }
    }
    while (count > 0) {
      value = values[--count];
      if ((value & GUNI_COLL_TAG_MASK) != GUNI_COLL_CONTRACTION) {
        ++side->head;
        take_value(half, table, value, cp);
        return GOT;
      }
      Outcome matched = match_contraction(half, table, value >> 4, &value);
      if (matched == GOT) {
        take_value(half, table, value, cp);
      }
      if (matched != NOTHING) {
        return matched;
      }
    }
    return NOTHING; /* Not reached: the root of a prefix tree answers. */
  }
  if (tag == GUNI_COLL_CONTRACTION) {
    Outcome matched = match_contraction(half, table, value >> 4, &value);
    if (matched == GOT) {
      take_value(half, table, value, cp);
    }
    return matched;
  }
  ++side->head;
  take_value(half, table, value, cp);
  return GOT;
}

/* ----------------------------------------------------------------------- */
/* Weights                                                                 */
/* ----------------------------------------------------------------------- */

/** The weight of one element at one level; 0 when it is ignorable there. */
static uint32_t weigh(Half * half, uint8_t level, uint64_t element) {
  const GUNI_Collator * collator = half->collator;
  uint32_t primary = (uint32_t)(element >> 32);
  uint32_t secondary = (uint32_t)(element >> 16) & 0xFFFFu;
  uint32_t tertiary = (uint32_t)(element >> 2) & 0xFFFu;
  if (primary == 1) {
    half->side->after_variable = false;
    return 1;
  }
  if (collator->shifted) {
    if (primary != 0) {
      half->side->after_variable = primary < collator->variable_limit;
      if (half->side->after_variable) {
        return level == LEVEL_QUATERNARY ? reordered(collator, primary) : 0;
      }
    }
    else if (half->side->after_variable) {
      return 0;
    }
  }
  /* UTS #35 Part 5, "Compute Modified Collation Elements". 1 is left for the
   * separator. */
  uint32_t cased = (uint32_t)(element >> 14) & 3u;
  cased = collator->case_first == GUNI_COLLATION_CASE_FIRST_UPPER
      ? 4 - cased
      : 2 + cased;
  switch (level) {
    case LEVEL_PRIMARY:
      return primary == 0 ? 0 : reordered(collator, primary);
    case LEVEL_SECONDARY:
      return secondary;
    case LEVEL_CASE:
      return secondary == 0
              || (primary == 0 && collator->strength == GUNI_COLLATION_PRIMARY)
          ? 0
          : cased;
    case LEVEL_TERTIARY:
      if (tertiary == 0 || collator->case_level
          || collator->case_first == GUNI_COLLATION_CASE_FIRST_OFF) {
        return tertiary;
      }
      return ((secondary == 0 ? 4 : cased) << 12) | tertiary;
    default:
      return tertiary == 0 ? 0
                           : 0xFFFFFFF0u + (uint32_t)(element & 3u);
  }
}

/** The weight of the first, or another, element of a number. */
static uint32_t weigh_number(Half * half, uint8_t level, bool lead,
    uint32_t primary) {
  if (level != LEVEL_PRIMARY || lead) {
    return weigh(half, level,
        ((uint64_t)half->collator->table->numeric_primary << 32)
            + (lead ? (uint64_t)primary << 32 : 0) + GUNI_COLL_COMMON);
  }
  return primary + 2; /* Compared only with others in the same place. */
}

/**
 * One step of a number: UTS #35 Part 5, `kn`.
 *
 * The weights are how many digits there are, leading zeros aside, and then the
 * digits in nines. A number of 255 digits or more gives the count in weights
 * of its own, so there is no length past which the order changes.
 */
static Outcome number(Half * half, uint8_t level) {
  GUNI_CollationSide * side = half->side;
  ++*half->spent;
  switch (side->numeric) {
    case NUMBER_ZEROS: {
      if (side->head >= side->ready) {
        return MORE;
      }
      if (digit_value(half->window[side->head] & CP_MASK) == 0) {
        Outcome seen = visible(half, side->head + 1);
        if (seen == MORE) {
          return MORE;
        }
        if (seen == GOT
            && digit_value(half->window[side->head + 1] & CP_MASK) >= 0) {
          ++side->head;
          return GOT;
        }
      }
      side->digits = 0;
      side->scan = side->position;
      side->numeric = NUMBER_COUNT;
      return GOT;
    }
    case NUMBER_COUNT: {
      /* What is held, and then what is not read yet: a digit is its own NFD
       * form, and nothing else's begins with one. */
      size_t index = side->head + side->digits;
      if (index < side->tail) {
        if (digit_value(half->window[index] & CP_MASK) >= 0) {
          ++side->digits;
          return GOT;
        }
      }
      else if (side->scan < side->limit) {
        uint32_t cp = 0;
        bool present = true;
        size_t units = read_character(half->stream->encoding, half->text,
            side->scan, side->limit, &cp, &present);
        *half->spent += units;
        if (!present || digit_value(cp) >= 0) {
          side->scan += units;
          side->digits += present ? 1 : 0;
          return GOT;
        }
      }
      side->numeric = NUMBER_LEAD;
      return GOT;
    }
    case NUMBER_LEAD: {
      size_t lead = side->digits < 255 ? side->digits : 255;
      side->numeric = lead < 255 ? NUMBER_PACK : NUMBER_HIGH;
      side->number = 0;
      side->gathered = 0;
      side->weight = weigh_number(half, level, true, (uint32_t)lead);
      break;
    }
    case NUMBER_HIGH:
      side->numeric = NUMBER_LOW;
      side->weight = weigh_number(half, level, false,
          (uint32_t)((uint64_t)side->digits >> 31));
      break;
    case NUMBER_LOW:
      side->numeric = NUMBER_PACK;
      side->weight = weigh_number(half, level, false,
          (uint32_t)((uint64_t)side->digits & 0x7FFFFFFFu));
      break;
    default:
      if (side->digits != 0 && side->gathered < 9) {
        if (side->head >= side->ready) {
          return MORE;
        }
        side->number = side->number * 10
            + (uint32_t)digit_value(half->window[side->head] & CP_MASK);
        ++side->head;
        --side->digits;
        ++side->gathered;
        return GOT;
      }
      side->weight = weigh_number(half, level, false, side->number);
      side->number = 0;
      side->gathered = 0;
      if (side->digits == 0) {
        side->numeric = NUMBER_NONE;
      }
      break;
  }
  side->have_weight = side->weight != 0;
  return GOT;
}

/**
 * Work towards the next weight of a string at a level. GOT may be only
 * progress: `have_weight` says whether there is one, and it is 0 at the end.
 */
static Outcome next_weight(Half * half, uint8_t level) {
  GUNI_CollationSide * side = half->side;
  Outcome outcome = GOT;
  if (side->numeric != NUMBER_NONE) {
    outcome = number(half, level);
  }
  else if (level == LEVEL_IDENTICAL) {
    if (side->head < side->ready) {
      uint32_t cp = half->window[side->head++] & CP_MASK;
      ++*half->spent;
      side->weight = cp == 0xFFFEu
              && (guni_coll_value(half->collator->table->base != NULL
                          ? half->collator->table->base
                          : half->collator->table,
                      cp)
                     & GUNI_COLL_TAG_MASK)
                  == GUNI_COLL_SEPARATOR
          ? 1
          : cp + 2;
      side->have_weight = true;
      return GOT;
    }
    outcome = side->ended ? NOTHING : MORE;
  }
  else if (side->elements != 0) {
    --side->elements;
    ++*half->spent;
    uint64_t element = side->element;
    if (side->next_element != UINT32_MAX) {
      const GUNI_CollationTable * table = half->collator->table;
      if (side->from_base) {
        table = table->base;
      }
      element = guni_coll_get64(table->section[GUNI_COLL_ELEMENTS]
          + 8 * (size_t)side->next_element++);
    }
    side->weight = weigh(half, level, element);
    side->have_weight = side->weight != 0;
    return GOT;
  }
  else {
    outcome = look_up(half);
  }
  if (outcome == MORE) {
    return extend(half);
  }
  if (outcome == NOTHING) {
    side->weight = 0;
    side->have_weight = true;
    return GOT;
  }
  return outcome;
}

/* ----------------------------------------------------------------------- */
/* The comparison                                                          */
/* ----------------------------------------------------------------------- */

static bool level_used(const GUNI_Collator * collator, uint8_t level) {
  switch (level) {
    case LEVEL_PRIMARY:
      return true;
    case LEVEL_SECONDARY:
      return collator->strength >= GUNI_COLLATION_SECONDARY;
    case LEVEL_CASE:
      return collator->case_level;
    case LEVEL_TERTIARY:
      return collator->strength >= GUNI_COLLATION_TERTIARY;
    case LEVEL_QUATERNARY:
      return collator->strength >= GUNI_COLLATION_QUATERNARY
          && (collator->shifted || collator->table->has_quaternary);
    default:
      return collator->strength == GUNI_COLLATION_IDENTICAL;
  }
}

static uint32_t unit_at(uint8_t encoding, const void * text, size_t index) {
  return encoding == UTF16 ? ((const uint16_t *)text)[index]
                           : ((const uint8_t *)text)[index];
}

/** Whether a string may be read from @p position without what is before it. */
static bool may_start(const Half * half, size_t length, size_t position) {
  if (position >= length) {
    return true;
  }
  uint8_t encoding = half->stream->encoding;
  uint32_t unit = unit_at(encoding, half->text, position);
  if (encoding == UTF16
          ? (unit & 0xFC00u) == 0xDC00u && position > 0
              && (unit_at(encoding, half->text, position - 1) & 0xFC00u)
                  == 0xD800u
          : (unit & 0xC0u) == 0x80u) {
    return false;
  }
  uint32_t cp = 0;
  bool present = true;
  read_character(encoding, half->text, position, length, &cp, &present);
  uint32_t parts[GUNI_NORM_MAX_EXPANSION_NFKD];
  if (!present) {
    return false;
  }
  guni_norm_decompose_into(cp, false, parts);
  cp = parts[0];
  const GUNI_CollationTable * table = half->collator->table;
  if (guni_combining_class(cp) != 0 || guni_coll_unsafe(table, cp)
      || (half->collator->numeric && digit_value(cp) >= 0)) {
    return false;
  }
  if (!half->collator->shifted) {
    return true;
  }
  /* Ignorable after a variable character is not the same as after another. */
  uint32_t value = guni_coll_value(table, cp);
  if ((value & GUNI_COLL_TAG_MASK) == GUNI_COLL_INHERIT
      && table->base != NULL) {
    table = table->base;
    value = guni_coll_value(table, cp);
  }
  switch (value & GUNI_COLL_TAG_MASK) {
    case GUNI_COLL_CES:
      return ((value >> 4) & 31u) != 0
          && guni_coll_get32(table->section[GUNI_COLL_ELEMENTS]
                 + 8 * (size_t)(value >> 9) + 4)
              != 0;
    case GUNI_COLL_CONTRACTION:
    case GUNI_COLL_PREFIX:
      return false;
    default:
      return true;
  }
}

static void decide(GUNI_CollationStream * stream, int order) {
  stream->order = order;
  stream->done = true;
}

/** Find the end of the segment of a string that starts at `segment`. */
static bool segment_more(Half * half, size_t length) {
  GUNI_CollationSide * side = half->side;
  if (side->position < length) {
    uint32_t cp = 0;
    bool present = true;
    size_t units = read_character(half->stream->encoding, half->text,
        side->position, length, &cp, &present);
    *half->spent += units;
    const GUNI_CollationTable * table = half->collator->table;
    if (!present || cp != 0xFFFEu
        || (guni_coll_value(table->base != NULL ? table->base : table, cp)
               & GUNI_COLL_TAG_MASK)
            != GUNI_COLL_SEPARATOR) {
      side->position += units;
      return true;
    }
  }
  side->limit = side->position;
  return false;
}

/**
 * The secondary level from the end, `kb`, forwards.
 *
 * Between separators, what decides is the last difference when the two rows of
 * weights are lined up at their ends; if there is none the longer row is the
 * greater. So each row is counted, the longer one's lead is dropped, and the
 * last difference is remembered. Nothing has to be stored.
 */
static Outcome backward(GUNI_CollationStream * stream, Half * halves,
    size_t max_work, const size_t * spent) {
  while (*spent < max_work && stream->phase != PHASE_LEVEL) {
    if (stream->phase == PHASE_SEGMENT) {
      if (!segment_more(&halves[0], stream->length[0])
          && !segment_more(&halves[1], stream->length[1])) {
        for (size_t which = 0; which < 2; ++which) {
          restart(&stream->side[which], stream->segment[which],
              stream->side[which].limit);
          stream->weights[which] = 0;
        }
        stream->phase = PHASE_COUNT;
      }
      continue;
    }
    if (stream->phase == PHASE_COUNT) {
      size_t which = stream->side[0].have_weight ? 1 : 0;
      GUNI_CollationSide * side = &stream->side[which];
      Outcome outcome = next_weight(&halves[which], LEVEL_SECONDARY);
      if (outcome != GOT) {
        return outcome;
      }
      if (side->have_weight && side->weight != 0) {
        ++stream->weights[which];
        side->have_weight = false;
      }
      else if (side->have_weight && which == 1) {
        for (size_t index = 0; index < 2; ++index) {
          restart(&stream->side[index], stream->segment[index],
              stream->side[index].limit);
        }
        stream->difference = 0;
        stream->longer = 0;
        stream->phase = PHASE_WALK;
      }
      continue;
    }
    size_t which = stream->side[0].have_weight ? 1 : 0;
    if (!stream->side[which].have_weight) {
      Outcome outcome = next_weight(&halves[which], LEVEL_SECONDARY);
      if (outcome != GOT) {
        return outcome;
      }
      /* `weights` counts down to where both have as many left. */
      if (stream->side[which].have_weight && stream->side[which].weight != 0
          && stream->weights[which] > stream->weights[1 - which]) {
        --stream->weights[which];
        stream->side[which].have_weight = false;
        stream->longer = which == 0 ? 1 : -1;
      }
      continue;
    }
    uint32_t weight_a = stream->side[0].weight;
    uint32_t weight_b = stream->side[1].weight;
    if (weight_a != 0) {
      if (weight_a != weight_b) {
        stream->difference = weight_a < weight_b ? -1 : 1;
      }
      stream->side[0].have_weight = false;
      stream->side[1].have_weight = false;
      continue;
    }
    if (stream->difference != 0) {
      decide(stream, stream->difference);
      return GOT;
    }
    if (stream->longer != 0) {
      decide(stream, stream->longer);
      return GOT;
    }
    bool more_a = stream->side[0].limit < stream->length[0];
    bool more_b = stream->side[1].limit < stream->length[1];
    if (!more_a || !more_b) {
      if (more_a != more_b) {
        decide(stream, more_a ? 1 : -1);
      }
      else {
        ++stream->level;
        stream->phase = PHASE_LEVEL;
      }
      return GOT;
    }
    size_t separator = stream->encoding == UTF16 ? 1 : 3;
    for (size_t index = 0; index < 2; ++index) {
      stream->segment[index] = stream->side[index].limit + separator;
      restart(&stream->side[index], stream->segment[index],
          stream->length[index]);
    }
    stream->phase = PHASE_SEGMENT;
  }
  return GOT;
}

static GUNI_Result step(GUNI_CollationStream * stream,
    const GUNI_Collator * collator, const void * a, const void * b,
    uint32_t * work, size_t work_cap, size_t max_work) {
  size_t spent = 0;
  size_t cap = work_cap / 2;
  size_t old_cap = stream->work_cap / 2;
  if (cap != old_cap) {
    memmove(work + cap, work + old_cap, old_cap * sizeof(uint32_t));
  }
  stream->work_cap = work_cap;
  stream->work_needed = 0;
  Half halves[2] = {
      {stream, &stream->side[0], collator, a, work, cap, &spent},
      {stream, &stream->side[1], collator, b, cap != 0 ? work + cap : work,
          cap, &spent},
  };
  Outcome outcome = GOT;
  while (spent < max_work && !stream->done && outcome == GOT) {
    if (stream->phase == PHASE_SKIP) {
      size_t shorter = stream->length[0] < stream->length[1]
          ? stream->length[0]
          : stream->length[1];
      while (stream->start < shorter && spent < max_work
          && unit_at(stream->encoding, a, stream->start)
              == unit_at(stream->encoding, b, stream->start)) {
        ++stream->start;
        ++spent;
      }
      if (stream->start == shorter && shorter == stream->length[0]
          && shorter == stream->length[1]) {
        decide(stream, 0);
      }
      else if (spent < max_work) {
        stream->phase = PHASE_BACK;
      }
    }
    else if (stream->phase == PHASE_BACK) {
      spent += 4;
      if (stream->start == 0
          || (may_start(&halves[0], stream->length[0], stream->start)
              && may_start(&halves[1], stream->length[1], stream->start))) {
        stream->phase = PHASE_LEVEL;
      }
      else {
        --stream->start;
      }
    }
    else if (stream->phase == PHASE_LEVEL) {
      ++spent;
      if (stream->level == LEVEL_COUNT) {
        decide(stream, 0);
      }
      else if (!level_used(collator, stream->level)) {
        ++stream->level;
      }
      else if (stream->level == LEVEL_SECONDARY && collator->backward) {
        for (size_t which = 0; which < 2; ++which) {
          stream->segment[which] = 0;
          restart(&stream->side[which], 0, stream->length[which]);
        }
        stream->phase = PHASE_SEGMENT;
      }
      else {
        for (size_t which = 0; which < 2; ++which) {
          restart(&stream->side[which], stream->start, stream->length[which]);
        }
        stream->phase = PHASE_WEIGHTS;
      }
    }
    else if (stream->phase == PHASE_WEIGHTS) {
      GUNI_CollationSide * side = stream->side;
      if (!side[0].have_weight) {
        outcome = next_weight(&halves[0], stream->level);
      }
      else if (!side[1].have_weight) {
        outcome = next_weight(&halves[1], stream->level);
      }
      else if (side[0].weight != side[1].weight) {
        decide(stream, side[0].weight < side[1].weight ? -1 : 1);
      }
      else if (side[0].weight == 0) {
        ++stream->level;
        stream->phase = PHASE_LEVEL;
      }
      else {
        side[0].have_weight = false;
        side[1].have_weight = false;
      }
    }
    else {
      outcome = backward(stream, halves, max_work, &spent);
    }
  }
  stream->work = spent;
  if (outcome == LARGER) {
    size_t needed = stream->work_needed;
    needed = needed < 64 ? 64 : needed;
    needed = needed < cap * 2 ? cap * 2 : needed;
    stream->work_needed = needed * 2;
    return GUNI_ERR_LIMIT;
  }
  return GUNI_OK;
}

static GUNI_Result begin(GUNI_CollationStream * stream, size_t a_len,
    size_t b_len, size_t unit, uint8_t encoding, const GUNI_Limits * limits) {
  GUNI_Limits storage;
  if (limits == NULL) {
    guni_limits_default(&storage);
    limits = &storage;
  }
  if (a_len > limits->max_text_bytes / unit
      || b_len > limits->max_text_bytes / unit) {
    return GUNI_ERR_LIMIT;
  }
  /* All but the counts, which are cleared when a long run needs them. */
  memset(stream, 0, offsetof(GUNI_CollationStream, counts));
  stream->length[0] = a_len;
  stream->length[1] = b_len;
  stream->encoding = encoding;
  return GUNI_OK;
}

GUNI_Result guni_collation_stream_init(GUNI_CollationStream * stream,
    size_t a_len, size_t b_len, const GUNI_Limits * limits) {
  if (stream == NULL) {
    return GUNI_ERR_INVALID;
  }
  return begin(stream, a_len, b_len, sizeof(uint16_t), UTF16, limits);
}

GUNI_Result guni_collation_stream_step(GUNI_CollationStream * stream,
    const GUNI_Collator * collator, const uint16_t * a, const uint16_t * b,
    uint32_t * work, size_t work_cap, size_t max_work) {
  if (stream == NULL || collator == NULL || max_work == 0
      || (a == NULL && stream->length[0] != 0)
      || (b == NULL && stream->length[1] != 0)
      || (work == NULL && work_cap != 0) || work_cap < stream->work_cap) {
    return GUNI_ERR_INVALID;
  }
  return step(stream, collator, a, b, work, work_cap, max_work);
}

/** Run a comparison to its end, with a larger buffer when it asks. */
static GUNI_Result drive(GUNI_CollationStream * stream,
    const GUNI_Collator * collator, const void * a, const void * b,
    const GUNI_Allocator * allocator, int * order) {
  const GUNI_Allocator * active =
      allocator != NULL ? allocator : guni_allocator_default();
  uint32_t stack[STACK_WORK];
  uint32_t * work = stack;
  size_t work_cap = STACK_WORK;
  GUNI_Result result = GUNI_OK;
  while (!stream->done) {
    result = step(stream, collator, a, b, work, work_cap, SIZE_MAX);
    if (result != GUNI_ERR_LIMIT) {
      continue;
    }
    size_t wanted = stream->work_needed;
    uint32_t * larger = wanted <= SIZE_MAX / sizeof(uint32_t)
        ? (uint32_t *)active->malloc_fn(active->ctx, wanted * sizeof(uint32_t))
        : NULL;
    if (larger == NULL) {
      result = GUNI_ERR_OOM;
      break;
    }
    memcpy(larger, work, work_cap * sizeof(uint32_t));
    if (work != stack) {
      active->free_fn(active->ctx, work);
    }
    work = larger;
    work_cap = wanted;
    result = GUNI_OK;
  }
  if (work != stack) {
    active->free_fn(active->ctx, work);
  }
  if (result == GUNI_OK) {
    *order = stream->order;
  }
  return result;
}

GUNI_Result guni_collate_utf16(const GUNI_Collator * collator,
    const uint16_t * a, size_t a_len, const uint16_t * b, size_t b_len,
    const GUNI_Limits * limits, const GUNI_Allocator * allocator,
    int * order) {
  if (order == NULL) {
    return GUNI_ERR_INVALID;
  }
  *order = 0;
  if (collator == NULL || (a == NULL && a_len != 0)
      || (b == NULL && b_len != 0)) {
    return GUNI_ERR_INVALID;
  }
  GUNI_CollationStream stream;
  GUNI_Result result =
      begin(&stream, a_len, b_len, sizeof(uint16_t), UTF16, limits);
  return result != GUNI_OK
      ? result
      : drive(&stream, collator, a, b, allocator, order);
}

GUNI_Result guni_collate_utf8(const GUNI_Collator * collator, const char * a,
    size_t a_len, const char * b, size_t b_len, GUNI_Invalid policy,
    const GUNI_Limits * limits, const GUNI_Allocator * allocator,
    int * order) {
  if (order == NULL) {
    return GUNI_ERR_INVALID;
  }
  *order = 0;
  if (collator == NULL || (a == NULL && a_len != 0)
      || (b == NULL && b_len != 0) || (unsigned)policy > GUNI_INVALID_SKIP) {
    return GUNI_ERR_INVALID;
  }
  GUNI_CollationStream stream;
  GUNI_Result result = begin(&stream, a_len, b_len, 1,
      policy == GUNI_INVALID_SKIP ? UTF8_SKIP : UTF8_REPLACE, limits);
  if (result != GUNI_OK) {
    return result;
  }
  if (policy == GUNI_INVALID_REFUSE
      && (guni_utf8_validate(a, a_len, NULL) != GUNI_OK
          || guni_utf8_validate(b, b_len, NULL) != GUNI_OK)) {
    return GUNI_ERR_INVALID;
  }
  return drive(&stream, collator, a, b, allocator, order);
}
