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
 * Host names nobody chose, held to what UTS #46 promises:
 *
 *   * ToASCII writes only ASCII, and doing it again changes nothing;
 *   * ToUnicode of that and ToASCII of the first text are one name;
 *   * a name that passes every check still passes with some left out, and
 *     comes out the same;
 *   * a buffer that is too small is reported with the length that is enough.
 *
 * The first byte is the flags.
 */

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>

#include <ghoti.io/unicode/unicode.h>

namespace {

using Convert = decltype(&guni_idna_to_ascii);

std::optional<std::string> convert(
    Convert call, const std::string & text, uint32_t flags) {
  size_t need = 0;
  GUNI_Result asked =
      call(text.data(), text.size(), flags, nullptr, nullptr, 0, &need);
  if (asked != GUNI_OK && !(asked == GUNI_ERR_LIMIT && need > 0)) {
    return std::nullopt;
  }
  std::string out(need, '\0');
  size_t len = 0;
  if (call(text.data(), text.size(), flags, nullptr, need ? out.data() : nullptr,
          need, &len)
          != GUNI_OK
      || len != need) {
    std::abort();
  }
  return out;
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size) {
  if (size == 0) {
    return 0;
  }
  const uint32_t flags = data[0] & 31u;
  const std::string text(reinterpret_cast<const char *>(data) + 1, size - 1);
  guni_idna2008_is_hostname(text.data(), text.size(), false);
  guni_idna2008_is_hostname(text.data(), text.size(), true);

  auto ascii = convert(guni_idna_to_ascii, text, flags);
  if (!ascii) {
    return 0;
  }
  for (char c : *ascii) {
    if (static_cast<unsigned char>(c) >= 0x80) {
      std::abort();
    }
  }
  if (convert(guni_idna_to_ascii, text, 31) != ascii) {
    std::abort();
  }
  if (ascii->size() > GUNI_IDNA_MAX_CODEPOINTS) {
    return 0; /* a valid name, and too long to be read again */
  }
  auto unicode = convert(guni_idna_to_unicode, *ascii, flags);
  if (!unicode || convert(guni_idna_to_ascii, *ascii, flags) != ascii
      || convert(guni_idna_to_unicode, text, flags) != unicode
      || convert(guni_idna_to_ascii, *unicode, flags) != ascii) {
    std::abort();
  }
  return 0;
}
