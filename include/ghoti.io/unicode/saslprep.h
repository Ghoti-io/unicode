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
 * SASLprep, RFC 4013: the preparation of user names and passwords before they
 * are compared, hashed or made into a key. It is a profile of stringprep,
 * RFC 3454:
 *
 *   * non-ASCII spaces become U+0020, and the "commonly mapped to nothing"
 *     characters such as U+00AD are removed;
 *   * the result is put in Normalization Form KC;
 *   * a string holding a prohibited character, or breaking the rule for
 *     right-to-left text, is refused.
 *
 * **Everything is as of Unicode 3.2**, as RFC 3454 requires, not the Unicode
 * version of the rest of this library. A code point that 3.2 had not assigned
 * is left as it is, and U+2F868, U+2F874, U+2F91F, U+2F95F and U+2F9BF map as
 * they did before Unicode's Normalization Corrigendum #4.
 */

#ifndef GHOTI_IO_GUNI_SASLPREP_H
#define GHOTI_IO_GUNI_SASLPREP_H

#include <ghoti.io/unicode/core.h>
#include <ghoti.io/unicode/macros.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief The longest string guni_saslprep() prepares, in code points, after
 * the mapping step.
 *
 * The bound keeps the working state on the stack, about 20 KiB of it.
 */
#define GUNI_SASLPREP_MAX_CODEPOINTS 1024

/**
 * @brief Options of guni_saslprep().
 */
typedef enum {
  /**
   * The string is a **query** in the sense of RFC 3454 section 7: it is
   * matched against stored strings, as a password given to open something is,
   * and may hold code points that Unicode 3.2 had not assigned. Without this
   * flag it is a **stored string**, as a new password is, and such a code
   * point is refused.
   */
  GUNI_SASLPREP_ALLOW_UNASSIGNED = 1 << 0
} GUNI_SaslprepFlags;

/**
 * @brief Prepare a string by SASLprep.
 *
 * The working copies are cleared before the function returns. @p out is
 * written only on GUNI_OK, and no NUL is added to it.
 *
 * @param text UTF-8. May be NULL when @p len is 0.
 * @param len Its length in bytes.
 * @param flags 0, or GUNI_SASLPREP_ALLOW_UNASSIGNED.
 * @param limits May be NULL for the defaults. `max_text_bytes` caps @p len.
 * @param out Receives UTF-8. May be NULL when @p cap is 0.
 * @param cap How many bytes @p out holds.
 * @param out_len Required. The length of the result on GUNI_OK, and the length
 *        needed when @p cap is too small. 0 otherwise.
 * @return
 *   - GUNI_OK. The result may be empty.
 *   - GUNI_ERR_CORRUPT: the string is refused. It is not well-formed UTF-8,
 *     holds a prohibited character (U+0000 among them) or, in a stored
 *     string, an unassigned one, or breaks the right-to-left rule.
 *   - GUNI_ERR_LIMIT: with @p out_len nonzero, @p cap is too small. With
 *     @p out_len 0, the string is longer than `max_text_bytes` or than
 *     GUNI_SASLPREP_MAX_CODEPOINTS allows.
 *   - GUNI_ERR_INVALID: a bad argument.
 */
GUNI_API GUNI_Result guni_saslprep(const char * text, size_t len,
    uint32_t flags, const GUNI_Limits * limits, char * out, size_t cap,
    size_t * out_len);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GUNI_SASLPREP_H
