# The collation table format, version 1

A collation table is a range of bytes that `guni_collation_table_open()`
(`<ghoti.io/unicode/collation.h>`) checks and reads in place. It gives each
character, and each contraction of characters, its collation elements. This
library ships none: whoever has the data generates the bytes, and this document
is what a generator is written from.

A **root** table is complete by itself. A **tailoring** holds only what differs
from one particular root table and is opened on top of it.

All integers are little-endian. Nothing is aligned, and nothing is a pointer,
so the bytes may be a constant array, a mapped file, or a part of a larger one.

## Header

120 bytes.

| Offset | Type | Contents |
| --- | --- | --- |
| 0 | 8 bytes | `GUNICOLL` in ASCII |
| 8 | u32 | Format version: 1 |
| 12 | u32 | Size of the whole table in bytes |
| 16 | u32 | Unicode version, as `guni_ucd_version_number()` gives it |
| 20 | u32 | 0 for a root table, 1 for a tailoring |
| 24 | u64 | Identity: any value, not 0, that changes when the contents do |
| 32 | u64 | A tailoring: the identity of its base. A root: 0 |
| 40 | u8 | Default strength, 1 to 5 as in `GUNI_CollationStrength` |
| 41 | u8 | Default alternate, 0 to 1 |
| 42 | u8 | Default max variable, 0 to 3 |
| 43 | u8 | Default case first, 0 to 2 |
| 44 | u8 | Default case level, 0 or 1 |
| 45 | u8 | Default backward secondary, 0 or 1 |
| 46 | u8 | Default numeric, 0 or 1 |
| 47 | u8 | 0 |
| 48 | u32 | First of the 256 primary weights of numbers; 0 in a tailoring |
| 52 | u32 | 0 |
| 56 | 8 × (u32, u32) | The offset and the number of elements of each section |

The version is one number and has no compatible revisions: a reader refuses any
other. The Unicode version has to be the library's own, because the text is
decomposed by the library's data and the table describes decomposed characters.

The sections, in this order in the file and without overlapping:

| # | Section | Element | Holds |
| --- | --- | --- | --- |
| 0 | Stage 1 | u16 | 272 block numbers in stage 2, one per 4096 codepoints |
| 1 | Stage 2 | u16 | Blocks of 64 block numbers in stage 3 |
| 2 | Stage 3 | u32 | Blocks of 64 values |
| 3 | Elements | u64 | Collation elements |
| 4 | Nodes | 16 bytes | Contexts: contractions and prefixes |
| 5 | Implicit | 16 bytes | Weights of characters with no value; none in a tailoring |
| 6 | Groups | 12 bytes | What can be reordered; none in a tailoring |
| 7 | Reorder | u32 | The table's own reordering, codes as `reorder` takes them |

## Values

The value of codepoint `c` is
`stage3[64 * stage2[64 * stage1[c >> 12] + ((c >> 6) & 63)] + (c & 63)]`.

Bits 0 to 2 are the tag, bit 3 is the *unsafe* mark, and bits 4 to 31 the
operand.

| Tag | Name | Operand | Means |
| --- | --- | --- | --- |
| 0 | inherit | 0 | In a root: the implicit weight. In a tailoring: what the base says |
| 1 | primary | primary / 16 | One element with common lower weights |
| 2 | elements | index << 5, count 0 to 31 | That many elements; none is completely ignorable |
| 3 | contraction | node | A tree of what may follow |
| 4 | prefix | node | A tree of what may precede |
| 5 | separator | 0 | One element with the weight 1 on every level; for U+FFFE only |
| 6 | none | 0 | In a node only: no mapping ends here |

Only characters that are their own NFD form are looked up; a value for any
other is never read. A Hangul syllable is looked up as its jamo.

**Unsafe** says that a comparison must not start at this character, because
what comes before it can matter: it is not the first character of some
contraction, or its value is a prefix tree, or it is in a prefix and not the
first character there. Characters with a combining class need no mark, and
decimal digits need none for numeric ordering; the library sees to those. A
tailoring marks what its own contexts need, and the base's marks stay.

## Collation elements

| Bits | Contents |
| --- | --- |
| 32 to 63 | Primary weight |
| 16 to 31 | Secondary weight |
| 14 to 15 | Case: 0 lower or none, 1 mixed, 2 upper |
| 2 to 13 | Tertiary weight |
| 0 to 1 | Quaternary weight, for a `<<<<` rule |

A weight of 0 is ignorable at its level, and 1 is the separator's. The common
secondary weight is `0x0800` and the common tertiary weight `0x100`: the ones
the *primary* tag and implicit weights stand for.

* A non-zero weight needs a non-zero weight at every level below it, except
  that the quaternary is optional. A tertiary weight of 0 has case 0.
* Every secondary weight of an element without a primary is greater than every
  one of an element with a primary, and every tertiary weight of an element
  without a secondary is greater than every one of an element with a secondary
  (UTS #10 WF2). For a tailoring this holds over it and its base together.

A generator leaves gaps between weights, so that a tailoring can place
characters between any two without changing the base.

## Contexts

A node is 16 bytes:

| Offset | Type | Contents |
| --- | --- | --- |
| 0 | u32 | The codepoint |
| 4 | u32 | Value |
| 8 | u32 | Index of the first child |
| 12 | u16 | Number of children |
| 14 | u8 | Depth: the root of a tree is 1 |
| 15 | u8 | 0 in a contraction tree, 1 in a prefix tree |

The children of a node are consecutive, come after it, have the same kind and
one more depth, and are in ascending order of codepoint. The root's codepoint
is the character that led to it.

A **contraction tree** is at most 32 deep. Its values are tags 0, 1, 2, and 6.
The root's value is the character's own; a child's is that of the sequence of
characters down to it. Tag 0 here is the implicit weight of the first
character.

A **prefix tree** is at most 9 deep: 8 characters before the one looked up,
nearest first. Its values are tags 0, 1, 2, 3, and 6. The root's value is for
no prefix at all, and is not 6. The deepest node that matches decides; when its
value is a contraction tree in which nothing matches, not even the root, the
next shorter prefix is tried.

A contraction tree reached from stage 3 or from the root of a prefix tree
answers for its first character alone, so its root's value is not 6.

Matching is as UTS #10 section 3.4 (S2.1) and UTS #35 Part 5
("Context-Sensitive Mappings") have it: the longest contiguous match, extended
by unblocked marks one at a time. Every character of a context is its own NFD
form, and none is a surrogate, U+FFFD, U+FFFE, or U+FFFF. Marks that are
adjacent in a context are in canonical order. The first character of a prefix
has the combining class 0, and no two marks are adjacent in a prefix.

A tailoring that has contexts for a character lists all of them, with those of
the base it keeps: contexts are not merged with the base's. Its values cannot
refer to the base's elements either; it carries copies.

## Implicit weights

Each entry is four u32: first codepoint, last codepoint, primary, step. The
primary of `c` is `primary + (c - first) * step`, in one element with common
lower weights. The entries cover 0 to 0x10FFFF in order, without a gap; the
step is not 0 and no weight is less than 16 or overflows.

Surrogates are weighted by the entries that cover them, so an unpaired one
sorts as whatever its entry says; UTS #10 section 10.1.1 suggests an unassigned
character.

## Groups

Each entry is three u32: code, first primary, limit. The first five are the
codes 1 to 5 of `collation.h` - space, punctuation, symbol, currency, digit -
in that order, and the others are scripts. The last may have the code 6, for
unassigned characters: nothing names it, and it stays after the other scripts
that a reordering does not name. Each begins where the one before it
ends, or has the same range as the one before it, when two codes are one group
(Hira and Kana). There are at most 256.

Variable characters are those with a primary from the first group's start up to
the limit of the group `max_variable` names. The weights of numbers are inside
the digit group. A primary outside every group is never moved; U+FFFD and U+FFFF
belong after the last group.

## What is checked

`guni_collation_table_open()` checks every rule above that a comparison relies
on, before anything is read through the table: all offsets, counts and indices,
the shape of every tree, the weights of every element, the marks that contexts
need, and the coverage of the implicit weights. A table that fails is refused
and never partly used.

It does not check UTS #10's well-formedness condition 5, which the DUCET itself
does not meet; a table that breaks it is matched as the algorithm says. It does
not check that an unread value is meaningful, or that the order is a sensible
one.
