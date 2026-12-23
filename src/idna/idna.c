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
 * UTS #46 processing, and IDNA2008's validity rules over the same steps.
 *
 * A name is worked on as codepoints in one buffer: mapped, normalized, and
 * then each `xn--` label replaced by what it encodes, which is never longer.
 * After that the buffer is the Unicode form of the whole name, and the rules
 * are applied to it. The bidi rule needs that order: it holds for every label
 * as soon as one label of the name is right to left.
 */

#include <ghoti.io/unicode/bidi.h>
#include <ghoti.io/unicode/char.h>
#include <ghoti.io/unicode/idna.h>
#include <ghoti.io/unicode/norm.h>
#include <ghoti.io/unicode/utf.h>
#include <string.h>
#include "tables/idna_tables.h"

#define MAX_NAME_OCTETS 253
#define MAX_LABEL_OCTETS 63

#define ALL_FLAGS                                                             \
  ((uint32_t)(GUNI_IDNA_ANY_HYPHENS | GUNI_IDNA_ANY_BIDI                      \
      | GUNI_IDNA_ANY_JOINERS | GUNI_IDNA_ANY_ASCII | GUNI_IDNA_ANY_LENGTH))

/* A name as codepoints. */
typedef struct {
  uint32_t cps[GUNI_IDNA_MAX_CODEPOINTS];
  size_t len;
} Name;

/* Where a result is written. `len` goes on past `cap`, so that the length
 * needed is known. */
typedef struct {
  char * out;
  size_t cap;
  size_t len;
} Sink;

static void put(Sink * sink, char c) {
  if (sink->len < sink->cap) {
    sink->out[sink->len] = c;
  }
  sink->len++;
}

// ===========================================================================
// Tables
// ===========================================================================

static const GuniIdnaRange * find(
    const GuniIdnaRange * ranges, size_t count, uint32_t cp) {
  size_t lo = 0;
  size_t hi = count;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    if (cp < ranges[mid].lo) {
      hi = mid;
    }
    else if (cp > ranges[mid].hi) {
      lo = mid + 1;
    }
    else {
      return &ranges[mid];
    }
  }
  return NULL;
}

static const GuniIdnaRange * uts46(uint32_t cp) {
  return find(guni_uts46_ranges, guni_uts46_range_count, cp);
}

static bool idna_is_virama(uint32_t cp) {
  return guni_combining_class(cp) == 9;
}

// ===========================================================================
// Punycode, RFC 3492
// ===========================================================================

#define PUNY_BASE 36
#define PUNY_TMIN 1
#define PUNY_TMAX 26
#define PUNY_SKEW 38
#define PUNY_DAMP 700
#define PUNY_INITIAL_BIAS 72
#define PUNY_INITIAL_N 128

static uint32_t puny_adapt(uint32_t delta, uint32_t numpoints, bool first) {
  uint32_t k = 0;
  delta = first ? delta / PUNY_DAMP : delta / 2;
  delta += delta / numpoints;
  while (delta > ((PUNY_BASE - PUNY_TMIN) * PUNY_TMAX) / 2) {
    delta /= PUNY_BASE - PUNY_TMIN;
    k += PUNY_BASE;
  }
  return k + (PUNY_BASE - PUNY_TMIN + 1) * delta / (delta + PUNY_SKEW);
}

/* In lower case only: the name has been folded by now. */
static bool puny_digit(uint32_t c, uint32_t * out) {
  if (c >= 'a' && c <= 'z') {
    *out = c - 'a';
    return true;
  }
  if (c >= '0' && c <= '9') {
    *out = c - '0' + 26;
    return true;
  }
  return false;
}

static char puny_char(uint32_t d) {
  return (char)(d < 26 ? 'a' + d : '0' + (d - 26));
}

/*
 * Decode what follows "xn--". `out` holds `len` codepoints, which is always
 * enough: every codepoint takes at least one character to write.
 */
static bool puny_decode(
    const uint32_t * in, size_t len, uint32_t * out, size_t * out_len) {
  uint32_t n = PUNY_INITIAL_N;
  uint32_t i = 0;
  uint32_t bias = PUNY_INITIAL_BIAS;
  size_t written = 0;
  size_t at = 0;

  /* What is before the last hyphen is literal. A hyphen with nothing before
   * it is not consumed (section 6.2), and it is not a digit either. */
  for (size_t k = len; k > 0; k--) {
    if (in[k - 1] == '-') {
      written = k - 1;
      break;
    }
  }
  for (size_t k = 0; k < written; k++) {
    out[k] = in[k];
  }
  if (written > 0) {
    at = written + 1;
  }

  while (at < len) {
    uint32_t old = i;
    uint32_t w = 1;
    for (uint32_t k = PUNY_BASE;; k += PUNY_BASE) {
      uint32_t digit;
      if (at >= len || !puny_digit(in[at++], &digit)) {
        return false;
      }
      if (digit > (UINT32_MAX - i) / w) {
        return false;
      }
      i += digit * w;
      uint32_t t = k <= bias ? PUNY_TMIN
          : (k >= bias + PUNY_TMAX ? PUNY_TMAX : k - bias);
      if (digit < t) {
        break;
      }
      if (w > UINT32_MAX / (PUNY_BASE - t)) {
        return false;
      }
      w *= PUNY_BASE - t;
    }
    uint32_t count = (uint32_t)written + 1;
    bias = puny_adapt(i - old, count, old == 0);
    if (i / count > GUNI_MAX_CODEPOINT - n) {
      return false;
    }
    n += i / count;
    i %= count;
    if (n >= 0xD800 && n <= 0xDFFF) {
      return false;
    }
    memmove(out + i + 1, out + i, (written - i) * sizeof(*out));
    out[i++] = n;
    written++;
  }
  *out_len = written;
  return true;
}

/*
 * Encode a label. The arithmetic cannot overflow: the largest delta is the
 * number of codepoints times GUNI_IDNA_MAX_CODEPOINTS + 1, and that is under
 * 2^31.
 */
static void puny_encode(const uint32_t * in, size_t len, Sink * sink) {
  uint32_t n = PUNY_INITIAL_N;
  uint32_t delta = 0;
  uint32_t bias = PUNY_INITIAL_BIAS;
  uint32_t handled = 0;

  for (size_t k = 0; k < len; k++) {
    if (in[k] < 0x80) {
      put(sink, (char)in[k]);
      handled++;
    }
  }
  uint32_t basic = handled;
  if (basic > 0) {
    put(sink, '-');
  }

  while (handled < len) {
    uint32_t next = UINT32_MAX;
    for (size_t k = 0; k < len; k++) {
      if (in[k] >= n && in[k] < next) {
        next = in[k];
      }
    }
    delta += (next - n) * (handled + 1);
    n = next;
    for (size_t k = 0; k < len; k++) {
      if (in[k] < n) {
        delta++;
      }
      if (in[k] != n) {
        continue;
      }
      uint32_t q = delta;
      for (uint32_t base = PUNY_BASE;; base += PUNY_BASE) {
        uint32_t t = base <= bias ? PUNY_TMIN
            : (base >= bias + PUNY_TMAX ? PUNY_TMAX : base - bias);
        if (q < t) {
          break;
        }
        put(sink, puny_char(t + (q - t) % (PUNY_BASE - t)));
        q = (q - t) / (PUNY_BASE - t);
      }
      put(sink, puny_char(q));
      bias = puny_adapt(delta, handled + 1, handled == basic);
      delta = 0;
      handled++;
    }
    delta++;
    n++;
  }
}

// ===========================================================================
// RFC 5892 appendix A, the contextual rules
// ===========================================================================

static bool idna_contextj(const uint32_t * cps, size_t len, size_t at) {
  uint32_t cp = cps[at];
  if (cp == 0x200D) { // ZERO WIDTH JOINER, rule A.2
    return at > 0 && idna_is_virama(cps[at - 1]);
  }
  if (cp != 0x200C) {
    return false;
  }
  // ZERO WIDTH NON-JOINER, rule A.1: a virama before it, or the joining-type
  // pattern (L|D) T* ZWNJ T* (R|D) around it.
  if (at > 0 && idna_is_virama(cps[at - 1])) {
    return true;
  }
  size_t i = at;
  while (i > 0 && guni_joining_type(cps[i - 1]) == GUNI_JT_T) {
    i--;
  }
  if (i == 0) {
    return false;
  }
  uint32_t before = guni_joining_type(cps[i - 1]);
  if (before != GUNI_JT_L && before != GUNI_JT_D) {
    return false;
  }
  size_t j = at + 1;
  while (j < len && guni_joining_type(cps[j]) == GUNI_JT_T) {
    j++;
  }
  if (j >= len) {
    return false;
  }
  uint32_t after = guni_joining_type(cps[j]);
  return after == GUNI_JT_R || after == GUNI_JT_D;
}

static bool idna_contexto(const uint32_t * cps, size_t len, size_t at) {
  uint32_t cp = cps[at];
  switch (cp) {
  case 0x00B7: // MIDDLE DOT, rule A.3
    return at > 0 && at + 1 < len && cps[at - 1] == 0x006C
        && cps[at + 1] == 0x006C;
  case 0x0375: // GREEK LOWER NUMERAL SIGN, rule A.4
    return at + 1 < len && guni_script(cps[at + 1]) == GUNI_SCRIPT_GREEK;
  case 0x05F3: // HEBREW PUNCTUATION GERESH, rule A.5
  case 0x05F4: // HEBREW PUNCTUATION GERSHAYIM, rule A.6
    return at > 0 && guni_script(cps[at - 1]) == GUNI_SCRIPT_HEBREW;
  case 0x30FB: { // KATAKANA MIDDLE DOT, rule A.7
    for (size_t i = 0; i < len; i++) {
      uint32_t script = guni_script(cps[i]);
      if (script == GUNI_SCRIPT_HIRAGANA
          || script == GUNI_SCRIPT_KATAKANA
          || script == GUNI_SCRIPT_HAN) {
        return true;
      }
    }
    return false;
  }
  default:
    break;
  }
  if (cp >= 0x0660 && cp <= 0x0669) { // ARABIC-INDIC DIGITS, rule A.8
    for (size_t i = 0; i < len; i++) {
      if (cps[i] >= 0x06F0 && cps[i] <= 0x06F9) {
        return false;
      }
    }
    return true;
  }
  if (cp >= 0x06F0 && cp <= 0x06F9) { // EXTENDED ARABIC-INDIC, rule A.9
    for (size_t i = 0; i < len; i++) {
      if (cps[i] >= 0x0660 && cps[i] <= 0x0669) {
        return false;
      }
    }
    return true;
  }
  return false;
}

// ===========================================================================
// RFC 5893, the bidi rule
// ===========================================================================

static bool idna_label_has_rtl(const uint32_t * cps, size_t len) {
  for (size_t i = 0; i < len; i++) {
    uint32_t class = guni_bidi_class(cps[i]);
    if (class == GUNI_BIDI_R || class == GUNI_BIDI_AL
        || class == GUNI_BIDI_AN) {
      return true;
    }
  }
  return false;
}

/*
 * RFC 5893 section 2, applied to every label once any label in the name has
 * shown the name to be a bidi domain name. The direction of a label is the
 * class of its first character, which is why "0a.א" fails: the name is a bidi
 * domain name because of the second label, and the first label then starts
 * with a digit, which is neither L nor R nor AL.
 */
static bool idna_bidi_label_valid(const uint32_t * cps, size_t len) {
  if (len == 0) {
    return false;
  }
  uint32_t first = guni_bidi_class(cps[0]);
  size_t last = len;
  while (last > 0 && guni_bidi_class(cps[last - 1]) == GUNI_BIDI_NSM) {
    last--; // trailing combining marks do not decide the ending class
  }
  if (last == 0) {
    return false;
  }
  uint32_t ending = guni_bidi_class(cps[last - 1]);

  if (first == GUNI_BIDI_R || first == GUNI_BIDI_AL) {
    bool has_en = false;
    bool has_an = false;
    for (size_t i = 0; i < len; i++) {
      switch (guni_bidi_class(cps[i])) {
      case GUNI_BIDI_R:
      case GUNI_BIDI_AL:
      case GUNI_BIDI_ES:
      case GUNI_BIDI_CS:
      case GUNI_BIDI_ET:
      case GUNI_BIDI_ON:
      case GUNI_BIDI_BN:
      case GUNI_BIDI_NSM:
        break;
      case GUNI_BIDI_EN:
        has_en = true;
        break;
      case GUNI_BIDI_AN:
        has_an = true;
        break;
      default:
        return false;
      }
    }
    if (has_en && has_an) {
      return false; // rule 4: not both kinds of digit
    }
    return ending == GUNI_BIDI_R || ending == GUNI_BIDI_AL
        || ending == GUNI_BIDI_EN || ending == GUNI_BIDI_AN;
  }
  if (first == GUNI_BIDI_L) {
    for (size_t i = 0; i < len; i++) {
      switch (guni_bidi_class(cps[i])) {
      case GUNI_BIDI_L:
      case GUNI_BIDI_EN:
      case GUNI_BIDI_ES:
      case GUNI_BIDI_CS:
      case GUNI_BIDI_ET:
      case GUNI_BIDI_ON:
      case GUNI_BIDI_BN:
      case GUNI_BIDI_NSM:
        break;
      default:
        return false;
      }
    }
    return ending == GUNI_BIDI_L || ending == GUNI_BIDI_EN;
  }
  return false; // rule 1: a label starts L, R or AL and nothing else
}

// ===========================================================================
// Processing
// ===========================================================================

/* UTS #46 section 4, steps 1 and 2: map, and normalize to NFC. */
static GUNI_Result map_and_normalize(
    const char * text, size_t len, Name * name) {
  uint32_t mapped[GUNI_IDNA_MAX_CODEPOINTS];
  size_t count = 0;
  for (size_t at = 0; at < len;) {
    uint32_t cp;
    bool valid;
    at += guni_utf8_decode(text + at, len - at, &cp, &valid);
    if (!valid) {
      return GUNI_ERR_INVALID;
    }
    const GuniIdnaRange * range = uts46(cp);
    const uint32_t * from = &cp;
    size_t n = 1;
    if (range && range->value != GUNI_UTS46_DISALLOWED) {
      from = guni_uts46_pool + range->offset;
      n = range->length; /* 0 when ignored */
    }
    if (n > GUNI_IDNA_MAX_CODEPOINTS - count) {
      return GUNI_ERR_LIMIT;
    }
    for (size_t i = 0; i < n; i++) {
      mapped[count++] = from[i];
    }
  }

  uint32_t normal[GUNI_IDNA_MAX_CODEPOINTS * GUNI_NORM_MAX_EXPANSION_NFC];
  size_t normal_len = 0;
  GUNI_Result result = guni_normalize(GUNI_NFC, mapped, count, NULL, normal,
      sizeof(normal) / sizeof(normal[0]), &normal_len);
  if (result != GUNI_OK) {
    return result;
  }
  if (normal_len > GUNI_IDNA_MAX_CODEPOINTS) {
    return GUNI_ERR_LIMIT;
  }
  memcpy(name->cps, normal, normal_len * sizeof(normal[0]));
  name->len = normal_len;
  return GUNI_OK;
}

/* The end of the label that starts at `at`: a full stop, or the end. */
static size_t label_end(const Name * name, size_t at) {
  while (at < name->len && name->cps[at] != '.') {
    at++;
  }
  return at;
}

static bool has_ace_prefix(const uint32_t * cps, size_t len) {
  return len >= 4 && cps[0] == 'x' && cps[1] == 'n' && cps[2] == '-'
      && cps[3] == '-';
}

static bool is_ascii(const uint32_t * cps, size_t len) {
  for (size_t i = 0; i < len; i++) {
    if (cps[i] >= 0x80) {
      return false;
    }
  }
  return true;
}

/*
 * Step 4's conversion: replace each `xn--` label by what it encodes. The
 * result has to be NFC with a character past ASCII in it, and no full stop,
 * so that the labels can still be told apart afterward.
 */
static bool decode_labels(Name * name) {
  size_t kept = 0;
  for (size_t at = 0;; at++) {
    size_t end = label_end(name, at);
    const uint32_t * label = name->cps + at;
    size_t len = end - at;
    uint32_t decoded[GUNI_IDNA_MAX_CODEPOINTS];
    if (has_ace_prefix(label, len)) {
      size_t n = 0;
      bool normal = false;
      if (!is_ascii(label, len)
          || !puny_decode(label + 4, len - 4, decoded, &n)
          || is_ascii(decoded, n)
          || guni_is_normalized(GUNI_NFC, decoded, n, NULL, &normal) != GUNI_OK
          || !normal) {
        return false;
      }
      for (size_t i = 0; i < n; i++) {
        if (decoded[i] == '.') {
          return false;
        }
      }
      label = decoded;
      len = n;
    }
    memmove(name->cps + kept, label, len * sizeof(*label));
    kept += len;
    if (end == name->len) {
      break;
    }
    name->cps[kept++] = '.';
    at = end;
  }
  name->len = kept;
  return true;
}

static bool is_mark(uint32_t cp) {
  return (guni_general_category_mask(cp) & GUNI_GC_MASK_M) != 0;
}

/* No hyphen in the third and fourth places, at the start or at the end. */
static bool hyphens_valid(const uint32_t * cps, size_t len) {
  return cps[0] != '-' && cps[len - 1] != '-'
      && !(len >= 4 && cps[2] == '-' && cps[3] == '-');
}

static bool is_std3(uint32_t cp) {
  return (cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9') || cp == '-';
}

/* UTS #46 section 4.1, for a label that is not empty. */
static bool uts46_label_valid(
    const uint32_t * cps, size_t len, uint32_t flags, bool bidi) {
  if (flags & GUNI_IDNA_ANY_HYPHENS) {
    if (has_ace_prefix(cps, len)) {
      return false;
    }
  }
  else if (!hyphens_valid(cps, len)) {
    return false;
  }
  if (is_mark(cps[0])) {
    return false;
  }
  for (size_t i = 0; i < len; i++) {
    uint32_t cp = cps[i];
    if (uts46(cp)) {
      return false;
    }
    if (cp < 0x80 && !(flags & GUNI_IDNA_ANY_ASCII) && !is_std3(cp)) {
      return false;
    }
    if ((cp == 0x200C || cp == 0x200D) && !(flags & GUNI_IDNA_ANY_JOINERS)
        && !idna_contextj(cps, len, i)) {
      return false;
    }
  }
  return !bidi || idna_bidi_label_valid(cps, len);
}

/* RFC 5891 section 4.2, for a label that is not empty. */
static bool idna2008_label_valid(
    const uint32_t * cps, size_t len, bool bidi) {
  if (is_ascii(cps, len)) {
    if (cps[0] == '-' || cps[len - 1] == '-') {
      return false;
    }
  }
  else if (!hyphens_valid(cps, len) || is_mark(cps[0])) {
    return false;
  }
  for (size_t i = 0; i < len; i++) {
    const GuniIdnaRange * range =
        find(guni_idna2008_ranges, guni_idna2008_range_count, cps[i]);
    if (!range
        || (range->value == GUNI_IDNA2008_CONTEXTJ
            && !idna_contextj(cps, len, i))
        || (range->value == GUNI_IDNA2008_CONTEXTO
            && !idna_contexto(cps, len, i))) {
      return false;
    }
  }
  return !bidi || idna_bidi_label_valid(cps, len);
}

/*
 * Write the name's ASCII form. Answers false when `lengths` is set and a
 * label or the name has a length the DNS has no room for.
 */
static bool encode_name(const Name * name, bool lengths, Sink * sink) {
  bool fits = true;
  for (size_t at = 0;; at++) {
    size_t end = label_end(name, at);
    const uint32_t * label = name->cps + at;
    size_t before = sink->len;
    if (is_ascii(label, end - at)) {
      for (size_t i = at; i < end; i++) {
        put(sink, (char)name->cps[i]);
      }
    }
    else {
      put(sink, 'x');
      put(sink, 'n');
      put(sink, '-');
      put(sink, '-');
      puny_encode(label, end - at, sink);
    }
    size_t octets = sink->len - before;
    if (octets == 0 || octets > MAX_LABEL_OCTETS) {
      fits = false;
    }
    if (end == name->len) {
      break;
    }
    put(sink, '.');
    at = end;
  }
  return !lengths || (fits && sink->len <= MAX_NAME_OCTETS);
}

/* UTS #46 section 4, all of it. */
static GUNI_Result process(const char * text, size_t len, uint32_t flags,
    const GUNI_Limits * limits, Name * name) {
  GUNI_Limits defaults;
  if (!limits) {
    guni_limits_default(&defaults);
    limits = &defaults;
  }
  if ((!text && len > 0) || (flags & ~ALL_FLAGS)) {
    return GUNI_ERR_INVALID;
  }
  if (len > limits->max_text_bytes) {
    return GUNI_ERR_LIMIT;
  }
  GUNI_Result result = map_and_normalize(text, len, name);
  if (result != GUNI_OK) {
    return result;
  }
  if (!decode_labels(name)) {
    return GUNI_ERR_CORRUPT;
  }
  bool bidi = !(flags & GUNI_IDNA_ANY_BIDI)
      && idna_label_has_rtl(name->cps, name->len);
  for (size_t at = 0; at < name->len; at++) {
    size_t end = label_end(name, at);
    if (end > at
        && !uts46_label_valid(name->cps + at, end - at, flags, bidi)) {
      return GUNI_ERR_CORRUPT;
    }
    at = end;
  }
  return GUNI_OK;
}

GUNI_API GUNI_Result guni_idna_to_ascii(const char * text, size_t len,
    uint32_t flags, const GUNI_Limits * limits, char * out, size_t cap,
    size_t * out_len) {
  if (!out_len) {
    return GUNI_ERR_INVALID;
  }
  *out_len = 0;
  if (!out && cap > 0) {
    return GUNI_ERR_INVALID;
  }
  Name name;
  GUNI_Result result = process(text, len, flags, limits, &name);
  if (result != GUNI_OK) {
    return result;
  }
  Sink sink = {out, cap, 0};
  if (!encode_name(&name, !(flags & GUNI_IDNA_ANY_LENGTH), &sink)) {
    return GUNI_ERR_CORRUPT;
  }
  *out_len = sink.len;
  return sink.len > cap ? GUNI_ERR_LIMIT : GUNI_OK;
}

GUNI_API GUNI_Result guni_idna_to_unicode(const char * text, size_t len,
    uint32_t flags, const GUNI_Limits * limits, char * out, size_t cap,
    size_t * out_len) {
  if (!out_len) {
    return GUNI_ERR_INVALID;
  }
  *out_len = 0;
  if (!out && cap > 0) {
    return GUNI_ERR_INVALID;
  }
  Name name;
  GUNI_Result result = process(text, len, flags, limits, &name);
  if (result != GUNI_OK) {
    return result;
  }
  return guni_utf8_from_codepoints(
      name.cps, name.len, GUNI_INVALID_REFUSE, out, cap, out_len);
}

GUNI_API bool guni_idna2008_is_hostname(
    const char * text, size_t len, bool unicode_labels) {
  if (!text || len == 0) {
    return false;
  }
  Name name;
  if (unicode_labels) {
    if (map_and_normalize(text, len, &name) != GUNI_OK) {
      return false;
    }
  }
  else {
    if (len > MAX_NAME_OCTETS) {
      return false;
    }
    for (size_t i = 0; i < len; i++) {
      unsigned char c = (unsigned char)text[i];
      if (c >= 0x80) {
        return false;
      }
      name.cps[i] = c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
    }
    name.len = len;
  }
  if (!decode_labels(&name)) {
    return false;
  }
  /* Before the labels are looked at: it is what refuses an empty one. */
  Sink sink = {NULL, 0, 0};
  if (!encode_name(&name, true, &sink)) {
    return false;
  }
  bool bidi = idna_label_has_rtl(name.cps, name.len);
  for (size_t at = 0; at < name.len; at++) {
    size_t end = label_end(&name, at);
    if (!idna2008_label_valid(name.cps + at, end - at, bidi)) {
      return false;
    }
    at = end;
  }
  return true;
}
