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
 * The two tables of idna.c, written by tools/ucd/gen_idna.py.
 */

#ifndef GHOTI_IO_GUNI_IDNA_TABLES_H
#define GHOTI_IO_GUNI_IDNA_TABLES_H

#include <ghoti.io/unicode/macros.h>

#include <stddef.h>
#include <stdint.h>

/** RFC 5892's derived property. A codepoint in no range is disallowed. */
typedef enum {
  GUNI_IDNA2008_DISALLOWED = 0,
  GUNI_IDNA2008_PVALID,
  GUNI_IDNA2008_CONTEXTJ,
  GUNI_IDNA2008_CONTEXTO
} GuniIdna2008Property;

/**
 * UTS #46's status. A codepoint in no range is valid. `deviation` is valid
 * too in nontransitional processing, so the generator leaves it out.
 */
typedef enum {
  GUNI_UTS46_VALID = 0,
  GUNI_UTS46_MAPPED,
  GUNI_UTS46_IGNORED,
  GUNI_UTS46_DISALLOWED
} GuniUts46Status;

/**
 * Codepoints with one value. The ranges are sorted and disjoint. In the
 * UTS #46 table a mapped range is one codepoint, and `offset` and `length`
 * are its replacement in the pool.
 */
typedef struct {
  uint32_t lo;
  uint32_t hi;
  uint16_t offset;
  uint8_t length;
  uint8_t value;
} GuniIdnaRange;

extern const GuniIdnaRange guni_idna2008_ranges[];
extern const size_t guni_idna2008_range_count;
extern const GuniIdnaRange guni_uts46_ranges[];
extern const size_t guni_uts46_range_count;
extern const uint32_t guni_uts46_pool[];

#endif // GHOTI_IO_GUNI_IDNA_TABLES_H
