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
 * The shape of a word-list trie, as tools/dict/gen_dict.py emits it (its docstring says why it is this shape).
 */

#ifndef GHOTI_IO_GUNI_BREAK_DICT_H
#define GHOTI_IO_GUNI_BREAK_DICT_H

#include <ghoti.io/unicode/macros.h>
#include <stddef.h>
#include <stdint.h>

typedef struct GuniSaDict {
  const uint16_t * alphabet;   /* the codepoints the list uses, in order; a symbol is its index plus one */
  size_t alphabet_count;
  const uint8_t * counts;      /* children of each node */
  const uint8_t * syms;        /* the symbol of each entry (node number minus one) */
  const uint8_t * words;       /* one bit a node: the path to it is a word */
  const uint32_t * bases;      /* entries before node 64 * b */
  size_t node_count;
  size_t word_count;
} GuniSaDict;

extern const GuniSaDict guni_sa_dict_thai;
extern const GuniSaDict guni_sa_dict_lao;
extern const GuniSaDict guni_sa_dict_khmer;
extern const GuniSaDict guni_sa_dict_burmese;

#endif
