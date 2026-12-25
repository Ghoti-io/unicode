#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-3.0-only
#
# Copyright (C) 2026 Corey Pennycuff
#
# This file is part of Ghoti.io Unicode.
#
# Ghoti.io Unicode is free software: you can redistribute it and/or modify it
# under the terms of the GNU Lesser General Public License version 3 as
# published by the Free Software Foundation.
"""SASLprep built on CPython's `stringprep` and `unicodedata.ucd_3_2_0`.

The reference side of saslprep_diff.py. CPython derives RFC 3454's tables from
its own copy of the Unicode 3.2 database, where this library reads them from
the RFC's text. The steps of RFC 4013 are written out here.

One correction: `ucd_3_2_0.normalize` treats a character that 3.2 had not
assigned partly as today's database does. It reorders across `a U+05C5 U+0301`
and composes, and it composes pairs such as U+1B05 U+1B35 that were added
later. In the 3.2 database such a character has class 0, no decomposition and
composes with nothing, so each is stood in for by U+0378, which is unassigned
still, while normalizing. For these characters, then, the reference states the
same rule as the library rather than finding it independently.

Reads "<flags> <hex>" lines and answers "ok <hex>" or "refused".
"""

import stringprep
import sys
from unicodedata import ucd_3_2_0

STAND_IN = "\u0378"

PROHIBITED = (
    stringprep.in_table_c12, stringprep.in_table_c21,
    stringprep.in_table_c22, stringprep.in_table_c3, stringprep.in_table_c4,
    stringprep.in_table_c5, stringprep.in_table_c6, stringprep.in_table_c7,
    stringprep.in_table_c8, stringprep.in_table_c9)


def nfkc(text):
    def hidden(c):
        return ucd_3_2_0.category(c) == "Cn"
    originals = iter([c for c in text if hidden(c)])
    out = ucd_3_2_0.normalize(
        "NFKC", "".join(STAND_IN if hidden(c) else c for c in text))
    return "".join(next(originals) if c == STAND_IN else c for c in out)


def prepare(text, allow_unassigned):
    mapped = "".join(
        " " if stringprep.in_table_c12(c) else c
        for c in text
        if stringprep.in_table_c12(c) or not stringprep.in_table_b1(c))
    out = nfkc(mapped)
    for c in out:
        if any(table(c) for table in PROHIBITED):
            return None
        if not allow_unassigned and stringprep.in_table_a1(c):
            return None
    if any(stringprep.in_table_d1(c) for c in out):
        if any(stringprep.in_table_d2(c) for c in out):
            return None
        if not (stringprep.in_table_d1(out[0])
                and stringprep.in_table_d1(out[-1])):
            return None
    return out


def main():
    for line in sys.stdin:
        flags, _, data = line.rstrip("\n").partition(" ")
        result = prepare(bytes.fromhex(data).decode("utf-8"), flags == "1")
        print("refused" if result is None
              else "ok " + result.encode("utf-8").hex())


if __name__ == "__main__":
    main()
