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
 * This library's half of utf16_diff.py, on the same protocol as icu_utf16.cpp.
 *
 * Each request is answered through the resumable stream with a small budget,
 * and checked here against the whole-text function, so that the comparison
 * with ICU covers both.
 */

#include <ghoti.io/unicode/unicode.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_UNITS 16384
#define MAX_OUT (MAX_UNITS * 18 + 16)

static uint16_t in[MAX_UNITS];
static uint16_t whole[MAX_OUT];
static uint16_t stepped[MAX_OUT];
static uint32_t work[2 * MAX_UNITS * 18];
static char line[MAX_UNITS * 4 + 64];

static void die(const char * why) {
  fprintf(stderr, "guni_utf16_ask: %s: %.80s\n", why, line);
  exit(1);
}

static GUNI_NormForm form_of(const char * op) {
  if (strcmp(op, "nfc") == 0) {
    return GUNI_NFC;
  }
  if (strcmp(op, "nfd") == 0) {
    return GUNI_NFD;
  }
  if (strcmp(op, "nfkc") == 0) {
    return GUNI_NFKC;
  }
  if (strcmp(op, "nfkd") == 0) {
    return GUNI_NFKD;
  }
  return GUNI_NORM_FORM_COUNT;
}

int main(void) {
  size_t requests = 0;
  while (fgets(line, sizeof(line), stdin) != NULL) {
    line[strcspn(line, "\n")] = '\0';
    char op[8];
    char locale[8];
    int start = 0;
    if (sscanf(line, "%7s %7s %n", op, locale, &start) != 2) {
      die("not a request");
    }
    const char * hex = line + start;
    size_t len = strlen(hex) / 4;
    if (len > MAX_UNITS) {
      die("too long");
    }
    for (size_t index = 0; index < len; ++index) {
      char unit[5] = {0};
      memcpy(unit, hex + 4 * index, 4);
      in[index] = (uint16_t)strtoul(unit, NULL, 16);
    }
    GUNI_CaseTailoring tailoring = GUNI_LANG_NONE;
    if (strcmp(locale, "tr") == 0 || strcmp(locale, "az") == 0) {
      tailoring = GUNI_LANG_TURKIC;
    }
    else if (strcmp(locale, "lt") == 0) {
      tailoring = GUNI_LANG_LITHUANIAN;
    }
    size_t budget = 1 + requests % 7;
    ++requests;

    size_t length = 0;
    size_t total = 0;
    GUNI_NormForm form = form_of(op);
    if (form != GUNI_NORM_FORM_COUNT) {
      if (guni_normalize_utf16(form, in, len, NULL, NULL, whole, MAX_OUT,
              &length) != GUNI_OK) {
        die("normalize");
      }
      GUNI_NormStream stream;
      if (guni_norm_stream_init(&stream, form, len, NULL) != GUNI_OK) {
        die("init");
      }
      size_t work_cap = 0;
      while (!stream.done) {
        size_t written = 0;
        GUNI_Result result = guni_norm_stream_step(&stream, in, work, work_cap,
            budget, stepped + total, 2 + requests % 3, &written);
        total += written;
        if (result == GUNI_ERR_LIMIT) {
          work_cap = stream.work_needed;
          if (work_cap > sizeof(work) / sizeof(*work)) {
            die("work buffer");
          }
        }
        else if (result != GUNI_OK) {
          die("step");
        }
      }
    }
    else {
      GUNI_CaseOp which = GUNI_CASE_OP_UPPER;
      GUNI_Result result;
      if (strcmp(op, "upper") == 0) {
        result = guni_to_upper_utf16(in, len, tailoring, NULL, whole, MAX_OUT,
            &length);
      }
      else if (strcmp(op, "lower") == 0) {
        which = GUNI_CASE_OP_LOWER;
        result = guni_to_lower_utf16(in, len, tailoring, NULL, whole, MAX_OUT,
            &length);
      }
      else {
        bool turkic = strcmp(op, "foldt") == 0;
        which = turkic ? GUNI_CASE_OP_FOLD_TURKIC : GUNI_CASE_OP_FOLD;
        result = guni_case_fold_utf16(in, len, turkic, NULL, whole, MAX_OUT,
            &length);
      }
      if (result != GUNI_OK) {
        die("map");
      }
      GUNI_CaseStream stream;
      if (guni_case_stream_init(&stream, which, tailoring, len, NULL)
          != GUNI_OK) {
        die("init");
      }
      while (!stream.done) {
        size_t written = 0;
        if (guni_case_stream_step(&stream, in, budget, stepped + total,
                GUNI_CASE_STREAM_MIN_CAP, &written) != GUNI_OK) {
          die("step");
        }
        total += written;
      }
    }
    if (total != length
        || memcmp(whole, stepped, length * sizeof(uint16_t)) != 0) {
      die("the stream and the whole-text call differ");
    }
    printf("%s\t%s\t%s\t", op, locale, hex);
    for (size_t index = 0; index < length; ++index) {
      printf("%04X", (unsigned)whole[index]);
    }
    putchar('\n');
  }
  return 0;
}
