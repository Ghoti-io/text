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
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
"""The table of the property-specific reification rules of CSS Typed OM (src/css/typed_reify_rules.h).

    gen-typed-reify.py            write src/css/typed_reify_rules.h
    gen-typed-reify.py --check    verify the committed file is what the pinned draft makes, and that every rule was understood
    gen-typed-reify.py --controls show --check fail (a hand edit of the file, a rule that is not understood)

The draft's section "Property-specific Rules" says, for every property of CSS, how its value is reified, in a list of 36 distinct bodies of a few sentences each ("If the value is `auto`,
reify an identifier from the value and return the result. Otherwise, reify a numeric value ..."). Each body is a short list of steps; a step is a test of the value (a keyword list, a
`<length>`, a `<percentage>`, ...) and an action (reify an identifier, a numeric value, an image, ... or as a CSSStyleValue). This script reads the draft (third_party/css/drafts/css-typed-om-1.bs,
pinned by tools/css/HOUDINI_SHA256) and writes the steps as a table the library reads; "Same as 'x'" resolves to the steps of x. A sentence it does not understand is an error, not a skipped rule.

The six last properties of the draft's list (will-change, word-spacing, writing-mode, x, y, z-index) have no body in the pinned text; EXTRA below gives them the rule Chromium 156 answers (probed
for the stage; Firefox 158 has no Typed OM): z-index and word-spacing: a keyword, else a numeric value; x and y: a numeric value; writing-mode: an identifier; will-change: `auto` an identifier,
else a CSSStyleValue.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
DRAFT = os.path.join(ROOT, "third_party", "css", "drafts", "css-typed-om-1.bs")
OUT = os.environ.get("GTEXT_TYPED_REIFY_OUT") or os.path.join(ROOT, "src", "css", "typed_reify_rules.h")
DRY = False   # --draft: read another draft and write nothing

TESTS = ["ALWAYS", "KEYWORDS", "LENGTH", "LENGTH_OR_PERCENTAGE", "PERCENTAGE", "NUMBER", "ANGLE", "SELF_POSITION", "SIZE_KEYWORD", "URL_FUNCTION", "SINGLE_KEYWORD", "SINGLE_OR_REPEATED_KEYWORD",
         "REPEAT_NO_REPEAT", "NO_REPEAT_REPEAT", "BASELINE"]
ACTIONS = ["IDENT", "IDENT_LITERAL", "NUMERIC", "STYLE_VALUE", "IMAGE", "URL", "POSITION"]

# properties the pinned text gives no body: what Chromium 156 answers
EXTRA = {
    "z-index": [("KEYWORDS", "auto", "IDENT", ""), ("ALWAYS", "", "NUMERIC", "")],
    "word-spacing": [("KEYWORDS", "normal", "IDENT", ""), ("ALWAYS", "", "NUMERIC", "")],
    "x": [("ALWAYS", "", "NUMERIC", "")],
    "y": [("ALWAYS", "", "NUMERIC", "")],
    "writing-mode": [("ALWAYS", "", "IDENT", "")],
    "will-change": [("KEYWORDS", "auto", "IDENT", ""), ("ALWAYS", "", "STYLE_VALUE", "")],
}

# properties the pinned properties/ pages read differently from the draft's list, which is older than the change that made them shorthands (Chromium 156 answers as the pages do):
# vertical-align is a shorthand of `first | last`, alignment-baseline and baseline-shift since CSS Inline 3, so its value is a CSSStyleValue as a shorthand's is (vertical-align.html);
# animation-delay is a shorthand of animation-delay-start and -end since CSS Animations 2, and the page (animation-delay.html) reads <time> values of it as it does of a longhand.
# font-variant-alternates is a shorthand since CSS Fonts 5 and its keyword `normal` is a keyword on the page; transition-property names properties, which no class holds (the page reads `width`, a list and `all`
# as the base CSSStyleValue and `none` as a keyword).
OVERRIDE = {
    "box-shadow": [("KEYWORDS", "none", "IDENT", ""), ("ALWAYS", "", "STYLE_VALUE", "")],   # a shorthand since CSS Borders 4; the page reads `none` as a keyword
    "text-decoration-skip": [("SINGLE_KEYWORD", "", "IDENT", ""), ("ALWAYS", "", "STYLE_VALUE", "")],   # a shorthand since CSS Text Decoration 4; the page reads its keywords as keywords
    "overflow-clip-margin": [("SINGLE_KEYWORD", "", "IDENT", ""), ("LENGTH", "", "NUMERIC", ""), ("ALWAYS", "", "STYLE_VALUE", "")],   # a shorthand since CSS Overflow 4
    "vertical-align": [("ALWAYS", "", "STYLE_VALUE", "")],
    "animation-delay": [("ALWAYS", "", "NUMERIC", "")],
    "font-variant-alternates": [("SINGLE_KEYWORD", "", "IDENT", ""), ("ALWAYS", "", "STYLE_VALUE", "")],
    "transition-property": [("KEYWORDS", "none", "IDENT", ""), ("ALWAYS", "", "STYLE_VALUE", "")],
}


def clean(t):
    t = re.sub(r"\{\{CSSStyleValue\}\}", "CSSStyleValue", t)
    t = re.sub(r"\[=([^=\]]*)=\]", r"\1", t)
    return re.sub(r"\s+", " ", t).strip()


def read_bodies(lines):
    """[(properties, body text)]: the heads that have no body of their own share the next one."""
    entries = []
    cur = None
    for l in lines:
        if l.startswith(": "):
            if cur:
                entries.append(cur)
            cur = [re.sub(r"<[^>]+>", "", l[2:]).strip(), []]
        elif cur is not None:
            cur[1].append(l)
    if cur:
        entries.append(cur)
    out = []
    pending = []
    for head, body in entries:
        pending.append(head)
        b = " ".join(x.strip() for x in body).strip()
        b = re.sub(r"^(::\s*)+", "", b).strip()
        if b and not b.startswith("</dl>"):
            out.append((pending, clean(b)))
            pending = []
    return out, pending


def parse_action(text):
    t = text.strip().rstrip(".")
    # the draft leaves "and return the result" off the last step of font-weight: the step is the same
    t = re.sub(r",?\s+and return the result$", "", t)
    m = re.match(r'^reify an identifier "([a-z-]+)"$', t)
    if m:
        return ("IDENT_LITERAL", m.group(1))
    table = [
        (r"^reify an identifier from (the value|the keyword)$", "IDENT"),
        (r"^reify a numeric value from the value$", "NUMERIC"),
        (r"^reify (as|to) a CSSStyleValue$", "STYLE_VALUE"),
        (r"^reify an image from the value$", "IMAGE"),
        (r"^reify a url from the value$", "URL"),
        (r"^reify a position from the value$", "POSITION"),
    ]
    for pat, a in table:
        if re.match(pat, t):
            return (a, "")
    raise SystemExit("gen-typed-reify: an action this script does not understand: %r" % text)


def parse_test(text):
    t = text.strip().rstrip(",")
    t = re.sub(r"^If the value is ", "", t)
    t = re.sub(r",</css>", "</css>", t)
    kws = re.findall(r"<css>([a-z -]+?),?</css>", t)
    if t.startswith("<css>") and not re.search(r"(a |an )<<", t):
        if t in ("<css>repeat no-repeat</css>",):
            return ("REPEAT_NO_REPEAT", "")
        if t in ("<css>no-repeat repeat</css>",):
            return ("NO_REPEAT_REPEAT", "")
        if t == "<css>baseline</css> or <css>first baseline</css>":
            return ("BASELINE", "")
        return ("KEYWORDS", " ".join(sorted(set(k for kw in kws for k in kw.split()))) if kws else "")
    table = [
        (r"^a <<length>> or <<percentage>>$", ("LENGTH_OR_PERCENTAGE", "")),
        (r"^a <<length>>$", ("LENGTH", "")),
        (r"^a <<percentage>>$", ("PERCENTAGE", "")),
        (r"^a <<number>>$", ("NUMBER", "")),
        (r"^an <<angle>>$", ("ANGLE", "")),
        (r"^a <<self-position>> with no <<overflow-position>>$", ("SELF_POSITION", "")),
        (r"^an <<absolute-size>> or <<relative-size>>$", ("SIZE_KEYWORD", "")),
        (r"^a ''url\(\)'' function$", ("URL_FUNCTION", "")),
        (r"^a single keyword$", ("SINGLE_KEYWORD", "")),
        (r"^a single keyword, or the same keyword repeated twice$", ("SINGLE_OR_REPEATED_KEYWORD", "")),
    ]
    for pat, r in table:
        if re.match(pat, t):
            return r
    raise SystemExit("gen-typed-reify: a test this script does not understand: %r" % text)


def parse_steps(body):
    """The steps of one body: [(test, test_arg, action, action_arg)]; "specified"/"computed" bodies are marked by the caller."""
    b = body
    m = re.match(r"^For both specified and computed values,\s*(.*)$", b)
    if m:
        a = parse_action(m.group(1))
        return [("ALWAYS", "", a[0], a[1])]
    m = re.match(r"^For both specified and computed values:\s*(.*)$", b)
    if not m:
        raise SystemExit("gen-typed-reify: a body this script does not understand: %r" % body)
    rest = m.group(1)
    parts = re.split(r"\s*(?:^|\s)(?=\d+\. )", rest)
    steps = []
    for p in parts:
        p = p.strip()
        if not p:
            continue
        mm = re.match(r"^\d+\. (.*)$", p)
        if not mm:
            raise SystemExit("gen-typed-reify: a step this script does not understand: %r" % p)
        s = mm.group(1)
        if s.startswith("Otherwise, "):
            a = parse_action(s[len("Otherwise, "):])
            steps.append(("ALWAYS", "", a[0], a[1]))
            continue
        m3 = re.match(r"^(If the value is .*?),\s+((?:reify|Reify) .*)$", s)
        if not m3:
            raise SystemExit("gen-typed-reify: a step with no action: %r" % s)
        t = parse_test(m3.group(1))
        a = parse_action(m3.group(2))
        steps.append((t[0], t[1], a[0], a[1]))
    return steps


def build():
    lines = open(DRAFT, encoding="utf-8").read().split("\n")
    start = next(i for i, l in enumerate(lines) if l.startswith("Property-specific Rules {#reify-property}"))
    end = next(i for i, l in enumerate(lines) if i > start and l.startswith("Unrepresentable Values {#reify-failure}"))
    bodies, leftover = read_bodies(lines[start:end])
    rules = {}
    aliases = {}
    skipped = []
    for props, body in bodies:
        m = re.match(r"^Same as (?:for )?'([a-z-]+)'$", body)
        # The list gives a head with no body of its own the next body ("the heads that have no body of their own share the next one", as the markup of a definition list does), which in the pinned
        # draft is an accident of the alphabetical order and not an editorial group: mix-blend-mode, object-fit, offset-rotate, order, orphans, outline-offset ... would all read "reify a numeric
        # value" with opacity, and outline-width "reify an identifier" with outline-style, though the pinned properties/ pages expect a length of outline-width and a keyword of object-fit. Only the
        # head that owns the body has the rule; the others have none, and are reified by the value's type (typed_reify.c).
        owners = props if body.startswith(": For specified values:") else props[-1:]
        for p in owners:
            if p.startswith("unregistered") or p.startswith("registered"):
                continue
            if m:
                aliases[p] = m.group(1)
            elif body.startswith(": For specified values:"):
                skipped.append(p)   # azimuth: set below
            else:
                rules[p] = parse_steps(body)
    for p, target in aliases.items():
        seen = set()
        t = target
        while t in aliases:
            if t in seen:
                raise SystemExit("gen-typed-reify: a cycle of 'Same as' at %s" % t)
            seen.add(t)
            t = aliases[t]
        if t not in rules:
            raise SystemExit("gen-typed-reify: %s is the same as %s, which has no rule" % (p, t))
        rules[p] = rules[t]
    # azimuth: specified values: an angle is numeric, a single keyword an identifier, else a CSSStyleValue; computed values: the angle, numeric
    for p in skipped:
        if p != "azimuth":
            raise SystemExit("gen-typed-reify: %s has separate specified and computed rules, which only azimuth does here" % p)
        rules[p] = [("ANGLE", "", "NUMERIC", ""), ("SINGLE_KEYWORD", "", "IDENT", ""), ("ALWAYS", "", "STYLE_VALUE", "")]
    for p in leftover:
        if p not in EXTRA:
            raise SystemExit("gen-typed-reify: %s has no body in the draft and no entry of EXTRA" % p)
        rules[p] = EXTRA[p]
    rules.update(OVERRIDE)
    return rules


def c_str(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def render(rules):
    # identical step lists share their rows
    lists = []
    index = {}
    for p in sorted(rules):
        key = tuple(rules[p])
        if key not in index:
            index[key] = len(lists)
            lists.append(key)
    out = []
    out.append("/* SPDX-License-Identifier: LGPL-3.0-only */")
    out.append("/* GENERATED by tools/css/gen-typed-reify.py from the pinned CSS Typed OM draft (\"Property-specific Rules\"): do not edit. */")
    out.append("")
    out.append("#ifndef GHOTI_IO_GTEXT_SRC_CSS_TYPED_REIFY_RULES_H")
    out.append("#define GHOTI_IO_GTEXT_SRC_CSS_TYPED_REIFY_RULES_H")
    out.append("")
    out.append("#include <ghoti.io/text/macros.h>")
    out.append("")
    out.append("typedef enum {")
    for t in TESTS:
        out.append("  TYPED_TEST_%s," % t)
    out.append("  TYPED_TEST_COUNT")
    out.append("} typed_test;")
    out.append("")
    out.append("typedef enum {")
    for a in ACTIONS:
        out.append("  TYPED_ACTION_%s," % a)
    out.append("  TYPED_ACTION_COUNT")
    out.append("} typed_action;")
    out.append("")
    out.append("typedef struct {")
    out.append("  typed_test test;")
    out.append("  const char * test_arg;    /* KEYWORDS: the keywords, lower case, space separated */")
    out.append("  typed_action action;")
    out.append("  const char * action_arg;  /* IDENT_LITERAL: the identifier */")
    out.append("} typed_step;")
    out.append("")
    out.append("static const typed_step typed_steps[] = {")
    firsts = []
    n = 0
    for key in lists:
        firsts.append((n, len(key)))
        for t, ta, a, aa in key:
            out.append("  {TYPED_TEST_%s, %s, TYPED_ACTION_%s, %s}," % (t, c_str(ta), a, c_str(aa)))
            n += 1
    out.append("};")
    out.append("")
    out.append("typedef struct {")
    out.append("  const char * property;")
    out.append("  unsigned first, count;")
    out.append("} typed_property_rule;")
    out.append("")
    out.append("/* sorted by property name */")
    out.append("static const typed_property_rule typed_property_rules[] = {")
    for p in sorted(rules):
        f, c = firsts[index[tuple(rules[p])]]
        out.append("  {%s, %d, %d}," % (c_str(p), f, c))
    out.append("};")
    out.append("")
    out.append("#endif")
    return "\n".join(out) + "\n"


def main(argv):
    rules = build()
    text = render(rules)
    if "--controls" in argv:
        return controls(text)
    if "--check" in argv:
        have = open(OUT, encoding="utf-8").read() if os.path.exists(OUT) else ""
        if have != text:
            print("gen-typed-reify: %s is not what the pinned draft makes: run tools/css/gen-typed-reify.py" % os.path.relpath(OUT, ROOT))
            return 1
        print("gen-typed-reify: %d properties, %d distinct step lists, the table is current" % (len(rules), len(set(tuple(v) for v in rules.values()))))
        return 0
    if DRY:
        print("read %d properties from %s" % (len(rules), os.path.basename(DRAFT)))
        return 0
    open(OUT, "w", encoding="utf-8", newline="\n").write(text)
    print("wrote %s: %d properties" % (os.path.relpath(OUT, ROOT), len(rules)))
    return 0


def controls(text):
    """--check has to fail on a hand edit of the file, and the reader has to fail on a sentence it does not understand."""
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        edited = os.path.join(d, "typed_reify_rules.h")
        open(edited, "w", encoding="utf-8").write(text.replace("TYPED_ACTION_NUMERIC, \"\"}", "TYPED_ACTION_IDENT, \"\"}", 1))
        r = subprocess.run([sys.executable, os.path.abspath(__file__), "--check"], capture_output=True, text=True, env=dict(os.environ, GTEXT_TYPED_REIFY_OUT=edited))
        ok = r.returncode != 0 and "not what the pinned draft makes" in (r.stdout + r.stderr)
        print("control a hand edit of the generated file%s" % (": ok" if ok else ": NOT CAUGHT"))
        bad += not ok
    for what, old, new in (("a sentence it does not understand", "[=reify a numeric value=]", "[=reify a fancy value=]"),):
        with tempfile.TemporaryDirectory() as d:
            alt = os.path.join(d, "draft.bs")
            src = open(DRAFT, encoding="utf-8").read()
            marker = src.index("Property-specific Rules {#reify-property}")
            assert old in src[marker:]
            open(alt, "w", encoding="utf-8").write(src[:marker] + src[marker:].replace(old, new))
            r = subprocess.run([sys.executable, os.path.abspath(__file__), "--draft", alt], capture_output=True, text=True)
            ok = r.returncode != 0 and "does not understand" in (r.stdout + r.stderr)
            print("control %s%s" % (what, ": ok" if ok else ": NOT CAUGHT"))
            bad += not ok
    return 1 if bad else 0


if __name__ == "__main__":
    if "--draft" in sys.argv:
        i = sys.argv.index("--draft")
        DRAFT = sys.argv[i + 1]
        DRY = True
        del sys.argv[i:i + 2]
    sys.exit(main(sys.argv))
