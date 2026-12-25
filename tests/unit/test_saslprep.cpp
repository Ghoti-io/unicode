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
 * SASLprep, RFC 4013. Every code point is compared with a second
 * implementation by `make check-oracle-saslprep`; these hold each rule, at
 * the ends of the ranges it names.
 */

#include <ghoti.io/unicode/unicode.h>

#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

constexpr uint32_t QUERY = GUNI_SASLPREP_ALLOW_UNASSIGNED;

std::string utf8(const std::vector<uint32_t> & cps) {
  std::string out;
  for (uint32_t cp : cps) {
    char bytes[4];
    out.append(bytes, guni_utf8_encode(cp, bytes));
  }
  return out;
}

GUNI_Result run(const std::string & in, std::string & out, uint32_t flags = 0) {
  std::vector<char> buffer(8192);
  size_t len = 0;
  GUNI_Result result = guni_saslprep(in.data(), in.size(), flags, nullptr,
      buffer.data(), buffer.size(), &len);
  out.assign(buffer.data(), result == GUNI_OK ? len : 0);
  return result;
}

void expect(const std::vector<uint32_t> & in,
    const std::vector<uint32_t> & want, uint32_t flags = 0) {
  std::string out;
  ASSERT_EQ(run(utf8(in), out, flags), GUNI_OK) << std::hex << in[0];
  EXPECT_EQ(out, utf8(want)) << std::hex << in[0];
}

bool refused(const std::vector<uint32_t> & in, uint32_t flags = 0) {
  std::string out;
  return run(utf8(in), out, flags) == GUNI_ERR_CORRUPT;
}

TEST(Saslprep, ExamplesOfRfc4013) {
  expect({'I', 0xAD, 'X'}, {'I', 'X'});
  expect({'u', 's', 'e', 'r'}, {'u', 's', 'e', 'r'});
  expect({'U', 'S', 'E', 'R'}, {'U', 'S', 'E', 'R'});
  expect({0xAA}, {'a'});
  expect({0x2168}, {'I', 'X'});
  EXPECT_TRUE(refused({0x07}));
  EXPECT_TRUE(refused({0x0627, '1'}));
}

TEST(Saslprep, Mapping) {
  for (uint32_t cp : {0xA0u, 0x1680u, 0x2000u, 0x200Bu, 0x202Fu, 0x205Fu,
           0x3000u}) {
    expect({'a', cp, 'b'}, {'a', ' ', 'b'});
  }
  for (uint32_t cp : {0xADu, 0x34Fu, 0x1806u, 0x180Bu, 0x180Du, 0x200Cu,
           0x200Du, 0x2060u, 0xFE00u, 0xFE0Fu, 0xFEFFu}) {
    expect({'a', cp, 'b'}, {'a', 'b'});
  }
  std::string out = "x";
  EXPECT_EQ(run(utf8({0xAD}), out), GUNI_OK);
  EXPECT_EQ(out, "");
  EXPECT_EQ(run("", out), GUNI_OK);
  EXPECT_EQ(out, "");
}

TEST(Saslprep, NormalizesAsUnicode32) {
  expect({'e', 0x301}, {0xE9});
  expect({0xFF21}, {'A'});
  // Normalization Corrigendum #4 came after 3.2.
  expect({0x2F868}, {0x2136A});
  expect({0x2F874}, {0x5F33});
  expect({0x2F91F}, {0x43AB});
  expect({0x2F95F}, {0x7AAE});
  expect({0x2F9BF}, {0x4D57});
  // #3 is part of 3.2.
  expect({0xF951}, {0x964B});
  // Assigned after 3.2: no decomposition, and a combining class of 0, so it
  // neither reorders nor lets a mark past it.
  expect({0x1D2C}, {0x1D2C}, QUERY);
  expect({'a', 0x5C5, 0x301}, {'a', 0x5C5, 0x301}, QUERY);
  expect({0x1B05, 0x1B35}, {0x1B05, 0x1B35}, QUERY);
  expect({'e', 0x301, 0x221, 'e', 0x301}, {0xE9, 0x221, 0xE9}, QUERY);
  expect({0x221, 0x221}, {0x221, 0x221}, QUERY);
}

TEST(Saslprep, Prohibited) {
  // The first and last of each table, or a member of those that are lists.
  const uint32_t cps[] = {0x0, 0x1F, 0x7F, 0x80, 0x9F, 0x6DD, 0x70F, 0x180E,
      0x2028, 0x2029, 0x2061, 0x2063, 0x206A, 0x206F, 0xFFF9, 0xFFFC, 0x1D173,
      0x1D17A, 0xE000, 0xF8FF, 0xF0000, 0xFFFFD, 0x100000, 0x10FFFD, 0xFDD0,
      0xFDEF, 0xFFFE, 0xFFFF, 0x10FFFE, 0x10FFFF, 0xFFFD, 0x2FF0, 0x2FFB,
      0x340, 0x341, 0x200E, 0x200F, 0x202A, 0x202E, 0xE0001, 0xE0020,
      0xE007F};
  for (uint32_t cp : cps) {
    // U+0340 and U+0341 are gone by the time the output is looked at.
    if (cp == 0x340 || cp == 0x341) {
      expect({'a', cp}, {cp == 0x340 ? 0xE0u : 0xE1u});
      continue;
    }
    EXPECT_TRUE(refused({'a', cp})) << std::hex << cp;
    EXPECT_TRUE(refused({cp}, QUERY)) << std::hex << cp;
  }
}

TEST(Saslprep, RightToLeft) {
  expect({0x5D0}, {0x5D0});
  expect({0x627, '1', 0x628}, {0x627, '1', 0x628});
  EXPECT_TRUE(refused({0x627, 'a', 0x628}));
  EXPECT_TRUE(refused({'1', 0x627}));
  EXPECT_TRUE(refused({0x627, ' '}));
}

TEST(Saslprep, Unassigned) {
  for (uint32_t cp : {0x221u, 0x234u, 0x24Fu, 0x1F600u, 0xE0080u}) {
    EXPECT_TRUE(refused({'a', cp})) << std::hex << cp;
    expect({'a', cp}, {'a', cp}, QUERY);
  }
}

TEST(Saslprep, IllFormedUtf8IsRefused) {
  std::string out;
  for (const char * text : {"\x80", "a\xC0\xAF", "\xED\xA0\x80", "\xF4\x90"}) {
    EXPECT_EQ(run(text, out, QUERY), GUNI_ERR_CORRUPT) << text;
  }
}

TEST(Saslprep, ShortBufferIsToldTheLengthAndLeftAlone) {
  const std::string in = utf8({0x2168, 0xE9});
  size_t len = 0;
  EXPECT_EQ(guni_saslprep(in.data(), in.size(), 0, nullptr, nullptr, 0, &len),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(len, 4u);
  char out[4] = {'#', '#', '#', '#'};
  EXPECT_EQ(guni_saslprep(in.data(), in.size(), 0, nullptr, out, 3, &len),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(len, 4u);
  EXPECT_EQ(std::string(out, 4), "####");
  EXPECT_EQ(guni_saslprep(in.data(), in.size(), 0, nullptr, out, 4, &len),
      GUNI_OK);
  EXPECT_EQ(std::string(out, len), "IX\xC3\xA9");
}

TEST(Saslprep, TooLongHasNoLength) {
  std::string out;
  const std::string most(GUNI_SASLPREP_MAX_CODEPOINTS, 'a');
  EXPECT_EQ(run(most, out), GUNI_OK);
  EXPECT_EQ(out, most);
  // What the mapping removes does not count.
  EXPECT_EQ(run(most + utf8({0xAD}), out), GUNI_OK);
  size_t len = 99;
  const std::string over = most + "a";
  EXPECT_EQ(guni_saslprep(over.data(), over.size(), 0, nullptr, nullptr, 0,
                &len),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(len, 0u);
  // U+FDFA becomes 18 code points under NFKC.
  EXPECT_EQ(run(utf8(std::vector<uint32_t>(1000, 0xFDFA)), out),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(run(utf8(std::vector<uint32_t>(100, 0xFDFA)), out), GUNI_OK);

  GUNI_Limits limits;
  guni_limits_default(&limits);
  limits.max_text_bytes = 2;
  len = 99;
  EXPECT_EQ(
      guni_saslprep("abc", 3, 0, &limits, nullptr, 0, &len), GUNI_ERR_LIMIT);
  EXPECT_EQ(len, 0u);
}

TEST(Saslprep, BadArguments) {
  size_t len = 0;
  char out[4];
  EXPECT_EQ(guni_saslprep("a", 1, 0, nullptr, out, 4, nullptr),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_saslprep(nullptr, 1, 0, nullptr, out, 4, &len),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_saslprep("a", 1, 0, nullptr, nullptr, 4, &len),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_saslprep("a", 1, 2, nullptr, out, 4, &len), GUNI_ERR_INVALID);
  EXPECT_EQ(
      guni_saslprep(nullptr, 0, 0, nullptr, nullptr, 0, &len), GUNI_OK);
}

} // namespace

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
