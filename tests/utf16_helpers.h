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
 * Text for the UTF-16 tests: conversions written here rather than borrowed
 * from the library, and a generator of strings with lone surrogates in them.
 */

#ifndef GHOTI_IO_GUNI_TEST_UTF16_HELPERS_H
#define GHOTI_IO_GUNI_TEST_UTF16_HELPERS_H

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>
#include <vector>

namespace utf16test {

using Units = std::vector<uint16_t>;
using Codepoints = std::vector<uint32_t>;

inline Codepoints decode(const Units & text) {
  Codepoints out;
  for (size_t index = 0; index < text.size(); ++index) {
    uint32_t unit = text[index];
    if ((unit & 0xFC00u) == 0xD800u && index + 1 < text.size()
        && (text[index + 1] & 0xFC00u) == 0xDC00u) {
      unit = 0x10000u + ((unit - 0xD800u) << 10) + (text[++index] - 0xDC00u);
    }
    out.push_back(unit);
  }
  return out;
}

inline Units encode(const Codepoints & text) {
  Units out;
  for (uint32_t cp : text) {
    if (cp < 0x10000u) {
      out.push_back(static_cast<uint16_t>(cp));
    }
    else {
      out.push_back(static_cast<uint16_t>(0xD7C0u + (cp >> 10)));
      out.push_back(static_cast<uint16_t>(0xDC00u + (cp & 0x3FFu)));
    }
  }
  return out;
}

/** Decode well-formed UTF-8. */
inline Codepoints from_utf8(const std::string & text) {
  Codepoints out;
  for (size_t index = 0; index < text.size();) {
    uint8_t lead = static_cast<uint8_t>(text[index]);
    size_t more = lead < 0x80 ? 0 : lead < 0xE0 ? 1 : lead < 0xF0 ? 2 : 3;
    uint32_t cp = more == 0 ? lead : lead & (0x3Fu >> more);
    for (size_t part = 1; part <= more; ++part) {
      cp = (cp << 6) | (static_cast<uint8_t>(text[index + part]) & 0x3Fu);
    }
    out.push_back(cp);
    index += more + 1;
  }
  return out;
}

inline std::string show(const Units & text) {
  std::string out;
  char buffer[8];
  for (uint16_t unit : text) {
    std::snprintf(buffer, sizeof(buffer), "%04X ", unit);
    out += buffer;
  }
  return out;
}

/**
 * Strings weighted towards what normalisation and case mapping act on: the
 * characters of every condition, marks of several classes, composites,
 * exclusions, Hangul, supplementary characters and lone surrogates.
 */
class Generator {
public:
  explicit Generator(uint32_t seed) : random_(seed) {}

  Units text(size_t length) {
    static const uint32_t pool[] = {
      'a', 'A', 'i', 'I', 'j', 'J', ' ', '.', '\'', ':', '1',
      0x0049, 0x0130, 0x0131, 0x012E, 0x012F, 0x00CC, 0x00CD, 0x0128,
      0x0307, 0x0300, 0x0301, 0x0303, 0x0302, 0x0316, 0x0323, 0x0327,
      0x0345, 0x05B0, 0x05BC, 0x093C, 0x3099, 0x0F71, 0x0F72, 0x0F73,
      0x0344, 0x0340, 0x1D165, 0x1D16D, 0x034F, 0x200D,
      0x03A3, 0x03C3, 0x0391, 0x0399, 0x00DF, 0x1E9E, 0xFB03, 0x0390,
      0x00C0, 0x00E9, 0x1E0B, 0x1E69, 0x212B, 0x2126, 0x2075, 0xFDFA,
      0x0958, 0x2ADC, 0x0915, 0x093C, 0x09C7, 0x09BE, 0x09D7,
      0x1100, 0x1161, 0x11A8, 0xAC00, 0xAC01, 0x3131, 0xFF76, 0xFF9E,
      0x1D15E, 0x1D400, 0x10400, 0x1E900, 0x11099, 0x110BA, 0x2F800,
      0xD800, 0xDBFF, 0xDC00, 0xDFFF,
    };
    const size_t count = sizeof(pool) / sizeof(*pool);
    Units out;
    for (size_t index = 0; index < length; ++index) {
      uint32_t cp = pool[random_() % count];
      if (random_() % 16 == 0) {
        cp = random_() % 0x30000u;
      }
      Units units = encode({cp});
      out.insert(out.end(), units.begin(), units.end());
    }
    return out;
  }

private:
  std::mt19937 random_;
};

} // namespace utf16test

#endif // GHOTI_IO_GUNI_TEST_UTF16_HELPERS_H
