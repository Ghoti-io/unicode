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
 * What one step of a stream touches, measured from outside it.
 *
 * The other tests read the work a step says it did, which is the library's own
 * count. This one takes the text and the working buffer away between steps -
 * the pages are unreadable until a step reads them - and counts the pages each
 * step opened. A step that walked the text to the end of a run, or sorted a
 * whole run, would open hundreds of them whatever it reported.
 *
 * Linux only, for mprotect and the fault it raises.
 */

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/unicode/unicode.h>

#if defined(__linux__)
#include <csignal>
#include <sys/mman.h>
#include <unistd.h>

namespace {

struct Region {
  unsigned char * base;
  size_t pages;
  size_t opened;
};

Region regions[2];
size_t page_size;

void on_fault(int signal_number, siginfo_t * info, void *) {
  unsigned char * at = static_cast<unsigned char *>(info->si_addr);
  for (Region & region : regions) {
    if (region.base != nullptr && at >= region.base
        && at < region.base + region.pages * page_size) {
      size_t page = (size_t)(at - region.base) / page_size;
      ++region.opened;
      mprotect(region.base + page * page_size, page_size,
          PROT_READ | PROT_WRITE);
      return;
    }
  }
  /* A real fault: let it happen again with nothing to catch it. */
  signal(signal_number, SIG_DFL);
}

/** Make every region unreadable and start counting again. */
void close_all() {
  for (Region & region : regions) {
    if (region.base != nullptr) {
      mprotect(region.base, region.pages * page_size, PROT_NONE);
      region.opened = 0;
    }
  }
}

class Probe : public ::testing::Test {
protected:
  void SetUp() override {
    page_size = (size_t)sysconf(_SC_PAGESIZE);
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_sigaction = on_fault;
    action.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &action, &previous_);
  }

  void TearDown() override {
    sigaction(SIGSEGV, &previous_, nullptr);
    for (Region & region : regions) {
      if (region.base != nullptr) {
        munmap(region.base, region.pages * page_size);
        region = Region{nullptr, 0, 0};
      }
    }
  }

  void * map(int which, size_t bytes) {
    size_t pages = (bytes + page_size - 1) / page_size;
    void * base = mmap(nullptr, pages * page_size, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    EXPECT_NE(base, MAP_FAILED);
    regions[which] = Region{static_cast<unsigned char *>(base), pages, 0};
    return base;
  }

  struct sigaction previous_;
};

const size_t kBudget = 4096;
const size_t kUnits = size_t(1) << 21;

/** The pages @p bytes can lie across, at one end or the other. */
size_t pages_for(size_t bytes) {
  return bytes / page_size + 2;
}

struct Worst {
  size_t text = 0;
  size_t work = 0;
  size_t steps = 0;
};

Worst normalize_and_watch(const uint16_t * text, size_t len, uint32_t * work,
    size_t work_cap) {
  Worst worst;
  GUNI_Limits limits;
  guni_limits_default(&limits);
  GUNI_NormStream stream;
  EXPECT_EQ(guni_norm_stream_init(&stream, GUNI_NFC, len, &limits), GUNI_OK);
  uint16_t out[1024];
  while (!stream.done) {
    close_all();
    size_t written = 0;
    GUNI_Result result = guni_norm_stream_step(&stream, text, work, work_cap,
        kBudget, out, 1024, &written);
    EXPECT_EQ(result, GUNI_OK);
    if (result != GUNI_OK) {
      break;
    }
    worst.text = std::max(worst.text, regions[0].opened);
    worst.work = std::max(worst.work, regions[1].opened);
    ++worst.steps;
  }
  return worst;
}

TEST_F(Probe, ANormalisationStepTouchesABoundedPartOfTheText) {
  /* Ordinary text, and then one run of marks as long as half of it. */
  for (bool one_run : {false, true}) {
    uint16_t * text =
        static_cast<uint16_t *>(map(0, kUnits * sizeof(uint16_t)));
    for (size_t index = 0; index < kUnits; ++index) {
      text[index] = (index % 3 == 0) ? 'e' : 0x0301;
      if (one_run && index >= kUnits / 2) {
        text[index] = index % 2 ? 0x0301 : 0x0316;
      }
    }
    const size_t work_cap = 2 * kUnits;
    uint32_t * work =
        static_cast<uint32_t *>(map(1, work_cap * sizeof(uint32_t)));
    Worst worst = normalize_and_watch(text, kUnits, work, work_cap);
    const size_t reach = kBudget + GUNI_STREAM_MAX_OVERRUN;
    EXPECT_GT(worst.steps, kUnits / reach);
    EXPECT_LE(worst.text, pages_for(reach * sizeof(uint16_t)));
    /* The counting sort writes to one place per class, here three. */
    EXPECT_LE(worst.work, 2 * pages_for(reach * sizeof(uint32_t)) + 3);
    TearDown();
    SetUp();
  }
}

TEST_F(Probe, ACaseStepTouchesABoundedPartOfTheText) {
  /* A sigma followed by megabytes of case-ignorable characters, which its
   * condition has to read to the end of. */
  uint16_t * text = static_cast<uint16_t *>(map(0, kUnits * sizeof(uint16_t)));
  text[0] = 'A';
  text[1] = 0x03A3;
  for (size_t index = 2; index < kUnits; ++index) {
    text[index] = '.';
  }
  GUNI_Limits limits;
  guni_limits_default(&limits);
  GUNI_CaseStream stream;
  ASSERT_EQ(guni_case_stream_init(&stream, GUNI_CASE_OP_LOWER, GUNI_LANG_NONE,
                kUnits, &limits),
      GUNI_OK);
  uint16_t out[1024];
  size_t worst = 0;
  size_t steps = 0;
  while (!stream.done) {
    close_all();
    size_t written = 0;
    ASSERT_EQ(guni_case_stream_step(&stream, text, kBudget, out, 1024,
                  &written),
        GUNI_OK);
    worst = std::max(worst, regions[0].opened);
    ++steps;
  }
  EXPECT_GT(steps, kUnits / kBudget);
  /* Where the mapping is, and where the look ahead is. */
  EXPECT_LE(worst,
      2 * pages_for((kBudget + GUNI_STREAM_MAX_OVERRUN) * sizeof(uint16_t)));
}

/* The instrument, seen to measure: a whole-text call opens all of it. */
TEST_F(Probe, AWholeTextCallOpensEveryPage) {
  uint16_t * text = static_cast<uint16_t *>(map(0, kUnits * sizeof(uint16_t)));
  for (size_t index = 0; index < kUnits; ++index) {
    text[index] = 'a';
  }
  close_all();
  size_t needed = 0;
  EXPECT_EQ(guni_to_upper_utf16(text, kUnits, GUNI_LANG_NONE, nullptr, nullptr,
                0, &needed),
      GUNI_ERR_LIMIT);
  EXPECT_EQ(regions[0].opened, regions[0].pages);
}

} // namespace
#else
TEST(Probe, LinuxOnly) {
  GTEST_SKIP() << "the page probe needs mprotect";
}
#endif

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
