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
 * Word-list segmentation of the `SA` scripts: a matcher over the tries in
 * dict/, behind the GUNI_BreakProvider seam (design.md section 9.1).
 *
 * The matcher is this library's own. The word lists are ICU's, and ICU is
 * used only as a black box to compare answers against (documentation/
 * development.md says where the two differ and why).
 *
 * One run of `SA` characters is cut into stretches of a single script, and
 * each stretch is segmented by dynamic programming over every word the list
 * has at each position: the cut that leaves the fewest unknown clusters wins,
 * then the fewest words, then the longer first word. An unknown cluster is one
 * base character with the marks that cannot be parted from it, so a stretch
 * the list does not know is kept whole rather than shredded.
 */

#include <ghoti.io/unicode/allocator.h>
#include <ghoti.io/unicode/break.h>
#include <ghoti.io/unicode/char.h>

#include "dict/dict.h"

#include <stdlib.h>
#include <string.h>

/** The scripts that have a list. Zero is a script that has none. */
enum { SCRIPT_NONE = 0, SCRIPT_THAI, SCRIPT_LAO, SCRIPT_KHMER, SCRIPT_BURMESE };

struct GUNI_SaDictionary {
  GUNI_Allocator allocator;
  /** The run the answers below are for, as codepoints: a cache is only
   * believed when the run in hand is these codepoints again. */
  uint32_t * run;
  size_t run_count;
  size_t run_capacity;
  /** `cut[i]` is nonzero when a break is allowed before `run[i]`. */
  uint8_t * cut;
  bool valid;
};

static int script_of(uint32_t cp) {
  if (cp >= 0x0E00u && cp <= 0x0E7Fu) {
    return SCRIPT_THAI;
  }
  if (cp >= 0x0E80u && cp <= 0x0EFFu) {
    return SCRIPT_LAO;
  }
  if ((cp >= 0x1780u && cp <= 0x17FFu) || (cp >= 0x19E0u && cp <= 0x19FFu)) {
    return SCRIPT_KHMER;
  }
  if ((cp >= 0x1000u && cp <= 0x109Fu) || (cp >= 0xA9E0u && cp <= 0xA9FFu)
      || (cp >= 0xAA60u && cp <= 0xAA7Fu)) {
    return SCRIPT_BURMESE;
  }
  return SCRIPT_NONE;
}

static const GuniSaDict * dict_of(int script) {
  switch (script) {
    case SCRIPT_THAI: return &guni_sa_dict_thai;
    case SCRIPT_LAO: return &guni_sa_dict_lao;
    case SCRIPT_KHMER: return &guni_sa_dict_khmer;
    case SCRIPT_BURMESE: return &guni_sa_dict_burmese;
    default: return NULL;
  }
}

/** A character that cannot start a line or be parted from what precedes it. */
static bool is_attached(uint32_t cp) {
  if (cp == 0x200Cu || cp == 0x200Du) {
    return true;
  }
  GUNI_GeneralCategory gc = guni_general_category(cp);
  return gc == GUNI_GC_NONSPACING_MARK || gc == GUNI_GC_SPACING_MARK
      || gc == GUNI_GC_ENCLOSING_MARK;
}

/** A character that must be followed by the one after it: a vowel written
 * before its consonant, or the sign that stacks the next consonant under it. */
static bool binds_forward(uint32_t cp) {
  return (cp >= 0x0E40u && cp <= 0x0E44u) || (cp >= 0x0EC0u && cp <= 0x0EC4u)
      || cp == 0x17D2u || cp == 0x1039u;
}

/** The symbol of @p cp in @p d's alphabet, or 0. */
static unsigned symbol_of(const GuniSaDict * d, uint32_t cp) {
  if (cp > 0xFFFFu) {
    return 0;
  }
  size_t lo = 0;
  size_t hi = d->alphabet_count;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    if (d->alphabet[mid] == cp) {
      return (unsigned)mid + 1u;
    }
    if (d->alphabet[mid] < cp) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return 0;
}

/** The node reached from @p node by @p symbol, or 0 for none (the root is
 * never a child). */
static size_t child_of(const GuniSaDict * d, size_t node, unsigned symbol) {
  size_t first = d->bases[node >> 6];
  for (size_t m = node & ~(size_t)63u; m < node; m++) {
    first += d->counts[m];
  }
  size_t lo = first;
  size_t hi = first + d->counts[node];
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    if (d->syms[mid] == symbol) {
      return mid + 1;
    }
    if (d->syms[mid] < symbol) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return 0;
}

static bool is_word(const GuniSaDict * d, size_t node) {
  return ((d->words[node >> 3] >> (node & 7u)) & 1u) != 0;
}

/** The cost of a cut: fewest unknown clusters, then fewest words. */
typedef struct {
  uint32_t unknown;
  uint32_t words;
} Cost;

static bool cheaper(Cost a, Cost b) {
  return a.unknown < b.unknown || (a.unknown == b.unknown && a.words < b.words);
}

/**
 * Segments `cp[0..n)`, all of one script, and sets `cut[i]` for every
 * allowed break strictly inside it. Returns false when memory ran out.
 */
static bool segment(const GUNI_Allocator * a, const GuniSaDict * d,
    const uint32_t * cp, size_t n, uint8_t * cut) {
  if (n < 2) {
    return true;
  }
  size_t bytes_sym = n;
  size_t bytes_cost = (n + 1) * sizeof(Cost);
  size_t bytes_next = (n + 1) * sizeof(uint32_t);
  uint8_t * sym = a->malloc_fn(a->ctx, bytes_sym);
  Cost * cost = a->malloc_fn(a->ctx, bytes_cost);
  uint32_t * next = a->malloc_fn(a->ctx, bytes_next);
  if (sym == NULL || cost == NULL || next == NULL) {
    a->free_fn(a->ctx, sym);
    a->free_fn(a->ctx, cost);
    a->free_fn(a->ctx, next);
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    sym[i] = (uint8_t)symbol_of(d, cp[i]);
  }
  /* A cut is allowed before i when i is not attached to what precedes it. */
  /* cost[i] is the best way to cover cp[i..n); built from the end. */
  cost[n].unknown = 0;
  cost[n].words = 0;
  next[n] = (uint32_t)n;
  for (size_t i = n; i-- > 0;) {
    Cost best = {UINT32_MAX, UINT32_MAX};
    uint32_t best_next = (uint32_t)n;
    /* Words: walk the trie from i, longest last, so a tie keeps the longer. */
    size_t node = 0;
    for (size_t j = i; j < n; j++) {
      if (sym[j] == 0) {
        break;
      }
      node = child_of(d, node, sym[j]);
      if (node == 0) {
        break;
      }
      size_t end = j + 1;
      bool boundary_ok = end == n
          || (!is_attached(cp[end]) && !binds_forward(cp[end - 1]));
      if (is_word(d, node) && boundary_ok) {
        Cost c = {cost[end].unknown, cost[end].words + 1};
        if (c.unknown != UINT32_MAX && (cheaper(c, best)
              || (c.unknown == best.unknown && c.words == best.words))) {
          best = c;
          best_next = (uint32_t)end;
        }
      }
    }
    /* Unknown: one cluster. */
    size_t end = i + 1;
    for (;;) {
      if (end < n && (binds_forward(cp[end - 1]) || is_attached(cp[end]))) {
        end++;
      } else {
        break;
      }
    }
    {
      Cost c = {cost[end].unknown + 1, cost[end].words};
      if (cheaper(c, best)) {
        best = c;
        best_next = (uint32_t)end;
      }
    }
    cost[i] = best;
    next[i] = best_next;
  }
  for (size_t i = next[0]; i < n; i = next[i]) {
    cut[i] = 1;
  }
  a->free_fn(a->ctx, sym);
  a->free_fn(a->ctx, cost);
  a->free_fn(a->ctx, next);
  return true;
}

/** Computes the cuts for the whole of `d->run`. */
static bool compute(GUNI_SaDictionary * d) {
  memset(d->cut, 0, d->run_count + 1);
  size_t i = 0;
  while (i < d->run_count) {
    int script = script_of(d->run[i]);
    size_t j = i + 1;
    while (j < d->run_count && script_of(d->run[j]) == script) {
      j++;
    }
    if (j < d->run_count) {
      d->cut[j] = 1; /* a change of script is a break */
    }
    const GuniSaDict * list = dict_of(script);
    if (list != NULL
        && !segment(&d->allocator, list, d->run + i, j - i, d->cut + i)) {
      return false;
    }
    i = j;
  }
  return true;
}

static bool sa_break_at(void * ctx, const GUNI_BreakText * text, size_t start,
    size_t end, size_t position) {
  GUNI_SaDictionary * d = ctx;
  /* Read the run, comparing it with the cached one as it goes. */
  size_t count = 0;
  size_t index_of_position = (size_t)-1;
  bool same = d->valid;
  size_t at = start;
  while (at < end) {
    uint32_t cp = 0;
    size_t after = 0;
    if (!guni_break_text_at(text, at, &cp, &after)) {
      break;
    }
    if (at == position) {
      index_of_position = count;
    }
    if (same && (count >= d->run_count || d->run[count] != cp)) {
      same = false;
    }
    if (!same) {
      if (count >= d->run_capacity) {
        size_t capacity = d->run_capacity == 0 ? 64 : d->run_capacity * 2;
        uint32_t * run = d->allocator.realloc_fn(d->allocator.ctx, d->run,
            capacity * sizeof(uint32_t));
        uint8_t * cut = d->allocator.realloc_fn(d->allocator.ctx, d->cut,
            capacity + 1);
        if (run != NULL) {
          d->run = run;
        }
        if (cut != NULL) {
          d->cut = cut;
        }
        if (run == NULL || cut == NULL) {
          d->valid = false;
          return false;
        }
        d->run_capacity = capacity;
      }
      d->run[count] = cp;
    }
    count++;
    at = after;
  }
  if (index_of_position == (size_t)-1) {
    return false;
  }
  if (!same || count != d->run_count) {
    d->run_count = count;
    d->valid = false;
    if (!compute(d)) {
      return false;
    }
    d->valid = true;
  }
  return d->cut[index_of_position] != 0;
}

GUNI_SaDictionary * guni_sa_dictionary_create(const GUNI_Allocator * allocator) {
  const GUNI_Allocator * a = allocator != NULL ? allocator
                                               : guni_allocator_default();
  GUNI_SaDictionary * d = a->calloc_fn(a->ctx, 1, sizeof *d);
  if (d != NULL) {
    d->allocator = *a;
  }
  return d;
}

void guni_sa_dictionary_free(GUNI_SaDictionary * dictionary) {
  if (dictionary == NULL) {
    return;
  }
  GUNI_Allocator a = dictionary->allocator;
  a.free_fn(a.ctx, dictionary->run);
  a.free_fn(a.ctx, dictionary->cut);
  a.free_fn(a.ctx, dictionary);
}

GUNI_BreakProvider guni_sa_dictionary_provider(GUNI_SaDictionary * dictionary) {
  GUNI_BreakProvider provider = {dictionary, sa_break_at};
  return provider;
}
