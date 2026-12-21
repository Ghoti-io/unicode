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
 * CollationTest_NON_IGNORABLE_SHORT.txt and CollationTest_SHIFTED_SHORT.txt:
 * the conformance tests of UTS #10, over the table they are for.
 *
 * That table is the DUCET, allkeys.txt. The library does not ship it, so the
 * test makes a table of it: its weights are spread out, in their order, and
 * the implicit weights of UTS #10 section 10.1.3 become the ranges they stand
 * for. Each file is a list of strings in order; every one has to sort after,
 * or with, the one before it.
 */

#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

#include "../collation_helpers.h"

using namespace collationtest;

namespace {

#define DATA "tests/data/uca/17.0.0/"

Codepoints codepoints(const std::string & text) {
  Codepoints out;
  const char * at = text.c_str();
  while (true) {
    char * end = nullptr;
    unsigned long value = std::strtoul(at, &end, 16);
    if (end == at) {
      return out;
    }
    out.push_back(static_cast<uint32_t>(value));
    at = end;
  }
}

/** UTS #10 table 16: which run of implicit weights a character is in. */
int implicit_class(uint32_t cp) {
  if (guni_general_category(cp) != GUNI_GC_CN) {
    if ((cp >= 0x17000 && cp <= 0x187FF) || (cp >= 0x18D00 && cp <= 0x18D7F)) {
      return 0;
    }
    if ((cp >= 0x18800 && cp <= 0x18AFF) || (cp >= 0x18D80 && cp <= 0x18DFF)) {
      return 1;
    }
    if (cp >= 0x1B170 && cp <= 0x1B2FF) {
      return 2;
    }
    if (cp >= 0x18B00 && cp <= 0x18CFF) {
      return 3;
    }
    if (guni_has_property(cp, GUNI_PROP_UNIFIED_IDEOGRAPH)) {
      GUNI_Block block = guni_block(cp);
      return block == GUNI_BLOCK_CJK_UNIFIED_IDEOGRAPHS
              || block == GUNI_BLOCK_CJK_COMPATIBILITY_IDEOGRAPHS
          ? 4
          : 5;
    }
  }
  return 6;
}

Mappings ducet() {
  Mappings root;
  root.separator = false; /* It is CLDR's, and not in the DUCET. */
  auto primary = [](uint32_t cp, int which) {
    return 0x40000000u + static_cast<uint32_t>(which) * 0x02000000u + cp * 16;
  };
  uint32_t first = 0;
  for (uint32_t cp = 1; cp <= 0x110000; ++cp) {
    int which = implicit_class(first);
    if (cp == 0x110000 || implicit_class(cp) != which) {
      root.implicit.push_back({first, cp - 1, primary(first, which), 16});
      first = cp;
    }
  }

  std::ifstream file(DATA "allkeys.txt");
  std::string line;
  uint32_t variable = 0;
  uint32_t other = UINT32_MAX;
  size_t lines = 0;
  while (std::getline(file, line)) {
    size_t split = line.find(';');
    if (line.empty() || line[0] == '#' || line[0] == '@'
        || split == std::string::npos) {
      continue;
    }
    ++lines;
    Codepoints text = codepoints(line.substr(0, split));
    Elements elements;
    size_t at = split;
    size_t end = line.find('#');
    while ((at = line.find('[', at)) < end) {
      unsigned p = 0, s = 0, t = 0;
      if (std::sscanf(line.c_str() + at + 2, "%x.%x.%x", &p, &s, &t) != 3) {
        ADD_FAILURE() << line;
        break;
      }
      uint32_t weight = p == 0xFFFD ? 0xF0000000u : p << 14;
      if (p >= 0xFB40 && p <= 0xFBFF) {
        /* An implicit weight written out is two elements and here is one. */
        unsigned low = 0;
        at = line.find('[', at + 1);
        if (at >= end
            || std::sscanf(line.c_str() + at + 2, "%x.0000.0000", &low) != 1
            || low < 0x8000) {
          ADD_FAILURE() << line;
          break;
        }
        uint32_t cp = ((p & 0x3F) << 15) | (low & 0x7FFF);
        weight = primary(cp, implicit_class(cp));
      }
      else if (line[at + 1] == '*') {
        variable = std::max(variable, p);
      }
      else if (p != 0) {
        other = std::min(other, p);
      }
      if ((p != 0 && s != 0x20) || (p == 0 && s != 0 && s <= 0x20)
          || (s == 0 && t != 0) || t > 0x1F || (t != 0 && t < 2)) {
        ADD_FAILURE() << "a weight this test does not expect: " << line;
      }
      elements.push_back(ce(weight,
          s == 0        ? 0
              : s == 0x20 ? COMMON2
                          : 0x4000 + s * 0x20,
          t == 0 ? 0 : COMMON3 + (t - 2) * 0x20));
      ++at;
    }
    /* What is not its own NFD form is never looked up. */
    Codepoints nfd(text.size() * 4);
    size_t length = 0;
    guni_normalize(GUNI_NFD, text.data(), text.size(), nullptr, nfd.data(),
        nfd.size(), &length);
    nfd.resize(length);
    if (nfd == text) {
      root.add(text, elements);
    }
  }
  EXPECT_EQ(lines, 39749u);
  EXPECT_LT(variable, other);
  EXPECT_EQ(root.entries.size(), 37657u);
  uint32_t limit = (variable + 1) << 14;
  root.groups = {{1, 16, limit}, {2, limit, limit + 16},
      {3, limit + 16, limit + 32}, {4, limit + 32, limit + 48},
      {5, limit + 48, limit + 512}};
  root.numeric_primary = limit + 48;
  root.settings[2] = 0;
  return root;
}

const Opened & table() {
  static const Opened opened(ducet());
  return opened;
}

void run(const char * path, GUNI_CollationAlternate alternate,
    size_t expected) {
  GUNI_CollationOptions options;
  ASSERT_EQ(guni_collation_table_options(&table().table, &options), GUNI_OK);
  options.strength = GUNI_COLLATION_IDENTICAL;
  options.alternate = alternate;
  GUNI_Collator collator;
  ASSERT_EQ(guni_collator_init(&collator, &table().table, &options), GUNI_OK);

  std::ifstream file(path);
  std::string line;
  std::vector<uint16_t> previous;
  std::string previous_line;
  size_t lines = 0;
  size_t wrong = 0;
  while (std::getline(file, line)) {
    if (line.empty() || line[0] == '#') {
      continue;
    }
    std::vector<uint16_t> units;
    for (uint32_t cp : codepoints(line.substr(0, line.find(';')))) {
      uint16_t unit[GUNI_UTF16_MAX_LENGTH];
      size_t count = guni_utf16_encode(cp, unit);
      units.insert(units.end(), unit, unit + count);
    }
    if (lines++ != 0) {
      int order = 0;
      ASSERT_EQ(guni_collate_utf16(&collator, previous.data(),
                    previous.size(), units.data(), units.size(), nullptr,
                    nullptr, &order),
          GUNI_OK);
      if (order > 0 && ++wrong <= 10) {
        ADD_FAILURE() << previous_line << " sorts after " << line;
      }
      ASSERT_EQ(guni_collate_utf16(&collator, units.data(), units.size(),
                    previous.data(), previous.size(), nullptr, nullptr,
                    &order),
          GUNI_OK);
      if (order < 0 && ++wrong <= 10) {
        ADD_FAILURE() << line << " sorts before " << previous_line;
      }
    }
    previous = units;
    previous_line = line;
  }
  EXPECT_EQ(wrong, 0u);
  EXPECT_EQ(lines, expected);
}

} // namespace

TEST(CollationDucet, NonIgnorable) {
  run(DATA "CollationTest_NON_IGNORABLE_SHORT.txt",
      GUNI_COLLATION_NON_IGNORABLE, 208070);
}

TEST(CollationDucet, Shifted) {
  run(DATA "CollationTest_SHIFTED_SHORT.txt", GUNI_COLLATION_SHIFTED,
      229860);
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
