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
 * UTS #46 against IdnaTestV2.txt, the Consortium's own file.
 *
 * Each line gives a name, what ToUnicode and ToASCII make of it, and which
 * checks it fails. The codes of the failures name the check, so one line says
 * what the answer is for every setting of the flags, and all 32 are asked.
 */

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/unicode/unicode.h>

#include "test_helpers.h"

namespace {

using Codes = std::set<std::string>;

std::string trim(const std::string & s) {
  size_t a = s.find_first_not_of(" \t\r");
  return a == std::string::npos
      ? ""
      : s.substr(a, s.find_last_not_of(" \t\r") - a + 1);
}

/** Undo the file's escapes. A lone surrogate comes out ill-formed. */
std::string unescape(const std::string & field) {
  if (field == "\"\"") {
    return "";
  }
  std::string out;
  for (size_t i = 0; i < field.size();) {
    if (field[i] != '\\') {
      out += field[i++];
      continue;
    }
    size_t start = i + 2;
    size_t len = 4;
    size_t next = i + 6;
    if (field[i + 1] == 'x') {
      start = i + 3;
      len = field.find('}', start) - start;
      next = start + len + 1;
    }
    uint32_t cp = static_cast<uint32_t>(
        std::strtoul(field.substr(start, len).c_str(), nullptr, 16));
    char utf8[4];
    size_t n = guni_utf8_encode(cp, utf8);
    out += n ? std::string(utf8, n) : "\xED\xA0\x80";
    i = next;
  }
  return out;
}

Codes codes_of(const std::string & field) {
  Codes out;
  std::string word;
  for (char c : field) {
    if (c == '[' || c == ']' || c == ',' || c == ' ') {
      if (!word.empty()) {
        out.insert(word);
      }
      word.clear();
    }
    else {
      word += c;
    }
  }
  return out;
}

/** Does a failure count with these flags? */
bool counts(const std::string & code, uint32_t flags, bool to_ascii) {
  if (code == "X4_2") {
    return false; // ToUnicode has no length check in the Standard
  }
  if (code == "A4_1" || code == "A4_2") {
    return to_ascii && !(flags & GUNI_IDNA_ANY_LENGTH);
  }
  if (code == "V2" || code == "V3") {
    return !(flags & GUNI_IDNA_ANY_HYPHENS);
  }
  if (code == "U1") {
    return !(flags & GUNI_IDNA_ANY_ASCII);
  }
  if (code[0] == 'B') {
    return !(flags & GUNI_IDNA_ANY_BIDI);
  }
  if (code[0] == 'C') {
    return !(flags & GUNI_IDNA_ANY_JOINERS);
  }
  return true;
}

std::string run(bool to_ascii, const std::string & text, uint32_t flags) {
  char out[8192];
  size_t len = 0;
  GUNI_Result result = to_ascii
      ? guni_idna_to_ascii(
            text.data(), text.size(), flags, nullptr, out, sizeof(out), &len)
      : guni_idna_to_unicode(
            text.data(), text.size(), flags, nullptr, out, sizeof(out), &len);
  return result == GUNI_OK ? std::string(out, len) : "(refused)";
}

} // namespace

TEST(IdnaConformance, EveryLineWithEverySetOfFlags) {
  std::ifstream file(std::string(GUNI_TEST_DATA) + "/ucd/"
      + guni_ucd_version() + "/IdnaTestV2.txt");
  ASSERT_TRUE(file.good());
  size_t lines = 0;
  size_t answers[2] = {0, 0};
  int wrong = 0;
  for (std::string line; std::getline(file, line) && wrong < 20;) {
    std::istringstream split(line.substr(0, line.find('#')));
    std::vector<std::string> field;
    for (std::string one; std::getline(split, one, ';');) {
      field.push_back(trim(one));
    }
    if (field.size() < 7) {
      continue;
    }
    lines++;
    const std::string source = unescape(field[0]);
    const std::string unicode = field[1].empty() ? source : unescape(field[1]);
    const std::string ascii = field[3].empty() ? unicode : unescape(field[3]);
    const Codes unicode_codes = codes_of(field[2]);
    const Codes ascii_codes =
        field[4].empty() ? unicode_codes : codes_of(field[4]);
    for (uint32_t flags = 0; flags < 32; flags++) {
      for (bool to_ascii : {false, true}) {
        bool refused = false;
        for (const std::string & code :
            to_ascii ? ascii_codes : unicode_codes) {
          refused = refused || counts(code, flags, to_ascii);
        }
        const std::string want =
            refused ? "(refused)" : (to_ascii ? ascii : unicode);
        answers[refused]++;
        const std::string got = run(to_ascii, source, flags);
        if (got != want) {
          wrong++;
          ADD_FAILURE() << (to_ascii ? "ToASCII" : "ToUnicode") << " flags "
                        << flags << ": " << line << "\n  got " << got;
        }
      }
    }
  }
  if (wrong < 20) {
    // The file is whole, and its failures are read as they were when this was
    // written: this many names are accepted, and the rest refused.
    EXPECT_EQ(lines, 6391u);
    EXPECT_EQ(answers[0], 78352u);
    EXPECT_EQ(answers[1], 6391u * 64u - 78352u);
  }
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
