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
 * What the whole-string mappings (case.c) share with the resumable ones
 * (case_stream.c): the mapping tables' lookup and the word starts. The five
 * context conditions are not here. case.c answers them by looking about the
 * text and case_stream.c from state it carries, and the tests hold the two
 * against each other.
 */

#ifndef GHOTI_IO_GUNI_CASE_INTERNAL_H
#define GHOTI_IO_GUNI_CASE_INTERNAL_H

#include <ghoti.io/unicode/case.h>
#include <ghoti.io/unicode/macros.h>

/** Whether one SpecialCasing.txt condition holds where the caller is. */
typedef bool (*GuniCaseHolds)(uint8_t condition, const void * context);

/**
 * The full mapping of one codepoint into GUNI_CASE_MAX_EXPANSION.
 *
 * @param column GUNI_CASE_UPPER, GUNI_CASE_LOWER or GUNI_CASE_TITLE.
 * @return How many codepoints, which is 0 where the mapping removes it.
 */
size_t guni_case_map_one(uint32_t cp, int column,
    GUNI_CaseTailoring tailoring, GuniCaseHolds holds, const void * context,
    uint32_t * buffer);

/** The full case folding of one codepoint; returns how many codepoints. */
size_t guni_case_fold_one(uint32_t cp, bool turkic, uint32_t * buffer);

/** Set starts[i] to 1 where text[i] takes its titlecase mapping. */
void guni_case_title_starts(const uint32_t * text, size_t len,
    unsigned char * starts);

#endif // GHOTI_IO_GUNI_CASE_INTERNAL_H
