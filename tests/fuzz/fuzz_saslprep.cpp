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
 * Passwords nobody chose, held to what SASLprep promises:
 *
 *   * a prepared string prepares to itself;
 *   * what passes as a stored string passes as a query, and comes out the
 *     same;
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

std::optional<std::string> prepare(const std::string & text, uint32_t flags) {
  size_t need = 0;
  GUNI_Result asked = guni_saslprep(
      text.data(), text.size(), flags, nullptr, nullptr, 0, &need);
  if (asked != GUNI_OK && !(asked == GUNI_ERR_LIMIT && need > 0)) {
    return std::nullopt;
  }
  std::string out(need, '\0');
  size_t len = 0;
  if (guni_saslprep(text.data(), text.size(), flags, nullptr,
          need ? out.data() : nullptr, need, &len)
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
  const uint32_t flags = data[0] & 1u;
  const std::string text(reinterpret_cast<const char *>(data) + 1, size - 1);
  auto once = prepare(text, flags);
  if (!once) {
    return 0;
  }
  // Longer than the input may be, if NFKC expanded it past the bound.
  auto twice = prepare(*once, flags);
  size_t codepoints = 0;
  for (unsigned char byte : *once) {
    codepoints += (byte & 0xC0) != 0x80;
  }
  if (codepoints <= GUNI_SASLPREP_MAX_CODEPOINTS && twice != once) {
    std::abort();
  }
  if (!flags) {
    auto query = prepare(text, GUNI_SASLPREP_ALLOW_UNASSIGNED);
    if (query != once) {
      std::abort();
    }
  }
  return 0;
}
