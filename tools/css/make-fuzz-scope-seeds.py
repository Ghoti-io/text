#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-3.0-only
#
# Copyright (C) 2026 Corey Pennycuff
#
# This file is part of Ghoti.io Text.
#
# Ghoti.io Text is free software: you can redistribute it and/or modify it
# under the terms of the GNU Lesser General Public License version 3 as
# published by the Free Software Foundation.
#
# Ghoti.io Text is distributed in the hope that it will be useful, but WITHOUT
# ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
# FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public License
# for more details.
#
# You should have received a copy of the GNU Lesser General Public License
"""Write the seed corpus of tests/fuzz/fuzz_cssom_scope.cpp into tests/fuzz/corpus/cssom-scope.

    tools/css/make-fuzz-scope-seeds.py [directory]

A seed is four header bytes (a flag whose bit 0 asks for one failed allocation, the allocation as two bytes, the operation it fails in) and a list of operations, six bytes each (the
operation, four arguments and a spare). The corpus is: each text of the harness's pool put into each of the three tree scopes and read; every pair of texts put into two scopes in each
order and read (the names two trees define, and the one a tree does not); the other operations (take out, replace, insert and delete a rule, disable, move) after two sheets of the inner scope that have been read; and
sequences from fixed generators in three mixes, short and long, with and without a failed allocation. Deterministic; the files are named for a hash of what they hold. Reproducers the
fuzzer finds are kept beside them as `reproducer-*.seed`.
"""
import hashlib
import os
import random
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "tests", "fuzz", "corpus", "cssom-scope")

OPS = 8


def pool_size(source, name):
    """The number of strings in `const char * const name[] = {...};` of the harness."""
    body = source[source.index("const char * const %s[] =" % name):]
    body = body[: body.index("};\n")]
    return len(re.findall(r'"(?:[^"\\]|\\.)*"', body))


def op(o, a=0, b=0, t=0, d=0):
    return bytes([o, a & 255, b & 255, t & 255, d & 255, 0])


def seed(ops, fault=0, fault_n=0, fault_op=0):
    return bytes([fault, fault_n & 255, fault_n >> 8, fault_op]) + b"".join(ops)


def main():
    source = open(os.path.join(ROOT, "tests", "fuzz", "fuzz_cssom_scope.cpp"), encoding="utf-8").read()
    texts, rules = pool_size(source, "kTexts"), pool_size(source, "kRules")
    seeds = set()
    # each text in the document's scope and in the inner shadow tree's, read (the middle tree's is reached by the pairs)
    for t in range(texts):
        for scope in (0, 2):
            seeds.add(seed([op(0, 0, scope, t), op(7)]))
    # every pair of texts in two scopes, in both orders, read: the names two trees define and the one a tree does not
    for t in range(texts):
        for u in range(texts):
            if (t * 7 + u) % 17 == 0:
                seeds.add(seed([op(0, 0, 0, t), op(0, 0, 2, u), op(7)]))
                seeds.add(seed([op(0, 0, 1, t), op(0, 0, 2, u), op(7)]))
            if (t * 5 + u) % 23 == 0:
                seeds.add(seed([op(0, 0, 2, t), op(0, 0, 1, u), op(0, 0, 0, t), op(7)]))
    # the other operations after two sheets
    for o in range(1, 7):
        for t in range(0, texts, 4):
            # two sheets in the inner shadow tree's scope (the one the rules' targets are in), read (so the document has an index to keep), the operation on the first and the second, read
            seeds.add(seed([op(0, 0, 2, t), op(0, 0, 2, (t + 5) % texts), op(7), op(o, 0, 1, t % rules), op(7), op(o, 1, 0, (t + 1) % rules), op(7)]))
    # sequences in three mixes
    mixes = [
        (0x5c09, [4, 2, 2, 2, 2, 1, 1, 2]),
        (0xe7a3, [2, 3, 3, 3, 3, 3, 3, 2]),
        (0x1d41, [3, 1, 1, 1, 1, 1, 1, 4]),
    ]
    for number, (rseed, weights) in enumerate(mixes):
        rng = random.Random(rseed)
        for length in [3, 8, 16]:
            for _ in range(2):
                ops = [op(rng.choices(range(OPS), weights)[0], rng.randrange(256), rng.randrange(256), rng.randrange(256)) for _ in range(length)]
                fault = rng.randrange(2) if number == 2 else 0
                seeds.add(seed(ops, fault, rng.randrange(3000), rng.randrange(length)))
    os.makedirs(OUT, exist_ok=True)
    for s in sorted(seeds):
        with open(os.path.join(OUT, "own-%s.seed" % hashlib.sha256(s).hexdigest()[:12]), "wb") as f:
            f.write(s)
    print("wrote %d seeds to %s" % (len(seeds), OUT))


main()
