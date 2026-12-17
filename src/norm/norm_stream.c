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
 * UAX #15 over UTF-16, a bounded amount of work at a time.
 *
 * The text is taken a segment at a time, from one normalisation boundary to
 * the next. A segment is decomposed into the working buffer, put in canonical
 * order, composed, and written out, and each of those is a loop that can stop
 * after any element and be taken up again from the indices in the stream.
 *
 * A segment is usually one character and its marks. It can be the whole text,
 * so ordering cannot be an insertion sort, whose cost is the square of a run:
 * a run past GUNI_NORM_SHORT_RUN is sorted by counting its combining classes,
 * which is stable, linear, and needs a second copy of the run, above the
 * segment in the working buffer.
 */

#include <ghoti.io/unicode/norm.h>
#include <string.h>
#include "../char/tables/tables.h"
#include "norm_internal.h"

enum {
  PHASE_COLLECT = 0, ///< Decompose up to the next boundary.
  PHASE_FIND,        ///< Look for the next run of non-starters.
  PHASE_EXTEND,      ///< Find where it ends.
  PHASE_COUNT,       ///< Count its classes.
  PHASE_PLACE,       ///< Copy it, in order, above the segment.
  PHASE_COPY,        ///< Copy it back.
  PHASE_COMPOSE,
  PHASE_EMIT
};

/** The working buffer the whole-text functions begin with. */
#define STACK_WORK 256

/** Go on from an ordered segment. */
static void ordered(GUNI_NormStream * stream, const uint32_t * work) {
  if (stream->form == GUNI_NFC || stream->form == GUNI_NFKC) {
    GuniComposer composer;
    guni_norm_compose_begin(&composer, work[0]);
    stream->starter = composer.starter;
    stream->written = composer.written;
    stream->last_class = composer.last_class;
    stream->have_starter = composer.have_starter;
    stream->cursor = 1;
    stream->phase = PHASE_COMPOSE;
  }
  else {
    stream->cursor = 0;
    stream->phase = PHASE_EMIT;
  }
}

static void collected(GUNI_NormStream * stream, const uint32_t * work) {
  if (stream->unordered) {
    stream->cursor = 0;
    stream->phase = PHASE_FIND;
  }
  else {
    ordered(stream, work);
  }
}

static bool finished(const GUNI_NormStream * stream) {
  return stream->phase == PHASE_COLLECT && stream->held == 0
      && stream->position >= stream->length;
}

/** Ask for a working buffer of at least @p needed. */
static GUNI_Result too_small(GUNI_NormStream * stream, size_t needed,
    size_t work_cap) {
  size_t wanted = work_cap < SIZE_MAX / 2 ? work_cap * 2 : work_cap;
  if (wanted < 64) {
    wanted = 64;
  }
  stream->work_needed = wanted > needed ? wanted : needed;
  return GUNI_ERR_LIMIT;
}

GUNI_Result guni_norm_stream_init(GUNI_NormStream * stream,
    GUNI_NormForm form, size_t len, const GUNI_Limits * limits) {
  if (stream == NULL || (unsigned)form >= GUNI_NORM_FORM_COUNT) {
    return GUNI_ERR_INVALID;
  }
  GUNI_Limits storage;
  if (limits == NULL) {
    guni_limits_default(&storage);
    limits = &storage;
  }
  if (len > limits->max_text_bytes / sizeof(uint16_t)) {
    return GUNI_ERR_LIMIT;
  }
  memset(stream, 0, sizeof(*stream));
  stream->length = len;
  stream->form = (uint8_t)form;
  stream->done = len == 0;
  return GUNI_OK;
}

GUNI_Result guni_norm_stream_step(GUNI_NormStream * stream,
    const uint16_t * text, uint32_t * work, size_t work_cap, size_t max_work,
    uint16_t * out, size_t cap, size_t * out_len) {
  if (stream == NULL || out_len == NULL || out == NULL
      || cap < GUNI_NORM_STREAM_MIN_CAP || max_work == 0
      || (text == NULL && stream->length != 0)
      || (work == NULL && work_cap != 0)) {
    return GUNI_ERR_INVALID;
  }
  GUNI_NormForm form = (GUNI_NormForm)stream->form;
  bool compatibility = form == GUNI_NFKC || form == GUNI_NFKD;
  GUNI_Result result = GUNI_OK;
  size_t done_work = 0;
  size_t written = 0;
  stream->work_needed = 0;

  while (done_work < max_work && !finished(stream)) {
    size_t cursor = stream->cursor;
    if (stream->phase == PHASE_COLLECT) {
      if (stream->position >= stream->length) {
        collected(stream, work);
        continue;
      }
      uint32_t cp = 0;
      size_t units = guni_utf16_decode(text + stream->position,
          stream->length - stream->position, &cp);
      uint32_t parts[GUNI_NORM_MAX_EXPANSION_NFKD];
      size_t count = guni_norm_decompose_into(cp, compatibility, parts);
      if (stream->held != 0 && guni_norm_boundary_before(form, parts[0])) {
        collected(stream, work);
        continue;
      }
      if (stream->held + count > work_cap) {
        result = too_small(stream, stream->held + count, work_cap);
        break;
      }
      for (size_t part = 0; part < count; ++part) {
        uint8_t combining = guni_combining_class(parts[part]);
        if (combining != 0 && stream->previous_class > combining) {
          stream->unordered = true;
        }
        stream->previous_class = combining;
        work[stream->held++] = parts[part];
      }
      stream->position += units;
      done_work += count > units ? count : units;
    }
    else if (stream->phase == PHASE_FIND) {
      if (cursor >= stream->held) {
        ordered(stream, work);
      }
      else if (guni_combining_class(work[cursor]) == 0) {
        ++stream->cursor;
        ++done_work;
      }
      else {
        stream->run_start = cursor;
        stream->run_end = cursor;
        stream->phase = PHASE_EXTEND;
      }
    }
    else if (stream->phase == PHASE_EXTEND) {
      if (stream->run_end < stream->held
          && guni_combining_class(work[stream->run_end]) != 0) {
        ++stream->run_end;
        ++done_work;
        continue;
      }
      size_t length = stream->run_end - stream->run_start;
      if (length <= GUNI_NORM_SHORT_RUN) {
        guni_norm_insertion_order(work + stream->run_start, length);
        stream->cursor = stream->run_end;
        stream->phase = PHASE_FIND;
        done_work += length;
      }
      else if (stream->held + length > work_cap) {
        result = too_small(stream, stream->held + length, work_cap);
        break;
      }
      else {
        memset(stream->counts, 0, sizeof(stream->counts));
        stream->cursor = stream->run_start;
        stream->phase = PHASE_COUNT;
        done_work += 256;
      }
    }
    else if (stream->phase == PHASE_COUNT) {
      if (cursor < stream->run_end) {
        ++stream->counts[guni_combining_class(work[cursor])];
        ++stream->cursor;
        ++done_work;
      }
      else {
        size_t total = 0;
        for (size_t index = 0; index < 256; ++index) {
          size_t here = stream->counts[index];
          stream->counts[index] = total;
          total += here;
        }
        stream->cursor = stream->run_start;
        stream->phase = PHASE_PLACE;
        done_work += 256;
      }
    }
    else if (stream->phase == PHASE_PLACE) {
      if (cursor < stream->run_end) {
        uint32_t cp = work[cursor];
        work[stream->held + stream->counts[guni_combining_class(cp)]++] = cp;
        ++stream->cursor;
        ++done_work;
      }
      else {
        stream->cursor = stream->run_start;
        stream->phase = PHASE_COPY;
      }
    }
    else if (stream->phase == PHASE_COPY) {
      if (cursor < stream->run_end) {
        work[cursor] = work[stream->held + (cursor - stream->run_start)];
        ++stream->cursor;
        ++done_work;
      }
      else {
        stream->phase = PHASE_FIND;
      }
    }
    else if (stream->phase == PHASE_COMPOSE) {
      if (cursor < stream->held) {
        GuniComposer composer = {stream->starter, stream->written,
            stream->last_class, stream->have_starter};
        guni_norm_compose_step(&composer, work, cursor);
        stream->starter = composer.starter;
        stream->written = composer.written;
        stream->last_class = composer.last_class;
        stream->have_starter = composer.have_starter;
        ++stream->cursor;
        ++done_work;
      }
      else {
        stream->held = stream->written;
        stream->cursor = 0;
        stream->phase = PHASE_EMIT;
      }
    }
    else {
      if (cursor < stream->held) {
        uint16_t units[GUNI_UTF16_MAX_LENGTH];
        size_t count = guni_utf16_encode(work[cursor], units);
        if (written + count > cap) {
          break;
        }
        memcpy(out + written, units, count * sizeof(uint16_t));
        written += count;
        ++stream->cursor;
        ++done_work;
      }
      else {
        stream->held = 0;
        stream->previous_class = 0;
        stream->unordered = false;
        stream->phase = PHASE_COLLECT;
      }
    }
  }

  /* A segment written to its last codepoint is finished with, whether or not
   * the budget allows another turn of the loop. */
  if (stream->phase == PHASE_EMIT && stream->cursor >= stream->held) {
    stream->held = 0;
    stream->previous_class = 0;
    stream->unordered = false;
    stream->phase = PHASE_COLLECT;
  }
  stream->done = finished(stream);
  stream->work = done_work;
  *out_len = written;
  return result;
}

/** What a whole-text call does with each piece; false to stop early. */
typedef bool (*Take)(void * context, const uint16_t * piece, size_t length);

/** Run a stream to its end, growing the working buffer as it asks. */
static GUNI_Result drive(GUNI_NormStream * stream, const uint16_t * text,
    const GUNI_Allocator * allocator, Take take, void * context) {
  const GUNI_Allocator * active =
      allocator != NULL ? allocator : guni_allocator_default();
  uint32_t stack[STACK_WORK];
  uint32_t * work = stack;
  size_t work_cap = STACK_WORK;
  uint16_t piece[128];
  GUNI_Result result = GUNI_OK;
  while (!stream->done) {
    size_t length = 0;
    result = guni_norm_stream_step(stream, text, work, work_cap, SIZE_MAX,
        piece, sizeof(piece) / sizeof(*piece), &length);
    if (!take(context, piece, length)) {
      result = GUNI_OK;
      break;
    }
    if (result == GUNI_ERR_LIMIT) {
      size_t wanted = stream->work_needed;
      uint32_t * larger = wanted <= SIZE_MAX / sizeof(uint32_t)
          ? (uint32_t *)active->malloc_fn(active->ctx,
                wanted * sizeof(uint32_t))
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
    else if (result != GUNI_OK) {
      break;
    }
  }
  if (work != stack) {
    active->free_fn(active->ctx, work);
  }
  return result;
}

typedef struct {
  uint16_t * out;
  size_t cap;
  size_t written;
} Copy;

static bool copy_piece(void * context, const uint16_t * piece, size_t length) {
  Copy * copy = (Copy *)context;
  if (length != 0 && copy->written + length <= copy->cap) {
    memcpy(copy->out + copy->written, piece, length * sizeof(uint16_t));
  }
  copy->written += length;
  return true;
}

typedef struct {
  const uint16_t * text;
  size_t length;
  size_t position;
  bool same;
} Compare;

static bool compare_piece(void * context, const uint16_t * piece,
    size_t length) {
  Compare * compare = (Compare *)context;
  if (length > compare->length - compare->position
      || (length != 0
          && memcmp(compare->text + compare->position, piece,
                 length * sizeof(uint16_t)) != 0)) {
    compare->same = false;
    return false;
  }
  compare->position += length;
  return true;
}

GUNI_Result guni_normalize_utf16(GUNI_NormForm form, const uint16_t * text,
    size_t len, const GUNI_Limits * limits, const GUNI_Allocator * allocator,
    uint16_t * out, size_t cap, size_t * out_len) {
  if (out_len == NULL || (out == NULL && cap != 0)
      || (text == NULL && len != 0)) {
    return GUNI_ERR_INVALID;
  }
  *out_len = 0;
  GUNI_NormStream stream;
  GUNI_Result result = guni_norm_stream_init(&stream, form, len, limits);
  if (result != GUNI_OK) {
    return result;
  }
  Copy copy = {out, cap, 0};
  result = drive(&stream, text, allocator, copy_piece, &copy);
  if (result != GUNI_OK) {
    return result;
  }
  *out_len = copy.written;
  return copy.written > cap ? GUNI_ERR_LIMIT : GUNI_OK;
}

GUNI_QuickCheck guni_quick_check_utf16(GUNI_NormForm form,
    const uint16_t * text, size_t len) {
  if ((unsigned)form >= GUNI_NORM_FORM_COUNT || (text == NULL && len != 0)) {
    return GUNI_QC_NO;
  }
  uint8_t last_class = 0;
  GUNI_QuickCheck answer = GUNI_QC_YES;
  size_t offset = 0;
  while (offset < len) {
    uint32_t cp = 0;
    offset += guni_utf16_decode(text + offset, len - offset, &cp);
    uint8_t combining = guni_combining_class(cp);
    if (last_class > combining && combining != 0) {
      return GUNI_QC_NO;
    }
    GUNI_QuickCheck check = guni_quick_check(form, cp);
    if (check == GUNI_QC_NO) {
      return GUNI_QC_NO;
    }
    if (check == GUNI_QC_MAYBE) {
      answer = GUNI_QC_MAYBE;
    }
    last_class = combining;
  }
  return answer;
}

GUNI_Result guni_is_normalized_utf16(GUNI_NormForm form,
    const uint16_t * text, size_t len, const GUNI_Limits * limits,
    const GUNI_Allocator * allocator, bool * out) {
  if (out == NULL || (text == NULL && len != 0)) {
    return GUNI_ERR_INVALID;
  }
  *out = false;
  GUNI_NormStream stream;
  GUNI_Result result = guni_norm_stream_init(&stream, form, len, limits);
  if (result != GUNI_OK) {
    return result;
  }
  GUNI_QuickCheck quick = guni_quick_check_utf16(form, text, len);
  if (quick != GUNI_QC_MAYBE) {
    *out = quick == GUNI_QC_YES;
    return GUNI_OK;
  }
  Compare compare = {text, len, 0, true};
  result = drive(&stream, text, allocator, compare_piece, &compare);
  if (result != GUNI_OK) {
    return result;
  }
  *out = compare.same && compare.position == len;
  return GUNI_OK;
}
