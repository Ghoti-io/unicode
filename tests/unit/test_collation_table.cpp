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
 * Opening a collation table that is wrong.
 *
 * Two halves. Each rule of documentation/collation-table.md is broken by
 * itself and has to be refused; and then a good table is damaged at every
 * byte, and whatever still opens has to compare without reading outside it.
 */

#include <gtest/gtest.h>

#include <cstring>
#include <functional>
#include <random>
#include <string>

#include "../collation_helpers.h"

#if defined(__linux__)
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace collationtest;

namespace {

uint32_t get(const Bytes & bytes, size_t at, int size = 4) {
  uint32_t value = 0;
  for (int index = 0; index < size; ++index) {
    value |= static_cast<uint32_t>(bytes[at + static_cast<size_t>(index)])
        << (8 * index);
  }
  return value;
}

void set(Bytes & bytes, size_t at, uint64_t value, int size = 4) {
  for (int index = 0; index < size; ++index) {
    bytes[at + static_cast<size_t>(index)] =
        static_cast<uint8_t>(value >> (8 * index));
  }
}

size_t section(const Bytes & bytes, size_t which) {
  return get(bytes, 56 + 8 * which);
}
size_t count(const Bytes & bytes, size_t which) {
  return get(bytes, 60 + 8 * which);
}

GUNI_Result open_bytes(const Bytes & bytes,
    const GUNI_CollationTable * base = nullptr) {
  GUNI_CollationTable table;
  return guni_collation_table_open(&table, bytes.data(), bytes.size(), base);
}

/** The node whose parent chain spells a sequence, by its last codepoints. */
size_t node_with(const Bytes & bytes, uint32_t cp, uint8_t depth,
    uint8_t kind) {
  for (size_t index = 0; index < count(bytes, 4); ++index) {
    size_t at = section(bytes, 4) + 16 * index;
    if (get(bytes, at) == cp && bytes[at + 14] == depth
        && bytes[at + 15] == kind) {
      return at;
    }
  }
  ADD_FAILURE() << "no such node";
  return 0;
}

/** Where stage 3 has the value of a codepoint. */
size_t value_at(const Bytes & bytes, uint32_t cp) {
  size_t block = get(bytes, section(bytes, 0) + 2 * (cp >> 12), 2);
  block = get(
      bytes, section(bytes, 1) + 2 * (block * 64 + ((cp >> 6) & 63)), 2);
  return section(bytes, 2) + 4 * (block * 64 + (cp & 63));
}

} // namespace

TEST(CollationTable, RefusesWhatIsNotATable) {
  const Bytes good = Writer::write(small_root());
  ASSERT_EQ(open_bytes(good), GUNI_OK);
  GUNI_CollationTable table;
  EXPECT_EQ(guni_collation_table_open(nullptr, good.data(), good.size(),
                nullptr),
      GUNI_ERR_INVALID);
  EXPECT_EQ(
      guni_collation_table_open(&table, nullptr, 0, nullptr), GUNI_ERR_INVALID);
  EXPECT_EQ(guni_collation_table_open(&table, good.data(), 119, nullptr),
      GUNI_ERR_FORMAT);
  EXPECT_EQ(
      guni_collation_table_open(&table, good.data(), good.size() - 1, nullptr),
      GUNI_ERR_CORRUPT);
  Bytes longer = good;
  longer.push_back(0);
  EXPECT_EQ(open_bytes(longer), GUNI_ERR_CORRUPT);
  /* At any alignment. */
  Bytes shifted(good.size() + 1);
  std::memcpy(shifted.data() + 1, good.data(), good.size());
  EXPECT_EQ(guni_collation_table_open(
                &table, shifted.data() + 1, good.size(), nullptr),
      GUNI_OK);
}

TEST(CollationTable, RefusesEachBrokenRule) {
  const Bytes good = Writer::write(small_root());
  struct Break {
    const char * name;
    std::function<void(Bytes &)> change;
    GUNI_Result result = GUNI_ERR_CORRUPT;
  };
  const size_t ces = section(good, 3);
  const size_t nodes = section(good, 4);
  const size_t implicit = section(good, 5);
  const size_t groups = section(good, 6);
  const std::vector<Break> breaks = {
      {"magic", [](Bytes & b) { b[7] = 'X'; }, GUNI_ERR_FORMAT},
      {"version", [](Bytes & b) { set(b, 8, 2); }, GUNI_ERR_UNSUPPORTED},
      {"unicode", [](Bytes & b) { set(b, 16, get(b, 16) + 1); },
          GUNI_ERR_UNSUPPORTED},
      {"kind", [](Bytes & b) { set(b, 20, 2); }},
      {"a tailoring alone", [](Bytes & b) { set(b, 20, 1); }},
      {"no identity", [](Bytes & b) { set(b, 24, 0, 8); }},
      {"a root with a base", [](Bytes & b) { set(b, 32, 1, 8); }},
      {"strength 0", [](Bytes & b) { b[40] = 0; }},
      {"strength 6", [](Bytes & b) { b[40] = 6; }},
      {"alternate", [](Bytes & b) { b[41] = 2; }},
      {"max variable", [](Bytes & b) { b[42] = 4; }},
      {"case first", [](Bytes & b) { b[43] = 3; }},
      {"case level", [](Bytes & b) { b[44] = 2; }},
      {"backward", [](Bytes & b) { b[45] = 2; }},
      {"numeric", [](Bytes & b) { b[46] = 2; }},
      {"byte 47", [](Bytes & b) { b[47] = 1; }},
      {"numbers before the digits", [](Bytes & b) { set(b, 48, 0x4FFF); }},
      {"numbers past the digits", [](Bytes & b) { set(b, 48, 0x7F01); }},
      {"numbers after the digits", [](Bytes & b) { set(b, 48, 0x8000); }},
      {"byte 52", [](Bytes & b) { set(b, 52, 1); }},
      {"a section in the header", [](Bytes & b) { set(b, 56, 119); }},
      {"a section outside",
          [](Bytes & b) { set(b, 56 + 56, b.size() + 1); }},
      {"a section too long",
          [](Bytes & b) { set(b, 60 + 56, 1); }},
      {"a count that wraps",
          [](Bytes & b) { set(b, 60 + 24, 0x20000001); }},
      {"sections that overlap",
          [](Bytes & b) { set(b, 56 + 8, get(b, 56 + 8) - 2); }},
      {"a short stage 1", [](Bytes & b) { set(b, 60, 271); }},
      {"part of a stage 2 block",
          [](Bytes & b) { set(b, 60 + 8, get(b, 60 + 8) - 1); }},
      {"part of a stage 3 block",
          [](Bytes & b) { set(b, 60 + 16, get(b, 60 + 16) - 1); }},
      {"a stage 1 entry",
          [](Bytes & b) {
            set(b, section(b, 0), count(b, 1) / 64, 2);
          }},
      {"a stage 2 entry",
          [](Bytes & b) {
            set(b, section(b, 1), count(b, 2) / 64, 2);
          }},
      {"tag 7", [](Bytes & b) { set(b, value_at(b, 'b'), 7); }},
      {"none for a character",
          [](Bytes & b) { set(b, value_at(b, 'b'), 6); }},
      {"an inherited operand",
          [](Bytes & b) { set(b, value_at(b, 'b'), 16); }},
      {"a primary of 0", [](Bytes & b) { set(b, value_at(b, 'b'), 1); }},
      {"elements past the end",
          [](Bytes & b) {
            set(b, value_at(b, 'b'),
                (static_cast<uint32_t>(count(b, 3)) << 9) | 16 | 2);
          }},
      {"a node past the end",
          [](Bytes & b) {
            set(b, value_at(b, 'b'),
                (static_cast<uint32_t>(count(b, 4)) << 4) | 3);
          }},
      {"a node that is no root",
          [nodes](Bytes & b) {
            size_t at = node_with(b, 'h', 2, 0);
            set(b, value_at(b, 'b'),
                static_cast<uint32_t>((at - nodes) / 16) << 4 | 3);
          }},
      {"a prefix tree as a contraction",
          [](Bytes & b) {
            size_t at = value_at(b, 0x30FC);
            set(b, at, (get(b, at) & ~7u) | 3);
          }},
      {"a contraction as a prefix tree",
          [](Bytes & b) {
            size_t at = value_at(b, 'c');
            set(b, at, (get(b, at) & ~7u) | 4 | 8);
          }},
      {"a prefix that is not marked",
          [](Bytes & b) {
            size_t at = value_at(b, 0x30FC);
            set(b, at, get(b, at) & ~8u);
          }},
      {"a contraction's tail that is not marked",
          [](Bytes & b) {
            size_t at = value_at(b, 'h');
            set(b, at, get(b, at) & ~8u);
          }},
      {"the inside of a prefix that is not marked",
          [](Bytes & b) {
            size_t at = value_at(b, 0x3042);
            set(b, at, get(b, at) & ~8u);
          }},
      {"a primary of 1",
          [ces](Bytes & b) { set(b, ces, ce(1), 8); }},
      {"a secondary of 1",
          [ces](Bytes & b) { set(b, ces, ce(16, 1), 8); }},
      {"a tertiary of 1",
          [ces](Bytes & b) { set(b, ces, ce(16, COMMON2, 1), 8); }},
      {"a primary with no secondary",
          [ces](Bytes & b) { set(b, ces, ce(16, 0), 8); }},
      {"a secondary with no tertiary",
          [ces](Bytes & b) { set(b, ces, ce(0, 0x4100, 0), 8); }},
      {"a case with no tertiary",
          [ces](Bytes & b) { set(b, ces, ce(0, 0, 0, 1), 8); }},
      {"a quaternary with no tertiary",
          [ces](Bytes & b) { set(b, ces, ce(0, 0, 0, 0, 1), 8); }},
      {"case 3",
          [ces](Bytes & b) { set(b, ces, ce(16, COMMON2, COMMON3, 3), 8); }},
      {"a mark's secondary below a letter's",
          [ces](Bytes & b) { set(b, ces, ce(16, 0x4100), 8); }},
      {"a tertiary element's weight below another's",
          [ces](Bytes & b) { set(b, ces, ce(16, COMMON2, 0x800), 8); }},
      {"a node of depth 0", [nodes](Bytes & b) { b[nodes + 14] = 0; }},
      {"a node of kind 2", [nodes](Bytes & b) { b[nodes + 15] = 2; }},
      {"a node's own value",
          [](Bytes & b) { set(b, node_with(b, 'h', 2, 0) + 4, 5); }},
      {"a mark on a node's value",
          [](Bytes & b) {
            size_t at = node_with(b, 'h', 2, 0) + 4;
            set(b, at, get(b, at) | 8);
          }},
      {"a tree with no value at its root",
          [](Bytes & b) { set(b, node_with(b, 'c', 1, 0) + 4, 6); }},
      {"a prefix tree with no value at its root",
          [](Bytes & b) { set(b, node_with(b, 0x30FC, 1, 1) + 4, 6); }},
      {"children before their parent",
          [nodes](Bytes & b) {
            size_t at = node_with(b, 'c', 1, 0);
            set(b, at + 8, (at - nodes) / 16);
          }},
      {"children past the end",
          [](Bytes & b) {
            set(b, node_with(b, 'c', 1, 0) + 8, count(b, 4));
          }},
      {"too many children",
          [](Bytes & b) { set(b, node_with(b, 'c', 1, 0) + 12, 0xFFFF, 2); }},
      {"a child of the wrong depth",
          [](Bytes & b) { b[node_with(b, 'h', 2, 0) + 14] = 3; }},
      {"a child of the other kind",
          [](Bytes & b) { b[node_with(b, 'h', 2, 0) + 15] = 1; }},
      {"children out of order",
          [](Bytes & b) { set(b, node_with(b, 0x323, 2, 0), 0x308); }},
      {"a surrogate in a context",
          [](Bytes & b) { set(b, node_with(b, 'x', 3, 0), 0xD800); }},
      {"U+FFFE in a context",
          [](Bytes & b) { set(b, node_with(b, 'x', 3, 0), 0xFFFE); }},
      {"no codepoint in a context",
          [](Bytes & b) { set(b, node_with(b, 'x', 3, 0), 0x110000); }},
      {"a composite in a context",
          [](Bytes & b) { set(b, node_with(b, 'x', 3, 0), 0xE4); }},
      {"marks out of order",
          [](Bytes & b) { set(b, node_with(b, 0x308, 3, 0), 0x327); }},
      {"implicit weights that start late",
          [implicit](Bytes & b) { set(b, implicit, 1); }},
      {"that leave a gap",
          [implicit](Bytes & b) { set(b, implicit + 4, 0x4DFE); }},
      {"that stop early",
          [implicit](Bytes & b) { set(b, implicit + 36, 0x10FFFE); }},
      {"that go on",
          [implicit](Bytes & b) { set(b, implicit + 36, 0x110000); }},
      {"that overflow",
          [implicit](Bytes & b) { set(b, implicit + 44, 0x4000); }},
      {"of 0", [implicit](Bytes & b) { set(b, implicit + 8, 15); }},
      {"all the same", [implicit](Bytes & b) { set(b, implicit + 12, 0); }},
      {"a group's code", [groups](Bytes & b) { set(b, groups, 2); }},
      {"a script that is a core group",
          [groups](Bytes & b) { set(b, groups + 60, 5); }},
      {"others before the end",
          [groups](Bytes & b) { set(b, groups + 60, 6); }},
      {"a code twice",
          [groups](Bytes & b) { set(b, groups + 72, get(b, groups + 60)); }},
      {"an empty group",
          [groups](Bytes & b) { set(b, groups + 8, 0x1000); }},
      {"a gap between groups",
          [groups](Bytes & b) { set(b, groups + 4 + 12, 0x2001); }},
      {"a group at 0", [groups](Bytes & b) { set(b, groups + 4, 15); }},
      {"too few groups",
          [](Bytes & b) { set(b, 60 + 48, 4); }},
  };
  for (const Break & entry : breaks) {
    Bytes bytes = good;
    entry.change(bytes);
    ASSERT_NE(bytes, good) << entry.name;
    EXPECT_EQ(open_bytes(bytes), entry.result) << entry.name;
  }
}

TEST(CollationTable, RefusesWhatAWriterCouldGetWrong) {
  auto refused = [](const char * name,
                     const std::function<void(Mappings &)> & change) {
    Mappings mappings = small_root();
    change(mappings);
    EXPECT_EQ(open_bytes(Writer::write(mappings)), GUNI_ERR_CORRUPT) << name;
  };
  refused("a contraction of 33", [](Mappings & m) {
    m.add(Codepoints(33, 'q'), {ce(0x9999)});
  });
  refused("a prefix of 9", [](Mappings & m) {
    m.add_after(Codepoints(9, 'q'), {'r'}, {ce(0x9999)});
  });
  refused("a prefix that begins with a mark", [](Mappings & m) {
    m.add_after({0x301}, {'r'}, {ce(0x9999)});
  });
  refused("two marks in a prefix", [](Mappings & m) {
    m.add_after({'q', 0x323, 0x301}, {'r'}, {ce(0x9999)});
  });
  refused("a reordering of nothing",
      [](Mappings & m) { m.reorder = {0x12345678}; });
  refused("a reordering that repeats", [](Mappings & m) {
    m.reorder = {GUNI_COLLATION_GROUP_DIGIT, GUNI_COLLATION_GROUP_DIGIT};
  });
  refused("too many groups", [](Mappings & m) {
    m.groups.pop_back();
    for (uint32_t index = 0; index < 247; ++index) {
      m.groups.push_back({0x41000000 + index, 0xC0000000 + index * 16,
          0xC0000010 + index * 16});
    }
  });
  /* And as long as each may be. */
  Mappings most = small_root();
  most.add(Codepoints(32, 'q'), {ce(0x9999)});
  most.add_after(Codepoints(8, 'q'), {'r'}, {ce(0x9999)});
  most.add_after({'q', 0x323}, {'v'}, {ce(0x9999)});
  EXPECT_EQ(open_bytes(Writer::write(most)), GUNI_OK);
}

TEST(CollationTable, ATailoringIsForOneBase) {
  Opened root(small_root());
  const Bytes good = Writer::write(small_tailoring());
  EXPECT_EQ(open_bytes(good, &root.table), GUNI_OK);
  EXPECT_EQ(open_bytes(good), GUNI_ERR_CORRUPT);
  EXPECT_EQ(open_bytes(root.bytes, &root.table), GUNI_ERR_CORRUPT);
  Mappings other = small_root();
  other.id = 3;
  Opened wrong(other);
  EXPECT_EQ(open_bytes(good, &wrong.table), GUNI_ERR_CORRUPT);
  /* Not on top of another tailoring, whatever identity it has. */
  Mappings middle = small_tailoring();
  middle.id = 1;
  Opened tailored(middle, &root);
  EXPECT_EQ(open_bytes(good, &tailored.table), GUNI_ERR_CORRUPT);
  /* And only what is the tailoring's to say. */
  Mappings numeric = small_tailoring();
  numeric.numeric_primary = 0x5000;
  EXPECT_EQ(open_bytes(Writer::write(numeric), &root.table), GUNI_ERR_CORRUPT);
  Mappings groups = small_tailoring();
  groups.groups = small_root().groups;
  EXPECT_EQ(open_bytes(Writer::write(groups), &root.table), GUNI_ERR_CORRUPT);
  Mappings implicit = small_tailoring();
  implicit.implicit = small_root().implicit;
  EXPECT_EQ(
      open_bytes(Writer::write(implicit), &root.table), GUNI_ERR_CORRUPT);
  /* The weights are held against the base's. */
  Mappings low = small_tailoring();
  low.add({0x301}, {ce(0, 0x0810)});
  low.add({'q'}, {ce(0x9999, 0x0820)});
  EXPECT_EQ(open_bytes(Writer::write(low), &root.table), GUNI_ERR_CORRUPT);
  Mappings high = small_tailoring();
  high.add({'q'}, {ce(0x9999, 0x4200)});
  EXPECT_EQ(open_bytes(Writer::write(high), &root.table), GUNI_ERR_CORRUPT);
}

#if defined(__linux__)

namespace {

/** Bytes with an unreadable page straight after them, or straight before. */
class Fenced {
public:
  explicit Fenced(size_t size, bool at_end) {
    page_ = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    pages_ = (size + page_ - 1) / page_ + 2;
    base_ = static_cast<uint8_t *>(mmap(nullptr, pages_ * page_,
        PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    mprotect(base_, page_, PROT_NONE);
    mprotect(base_ + (pages_ - 1) * page_, page_, PROT_NONE);
    data_ = at_end ? base_ + (pages_ - 1) * page_ - size : base_ + page_;
  }
  ~Fenced() { munmap(base_, pages_ * page_); }
  Fenced(const Fenced &) = delete;
  Fenced & operator=(const Fenced &) = delete;
  uint8_t * data() { return data_; }

private:
  size_t page_, pages_;
  uint8_t * base_;
  uint8_t * data_;
};

/** Compare with a table that opened, whatever is in it. */
void exercise(const GUNI_CollationTable & table) {
  static const std::vector<std::vector<uint16_t>> texts = {
      {'c', 'h', 'l', 'l', 'x', 0x308, 0x323},
      {'k', 0x3042, 0x30FC, 0x301, '1', '0', 0xFFFE, 0x1EC9},
      {0x4E10, 0x327, 0x301, 0xD800, ' ', 0x30A2, 0x30FC},
      {'o', 0x327, 0x323, 0x308, 0x334, 't', 0x327, 's', '0', '7'}};
  for (unsigned number : {4u, 4u + 5u + 120u, 4u + 40u + 240u}) {
    GUNI_CollationOptions options = settings(number);
    options.strength = GUNI_COLLATION_IDENTICAL;
    GUNI_Collator collator;
    ASSERT_EQ(guni_collator_init(&collator, &table, &options), GUNI_OK);
    for (const auto & a : texts) {
      for (const auto & b : texts) {
        int one = 0;
        int two = 0;
        ASSERT_EQ(guni_collate_utf16(&collator, a.data(), a.size(), b.data(),
                      b.size(), nullptr, nullptr, &one),
            GUNI_OK);
        ASSERT_EQ(guni_collate_utf16(&collator, b.data(), b.size(), a.data(),
                      a.size(), nullptr, nullptr, &two),
            GUNI_OK);
        ASSERT_EQ(one > 0, two < 0);
        ASSERT_EQ(one == 0, two == 0);
      }
    }
  }
}

void damage(const Bytes & good, const GUNI_CollationTable * base) {
  std::mt19937 random(9);
  unsigned opened = 0;
  unsigned refused = 0;
  for (bool at_end : {false, true}) {
    Fenced fenced(good.size(), at_end);
    uint8_t * bytes = fenced.data();
    std::memcpy(bytes, good.data(), good.size());
    for (size_t at = 0; at < good.size(); ++at) {
      /* The stages are mostly the same few blocks over again. */
      bool dull = at >= section(good, 0) && at < section(good, 3);
      if (dull && random() % 8 != 0) {
        continue;
      }
      for (uint8_t change : {1, 0x80, 0xFF, 0}) {
        uint8_t kept = bytes[at];
        bytes[at] = change != 0 ? static_cast<uint8_t>(kept ^ change)
                                : static_cast<uint8_t>(random());
        GUNI_CollationTable table;
        if (guni_collation_table_open(&table, bytes, good.size(), base)
            == GUNI_OK) {
          ++opened;
          exercise(table);
        }
        else {
          ++refused;
        }
        bytes[at] = kept;
      }
    }
    /* And several at once. */
    for (unsigned round = 0; round < 4000; ++round) {
      for (unsigned edit = 0; edit < 3; ++edit) {
        size_t from = section(good, 3);
        size_t at = from + random() % (good.size() - from);
        bytes[at] = random() % 2 != 0 ? static_cast<uint8_t>(random() % 8)
                                      : static_cast<uint8_t>(random());
      }
      GUNI_CollationTable table;
      if (guni_collation_table_open(&table, bytes, good.size(), base)
          == GUNI_OK) {
        ++opened;
        exercise(table);
      }
      std::memcpy(bytes, good.data(), good.size());
    }
  }
  EXPECT_GT(opened, 1000u);
  EXPECT_GT(refused, 1000u);
}

} // namespace

TEST(CollationTable, ADamagedRootIsRefusedOrHarmless) {
  damage(Writer::write(small_root()), nullptr);
}

TEST(CollationTable, ADamagedTailoringIsRefusedOrHarmless) {
  Opened root(small_root());
  damage(Writer::write(small_tailoring()), &root.table);
}

#endif

int main(int argc, char ** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
