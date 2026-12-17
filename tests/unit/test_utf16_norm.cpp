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
 * Normalisation over UTF-16, whole and a bounded amount at a time.
 *
 * The reference is the codepoint path, which orders and composes in the
 * caller's buffer in two passes, where the stream works a segment at a time
 * and sorts a long run by counting. The UTF-8 path is a second reading, with
 * the text cut at its lone surrogates. NormalizationTest.txt is in
 * tests/conformance/test_norm.cpp, and ICU answers from outside in
 * make check-oracle-icu-utf16.
 */

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/unicode/unicode.h>

#include "failing_allocator.h"
#include "utf16_helpers.h"

namespace {

using namespace utf16test;

const GUNI_NormForm kForms[] = {GUNI_NFC, GUNI_NFD, GUNI_NFKC, GUNI_NFKD};

Units reference(GUNI_NormForm form, const Units & text) {
  Codepoints in = decode(text);
  Codepoints out(in.size() * GUNI_NORM_MAX_EXPANSION_NFKD + 1);
  size_t written = 0;
  EXPECT_EQ(guni_normalize(form, in.data(), in.size(), nullptr, out.data(),
                out.size(), &written),
      GUNI_OK);
  out.resize(written);
  return encode(out);
}

Units whole(GUNI_NormForm form, const Units & text) {
  size_t needed = 0;
  GUNI_Result first = guni_normalize_utf16(form, text.data(), text.size(),
      nullptr, nullptr, nullptr, 0, &needed);
  EXPECT_EQ(first, needed == 0 ? GUNI_OK : GUNI_ERR_LIMIT);
  Units out(needed);
  size_t written = 0;
  EXPECT_EQ(guni_normalize_utf16(form, text.data(), text.size(), nullptr,
                nullptr, out.data(), out.size(), &written),
      GUNI_OK);
  EXPECT_EQ(written, needed) << "the preflight length is exact";
  return out;
}

struct Driven {
  Units out;
  size_t work = 0;
  size_t work_cap = 0;
  size_t steps = 0;
};

/** Drive a stream, starting with no working buffer and growing it as asked. */
Driven streamed(GUNI_NormForm form, const Units & text, size_t budget,
    size_t cap) {
  Driven run;
  GUNI_NormStream stream;
  EXPECT_EQ(guni_norm_stream_init(&stream, form, text.size(), nullptr),
      GUNI_OK);
  std::vector<uint32_t> work;
  Units piece(cap);
  while (!stream.done) {
    /* Everything may move between steps. */
    Units moved(text);
    std::vector<uint32_t> buffer(work);
    GUNI_NormStream copy = stream;
    memset(&stream, 0xA5, sizeof(stream));
    size_t written = 0;
    GUNI_Result result = guni_norm_stream_step(&copy, moved.data(),
        buffer.data(), buffer.size(), budget, piece.data(), cap, &written);
    stream = copy;
    work = buffer;
    EXPECT_LE(written, cap);
    EXPECT_LE(stream.work, budget + GUNI_STREAM_MAX_OVERRUN);
    run.work += stream.work;
    run.out.insert(run.out.end(), piece.begin(),
        piece.begin() + (ptrdiff_t)written);
    if (result == GUNI_ERR_LIMIT) {
      EXPECT_GT(stream.work_needed, work.size());
      work.resize(stream.work_needed, 0xDEADBEEFu);
    }
    else {
      EXPECT_EQ(result, GUNI_OK);
      EXPECT_TRUE(written != 0 || stream.work != 0 || stream.done);
      if (result != GUNI_OK) {
        break;
      }
    }
    if (++run.steps > 100 * text.size() + 100) {
      ADD_FAILURE() << "the stream is not advancing";
      break;
    }
  }
  run.work_cap = work.size();
  return run;
}

void check(const Units & text) {
  for (GUNI_NormForm form : kForms) {
    const Units expected = reference(form, text);
    ASSERT_EQ(whole(form, text), expected)
        << "form " << form << " text " << show(text);
    bool normalized = false;
    ASSERT_EQ(guni_is_normalized_utf16(form, text.data(), text.size(),
                  nullptr, nullptr, &normalized),
        GUNI_OK);
    ASSERT_EQ(normalized, expected == text)
        << "form " << form << " text " << show(text);
    GUNI_QuickCheck quick =
        guni_quick_check_utf16(form, text.data(), text.size());
    if (quick != GUNI_QC_MAYBE) {
      ASSERT_EQ(quick == GUNI_QC_YES, expected == text) << show(text);
    }
  }
}

TEST(Utf16Norm, GeneratedStringsMatchTheCodepointPath) {
  Generator generator(16);
  for (int round = 0; round < 20000; ++round) {
    check(generator.text(1 + round % 24));
    if (::testing::Test::HasFatalFailure()) {
      return;
    }
  }
}

TEST(Utf16Norm, ALoneSurrogateAtEveryPosition) {
  const Codepoints base = {'A', 0x0301, 0x0316, 0x00C0, 0x0344, 0x1100, 0x1161,
      0x11A8, 0x1D15E, 0x09C7, 0x09BE, 0xFDFA, 0x212B, 0x0F73, 0x0F71};
  for (uint16_t surrogate : {0xD800, 0xDBFF, 0xDC00, 0xDFFF}) {
    const Units text = encode(base);
    for (size_t at = 0; at <= text.size(); ++at) {
      Units spliced = text;
      spliced.insert(spliced.begin() + (ptrdiff_t)at, surrogate);
      check(spliced);
    }
  }
}

/* A surrogate is a boundary on both sides, so the text cut at its lone
 * surrogates and normalised through UTF-8 is the same text. */
TEST(Utf16Norm, AgreesWithTheUtf8EntryPoint) {
  Generator generator(32);
  for (int round = 0; round < 20000; ++round) {
    const Units text = generator.text(1 + round % 32);
    for (GUNI_NormForm form : kForms) {
      Codepoints joined;
      std::string segment;
      auto flush = [&]() {
        std::string out(segment.size() * 12 + 8, '\0');
        size_t written = 0;
        ASSERT_EQ(guni_normalize_utf8(form, segment.data(), segment.size(),
                      GUNI_INVALID_REFUSE, nullptr, out.data(), out.size(),
                      &written),
            GUNI_OK);
        out.resize(written);
        const Codepoints mapped = from_utf8(out);
        joined.insert(joined.end(), mapped.begin(), mapped.end());
        segment.clear();
      };
      for (uint32_t cp : decode(text)) {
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
      ASSERT_EQ(whole(form, text), encode(joined))
          << "form " << form << " text " << show(text);
    }
  }
}

TEST(Utf16Norm, TheStreamGivesTheSameTextAtEveryBudget) {
  Generator generator(64);
  for (int round = 0; round < 1500; ++round) {
    const Units text = generator.text(1 + round % 60);
    const GUNI_NormForm form = kForms[round % 4];
    const Units expected = reference(form, text);
    for (size_t budget : {size_t(1), size_t(2), size_t(3), size_t(7),
             size_t(1000)}) {
      ASSERT_EQ(streamed(form, text, budget,
                    GUNI_NORM_STREAM_MIN_CAP + round % 4).out,
          expected)
          << "budget " << budget << " " << show(text);
    }
  }
}

/** One starter and then @p length marks in the worst order for a sort. */
Units long_run(size_t length) {
  const uint16_t marks[] = {0x0345, 0x0301, 0x0344, 0x0316, 0x0F73, 0x05B0};
  Units text = {'a'};
  for (size_t index = 0; index < length; ++index) {
    text.push_back(marks[(index * 6) / length]);
    if (index % 5 == 0) {
      text.push_back(0x0302);
    }
  }
  return text;
}

/* The case that decides the design: the ordering of one run is itself spread
 * over steps, and the whole stays linear in the run. */
TEST(Utf16Norm, ALongRunOfMarksIsOrderedABoundedAmountAtATime) {
  for (size_t length : {size_t(30), size_t(33), size_t(100),
           size_t(1) << 17}) {
    const Units text = long_run(length);
    for (GUNI_NormForm form : kForms) {
      const Units expected = reference(form, text);
      Driven run = streamed(form, text, 4096, 64);
      ASSERT_EQ(run.out, expected) << "form " << form << " " << length;
      const size_t decomposed = decode(reference(GUNI_NFKD, text)).size();
      EXPECT_LE(run.work, 24 * decomposed + 1024) << length;
      EXPECT_LE(run.work_cap, 4 * decomposed + 128) << length;
      EXPECT_EQ(whole(form, text), expected);
    }
  }
}

/* Many runs just past the insertion sort's length cost the counting sort its
 * fixed part each time, which the bound on the total has to cover. */
TEST(Utf16Norm, ManyShortRunsStayWithinTheTotalBound) {
  Units text;
  for (int run = 0; run < 2000; ++run) {
    text.push_back('a');
    for (int mark = 0; mark < 33; ++mark) {
      text.push_back(mark < 16 ? 0x0301 : 0x0316);
    }
  }
  Driven run = streamed(GUNI_NFD, text, 100, 64);
  EXPECT_EQ(run.out, reference(GUNI_NFD, text));
  EXPECT_LE(run.work, 24 * text.size());
}

/* Characters that begin with a composing starter are not boundaries, so these
 * make one segment with many starters in it. */
TEST(Utf16Norm, ASegmentOfManyStarters) {
  Units text = {0x1100};
  for (int index = 0; index < 20000; ++index) {
    text.push_back(0x1161);
    text.push_back(0x0301);
    text.push_back(0x0316);
  }
  for (GUNI_NormForm form : kForms) {
    EXPECT_EQ(streamed(form, text, 500, 64).out, reference(form, text));
    EXPECT_EQ(whole(form, text), reference(form, text));
  }
}

/* Every refusal of an allocation is reported, and nothing is kept. */
TEST(Utf16Norm, AllocationFailure) {
  const Units text = long_run(5000);
  Units out(reference(GUNI_NFD, text).size());
  for (size_t fail_at = 0;; ++fail_at) {
    gunitest::FailingAllocator allocator(fail_at);
    size_t written = 0;
    GUNI_Result result = guni_normalize_utf16(GUNI_NFD, text.data(),
        text.size(), nullptr, allocator.get(), out.data(), out.size(),
        &written);
    EXPECT_EQ(allocator.live(), 0u);
    bool normalized = true;
    GUNI_Result query = GUNI_OK;
    gunitest::FailingAllocator second(fail_at);
    const Units composed = reference(GUNI_NFC, text);
    query = guni_is_normalized_utf16(GUNI_NFC, composed.data(),
        composed.size(), nullptr, second.get(), &normalized);
    EXPECT_EQ(second.live(), 0u);
    EXPECT_EQ(query, second.failed() ? GUNI_ERR_OOM : GUNI_OK);
    if (!allocator.failed()) {
      EXPECT_EQ(result, GUNI_OK);
      EXPECT_GT(fail_at, 0u) << "a run this long must allocate";
      break;
    }
    ASSERT_EQ(result, GUNI_ERR_OOM);
  }
}

TEST(Utf16Norm, ArgumentsAndLimits) {
  const uint16_t text[] = {0x00E9, 'a'};
  uint16_t out[8];
  uint32_t work[64];
  size_t written = 99;
  bool normalized = false;
  EXPECT_EQ(guni_normalize_utf16(GUNI_NORM_FORM_COUNT, text, 2, nullptr,
                nullptr, out, 8, &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_normalize_utf16(GUNI_NFD, nullptr, 2, nullptr, nullptr, out,
                8, &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_normalize_utf16(GUNI_NFD, text, 2, nullptr, nullptr, nullptr,
                8, &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_normalize_utf16(GUNI_NFD, text, 2, nullptr, nullptr, out, 8,
                nullptr),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_normalize_utf16(GUNI_NFD, text, 2, nullptr, nullptr, out, 2,
                &written),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(written, 3u);
  GUNI_Limits limits;
  guni_limits_default(&limits);
  limits.max_text_bytes = 2;
  EXPECT_EQ(guni_normalize_utf16(GUNI_NFD, text, 2, &limits, nullptr, out, 8,
                &written),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(written, 0u);
  EXPECT_EQ(guni_is_normalized_utf16(GUNI_NFD, text, 2, &limits, nullptr,
                &normalized),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(guni_is_normalized_utf16(GUNI_NFD, text, 2, nullptr, nullptr,
                nullptr),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_is_normalized_utf16(GUNI_NORM_FORM_COUNT, text, 2, nullptr,
                nullptr, &normalized),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_quick_check_utf16(GUNI_NORM_FORM_COUNT, text, 2), GUNI_QC_NO);
  EXPECT_EQ(guni_quick_check_utf16(GUNI_NFC, nullptr, 2), GUNI_QC_NO);

  GUNI_NormStream stream;
  EXPECT_EQ(guni_norm_stream_init(nullptr, GUNI_NFD, 2, nullptr),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_norm_stream_init(&stream, GUNI_NFD, 2, &limits),
      GUNI_ERR_LIMIT);
  ASSERT_EQ(guni_norm_stream_init(&stream, GUNI_NFD, 2, nullptr), GUNI_OK);
  EXPECT_EQ(guni_norm_stream_step(&stream, nullptr, work, 64, 1, out, 8,
                &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_norm_stream_step(&stream, text, nullptr, 64, 1, out, 8,
                &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_norm_stream_step(&stream, text, work, 64, 0, out, 8,
                &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_norm_stream_step(&stream, text, work, 64, 1, out, 1,
                &written),
      GUNI_ERR_INVALID);
  EXPECT_EQ(guni_norm_stream_step(&stream, text, work, 64, 1, nullptr, 8,
                &written),
      GUNI_ERR_INVALID);
  ASSERT_EQ(guni_norm_stream_init(&stream, GUNI_NFD, 0, nullptr), GUNI_OK);
  EXPECT_TRUE(stream.done);
  EXPECT_EQ(guni_norm_stream_step(&stream, nullptr, nullptr, 0, 1, out, 8,
                &written),
      GUNI_OK);
  EXPECT_EQ(written, 0u);
}

} // namespace

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
