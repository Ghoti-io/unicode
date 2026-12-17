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
"""Differential: normalisation and case mapping of UTF-16 against ICU.

ICU works on UTF-16 itself and takes lone surrogates, so it can be asked every
question these entry points answer: the four normalisation forms, upper and
lower in the root, Turkish, Azerbaijani and Lithuanian locales, and the two
foldings. The pinned ICU is on this library's own UCD version, so any
difference is a defect.

Three populations: every codepoint, surrogates included, between the
characters the case conditions look for; a lone surrogate at every position of
a text that exercises them; and random strings weighted towards what either
operation acts on.
"""

import argparse
import os
import random
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import oracle_env

ROOT = oracle_env.ROOT

NORMAL = [("nfc", "root"), ("nfd", "root"), ("nfkc", "root"),
          ("nfkd", "root")]
CASE = [(op, locale) for op in ("upper", "lower")
        for locale in ("root", "tr", "az", "lt")] + [
            ("fold", "root"), ("foldt", "root")]
OPERATIONS = NORMAL + CASE

POOL = [
    0x61, 0x41, 0x69, 0x49, 0x6A, 0x4A, 0x20, 0x2E, 0x27, 0x3A, 0x31,
    0x130, 0x131, 0x12E, 0x12F, 0xCC, 0xCD, 0x128, 0x307, 0x300, 0x301,
    0x303, 0x302, 0x316, 0x323, 0x327, 0x345, 0x5B0, 0x5BC, 0x93C, 0x3099,
    0xF71, 0xF72, 0xF73, 0x344, 0x340, 0x1D165, 0x1D16D, 0x34F, 0x200D,
    0x3A3, 0x3C3, 0x391, 0x399, 0xDF, 0x1E9E, 0xFB03, 0x390, 0xC0, 0xE9,
    0x1E0B, 0x1E69, 0x212B, 0x2126, 0x2075, 0xFDFA, 0x958, 0x2ADC, 0x915,
    0x9C7, 0x9BE, 0x9D7, 0x1100, 0x1161, 0x11A8, 0xAC00, 0xAC01, 0x3131,
    0xFF76, 0xFF9E, 0x1D15E, 0x1D400, 0x10400, 0x1E900, 0x11099, 0x110BA,
    0x2F800, 0xD800, 0xDBFF, 0xDC00, 0xDFFF,
]

FRAMES = [([], []), ([0x41], [0x3A3]), ([0x3A3], [0x41]), ([0x49], [0x307]),
          ([0x12F], [0x301])]


def hex_of(codepoints):
    """The UTF-16 code units, written here and not by either side."""
    out = []
    for cp in codepoints:
        if cp < 0x10000:
            out.append("%04X" % cp)
        else:
            cp -= 0x10000
            out.append("%04X%04X" % (0xD800 + (cp >> 10),
                                     0xDC00 + (cp & 0x3FF)))
    return "".join(out)


def every_codepoint(frame, batch=256):
    before, after = frame
    text = []
    for cp in range(0x110000):
        text += before + [cp] + after + [0x20]
        if cp % batch == batch - 1:
            yield hex_of(text)
            text = []


def surrogate_everywhere():
    base = [0x41, 0x69, 0x3A3, 0x2E, 0x307, 0x49, 0x307, 0x12E, 0x301, 0xDF,
            0x1D400, 0x3A3, 0x345, 0xC0, 0x344, 0x1100, 0x1161, 0x11A8,
            0x1D15E, 0x9C7, 0x9BE]
    for surrogate in (0xD800, 0xDBFF, 0xDC00, 0xDFFF):
        for at in range(len(base) + 1):
            yield hex_of(base[:at] + [surrogate] + base[at:])


def random_strings(count, seed):
    rng = random.Random(seed)
    for _ in range(count):
        text = []
        for _ in range(rng.randrange(0, 40)):
            if rng.randrange(16) == 0:
                text.append(rng.randrange(0x30000))
            else:
                text.append(rng.choice(POOL))
        yield hex_of(text)


def ask(argv, requests, who):
    body = "".join("%s\t%s\t%s\n" % request for request in requests)
    finished = subprocess.run(argv, input=body, capture_output=True,
                              text=True)
    if finished.returncode != 0:
        raise SystemExit("%s exited %d\n%s" % (who, finished.returncode,
                                               finished.stderr[-2000:]))
    lines = finished.stdout.splitlines()
    if len(lines) != len(requests):
        raise SystemExit("%s: asked %d and %d answers arrived"
                         % (who, len(requests), len(lines)))
    answers = []
    for request, line in zip(requests, lines):
        fields = line.split("\t")
        if len(fields) != 4 or tuple(fields[:3]) != request:
            raise SystemExit("%s: the answer does not echo the request: %r"
                             % (who, line[:80]))
        answers.append(fields[3])
    return answers


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--ours", required=True,
                        help="the built guni_utf16_ask")
    parser.add_argument("--cases", type=int, default=20000)
    parser.add_argument("--seed", type=int, default=20261217)
    args = parser.parse_args(argv)

    reference = oracle_env.command("icu", ["sh", "-c",
        "g++ -O1 -o /tmp/icu_utf16 %s/tools/oracle/icu_utf16.cpp"
        " -licuuc && exec /tmp/icu_utf16" % ROOT])

    populations = [("every codepoint, frame %d" % index,
                    list(every_codepoint(frame)))
                   for index, frame in enumerate(FRAMES)]
    populations.append(("a lone surrogate at every position",
                        list(surrogate_everywhere())))
    populations.append(("random strings, seed %d" % args.seed,
                        list(random_strings(args.cases, args.seed))))

    total = 0
    differed = 0
    for name, texts in populations:
        count = 0
        wrong = 0
        # An operation at a time, so that the request list stays small.
        for op, locale in OPERATIONS:
            requests = [(op, locale, text) for text in texts]
            theirs = ask(reference, requests, "ICU")
            ours = ask([args.ours], requests, "this library")
            for request, expected, got in zip(requests, theirs, ours):
                count += 1
                if expected != got:
                    wrong += 1
                    if wrong <= 6:
                        print("  %s %s %s\n    ICU  %s\n    ours %s"
                              % (op, locale, request[2][:120],
                                 expected[:120], got[:120]))
        print("%-40s %9d compared, %d differed" % (name, count, wrong))
        total += count
        differed += wrong
    print("%d compared, %d differed" % (total, differed))
    return 1 if differed or total == 0 else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
