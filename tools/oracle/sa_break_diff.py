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
"""Differential: where this library breaks Thai, Lao, Khmer and Burmese, against ICU.

Both sides read the same word lists (ICU 78.3's, fetched by tools/dict/fetch.sh), and
the matchers are different: this library's is a dynamic program over every word at
each position, ICU's is its own. So the question is how often two matchers over one
dictionary place the same boundaries.

**The corpus is concatenations of dictionary words**, because that is the text the
lists can be asked about without fetching any: a word list contains no sentences, and
the plan was never to download real text. Each case is two to twelve words chosen at
random from one list, joined with nothing between them, as the script is written. The
words the case was built from are known, so three answers are compared: this library's,
ICU's, and the cut the case was built from. The third is not the right answer - the
same letters often split more than one way, and the matcher that picks another way is
not wrong - but it is an independent reading of what the writer meant.

What is reported per script is the share of cases on which the two libraries agree
exactly (every boundary, no more, no fewer), the share of boundaries ICU reports that
this library also reports (recall) and the share of this library's that ICU also
reports (precision), and the same three against the construction.

Usage:
    make check-oracle-icu-sa
    tools/oracle/sa_break_diff.py --cases 2000 --seed 7 --show 12

Exit status is 1 when the exact-agreement share of any script is below --floor (a
fraction, default 0.0 so that a bare run only reports), and 1 if nothing was compared.
"""

import argparse
import binascii
import os
import random
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import oracle_env

ORACLE = "icu"
LISTS = [("thai", "thaidict.txt"), ("lao", "laodict.txt"),
         ("khmer", "khmerdict.txt"), ("burmese", "burmesedict.txt")]


def read_words(path):
    words = []
    with open(path, encoding="utf-8-sig") as handle:
        for line in handle:
            line = line.strip()
            if line and not line.startswith("#"):
                words.append(line)
    return words


def icu_argv():
    return oracle_env.command(ORACLE, ["sh", "-c",
        "g++ -O1 -o /tmp/icu_break %s/tools/oracle/icu_break.cpp"
        " -licuuc -licui18n && exec /tmp/icu_break" % ROOT])


def ask(argv, texts, who, environment=None):
    body = "".join("line\t%s\n" % binascii.hexlify(t.encode("utf-8")).decode()
                   for t in texts)
    child = subprocess.Popen(argv, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                             text=True, env=environment)
    out, _ = child.communicate(body)
    if child.returncode != 0:
        raise SystemExit("%s exited %d" % (who, child.returncode))
    lines = out.splitlines()
    if len(lines) != len(texts):
        raise SystemExit("%s: asked %d and %d answers arrived; the first is %r"
                         % (who, len(texts), len(lines), lines[0] if lines else ""))
    answers = []
    for text, line in zip(texts, lines):
        fields = line.split("\t")
        if len(fields) != 3 or fields[0] != "line":
            raise SystemExit("%s: not an answer: %r" % (who, line))
        if fields[2].startswith("refused"):
            raise SystemExit("%s refused: %s" % (who, fields[2]))
        offsets = [int(n) for n in fields[2].split()]
        # Interior boundaries, in characters: the end of text is a boundary on
        # both sides and says nothing.
        size = len(text.encode("utf-8"))
        prefix = {}
        total = 0
        for index, ch in enumerate(text):
            prefix[total] = index
            total += len(ch.encode("utf-8"))
        prefix[total] = len(text)
        answers.append({prefix[o] for o in offsets if 0 < o < size})
    return answers


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--build", default=os.path.join(ROOT, "build", "linux",
                                                        "release", "apps"))
    parser.add_argument("--lists", default=os.path.join(ROOT, "third_party",
                                                        "dict", "78.3"))
    parser.add_argument("--cases", type=int, default=2000, help="per script")
    parser.add_argument("--seed", type=int, default=20261206)
    parser.add_argument("--min-words", type=int, default=2)
    parser.add_argument("--max-words", type=int, default=12)
    parser.add_argument("--show", type=int, default=6)
    parser.add_argument("--floor", type=float, default=0.0)
    args = parser.parse_args(argv[1:])

    segment = os.path.join(args.build, "testSegment")
    if not os.access(segment, os.X_OK):
        raise SystemExit("%s is not built; make test builds it" % segment)
    environment = dict(os.environ)
    environment["GUNI_BREAK_DUMP"] = "stdin"
    environment["GUNI_BREAK_DICT"] = "1"
    environment.setdefault("GUNI_TEST_DATA", os.path.join(ROOT, "tests", "data"))

    print(oracle_env.provenance([ORACLE]))
    rng = random.Random(args.seed)
    failed = False
    compared = 0
    for name, filename in LISTS:
        words = read_words(os.path.join(args.lists, filename))
        cases, truths = [], []
        for _ in range(args.cases):
            chosen = [rng.choice(words) for _ in range(
                rng.randint(args.min_words, args.max_words))]
            cut, at = set(), 0
            for word in chosen[:-1]:
                at += len(word)
                cut.add(at)
            cases.append("".join(chosen))
            truths.append(cut)
        mine = ask([segment], cases, "this library", environment)
        theirs = ask(icu_argv(), cases, "icu")
        exact = both = ours_n = theirs_n = 0
        truth_exact = icu_truth_exact = 0
        truth_hit = truth_total = our_truth_extra = 0
        shown = []
        for text, m, t, c in zip(cases, mine, theirs, truths):
            compared += 1
            exact += m == t
            both += len(m & t)
            ours_n += len(m)
            theirs_n += len(t)
            truth_exact += m == c
            icu_truth_exact += t == c
            truth_hit += len(m & c)
            truth_total += len(c)
            if m != t and len(shown) < args.show:
                shown.append((text, m, t, c))
        n = len(cases)
        print("%s: %d cases" % (name, n))
        print("  exact agreement with ICU      %6.2f%%" % (100.0 * exact / n))
        print("  boundaries: recall %6.2f%%  precision %6.2f%%  (ICU %d, ours %d)"
              % (100.0 * both / max(theirs_n, 1), 100.0 * both / max(ours_n, 1),
                 theirs_n, ours_n))
        print("  matches the construction: ours %6.2f%%  ICU %6.2f%%"
              % (100.0 * truth_exact / n, 100.0 * icu_truth_exact / n))
        for text, m, t, c in shown:
            def marked(cuts):
                return "|".join(text[a:b] for a, b in zip(
                    [0] + sorted(cuts), sorted(cuts) + [len(text)]))
            print("    ours  %s\n    icu   %s\n    built %s" % (marked(m),
                  marked(t), marked(c)))
        if exact / n < args.floor:
            failed = True
    if compared == 0:
        return 1
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
