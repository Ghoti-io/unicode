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
 * The word-list provider (src/break/sadict.c): that it cuts Thai, Lao, Khmer
 * and Burmese at word boundaries, that it never cuts inside a cluster, that
 * its one-run cache cannot answer for the wrong text, and that running out of
 * memory degrades to "no break" rather than to a wrong break.
 *
 * What it agrees with ICU on is tools/oracle/sa_break_diff.py's to say; this
 * file is what a build with no container can check.
 */

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/unicode/unicode.h>

#include "../failing_allocator.h"

namespace {

/** The interior line-break offsets of @p text, in bytes, with the dictionary. */
std::vector<size_t> cuts(GUNI_SaDictionary * dictionary,
    const std::string & text) {
  GUNI_BreakProvider provider = guni_sa_dictionary_provider(dictionary);
  GUNI_BreakOptions options;
  std::memset(&options, 0, sizeof(options));
  options.kind = GUNI_BREAK_LINE;
  options.provider = &provider;
  size_t needed = 0;
  guni_break_all(&options, text.data(), text.size(), nullptr, 0, &needed);
  std::vector<size_t> all(needed);
  size_t written = 0;
  EXPECT_EQ(guni_break_all(&options, text.data(), text.size(), all.data(),
                all.size(), &written),
      GUNI_OK);
  std::vector<size_t> interior;
  for (size_t offset : all) {
    if (offset > 0 && offset < text.size()) {
      interior.push_back(offset);
    }
  }
  return interior;
}

/** The text with a bar where a break is allowed, for readable failures. */
std::string marked(GUNI_SaDictionary * dictionary, const std::string & text) {
  std::string out;
  size_t from = 0;
  for (size_t offset : cuts(dictionary, text)) {
    out += text.substr(from, offset - from) + "|";
    from = offset;
  }
  return out + text.substr(from);
}

class SaDictionary : public ::testing::Test {
protected:
  void SetUp() override { dictionary = guni_sa_dictionary_create(nullptr); }
  void TearDown() override { guni_sa_dictionary_free(dictionary); }
  GUNI_SaDictionary * dictionary = nullptr;
};

TEST_F(SaDictionary, ThaiIsCutAtItsWords) {
  EXPECT_EQ(marked(dictionary, "ภาษาไทยเป็นภาษาราชการ"),
      "ภาษา|ไทย|เป็น|ภาษา|ราชการ");
  EXPECT_EQ(marked(dictionary, "สวัสดีครับ"), "สวัสดี|ครับ");
}

TEST_F(SaDictionary, LaoIsCutAtItsWords) {
  EXPECT_EQ(marked(dictionary, "ເປັນໄປ"), "ເປັນ|ໄປ");
}

TEST_F(SaDictionary, KhmerIsCutAtItsWords) {
  EXPECT_EQ(marked(dictionary, "ឥតគំនិតអារក្ស"), "ឥតគំនិត|អារក្ស");
}

TEST_F(SaDictionary, BurmeseIsCutAtItsWords) {
  EXPECT_EQ(marked(dictionary, "မြန်မာစကား"), "မြန်မာ|စကား");
}

TEST_F(SaDictionary, WithoutAProviderThereIsNoBreakInside) {
  GUNI_BreakOptions options;
  std::memset(&options, 0, sizeof(options));
  options.kind = GUNI_BREAK_LINE;
  const std::string text = "ภาษาไทย";
  for (size_t offset = 1; offset < text.size(); ++offset) {
    if ((text[offset] & 0xC0) == 0x80) {
      continue;
    }
    EXPECT_FALSE(guni_break_at(&options, text.data(), text.size(), offset))
        << offset;
  }
}

TEST_F(SaDictionary, TheRunIsOnlyTheSouthEastAsianPart) {
  /* The space and the Latin are the rules' own; only the Thai is the
   * provider's, and the rules still break after the space. */
  EXPECT_EQ(marked(dictionary, "abc ภาษาไทย def"), "abc |ภาษา|ไทย |def");
}

TEST_F(SaDictionary, AChangeOfScriptIsABreak) {
  EXPECT_EQ(marked(dictionary, "ภาษาເປັນ"), "ภาษา|ເປັນ");
}

TEST_F(SaDictionary, ASingleWordIsNotCut) {
  EXPECT_EQ(marked(dictionary, "ภาษา"), "ภาษา");
  EXPECT_EQ(marked(dictionary, "ก"), "ก");
}

TEST_F(SaDictionary, NothingIsCutInsideAClusterWhateverTheText) {
  /* Letters the lists do not know, with their marks: the unknown stretch is
   * kept in clusters, so no break lands before a combining mark or after a
   * vowel written ahead of its consonant. Every position of every prefix of
   * a long run is asked, which is also what a layout engine does. */
  const std::string text = "เแกขฃคฅฆงจฉชซฌญฎฏฐฑฒณดตถทธนบปผฝพฟภมยรฤลฦวศษสหฬอฮ"
                           "ะัาำิีึืุูเแโใไ็่้๊๋์";
  for (size_t offset : cuts(dictionary, text)) {
    uint32_t after = 0;
    bool bad = false;
    ASSERT_GT(guni_utf8_decode(text.data() + offset, text.size() - offset,
        &after, &bad), 0u);
    GUNI_GeneralCategory gc = guni_general_category(after);
    EXPECT_NE(gc, GUNI_GC_NONSPACING_MARK) << offset;
    EXPECT_NE(gc, GUNI_GC_SPACING_MARK) << offset;
    uint32_t before = 0;
    size_t back = offset;
    while (back > 0 && (text[back - 1] & 0xC0) == 0x80) {
      --back;
    }
    --back;
    ASSERT_GT(guni_utf8_decode(text.data() + back, offset - back, &before,
        &bad), 0u);
    EXPECT_FALSE(before >= 0x0E40 && before <= 0x0E44) << offset;
  }
}

TEST_F(SaDictionary, AKnownWordIsNotEndedBeforeAMarkOrAfterAPrecedingVowel) {
  /* The corpus the ICU comparison uses is whole words, so a word edge beside
   * a mark never arises in it; this is the only place it is asked. "ภาษา"
   * followed by a mark has its word edge exactly where a mark may not start a
   * line, and a prepositive vowel before a known word may not be left behind. */
  auto has = [&](const std::string & text, size_t offset) {
    std::vector<size_t> found = cuts(dictionary, text);
    return std::find(found.begin(), found.end(), offset) != found.end();
  };
  const std::string marked_word = "ภาษา\xE0\xB9\x87"; // U+0E47, a mark
  EXPECT_FALSE(has(marked_word, marked_word.size() - 3)) << marked(dictionary, marked_word);
  const std::string led = "เภาษา"; // U+0E40 then a word
  EXPECT_FALSE(has(led, 3)) << marked(dictionary, led);
}

TEST_F(SaDictionary, AnUnknownStretchIsKeptWhole) {
  /* U+1000 followed by a Tai Tham letter has no list; nothing inside it is cut. */
  EXPECT_EQ(marked(dictionary, "\xE1\xA8\xA0\xE1\xA8\xA1\xE1\xA8\xA2"),
      "\xE1\xA8\xA0\xE1\xA8\xA1\xE1\xA8\xA2");
}

TEST_F(SaDictionary, OneObjectAnswersForTwoTextsInTurn) {
  /* The cache holds the last run. Asking about a different text at the same
   * offsets must not be answered from it, and neither must the same text
   * after another has been asked about in between. */
  const std::string a = "ภาษาไทย";
  const std::string b = "สวัสดีครับ";
  for (int round = 0; round < 3; ++round) {
    EXPECT_EQ(marked(dictionary, a), "ภาษา|ไทย");
    EXPECT_EQ(marked(dictionary, b), "สวัสดี|ครับ");
  }
  /* Same length, same offsets, different letters. */
  EXPECT_EQ(marked(dictionary, "ภาษาไทย"), "ภาษา|ไทย");
  EXPECT_NE(marked(dictionary, "ไทยภาษา"), "ภาษา|ไทย");
}

TEST_F(SaDictionary, CodepointsAndUtf8AgreeUpToTheirUnits) {
  const std::string text = "ภาษาไทยเป็นภาษาราชการ";
  std::vector<uint32_t> codepoints;
  for (size_t at = 0; at < text.size();) {
    uint32_t cp = 0;
    bool bad = false;
    size_t used = guni_utf8_decode(text.data() + at, text.size() - at, &cp, &bad);
    ASSERT_GT(used, 0u);
    codepoints.push_back(cp);
    at += used;
  }
  GUNI_BreakProvider provider = guni_sa_dictionary_provider(dictionary);
  GUNI_BreakOptions options;
  std::memset(&options, 0, sizeof(options));
  options.kind = GUNI_BREAK_LINE;
  options.provider = &provider;
  std::string seen;
  for (size_t index = 1; index < codepoints.size(); ++index) {
    seen += guni_break_at_codepoints(&options, codepoints.data(),
                codepoints.size(), index)
        ? '1'
        : '0';
  }
  std::string expected;
  size_t bytes = 0;
  std::vector<size_t> byte_cuts = cuts(dictionary, text);
  for (size_t index = 0; index < codepoints.size(); ++index) {
    if (index > 0) {
      expected += std::find(byte_cuts.begin(), byte_cuts.end(), bytes)
              != byte_cuts.end()
          ? '1'
          : '0';
    }
    char buffer[4];
    bytes += guni_utf8_encode(codepoints[index], buffer);
  }
  EXPECT_EQ(seen, expected);
}

TEST(SaDictionaryLifecycle, FreeingNullIsFine) {
  guni_sa_dictionary_free(nullptr);
}

TEST(SaDictionaryLifecycle, AnAllocatorIsUsedAndEverythingIsGivenBack) {
  gunitest::FailingAllocator allocator(static_cast<size_t>(-1));
  GUNI_SaDictionary * dictionary = guni_sa_dictionary_create(allocator.get());
  ASSERT_NE(dictionary, nullptr);
  EXPECT_EQ(marked(dictionary, "ภาษาไทย"), "ภาษา|ไทย");
  guni_sa_dictionary_free(dictionary);
  EXPECT_EQ(allocator.live(), 0u);
}

TEST(SaDictionaryLifecycle, EveryRefusedAllocationIsNoBreakNeverAWrongOne) {
  const std::string text = "ภาษาไทยเป็นภาษาราชการ";
  /* Count the requests a clean run makes, then refuse each in turn. */
  gunitest::FailingAllocator counting(static_cast<size_t>(-1));
  {
    GUNI_SaDictionary * dictionary = guni_sa_dictionary_create(counting.get());
    ASSERT_NE(dictionary, nullptr);
    (void)cuts(dictionary, text);
    guni_sa_dictionary_free(dictionary);
  }
  ASSERT_GT(counting.requests(), 0u);
  for (size_t fail = 0; fail < counting.requests(); ++fail) {
    gunitest::FailingAllocator allocator(fail, 0);
    GUNI_SaDictionary * dictionary = guni_sa_dictionary_create(allocator.get());
    if (dictionary == nullptr) {
      EXPECT_EQ(allocator.live(), 0u) << fail;
      continue;
    }
    std::vector<size_t> found = cuts(dictionary, text);
    /* Either every break or none of them: a half-built answer is the defect. */
    EXPECT_TRUE(found.empty() || found.size() == 4u) << fail;
    guni_sa_dictionary_free(dictionary);
    EXPECT_EQ(allocator.live(), 0u) << fail;
  }
}

} // namespace

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
