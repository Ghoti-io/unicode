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
 * The comparison over small tables, against the second implementation in
 * collation_helpers.h and against orders written down by hand.
 */

#include <gtest/gtest.h>

#include <random>
#include <string>

#include "../collation_helpers.h"
#include "../failing_allocator.h"
#include "../utf16_helpers.h"

using namespace collationtest;
using gunitest::FailingAllocator;
using utf16test::Units;

namespace {

const Mappings & root_mappings() {
  static const Mappings mappings = small_root();
  return mappings;
}
const Opened & root_table() {
  static const Opened opened(root_mappings());
  return opened;
}
const Mappings & tailored_mappings() {
  static const Mappings mappings = small_tailoring();
  return mappings;
}
const Opened & tailored_table() {
  static const Opened opened(tailored_mappings(), &root_table());
  return opened;
}

int sign(int value) {
  return (value > 0) - (value < 0);
}

int collate(const GUNI_Collator & collator, const Codepoints & a,
    const Codepoints & b) {
  Units left = utf16test::encode(a);
  Units right = utf16test::encode(b);
  int order = 99;
  EXPECT_EQ(guni_collate_utf16(&collator, left.data(), left.size(),
                right.data(), right.size(), nullptr, nullptr, &order),
      GUNI_OK);
  return sign(order);
}

/** The same through the stream, with a budget and a buffer that change. */
int collate_stream(const GUNI_Collator & collator, const Codepoints & a,
    const Codepoints & b, std::mt19937 & random) {
  Units left = utf16test::encode(a);
  Units right = utf16test::encode(b);
  GUNI_CollationStream stream;
  EXPECT_EQ(guni_collation_stream_init(
                &stream, left.size(), right.size(), nullptr),
      GUNI_OK);
  std::vector<uint32_t> work;
  size_t steps = 0;
  while (!stream.done && steps < 1000000) {
    size_t budget = 1 + random() % 7;
    GUNI_Result result = guni_collation_stream_step(&stream, &collator,
        left.data(), right.data(), work.data(), work.size(), budget);
    EXPECT_LE(stream.work, budget + GUNI_COLLATION_MAX_OVERRUN);
    if (result == GUNI_ERR_LIMIT) {
      EXPECT_GT(stream.work_needed, work.size());
      work.resize(stream.work_needed);
      work.shrink_to_fit(); /* It moves, and so nothing may point into it. */
    }
    else {
      EXPECT_EQ(result, GUNI_OK);
      if (result != GUNI_OK) {
        break;
      }
    }
    ++steps;
  }
  EXPECT_TRUE(stream.done);
  return sign(stream.order);
}

int collate_utf8(const GUNI_Collator & collator, const Codepoints & a,
    const Codepoints & b) {
  std::string text[2];
  for (int side = 0; side < 2; ++side) {
    for (uint32_t cp : side == 0 ? a : b) {
      char bytes[GUNI_UTF8_MAX_LENGTH];
      text[side].append(bytes, guni_utf8_encode(cp, bytes));
    }
  }
  int order = 99;
  EXPECT_EQ(guni_collate_utf8(&collator, text[0].data(), text[0].size(),
                text[1].data(), text[1].size(), GUNI_INVALID_REFUSE, nullptr,
                nullptr, &order),
      GUNI_OK);
  return sign(order);
}

/** Every character the small tables say something about, and some others. */
const Codepoints & alphabet() {
  static const Codepoints pool = {' ', '_', '-', 0x2010, '+', '$', '0', '0',
      '1', '2', '9', 0x660, 0x661, 'a', 'a', 'A', 'b', 'c', 'C', 'd', 'e',
      'h', 'H', 'k', 'l', 'o', 'o', 'O', 's', 't', 'u', 'v', 'w', 'x', 'z', 1,
      0xE6, 0xE4, 0xF6, 0xE9, 0x1ECD, 0x3B1, 0x3B2, 0x391, 0x3042, 0x3042, 0x3044, 0x3046,
      0x30A2, 0x30FC, 0x30FC, 0x300, 0x301, 0x301, 0x308, 0x308, 0x323, 0x323, 0x327,
      0x327, 0x334, 0x20DD, 0x344, 0, 0x200B, 0x34F, 0x4E10, 0x4E10, 0x9FFF,
      0xAC00, 0xAC01, 0x378, 0xFFFE, 0xFFFF, 0xFFFD, 0x1F600, 0x10FFFF};
  return pool;
}

Codepoints random_text(std::mt19937 & random, size_t most, bool surrogates) {
  static const Codepoints marks = {
      0x300, 0x301, 0x308, 0x323, 0x327, 0x334, 0x344, 0x34F};
  static const Codepoints lone = {0xD800, 0xDBFF, 0xDC00, 0xDFFF};
  Codepoints text;
  size_t length = random() % (most + 1);
  while (text.size() < length) {
    unsigned kind = random() % 64;
    if (kind == 0) {
      size_t run = random() % 50;
      for (size_t index = 0; index < run; ++index) {
        text.push_back(marks[random() % marks.size()]);
      }
    }
    else if (kind == 1) {
      size_t run = random() % 24;
      for (size_t index = 0; index < run; ++index) {
        text.push_back('0' + random() % 10);
      }
    }
    else if (kind == 2 && surrogates) {
      text.push_back(lone[random() % lone.size()]);
    }
    else {
      text.push_back(alphabet()[random() % alphabet().size()]);
    }
  }
  /* What the UTF-16 says is what is compared: two halves may have met. */
  return utf16test::decode(utf16test::encode(text));
}

/** Something a little different from a text, so that the ends are reached. */
Codepoints varied(std::mt19937 & random, const Codepoints & text) {
  Codepoints out = text;
  unsigned edits = random() % 3;
  for (unsigned edit = 0; edit < edits; ++edit) {
    size_t at = out.empty() ? 0 : random() % out.size();
    uint32_t cp = alphabet()[random() % alphabet().size()];
    switch (random() % 4) {
      case 0:
        out.insert(out.begin() + static_cast<long>(at), cp);
        break;
      case 1:
        if (!out.empty()) {
          out.erase(out.begin() + static_cast<long>(at));
        }
        break;
      case 2:
        if (!out.empty()) {
          out[at] = cp;
        }
        break;
      default:
        if (out.size() > 1) {
          std::swap(out[at], out[random() % out.size()]);
        }
        break;
    }
  }
  return utf16test::decode(utf16test::encode(out));
}

std::string show(const Codepoints & text) {
  std::string out;
  char buffer[16];
  for (uint32_t cp : text) {
    std::snprintf(buffer, sizeof(buffer), "%04X ", cp);
    out += buffer;
  }
  return out;
}

/** The library, three ways, against the reference. */
void against_reference(bool tailored, unsigned rounds, unsigned seed) {
  std::mt19937 random(seed);
  const uint32_t greek = GUNI_COLLATION_SCRIPT('G', 'r', 'e', 'k');
  const uint32_t kana = GUNI_COLLATION_SCRIPT('K', 'a', 'n', 'a');
  const uint32_t others = GUNI_COLLATION_GROUP_OTHERS;
  const std::vector<std::vector<uint32_t>> orders = {{}, {greek},
      {others, GUNI_COLLATION_GROUP_DIGIT}, {kana, others, 2, greek}, {others},
      {5, 4, 3, 2, 1}};
  const Mappings & root = root_mappings();
  const Opened & table = tailored ? tailored_table() : root_table();
  unsigned equal = 0;
  unsigned unequal = 0;
  for (unsigned number = 0; number < SETTINGS; ++number) {
    GUNI_CollationOptions options = settings(number);
    const std::vector<uint32_t> & order = orders[number % orders.size()];
    options.reorder = order.data();
    options.reorder_count = order.size();
    GUNI_Collator collator;
    ASSERT_EQ(guni_collator_init(&collator, &table.table, &options), GUNI_OK);
    Reference reference(
        root, tailored ? &tailored_mappings() : nullptr, options);
    for (unsigned round = 0; round < rounds; ++round) {
      bool surrogates = round % 4 == 0;
      Codepoints a = random_text(random, 12, surrogates);
      Codepoints b = random() % 8 == 0 ? random_text(random, 12, surrogates)
                                       : varied(random, a);
      int expected = reference.compare(a, b);
      ASSERT_EQ(collate(collator, a, b), expected)
          << "settings " << number << "\n" << show(a) << "\n" << show(b);
      ASSERT_EQ(collate(collator, b, a), -expected)
          << "settings " << number << "\n" << show(a) << "\n" << show(b);
      ASSERT_EQ(collate_stream(collator, a, b, random), expected)
          << "settings " << number << "\n" << show(a) << "\n" << show(b);
      if (!surrogates) {
        ASSERT_EQ(collate_utf8(collator, a, b), expected)
            << "settings " << number << "\n" << show(a) << "\n" << show(b);
      }
      ++(expected == 0 ? equal : unequal);
    }
  }
  /* Both answers have to have been there to get wrong. */
  EXPECT_GT(equal, SETTINGS * rounds / 10);
  EXPECT_GT(unequal, SETTINGS * rounds / 10);
}

} // namespace

TEST(Collation, AgreesWithTheAlgorithmReadLiterally) {
  against_reference(false, 60, 20261221);
}

TEST(Collation, AgreesWithTheAlgorithmReadLiterallyWhenTailored) {
  against_reference(true, 60, 20261222);
}

/* The orders below are written by hand: a mistake shared by the library and
 * the reference would not show in the comparisons above. */

namespace {

struct Rules {
  const char * name;
  void (*change)(GUNI_CollationOptions &);
  Codepoints a, b;
  int order;
};

void expect_orders(const Opened & table, const std::vector<Rules> & rules) {
  for (const Rules & rule : rules) {
    GUNI_CollationOptions options;
    guni_collation_options_default(&options);
    rule.change(options);
    GUNI_Collator collator;
    ASSERT_EQ(guni_collator_init(&collator, &table.table, &options), GUNI_OK);
    EXPECT_EQ(collate(collator, rule.a, rule.b), rule.order) << rule.name;
    EXPECT_EQ(collate(collator, rule.b, rule.a), -rule.order) << rule.name;
  }
}

#define WITH(statement) [](GUNI_CollationOptions & o) { (void)o; statement; }

} // namespace

TEST(Collation, OrdersWrittenByHand) {
  expect_orders(root_table(),
      {
          {"nothing", WITH(), {}, {}, 0},
          {"nothing first", WITH(), {}, {'a'}, -1},
          {"only ignorable", WITH(), {}, {0, 0x200B}, 0},
          {"letters", WITH(), {'a', 'b'}, {'a', 'c'}, -1},
          {"a letter before a mark", WITH(), {'a', 0x301, 'b'}, {'a', 'c'},
              -1},
          {"a mark before a case", WITH(), {'A', 'b'}, {'a', 0x301, 'b'}, -1},
          {"case last", WITH(), {'a'}, {'A'}, -1},
          {"primary only", WITH(o.strength = GUNI_COLLATION_PRIMARY),
              {'a', 0x301}, {'A'}, 0},
          {"secondary only", WITH(o.strength = GUNI_COLLATION_SECONDARY),
              {'a'}, {'A'}, 0},
          {"canonical equivalents", WITH(o.strength = GUNI_COLLATION_IDENTICAL),
              {0x1ECD, 0x308}, {'o', 0x308, 0x323}, 0},
          {"identical", WITH(o.strength = GUNI_COLLATION_IDENTICAL), {'a'},
              {'a', 0}, -1},
          {"an expansion", WITH(), {'a', 'e'}, {0xE6}, -1},
          {"an expansion between", WITH(), {0xE6}, {'a', 'f'}, -1},
          {"a contraction", WITH(), {'c', 'z'}, {'c', 'h'}, -1},
          {"which is before d", WITH(), {'c', 'h'}, {'d'}, -1},
          {"o with a dot is after oz", WITH(), {0x1ECD}, {'o', 'z'}, 1},
          {"through a blocked mark", WITH(), {'o', 0x301, 0x308}, {'o', 'z'},
              -1},
          {"past an unrelated mark", WITH(), {'o', 0x327, 0x308}, {'o', 'z'},
              1},
          {"not finished", WITH(), {'l', 'l', 'y'}, {'l', 'l', 'x'}, -1},
          {"after a prefix", WITH(o.strength = GUNI_COLLATION_PRIMARY),
              {0x3042, 0x30FC}, {0x3042, 0x3042}, 0},
          {"and not after another", WITH(), {'a', 0x30FC},
              {'a', 0x3042}, 1},
          {"the longest prefix", WITH(o.strength = GUNI_COLLATION_PRIMARY),
              {'k', 0x3042, 0x30FC}, {'k', 0x3042, 0x3044}, 0},
          {"a shorter prefix when the longer has no match", WITH(),
              {'a', 'b', 'v'}, {'a', 'b', 'c'}, -1},
          {"and the longer when it has", WITH(), {'a', 'b', 'v', 'w'},
              {'a', 'b', 'v', 'x'}, -1},
          {"a mark that is gone is no prefix", WITH(),
              {'o', 0x327, 0x308, 'u'}, {'o', 0x327, 0x308, 'c'}, 1},
          {"digits one by one", WITH(), {'a', '1', '0'}, {'a', '9'}, -1},
          {"digits together", WITH(o.numeric = true), {'a', '1', '0'},
              {'a', '9'}, 1},
          {"leading zeros", WITH(o.numeric = true), {'0', '0', '7'}, {'7'}, 0},
          {"zeros", WITH(o.numeric = true), {'0', '0'}, {'0'}, 0},
          {"digits of another script", WITH(o.numeric = true),
              {0x661, 0x660}, {'9'}, 1},
          {"a space counts", WITH(), {'d', ' ', 'z'}, {'d', 'a'}, -1},
          {"a space shifted",
              WITH(o.alternate = GUNI_COLLATION_SHIFTED), {'d', ' ', 'z'},
              {'d', 'a'}, 1},
          {"and gone", WITH(o.alternate = GUNI_COLLATION_SHIFTED),
              {'d', ' ', 'a'}, {'d', 'a'}, 0},
          {"with the mark on it", WITH(o.alternate = GUNI_COLLATION_SHIFTED),
              {'d', ' ', 0x301, 'a'}, {'d', 'a'}, 0},
          {"a mark after it both times",
              WITH(o.alternate = GUNI_COLLATION_SHIFTED),
              {'d', ' ', 0x20DD, 'a'}, {'d', ' ', 'a'}, 0},
          {"at the fourth level",
              WITH(o.alternate = GUNI_COLLATION_SHIFTED;
                  o.strength = GUNI_COLLATION_QUATERNARY),
              {'d', ' ', 'a'}, {'d', 'a'}, -1},
          {"a plus is not variable",
              WITH(o.alternate = GUNI_COLLATION_SHIFTED), {'+', 'z'}, {'a'},
              -1},
          {"unless asked",
              WITH(o.alternate = GUNI_COLLATION_SHIFTED;
                  o.max_variable = GUNI_COLLATION_MAX_SYMBOL),
              {'+', 'z'}, {'a'}, 1},
          {"nor a dollar",
              WITH(o.alternate = GUNI_COLLATION_SHIFTED;
                  o.max_variable = GUNI_COLLATION_MAX_SYMBOL),
              {'$', 'z'}, {'a'}, -1},
          {"unless that is",
              WITH(o.alternate = GUNI_COLLATION_SHIFTED;
                  o.max_variable = GUNI_COLLATION_MAX_CURRENCY),
              {'$', 'z'}, {'a'}, 1},
          {"nor a hyphen",
              WITH(o.alternate = GUNI_COLLATION_SHIFTED;
                  o.max_variable = GUNI_COLLATION_MAX_SPACE),
              {'-', 'z'}, {'a'}, -1},
          {"upper first",
              WITH(o.case_first = GUNI_COLLATION_CASE_FIRST_UPPER), {'a'},
              {'A'}, 1},
          {"mixed between",
              WITH(o.case_first = GUNI_COLLATION_CASE_FIRST_UPPER),
              {'C', 'h'}, {'c', 'h'}, -1},
          {"lower first",
              WITH(o.case_first = GUNI_COLLATION_CASE_FIRST_LOWER), {'a'},
              {'A'}, -1},
          {"case and not accents",
              WITH(o.strength = GUNI_COLLATION_PRIMARY; o.case_level = true),
              {'a', 0x301}, {'a'}, 0},
          {"but case", WITH(o.strength = GUNI_COLLATION_PRIMARY;
                           o.case_level = true),
              {'a', 0x301}, {'A'}, -1},
          {"and not other variants",
              WITH(o.strength = GUNI_COLLATION_SECONDARY; o.case_level = true),
              {'-'}, {0x2010}, 0},
          {"accents from the front", WITH(), {'c', 'o', 0x301, 't', 'e'},
              {'c', 'o', 't', 'e', 0x301}, 1},
          {"accents from the back", WITH(o.backward_secondary = true),
              {'c', 'o', 0x301, 't', 'e'}, {'c', 'o', 't', 'e', 0x301}, -1},
          {"a separator is least", WITH(), {'a', 0xFFFE, 'z'},
              {'a', ' ', 'a'}, -1},
          {"and is not shifted",
              WITH(o.alternate = GUNI_COLLATION_SHIFTED), {'a', 0xFFFE, 'z'},
              {'a', 'b'}, -1},
          {"accents stay in their field", WITH(o.backward_secondary = true),
              {'a', 0x301, 0xFFFE, 'a'}, {'a', 0xFFFE, 'a', 0x301}, 1},
          {"unassigned by codepoint", WITH(), {0x378}, {0x379}, -1},
          {"Han before unassigned", WITH(), {0x9FFF}, {0x378}, -1},
          {"a surrogate by codepoint", WITH(), {0xD800}, {0xD801}, -1},
          {"and not as U+FFFD", WITH(), {0xD800}, {0xFFFD}, -1},
          {"a surrogate and a pair", WITH(), {0xD83D}, {0x1F600}, -1},
      });
}

TEST(Collation, ANumberOfAnyLengthIsANumber) {
  GUNI_CollationOptions options;
  guni_collation_options_default(&options);
  options.numeric = true;
  GUNI_Collator collator;
  ASSERT_EQ(guni_collator_init(&collator, &root_table().table, &options),
      GUNI_OK);
  Codepoints previous = {'0'};
  for (size_t length : {1, 2, 8, 9, 10, 18, 19, 253, 254, 255, 256, 257, 510,
           5000, 70000}) {
    for (uint32_t last : {'1', '2'}) {
      Codepoints text(length, '1');
      text.back() = last;
      EXPECT_EQ(collate(collator, previous, text), -1) << length;
      Codepoints zeros(300, '0');
      zeros.insert(zeros.end(), text.begin(), text.end());
      EXPECT_EQ(collate(collator, zeros, text), 0) << length;
      previous = text;
    }
    /* One digit more is more, whatever the digits are. */
    if (length > 1) {
      Codepoints power(length, '0');
      power[0] = '1';
      EXPECT_EQ(collate(collator, Codepoints(length - 1, '9'), power), -1)
          << length;
    }
  }
}

TEST(Collation, AnImplicitWeightIsWhereTheTableSays) {
  /* U+2FD5 is given a weight between those of U+4E01 and U+4E02. */
  GUNI_Collator collator;
  ASSERT_EQ(
      guni_collator_init(&collator, &root_table().table, nullptr), GUNI_OK);
  EXPECT_EQ(collate(collator, {0x4E01}, {0x2FD5}), -1);
  EXPECT_EQ(collate(collator, {0x4E02}, {0x2FD5}), 1);
}

TEST(Collation, ATailoringChangesWhatItNames) {
  GUNI_Collator root;
  GUNI_Collator tailored;
  ASSERT_EQ(
      guni_collator_init(&root, &root_table().table, nullptr), GUNI_OK);
  GUNI_CollationOptions options;
  guni_collation_options_default(&options);
  const uint32_t natural = GUNI_COLLATION_GROUP_OTHERS;
  options.reorder = &natural;
  options.reorder_count = 1;
  ASSERT_EQ(guni_collator_init(&tailored, &tailored_table().table, &options),
      GUNI_OK);
  std::mt19937 random(5);
  const std::set<uint32_t> named = {'a', 'w', 'c', 'd', 'x', 'l', 0xE4, 0xE6,
      0x3044, 0x3046};
  unsigned compared = 0;
  for (unsigned round = 0; round < 20000; ++round) {
    Codepoints a = random_text(random, 5, false);
    Codepoints b = varied(random, a);
    bool touched = false;
    for (const Codepoints * text : {&a, &b}) {
      for (uint32_t cp : *text) {
        touched = touched || named.count(cp) != 0;
      }
    }
    if (!touched) {
      ++compared;
      ASSERT_EQ(collate(root, a, b), collate(tailored, a, b))
          << show(a) << "\n" << show(b);
    }
  }
  EXPECT_GT(compared, 5000u);
  EXPECT_EQ(collate(root, {0xE4}, {'b'}), -1);
  EXPECT_EQ(collate(tailored, {0xE4}, {'z'}), 1);
  EXPECT_EQ(collate(root, {'c', 'h'}, {'c', 'z'}), 1);
  EXPECT_EQ(collate(tailored, {'c', 'h'}, {'c', 'z'}), -1);
  EXPECT_EQ(collate(root, {'e', 'x'}, {'e', 'f'}), 1);
  EXPECT_EQ(collate(tailored, {'e', 'x'}, {'e', 'f'}), -1);
}

TEST(Collation, ATableGivesItsOwnSettings) {
  GUNI_CollationOptions options;
  ASSERT_EQ(guni_collation_table_options(&tailored_table().table, &options),
      GUNI_OK);
  EXPECT_EQ(options.strength, GUNI_COLLATION_QUATERNARY);
  EXPECT_EQ(options.case_first, GUNI_COLLATION_CASE_FIRST_UPPER);
  EXPECT_TRUE(options.backward_secondary);
  EXPECT_EQ(options.reorder_count, 0u);
  GUNI_Collator collator;
  ASSERT_EQ(
      guni_collator_init(&collator, &tailored_table().table, nullptr),
      GUNI_OK);
  EXPECT_EQ(collate(collator, {'A'}, {'a'}), -1);     /* Upper first. */
  EXPECT_EQ(collate(collator, {0x3B1}, {'a'}), -1);   /* Greek first. */
  EXPECT_EQ(collate(collator, {0x3046}, {0x3044}), -1); /* <<<< */
  options.strength = GUNI_COLLATION_TERTIARY;
  ASSERT_EQ(guni_collator_init(&collator, &tailored_table().table, &options),
      GUNI_OK);
  EXPECT_EQ(collate(collator, {0x3046}, {0x3044}), 0);
  ASSERT_EQ(guni_collation_table_options(&root_table().table, &options),
      GUNI_OK);
  GUNI_CollationOptions plain;
  guni_collation_options_default(&plain);
  EXPECT_EQ(options.strength, plain.strength);
  EXPECT_EQ(options.alternate, plain.alternate);
  EXPECT_EQ(options.max_variable, plain.max_variable);
}

TEST(Collation, ReorderingIsWhatTheListSays) {
  const uint32_t latin = GUNI_COLLATION_SCRIPT('L', 'a', 't', 'n');
  const uint32_t greek = GUNI_COLLATION_SCRIPT('G', 'r', 'e', 'k');
  const uint32_t hira = GUNI_COLLATION_SCRIPT('H', 'i', 'r', 'a');
  const uint32_t kana = GUNI_COLLATION_SCRIPT('K', 'a', 'n', 'a');
  const uint32_t han = GUNI_COLLATION_SCRIPT('H', 'a', 'n', 'i');
  const uint32_t unknown = GUNI_COLLATION_SCRIPT('Z', 'z', 'z', 'z');
  /* One character of each group; the last two are never moved past. */
  const Codepoints space = {' '}, dash = {'-'}, plus = {'+'}, dollar = {'$'},
                   one = {'1'}, a = {'a'}, alpha = {0x3B1}, ka = {0x30A2},
                   yi = {0x4E00}, none = {0x378};
  struct Case {
    std::vector<uint32_t> list;
    std::vector<Codepoints> order;
  };
  const std::vector<Case> cases = {
      {{unknown}, {space, dash, plus, dollar, one, a, alpha, ka, yi, none}},
      {{greek}, {space, dash, plus, dollar, one, alpha, a, ka, yi, none}},
      {{latin, 5}, {space, dash, plus, dollar, a, one, alpha, ka, yi, none}},
      {{unknown, 5}, {space, dash, plus, dollar, a, alpha, ka, yi, none, one}},
      {{han, unknown, greek},
          {space, dash, plus, dollar, one, yi, a, ka, none, alpha}},
      {{kana, unknown, 3},
          {space, dash, dollar, one, ka, a, alpha, yi, none, plus}},
      {{hira}, {space, dash, plus, dollar, one, ka, a, alpha, yi, none}},
  };
  for (const Case & entry : cases) {
    GUNI_CollationOptions options;
    guni_collation_options_default(&options);
    options.reorder = entry.list.data();
    options.reorder_count = entry.list.size();
    GUNI_Collator collator;
    ASSERT_EQ(guni_collator_init(&collator, &root_table().table, &options),
        GUNI_OK);
    for (size_t index = 1; index < entry.order.size(); ++index) {
      EXPECT_EQ(
          collate(collator, entry.order[index - 1], entry.order[index]), -1)
          << entry.list[0] << " at " << index;
    }
    EXPECT_EQ(collate(collator, {0xFFFE}, {' '}), -1);
  }
  for (const std::vector<uint32_t> & bad :
      std::vector<std::vector<uint32_t>>{{greek, greek}, {hira, kana},
          {unknown, 6}, {0}, {7}, {GUNI_COLLATION_SCRIPT('X', 'x', 'x', 'x')},
          std::vector<uint32_t>(300, greek)}) {
    GUNI_CollationOptions options;
    guni_collation_options_default(&options);
    options.reorder = bad.data();
    options.reorder_count = bad.size();
    GUNI_Collator collator;
    EXPECT_EQ(guni_collator_init(&collator, &root_table().table, &options),
        GUNI_ERR_INVALID)
        << bad[0];
  }
}

TEST(Collation, RefusesArgumentsThatAreWrong) {
  GUNI_CollationOptions options;
  GUNI_Collator collator;
  const GUNI_CollationTable * table = &root_table().table;
  guni_collation_options_default(nullptr);
  EXPECT_EQ(guni_collation_table_options(nullptr, &options), GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collation_table_options(table, nullptr), GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collator_init(nullptr, table, nullptr), GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collator_init(&collator, nullptr, nullptr), GUNI_ERR_INVALID);
  auto refused = [&](void (*change)(GUNI_CollationOptions &)) {
    guni_collation_options_default(&options);
    change(options);
    EXPECT_EQ(
        guni_collator_init(&collator, table, &options), GUNI_ERR_INVALID);
  };
  refused(WITH(o.strength = static_cast<GUNI_CollationStrength>(0)));
  refused(WITH(o.strength = static_cast<GUNI_CollationStrength>(6)));
  refused(WITH(o.alternate = static_cast<GUNI_CollationAlternate>(2)));
  refused(WITH(o.max_variable = static_cast<GUNI_CollationMaxVariable>(4)));
  refused(WITH(o.case_first = static_cast<GUNI_CollationCaseFirst>(3)));
  refused(WITH(o.reorder_count = 1));

  ASSERT_EQ(guni_collator_init(&collator, table, nullptr), GUNI_OK);
  const uint16_t text[1] = {'a'};
  int order = 7;
  EXPECT_EQ(guni_collate_utf16(nullptr, text, 1, text, 1, nullptr, nullptr,
                &order),
      GUNI_ERR_INVALID);
  EXPECT_EQ(order, 0);
  EXPECT_EQ(guni_collate_utf16(&collator, nullptr, 1, text, 1, nullptr,
                nullptr, &order),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collate_utf16(&collator, text, 1, nullptr, 1, nullptr,
                nullptr, &order),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collate_utf16(&collator, text, 1, text, 1, nullptr, nullptr,
                nullptr),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collate_utf8(&collator, "a", 1, "a", 1,
                static_cast<GUNI_Invalid>(3), nullptr, nullptr, &order),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collate_utf8(&collator, nullptr, 1, "a", 1,
                GUNI_INVALID_SKIP, nullptr, nullptr, &order),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collate_utf16(&collator, nullptr, 0, nullptr, 0, nullptr,
                nullptr, &order),
      GUNI_OK);

  GUNI_Limits limits;
  guni_limits_default(&limits);
  limits.max_text_bytes = 3;
  EXPECT_EQ(guni_collate_utf16(
                &collator, text, 1, text, 1, &limits, nullptr, &order),
      GUNI_OK);
  const uint16_t two[2] = {'a', 'a'};
  EXPECT_EQ(guni_collate_utf16(
                &collator, text, 1, two, 2, &limits, nullptr, &order),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(guni_collate_utf8(&collator, "aaaa", 4, "", 0,
                GUNI_INVALID_REFUSE, &limits, nullptr, &order),
      GUNI_ERR_LIMIT);

  GUNI_CollationStream stream;
  EXPECT_EQ(guni_collation_stream_init(nullptr, 1, 1, nullptr),
      GUNI_ERR_INVALID);
  EXPECT_EQ(
      guni_collation_stream_init(&stream, 1, 2, &limits), GUNI_ERR_LIMIT);
  ASSERT_EQ(guni_collation_stream_init(&stream, 1, 2, nullptr), GUNI_OK);
  uint32_t work[128];
  EXPECT_EQ(guni_collation_stream_step(
                &stream, &collator, text, two, work, 128, 0),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collation_stream_step(
                &stream, nullptr, text, two, work, 128, 1),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collation_stream_step(
                &stream, &collator, text, nullptr, work, 128, 1),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collation_stream_step(
                &stream, &collator, text, two, nullptr, 128, 1),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collation_stream_step(
                &stream, &collator, text, two, work, 128, 1),
      GUNI_OK);
  /* What it kept in the buffer cannot be in a smaller one. */
  EXPECT_EQ(guni_collation_stream_step(
                &stream, &collator, text, two, work, 64, 1),
      GUNI_ERR_INVALID);
}

TEST(Collation, IllFormedUtf8IsWhatThePolicySays) {
  GUNI_Collator collator;
  ASSERT_EQ(guni_collator_init(&collator, &root_table().table, nullptr),
      GUNI_OK);
  auto compare = [&](const std::string & a, const std::string & b,
                     GUNI_Invalid policy, GUNI_Result expected) {
    int order = 0;
    EXPECT_EQ(guni_collate_utf8(&collator, a.data(), a.size(), b.data(),
                  b.size(), policy, nullptr, nullptr, &order),
        expected);
    return sign(order);
  };
  const std::string bad = "a\xE1\x80";
  const std::string marked = "a\xEF\xBF\xBD";
  /* Refused wherever it is, though the first letters decide. */
  compare("b" + bad, "c", GUNI_INVALID_REFUSE, GUNI_ERR_INVALID);
  compare("b", "c" + bad, GUNI_INVALID_REFUSE, GUNI_ERR_INVALID);
  EXPECT_EQ(compare(bad, marked, GUNI_INVALID_REPLACE, GUNI_OK), 0);
  EXPECT_EQ(compare(bad + "b", marked + "c", GUNI_INVALID_REPLACE, GUNI_OK),
      -1);
  EXPECT_EQ(compare(bad, "a", GUNI_INVALID_SKIP, GUNI_OK), 0);
  EXPECT_EQ(compare("c\xFFh", "ch", GUNI_INVALID_SKIP, GUNI_OK), 0);
  EXPECT_EQ(compare("c\xFFh", "ch", GUNI_INVALID_REPLACE, GUNI_OK), -1);
  /* Bytes in common that do not end a character. */
  EXPECT_EQ(compare("\xE3\x81\x82", "\xE3\x81\x84", GUNI_INVALID_REFUSE,
                GUNI_OK),
      -1);
}

TEST(Collation, LongRunsOfMarksAreTheSame) {
  std::mt19937 random(11);
  static const Codepoints marks = {0x300, 0x301, 0x308, 0x323, 0x327, 0x34F};
  GUNI_CollationOptions options;
  guni_collation_options_default(&options);
  options.strength = GUNI_COLLATION_QUATERNARY;
  GUNI_Collator collator;
  ASSERT_EQ(guni_collator_init(&collator, &root_table().table, &options),
      GUNI_OK);
  Reference reference(root_mappings(), nullptr, options);
  for (unsigned round = 0; round < 300; ++round) {
    Codepoints a = {'o'};
    size_t runs = 1 + random() % 3;
    for (size_t run = 0; run < runs; ++run) {
      size_t length = 20 + random() % 150;
      size_t kinds = 2 + random() % (marks.size() - 1);
      for (size_t index = 0; index < length; ++index) {
        a.push_back(marks[random() % kinds]);
      }
      a.push_back(random() % 2 != 0 ? 'o' : 's');
    }
    Codepoints b = a;
    size_t at = random() % b.size();
    b[at] = marks[random() % marks.size()];
    int expected = reference.compare(a, b);
    ASSERT_EQ(collate(collator, a, b), expected) << show(a) << "\n" << show(b);
    ASSERT_EQ(collate_stream(collator, a, b, random), expected)
        << show(a) << "\n" << show(b);
  }
}

TEST(Collation, LongTextsAreTheSame) {
  /* Longer than what is held at once, with contexts everywhere in them. */
  std::mt19937 random(12);
  GUNI_CollationOptions options;
  guni_collation_options_default(&options);
  options.strength = GUNI_COLLATION_QUATERNARY;
  options.numeric = true;
  for (bool tailored : {false, true}) {
    GUNI_Collator collator;
    ASSERT_EQ(guni_collator_init(&collator,
                  tailored ? &tailored_table().table : &root_table().table,
                  &options),
        GUNI_OK);
    Reference reference(root_mappings(),
        tailored ? &tailored_mappings() : nullptr, options);
    for (unsigned round = 0; round < 400; ++round) {
      Codepoints a = random_text(random, 500, true);
      Codepoints b = a;
      if (!b.empty()) {
        /* Early in one and undone late, so that both are read far. */
        b[0] = b[0] == 'a' ? 'A' : b[0];
        b[random() % b.size()] = alphabet()[random() % alphabet().size()];
        b = utf16test::decode(utf16test::encode(b));
      }
      int expected = reference.compare(a, b);
      ASSERT_EQ(collate(collator, a, b), expected) << show(a) << "\n" << show(b);
      ASSERT_EQ(collate_stream(collator, a, b, random), expected)
          << show(a) << "\n" << show(b);
    }
  }
  /* A prefix on each side of where the window moves. */
  GUNI_Collator collator;
  ASSERT_EQ(guni_collator_init(&collator, &root_table().table, &options),
      GUNI_OK);
  for (size_t before = 0; before < 200; ++before) {
    Codepoints a(before + 1, 'q');
    a[0] = 'Q';
    Codepoints b(before + 1, 'q');
    a.insert(a.end(), {'k', 0x3042, 0x30FC});
    b.insert(b.end(), {'k', 0x3042, 0x3044});
    options.strength = GUNI_COLLATION_PRIMARY;
    ASSERT_EQ(guni_collator_init(&collator, &root_table().table, &options),
        GUNI_OK);
    ASSERT_EQ(collate(collator, a, b), 0) << before;
  }
}

TEST(Collation, TheWorkGrowsAsTheTextDoes) {
  /* Texts that would cost the square of their length if a contraction, an
   * ordering, a number or a common start were done the plain way. */
  struct Shape {
    const char * name;
    Codepoints unit[3];
  };
  const std::vector<Shape> shapes = {
      {"letters", {{'a'}, {'b'}, {'c'}}},
      {"marks to order", {{'a'}, {0x301, 0x323, 0x327}, {}}},
      {"marks that contract", {{'a'}, {0x327}, {0x301}}},
      {"marks that nearly do", {{'a'}, {0x327}, {0x300}}},
      {"digits", {{'1'}, {'2'}, {}}},
      {"zeros", {{'0'}, {'0'}, {}}},
      {"nowhere to start", {{'h'}, {0x301}, {'h'}}},
      {"ignorable", {{0x200B}, {0}, {0x34F}}},
      {"separators", {{0xFFFE}, {'a', 0xFFFE}, {}}},
  };
  for (unsigned number : {4u, 4u + 5u, 4u + 120u, 4u + 240u}) {
    GUNI_CollationOptions options = settings(number);
    GUNI_Collator collator;
    ASSERT_EQ(guni_collator_init(&collator, &root_table().table, &options),
        GUNI_OK);
    for (const Shape & shape : shapes) {
      size_t total[2];
      for (int large = 0; large < 2; ++large) {
        size_t count = large != 0 ? 16000 : 2000;
        Codepoints text;
        for (const Codepoints & unit : shape.unit) {
          for (size_t index = 0; index < count && !unit.empty(); ++index) {
            text.insert(text.end(), unit.begin(), unit.end());
          }
        }
        Units a = utf16test::encode(text);
        Units b = a;
        a.push_back(0x4E00);
        b.push_back(0x4E01);
        a[0] = 'e'; /* So that all of it is read. */
        b[0] = 'E';
        a.back() = b.back();
        GUNI_CollationStream stream;
        ASSERT_EQ(guni_collation_stream_init(
                      &stream, a.size(), b.size(), nullptr),
            GUNI_OK);
        std::vector<uint32_t> work(4 * a.size() + 1024);
        total[large] = 0;
        while (!stream.done) {
          ASSERT_EQ(guni_collation_stream_step(&stream, &collator, a.data(),
                        b.data(), work.data(), work.size(), 1000),
              GUNI_OK);
          ASSERT_LE(stream.work, 1000u + GUNI_COLLATION_MAX_OVERRUN);
          total[large] += stream.work;
        }
      }
      EXPECT_LT(total[1], total[0] * 11) << shape.name << " " << number;
    }
  }
}

TEST(Collation, RunningOutOfMemoryIsReported) {
  GUNI_Collator collator;
  ASSERT_EQ(guni_collator_init(&collator, &root_table().table, nullptr),
      GUNI_OK);
  Units a(3000, 0x301);
  Units b = a;
  a.insert(a.begin(), 'a');
  b.insert(b.begin(), 'A');
  a[1500] = 0x323;
  b[1500] = 0x323;
  FailingAllocator counting(static_cast<size_t>(-1));
  int order = 0;
  ASSERT_EQ(guni_collate_utf16(&collator, a.data(), a.size(), b.data(),
                b.size(), nullptr, counting.get(), &order),
      GUNI_OK);
  EXPECT_LT(order, 0);
  EXPECT_EQ(counting.live(), 0u);
  size_t requests = counting.requests();
  ASSERT_GT(requests, 1u);
  for (size_t refuse = 0; refuse < requests; ++refuse) {
    FailingAllocator failing(refuse);
    order = 5;
    EXPECT_EQ(guni_collate_utf16(&collator, a.data(), a.size(), b.data(),
                  b.size(), nullptr, failing.get(), &order),
        GUNI_ERR_OOM);
    EXPECT_EQ(order, 0);
    EXPECT_EQ(failing.live(), 0u);
  }
}

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
