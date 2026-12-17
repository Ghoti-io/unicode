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
 * Case mapping over encoded text, a bounded amount of work at a time: the
 * UTF-16 entry points, the resumable stream, and the UTF-8 entry points.
 *
 * One core serves all of them. It reads the text from the beginning, once, and
 * carries what the backward-looking conditions need in two fields, so no
 * condition ever walks back. A condition that looks ahead is a scan that can
 * stop between any two characters and be taken up again, and its answer is
 * kept until the character it was asked about has been written. Those scans do
 * not overlap: each ends at the next starter or the next character that is not
 * case-ignorable, and every character that asks for one is both. The whole
 * text is therefore read at most twice.
 */

#include <ghoti.io/unicode/case.h>
#include <ghoti.io/unicode/break.h>
#include <string.h>
#include "../char/tables/tables.h"
#include "case_internal.h"

/** What a skipped run of ill-formed bytes reads as. */
#define NOTHING UINT32_MAX

/** What the last character of combining class 0 or 230 was. */
enum { RELEVANT_OTHER = 0, RELEVANT_SOFT_DOTTED, RELEVANT_CAPITAL_I };

/** Where a forward-looking condition has got to. */
enum { AHEAD_NONE = 0, AHEAD_SCANNING, AHEAD_ANSWERED };

/** The text being read: exactly one of the two pointers is set. */
typedef struct {
  const uint16_t * utf16;
  const char * utf8;
  size_t length;
  GUNI_Invalid policy;
} Source;

/** Where the output goes. */
typedef struct {
  uint16_t * utf16;
  char * utf8;
  size_t capacity;
  size_t written;
  bool stop_when_full; ///< Stop, rather than count on past the capacity.
} Sink;

/**
 * Read at @p at. Returns the units consumed; @p cp is NOTHING for bytes the
 * policy skips, and @p valid is false only for ill-formed UTF-8.
 */
static size_t read_at(const Source * source, size_t at, uint32_t * cp,
    bool * valid) {
  *valid = true;
  if (source->utf16 != NULL) {
    return guni_utf16_decode(source->utf16 + at, source->length - at, cp);
  }
  size_t used = guni_utf8_decode(source->utf8 + at, source->length - at, cp,
      valid);
  if (!*valid) {
    *cp = source->policy == GUNI_INVALID_SKIP
        ? NOTHING
        : GUNI_REPLACEMENT_CHARACTER;
  }
  return used;
}

/** The condition @p cp needs to look ahead for, or GUNI_CASE_COND_NONE. */
static uint8_t looks_ahead(uint32_t cp, GUNI_CaseTailoring tailoring) {
  for (size_t index = 0; index < GUNI_CASE_CONDITIONAL_COUNT; ++index) {
    const GuniCaseConditional * entry = &guni_case_conditional[index];
    if (entry->codepoint == cp
        && (entry->language == GUNI_LANG_NONE
            || entry->language == (uint8_t)tailoring)
        && (entry->condition == GUNI_CASE_COND_FINAL_SIGMA
            || entry->condition == GUNI_CASE_COND_MORE_ABOVE
            || entry->condition == GUNI_CASE_COND_NOT_BEFORE_DOT)) {
      return entry->condition;
    }
  }
  return GUNI_CASE_COND_NONE;
}

/** Show one following character to a scan; true when that settles it. */
static bool ahead_sees(GUNI_CaseStream * stream, uint32_t cp) {
  if (stream->condition == GUNI_CASE_COND_FINAL_SIGMA) {
    if (guni_has_property(cp, GUNI_PROP_CASE_IGNORABLE)) {
      return false;
    }
    stream->answer = !guni_has_property(cp, GUNI_PROP_CASED);
    return true;
  }
  uint8_t combining = guni_combining_class(cp);
  if (combining != 0 && combining != 230) {
    return false;
  }
  if (stream->condition == GUNI_CASE_COND_MORE_ABOVE) {
    stream->answer = combining == 230;
  }
  else {
    stream->answer = cp != UINT32_C(0x0307);
  }
  return true;
}

static bool holds_in_stream(uint8_t condition, const void * context) {
  const GUNI_CaseStream * stream = (const GUNI_CaseStream *)context;
  switch (condition) {
    case GUNI_CASE_COND_NONE:
      return true;
    case GUNI_CASE_COND_AFTER_SOFT_DOTTED:
      return stream->relevant == RELEVANT_SOFT_DOTTED;
    case GUNI_CASE_COND_AFTER_I:
      return stream->relevant == RELEVANT_CAPITAL_I;
    case GUNI_CASE_COND_FINAL_SIGMA:
      /* "Preceded by a cased letter" is state; "not followed by one" was
       * scanned for. */
      return stream->after_cased && stream->answer;
    default:
      return stream->answer;
  }
}

/** Remember @p cp for the conditions that look back. */
static void behind_takes(GUNI_CaseStream * stream, uint32_t cp) {
  if (!guni_has_property(cp, GUNI_PROP_CASE_IGNORABLE)) {
    stream->after_cased = guni_has_property(cp, GUNI_PROP_CASED);
  }
  uint8_t combining = guni_combining_class(cp);
  if (combining == 0 || combining == 230) {
    if (guni_has_property(cp, GUNI_PROP_SOFT_DOTTED)) {
      stream->relevant = RELEVANT_SOFT_DOTTED;
    }
    else {
      stream->relevant = cp == UINT32_C(0x0049)
          ? RELEVANT_CAPITAL_I
          : RELEVANT_OTHER;
    }
  }
}

/** Put one character's mapping into the sink; false when it has to wait. */
static bool emit(Sink * sink, const uint32_t * mapped, size_t count) {
  if (sink->utf8 == NULL) {
    uint16_t units[GUNI_CASE_MAX_EXPANSION * GUNI_UTF16_MAX_LENGTH];
    size_t length = 0;
    for (size_t index = 0; index < count; ++index) {
      length += guni_utf16_encode(mapped[index], units + length);
    }
    if (sink->written + length <= sink->capacity) {
      if (length != 0) {
        memcpy(sink->utf16 + sink->written, units,
            length * sizeof(uint16_t));
      }
    }
    else if (sink->stop_when_full) {
      return false;
    }
    sink->written += length;
    return true;
  }
  /* UTF-8 writes whole characters while they fit. */
  for (size_t index = 0; index < count; ++index) {
    char bytes[GUNI_UTF8_MAX_LENGTH];
    size_t used = guni_utf8_encode(mapped[index], bytes);
    if (sink->written + used <= sink->capacity) {
      memcpy(sink->utf8 + sink->written, bytes, used);
    }
    sink->written += used;
  }
  return true;
}

/**
 * Map the characters that begin before @p stop, doing about @p max_work units
 * of work at most. The conditions see the whole of the source.
 *
 * @param column The case column, or -1 for folding.
 */
static GUNI_Result run(const Source * source, GUNI_CaseStream * stream,
    int column, size_t stop, size_t max_work, Sink * sink) {
  GUNI_CaseTailoring tailoring = (GUNI_CaseTailoring)stream->tailoring;
  while (stream->position < stop) {
    if (stream->work >= max_work) {
      break;
    }
    uint32_t cp = 0;
    bool valid = true;
    size_t used = read_at(source, stream->position, &cp, &valid);
    if (!valid && source->policy == GUNI_INVALID_REFUSE) {
      return GUNI_ERR_INVALID;
    }
    if (cp == NOTHING) {
      stream->position += used;
      stream->work += used;
      continue;
    }
    if (column >= 0 && stream->ahead_state != AHEAD_ANSWERED) {
      if (stream->ahead_state == AHEAD_NONE) {
        stream->condition = looks_ahead(cp, tailoring);
        if (stream->condition != GUNI_CASE_COND_NONE) {
          stream->ahead_state = AHEAD_SCANNING;
          stream->ahead = stream->position + used;
        }
      }
      if (stream->ahead_state == AHEAD_SCANNING) {
        while (stream->ahead < source->length && stream->work < max_work) {
          uint32_t next = 0;
          bool next_valid = true;
          size_t width = read_at(source, stream->ahead, &next, &next_valid);
          stream->ahead += width;
          stream->work += width;
          if (next != NOTHING && ahead_sees(stream, next)) {
            stream->ahead_state = AHEAD_ANSWERED;
            break;
          }
        }
        if (stream->ahead_state != AHEAD_ANSWERED) {
          if (stream->ahead < source->length) {
            break;
          }
          /* The text ran out: nothing cased follows, nothing above follows,
           * and no dot follows. */
          stream->answer = stream->condition != GUNI_CASE_COND_MORE_ABOVE;
          stream->ahead_state = AHEAD_ANSWERED;
        }
      }
    }
    uint32_t mapped[GUNI_CASE_MAX_EXPANSION];
    size_t count = column < 0
        ? guni_case_fold_one(cp, stream->op == GUNI_CASE_OP_FOLD_TURKIC,
            mapped)
        : guni_case_map_one(cp, column, tailoring, holds_in_stream, stream,
            mapped);
    if (!emit(sink, mapped, count)) {
      break;
    }
    behind_takes(stream, cp);
    stream->ahead_state = AHEAD_NONE;
    stream->position += used;
    stream->work += used;
  }
  stream->done = stream->position >= source->length;
  return GUNI_OK;
}

static void start(GUNI_CaseStream * stream, GUNI_CaseOp op,
    GUNI_CaseTailoring tailoring, size_t len) {
  memset(stream, 0, sizeof(*stream));
  stream->length = len;
  stream->op = (uint8_t)op;
  stream->tailoring = (uint8_t)tailoring;
  stream->done = len == 0;
}

static int column_of(uint8_t op) {
  if (op == GUNI_CASE_OP_UPPER) {
    return GUNI_CASE_UPPER;
  }
  return op == GUNI_CASE_OP_LOWER ? GUNI_CASE_LOWER : -1;
}

static bool too_long(size_t len, size_t unit, const GUNI_Limits * limits) {
  GUNI_Limits storage;
  if (limits == NULL) {
    guni_limits_default(&storage);
    limits = &storage;
  }
  return len > limits->max_text_bytes / unit;
}

// --------------------------------------------------------------------------
// The stream
// --------------------------------------------------------------------------

GUNI_Result guni_case_stream_init(GUNI_CaseStream * stream, GUNI_CaseOp op,
    GUNI_CaseTailoring tailoring, size_t len, const GUNI_Limits * limits) {
  if (stream == NULL || (unsigned)op >= GUNI_CASE_OP_COUNT) {
    return GUNI_ERR_INVALID;
  }
  if (too_long(len, sizeof(uint16_t), limits)) {
    return GUNI_ERR_LIMIT;
  }
  start(stream, op, tailoring, len);
  return GUNI_OK;
}

GUNI_Result guni_case_stream_step(GUNI_CaseStream * stream,
    const uint16_t * text, size_t max_work, uint16_t * out, size_t cap,
    size_t * out_len) {
  if (stream == NULL || out_len == NULL || out == NULL
      || cap < GUNI_CASE_STREAM_MIN_CAP || max_work == 0
      || (text == NULL && stream->length != 0)) {
    return GUNI_ERR_INVALID;
  }
  Source source = {text, NULL, stream->length, GUNI_INVALID_REFUSE};
  Sink sink = {out, NULL, cap, 0, true};
  stream->work = 0;
  GUNI_Result result = GUNI_OK;
  if (stream->length != 0) {
    result = run(&source, stream, column_of(stream->op), stream->length,
        max_work, &sink);
  }
  *out_len = sink.written;
  return result;
}

// --------------------------------------------------------------------------
// Whole UTF-16 strings
// --------------------------------------------------------------------------

static GUNI_Result map_utf16(const uint16_t * text, size_t len,
    GUNI_CaseOp op, GUNI_CaseTailoring tailoring, const GUNI_Limits * limits,
    uint16_t * out, size_t cap, size_t * out_len) {
  if (out_len == NULL || (out == NULL && cap != 0)
      || (text == NULL && len != 0)) {
    return GUNI_ERR_INVALID;
  }
  *out_len = 0;
  if (too_long(len, sizeof(uint16_t), limits)) {
    return GUNI_ERR_LIMIT;
  }
  GUNI_CaseStream stream;
  start(&stream, op, tailoring, len);
  Source source = {text, NULL, len, GUNI_INVALID_REFUSE};
  Sink sink = {out, NULL, cap, 0, false};
  if (len != 0) {
    GUNI_Result result =
        run(&source, &stream, column_of(stream.op), len, SIZE_MAX, &sink);
    if (result != GUNI_OK) {
      return result;
    }
  }
  *out_len = sink.written;
  return sink.written > cap ? GUNI_ERR_LIMIT : GUNI_OK;
}

GUNI_Result guni_to_upper_utf16(const uint16_t * text, size_t len,
    GUNI_CaseTailoring tailoring, const GUNI_Limits * limits, uint16_t * out,
    size_t cap, size_t * out_len) {
  return map_utf16(text, len, GUNI_CASE_OP_UPPER, tailoring, limits, out, cap,
      out_len);
}

GUNI_Result guni_to_lower_utf16(const uint16_t * text, size_t len,
    GUNI_CaseTailoring tailoring, const GUNI_Limits * limits, uint16_t * out,
    size_t cap, size_t * out_len) {
  return map_utf16(text, len, GUNI_CASE_OP_LOWER, tailoring, limits, out, cap,
      out_len);
}

GUNI_Result guni_case_fold_utf16(const uint16_t * text, size_t len,
    bool turkic, const GUNI_Limits * limits, uint16_t * out, size_t cap,
    size_t * out_len) {
  return map_utf16(text, len,
      turkic ? GUNI_CASE_OP_FOLD_TURKIC : GUNI_CASE_OP_FOLD, GUNI_LANG_NONE,
      limits, out, cap, out_len);
}

bool guni_case_folded_equal_utf16(const uint16_t * left, size_t left_len,
    const uint16_t * right, size_t right_len, bool turkic) {
  if ((left == NULL && left_len != 0) || (right == NULL && right_len != 0)) {
    return false;
  }
  size_t left_at = 0;
  size_t right_at = 0;
  uint32_t left_buffer[GUNI_CASE_MAX_EXPANSION];
  uint32_t right_buffer[GUNI_CASE_MAX_EXPANSION];
  size_t left_held = 0;
  size_t left_taken = 0;
  size_t right_held = 0;
  size_t right_taken = 0;
  for (;;) {
    if (left_taken >= left_held && left_at < left_len) {
      uint32_t cp = 0;
      left_at += guni_utf16_decode(left + left_at, left_len - left_at, &cp);
      left_held = guni_case_fold_one(cp, turkic, left_buffer);
      left_taken = 0;
    }
    if (right_taken >= right_held && right_at < right_len) {
      uint32_t cp = 0;
      right_at +=
          guni_utf16_decode(right + right_at, right_len - right_at, &cp);
      right_held = guni_case_fold_one(cp, turkic, right_buffer);
      right_taken = 0;
    }
    bool have_left = left_taken < left_held;
    bool have_right = right_taken < right_held;
    if (!have_left || !have_right) {
      return have_left == have_right;
    }
    if (left_buffer[left_taken++] != right_buffer[right_taken++]) {
      return false;
    }
  }
}

// --------------------------------------------------------------------------
// UTF-8
// --------------------------------------------------------------------------

/** How much UTF-8 title-casing finds the words of at once. */
#define GUNI_CASE_CHUNK 512

static GUNI_Result check_utf8(const char * text, size_t len,
    const GUNI_Limits * limits, const char * out, size_t cap,
    size_t * out_len) {
  if (out_len == NULL || (out == NULL && cap != 0)
      || (text == NULL && len != 0)) {
    return GUNI_ERR_INVALID;
  }
  *out_len = 0;
  return too_long(len, 1, limits) ? GUNI_ERR_LIMIT : GUNI_OK;
}

static GUNI_Result map_utf8(const char * text, size_t len, GUNI_Invalid policy,
    GUNI_CaseOp op, GUNI_CaseTailoring tailoring, const GUNI_Limits * limits,
    char * out, size_t cap, size_t * out_len) {
  GUNI_Result result = check_utf8(text, len, limits, out, cap, out_len);
  if (result != GUNI_OK || len == 0) {
    return result;
  }
  GUNI_CaseStream stream;
  start(&stream, op, tailoring, len);
  Source source = {NULL, text, len, policy};
  /* A NULL buffer is a preflight, and emit() tells the two sinks apart by
   * which pointer is set. */
  char nowhere;
  Sink sink = {NULL, out != NULL ? out : &nowhere, cap, 0, false};
  result = run(&source, &stream, column_of(stream.op), len, SIZE_MAX, &sink);
  if (result != GUNI_OK) {
    return result;
  }
  *out_len = sink.written;
  return sink.written > cap ? GUNI_ERR_LIMIT : GUNI_OK;
}

GUNI_Result guni_to_upper_utf8(const char * text, size_t len,
    GUNI_Invalid policy, GUNI_CaseTailoring tailoring,
    const GUNI_Limits * limits, char * out, size_t cap, size_t * out_len) {
  return map_utf8(text, len, policy, GUNI_CASE_OP_UPPER, tailoring, limits,
      out, cap, out_len);
}

GUNI_Result guni_to_lower_utf8(const char * text, size_t len,
    GUNI_Invalid policy, GUNI_CaseTailoring tailoring,
    const GUNI_Limits * limits, char * out, size_t cap, size_t * out_len) {
  return map_utf8(text, len, policy, GUNI_CASE_OP_LOWER, tailoring, limits,
      out, cap, out_len);
}

GUNI_Result guni_case_fold_utf8(const char * text, size_t len,
    GUNI_Invalid policy, bool turkic, const GUNI_Limits * limits, char * out,
    size_t cap, size_t * out_len) {
  return map_utf8(text, len, policy,
      turkic ? GUNI_CASE_OP_FOLD_TURKIC : GUNI_CASE_OP_FOLD, GUNI_LANG_NONE,
      limits, out, cap, out_len);
}

/*
 * Title-casing needs to know which characters begin a word, which takes a byte
 * of state for each, so the words are found a chunk at a time - and a chunk
 * ends at a word boundary, so that no word is split. The mapping itself is the
 * core's, over the whole text: a condition that looks past a chunk's edge
 * sees what is there.
 */
GUNI_Result guni_to_title_utf8(const char * text, size_t len,
    GUNI_Invalid policy, GUNI_CaseTailoring tailoring,
    const GUNI_Limits * limits, char * out, size_t cap, size_t * out_len) {
  GUNI_Result result = check_utf8(text, len, limits, out, cap, out_len);
  if (result != GUNI_OK || len == 0) {
    return result;
  }
  GUNI_BreakOptions words;
  memset(&words, 0, sizeof(words));
  words.kind = GUNI_BREAK_WORD;

  GUNI_CaseStream stream;
  start(&stream, GUNI_CASE_OP_LOWER, tailoring, len);
  Source source = {NULL, text, len, policy};
  char nowhere;
  Sink sink = {NULL, out != NULL ? out : &nowhere, cap, 0, false};

  uint32_t chunk[GUNI_CASE_CHUNK];
  unsigned char starts[GUNI_CASE_CHUNK];
  while (stream.position < len) {
    /* Fill a chunk, remembering the last word boundary it contained. */
    size_t count = 0;
    size_t scan = stream.position;
    size_t boundary_count = 0;
    size_t boundary_offset = scan;
    while (scan < len && count < GUNI_CASE_CHUNK) {
      uint32_t cp = 0;
      bool valid = true;
      size_t used = read_at(&source, scan, &cp, &valid);
      if (!valid && policy == GUNI_INVALID_REFUSE) {
        return GUNI_ERR_INVALID;
      }
      if (cp != NOTHING) {
        if (count != 0 && guni_break_at(&words, text, len, scan)) {
          boundary_count = count;
          boundary_offset = scan;
        }
        chunk[count++] = cp;
      }
      scan += used;
    }
    size_t take = count;
    size_t end = scan;
    if (scan < len) {
      if (boundary_count == 0) {
        /* A single word longer than the buffer. Refused rather than split:
         * splitting it would change the answer, which is worse. */
        return GUNI_ERR_LIMIT;
      }
      take = boundary_count;
      end = boundary_offset;
    }
    guni_case_title_starts(chunk, take, starts);
    for (size_t index = 0; stream.position < end;) {
      uint32_t cp = 0;
      bool valid = true;
      size_t used = read_at(&source, stream.position, &cp, &valid);
      int column = GUNI_CASE_LOWER;
      if (cp != NOTHING && starts[index++]) {
        column = GUNI_CASE_TITLE;
      }
      result = run(&source, &stream, column, stream.position + used, SIZE_MAX,
          &sink);
      if (result != GUNI_OK) {
        return result;
      }
    }
  }
  *out_len = sink.written;
  return sink.written > cap ? GUNI_ERR_LIMIT : GUNI_OK;
}
