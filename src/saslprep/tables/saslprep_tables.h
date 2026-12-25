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
 * RFC 3454's tables, as sorted ranges of code points.
 */

#ifndef GHOTI_IO_GUNI_SASLPREP_TABLES_H
#define GHOTI_IO_GUNI_SASLPREP_TABLES_H

#include <ghoti.io/unicode/macros.h>

#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint32_t first;
  uint32_t last;
} GuniStringprepRange;

typedef struct {
  const GuniStringprepRange * ranges;
  size_t count;
} GuniStringprepTable;

extern const GuniStringprepTable guni_stringprep_unassigned;
extern const GuniStringprepTable guni_stringprep_nothing;
extern const GuniStringprepTable guni_stringprep_space;
extern const GuniStringprepTable guni_stringprep_prohibited;
extern const GuniStringprepTable guni_stringprep_randalcat;
extern const GuniStringprepTable guni_stringprep_lcat;

#endif // GHOTI_IO_GUNI_SASLPREP_TABLES_H
