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
 * What the collation tests share: a set of mappings, a writer that puts it in
 * the format of documentation/collation-table.md, and a second implementation
 * of the comparison to hold the library's against.
 *
 * The second one is UTS #10 section 3 read literally. It normalises the whole
 * string, rewrites it as contractions are found, builds every level as a list,
 * and compares lists. It is quadratic and allocates freely, and shares nothing
 * with the library but the mappings.
 */

#ifndef GHOTI_IO_GUNI_TEST_COLLATION_HELPERS_H
#define GHOTI_IO_GUNI_TEST_COLLATION_HELPERS_H

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

#include <ghoti.io/unicode/unicode.h>

namespace collationtest {

using Codepoints = std::vector<uint32_t>;
using Elements = std::vector<uint64_t>;
using Bytes = std::vector<uint8_t>;

constexpr uint32_t COMMON2 = 0x0800;
constexpr uint32_t COMMON3 = 0x0100;

inline uint64_t ce(uint32_t primary, uint32_t secondary = COMMON2,
    uint32_t tertiary = COMMON3, uint32_t cased = 0,
    uint32_t quaternary = 0) {
  return (static_cast<uint64_t>(primary) << 32) | (secondary << 16)
      | (cased << 14) | (tertiary << 2) | quaternary;
}

struct Implicit {
  uint32_t first, last, primary, step;
};

struct Group {
  uint32_t code, start, limit;
};

/** Everything a table says. */
struct Mappings {
  /** By prefix and then by sequence. No prefix is an empty one. */
  std::map<std::pair<Codepoints, Codepoints>, Elements> entries;
  std::vector<Implicit> implicit;
  std::vector<Group> groups;
  std::vector<uint32_t> reorder;
  uint32_t numeric_primary = 0;
  uint64_t id = 1;
  uint64_t base_id = 0;
  bool separator = true;
  std::array<uint8_t, 8> settings = {3, 0, 1, 0, 0, 0, 0, 0};

  void add(const Codepoints & text, const Elements & elements) {
    entries[{{}, text}] = elements;
  }
  void add_after(const Codepoints & prefix, const Codepoints & text,
      const Elements & elements) {
    entries[{prefix, text}] = elements;
  }
};

class Writer {
 public:
  static Bytes write(const Mappings & from) {
    Writer writer;
    return writer.run(from);
  }

 private:
  struct Tree {
    bool present = false;
    uint32_t value = 6;
    std::map<uint32_t, Tree> children;
  };
  struct Node {
    uint32_t cp, value, first;
    uint16_t count;
    uint8_t depth, kind;
  };

  std::vector<uint64_t> elements_;
  std::vector<Node> nodes_;

  static void put(Bytes & out, uint64_t value, int size) {
    for (int index = 0; index < size; ++index) {
      out.push_back(static_cast<uint8_t>(value >> (8 * index)));
    }
  }

  uint32_t value_of(const Elements & list) {
    if (list.size() == 1 && (list[0] & 0xFFFFFFFFu) == (ce(0) & 0xFFFFFFFFu)
        && (list[0] >> 32) % 16 == 0 && (list[0] >> 32) != 0) {
      return static_cast<uint32_t>(list[0] >> 32) | 1;
    }
    uint32_t at = static_cast<uint32_t>(elements_.size());
    elements_.insert(elements_.end(), list.begin(), list.end());
    return (at << 9) | (static_cast<uint32_t>(list.size()) << 4) | 2;
  }

  uint32_t place(const Tree & tree, uint32_t cp, uint8_t kind) {
    uint32_t root = static_cast<uint32_t>(nodes_.size());
    nodes_.push_back({cp, tree.value, 0, 0, 1, kind});
    std::vector<std::pair<const Tree *, uint32_t>> queue = {{&tree, root}};
    for (size_t index = 0; index < queue.size(); ++index) {
      auto [from, at] = queue[index];
      nodes_[at].first = static_cast<uint32_t>(nodes_.size());
      nodes_[at].count = static_cast<uint16_t>(from->children.size());
      uint8_t depth = static_cast<uint8_t>(nodes_[at].depth + 1);
      for (const auto & [child, below] : from->children) {
        queue.push_back({&below, static_cast<uint32_t>(nodes_.size())});
        nodes_.push_back({child, below.value, 0, 0, depth, kind});
      }
    }
    return root;
  }

  Bytes run(const Mappings & from) {
    std::map<uint32_t, std::map<Codepoints, Tree>> by_first;
    std::set<uint32_t> unsafe;
    for (const auto & [key, list] : from.entries) {
      const auto & [prefix, text] = key;
      Tree * tree = &by_first[text[0]][prefix];
      tree->present = true;
      for (size_t index = 1; index < text.size(); ++index) {
        unsafe.insert(text[index]);
        tree = &tree->children[text[index]];
      }
      tree->value = value_of(list);
      if (!prefix.empty()) {
        unsafe.insert(text[0]);
        unsafe.insert(prefix.begin() + 1, prefix.end());
      }
    }
    std::map<uint32_t, uint32_t> values;
    for (auto & [cp, prefixes] : by_first) {
      Tree & plain = prefixes[{}];
      if (plain.value == 6) {
        plain.value = 0; /* Its implicit weight. */
      }
      auto value_for = [&](const Tree & tree) {
        return tree.children.empty() ? tree.value
                                     : (place(tree, cp, 0) << 4) | 3;
      };
      if (prefixes.size() == 1) {
        values[cp] = value_for(plain);
        continue;
      }
      Tree backwards;
      for (const auto & [prefix, tree] : prefixes) {
        Tree * at = &backwards;
        for (size_t index = prefix.size(); index > 0; --index) {
          at = &at->children[prefix[index - 1]];
        }
        at->value = value_for(tree);
      }
      values[cp] = (place(backwards, cp, 1) << 4) | 4;
    }
    if (from.separator && from.base_id == 0) {
      values[0xFFFE] = 5;
    }
    for (uint32_t cp : unsafe) {
      values[cp] |= 8;
    }

    std::map<std::vector<uint32_t>, uint32_t> blocks3;
    std::map<std::vector<uint32_t>, uint32_t> blocks2;
    std::vector<uint32_t> stage1, stage2, stage3;
    std::set<uint32_t> used;
    for (const auto & [cp, value] : values) {
      used.insert(cp >> 6);
    }
    for (uint32_t top = 0; top < 272; ++top) {
      std::vector<uint32_t> middle;
      for (uint32_t index = 0; index < 64; ++index) {
        std::vector<uint32_t> block(64, 0);
        uint32_t high = top * 64 + index;
        if (used.count(high) != 0) {
          for (uint32_t low = 0; low < 64; ++low) {
            auto found = values.find(high * 64 + low);
            block[low] = found == values.end() ? 0 : found->second;
          }
        }
        auto [found, added] = blocks3.insert(
            {block, static_cast<uint32_t>(blocks3.size())});
        if (added) {
          stage3.insert(stage3.end(), block.begin(), block.end());
        }
        middle.push_back(found->second);
      }
      auto [found, added] =
          blocks2.insert({middle, static_cast<uint32_t>(blocks2.size())});
      if (added) {
        stage2.insert(stage2.end(), middle.begin(), middle.end());
      }
      stage1.push_back(found->second);
    }

    std::array<Bytes, 8> sections;
    std::array<size_t, 8> counts = {stage1.size(), stage2.size(),
        stage3.size(), elements_.size(), nodes_.size(), from.implicit.size(),
        from.groups.size(), from.reorder.size()};
    for (uint32_t value : stage1) {
      put(sections[0], value, 2);
    }
    for (uint32_t value : stage2) {
      put(sections[1], value, 2);
    }
    for (uint32_t value : stage3) {
      put(sections[2], value, 4);
    }
    for (uint64_t value : elements_) {
      put(sections[3], value, 8);
    }
    for (const Node & node : nodes_) {
      put(sections[4], node.cp, 4);
      put(sections[4], node.value, 4);
      put(sections[4], node.first, 4);
      put(sections[4], node.count, 2);
      put(sections[4], node.depth, 1);
      put(sections[4], node.kind, 1);
    }
    for (const Implicit & entry : from.implicit) {
      put(sections[5], entry.first, 4);
      put(sections[5], entry.last, 4);
      put(sections[5], entry.primary, 4);
      put(sections[5], entry.step, 4);
    }
    for (const Group & group : from.groups) {
      put(sections[6], group.code, 4);
      put(sections[6], group.start, 4);
      put(sections[6], group.limit, 4);
    }
    for (uint32_t code : from.reorder) {
      put(sections[7], code, 4);
    }
    size_t size = 120;
    for (const Bytes & section : sections) {
      size += section.size();
    }
    Bytes out;
    for (char letter : {'G', 'U', 'N', 'I', 'C', 'O', 'L', 'L'}) {
      out.push_back(static_cast<uint8_t>(letter));
    }
    put(out, 1, 4);
    put(out, size, 4);
    put(out, guni_ucd_version_number(), 4);
    put(out, from.base_id != 0 ? 1 : 0, 4);
    put(out, from.id, 8);
    put(out, from.base_id, 8);
    out.insert(out.end(), from.settings.begin(), from.settings.end());
    put(out, from.numeric_primary, 4);
    put(out, 0, 4);
    size_t offset = 120;
    for (size_t index = 0; index < 8; ++index) {
      put(out, offset, 4);
      put(out, counts[index], 4);
      offset += sections[index].size();
    }
    for (const Bytes & section : sections) {
      out.insert(out.end(), section.begin(), section.end());
    }
    return out;
  }
};

/** UTS #10 section 3, read literally. */
class Reference {
 public:
  Reference(const Mappings & root, const Mappings * tailoring,
      const GUNI_CollationOptions & options)
      : root_(root), tailoring_(tailoring), options_(options) {
    for (const Mappings * from : {&root, tailoring}) {
      if (from != nullptr) {
        for (const auto & entry : from->entries) {
          longest_ = std::max(longest_, entry.first.second.size());
          contexts_[from].insert(entry.first.second[0]);
        }
      }
    }
    order_groups();
  }

  int compare(const Codepoints & a, const Codepoints & b) const {
    auto left = keys(a);
    auto right = keys(b);
    for (size_t level = 0; level < left.size(); ++level) {
      if (left[level] != right[level]) {
        return left[level] < right[level] ? -1 : 1;
      }
    }
    return 0;
  }

 private:
  const Mappings & root_;
  const Mappings * tailoring_;
  GUNI_CollationOptions options_;
  size_t longest_ = 1;
  std::map<const Mappings *, std::set<uint32_t>> contexts_;
  std::vector<std::pair<Group, uint32_t>> moved_;

  void order_groups() {
    std::vector<uint32_t> codes(
        options_.reorder, options_.reorder + options_.reorder_count);
    if (codes.empty()) {
      codes = tailoring_ != nullptr ? tailoring_->reorder : root_.reorder;
    }
    if (codes.empty()) {
      return;
    }
    const uint32_t others = 6;
    for (uint32_t & code : codes) {
      code = code == 0x5A7A7A7Au ? others : code;
    }
    std::vector<uint32_t> list;
    for (uint32_t core = 1; core <= 5; ++core) {
      if (std::find(codes.begin(), codes.end(), core) == codes.end()) {
        list.push_back(core);
      }
    }
    list.insert(list.end(), codes.begin(), codes.end());
    if (std::find(list.begin(), list.end(), others) == list.end()) {
      list.push_back(others);
    }
    std::set<uint32_t> placed;
    uint32_t next = root_.groups[0].start;
    auto place = [&](const Group & group) {
      if (placed.insert(group.start).second) {
        moved_.push_back({group, next});
        next += group.limit - group.start;
      }
    };
    std::set<uint32_t> named;
    for (uint32_t code : list) {
      for (const Group & group : root_.groups) {
        if (group.code == code && code != others) {
          named.insert(group.start);
        }
      }
    }
    for (uint32_t code : list) {
      for (const Group & group : root_.groups) {
        if (code == others ? named.count(group.start) == 0
                           : group.code == code) {
          place(group);
        }
      }
    }
  }

  uint32_t reordered(uint32_t primary) const {
    for (const auto & [group, to] : moved_) {
      if (primary >= group.start && primary < group.limit) {
        return to + (primary - group.start);
      }
    }
    return primary;
  }

  uint32_t variable_limit() const {
    return root_.groups[options_.max_variable].limit;
  }

  Elements implicit(uint32_t cp) const {
    for (const Implicit & entry : root_.implicit) {
      if (cp >= entry.first && cp <= entry.last) {
        return {ce(entry.primary + (cp - entry.first) * entry.step)};
      }
    }
    std::abort();
  }

  static Codepoints decompose(const Codepoints & text) {
    Codepoints out(text.size() * 4 + 1);
    size_t length = 0;
    if (guni_normalize(GUNI_NFD, text.data(), text.size(), nullptr,
            out.data(), out.size(), &length)
        != GUNI_OK) {
      std::abort();
    }
    out.resize(length);
    return out;
  }

  /** S2.1, given a prefix. False when nothing matches. */
  bool match(const Mappings & from, const Codepoints & prefix,
      const Codepoints & text, std::vector<bool> & gone, size_t at,
      Elements & out) const {
    std::vector<size_t> left;
    for (size_t index = at; index < text.size(); ++index) {
      if (!gone[index]) {
        left.push_back(index);
      }
    }
    Codepoints matched;
    size_t used = 0;
    Codepoints candidate;
    const Elements * found = nullptr;
    for (size_t count = 1; count <= left.size() && count <= longest_;
        ++count) {
      candidate.push_back(text[left[count - 1]]);
      auto entry = from.entries.find({prefix, candidate});
      if (entry != from.entries.end()) {
        matched = candidate;
        used = count;
        found = &entry->second;
      }
    }
    Elements alone;
    if (found == nullptr) {
      if (!prefix.empty()) {
        return false;
      }
      alone = implicit(text[at]);
      matched = {text[at]};
      used = 1;
      found = &alone;
    }
    for (size_t index = 0; index < used; ++index) {
      gone[left[index]] = true;
    }
    int blocker = -1;
    for (size_t index = used; index < left.size(); ++index) {
      int combining = guni_combining_class(text[left[index]]);
      if (combining == 0) {
        break;
      }
      if (combining == blocker) {
        continue;
      }
      candidate = matched;
      candidate.push_back(text[left[index]]);
      auto entry = from.entries.find({prefix, candidate});
      if (entry != from.entries.end()) {
        matched = candidate;
        gone[left[index]] = true;
        found = &entry->second;
      }
      else {
        blocker = combining;
      }
    }
    out = *found;
    return true;
  }

  std::vector<uint32_t> level(const Elements & elements, int which) const {
    std::vector<uint32_t> out;
    bool after = false;
    for (uint64_t element : elements) {
      uint32_t primary = static_cast<uint32_t>(element >> 32);
      uint32_t secondary = (element >> 16) & 0xFFFF;
      uint32_t cased = (element >> 14) & 3;
      uint32_t tertiary = (element >> 2) & 0xFFF;
      bool upper_first =
          options_.case_first == GUNI_COLLATION_CASE_FIRST_UPPER;
      uint32_t c = upper_first ? (cased == 2 ? 1 : cased == 1 ? 2 : 3)
                               : (cased == 2 ? 3 : cased == 1 ? 2 : 1);
      if (primary == 1) {
        after = false;
        out.push_back(1);
        continue;
      }
      bool variable = false;
      if (options_.alternate == GUNI_COLLATION_SHIFTED) {
        if (primary != 0) {
          variable = primary < variable_limit();
          after = variable;
        }
        else if (after) {
          continue;
        }
      }
      uint32_t weight = 0;
      if (variable) {
        weight = which == 5 ? reordered(primary) : 0;
      }
      else if (which == 1) {
        weight = primary == 0 ? 0 : reordered(primary);
      }
      else if (which == 2) {
        weight = secondary;
      }
      else if (which == 3) {
        bool skip = secondary == 0
            || (primary == 0
                && options_.strength == GUNI_COLLATION_PRIMARY);
        weight = skip ? 0 : c + 1;
      }
      else if (which == 4) {
        weight = tertiary;
        if (tertiary != 0 && !options_.case_level
            && options_.case_first != GUNI_COLLATION_CASE_FIRST_OFF) {
          weight += 0x10000 * (secondary == 0 ? 3 : c);
        }
      }
      else {
        weight = tertiary == 0 ? 0 : 0xFFFFFFF0u + (element & 3);
      }
      if (weight != 0) {
        out.push_back(weight);
      }
    }
    return out;
  }

  static int digit(uint32_t cp) {
    int64_t numerator = 0;
    uint32_t denominator = 0;
    return guni_numeric_type(cp) == GUNI_NT_DECIMAL
            && guni_numeric_value(cp, &numerator, &denominator)
        ? static_cast<int>(numerator)
        : -1;
  }

  std::vector<std::vector<uint32_t>> keys(const Codepoints & raw) const {
    Codepoints text = decompose(raw);
    std::vector<bool> gone(text.size(), false);
    Elements elements;
    std::vector<uint32_t> primaries;
    auto append = [&](const Elements & list) {
      elements.insert(elements.end(), list.begin(), list.end());
    };
    /* A number's digits are put in as elements under the common weights with
     * the primary replaced afterwards, so the primary level is built apart. */
    std::map<size_t, uint32_t> raw_primary;
    for (size_t at = 0; at < text.size(); ++at) {
      if (gone[at]) {
        continue;
      }
      if (options_.numeric && digit(text[at]) >= 0) {
        Codepoints digits;
        for (; at < text.size() && digit(text[at]) >= 0; ++at) {
          digits.push_back(static_cast<uint32_t>(digit(text[at])));
        }
        --at;
        while (digits.size() > 1 && digits[0] == 0) {
          digits.erase(digits.begin());
        }
        append({ce(root_.numeric_primary
            + static_cast<uint32_t>(std::min<size_t>(255, digits.size())))});
        raw_primary[elements.size()] =
            static_cast<uint32_t>(digits.size()) + 2;
        append({ce(root_.numeric_primary)});
        for (uint32_t value : digits) {
          raw_primary[elements.size()] = value + 2;
          append({ce(root_.numeric_primary)});
        }
        continue;
      }
      const Mappings * from = &root_;
      if (tailoring_ != nullptr
          && contexts_.at(tailoring_).count(text[at]) != 0) {
        from = tailoring_;
      }
      Elements found;
      if (from == &root_ && text[at] == 0xFFFE && root_.separator) {
        append({ce(1, 1, 1)});
        continue;
      }
      for (size_t length = std::min<size_t>(at, 8);; --length) {
        Codepoints prefix(text.begin() + static_cast<long>(at - length),
            text.begin() + static_cast<long>(at));
        if (match(*from, prefix, text, gone, at, found)) {
          break;
        }
      }
      append(found);
    }

    std::vector<std::vector<uint32_t>> out;
    std::vector<uint32_t> first;
    {
      /* The primary level, one element at a time for the numbers' sake. */
      bool shifted = options_.alternate == GUNI_COLLATION_SHIFTED;
      for (size_t index = 0; index < elements.size(); ++index) {
        uint32_t primary = static_cast<uint32_t>(elements[index] >> 32);
        auto number = raw_primary.find(index);
        if (number != raw_primary.end()) {
          first.push_back(number->second);
        }
        else if (primary == 1) {
          first.push_back(1);
        }
        else if (primary != 0 && !(shifted && primary < variable_limit())) {
          first.push_back(reordered(primary));
        }
      }
    }
    out.push_back(first);
    if (options_.strength >= GUNI_COLLATION_SECONDARY) {
      auto second = level(elements, 2);
      if (options_.backward_secondary) {
        auto from = second.begin();
        while (true) {
          auto to = std::find(from, second.end(), 1u);
          std::reverse(from, to);
          if (to == second.end()) {
            break;
          }
          from = to + 1;
        }
      }
      out.push_back(second);
    }
    if (options_.case_level) {
      out.push_back(level(elements, 3));
    }
    if (options_.strength >= GUNI_COLLATION_TERTIARY) {
      out.push_back(level(elements, 4));
    }
    if (options_.strength >= GUNI_COLLATION_QUATERNARY) {
      out.push_back(level(elements, 5));
    }
    if (options_.strength == GUNI_COLLATION_IDENTICAL) {
      std::vector<uint32_t> identical;
      for (uint32_t cp : text) {
        identical.push_back(cp == 0xFFFE && root_.separator ? 1 : cp + 2);
      }
      out.push_back(identical);
    }
    return out;
  }
};

/** A table and its bytes together. */
struct Opened {
  Bytes bytes;
  GUNI_CollationTable table;
  explicit Opened(const Mappings & from, const Opened * base = nullptr)
      : bytes(Writer::write(from)) {
    GUNI_Result result = guni_collation_table_open(&table, bytes.data(),
        bytes.size(), base == nullptr ? nullptr : &base->table);
    if (result != GUNI_OK) {
      throw std::runtime_error("the table was refused");
    }
  }
  Opened(const Opened &) = delete;
  Opened & operator=(const Opened &) = delete;
};

/**
 * A small root table that has one of everything: variable characters, a
 * currency sign, digits, three scripts of which two share a group, cases,
 * ignorable characters, marks of several classes, contractions with and
 * without marks, a prefix, expansions, and characters left to implicit
 * weights.
 */
inline Mappings small_root() {
  Mappings root;
  root.implicit = {
      {0, 0x4DFF, 0xC0000000, 16},
      {0x4E00, 0x9FFF, 0xA0000000, 64},
      {0xA000, 0x10FFFF, 0xC0800000, 16},
  };
  root.groups = {{1, 0x1000, 0x2000}, {2, 0x2000, 0x3000},
      {3, 0x3000, 0x4000}, {4, 0x4000, 0x5000}, {5, 0x5000, 0x8000},
      {GUNI_COLLATION_SCRIPT('L', 'a', 't', 'n'), 0x8000, 0x20000},
      {GUNI_COLLATION_SCRIPT('G', 'r', 'e', 'k'), 0x20000, 0x30000},
      {GUNI_COLLATION_SCRIPT('H', 'i', 'r', 'a'), 0x30000, 0x40000},
      {GUNI_COLLATION_SCRIPT('K', 'a', 'n', 'a'), 0x30000, 0x40000},
      {GUNI_COLLATION_SCRIPT('H', 'a', 'n', 'i'), 0x40000, 0xC0000000},
      {GUNI_COLLATION_GROUP_OTHERS, 0xC0000000, 0xF0000000}};
  root.numeric_primary = 0x5000;
  root.add({0x2FD5}, {ce(0xA0000060)});
  root.add({' '}, {ce(0x1100)});
  root.add({'_'}, {ce(0x2100)});
  root.add({'-'}, {ce(0x2200)});
  root.add({0x2010}, {ce(0x2200, COMMON2, 0x140)});
  root.add({'+'}, {ce(0x3100)});
  root.add({'$'}, {ce(0x4100)});
  for (uint32_t digit = 0; digit < 10; ++digit) {
    root.add({'0' + digit}, {ce(0x6000 + digit * 0x100)});
    root.add({0x660 + digit}, {ce(0x6000 + digit * 0x100, COMMON2, 0x140)});
  }
  for (uint32_t letter = 0; letter < 26; ++letter) {
    root.add({'a' + letter}, {ce(0x9000 + letter * 0x100)});
    root.add({'A' + letter}, {ce(0x9000 + letter * 0x100, COMMON2, 0x200, 2)});
  }
  root.add({0xE6}, {ce(0x9000, COMMON2, 0x140), ce(0, 0x5000, 0x140),
                       ce(0x9400, COMMON2, 0x140)});
  root.add({0x3B1}, {ce(0x21000)});
  root.add({0x3B2}, {ce(0x21100)});
  root.add({0x391}, {ce(0x21000, COMMON2, 0x200, 2)});
  root.add({0x3042}, {ce(0x31000)});
  root.add({0x3044}, {ce(0x31100)});
  root.add({0x30A2}, {ce(0x31000, COMMON2, 0x240)});
  root.add({0x30FC}, {ce(0x32000)});
  /* The long vowel mark sorts as the vowel before it. */
  root.add_after({0x3042}, {0x30FC}, {ce(0x31000, COMMON2, 0x1C0)});
  root.add_after({0x30A2}, {0x30FC}, {ce(0x31000, COMMON2, 0x1C0)});
  root.add_after({'k', 0x3042}, {0x30FC}, {ce(0x31100, COMMON2, 0x1C0)});
  /* A prefix with only a contraction, over a shorter one, and a prefix that
   * is U+0001. */
  root.add_after({'a', 'b'}, {'v', 'w'}, {ce(0x9180)});
  root.add_after({'b'}, {'v'}, {ce(0x91C0)});
  root.add_after({1}, {'u'}, {ce(0x91E0)});
  /* A prefix and a contraction at once. */
  root.add_after({0x3042}, {0x30FC, 0x301}, {ce(0x31200)});
  root.add({0x300}, {ce(0, 0x4100)});
  root.add({0x301}, {ce(0, 0x4200)});
  root.add({0x308}, {ce(0, 0x4300)});
  root.add({0x323}, {ce(0, 0x4400)});
  root.add({0x327}, {ce(0, 0x4500)});
  root.add({0x20DD}, {ce(0, 0x4600)});
  root.add({0x334}, {ce(0, 0, 0x800, 0)});
  root.add({0x00}, {});
  root.add({0x200B}, {});
  root.add({0x34F}, {});
  /* Contractions. */
  root.add({'c', 'h'}, {ce(0x9280)});
  root.add({'C', 'h'}, {ce(0x9280, COMMON2, 0x180, 1)});
  root.add({'l', 'l', 'x'}, {ce(0x9B80)});
  root.add({'o', 0x323}, {ce(0x9E40)});
  root.add({'o', 0x308}, {ce(0x9E80)});
  root.add({'o', 0x323, 0x308}, {ce(0x9EC0)});
  root.add({0x4E10, 0x301}, {ce(0x50000)});
  root.add({0x327, 0x301}, {ce(0, 0x4700)});
  root.add({'t', 0x327, 's'}, {ce(0xA380)});
  return root;
}

/** Tailorings of it: characters moved, added, and given other contexts. */
inline Mappings small_tailoring() {
  Mappings rules;
  rules.id = 2;
  rules.base_id = 1;
  rules.settings = {4, 0, 1, 2, 0, 1, 0, 0};
  rules.reorder = {GUNI_COLLATION_SCRIPT('G', 'r', 'e', 'k')};
  rules.add({'a', 0x308}, {ce(0xAA00)});
  rules.add({'a'}, {ce(0x9000)});
  rules.add({'w'}, {ce(0xA500, 0x0900)});
  rules.add({'c'}, {ce(0x9200)}); /* And so no contraction "ch". */
  rules.add({0x3044}, {ce(0x31100, COMMON2, COMMON3, 0, 1)});
  rules.add({0x3046}, {ce(0x31100)});
  rules.add({'d', 'z', 's'}, {ce(0x9380), ce(0xA200)});
  rules.add({'d'}, {ce(0x9300)});
  rules.add_after({'e'}, {'x'}, {ce(0x9480)});
  rules.add({'x'}, {ce(0xA700)});
  return rules;
}

/** One of every setting, from a number; the count is SETTINGS. */
constexpr unsigned SETTINGS = 5 * 2 * 4 * 3 * 2 * 2 * 2;

inline GUNI_CollationOptions settings(unsigned number) {
  GUNI_CollationOptions options;
  guni_collation_options_default(&options);
  options.strength = static_cast<GUNI_CollationStrength>(1 + number % 5);
  number /= 5;
  options.alternate = static_cast<GUNI_CollationAlternate>(number % 2);
  number /= 2;
  options.max_variable = static_cast<GUNI_CollationMaxVariable>(number % 4);
  number /= 4;
  options.case_first = static_cast<GUNI_CollationCaseFirst>(number % 3);
  number /= 3;
  options.case_level = number % 2 != 0;
  number /= 2;
  options.numeric = number % 2 != 0;
  number /= 2;
  options.backward_secondary = number % 2 != 0;
  return options;
}

} // namespace collationtest

#endif // GHOTI_IO_GUNI_TEST_COLLATION_HELPERS_H
