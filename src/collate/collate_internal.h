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
 * Reading a collation table that guni_collation_table_open() has accepted.
 *
 * documentation/collation-table.md is the format. Everything here trusts the
 * indices it follows, because the opener has checked every one of them; none
 * of it may be called on a table that was not opened.
 */

#ifndef GHOTI_IO_GUNI_COLLATE_COLLATE_INTERNAL_H
#define GHOTI_IO_GUNI_COLLATE_COLLATE_INTERNAL_H

#include <ghoti.io/unicode/collation.h>
#include <ghoti.io/unicode/macros.h>

enum {
  GUNI_COLL_STAGE1 = 0,
  GUNI_COLL_STAGE2,
  GUNI_COLL_STAGE3,
  GUNI_COLL_ELEMENTS,
  GUNI_COLL_NODES,
  GUNI_COLL_IMPLICIT,
  GUNI_COLL_GROUPS,
  GUNI_COLL_REORDER,
  GUNI_COLL_SECTIONS
};

enum {
  GUNI_COLL_INHERIT = 0,
  GUNI_COLL_PRIMARY,
  GUNI_COLL_CES,
  GUNI_COLL_CONTRACTION,
  GUNI_COLL_PREFIX,
  GUNI_COLL_SEPARATOR,
  GUNI_COLL_NONE
};

#define GUNI_COLL_HEADER_SIZE 120u
#define GUNI_COLL_TAG_MASK 7u
#define GUNI_COLL_UNSAFE 8u
#define GUNI_COLL_NODE_SIZE 16u
#define GUNI_COLL_MAX_DEPTH 32u
#define GUNI_COLL_MAX_PREFIX 8u

#define GUNI_COLL_COMMON_SECONDARY 0x0800u
#define GUNI_COLL_COMMON_TERTIARY 0x0100u
/** The low half of an element with common weights. */
#define GUNI_COLL_COMMON \
  ((GUNI_COLL_COMMON_SECONDARY << 16) | (GUNI_COLL_COMMON_TERTIARY << 2))
/** The separator's element; no table may hold it. */
#define GUNI_COLL_SEPARATOR_CE ((UINT64_C(1) << 32) | (1u << 16) | (1u << 2))

static inline uint32_t guni_coll_get16(const uint8_t * at) {
  return (uint32_t)at[0] | ((uint32_t)at[1] << 8);
}

static inline uint32_t guni_coll_get32(const uint8_t * at) {
  return (uint32_t)at[0] | ((uint32_t)at[1] << 8) | ((uint32_t)at[2] << 16)
      | ((uint32_t)at[3] << 24);
}

static inline uint64_t guni_coll_get64(const uint8_t * at) {
  return (uint64_t)guni_coll_get32(at)
      | ((uint64_t)guni_coll_get32(at + 4) << 32);
}

/** What one table says about a codepoint, tag 0 included. */
static inline uint32_t guni_coll_value(const GUNI_CollationTable * table,
    uint32_t cp) {
  size_t block = guni_coll_get16(
      table->section[GUNI_COLL_STAGE1] + 2 * (size_t)(cp >> 12));
  block = guni_coll_get16(table->section[GUNI_COLL_STAGE2]
      + 2 * (block * 64 + ((cp >> 6) & 63)));
  return guni_coll_get32(
      table->section[GUNI_COLL_STAGE3] + 4 * (block * 64 + (cp & 63)));
}

typedef struct {
  uint32_t cp;
  uint32_t value;
  uint32_t first_child;
  uint16_t child_count;
  uint8_t depth;
  uint8_t kind;
} GuniCollNode;

static inline GuniCollNode guni_coll_node(const GUNI_CollationTable * table,
    uint32_t index) {
  const uint8_t * at =
      table->section[GUNI_COLL_NODES] + GUNI_COLL_NODE_SIZE * (size_t)index;
  GuniCollNode node = {guni_coll_get32(at), guni_coll_get32(at + 4),
      guni_coll_get32(at + 8), (uint16_t)guni_coll_get16(at + 12), at[14],
      at[15]};
  return node;
}

/** Whether a comparison may not start at a character. @p table and its base. */
bool guni_coll_unsafe(const GUNI_CollationTable * table, uint32_t cp);

/** The primary of a character no table maps. */
uint32_t guni_coll_implicit(const GUNI_CollationTable * table, uint32_t cp);

#endif // GHOTI_IO_GUNI_COLLATE_COLLATE_INTERNAL_H
