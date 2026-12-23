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
 * Internationalized host names: UTS #46 (Unicode IDNA Compatibility
 * Processing) and the validity rules of IDNA2008, RFC 5890 to 5893.
 *
 * The two answer different questions. UTS #46 turns what a person typed into
 * the name to look up, folding case and width on the way, and it admits
 * characters such as U+2665 that IDNA2008 does not. guni_idna_to_ascii() and
 * guni_idna_to_unicode() are UTS #46's ToASCII and ToUnicode. IDNA2008 says
 * which names are valid, and guni_idna2008_is_hostname() answers that.
 *
 * Processing is nontransitional: sharp s, final sigma and the two zero width
 * joiners are kept. The transitional form is deprecated and not offered.
 */

#ifndef GHOTI_IO_GUNI_IDNA_H
#define GHOTI_IO_GUNI_IDNA_H

#include <ghoti.io/unicode/core.h>
#include <ghoti.io/unicode/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief The longest name the functions here work on, in codepoints, after
 * the mapping step.
 *
 * A name in the DNS has at most 253 octets, and an encoded name is never
 * shorter than the codepoints it was made from. The room above that is for a
 * caller that does its own length check. The bound keeps the working state on
 * the stack, about 30 KiB of it, and the Punycode arithmetic short.
 */
#define GUNI_IDNA_MAX_CODEPOINTS 1024

/**
 * @brief Checks of UTS #46 to leave out.
 *
 * 0 is every check.
 */
typedef enum {
  /// CheckHyphens is false: `r3---sn` and `-a` are names.
  GUNI_IDNA_ANY_HYPHENS = 1 << 0,
  /// CheckBidi is false: RFC 5893's rule is not applied.
  GUNI_IDNA_ANY_BIDI = 1 << 1,
  /// CheckJoiners is false: a zero width joiner may be anywhere.
  GUNI_IDNA_ANY_JOINERS = 1 << 2,
  /// UseSTD3ASCIIRules is false: any ASCII character may be in a label. The
  /// caller has to refuse those it cannot allow, `/` and space among them.
  GUNI_IDNA_ANY_ASCII = 1 << 3,
  /// VerifyDnsLength is false: labels and the name may be of any length, 0
  /// included, so a final dot is kept. ToUnicode never checks lengths.
  GUNI_IDNA_ANY_LENGTH = 1 << 4
} GUNI_IdnaFlags;

/**
 * @brief The ASCII form of a name, for the DNS: UTS #46's ToASCII.
 *
 * @param text The name, in UTF-8. May be NULL only when @p len is 0.
 * @param len How many bytes.
 * @param flags GUNI_IdnaFlags values, or 0 for every check.
 * @param limits May be NULL for the defaults. `max_text_bytes` caps @p len.
 * @param out Receives the name, with no terminator. May be NULL when @p cap
 *        is 0. Its contents are unspecified on any failure.
 * @param cap How many bytes @p out holds.
 * @param out_len Receives the length of the result. Required. 0 on every
 *        failure but a buffer that is too small, where it is the length
 *        needed.
 * @return GUNI_OK; GUNI_ERR_CORRUPT when the name breaks a rule;
 *         GUNI_ERR_LIMIT when @p cap is too small, or with @p out_len 0 when
 *         the text is over `max_text_bytes` or the name is over
 *         GUNI_IDNA_MAX_CODEPOINTS; GUNI_ERR_INVALID for ill-formed UTF-8 or
 *         a wrong argument.
 */
GUNI_API GUNI_Result guni_idna_to_ascii(const char * text, size_t len,
    uint32_t flags, const GUNI_Limits * limits, char * out, size_t cap,
    size_t * out_len);

/**
 * @brief The Unicode form of a name, in UTF-8: UTS #46's ToUnicode.
 *
 * The Standard also gives a string for a name with an error, to show it. That
 * string is not given here: the caller still has the text it passed.
 *
 * Parameters and results are those of guni_idna_to_ascii().
 */
GUNI_API GUNI_Result guni_idna_to_unicode(const char * text, size_t len,
    uint32_t flags, const GUNI_Limits * limits, char * out, size_t cap,
    size_t * out_len);

/**
 * @brief Is @p text a host name by IDNA2008?
 *
 * Labels of letters, digits and hyphens by RFC 1123 section 2.1, and
 * internationalized labels by RFC 5891 to 5893: the derived property, the
 * contextual rules, the bidi rule and the lengths. An `xn--` label is decoded
 * and has to be a valid one. A final dot is refused.
 *
 * @param text The name, in UTF-8. May be NULL only when @p len is 0.
 * @param len How many bytes.
 * @param unicode_labels Whether a label may be written in Unicode. When it
 *        may, UTS #46's mapping is applied first. When not, only ASCII is a
 *        name.
 */
GUNI_API bool guni_idna2008_is_hostname(
    const char * text, size_t len, bool unicode_labels);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GUNI_IDNA_H
