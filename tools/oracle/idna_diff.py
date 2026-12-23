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
"""Compare the tables of src/idna/ with python-idna's.

The derived property is this library's reading of the algorithm in RFC 5892,
and the mapping its reading of the Consortium's file. python-idna made both on
its own, so a rule read wrongly shows here. Its tables have to be of the same
Unicode version: with a different one, a character that only one side knows
would look like a difference, or like an agreement.
"""

import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(ROOT, "tools", "ucd"))
import gen_idna
import oracle_env


def ask():
    finished = subprocess.run(
        oracle_env.command("idna", ["python3",
                                    os.path.join(HERE, "idna_ask.py")]),
        stdout=subprocess.PIPE, text=True)
    if finished.returncode != 0:
        sys.exit("idna_diff.py: the reference failed")
    version, classes, mapping = "", {}, {}
    for line in finished.stdout.splitlines():
        kind, *fields = line.split()
        if kind == "V":
            version = fields[1]
            continue
        points = range(int(fields[0], 16), int(fields[1], 16) + 1)
        if kind == "C":
            value = "GUNI_IDNA2008_" + fields[2]
            classes.update((cp, value) for cp in points)
        elif kind == "U":
            value = (fields[2], tuple(int(x, 16) for x in fields[3:]))
            mapping.update((cp, value) for cp in points)
        else:
            sys.exit("idna_diff.py: unknown record %r" % line)
    return version, classes, mapping


def compare(what, ours, theirs):
    if len(theirs) < 5000:
        sys.exit("idna_diff.py: only %d codepoints of %s came back"
                 % (len(theirs), what))
    everything = sorted(set(ours) | set(theirs))
    wrong = [cp for cp in everything if ours.get(cp) != theirs.get(cp)]
    print("%s: %d codepoints compared, %d differ"
          % (what, len(everything), len(wrong)))
    for cp in wrong[:20]:
        print("  U+%04X  ours %s  theirs %s"
              % (cp, ours.get(cp), theirs.get(cp)))
    return bool(wrong)


def main():
    with open(os.path.join(ROOT, "tools", "ucd", "UCD_VERSION"),
              encoding="utf-8") as handle:
        pinned = handle.read().strip()
    ucd = os.path.join(ROOT, "third_party", "ucd", pinned)
    version, classes, mapping = ask()
    if version != pinned:
        sys.exit("idna_diff.py: the reference has Unicode %s and this library "
                 "%s" % (version, pinned))
    ours = {cp: value for cp, value in gen_idna.read_mapping(
        os.path.join(ucd, "IdnaMappingTable.txt")).items()
            if value[0] != "disallowed"}
    wrong = compare("RFC 5892's property", gen_idna.derive(ucd), classes)
    wrong |= compare("UTS #46's mapping", ours, mapping)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
