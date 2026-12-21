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
 * Opening a collation table, and resolving settings against it.
 *
 * The opener is the only part of the library that reads a table it does not
 * trust. It is one pass over each section, needs no memory, and leaves nothing
 * for the comparison to check: that is what lets the comparison index without
 * looking (documentation/collation-table.md, "What is checked").
 */

#include "collate_internal.h"
#include <ghoti.io/unicode/char.h>
#include <string.h>
#include "../norm/norm_internal.h"

static const uint8_t element_size[GUNI_COLL_SECTIONS] = {
    2, 2, 4, 8, GUNI_COLL_NODE_SIZE, 16, 12, 4};

/** Settings with every byte outside its enumeration refused. */
static bool settings_ok(const GUNI_CollationOptions * options) {
  return options->strength >= GUNI_COLLATION_PRIMARY
      && options->strength <= GUNI_COLLATION_IDENTICAL
      && (unsigned)options->alternate <= GUNI_COLLATION_SHIFTED
      && (unsigned)options->max_variable <= GUNI_COLLATION_MAX_CURRENCY
      && (unsigned)options->case_first <= GUNI_COLLATION_CASE_FIRST_UPPER;
}

static void read_settings(const GUNI_CollationTable * table,
    GUNI_CollationOptions * options) {
  const uint8_t * at = table->bytes + 40;
  memset(options, 0, sizeof(*options));
  options->strength = (GUNI_CollationStrength)at[0];
  options->alternate = (GUNI_CollationAlternate)at[1];
  options->max_variable = (GUNI_CollationMaxVariable)at[2];
  options->case_first = (GUNI_CollationCaseFirst)at[3];
  options->case_level = at[4] != 0;
  options->backward_secondary = at[5] != 0;
  options->numeric = at[6] != 0;
}

bool guni_coll_unsafe(const GUNI_CollationTable * table, uint32_t cp) {
  return (guni_coll_value(table, cp) & GUNI_COLL_UNSAFE) != 0
      || (table->base != NULL
          && (guni_coll_value(table->base, cp) & GUNI_COLL_UNSAFE) != 0);
}

uint32_t guni_coll_implicit(const GUNI_CollationTable * table, uint32_t cp) {
  if (table->base != NULL) {
    table = table->base;
  }
  const uint8_t * entries = table->section[GUNI_COLL_IMPLICIT];
  size_t low = 0;
  size_t high = table->count[GUNI_COLL_IMPLICIT];
  while (high - low > 1) {
    size_t middle = low + (high - low) / 2;
    if (guni_coll_get32(entries + 16 * middle) <= cp) {
      low = middle;
    }
    else {
      high = middle;
    }
  }
  const uint8_t * entry = entries + 16 * low;
  return guni_coll_get32(entry + 8)
      + (cp - guni_coll_get32(entry)) * guni_coll_get32(entry + 12);
}

/** Find the sections, and check that they are inside the table and in order. */
static bool find_sections(GUNI_CollationTable * table, size_t size) {
  size_t end = GUNI_COLL_HEADER_SIZE;
  for (size_t index = 0; index < GUNI_COLL_SECTIONS; ++index) {
    size_t offset = guni_coll_get32(table->bytes + 56 + 8 * index);
    size_t count = guni_coll_get32(table->bytes + 60 + 8 * index);
    if (offset < end || offset > size
        || count > (size - offset) / element_size[index]) {
      return false;
    }
    table->section[index] = table->bytes + offset;
    table->count[index] = (uint32_t)count;
    end = offset + count * element_size[index];
  }
  return true;
}

/** Whether a value's tag is one of @p tags, and what it refers to exists. */
static bool value_ok(const GUNI_CollationTable * table, uint32_t value,
    unsigned tags) {
  uint32_t operand = value >> 4;
  unsigned tag = value & GUNI_COLL_TAG_MASK;
  if (((tags >> tag) & 1u) == 0) {
    return false;
  }
  switch (tag) {
    case GUNI_COLL_PRIMARY:
      return operand != 0;
    case GUNI_COLL_CES:
      return (operand >> 5) + (operand & 31u)
          <= table->count[GUNI_COLL_ELEMENTS];
    case GUNI_COLL_CONTRACTION:
    case GUNI_COLL_PREFIX: {
      if (operand >= table->count[GUNI_COLL_NODES]) {
        return false;
      }
      GuniCollNode node = guni_coll_node(table, operand);
      return node.depth == 1
          && node.kind == (tag == GUNI_COLL_PREFIX ? 1 : 0);
    }
    default:
      return operand == 0;
  }
}

/** Whether a value always has an answer: a contraction whose root has one. */
static bool value_answers(const GUNI_CollationTable * table, uint32_t value) {
  unsigned tag = value & GUNI_COLL_TAG_MASK;
  if (tag == GUNI_COLL_CONTRACTION || tag == GUNI_COLL_PREFIX) {
    value = guni_coll_node(table, value >> 4).value;
    tag = value & GUNI_COLL_TAG_MASK;
    if (tag == GUNI_COLL_CONTRACTION) {
      value = guni_coll_node(table, value >> 4).value;
      tag = value & GUNI_COLL_TAG_MASK;
    }
  }
  return tag != GUNI_COLL_NONE;
}

#define TAG(name) (1u << GUNI_COLL_##name)

static bool stages_ok(const GUNI_CollationTable * table) {
  uint32_t count2 = table->count[GUNI_COLL_STAGE2];
  uint32_t count3 = table->count[GUNI_COLL_STAGE3];
  if (table->count[GUNI_COLL_STAGE1] != 272 || count2 % 64 != 0
      || count3 % 64 != 0) {
    return false;
  }
  for (size_t index = 0; index < 272; ++index) {
    if (guni_coll_get16(table->section[GUNI_COLL_STAGE1] + 2 * index)
        >= count2 / 64) {
      return false;
    }
  }
  for (size_t index = 0; index < count2; ++index) {
    if (guni_coll_get16(table->section[GUNI_COLL_STAGE2] + 2 * index)
        >= count3 / 64) {
      return false;
    }
  }
  return true;
}

/** After nodes_ok(): the values refer to nodes. */
static bool values_ok(const GUNI_CollationTable * table) {
  unsigned tags = TAG(INHERIT) | TAG(PRIMARY) | TAG(CES) | TAG(CONTRACTION)
      | TAG(PREFIX) | TAG(SEPARATOR);
  for (size_t index = 0; index < table->count[GUNI_COLL_STAGE3]; ++index) {
    uint32_t value =
        guni_coll_get32(table->section[GUNI_COLL_STAGE3] + 4 * index);
    if (!value_ok(table, value, tags) || !value_answers(table, value)
        || ((value & GUNI_COLL_TAG_MASK) == GUNI_COLL_PREFIX
            && (value & GUNI_COLL_UNSAFE) == 0)) {
      return false;
    }
  }
  return true;
}

/** The weights of each element, and the bounds UTS #10 WF2 is about. */
static bool elements_ok(GUNI_CollationTable * table) {
  uint32_t * bounds = table->weight_bounds;
  bounds[0] = GUNI_COLL_COMMON_SECONDARY; /* most, with a primary */
  bounds[1] = UINT32_MAX;                 /* least, without one */
  bounds[2] = GUNI_COLL_COMMON_TERTIARY;  /* most, with a secondary */
  bounds[3] = UINT32_MAX;                 /* least, without one */
  if (table->base != NULL) {
    memcpy(bounds, table->base->weight_bounds, sizeof(table->weight_bounds));
    table->has_quaternary = table->base->has_quaternary;
  }
  for (size_t index = 0; index < table->count[GUNI_COLL_ELEMENTS]; ++index) {
    uint64_t element =
        guni_coll_get64(table->section[GUNI_COLL_ELEMENTS] + 8 * index);
    uint32_t primary = (uint32_t)(element >> 32);
    uint32_t secondary = (uint32_t)(element >> 16) & 0xFFFFu;
    uint32_t cased = (uint32_t)(element >> 14) & 3u;
    uint32_t tertiary = (uint32_t)(element >> 2) & 0xFFFu;
    if (primary == 1 || secondary == 1 || tertiary == 1 || cased == 3
        || (primary != 0 && secondary == 0)
        || (tertiary == 0 && (element & 0xFFFFFFFFu) != 0)) {
      return false;
    }
    if ((element & 3u) != 0) {
      table->has_quaternary = true;
    }
    if (primary != 0) {
      bounds[0] = secondary > bounds[0] ? secondary : bounds[0];
    }
    else if (secondary != 0) {
      bounds[1] = secondary < bounds[1] ? secondary : bounds[1];
    }
    if (secondary != 0) {
      bounds[2] = tertiary > bounds[2] ? tertiary : bounds[2];
    }
    else if (tertiary != 0) {
      bounds[3] = tertiary < bounds[3] ? tertiary : bounds[3];
    }
  }
  return bounds[0] < bounds[1] && bounds[2] < bounds[3];
}

/** Whether a character may be in a context at all. */
static bool context_character_ok(uint32_t cp) {
  uint32_t parts[GUNI_NORM_MAX_EXPANSION_NFKD];
  return cp <= GUNI_MAX_CODEPOINT && !guni_is_surrogate(cp)
      && (cp < 0xFFFDu || cp > 0xFFFFu)
      && guni_norm_decompose_into(cp, false, parts) == 1 && parts[0] == cp;
}

static bool nodes_ok(GUNI_CollationTable * table) {
  uint32_t count = table->count[GUNI_COLL_NODES];
  table->max_contraction = table->base != NULL
      ? table->base->max_contraction
      : 1;
  for (uint32_t index = 0; index < count; ++index) {
    GuniCollNode node = guni_coll_node(table, index);
    bool prefix = node.kind == 1;
    unsigned tags = TAG(INHERIT) | TAG(PRIMARY) | TAG(CES) | TAG(NONE)
        | (prefix ? TAG(CONTRACTION) : 0);
    if (node.kind > 1 || node.depth == 0
        || node.depth > (prefix ? GUNI_COLL_MAX_PREFIX + 1
                                : GUNI_COLL_MAX_DEPTH)
        || !context_character_ok(node.cp)
        || (node.value & GUNI_COLL_UNSAFE) != 0
        || !value_ok(table, node.value, tags)) {
      return false;
    }
    uint8_t combining = guni_combining_class(node.cp);
    if (prefix && node.depth > 1 && combining != 0
        && (node.value & GUNI_COLL_TAG_MASK) != GUNI_COLL_NONE) {
      return false; /* A prefix would begin with a mark. */
    }
    if (node.depth > 1
        && (!prefix || node.child_count != 0)
        && !guni_coll_unsafe(table, node.cp)) {
      return false;
    }
    if (!prefix && node.depth > table->max_contraction) {
      table->max_contraction = node.depth;
    }
    if (node.child_count == 0) {
      continue;
    }
    if (node.first_child <= index || node.first_child >= count
        || node.child_count > count - node.first_child) {
      return false;
    }
    uint32_t previous = 0;
    for (uint32_t child = 0; child < node.child_count; ++child) {
      GuniCollNode below = guni_coll_node(table, node.first_child + child);
      if (below.kind != node.kind || below.depth != node.depth + 1
          || (child != 0 && below.cp <= previous)
          || below.cp > GUNI_MAX_CODEPOINT) {
        return false;
      }
      previous = below.cp;
      uint8_t next = guni_combining_class(below.cp);
      if (next != 0 && combining != 0
          && (prefix ? node.depth > 1 : combining > next)) {
        return false;
      }
    }
  }
  return true;
}

static bool implicit_ok(const GUNI_CollationTable * table) {
  uint32_t next = 0;
  for (size_t index = 0; index < table->count[GUNI_COLL_IMPLICIT]; ++index) {
    const uint8_t * entry = table->section[GUNI_COLL_IMPLICIT] + 16 * index;
    uint32_t first = guni_coll_get32(entry);
    uint32_t last = guni_coll_get32(entry + 4);
    uint32_t primary = guni_coll_get32(entry + 8);
    uint32_t step = guni_coll_get32(entry + 12);
    if (first != next || last < first || last > GUNI_MAX_CODEPOINT
        || primary < 16 || step == 0
        || (uint64_t)primary + (uint64_t)(last - first) * step > UINT32_MAX) {
      return false;
    }
    next = last + 1;
  }
  return next == GUNI_MAX_CODEPOINT + 1u;
}

typedef struct {
  uint32_t code;
  uint32_t start;
  uint32_t limit;
} Group;

static Group group_at(const GUNI_CollationTable * table, size_t index) {
  const uint8_t * at = table->section[GUNI_COLL_GROUPS] + 12 * index;
  Group group = {
      guni_coll_get32(at), guni_coll_get32(at + 4), guni_coll_get32(at + 8)};
  return group;
}

static bool groups_ok(const GUNI_CollationTable * table) {
  size_t count = table->count[GUNI_COLL_GROUPS];
  if (count < GUNI_COLLATION_GROUP_DIGIT
      || count > GUNI_COLLATION_MAX_GROUPS) {
    return false;
  }
  for (size_t index = 0; index < count; ++index) {
    Group group = group_at(table, index);
    if (group.start < 16 || group.start >= group.limit
        || (index < GUNI_COLLATION_GROUP_DIGIT
                ? group.code != index + 1
                : group.code < GUNI_COLLATION_GROUP_OTHERS)
        || (group.code == GUNI_COLLATION_GROUP_OTHERS
            && index != count - 1)) {
      return false;
    }
    for (size_t before = 0; before < index; ++before) {
      if (group_at(table, before).code == group.code) {
        return false;
      }
    }
    if (index != 0) {
      Group previous = group_at(table, index - 1);
      bool alias = group.start == previous.start
          && group.limit == previous.limit
          && index >= GUNI_COLLATION_GROUP_DIGIT;
      if (!alias && group.start != previous.limit) {
        return false;
      }
    }
  }
  Group digits = group_at(table, GUNI_COLLATION_GROUP_DIGIT - 1);
  return table->numeric_primary >= digits.start
      && table->numeric_primary < digits.limit
      && digits.limit - table->numeric_primary >= 256;
}

/** Apply a reordering; false when it is not one. */
static bool resolve_reorder(const GUNI_CollationTable * table,
    const uint8_t * own, const uint32_t * codes, size_t count,
    GUNI_Collator * collator);

GUNI_Result guni_collation_table_open(GUNI_CollationTable * table,
    const void * bytes, size_t size, const GUNI_CollationTable * base) {
  if (table == NULL || bytes == NULL) {
    return GUNI_ERR_INVALID;
  }
  memset(table, 0, sizeof(*table));
  const uint8_t * at = (const uint8_t *)bytes;
  if (size < GUNI_COLL_HEADER_SIZE || memcmp(at, "GUNICOLL", 8) != 0) {
    return GUNI_ERR_FORMAT;
  }
  if (guni_coll_get32(at + 8) != GUNI_COLLATION_FORMAT_VERSION) {
    return GUNI_ERR_UNSUPPORTED;
  }
  if (guni_coll_get32(at + 12) != size) {
    return GUNI_ERR_CORRUPT;
  }
  if (guni_coll_get32(at + 16) != guni_ucd_version_number()) {
    return GUNI_ERR_UNSUPPORTED;
  }
  uint32_t tailoring = guni_coll_get32(at + 20);
  if (tailoring > 1 || (tailoring == 1) != (base != NULL)
      || (base != NULL && base->base != NULL)
      || guni_coll_get64(at + 24) == 0
      || guni_coll_get64(at + 32)
          != (base != NULL ? guni_coll_get64(base->bytes + 24) : 0)
      || guni_coll_get32(at + 52) != 0) {
    return GUNI_ERR_CORRUPT;
  }
  for (size_t index = 44; index < 48; ++index) {
    if (at[index] > (index == 47 ? 0 : 1)) {
      return GUNI_ERR_CORRUPT;
    }
  }
  table->bytes = at;
  table->base = base;
  table->numeric_primary = guni_coll_get32(at + 48);
  GUNI_CollationOptions options;
  read_settings(table, &options);
  if (!settings_ok(&options) || !find_sections(table, size)
      || !stages_ok(table) || !elements_ok(table) || !nodes_ok(table)
      || !values_ok(table)) {
    return GUNI_ERR_CORRUPT;
  }
  if (base != NULL) {
    if (table->numeric_primary != 0 || table->count[GUNI_COLL_IMPLICIT] != 0
        || table->count[GUNI_COLL_GROUPS] != 0) {
      return GUNI_ERR_CORRUPT;
    }
    table->numeric_primary = base->numeric_primary;
  }
  else if (!implicit_ok(table) || !groups_ok(table)) {
    return GUNI_ERR_CORRUPT;
  }
  GUNI_Collator scratch;
  if (!resolve_reorder(base != NULL ? base : table,
          table->section[GUNI_COLL_REORDER], NULL,
          table->count[GUNI_COLL_REORDER], &scratch)) {
    return GUNI_ERR_CORRUPT;
  }
  return GUNI_OK;
}

void guni_collation_options_default(GUNI_CollationOptions * options) {
  if (options == NULL) {
    return;
  }
  memset(options, 0, sizeof(*options));
  options->strength = GUNI_COLLATION_TERTIARY;
  options->max_variable = GUNI_COLLATION_MAX_PUNCTUATION;
}

GUNI_Result guni_collation_table_options(const GUNI_CollationTable * table,
    GUNI_CollationOptions * options) {
  if (table == NULL || options == NULL) {
    return GUNI_ERR_INVALID;
  }
  read_settings(table, options);
  return GUNI_OK;
}

/**
 * UTS #35 Part 5, "Interpretation of a reordering list".
 *
 * The groups are numbered as the table has them, an alias as the group it
 * repeats. Space to digit come first unless they are listed; then the list,
 * with the scripts it leaves out where it says "others", or at the end.
 */
static bool resolve_reorder(const GUNI_CollationTable * table,
    const uint8_t * own, const uint32_t * codes, size_t count,
    GUNI_Collator * collator) {
  collator->range_count = 0;
  if (count == 0) {
    return true;
  }
  if (count > GUNI_COLLATION_MAX_GROUPS) {
    return false;
  }
  size_t groups = table->count[GUNI_COLL_GROUPS];
  bool listed[GUNI_COLLATION_MAX_GROUPS] = {false};
  uint16_t order[GUNI_COLLATION_MAX_GROUPS];
  size_t ordered = 0;
  size_t others_at = SIZE_MAX;
  for (size_t index = 0; index < count; ++index) {
    uint32_t code = own != NULL ? guni_coll_get32(own + 4 * index)
                                : codes[index];
    if (code == GUNI_COLLATION_GROUP_OTHERS
        || code == GUNI_COLLATION_SCRIPT('Z', 'z', 'z', 'z')) {
      if (others_at != SIZE_MAX) {
        return false;
      }
      others_at = ordered;
      continue;
    }
    size_t found = 0;
    while (found < groups && group_at(table, found).code != code) {
      ++found;
    }
    if (found == groups) {
      return false;
    }
    while (found > 0
        && group_at(table, found).start == group_at(table, found - 1).start) {
      --found;
    }
    if (listed[found]) {
      return false;
    }
    listed[found] = true;
    order[ordered++] = (uint16_t)found;
  }
  if (others_at == SIZE_MAX) {
    others_at = ordered;
  }

  uint32_t next = group_at(table, 0).start;
  uint32_t offset[GUNI_COLLATION_MAX_GROUPS];
#define PLACE(index) \
  do { \
    Group placed = group_at(table, (index)); \
    offset[(index)] = next - placed.start; \
    next += placed.limit - placed.start; \
  } while (0)
  for (size_t index = 0; index < GUNI_COLLATION_GROUP_DIGIT; ++index) {
    if (!listed[index]) {
      PLACE(index);
    }
  }
  for (size_t place = 0; place <= ordered; ++place) {
    if (place == others_at) {
      for (size_t index = GUNI_COLLATION_GROUP_DIGIT; index < groups;
          ++index) {
        bool alias = group_at(table, index).start
            == group_at(table, index - 1).start;
        if (!alias && !listed[index]) {
          PLACE(index);
        }
      }
    }
    if (place < ordered) {
      PLACE(order[place]);
    }
  }
#undef PLACE

  /* Ranges: below the groups, each group, above them. Neighbours that move
   * together are one. */
  uint32_t ranges = 0;
  bool moved = false;
  collator->range_limit[ranges] = group_at(table, 0).start;
  collator->range_offset[ranges++] = 0;
  for (size_t index = 0; index < groups; ++index) {
    Group group = group_at(table, index);
    if (index != 0 && group.start == group_at(table, index - 1).start) {
      continue;
    }
    moved = moved || offset[index] != 0;
    if (collator->range_offset[ranges - 1] == offset[index]) {
      collator->range_limit[ranges - 1] = group.limit;
    }
    else {
      collator->range_limit[ranges] = group.limit;
      collator->range_offset[ranges++] = offset[index];
    }
  }
  collator->range_count = moved ? ranges : 0;
  return true;
}

GUNI_Result guni_collator_init(GUNI_Collator * collator,
    const GUNI_CollationTable * table, const GUNI_CollationOptions * options) {
  if (collator == NULL || table == NULL) {
    return GUNI_ERR_INVALID;
  }
  GUNI_CollationOptions own;
  if (options == NULL) {
    read_settings(table, &own);
    options = &own;
  }
  if (!settings_ok(options)
      || (options->reorder == NULL && options->reorder_count != 0)) {
    return GUNI_ERR_INVALID;
  }
  const GUNI_CollationTable * root = table->base != NULL ? table->base : table;
  memset(collator, 0, sizeof(*collator));
  bool theirs = options->reorder_count != 0;
  if (!resolve_reorder(root,
          theirs ? NULL : table->section[GUNI_COLL_REORDER],
          options->reorder,
          theirs ? options->reorder_count : table->count[GUNI_COLL_REORDER],
          collator)) {
    return GUNI_ERR_INVALID;
  }
  collator->table = table;
  collator->strength = (uint8_t)options->strength;
  collator->case_first = (uint8_t)options->case_first;
  collator->shifted = options->alternate == GUNI_COLLATION_SHIFTED;
  collator->case_level = options->case_level;
  collator->numeric = options->numeric;
  collator->backward = options->backward_secondary;
  collator->variable_limit =
      group_at(root, (size_t)options->max_variable).limit;
  return GUNI_OK;
}
