// SPDX-License-Identifier: LGPL-3.0-only
//
// Copyright (C) 2026 Corey Pennycuff
//
// This file is part of Ghoti.io Unicode.
//
// The reference half of utf16_diff.py: normalisation and case mapping of
// UTF-16, lone surrogates included, by ICU and by nothing else. It is compiled
// inside the ICU image and never sees this library.
//
// One request a line, "operation TAB locale TAB code units in hex", and each
// is answered with the same three fields and the result.

#include <unicode/unorm2.h>
#include <unicode/ustring.h>

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

static std::vector<UChar> units_of(const std::string & hex) {
  std::vector<UChar> out;
  for (size_t index = 0; index + 4 <= hex.size(); index += 4) {
    out.push_back(static_cast<UChar>(
        std::strtoul(hex.substr(index, 4).c_str(), nullptr, 16)));
  }
  return out;
}

int main() {
  std::string line;
  while (std::getline(std::cin, line)) {
    size_t first = line.find('\t');
    size_t second = line.find('\t', first + 1);
    if (first == std::string::npos || second == std::string::npos) {
      return 2;
    }
    const std::string op = line.substr(0, first);
    std::string locale = line.substr(first + 1, second - first - 1);
    if (locale == "root") {
      locale = "";
    }
    const std::vector<UChar> in = units_of(line.substr(second + 1));
    std::vector<UChar> out(in.size() * 18 + 16);
    UErrorCode status = U_ZERO_ERROR;
    int32_t length = 0;
    /* ICU refuses a null source, and a source that is the destination. */
    const UChar nothing = 0;
    const UChar * source = in.empty() ? &nothing : in.data();
    const int32_t size = static_cast<int32_t>(in.size());
    const int32_t cap = static_cast<int32_t>(out.size());
    if (op == "upper") {
      length = u_strToUpper(out.data(), cap, source, size, locale.c_str(),
          &status);
    }
    else if (op == "lower") {
      length = u_strToLower(out.data(), cap, source, size, locale.c_str(),
          &status);
    }
    else if (op == "fold" || op == "foldt") {
      length = u_strFoldCase(out.data(), cap, source, size,
          op == "fold" ? U_FOLD_CASE_DEFAULT : U_FOLD_CASE_EXCLUDE_SPECIAL_I,
          &status);
    }
    else {
      const UNormalizer2 * normalizer =
          op == "nfc" ? unorm2_getNFCInstance(&status)
          : op == "nfd" ? unorm2_getNFDInstance(&status)
          : op == "nfkc" ? unorm2_getNFKCInstance(&status)
                         : unorm2_getNFKDInstance(&status);
      if (U_SUCCESS(status)) {
        length = unorm2_normalize(normalizer, source, size, out.data(), cap,
            &status);
      }
    }
    if (U_FAILURE(status)) {
      std::fprintf(stderr, "ICU: %s for %s\n", u_errorName(status),
          line.c_str());
      return 1;
    }
    std::fputs(line.c_str(), stdout);
    std::fputc('\t', stdout);
    for (int32_t index = 0; index < length; ++index) {
      std::printf("%04X", static_cast<unsigned>(out[static_cast<size_t>(index)]));
    }
    std::fputc('\n', stdout);
  }
  return 0;
}
