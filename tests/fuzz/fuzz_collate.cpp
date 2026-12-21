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
 * Collation, two ways, by the first byte.
 *
 * **Odd: two strings** over the small table of the tests, under settings the
 * next two bytes choose. The answer has to be the one the second
 * implementation in collation_helpers.h gives, the opposite when the strings
 * change places, and the same in steps with a buffer that grows.
 *
 * **Even: a table.** The rest is offered as a root table. It is refused, or it
 * compares some fixed strings, consistently and without reading outside it.
 * The corpus has a good table to start from.
 */

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "../collation_helpers.h"
#include "../utf16_helpers.h"

using namespace collationtest;

namespace {

using Units = std::vector<uint16_t>;

int compare(const GUNI_Collator & collator, const Units & a, const Units & b) {
  int order = 0;
  if (guni_collate_utf16(&collator, a.data(), a.size(), b.data(), b.size(),
          nullptr, nullptr, &order)
      != GUNI_OK) {
    std::abort();
  }
  return (order > 0) - (order < 0);
}

int compare_in_steps(const GUNI_Collator & collator, const Units & a,
    const Units & b, size_t budget) {
  GUNI_CollationStream stream;
  if (guni_collation_stream_init(&stream, a.size(), b.size(), nullptr)
      != GUNI_OK) {
    std::abort();
  }
  std::vector<uint32_t> work;
  while (!stream.done) {
    GUNI_Result result = guni_collation_stream_step(&stream, &collator,
        a.data(), b.data(), work.data(), work.size(), budget);
    if (stream.work > budget + GUNI_COLLATION_MAX_OVERRUN) {
      std::abort();
    }
    if (result == GUNI_ERR_LIMIT) {
      work.resize(stream.work_needed);
    }
    else if (result != GUNI_OK) {
      std::abort();
    }
  }
  return (stream.order > 0) - (stream.order < 0);
}

void strings(const uint8_t * data, size_t size) {
  static const Mappings mappings = small_root();
  static const Opened opened(mappings);
  if (size < 3) {
    return;
  }
  GUNI_CollationOptions options =
      settings((data[0] | (static_cast<unsigned>(data[1]) << 8)) % SETTINGS);
  GUNI_Collator collator;
  if (guni_collator_init(&collator, &opened.table, &options) != GUNI_OK) {
    std::abort();
  }
  size_t budget = 1 + data[2];
  data += 3;
  size = size - 3 > 512 ? 512 : size - 3; /* The reference is quadratic. */
  Units text[2];
  for (size_t index = 0; index + 1 < size; index += 2) {
    uint16_t unit =
        static_cast<uint16_t>(data[index] | (data[index + 1] << 8));
    text[index < size / 2 ? 0 : 1].push_back(unit);
  }
  Reference reference(mappings, nullptr, options);
  int expected = reference.compare(
      utf16test::decode(text[0]), utf16test::decode(text[1]));
  if (compare(collator, text[0], text[1]) != expected
      || compare(collator, text[1], text[0]) != -expected
      || compare_in_steps(collator, text[0], text[1], budget) != expected) {
    std::abort();
  }
}

void table(const uint8_t * data, size_t size) {
  static const std::vector<Units> texts = {
      {'c', 'h', 'l', 'l', 'x', 0x308, 0x323},
      {'k', 0x3042, 0x30FC, 0x301, '1', '0', 0xFFFE, 0x1EC9},
      {0x4E10, 0x327, 0x301, 0xD800, ' ', 0x30A2, 0x30FC},
      {'o', 0x327, 0x323, 0x308, 0x334, 't', 0x327, 's', '0', '7'}};
  std::vector<uint8_t> bytes(data, data + size); /* Of exactly this size. */
  GUNI_CollationTable opened;
  if (guni_collation_table_open(&opened, bytes.data(), bytes.size(), nullptr)
      != GUNI_OK) {
    return;
  }
  GUNI_CollationOptions options;
  guni_collation_table_options(&opened, &options);
  options.strength = GUNI_COLLATION_IDENTICAL;
  GUNI_Collator collator;
  if (guni_collator_init(&collator, &opened, &options) != GUNI_OK) {
    std::abort();
  }
  for (const Units & a : texts) {
    for (const Units & b : texts) {
      if (compare(collator, a, b) != -compare(collator, b, a)) {
        std::abort();
      }
    }
  }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t * data, size_t size) {
  if (size == 0) {
    return 0;
  }
  if ((data[0] & 1) != 0) {
    strings(data + 1, size - 1);
  }
  else {
    table(data + 1, size - 1);
  }
  return 0;
}
