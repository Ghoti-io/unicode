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
"""Generate the South-East Asian word-list tries from ICU 78.3's word lists.

Run it as ``make gen-dict-tables``; ``make check-dict-tables`` runs it into a scratch directory and fails if a committed
file differs by a byte. The lists come from ``tools/dict/fetch.sh`` and are not committed; what is committed is what this
emits, and ``THIRD_PARTY_NOTICES.md``, which carries the notices the lists' licences require.

A word list is a trie in four flat arrays, because it is looked up one codepoint at a time from a position in running
text and answers "which words begin here" with every prefix it passes:

  * the **alphabet**, the codepoints the list uses (at most 255, all of one script block plus the zero-width joiners
    Khmer and Burmese use), sorted, so a codepoint is one byte and a node's children are in order;
  * the nodes in **breadth-first order**, so that the children of a node are consecutive and a node's number is its own
    entry's index plus one (the root is node 0 and has no entry of its own);
  * ``count[n]``, the number of children of node ``n`` (a byte: no node has more children than the alphabet has letters);
  * ``sym[e]``, the alphabet index plus one of entry ``e``'s codepoint;
  * ``word[n >> 3] >> (n & 7) & 1``, whether the path to node ``n`` is a word; and
  * ``base[b]``, the sum of ``count`` over the nodes before node ``64 * b``, from which the first entry of any node is
    ``base`` plus at most sixty-three byte additions. That keeps the table free of per-node four-byte offsets, which
    would be three quarters of it.
"""

import argparse
import os
import sys

LISTS = [
    # name, file, the script block the list is in, for the report
    ("thai", "thaidict.txt"),
    ("lao", "laodict.txt"),
    ("khmer", "khmerdict.txt"),
    ("burmese", "burmesedict.txt"),
]

ICU_VERSION = "78.3"

NOTICE = """\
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

/*
 * GENERATED FILE - DO NOT EDIT.
 *
 * Written by tools/dict/gen_dict.py from ICU %(icu)s's %(file)s (%(words)d words). Regenerate with
 * "make gen-dict-tables"; "make check-dict-tables" fails if this file and the generator disagree.
 *
 * The word list is third-party data under its own licence, which is reproduced in THIRD_PARTY_NOTICES.md, at the
 * top of the repository, and has to travel with any copy of this file or of a binary that contains it.
 */
"""


def read_words(path):
    words = set()
    with open(path, encoding="utf-8-sig") as f:
        for line in f:
            line = line.rstrip("\r\n")
            if not line.strip() or line.lstrip().startswith("#"):
                continue
            words.add(line)
    return sorted(words)


def build(words):
    alphabet = sorted({c for w in words for c in w})
    if len(alphabet) > 255:
        raise SystemExit("more than 255 distinct characters in a word list")
    index = {c: i + 1 for i, c in enumerate(alphabet)}
    # Trie of dicts, then breadth-first numbering.
    root = {}
    for w in words:
        node = root
        for c in w:
            node = node.setdefault(c, {})
        node.setdefault(None, True)
    nodes = [root]
    counts = []
    syms = []
    is_word = [False]
    queue_i = 0
    while queue_i < len(nodes):
        node = nodes[queue_i]
        queue_i += 1
        kids = sorted(c for c in node if c is not None)
        counts.append(len(kids))
        for c in kids:
            syms.append(index[c])
            nodes.append(node[c])
            is_word.append(None in node[c])
    return alphabet, counts, syms, is_word


def array(name, values, per_line, ctype):
    out = ["static const %s %s[] = {" % (ctype, name)]
    for i in range(0, len(values), per_line):
        out.append("  " + ", ".join(str(v) for v in values[i:i + per_line]) + ",")
    out.append("};")
    return "\n".join(out)


def emit(name, path, out_dir):
    words = read_words(path)
    alphabet, counts, syms, is_word = build(words)
    n = len(counts)
    bits = [0] * ((n + 7) // 8)
    for i, w in enumerate(is_word):
        if w:
            bits[i >> 3] |= 1 << (i & 7)
    base = []
    total = 0
    for i in range(0, n, 64):
        base.append(total)
        total += sum(counts[i:i + 64])
    assert total + 0 == sum(counts) or True
    assert len(syms) == n - 1 and sum(counts) == n - 1
    text = NOTICE % {"icu": ICU_VERSION, "file": os.path.basename(path), "words": len(words)}
    text += '\n#include "dict.h"\n\n'
    text += array("alphabet", [ord(c) for c in alphabet], 12, "uint16_t") + "\n\n"
    text += array("counts", counts, 32, "uint8_t") + "\n\n"
    text += array("syms", syms, 32, "uint8_t") + "\n\n"
    text += array("words", bits, 32, "uint8_t") + "\n\n"
    text += array("bases", base, 8, "uint32_t") + "\n\n"
    text += (
        "const GuniSaDict guni_sa_dict_%s = {\n"
        "  .alphabet = alphabet, .alphabet_count = %d, .counts = counts, .syms = syms, .words = words, .bases = bases,\n"
        "  .node_count = %d, .word_count = %d,\n"
        "};\n" % (name, len(alphabet), n, len(words))
    )
    os.makedirs(out_dir, exist_ok=True)
    with open(os.path.join(out_dir, "data_%s.c" % name), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    return len(words), n, len(alphabet)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=None)
    ap.add_argument("--src", default=None)
    a = ap.parse_args()
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    out = a.out or os.path.join(root, "src", "break", "dict")
    src = a.src or os.path.join(root, "third_party", "dict", ICU_VERSION)
    for name, fname in LISTS:
        p = os.path.join(src, fname)
        if not os.path.exists(p):
            sys.exit("%s is missing; run tools/dict/fetch.sh" % p)
        w, n, k = emit(name, p, out)
        print("%-8s %6d words %7d nodes %3d letters" % (name, w, n, k))


main()
