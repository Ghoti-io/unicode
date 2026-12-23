#!/usr/bin/env python3
"""Generate the two tables of src/idna/ from the pinned Unicode data.

UTS #46's status and mapping come from IdnaMappingTable.txt, which is published
with each version of the Unicode Character Database. The property of RFC 5892
is derived: section 2 defines it as an algorithm over UCD properties, and
derive() is that algorithm in the RFC's order.

The output is committed, and "make check-ucd-tables" fails when it is not what
this script writes. It is emitted from sorted input with no timestamps.

Usage:
    tools/ucd/gen_idna.py [--ucd DIR] [--out DIR]

Copyright 2026 by Corey Pennycuff
"""

import argparse
import collections
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_tables import LICENSE_NOTICE, MAX_CODEPOINT, open_out

PVALID, CONTEXTJ, CONTEXTO, DISALLOWED = (
    "GUNI_IDNA2008_PVALID", "GUNI_IDNA2008_CONTEXTJ", "GUNI_IDNA2008_CONTEXTO",
    "GUNI_IDNA2008_DISALLOWED")

# RFC 5892 section 2.6. The exceptions are written into the RFC rather than
# derived from anything, so they are written here the same way.
EXCEPTIONS = {
    0x00DF: PVALID,   # LATIN SMALL LETTER SHARP S
    0x03C2: PVALID,   # GREEK SMALL LETTER FINAL SIGMA
    0x06FD: PVALID,   # ARABIC SIGN SINDHI AMPERSAND
    0x06FE: PVALID,   # ARABIC SIGN SINDHI POSTPOSITION MEN
    0x0F0B: PVALID,   # TIBETAN MARK INTERSYLLABIC TSHEG
    0x3007: PVALID,   # IDEOGRAPHIC NUMBER ZERO
    0x00B7: CONTEXTO, # MIDDLE DOT
    0x0375: CONTEXTO, # GREEK LOWER NUMERAL SIGN (KERAIA)
    0x05F3: CONTEXTO, # HEBREW PUNCTUATION GERESH
    0x05F4: CONTEXTO, # HEBREW PUNCTUATION GERSHAYIM
    0x30FB: CONTEXTO, # KATAKANA MIDDLE DOT
    0x0660: CONTEXTO, # ARABIC-INDIC DIGIT ZERO
    0x0661: CONTEXTO,
    0x0662: CONTEXTO,
    0x0663: CONTEXTO,
    0x0664: CONTEXTO,
    0x0665: CONTEXTO,
    0x0666: CONTEXTO,
    0x0667: CONTEXTO,
    0x0668: CONTEXTO,
    0x0669: CONTEXTO, # ARABIC-INDIC DIGIT NINE
    0x06F0: CONTEXTO, # EXTENDED ARABIC-INDIC DIGIT ZERO
    0x06F1: CONTEXTO,
    0x06F2: CONTEXTO,
    0x06F3: CONTEXTO,
    0x06F4: CONTEXTO,
    0x06F5: CONTEXTO,
    0x06F6: CONTEXTO,
    0x06F7: CONTEXTO,
    0x06F8: CONTEXTO,
    0x06F9: CONTEXTO, # EXTENDED ARABIC-INDIC DIGIT NINE
    0x0640: DISALLOWED, # ARABIC TATWEEL
    0x07FA: DISALLOWED, # NKO LAJANYALAN
    0x302E: DISALLOWED, # HANGUL SINGLE DOT TONE MARK
    0x302F: DISALLOWED, # HANGUL DOUBLE DOT TONE MARK
    0x3031: DISALLOWED, # VERTICAL KANA REPEAT MARK
    0x3032: DISALLOWED,
    0x3033: DISALLOWED,
    0x3034: DISALLOWED,
    0x3035: DISALLOWED, # VERTICAL KANA REPEAT MARK LOWER HALF
    0x303B: DISALLOWED, # VERTICAL IDEOGRAPHIC ITERATION MARK
}

# The RFC's own counts, against a slip in copying the list.
assert collections.Counter(EXCEPTIONS.values()) == {
    PVALID: 6, CONTEXTO: 25, DISALLOWED: 10}

# RFC 5892 section 2.11. Named by block rather than by codepoint, because
# that is how the rule is written.
IGNORABLE_BLOCK_NAMES = {
    "Combining Diacritical Marks for Symbols",
    "Musical Symbols",
    "Ancient Greek Musical Notation",
}


def parse_ranges(path):
    """Read a UCD file into {value: set of codepoints}."""
    out = {}
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            fields = [f.strip() for f in line.split("#", 1)[0].split(";")]
            if len(fields) < 2:
                continue
            lo, _, hi = fields[0].partition("..")
            out.setdefault(fields[1], set()).update(
                range(int(lo, 16), int(hi or lo, 16) + 1))
    return out


def derive(ucd):
    """{codepoint: property} by RFC 5892 section 2, disallowed ones left out.

    The order of the tests is the RFC's and matters: the exceptions first, LDH
    before the unstable characters, those before the letters.
    """
    def read(name):
        return parse_ranges(os.path.join(ucd, name))

    def wanted(values, name):
        # A property that moved to another file reads as an empty set, and the
        # table would only be quietly wrong.
        if not values.get(name):
            sys.exit("gen_idna.py: %s is empty: the UCD layout moved" % name)
        return values[name]

    category = read("DerivedGeneralCategory.txt")
    props = read("PropList.txt")
    hangul = read("HangulSyllableType.txt")
    blocks = read("Blocks.txt")

    letter_digits = set()
    for value in ("Ll", "Lu", "Lo", "Nd", "Lm", "Mn", "Mc"):
        letter_digits |= wanted(category, value)
    unassigned = wanted(category, "Cn")
    unstable = wanted(read("DerivedNormalizationProps.txt"),
                      "Changes_When_NFKC_Casefolded")
    join_control = wanted(props, "Join_Control")
    refused = (wanted(read("DerivedCoreProperties.txt"),
                      "Default_Ignorable_Code_Point")
               | wanted(props, "White_Space")
               | wanted(props, "Noncharacter_Code_Point"))
    for name in IGNORABLE_BLOCK_NAMES:
        refused |= wanted(blocks, name)
    for value in ("L", "V", "T"):
        refused |= wanted(hangul, value)
    ldh = {ord(c) for c in "abcdefghijklmnopqrstuvwxyz0123456789-"}

    out = {}
    for cp in range(MAX_CODEPOINT + 1):
        if cp in EXCEPTIONS:
            value = EXCEPTIONS[cp]
        elif cp in unassigned:
            value = DISALLOWED
        elif cp in ldh:
            value = PVALID
        elif cp in join_control:
            value = CONTEXTJ
        elif cp in unstable or cp in refused:
            value = DISALLOWED
        else:
            value = PVALID if cp in letter_digits else DISALLOWED
        if value != DISALLOWED:
            out[cp] = value
    return out


def read_mapping(path):
    """{codepoint: (status, replacement)}, the valid ones left out."""
    out = {}
    seen = 0
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            fields = [f.strip() for f in line.split("#", 1)[0].split(";")]
            if len(fields) < 2:
                continue
            lo, _, hi = fields[0].partition("..")
            lo, hi = int(lo, 16), int(hi or lo, 16)
            if lo != seen:
                sys.exit("gen_idna.py: %04X does not follow %04X" % (lo, seen))
            seen = hi + 1
            status = fields[1]
            target = ()
            if status == "mapped":
                target = tuple(int(x, 16) for x in fields[2].split())
            elif status not in ("valid", "deviation", "ignored", "disallowed"):
                sys.exit("gen_idna.py: unknown status %s" % status)
            if (status == "mapped") != bool(target):
                sys.exit("gen_idna.py: %04X: status and mapping differ" % lo)
            if status in ("valid", "deviation"):
                continue
            for cp in range(lo, hi + 1):
                out[cp] = (status, target)
    if seen != MAX_CODEPOINT + 1:
        sys.exit("gen_idna.py: the mapping table ends at %04X" % seen)
    # UTS #46 section 2.3: these three are separators because they map to one.
    for stop in (0x3002, 0xFF0E, 0xFF61):
        if out.get(stop) != ("mapped", (0x2E,)):
            sys.exit("gen_idna.py: U+%04X does not map to a full stop" % stop)
    return out


def runs(values, joins):
    """[(lo, hi, value)], neighbors merged when equal and `joins(value)`."""
    out = []
    for cp in sorted(values):
        value = values[cp]
        if out and out[-1][1] == cp - 1 and out[-1][2] == value \
                and joins(value):
            out[-1] = (out[-1][0], cp, value)
        else:
            out.append((cp, cp, value))
    return out


def emit(out, opening, pieces):
    out.write(opening + " = {\n")
    line = " "
    for piece in pieces:
        if len(line) + len(piece) + 2 > 80:
            out.write(line + "\n")
            line = " "
        line += " " + piece + ","
    out.write(line + "\n};\n\n")


def emit_ranges(out, name, comment, rows):
    out.write("/* %s */\n" % comment)
    emit(out, "const GuniIdnaRange guni_%s_ranges[]" % name,
         ["{0x%04X, 0x%04X, %d, %d, %s}" % row for row in rows])
    out.write("const size_t guni_%s_range_count =\n"
              "    sizeof(guni_%s_ranges) / sizeof(guni_%s_ranges[0]);\n"
              % (name, name, name))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.dirname(os.path.dirname(here))
    with open(os.path.join(here, "UCD_VERSION"), encoding="utf-8") as handle:
        version = handle.read().strip()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument(
        "--ucd", default=os.path.join(root, "third_party", "ucd", version))
    parser.add_argument("--out", default=root)
    args = parser.parse_args()

    derived = derive(args.ucd)
    mapping = read_mapping(os.path.join(args.ucd, "IdnaMappingTable.txt"))

    pool = []
    offsets = {(): 0}
    rows = []
    for lo, hi, (status, target) in runs(
            mapping, lambda value: value[0] != "mapped"):
        if target not in offsets:
            offsets[target] = len(pool)
            pool.extend(target)
        rows.append((lo, hi, offsets[target], len(target),
                     "GUNI_UTS46_" + status.upper()))
    if len(pool) > 0xFFFF:
        sys.exit("gen_idna.py: the pool outgrew its 16-bit offsets")

    with open_out(args.out, "src/idna/tables/idna_tables.c") as out:
        out.write(LICENSE_NOTICE)
        out.write("""
/*
 * GENERATED FILE - DO NOT EDIT.
 *
 * Written by tools/ucd/gen_idna.py from the Unicode Character Database
 * version %s and its IdnaMappingTable.txt. Regenerate with
 * "make gen-ucd-tables"; "make check-ucd-tables" fails if this file and the
 * generator disagree.
 */

#include "idna_tables.h"

""" % version)
        emit_ranges(out, "idna2008", "RFC 5892's derived property.",
                    [(lo, hi, 0, 0, value) for lo, hi, value
                     in runs(derived, lambda value: True)])
        out.write("\n")
        emit_ranges(out, "uts46", "UTS #46's status, where it is not valid.",
                    rows)
        out.write("\n/* What the mapped characters become. */\n")
        emit(out, "const uint32_t guni_uts46_pool[]",
             ["0x%04X" % cp for cp in pool])
    sys.stderr.write("idna: %d codepoints allowed, %d mapping ranges, %d in the "
                     "pool\n" % (len(derived), len(rows), len(pool)))


if __name__ == "__main__":
    main()
