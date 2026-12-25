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
 * guni_saslprep() over lines of standard input, for saslprep_diff.py. Each
 * line is the flags, a space and the string's bytes in hexadecimal; each
 * answer is "ok <hex>", or "refused".
 */

#include <ghoti.io/unicode/saslprep.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int digit(int c) {
  return c <= '9' ? c - '0' : c - 'a' + 10;
}

int main(void) {
  static char line[65536];
  static char text[32768];
  static char out[32768];
  while (fgets(line, sizeof(line), stdin)) {
    char * hex = strchr(line, ' ');
    if (!hex) {
      return 1;
    }
    uint32_t flags = (uint32_t)strtoul(line, NULL, 10);
    size_t len = 0;
    for (hex++; hex[0] > ' ' && hex[1] > ' '; hex += 2) {
      text[len++] = (char)(digit(hex[0]) * 16 + digit(hex[1]));
    }
    size_t made = 0;
    GUNI_Result result =
        guni_saslprep(text, len, flags, NULL, out, sizeof(out), &made);
    if (result == GUNI_ERR_CORRUPT) {
      puts("refused");
    }
    else if (result != GUNI_OK) {
      printf("error %d\n", (int)result);
    }
    else {
      printf("ok ");
      for (size_t at = 0; at < made; at++) {
        printf("%02x", (unsigned char)out[at]);
      }
      putchar('\n');
    }
  }
  return 0;
}
