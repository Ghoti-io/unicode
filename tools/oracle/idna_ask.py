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
"""Print python-idna's own tables, for idna_diff.py to read.

Runs inside the pinned image. One record on a line, ranges with both ends in:

    V <package> <version of its tables>
    C <lo> <hi> <PVALID, CONTEXTJ or CONTEXTO>
    U <lo> <hi> <mapped or ignored> <codepoint>...
"""

import idna
import idna.idnadata
import idna.uts46data


def mapping_rows():
    """(first codepoint, status, replacement) in order."""
    data = idna.uts46data
    if hasattr(data, "uts46_starts"):
        for start, status, target in zip(
                data.uts46_starts, data.uts46_statuses,
                data.uts46_replacements):
            yield start, chr(status), target or ""
    else:
        for row in data.uts46data:
            yield row[0], row[1], (row[2] if len(row) > 2 else "") or ""


print("V", idna.__version__, idna.idnadata.__version__)
for name, ranges in idna.idnadata.codepoint_classes.items():
    for packed in ranges:
        print("C %X %X %s" % (packed >> 32, (packed & 0xFFFFFFFF) - 1, name))
rows = list(mapping_rows())
for index, (start, status, target) in enumerate(rows):
    if status in "MI":
        end = rows[index + 1][0] - 1 if index + 1 < len(rows) else start
        print("U %X %X %s%s" % (
            start, end, "mapped" if status == "M" else "ignored",
            "".join(" %X" % ord(c) for c in target)))
