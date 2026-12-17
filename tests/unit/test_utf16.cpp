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
 * The UTF-16 entry points and the resumable case stream.
 *
 * The reference for what a mapping produces is the codepoint path, which
 * shares the tables with the code under test and none of its context
 * handling: it answers each condition by looking about the text, and the
 * stream from state it carries. The UTF-8 paths are a second reading, with
 * the text cut at its lone surrogates, which UTF-8 cannot carry. ICU is the
 * reference from outside (make check-oracle-icu-utf16).
 */

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/unicode/unicode.h>

#include "utf16_helpers.h"

namespace {

using namespace utf16test;

const GUNI_CaseTailoring kTailorings[] = {
  GUNI_LANG_NONE, GUNI_LANG_TURKIC, GUNI_LANG_LITHUANIAN};

/** What the codepoint path makes of the same text. */
Units reference(GUNI_CaseOp op, GUNI_CaseTailoring tailoring,
    const Units & text) {
  Codepoints in = decode(text);
  Codepoints out(in.size() * GUNI_CASE_MAX_EXPANSION + 1);
  size_t written = 0;
  GUNI_Result result;
  if (op == GUNI_CASE_OP_UPPER) {
    result = guni_to_upper(in.data(), in.size(), tailoring, nullptr,
        out.data(), out.size(), &written);
  }
  else if (op == GUNI_CASE_OP_LOWER) {
    result = guni_to_lower(in.data(), in.size(), tailoring, nullptr,
        out.data(), out.size(), &written);
  }
  else {
    result = guni_case_fold(in.data(), in.size(),
        op == GUNI_CASE_OP_FOLD_TURKIC, nullptr, out.data(), out.size(),
        &written);
  }
  EXPECT_EQ(result, GUNI_OK);
  out.resize(written);
  return encode(out);
}

GUNI_Result call(GUNI_CaseOp op, GUNI_CaseTailoring tailoring,
    const Units & text, uint16_t * out, size_t cap, size_t * written) {
  if (op == GUNI_CASE_OP_UPPER) {
    return guni_to_upper_utf16(text.data(), text.size(), tailoring, nullptr,
        out, cap, written);
  }
  if (op == GUNI_CASE_OP_LOWER) {
    return guni_to_lower_utf16(text.data(), text.size(), tailoring, nullptr,
        out, cap, written);
  }
  return guni_case_fold_utf16(text.data(), text.size(),
      op == GUNI_CASE_OP_FOLD_TURKIC, nullptr, out, cap, written);
}

Units whole(GUNI_CaseOp op, GUNI_CaseTailoring tailoring, const Units & text) {
  size_t needed = 0;
  GUNI_Result first = call(op, tailoring, text, nullptr, 0, &needed);
  EXPECT_EQ(first, needed == 0 ? GUNI_OK : GUNI_ERR_LIMIT);
  Units out(needed);
  size_t written = 0;
  EXPECT_EQ(call(op, tailoring, text, out.data(), out.size(), &written),
      GUNI_OK);
  EXPECT_EQ(written, needed);
  return out;
}

/** Drive the stream to the end, checking the bound on every step. */
Units streamed(GUNI_CaseOp op, GUNI_CaseTailoring tailoring,
    const Units & text, size_t budget, size_t cap, size_t * total_work) {
  GUNI_CaseStream stream;
  EXPECT_EQ(guni_case_stream_init(&stream, op, tailoring, text.size(),
                nullptr),
      GUNI_OK);
  Units out;
  Units piece(cap);
  size_t work = 0;
  size_t steps = 0;
  while (!stream.done) {
    /* The text may move between steps: the stream holds no pointer to it. */
    Units moved(text);
    GUNI_CaseStream copy = stream;
    memset(&stream, 0xA5, sizeof(stream));
    size_t written = 0;
    EXPECT_EQ(guni_case_stream_step(&copy, moved.data(), budget, piece.data(),
                  cap, &written),
        GUNI_OK);
    stream = copy;
    EXPECT_LE(written, cap);
    EXPECT_LE(stream.work, budget + GUNI_STREAM_MAX_OVERRUN);
    work += stream.work;
    out.insert(out.end(), piece.begin(), piece.begin() + (ptrdiff_t)written);
    if (++steps > 4 * text.size() + 4) {
      ADD_FAILURE() << "the stream is not advancing";
      break;
    }
  }
  if (total_work != nullptr) {
    *total_work = work;
  }
  return out;
}

void check(const Units & text) {
  for (int op = 0; op < GUNI_CASE_OP_COUNT; ++op) {
    for (GUNI_CaseTailoring tailoring : kTailorings) {
      const GUNI_CaseOp which = (GUNI_CaseOp)op;
      ASSERT_EQ(whole(which, tailoring, text),
          reference(which, tailoring, text))
          << "op " << op << " tailoring " << tailoring << " text "
          << show(text);
    }
  }
}

TEST(Utf16, DecodeAndEncode) {
  uint32_t cp = 0;
  const uint16_t pair[] = {0xD834, 0xDD1E};
  EXPECT_EQ(guni_utf16_decode(pair, 2, &cp), 2u);
  EXPECT_EQ(cp, 0x1D11Eu);
  EXPECT_EQ(guni_utf16_decode(pair, 1, &cp), 1u);
  EXPECT_EQ(cp, 0xD834u) << "a leading surrogate at the end";
  EXPECT_EQ(guni_utf16_decode(pair + 1, 1, &cp), 1u);
  EXPECT_EQ(cp, 0xDD1Eu) << "a trailing surrogate with no leading one";
  cp = 7;
  EXPECT_EQ(guni_utf16_decode(pair, 0, &cp), 0u);
  EXPECT_EQ(cp, 7u);
  uint16_t units[GUNI_UTF16_MAX_LENGTH];
  EXPECT_EQ(guni_utf16_encode(0x110000, units), 0u);
  for (uint32_t value = 0; value <= 0x10FFFF; ++value) {
    size_t written = guni_utf16_encode(value, units);
    ASSERT_EQ(written, value < 0x10000 ? 1u : 2u);
    ASSERT_EQ(guni_utf16_decode(units, written, &cp), written);
    ASSERT_EQ(cp, value);
  }
}

/* Every codepoint, surrogates included, in contexts that each of the five
 * conditions can see. */
TEST(Utf16, EveryCodepointMapsAsTheCodepointPathDoes) {
  const struct {
    Codepoints before;
    Codepoints after;
  } frames[] = {
    {{}, {}},
    {{'A'}, {0x03A3}},
    {{0x03A3}, {'A'}},
    {{'I'}, {0x0307}},
    {{0x012F}, {0x0301}},
  };
  for (const auto & frame : frames) {
    Codepoints text;
    for (uint32_t cp = 0; cp <= 0x10FFFF; ++cp) {
      text.insert(text.end(), frame.before.begin(), frame.before.end());
      text.push_back(cp);
      text.insert(text.end(), frame.after.begin(), frame.after.end());
      text.push_back(' ');
    }
    check(encode(text));
  }
}

TEST(Utf16, GeneratedStringsMatchTheCodepointPath) {
  Generator generator(20261217);
  for (int round = 0; round < 20000; ++round) {
    const Units text = generator.text(1 + round % 24);
    check(text);
    if (::testing::Test::HasFatalFailure()) {
      return;
    }
  }
}

TEST(Utf16, ALoneSurrogateAtEveryPosition) {
  const Codepoints base = {'A', 'i', 0x03A3, '.', 0x0307, 'I', 0x0307, 0x012E,
      0x0301, 0x00DF, 0x1D400, 0x03A3, 0x0345, 0xFB03};
  for (uint16_t surrogate : {0xD800, 0xDBFF, 0xDC00, 0xDFFF}) {
    const Units text = encode(base);
    for (size_t at = 0; at <= text.size(); ++at) {
      Units spliced = text;
      spliced.insert(spliced.begin() + (ptrdiff_t)at, surrogate);
      check(spliced);
    }
  }
}

/* UTF-8 cannot carry a lone surrogate. Nothing looks past one - it is neither
 * cased nor case-ignorable and its combining class is 0 - so the text cut at
 * its lone surrogates and mapped by the UTF-8 entry points is the same text. */
TEST(Utf16, AgreesWithTheUtf8EntryPoints) {
  Generator generator(8);
  for (int round = 0; round < 20000; ++round) {
    const Units text = generator.text(1 + round % 32);
    const Codepoints codepoints = decode(text);
    for (GUNI_CaseTailoring tailoring : kTailorings) {
      for (int op = 0; op < 3; ++op) {
        Codepoints joined;
        std::string segment;
        auto flush = [&]() {
          std::string out(segment.size() * 6 + 8, '\0');
          size_t written = 0;
          GUNI_Result result;
          if (op == GUNI_CASE_OP_UPPER) {
            result = guni_to_upper_utf8(segment.data(), segment.size(),
                GUNI_INVALID_REFUSE, tailoring, nullptr, out.data(),
                out.size(), &written);
          }
          else if (op == GUNI_CASE_OP_LOWER) {
            result = guni_to_lower_utf8(segment.data(), segment.size(),
                GUNI_INVALID_REFUSE, tailoring, nullptr, out.data(),
                out.size(), &written);
          }
          else {
            result = guni_case_fold_utf8(segment.data(), segment.size(),
                GUNI_INVALID_REFUSE, false, nullptr, out.data(), out.size(),
                &written);
          }
          ASSERT_EQ(result, GUNI_OK);
          out.resize(written);
          const Codepoints mapped = from_utf8(out);
          joined.insert(joined.end(), mapped.begin(), mapped.end());
          segment.clear();
        };
        for (uint32_t cp : codepoints) {
          if (guni_is_surrogate(cp)) {
            flush();
            joined.push_back(cp);
          }
          else {
            char bytes[GUNI_UTF8_MAX_LENGTH];
            segment.append(bytes, guni_utf8_encode(cp, bytes));
          }
        }
        flush();
        ASSERT_EQ(whole((GUNI_CaseOp)op, tailoring, text), encode(joined))
            << "op " << op << " tailoring " << tailoring << " text "
            << show(text);
      }
    }
  }
}

TEST(Utf16, TheStreamGivesTheSameTextAtEveryBudget) {
  Generator generator(4);
  for (int round = 0; round < 1500; ++round) {
    const Units text = generator.text(1 + round % 40);
    const GUNI_CaseOp op = (GUNI_CaseOp)(round % GUNI_CASE_OP_COUNT);
    const GUNI_CaseTailoring tailoring = kTailorings[round % 3];
    const Units expected = whole(op, tailoring, text);
    for (size_t budget : {size_t(1), size_t(2), size_t(3), size_t(7),
             size_t(1000)}) {
      size_t work = 0;
      ASSERT_EQ(streamed(op, tailoring, text, budget,
                    GUNI_CASE_STREAM_MIN_CAP + round % 3, &work),
          expected)
          << "budget " << budget << " " << show(text);
      ASSERT_LE(work, 2 * text.size()) << show(text);
    }
  }
}

/* The texts that make one character's condition look a long way: the work of a
 * step stays at its budget, and the whole stays linear. */
TEST(Utf16, ALongLookAheadIsSpreadOverSteps) {
  const size_t run = 100000;
  Units sigma = {'A', 0x03A3};
  sigma.insert(sigma.end(), run, '.');
  Units above = {'I'};
  above.insert(above.end(), run, 0x0316); /* class 220, which may intervene */
  above.push_back(0x0300);
  Units dot = {'I'};
  dot.insert(dot.end(), run, 0x0316);
  dot.push_back(0x0307);
  const struct {
    const Units * text;
    GUNI_CaseTailoring tailoring;
  } cases[] = {{&sigma, GUNI_LANG_NONE}, {&above, GUNI_LANG_LITHUANIAN},
      {&dot, GUNI_LANG_TURKIC}};
  for (const auto & entry : cases) {
    size_t work = 0;
    EXPECT_EQ(streamed(GUNI_CASE_OP_LOWER, entry.tailoring, *entry.text, 512,
                  64, &work),
        reference(GUNI_CASE_OP_LOWER, entry.tailoring, *entry.text));
    EXPECT_LE(work, 2 * entry.text->size());
  }
}

/* Many characters that each look ahead must not look over one another. */
TEST(Utf16, TheTotalWorkIsAtMostTwiceTheLength) {
  for (uint16_t unit : {uint16_t(0x03A3), uint16_t('I'), uint16_t(0x012E)}) {
    Units text;
    for (int index = 0; index < 4000; ++index) {
      text.push_back(unit);
      for (int mark = 0; mark < 5; ++mark) {
        text.push_back(unit == 0x03A3 ? '.' : 0x0316);
      }
    }
    for (GUNI_CaseTailoring tailoring : kTailorings) {
      size_t work = 0;
      streamed(GUNI_CASE_OP_LOWER, tailoring, text, 100, 64, &work);
      EXPECT_LE(work, 2 * text.size());
    }
  }
}

TEST(Utf16, FoldedEquality) {
  const Units sharp = {0x00DF, 0xD800};
  const Units two = {'S', 's', 0xD800};
  const Units other = {'S', 's', 0xD801};
  EXPECT_TRUE(guni_case_folded_equal_utf16(sharp.data(), 2, two.data(), 3,
      false));
  EXPECT_FALSE(guni_case_folded_equal_utf16(sharp.data(), 2, other.data(), 3,
      false));
  EXPECT_FALSE(guni_case_folded_equal_utf16(sharp.data(), 2, two.data(), 2,
      false));
  EXPECT_TRUE(guni_case_folded_equal_utf16(nullptr, 0, nullptr, 0, false));
  EXPECT_FALSE(guni_case_folded_equal_utf16(nullptr, 1, nullptr, 0, false));
}

TEST(Utf16, CaseArgumentsAndLimits) {
  const uint16_t text[] = {'a', 0x00DF};
  uint16_t out[8];
  size_t written = 99;
  EXPECT_EQ(guni_to_upper_utf16(nullptr, 1, GUNI_LANG_NONE, nullptr, out, 8,
                &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_to_upper_utf16(text, 2, GUNI_LANG_NONE, nullptr, nullptr, 8,
                &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_to_upper_utf16(text, 2, GUNI_LANG_NONE, nullptr, out, 8,
                nullptr),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_to_upper_utf16(text, 2, GUNI_LANG_NONE, nullptr, out, 2,
                &written),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(written, 3u);
  GUNI_Limits limits;
  guni_limits_default(&limits);
  limits.max_text_bytes = 2;
  EXPECT_EQ(guni_to_upper_utf16(text, 2, GUNI_LANG_NONE, &limits, out, 8,
                &written),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(written, 0u);

  GUNI_CaseStream stream;
  EXPECT_EQ(guni_case_stream_init(nullptr, GUNI_CASE_OP_UPPER, GUNI_LANG_NONE,
                2, nullptr),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_case_stream_init(&stream, GUNI_CASE_OP_COUNT, GUNI_LANG_NONE,
                2, nullptr),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_case_stream_init(&stream, GUNI_CASE_OP_UPPER, GUNI_LANG_NONE,
                2, &limits),
      GUNI_ERR_LIMIT);
  ASSERT_EQ(guni_case_stream_init(&stream, GUNI_CASE_OP_UPPER, GUNI_LANG_NONE,
                2, nullptr),
      GUNI_OK);
  EXPECT_EQ(guni_case_stream_step(&stream, nullptr, 1, out, 8, &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_case_stream_step(&stream, text, 0, out, 8, &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_case_stream_step(&stream, text, 1, out,
                GUNI_CASE_STREAM_MIN_CAP - 1, &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_case_stream_step(&stream, text, 1, nullptr, 8, &written),
      GUNI_ERR_INVALID);

  ASSERT_EQ(guni_case_stream_init(&stream, GUNI_CASE_OP_UPPER, GUNI_LANG_NONE,
                0, nullptr),
      GUNI_OK);
  EXPECT_TRUE(stream.done);
  EXPECT_EQ(guni_case_stream_step(&stream, nullptr, 1, out, 8, &written),
      GUNI_OK);
  EXPECT_EQ(written, 0u);
}

} // namespace

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
