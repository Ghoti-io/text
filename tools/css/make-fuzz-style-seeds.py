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
"""Write the seed corpus of tests/fuzz/fuzz_css_style.cpp into tests/fuzz/corpus/css-style.

    tools/css/make-fuzz-style-seeds.py [directory]

A seed is four option bytes and sections of text (see the harness): the parent's `style` attribute, the parent's presentation attributes, the child's
`style` attribute, the child's presentation attributes, the entries. The corpus is made of scenarios, one for each rule of the call (each attribute-only
spelling, the cascade between the sources, the sections that make a diagnostic, the limits), each written

  * as it is, with every attribute-only spelling and both attribute sources on,
  * with the small limits, as an HTML element (no presentation attributes), as a `circle`, with an environment that answers `env()`,
  * and with an allocation failed at a few places.

The files are named for what they hold and are deterministic. Reproducers the fuzzer finds are kept beside them as `reproducer-*.seed`.

Copyright 2026 by Corey Pennycuff
"""

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

SMALL, HTML, CIRCLE, ENV, INITIAL = 4, 8, 16, 32, 64   # INITIAL: an invalid presentation attribute is the initial value (bit 6 of o0)
ALL = 0x3F          # every spelling, both sources
ENTRIES_ONLY = 0

# (name, shape, parent style, parent attributes, child style, child attributes, entries, third element's style, its attributes)
# An entry line is `<specificity byte><selector byte>|declarations`: the selector byte is the layer (0 none, 1 `a`, 2 `b`, 3 `a.c`, by its low two bits), a scoped
# rule (bit 2) with a distance from the scoping root (bits 3 and 4) and a shadow-tree context (bit 7); a line `<byte>|declarations` is an unlayered, unscoped rule.
S = []


def scenario(name, shape=0, ps="", pa="", cs="", ca="", en="", gs="", ga=""):
    S.append((name, shape, ps, pa, cs, ca, en, gs, ga))


scenario("attribute", ca="stroke-width=2")
scenario("style-wins", cs="stroke-width: 5", ca="stroke-width=2")
scenario("important", cs="fill: red !important", ca="fill=blue")
scenario("rule-beats-hint", ca="stroke-width=2\nfill=red", en="0|stroke-width: 7px")
scenario("hint-beats-nothing", ca="opacity=0.5\nfont-size=12")
scenario("bad-attribute", 1, pa="fill=orange", ca="fill=12px\nstroke=nonsense\nstroke-width=wide")
scenario("bad-attribute-important", 1, pa="fill=orange\nstroke-width=4", ca="fill=red !important\nstroke-width=\nopacity=1 2")
scenario("unitless", ca="stroke-width=2\nfont-size=12\nletter-spacing=-1\nstroke-dasharray=4,5 6\nx=7\nwidth=8\nr=3\ncx=4")
scenario("geometry-elements", ca="cx=1\ncy=2\nr=3\nrx=4\nry=5\nwidth=6\nheight=7\nx=8\ny=9")
scenario("geometry-circle", ca="cx=1\ncy=2\nr=3\nrx=4")
scenario("transform", ca="transform=rotate(30 5 5) translate(1,2)")
scenario("transform-bad", ca="transform=rotate(1 2)\npatternTransform=scale(2)")
scenario("transform-css", ca="transform=translate(10px, 20px) rotate(30deg)")
scenario("transform-empty", ca="transform=   ")
scenario("path", ca="d=M0 0 L10 10 z")
scenario("path-quotes", ca="d=M0 0 \"q\" \\ x")
scenario("trim", ca="fill=  red  \nstroke=\tblue\t")
scenario("inherit", 1, pa="fill=green\nstroke-width=3", ca="fill=inherit\nstroke=initial\nstroke-width=unset")
scenario("current-color", 1, pa="color=purple", ca="fill=currentColor\nstroke=currentcolor")
scenario("em-rem", 1, pa="font-size=10", ca="font-size=2em\nstroke-width=1.5em\nletter-spacing=1rem")
scenario("percent", 1, pa="font-size=10", ca="font-size=150%\nword-spacing=10%")
scenario("calc", 1, ps="font-size: 10px", cs="stroke-width: calc(1em + 2px); word-spacing: calc(10% + 1em)")
scenario("custom-properties", cs="--a: 3px; --b: var(--a) 2px; stroke-width: var(--a); fill: var(--none, red)")
scenario("custom-in-attribute", 1, ps="--accent: teal", ca="fill=var(--accent)\nstroke-width=var(--w, 4)")
scenario("var-cycle", cs="--a: var(--b); --b: var(--a); stroke-width: var(--a, 4px)")
scenario("blowup", cs="--n0: lol; " + "; ".join("--n%d: var(--n%d) var(--n%d)" % (i, i - 1, i - 1) for i in range(1, 25)) + "; content: var(--n24)")
scenario("shorthand", cs="margin: 1px 2px; border: 1px solid red; font: italic bold 12px/1.5 serif")
scenario("logical", cs="margin-inline-start: 1px; margin-left: 2px; direction: rtl")
scenario("all", cs="all: initial; color: red")
scenario("revert", cs="color: red; stroke: revert", en="0|color: green")
scenario("unknown", cs="nonsense: 1; fill: red; -vendor-thing: 2")
scenario("invalid", cs="fill: 12; stroke-width: wide; opacity: 0.5")
scenario("bad-declaration-list", cs="fill red; ; : x; opacity: 0.5; }{ ; stroke: blue")
scenario("unsupported", cs="corner-top-left-shape: round")
scenario("entries", cs="fill: red", ca="fill=blue\nopacity=0.1", en="0|fill: green; stroke-width: 9px !important\n1|fill: blue\n2|fill: teal")
scenario("entries-specificity", en="0|fill: red\n1|fill: blue\n2|fill: green")
scenario("entries-invalid", en="0|fill: nonsense; bogus: 1\n1|opacity: 0.5")
scenario("entries-many", en="\n".join("%d|margin-left: %dpx" % (i % 10, i) for i in range(16)))
scenario("same-text-chain", 2, cs="font-size: 1.1em; fill: red", ca="stroke-width=2")
scenario("long-value", cs="--v: " + " ".join("w%d" % i for i in range(400)) + "; --w: var(--v) var(--v); content: var(--w)")
scenario("many-declarations", cs="; ".join("--c%d: %d" % (i, i) for i in range(60)))
scenario("many-same-property", cs="; ".join("margin-left: %dpx" % i for i in range(60)))
scenario("comments", cs="/**/fill/**/:/**/red/**/;/* x */ stroke: blue", ca="fill=/**/red")
scenario("newlines", cs="fill: red;\nstroke: blue;\n\nopacity: 0.5")
scenario("strings", cs="font-family: 'a\\a b'; content: 'x\\d y'; --s: 'q\\c r'")
scenario("urls", cs="fill: url(#a) red; cursor: url(a.png) 1 2, auto; clip-path: url(#c)")
scenario("paint-keywords", cs="fill: context-fill; stroke: context-stroke")
scenario("colors", cs="color: color-mix(in srgb, red, blue); fill: rgb(1 2 3 / 50%); stroke: #abc")
scenario("font", ca="font-family=serif, 'Times New Roman'\nfont-weight=bold\nfont-style=italic\nfont-variant=small-caps\nfont-stretch=condensed\nfont-size-adjust=0.5")
scenario("text", ca="text-decoration=underline\ntext-anchor=middle\nwriting-mode=vertical-rl\ndirection=rtl\nunicode-bidi=embed\nwhite-space=pre\ntext-overflow=ellipsis")
scenario("markers", ca="marker-start=url(#m)\nmarker-mid=none\nmarker-end=url(#m)\npaint-order=stroke fill\nvector-effect=non-scaling-stroke")
scenario("dash", ca="stroke-dasharray=1 2 3\nstroke-dashoffset=-2\nstroke-linecap=round\nstroke-linejoin=bevel\nstroke-miterlimit=2")
scenario("filter-mask", ca="filter=blur(2px)\nmask=url(#m)\nmask-type=alpha\nclip-rule=evenodd\nfill-rule=evenodd\nopacity=2")
scenario("display-overflow", ca="display=none\noverflow=hidden\nvisibility=hidden\npointer-events=none")
scenario("unitless-functions", ca="filter=drop-shadow(blue 4 5 6)\nclip-path=circle(10 at 5 5)\nmask=url(#m) 5 5")
scenario("unitless-functions-mixed", ca="filter=drop-shadow(4px 5 6px) drop-shadow(red calc(1px) 2)")
scenario("unitless-functions-refused", ca="filter=drop-shadow(blue 4 5 6 7)\nclip-path=circle(calc(10))")
scenario("unitless-functions-blur", ca="filter=blur(4)")
scenario("unitless-angles", ca="filter=hue-rotate(45) blur(2)\nclip-path=polygon(0 0, 1 1, 0 1)")
scenario("transform-syntax-only", ca="transform=translate(10px)\npatternTransform=rotate(45deg)\ngradientTransform=translate(5.) scale(1e39)")
scenario("unitless-functions-style", cs="filter: drop-shadow(blue 4 5 6); clip-path: inset(1 2)", ca="filter=drop-shadow(4 5)")
scenario("transform-origin", ca="transform-origin=10 20\nbaseline-shift=sub\nalignment-baseline=middle\ndominant-baseline=hanging")
scenario("lighting", ca="flood-color=red\nflood-opacity=0.5\nlighting-color=blue\nstop-color=green\nstop-opacity=0.2\ncolor-interpolation=linearRGB")

# the layers, the proximity of an @scope and a context, and a third element below the second
scenario("entries-layers", en="0\x01|fill: red\n0\x02|fill: blue\n0\x03|fill: green\n1\x00|fill: teal")
scenario("entries-layers-important", en="0\x01|fill: red !important\n0\x02|fill: blue !important\n0\x00|fill: green !important")
scenario("entries-scope-proximity", en="0\x04|fill: red\n0\x0c|fill: blue\n0\x14|fill: green\n0\x1c|fill: teal\n0\x00|fill: pink")
scenario("entries-scope-and-layers", en="0\x05|fill: red\n0\x0e|fill: blue\n1\x04|fill: green\n0\x03|fill: teal")
scenario("entries-context", en="0\u00c2|fill: red\n0\x01|fill: blue\n1\u00c1|fill: green")
scenario("third-element", cs="font-size: 10px; fill: red", gs="fill: inherit; font-size: 2em; stroke-width: 1em", ga="opacity=0.5\nstroke=blue")
scenario("third-element-inherits", 1, ps="--a: 4px; stroke-width: var(--a)", cs="--b: 2px", gs="stroke-width: calc(var(--a) + var(--b))", ga="fill=currentColor")
scenario("third-element-entries", cs="fill: red", ga="fill=blue", en="0\x01|stroke: red\n0\x02|stroke: green")

# a declaration whose functions are replaced and which then comes to a rolling keyword is rolled back and the element computed again (css_style.c, style_compute_pass)
scenario("entries-revert-layer-fallback", en="0\x01|--v: 4px; fill: red; stroke-width: var(--v)\n0\x02|fill: var(--nope, revert-layer); stroke-width: var(--nope, revert-layer); --v: var(--nope, revert-layer)")
scenario("entries-revert-rule-fallback", en="0|fill: red; --v: 4px\n1|fill: var(--nope, revert-rule); stroke-width: var(--v, revert-rule)\n2|fill: var(--nope, revert-rule); --v: var(--nope, revert-rule)")
scenario("entries-revert-chain", en="0\x01|fill: red\n0\x02|fill: var(--a, revert-layer)\n0\x03|fill: var(--b, revert-layer)\n0\x04|fill: var(--c, revert-layer)")

FAULTS = (1, 2, 3, 5, 9, 17, 33, 65)


def seed(o0, o1, o3, parts):
    text = "\n---\n".join(parts)
    return bytes([o0, o1, o3 >> 8, o3 & 255]) + text.encode("utf-8")


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "tests", "fuzz", "corpus", "css-style")
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):
        if f.endswith(".seed") and not f.startswith("reproducer-"):
            os.remove(os.path.join(out, f))
    n = 0

    def put(name, data):
        nonlocal n
        with open(os.path.join(out, name + ".seed"), "wb") as fh:
            fh.write(data)
        n += 1

    for name, shape, ps, pa, cs, ca, en, gs, ga in S:
        parts = [ps, pa, cs, ca, en, gs, ga]
        put(name, seed(shape, ALL, 0, parts))
        put(name + "-small", seed(shape | SMALL, ALL, 0, parts))
        put(name + "-html", seed(shape | HTML, ALL, 0, parts))
        put(name + "-circle", seed(shape | CIRCLE, ALL, 0, parts))
        put(name + "-env", seed(shape | ENV, ALL, 0, parts))
        put(name + "-initial", seed(shape | INITIAL, ALL, 0, parts))
        put(name + "-plain", seed(shape, 0x38, 0, parts))   # the spellings off: attributes are declarations
        put(name + "-style-only", seed(shape, 0x28, 0, parts))
        put(name + "-attributes-only", seed(shape, 0x1F, 0, parts))
        put(name + "-entries-only", seed(shape, 0, 0, parts))
        for fault in FAULTS:
            put("%s-oom-%02d" % (name, fault), seed(shape | (ENV if fault % 2 else 0), ALL, fault, parts))
    # the seeds the planted defects of tools/css/plant-fuzz.py (STYLE_PLANTS) are found by
    put("own-attribute-red", seed(0, ALL, 0, ["", "", "", "fill=red", ""]))
    put("own-entries-equal-specificity", seed(0, ALL, 0, ["", "", "", "", "0|fill: red\n3|fill: blue"]))
    put("own-diagnostic-leak", seed(0, ALL, 255, ["", "", "bogus: 1; fill: red", "stroke=nonsense", ""]))
    put("own-empty", seed(0, ALL, 0, ["", "", "", "", ""]))
    put("own-no-sections", bytes([0, ALL, 0, 0]))
    put("own-big-fault", seed(1, ALL, 255, ["fill: red", "", "stroke-width: 2px", "", ""]))
    # the animated element (bit 6 of o1): the keyframes a, b, c and d of the harness, a clock that gives every effect a time (bit 7 leaves the odd ones without)
    ANIM, UNTIMED_ODD = 0x40, 0x80
    for name, decl in (("anim-color-length", "animation: a 2s linear"), ("anim-steps-opacity", "animation: b 2s linear -1s paused"),
                       ("anim-composite-add", "animation: c 2s ease-in-out 1s 2 alternate"), ("anim-revert-shadow", "animation: d 3s cubic-bezier(0.1, 0.7, 1, 0.1)"),
                       ("anim-two-effects", "animation: a 1s, b 2s -1s, c 3s, none 1s, d 2s"), ("anim-composition-list", "animation: a 2s, c 2s; animation-composition: add, accumulate"),
                       ("anim-unknown-name", "animation: nope 2s; --x: 9"), ("anim-fill-and-delay", "animation: a 2s 5s both; animation-delay: -5s, 1s"),
                       # a scroll or view timeline and an attachment range (Scroll-driven Animations 1): the harness is the host that measures them
                       ("anim-scroll-timeline", "animation: a 2s linear both; animation-timeline: scroll(root y)"),
                       ("anim-view-timeline-range", "animation: b linear both; animation-timeline: view(inline 1px 10%); animation-range: entry 10% exit 90%"),
                       ("anim-timelines-list", "animation: a 1s, b 2s 1s, c, d 1s; animation-timeline: --t, none, scroll(), view(auto 5px); animation-range-start: normal, 20%, cover, contain calc(10% + 5px)"),
                       ("anim-timeline-none", "animation: c 3s 1s 2 alternate; animation-timeline: none"),
                       # keyframes attached to named ranges (`e` of the harness): on a view timeline they are placed, on a scroll or the document timeline ignored
                       ("anim-named-range-view", "animation: e linear both; animation-timeline: view(); animation-range: contain 10% cover 80%"),
                       ("anim-named-range-scroll", "animation: e 2s linear both; animation-timeline: scroll()"),
                       ("anim-named-range-document", "animation: e 2s linear both"),
                       ("anim-named-range-mixed", "animation: e 1s, a 1s, e 2s 1s 2; animation-timeline: view(), scroll(), view(inline)")):
        put(name, seed(0, ALL | ANIM, 0, ["", "", decl, "", ""]))
        put(name + "-untimed", seed(0, ALL | ANIM | UNTIMED_ODD, 0, ["", "", decl, "", ""]))
        put(name + "-parent", seed(1, ALL | ANIM, 0, [decl, "", "color: green; width: 5px", "", ""]))
    put("anim-entries", seed(0, ALL | ANIM, 0, ["", "", "", "", "0|animation-name: c, a; animation-duration: 3s; animation-timing-function: linear\n3|animation-composition: add"]))
    for fault in range(1, 1960, 19):   # an animated computation of three effects allocates 1,946 times (o2 is the high byte of the one to fail): every 19th, 103 seeds
        put("anim-oom-%04d" % fault, seed(0, ALL | ANIM | (UNTIMED_ODD if fault % 2 else 0), fault, ["", "", "animation: a 1s, d 2s linear, c 2s", "", ""]))
    print("%d seeds in %s" % (n, out))


if __name__ == "__main__":
    main()
