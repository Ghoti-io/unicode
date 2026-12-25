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
"""Differential: guni_saslprep() against saslprep_ask.py.

The reference runs in the pinned `python` image. The Unicode 3.2 database it
uses is the same in every CPython.

The strings are every scalar value on its own; each between a letter and a
combining mark; the canonical and compatibility decompositions of everything
that has one; and random strings from the characters the steps treat
differently. Each is asked as a stored string and as a query.

Exit status is 1 on any disagreement.
"""

import argparse
import random
import subprocess
import sys
import unicodedata

import oracle_env

HERE = oracle_env.HERE

# First and last of ranges worth mixing.
POOL = (
    (0x20, 0x7E), (0x00, 0x1F), (0x80, 0x17F), (0x300, 0x36F),
    (0x590, 0x6FF), (0x900, 0x97F), (0xB00, 0xBFF), (0x1100, 0x11FF),
    (0x1D00, 0x20FF), (0x2100, 0x21FF), (0x3000, 0x33FF), (0xAC00, 0xAC40),
    (0xF900, 0xFAFF), (0xFB00, 0xFEFF), (0xFF00, 0xFFEF),
    (0x1D100, 0x1D1FF), (0x2F800, 0x2FA1D), (0xE0000, 0xE007F),
)


def scalars():
    for cp in range(0x110000):
        if not 0xD800 <= cp <= 0xDFFF:
            yield chr(cp)


def strings(seed, count):
    for c in scalars():
        yield c
    for c in scalars():
        yield "a" + c + "\u0301"
    for c in scalars():
        for form in ("NFD", "NFKD"):
            decomposed = unicodedata.normalize(form, c)
            if decomposed != c:
                yield decomposed
    rng = random.Random(seed)
    for _ in range(count):
        picked = []
        for _ in range(rng.randint(2, 8)):
            first, last = rng.choice(POOL)
            picked.append(chr(rng.randint(first, last)))
        yield "".join(picked)


def ask(argv, payload):
    finished = subprocess.run(argv, input=payload, capture_output=True)
    if finished.returncode != 0:
        sys.exit("%s failed:\n%s" % (argv[0], finished.stderr.decode()))
    return finished.stdout.decode("ascii").splitlines()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--ours", required=True)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--cases", type=int, default=300000)
    args = parser.parse_args()

    subjects = list(dict.fromkeys(strings(args.seed, args.cases)))
    payload = "".join(
        "%d %s\n" % (flags, text.encode("utf-8").hex())
        for text in subjects for flags in (0, 1)).encode("ascii")
    reference = oracle_env.command(
        "python", ["python3", "%s/saslprep_ask.py" % HERE])
    ours = ask([args.ours], payload)
    theirs = ask(reference, payload)
    expected = 2 * len(subjects)
    if len(ours) != expected or len(theirs) != expected:
        sys.exit("asked %d, got %d and %d" % (expected, len(ours), len(theirs)))

    differences = []
    for at, (a, b) in enumerate(zip(ours, theirs)):
        if a != b:
            text = subjects[at // 2]
            differences.append("%s flags=%d: ours %s, reference %s" % (
                " ".join("U+%04X" % ord(c) for c in text), at % 2, a, b))
    for line in differences[:40]:
        print(line)
    refused = sum(1 for a in ours if a == "refused")
    print("saslprep: %s; %d answers, %d of them refusals, %d differ; seed %d"
          % (oracle_env.provenance(["python"]), expected, refused,
             len(differences), args.seed))
    sys.exit(1 if differences else 0)


if __name__ == "__main__":
    main()
