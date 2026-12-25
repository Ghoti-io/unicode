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
 * SASLprep, RFC 4013.
 */

#include "tables/saslprep_tables.h"

#include <ghoti.io/unicode/norm.h>
#include <ghoti.io/unicode/saslprep.h>
#include <ghoti.io/unicode/utf.h>
#include <stdbool.h>
#include <string.h>

/* Room for a normalized string, and for the decomposition guni_normalize()
 * needs on the way to it. */
#define MAX_NORMALIZED (4 * GUNI_SASLPREP_MAX_CODEPOINTS)

typedef struct {
  uint32_t mapped[GUNI_SASLPREP_MAX_CODEPOINTS];
  uint32_t normalized[MAX_NORMALIZED];
  size_t mapped_len;
  size_t normalized_len;
} Work;

static bool in_table(const GuniStringprepTable * table, uint32_t cp) {
  size_t low = 0;
  size_t high = table->count;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    if (cp < table->ranges[middle].first) {
      high = middle;
    }
    else if (cp > table->ranges[middle].last) {
      low = middle + 1;
    }
    else {
      return true;
    }
  }
  return false;
}

/* The five mappings Unicode's Normalization Corrigendum #4 changed after 3.2.
 * None of what they give decomposes further. */
static uint32_t as_of_3_2(uint32_t cp) {
  switch (cp) {
  case 0x2F868:
    return 0x2136A;
  case 0x2F874:
    return 0x5F33;
  case 0x2F91F:
    return 0x43AB;
  case 0x2F95F:
    return 0x7AAE;
  case 0x2F9BF:
    return 0x4D57;
  default:
    return cp;
  }
}

/* RFC 4013 section 2.1. U+200B is in both tables; the space mapping is named
 * first and is applied first. */
static GUNI_Result map(const char * text, size_t len, Work * work) {
  size_t offset = 0;
  while (offset < len) {
    uint32_t cp = 0;
    bool valid = false;
    offset += guni_utf8_decode(text + offset, len - offset, &cp, &valid);
    if (!valid) {
      return GUNI_ERR_CORRUPT;
    }
    if (in_table(&guni_stringprep_space, cp)) {
      cp = 0x20;
    }
    else if (in_table(&guni_stringprep_nothing, cp)) {
      continue;
    }
    if (work->mapped_len == GUNI_SASLPREP_MAX_CODEPOINTS) {
      return GUNI_ERR_LIMIT;
    }
    work->mapped[work->mapped_len++] = as_of_3_2(cp);
  }
  return GUNI_OK;
}

/* NFKC as of Unicode 3.2. For characters 3.2 had assigned, the stability
 * policy makes that today's NFKC, but for the corrigendum above. A code point
 * it had not assigned had no decomposition and combining class 0, so it stays,
 * and nothing is reordered or composed across it: the text between such code
 * points is normalized piece by piece. */
static GUNI_Result normalize(Work * work) {
  size_t at = 0;
  while (at < work->mapped_len) {
    size_t end = at;
    while (end < work->mapped_len
        && !in_table(&guni_stringprep_unassigned, work->mapped[end])) {
      end++;
    }
    size_t room = MAX_NORMALIZED - work->normalized_len;
    if (end > at) {
      size_t made = 0;
      GUNI_Result result = guni_normalize(GUNI_NFKC, work->mapped + at,
          end - at, NULL, work->normalized + work->normalized_len, room, &made);
      if (result != GUNI_OK) {
        return result;
      }
      work->normalized_len += made;
    }
    else {
      if (room == 0) {
        return GUNI_ERR_LIMIT;
      }
      work->normalized[work->normalized_len++] = work->mapped[end++];
    }
    at = end;
  }
  return GUNI_OK;
}

/* RFC 4013 sections 2.3 to 2.5, the second of which is RFC 3454 section 6. */
static bool allowed(const Work * work, uint32_t flags) {
  bool has_randalcat = false;
  bool has_lcat = false;
  for (size_t at = 0; at < work->normalized_len; at++) {
    uint32_t cp = work->normalized[at];
    if (in_table(&guni_stringprep_prohibited, cp)) {
      return false;
    }
    if (!(flags & GUNI_SASLPREP_ALLOW_UNASSIGNED)
        && in_table(&guni_stringprep_unassigned, cp)) {
      return false;
    }
    has_randalcat |= in_table(&guni_stringprep_randalcat, cp);
    has_lcat |= in_table(&guni_stringprep_lcat, cp);
  }
  return !has_randalcat
      || (!has_lcat
          && in_table(&guni_stringprep_randalcat, work->normalized[0])
          && in_table(&guni_stringprep_randalcat,
              work->normalized[work->normalized_len - 1]));
}

/* The strings are passwords. A volatile pointer keeps the compiler from
 * dropping the stores to memory that is about to go out of scope. */
static void wipe(void * memory, size_t len) {
  volatile unsigned char * bytes = memory;
  while (len--) {
    *bytes++ = 0;
  }
}

GUNI_API GUNI_Result guni_saslprep(const char * text, size_t len,
    uint32_t flags, const GUNI_Limits * limits, char * out, size_t cap,
    size_t * out_len) {
  if (!out_len) {
    return GUNI_ERR_INVALID;
  }
  *out_len = 0;
  if ((!text && len > 0) || (!out && cap > 0)
      || (flags & ~(uint32_t)GUNI_SASLPREP_ALLOW_UNASSIGNED)) {
    return GUNI_ERR_INVALID;
  }
  GUNI_Limits defaults;
  if (!limits) {
    guni_limits_default(&defaults);
    limits = &defaults;
  }
  if (len > limits->max_text_bytes) {
    return GUNI_ERR_LIMIT;
  }
  Work work;
  work.mapped_len = 0;
  work.normalized_len = 0;
  GUNI_Result result = map(text, len, &work);
  if (result == GUNI_OK) {
    result = normalize(&work);
  }
  if (result == GUNI_OK && !allowed(&work, flags)) {
    result = GUNI_ERR_CORRUPT;
  }
  if (result == GUNI_OK) {
    /* Asked for the length first, so that a short buffer is left alone. */
    size_t need = 0;
    result = guni_utf8_from_codepoints(work.normalized, work.normalized_len,
        GUNI_INVALID_REFUSE, NULL, 0, &need);
    if (result == GUNI_OK || result == GUNI_ERR_LIMIT) {
      *out_len = need;
      result = need > cap ? GUNI_ERR_LIMIT : GUNI_OK;
    }
    if (result == GUNI_OK && need > 0) {
      result = guni_utf8_from_codepoints(work.normalized, work.normalized_len,
          GUNI_INVALID_REFUSE, out, cap, &need);
    }
  }
  wipe(&work, sizeof(work));
  return result;
}
