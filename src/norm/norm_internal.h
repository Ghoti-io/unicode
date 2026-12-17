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
 * What the whole-text normaliser and the streaming one share, so that each
 * rule of UAX #15 is written once.
 */

#ifndef GHOTI_IO_GUNI_NORM_INTERNAL_H
#define GHOTI_IO_GUNI_NORM_INTERNAL_H

#include <ghoti.io/unicode/macros.h>
#include <ghoti.io/unicode/norm.h>

/** The longest run of non-starters an insertion sort is used on. */
#define GUNI_NORM_SHORT_RUN 32

/** Where the canonical composition of one sequence has got to. */
typedef struct {
  size_t starter;      ///< Index of the last starter in the output.
  size_t written;      ///< Length of the output so far.
  uint8_t last_class;  ///< Class of the last character kept.
  bool have_starter;   ///< Whether there is a starter to compose with.
} GuniComposer;

/** Full decomposition into a buffer of GUNI_NORM_MAX_EXPANSION_NFKD. */
size_t guni_norm_decompose_into(uint32_t cp, bool compatibility,
    uint32_t * buffer);

/**
 * May the text be cut here? @p first is the first codepoint of the full
 * decomposition of the character that would begin the second part.
 */
bool guni_norm_boundary_before(GUNI_NormForm form, uint32_t first);

/** A stable insertion sort of one run of non-starters by class. */
void guni_norm_insertion_order(uint32_t * text, size_t len);

/** Start composing a sequence whose first codepoint is @p first. */
void guni_norm_compose_begin(GuniComposer * state, uint32_t first);

/** Take codepoint @p index of @p text, composing in place. */
void guni_norm_compose_step(GuniComposer * state, uint32_t * text,
    size_t index);

#endif // GHOTI_IO_GUNI_NORM_INTERNAL_H
