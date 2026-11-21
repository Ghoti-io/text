/*
 * SPDX-License-Identifier: LGPL-3.0-only
 *
 * Copyright (C) 2026 Corey Pennycuff
 *
 * This file is part of Ghoti.io Text.
 *
 * Ghoti.io Text is free software: you can redistribute it and/or modify it
 * under the terms of the GNU Lesser General Public License version 3 as
 * published by the Free Software Foundation.
 *
 * Ghoti.io Text is distributed in the hope that it will be useful, but WITHOUT
 * ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
 * FITNESS FOR A PARTICULAR PURPOSE.  See the GNU Lesser General Public License
 * for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/**
 * @file
 *
 * The typed at-rule model (css_atrule.h): the prelude and the descriptors of each kind, the required descriptors, the places, the diagnostics and the serialization.
 */

#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/text/css.h>

#include "css_cascade_test_support.h"
#include "css_test_support.h"

using cas::R;

namespace {

struct Parsed {
  css_test::Parsed p;
  GTEXT_CSS_Atrule * a = nullptr;
  GTEXT_CSS_Atrule_Result res{};
  GTEXT_CSS_Status st = GTEXT_CSS_E_INTERNAL;
  explicit Parsed(const std::string & css, GTEXT_CSS_Atrule_Parent parent = GTEXT_CSS_ATRULE_PARENT_TOP, bool with_source = false) {
    css_test::parse_into(p, gtext_css_parse_stylesheet, css);
    EXPECT_NE(p.tree, nullptr);
    EXPECT_GE(p.tree->rule_count, 1u);
    GTEXT_CSS_Atrule_Options o = gtext_css_atrule_options_default();
    o.parent = parent;
    if (with_source) {
      o.source = css.data();
      o.source_length = css.size();
    }
    st = gtext_css_atrule_parse(R(), &p.tree->rules[0], &o, &a, &res);
  }
  Parsed(const Parsed &) = delete;
  Parsed & operator=(const Parsed &) = delete;
  ~Parsed() {
    gtext_css_atrule_free(a);
  }
  std::string css() const {
    if (!a) {
      return "<none>";
    }
    char * buf = nullptr;
    size_t n = 0;
    EXPECT_EQ(gtext_css_atrule_serialize_buffer(a, nullptr, &buf, &n), GTEXT_CSS_OK);
    std::string out(buf, n);
    gtext_css_atrule_buffer_free(nullptr, buf);
    return out;
  }
  std::string desc(const char * name) const {
    GTEXT_CSS_Atrule_Descriptor d;
    if (!a || !gtext_css_atrule_descriptor_find(a, name, std::strlen(name), &d)) {
      return "-";
    }
    return std::string(d.text.data, d.text.length);
  }
};

}  // namespace

// Kinds, by the name of the rule.
TEST(CssAtrule, Kinds) {
  struct { const char * css; GTEXT_CSS_Atrule_Kind kind; } rows[] = {
    {"@font-face { font-family: A; src: url(a) }", GTEXT_CSS_ATRULE_FONT_FACE},
    {"@counter-style x { system: cyclic; symbols: a }", GTEXT_CSS_ATRULE_COUNTER_STYLE},
    {"@keyframes k { from { color: red } }", GTEXT_CSS_ATRULE_KEYFRAMES},
    {"@-webkit-keyframes k { from { color: red } }", GTEXT_CSS_ATRULE_KEYFRAMES},
    {"@view-transition { navigation: auto }", GTEXT_CSS_ATRULE_VIEW_TRANSITION},
    {"@position-try --a { top: 0 }", GTEXT_CSS_ATRULE_POSITION_TRY},
    {"@page { margin: 1in }", GTEXT_CSS_ATRULE_PAGE},
    {"@color-profile --p { src: url(a.icc) }", GTEXT_CSS_ATRULE_COLOR_PROFILE},
    {"@font-palette-values --x { font-family: A }", GTEXT_CSS_ATRULE_FONT_PALETTE_VALUES},
    {"@font-feature-values A { }", GTEXT_CSS_ATRULE_FONT_FEATURE_VALUES},
    {"@property --a { syntax: \"*\"; inherits: false }", GTEXT_CSS_ATRULE_PROPERTY},
  };
  for (const auto & r : rows) {
    Parsed p(r.css);
    ASSERT_EQ(p.st, GTEXT_CSS_OK) << r.css;
    ASSERT_NE(p.a, nullptr) << r.css;
    EXPECT_EQ(gtext_css_atrule_kind(p.a), r.kind) << r.css;
    EXPECT_TRUE(p.res.valid) << r.css;
  }
}

// The required descriptors: a rule without them is ignored (or defines nothing), as the served text says.
TEST(CssAtrule, Required) {
  {
    Parsed p("@keyframes none { from { color: red } }");
    EXPECT_FALSE(p.res.valid);
    EXPECT_EQ(p.a, nullptr);
  }
  {
    /* Fonts 4, 9.2 says the rule is "invalid and must be ignored entirely"; web-platform-tests font-palette-values-valid.html and both browsers keep a rule with no
       font-family in the style sheet (CSSFontPaletteValuesRule with an empty fontFamily), so it is valid and, like an @font-face without a src, defines nothing. */
    Parsed p("@font-palette-values --x { base-palette: 1 }");
    EXPECT_TRUE(p.res.valid);
    ASSERT_NE(p.a, nullptr);
    EXPECT_TRUE(gtext_css_atrule_defines_nothing(p.a));
  }
  {
    Parsed p("@font-face { font-family: A }");
    EXPECT_TRUE(p.res.valid);  // valid, but not considered: gtext_css_font_face_defined() says so
    EXPECT_EQ(p.desc("src"), "-");
  }
  {
    Parsed p("@counter-style x { system: cyclic }");
    EXPECT_TRUE(p.res.valid);
    EXPECT_TRUE(gtext_css_atrule_defines_nothing(p.a));
  }
}

// An invalid or unknown descriptor is dropped with a diagnostic; the rule stands.
TEST(CssAtrule, DescriptorsDropped) {
  Parsed p("@font-face { font-family: A; src: url(a); font-weight: bogus; nonsense: 1; font-display: swap }");
  ASSERT_NE(p.a, nullptr);
  EXPECT_EQ(p.desc("font-weight"), "-");
  EXPECT_EQ(p.desc("font-display"), "swap");
  EXPECT_EQ(gtext_css_atrule_diagnostic_total(p.a), 2u);
  GTEXT_CSS_Atrule_Diagnostic d;
  ASSERT_TRUE(gtext_css_atrule_diagnostic(p.a, 0, &d));
  EXPECT_EQ(d.kind, GTEXT_CSS_ATRULE_DIAG_INVALID_DESCRIPTOR);
  ASSERT_TRUE(gtext_css_atrule_diagnostic(p.a, 1, &d));
  EXPECT_EQ(d.kind, GTEXT_CSS_ATRULE_DIAG_UNKNOWN_DESCRIPTOR);
  EXPECT_NE(d.reference, nullptr);
}

// A later descriptor of one name replaces an earlier one.
TEST(CssAtrule, LaterDescriptorWins) {
  Parsed p("@font-face { font-family: A; src: url(a); font-display: swap; font-display: block }");
  EXPECT_EQ(p.desc("font-display"), "block");
}

// The places an at-rule may be read.
TEST(CssAtrule, Parents) {
  Parsed p("@font-face { font-family: A; src: url(a) }", GTEXT_CSS_ATRULE_PARENT_STYLE);
  EXPECT_FALSE(p.res.valid);
  Parsed q("@top-left { content: \"x\" }", GTEXT_CSS_ATRULE_PARENT_PAGE);
  EXPECT_TRUE(q.res.valid);
  EXPECT_EQ(gtext_css_atrule_kind(q.a), GTEXT_CSS_ATRULE_PAGE_MARGIN);
  Parsed r("@top-left { content: \"x\" }");
  EXPECT_FALSE(r.res.valid);
  Parsed f("@styleset { nice: 12 }", GTEXT_CSS_ATRULE_PARENT_FEATURE_VALUES);
  EXPECT_TRUE(f.res.valid);
  EXPECT_EQ(gtext_css_atrule_kind(f.a), GTEXT_CSS_ATRULE_FEATURE_BLOCK);
}

// Keyframes: from and to are 0% and 100%; !important and the animation properties are ignored; an invalid selector drops its block.
TEST(CssAtrule, KeyframesBlocks) {
  Parsed p("@keyframes k { from { color: red } 50%, 60% { color: blue; animation-name: x } to { color: green !important } 150% { color: red } bad { color: red } }");
  ASSERT_NE(p.a, nullptr);
  EXPECT_EQ(p.css(), "@keyframes k {\n  0% { color: red; }\n  50%, 60% { color: blue; }\n  100% { }\n}");
  EXPECT_EQ(gtext_css_atrule_child_count(p.a), 3u);
}

// Serialization is a fixed point.
TEST(CssAtrule, SerializeFixedPoint) {
  for (const char * css : {"@font-face { font-family: A; src: url(a.woff2) format(woff2), local(\"X y\"); unicode-range: U+4??, U+25-FF; font-weight: 200 900 }",
           "@counter-style x { system: additive; additive-symbols: 2 b, 1 a; negative: \"-\" \"!\"; pad: 3 \"0\" }",
           "@page :first { size: A4 landscape; margin: 1in; @top-left { content: \"x\" } }",
           "@font-feature-values A, \"B c\" { font-display: swap; @styleset { nice: 12 3 } @swash { s: 1 } }",
           "@view-transition { navigation: auto; types: a b }", "@position-try --a { top: anchor(bottom) }"}) {
    Parsed p(css);
    ASSERT_NE(p.a, nullptr) << css;
    const std::string once = p.css();
    Parsed q(once);
    ASSERT_NE(q.a, nullptr) << once;
    EXPECT_EQ(q.css(), once) << css;
  }
}

// @position-try and keyframes drop the declarations the served text does not allow.
TEST(CssAtrule, PositionTryProperties) {
  Parsed p("@position-try --a { top: anchor(bottom); color: red }");
  ASSERT_NE(p.a, nullptr);
  EXPECT_EQ(p.desc("top"), "anchor(bottom)");
  EXPECT_EQ(p.desc("color"), "-");
}

// The ledger says which kinds are parsed, validated, serialized and typed.
TEST(CssAtrule, Ledger) {
  EXPECT_GT(gtext_css_atrule_ledger_count(), 20u);
  for (size_t i = 0; i < gtext_css_atrule_ledger_count(); i++) {
    const char * name = nullptr;
    bool a, b, c, d, e, f;
    ASSERT_TRUE(gtext_css_atrule_ledger_row(i, &name, &a, &b, &c, &d, &e, &f));
    EXPECT_NE(name, nullptr);
  }
}

// The validity seam: with the callback a parse drops an at-rule that is invalid where it stands, and keeps the same tree as a parse without it when every one is valid.
TEST(CssAtrule, ValiditySeam) {
  const std::string valid = "@font-face { font-family: A; src: url(a) } @keyframes k { from { color: red } } @page :first { margin: 1in; @top-left { content: \"x\" } } "
                            "@counter-style c { system: cyclic; symbols: a } a { color: red } @media print { @font-face { font-family: B; src: url(b) } }";
  GTEXT_CSS_Atrule_Validity v;
  gtext_css_atrule_validity_init(&v, R());
  GTEXT_CSS_Parse_Options po = gtext_css_parse_options_default();
  po.validity = v.validity;
  css_test::Parsed with, without;
  with.status = gtext_css_parse_stylesheet(valid.data(), valid.size(), &po, &with.tree, &with.result);
  css_test::parse_into(without, gtext_css_parse_stylesheet, valid);
  ASSERT_NE(with.tree, nullptr);
  ASSERT_NE(without.tree, nullptr);
  EXPECT_EQ(with.tree->node_count, without.tree->node_count);
  EXPECT_EQ(with.tree->rule_count, without.tree->rule_count);
  EXPECT_GT(v.checked, 4u);
  EXPECT_EQ(v.refused, 0u);
  // invalid where they stand: an @keyframes named by a CSS-wide keyword, a margin rule at the top, an @font-face in a style rule
  const std::string bad = "@keyframes none { from { color: red } } @top-left { content: \"x\" } a { @font-face { font-family: A; src: url(a) } color: red } @keyframes ok { to { color: red } }";
  GTEXT_CSS_Atrule_Validity w;
  gtext_css_atrule_validity_init(&w, R());
  po.validity = w.validity;
  css_test::Parsed dropped, kept;
  dropped.status = gtext_css_parse_stylesheet(bad.data(), bad.size(), &po, &dropped.tree, &dropped.result);
  css_test::parse_into(kept, gtext_css_parse_stylesheet, bad);
  ASSERT_NE(dropped.tree, nullptr);
  EXPECT_EQ(kept.tree->rule_count, 4u);
  EXPECT_EQ(dropped.tree->rule_count, 2u);  // `a {...}` and @keyframes ok
  EXPECT_EQ(w.refused, 3u);
}

// Fonts 4, 4.3.1: a parse error in one component of the source list does not invalidate the descriptor; it is invalid only when every component is.
TEST(CssAtrule, SrcListIsForgiving) {
  struct { const char * src; bool valid; const char * canon; } rows[] = {
    {"local(inherit), url(foo.ttf)", true, "url(\"foo.ttf\")"},
    {"local(\"myfont\"), local(unset)", true, "local(\"myfont\")"},
    {"local(), url(foo.ttf)", true, "url(\"foo.ttf\")"},
    {"url(foo.ttf) format(bad), url(foo.ttf)", true, "url(\"foo.ttf\")"},
    {"/* an empty component */, url(foo.ttf)", true, "url(\"foo.ttf\")"},
    {"local(\"\"), url(foo.ttf), unparseable-garbage, local(\"another font name\")", true, "local(\"\"), url(\"foo.ttf\"), local(\"another font name\")"},
    {"local(), local(initial)", false, ""},
    {"local(\"textfont\") format(opentype), local(\"emoji\") tech(color-COLRv0)", false, ""},
    {"url(foo.ttf) tech(color-COLRv0) otherfunc(othervalue), junk", false, ""},
  };
  for (const auto & r : rows) {
    Parsed p(std::string("@font-face { src: ") + r.src + " }");
    ASSERT_NE(p.a, nullptr) << r.src;
    const std::string got = p.desc("src");
    if (r.valid) {
      EXPECT_EQ(got, r.canon) << r.src;
    }
    else {
      EXPECT_EQ(got, "-") << r.src;
    }
  }
}

// Animations 2: a keyframe selector may be a timeline range with a percentage, or a calc() that is a percentage; it is kept as written. A calc() has the offset it comes to (`calc(10%)` is 0.1, in the
// normalized list), and one that names a range has none there: the sampler places it on the timeline.
TEST(CssAtrule, KeyframeSelectorsOfTimelines) {
  Parsed p("@keyframes k { entry 10% { color: red } calc(10%) { color: blue } 50% { color: green } exit calc(60%) { width: 1px } }");
  ASSERT_NE(p.a, nullptr);
  EXPECT_EQ(gtext_css_atrule_child_count(p.a), 4u);
  EXPECT_EQ(p.css(), "@keyframes k {\n  entry 10% { color: red; }\n  calc(10%) { color: blue; }\n  50% { color: green; }\n  exit calc(60%) { width: 1px; }\n}");
  GTEXT_CSS_Keyframes * k = nullptr;
  ASSERT_EQ(gtext_css_keyframes_from_atrule(p.a, &k), GTEXT_CSS_OK);
  EXPECT_EQ(k->block_count, 4u);
  EXPECT_EQ(k->frame_count, 2u) << "50% and calc(10%)";
  ASSERT_EQ(k->entry_count, 4u);
  EXPECT_TRUE(k->blocks[0].has_range);
  EXPECT_EQ(k->blocks[0].range_name, GTEXT_CSS_ANIM_RANGE_ENTRY);
  EXPECT_EQ(k->blocks[0].range_percent, 10.0);
  EXPECT_FALSE(k->blocks[1].has_range);
  EXPECT_DOUBLE_EQ(k->blocks[1].offset, 0.1);
  EXPECT_TRUE(k->blocks[3].has_range);
  EXPECT_EQ(k->blocks[3].range_name, GTEXT_CSS_ANIM_RANGE_EXIT);
  EXPECT_EQ(k->blocks[3].range_percent, 60.0);
  gtext_css_keyframes_free(k);
  Parsed e("@keyframes \"\" { }");
  EXPECT_FALSE(e.res.valid);
  Parsed bad("@keyframes k { entry { color: red } 101% { color: red } cover 1% 2% { color: red } }");
  EXPECT_EQ(gtext_css_atrule_child_count(bad.a), 0u);
}

// Animations 2, `<keyframe-selector> = from | to | <percentage [0,100]> | ...` and Values 4 (10.9, 10.12): a math function that is a percentage is a percentage, whose value "is clamped to the range allowed in the
// context", never invalid for being out of it; a calculation of another type is not a percentage; one that needs the element (`sibling-index()`) is valid and is read by no animation.
TEST(CssAtrule, KeyframeSelectorsThatAreCalculations) {
  Parsed p("@keyframes k { calc(10% + 20%) { color: red } calc(200%) { color: red } calc(-5%) { color: red } min(20%, 50%) { color: red } cover calc(5% + 5%) { color: red } "
           "calc(10px) { color: red } calc(10) { color: red } entry calc(1px) { color: red } calc(10% * sibling-index()) { color: red } exit calc(10% * sibling-index()) { color: red } calc(10% * sign(1em - 1px)) { color: red } calc(1% +) { color: red } }");
  ASSERT_NE(p.a, nullptr);
  EXPECT_EQ(gtext_css_atrule_child_count(p.a), 8u) << "the calculations that are not percentages are not selectors, and the block is dropped";
  GTEXT_CSS_Keyframes * k = nullptr;
  ASSERT_EQ(gtext_css_keyframes_from_atrule(p.a, &k), GTEXT_CSS_OK);
  ASSERT_EQ(k->entry_count, 5u) << "the three that need the element are valid and are not read";
  EXPECT_DOUBLE_EQ(k->blocks[0].offset, 0.3);
  EXPECT_DOUBLE_EQ(k->blocks[1].offset, 1.0) << "clamped";
  EXPECT_DOUBLE_EQ(k->blocks[2].offset, 0.0) << "clamped";
  EXPECT_DOUBLE_EQ(k->blocks[3].offset, 0.2);
  EXPECT_TRUE(k->blocks[4].has_range);
  EXPECT_EQ(k->blocks[4].range_name, GTEXT_CSS_ANIM_RANGE_COVER);
  EXPECT_DOUBLE_EQ(k->blocks[4].range_percent, 10.0);
  EXPECT_EQ(k->frame_count, 4u);
  gtext_css_keyframes_free(k);
  EXPECT_EQ(p.css().find("calc(30%)") != std::string::npos || p.css().find("calc(10% + 20%)") != std::string::npos, true) << p.css();
}

TEST(CssAtrule, AKeyframeSelectorIsReadFromTextOnItsOwn) {
  struct Row { const char * text; bool valid; bool range; int name; double value; };
  for (const Row & r : std::vector<Row>{{"from", true, false, 0, 0.0}, {"TO", true, false, 0, 1.0}, {"  37.5%  ", true, false, 0, 0.375}, {"entry-crossing 12%", true, true, GTEXT_CSS_ANIM_RANGE_ENTRY_CROSSING, 12.0},
         {"cover calc(40% + 70%)", true, true, GTEXT_CSS_ANIM_RANGE_COVER, 100.0}, {"calc(25%)", true, false, 0, 0.25}, {"", false, false, 0, 0}, {"50", false, false, 0, 0},
         {"entry", false, false, 0, 0}, {"entry 5% 6%", false, false, 0, 0}, {"from to", false, false, 0, 0}, {"101%", false, false, 0, 0}, {"calc(10% * sibling-index())", false, false, 0, 0},
         {"a, b", false, false, 0, 0}, {"calc(1px)", false, false, 0, 0}}) {
    bool valid = true;
    GTEXT_CSS_Keyframe_Selector sel;
    ASSERT_EQ(gtext_css_keyframe_selector_parse(r.text, std::strlen(r.text), nullptr, &valid, &sel), GTEXT_CSS_OK) << r.text;
    EXPECT_EQ(valid, r.valid) << r.text;
    if (!r.valid) {
      continue;
    }
    EXPECT_EQ(sel.has_range, r.range) << r.text;
    if (r.range) {
      EXPECT_EQ(sel.range_name, r.name) << r.text;
      EXPECT_DOUBLE_EQ(sel.range_percent, r.value) << r.text;
    }
    else {
      EXPECT_DOUBLE_EQ(sel.offset, r.value) << r.text;
    }
  }
  bool valid = false;
  GTEXT_CSS_Keyframe_Selector sel;
  EXPECT_EQ(gtext_css_keyframe_selector_parse("50%", 3, nullptr, nullptr, &sel), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_keyframe_selector_parse("50%", 3, nullptr, &valid, nullptr), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_keyframe_selector_parse(nullptr, 3, nullptr, &valid, &sel), GTEXT_CSS_E_INVALID);
}

// An empty source list has no value to take components from (a NULL plus zero once reached the sanitizer).
TEST(CssAtrule, EmptySrcIsDropped) {
  Parsed p("@font-face { font-family: A; src: }");
  ASSERT_NE(p.a, nullptr);
  EXPECT_EQ(p.desc("src"), "-");
}

// An at-rule name that is not a plain identifier (an escape that decodes to a line feed) is written escaped, so the text reads back as the same rule.
TEST(CssAtrule, UnknownNameIsSerializedEscaped) {
  Parsed p("@p\\\\\\a ge :bogus { }");
  ASSERT_NE(p.a, nullptr);
  const std::string once = p.css();
  Parsed q(once);
  ASSERT_NE(q.a, nullptr) << once;
  EXPECT_EQ(q.css(), once);
}

// @charset is exactly one string; a bad string or anything else is not an @charset rule.
TEST(CssAtrule, CharsetIsOneString) {
  Parsed ok("@charset \"utf-8\";");
  EXPECT_TRUE(ok.res.valid);
  EXPECT_EQ(ok.css(), "@charset \"utf-8\";");
  Parsed bad("@charset \"utf-8\n;");
  EXPECT_FALSE(bad.res.valid);
  Parsed two("@charset \"a\" \"b\";");
  EXPECT_FALSE(two.res.valid);
  Parsed ident("@charset utf-8;");
  EXPECT_FALSE(ident.res.valid);
}

// A bad string in a prelude cannot be written back as text (it would swallow what follows): the rule is invalid, at any depth.
TEST(CssAtrule, BadStringInPreludeIsInvalid) {
  Parsed a("@char]set \"utf-8interese\n { }");
  EXPECT_FALSE(a.res.valid);
  Parsed b("@unknown-thing (a \"b\n) { }");
  EXPECT_FALSE(b.res.valid);
  Parsed c("@unknown-thing (a \"b\") { }");
  EXPECT_TRUE(c.res.valid);
}

// A family name that is one identifier holding an escaped space reads back as the same name.
TEST(CssAtrule, EscapedSpaceInAFamilyName) {
  Parsed p("@font-feature-values \\  { @styleset { a: 2 } }");
  ASSERT_NE(p.a, nullptr);
  const std::string once = p.css();
  Parsed q(once);
  ASSERT_NE(q.a, nullptr) << once;
  EXPECT_EQ(q.css(), once);
}

// A feature value name or a custom name that needs an escape is written escaped.
TEST(CssAtrule, ChosenNamesAreEscapedOnOutput) {
  Parsed p("@font-feature-values A { @styleset { n\\1 e: 2 } }");
  ASSERT_NE(p.a, nullptr);
  const std::string once = p.css();
  Parsed q(once);
  ASSERT_NE(q.a, nullptr) << once;
  EXPECT_EQ(q.css(), once);
}

// A counter style name that holds an escaped space is one identifier on output.
TEST(CssAtrule, NameWithAnEscapedSpaceStaysOneIdentifier) {
  Parsed p("@counter-style a\\ b { system: cyclic; symbols: x }");
  ASSERT_NE(p.a, nullptr);
  const std::string once = p.css();
  Parsed q(once);
  ASSERT_NE(q.a, nullptr) << once;
  EXPECT_EQ(q.css(), once);
}

// A family name of several identifiers, one holding an escaped space, reads back as the same name.
TEST(CssAtrule, MultiIdentFamilyWithAnEscapedSpace) {
  Parsed p("@font-feature-values \\  -x y { @swash { a: 1 } }");
  ASSERT_NE(p.a, nullptr);
  const std::string once = p.css();
  Parsed q(once);
  ASSERT_NE(q.a, nullptr) << once;
  EXPECT_EQ(q.css(), once);
}

// A custom property whose value holds a bad url or a bad string is invalid and is dropped.
TEST(CssAtrule, CustomPropertyWithABadTokenIsDropped) {
  Parsed p("@keyframes k { to { --x: url(a b); --y: \"q\n; top: 0 } }");
  ASSERT_NE(p.a, nullptr);
  EXPECT_EQ(p.css().find("--x"), std::string::npos);
  EXPECT_EQ(p.css().find("--y"), std::string::npos);
  EXPECT_NE(p.css().find("top"), std::string::npos);
  Parsed q("@keyframes k { to { --x: url(a); top: 0 } }");
  EXPECT_NE(q.css().find("--x"), std::string::npos);
}

// ---- the review of the at-rule layer: what the grammars cannot say, and what both browsers drop ---------------------------------------------------------------------

TEST(CssAtrule, CounterStyleNamesThatAnAuthorCannotDefine) {
  /* Counter Styles 3, 3: `none`, the CSS-wide keywords and the names decimal, disc, circle, square, disclosure-open and disclosure-closed are not names an author
   * can define; the rule is invalid. web-platform-tests css-counter-styles/cssom/cssom-name-setter-invalid sets `disc` and `decimal` and expects them ignored. */
  for (const char * name : {"decimal", "DISC", "circle", "square", "disclosure-open", "Disclosure-Closed", "none", "inherit"}) {
    Parsed p(std::string("@counter-style ") + name + " { system: cyclic; symbols: a }");
    EXPECT_FALSE(p.res.valid) << name;
    EXPECT_EQ(p.a, nullptr) << name;
  }
  for (const char * name : {"decimal-leading-zero", "disclosure", "mine", "Circles"}) {
    Parsed p(std::string("@counter-style ") + name + " { system: cyclic; symbols: a }");
    EXPECT_TRUE(p.res.valid) << name;
  }
}

TEST(CssAtrule, CounterStyleDescriptorsBothBrowsersDrop) {
  /* additive-symbols: strictly descending weights; range: lower bound not above upper; fallback: a <counter-style-name>, which is never `none`. */
  EXPECT_EQ(Parsed("@counter-style x { system: additive; additive-symbols: 0 a, 1 b }").desc("additive-symbols"), "-");
  EXPECT_EQ(Parsed("@counter-style x { system: additive; additive-symbols: 1 a, 1 b }").desc("additive-symbols"), "-");
  EXPECT_EQ(Parsed("@counter-style x { system: additive; additive-symbols: 2 a, 1 b, 0 c }").desc("additive-symbols"), "2 a, 1 b, 0 c");
  EXPECT_EQ(Parsed("@counter-style x { system: cyclic; symbols: a; range: 10 1 }").desc("range"), "-");
  EXPECT_EQ(Parsed("@counter-style x { system: cyclic; symbols: a; range: 1 10, 20 5 }").desc("range"), "-") << "one bad range drops the descriptor";
  EXPECT_EQ(Parsed("@counter-style x { system: cyclic; symbols: a; range: 1 10, infinite 5, 5 infinite }").desc("range"), "1 10, infinite 5, 5 infinite");
  EXPECT_EQ(Parsed("@counter-style x { system: cyclic; symbols: a; range: 5 5 }").desc("range"), "5 5");
  EXPECT_EQ(Parsed("@counter-style x { system: cyclic; symbols: a; range: infinite 1 }").desc("range"), "infinite 1");
  EXPECT_EQ(Parsed("@counter-style x { system: cyclic; symbols: a; range: 1 infinite }").desc("range"), "1 infinite");
  EXPECT_EQ(Parsed("@counter-style x { system: cyclic; symbols: a; fallback: none }").desc("fallback"), "-");
  EXPECT_EQ(Parsed("@counter-style x { system: cyclic; symbols: a; fallback: upper-roman }").desc("fallback"), "upper-roman");
  EXPECT_EQ(Parsed("@counter-style x { system: cyclic; symbols: a; speak-as: none }").desc("speak-as"), "-") << "speak-as takes a <counter-style-name>, which is never none";
  EXPECT_EQ(Parsed("@counter-style x { system: extends none }").desc("system"), "-");
  EXPECT_EQ(Parsed("@counter-style x { system: extends upper-roman }").desc("system"), "extends upper-roman");
}

TEST(CssAtrule, FontFaceDescriptorsBothBrowsersDrop) {
  /* Fonts 4: the font-family descriptor is a <family-name> (no generic family); a feature tag is four ASCII characters; override-colors takes no currentcolor. */
  EXPECT_EQ(Parsed("@font-face { font-family: serif; src: local(a) }").desc("font-family"), "-");
  EXPECT_EQ(Parsed("@font-face { font-family: Sans-Serif; src: local(a) }").desc("font-family"), "-");
  EXPECT_EQ(Parsed("@font-face { font-family: serif foo; src: local(a) }").desc("font-family"), "-") << "an unquoted name holds no generic family keyword anywhere";
  EXPECT_EQ(Parsed("@font-face { font-family: foo Inherit; src: local(a) }").desc("font-family"), "-");
  EXPECT_EQ(Parsed("@font-face { font-family: \"serif foo\"; src: local(a) }").desc("font-family"), "\"serif foo\"");
  EXPECT_EQ(Parsed("@font-face { font-family: \"serif\"; src: local(a) }").desc("font-family"), "\"serif\"");
  EXPECT_EQ(Parsed("@font-face { font-family: a; src: local(a); font-feature-settings: \"abc\" 1 }").desc("font-feature-settings"), "-");
  EXPECT_EQ(Parsed("@font-face { font-family: a; src: local(a); font-feature-settings: \"abcde\" 1 }").desc("font-feature-settings"), "-");
  EXPECT_EQ(Parsed("@font-face { font-family: a; src: local(a); font-feature-settings: \"liga\" 1, \"ab\" 0 }").desc("font-feature-settings"), "-");
  EXPECT_EQ(Parsed("@font-face { font-family: a; src: local(a); font-feature-settings: \"liga\" 1, \"smcp\" }").desc("font-feature-settings"), "\"liga\" 1, \"smcp\"");
  EXPECT_EQ(Parsed("@font-palette-values --p { font-family: a; override-colors: 0 currentcolor }").desc("override-colors"), "-");
  EXPECT_EQ(Parsed("@font-palette-values --p { font-family: a; override-colors: 0 red, 1 CurrentColor }").desc("override-colors"), "-");
  EXPECT_EQ(Parsed("@font-palette-values --p { font-family: a; override-colors: 0 red, 1 #00f }").desc("override-colors"), "0 red, 1 rgb(0, 0, 255)") << "typed colors are written in their canonical form";
}

TEST(CssAtrule, PageKeepsAnImportantDescriptorAndOnlyTheMarginRulesOfItsGrammar) {
  /* A page descriptor may be important (both browsers keep `size: A4 !important`, and write the keyword in lower case); the block takes the margin rules, and an unknown at-rule or a name that is no
   * margin rule (`@bottom`) is dropped with its contents. */
  Parsed a("@page { size: A4 !important }");
  EXPECT_TRUE(a.res.valid);
  EXPECT_EQ(a.css(), "@page { size: a4 !important; }");
  Parsed b("@page { @foo { } margin: 1in }");
  EXPECT_EQ(b.css(), "@page { margin: 1in; }");
  Parsed c("@page { @bottom { content: \"x\" } @bottom-center { content: \"y\" } }");
  EXPECT_EQ(gtext_css_atrule_child_count(c.a), 1u);
  EXPECT_EQ(c.css(), "@page {\n  @bottom-center { content: \"y\"; }\n}");
  Parsed f("@font-feature-values A { @foo { } @styleset { a: 1 } @stylistic { } @swash { s: -1 } }");
  EXPECT_EQ(gtext_css_atrule_child_count(f.a), 1u) << "a feature block with no valid declaration is dropped";
}

TEST(CssAtrule, AnInvalidPropertyRuleIsNotValid) {
  /* Properties and Values 1 (6 August 2026, as pinned): "@property <custom-property-name># { <declaration-list> }"; "While the <custom-property-name> is required, all of the descriptors
   * are optional", so what makes the rule invalid is the prelude (and a statement that is not "@property <custom-property-name> <css-type>? [: <declaration-value>? ]? ;"), and an
   * initial value that parses for the syntax but needs the element (registering it "throws a SyntaxError"). `valid` is the answer of the code that registers the rule. */
  const char * invalid[] = {
    "@property a { syntax: \"*\"; inherits: true }",                     /* not a custom property name */
    "@property --a --b { }",
    "@property --a, { }",
    "@property { }",
    "@property --a { syntax: \"<length>\"; inherits: true; initial-value: 1em }", /* not computationally independent */
    "@property --a <length>: 1em;",
    "@property --a <foo>;",                                              /* a statement whose type is not a syntax component */
    "@property --a, --b <length>;",                                      /* a statement has one name */
    "@property --a <length> | auto;",                                    /* a combinator is wrapped in type() */
  };
  for (const char * css : invalid) {
    Parsed p(css);
    EXPECT_FALSE(p.res.valid) << css;
    EXPECT_EQ(p.a, nullptr) << css;
  }
  const char * valid[] = {
    "@property --a { syntax: \"*\"; syntax: \"<length>\" !important; inherits: false }", /* a later descriptor with !important is ignored, the earlier one stands */
    "@property --a { syntax: \"*\"; inherits: false }",
    "@property --a { syntax: \"*\"; inherits: true; initial-value: whatever }",
    "@property --a { syntax: \"<length>\"; inherits: true; initial-value: 1px }",
    "@property --a { syntax: \"<color> | none\"; inherits: false; initial-value: none }",
    "@property --a { }",                                                 /* every descriptor is optional */
    "@property --a { inherits: true }",
    "@property --a { syntax: \"*\" }",
    "@property --a { syntax: \"<length>\"; inherits: true }",
    "@property --a { syntax: \"<foo>\"; inherits: true }",               /* the descriptors that are not valid are ignored */
    "@property --a { syntax: \"*\"; inherits: maybe }",
    "@property --a { syntax: \"<color>\"; inherits: true; initial-value: 1em }",
    "@property --a, --b { }",
    "@property --a <length>: 1px;",
    "@property --a <length>;",
    "@property --a;",
    "@property --a: ;",
    "@property --a type(<length> | auto): auto;",
  };
  for (const char * css : valid) {
    Parsed p(css);
    EXPECT_TRUE(p.res.valid) << css;
    EXPECT_NE(p.a, nullptr) << css;
  }
}

TEST(CssAtrule, ThePropertyRuleHasTheDescriptorsInEffectAndTheNamesOfItsPrelude) {
  /* the model keeps what is in effect: a descriptor that was ignored is not there (the initial value, which has none to fall back to; `syntax` and `inherits` are always there, with the initial values
   of the descriptors, `*` and true, as CSSPropertyRule has them), one that a statement gave is, and the names are the prelude's */
  struct Row {
    const char * css;
    const char * names;       /* joined by "," */
    const char * syntax;      /* "" when there is none */
    const char * inherits;
    const char * initial;
  } rows[] = {
    {"@property --a { syntax: \"<length>\"; inherits: false; initial-value: 1px }", "--a", "\"<length>\"", "false", "1px"},
    {"@property --a { }", "--a", "\"*\"", "true", ""},
    {"@property --a, --b { inherits: true }", "--a,--b", "\"*\"", "true", ""},
    {"@property --a { syntax: \"<foo>\"; inherits: maybe; initial-value: 5 }", "--a", "\"*\"", "true", "5"},
    {"@property --a { syntax: \"<length>\"; initial-value: red }", "--a", "\"<length>\"", "true", ""},
    {"@property --a <length>: 1px;", "--a", "\"<length>\"", "true", "1px"},
    {"@property --a;", "--a", "\"*\"", "true", ""},
    {"@property --a: x;", "--a", "\"*\"", "true", "x"},
    {"@property --a type(<length> | auto);", "--a", "\"<length> | auto\"", "true", ""},
  };
  for (const Row & r : rows) {
    Parsed p(r.css);
    ASSERT_NE(p.a, nullptr) << r.css;
    std::string names;
    for (size_t i = 0; i < gtext_css_atrule_name_count(p.a); i++) {
      GTEXT_CSS_String n;
      bool quoted = false;
      ASSERT_TRUE(gtext_css_atrule_name_at(p.a, i, &n, &quoted));
      names += (i ? "," : "") + std::string(n.data, n.length);
    }
    EXPECT_EQ(names, r.names) << r.css;
    auto text_of = [&](const char * d) {
      GTEXT_CSS_Atrule_Descriptor ad;
      return gtext_css_atrule_descriptor_find(p.a, d, std::strlen(d), &ad) ? std::string(ad.text.data, ad.text.length) : std::string();
    };
    EXPECT_EQ(text_of("syntax"), r.syntax) << r.css;
    EXPECT_EQ(text_of("inherits"), r.inherits) << r.css;
    EXPECT_EQ(text_of("initial-value"), r.initial) << r.css;
    char * out = nullptr;
    size_t length = 0;
    ASSERT_EQ(gtext_css_atrule_serialize_buffer(p.a, nullptr, &out, &length), GTEXT_CSS_OK) << r.css;
    EXPECT_NE(std::string(out, length).find(" { syntax: "), std::string::npos) << r.css << ": a CSSPropertyRule is written with a block (" << std::string(out, length) << ")";
    gtext_css_atrule_buffer_free(nullptr, out);
  }
}

TEST(CssAtrule, ASupportsOrContainerRuleWithAConditionThatIsNotOneIsInvalid) {
  /* Conditional 3, 3.1 and Conditional 5, 5.4: the prelude is a <supports-condition> or a <container-condition>; one that is not makes the rule invalid, and
   * insertRule() throws (both browsers: `@supports (foo: red}) {}` and `@container (` are SyntaxErrors). An unknown feature is <general-enclosed>, which is valid. */
  for (const char * css : {"@supports (foo: red}) { }", "@supports garbage { }", "@supports { }", "@supports (display: grid) and (color: red) or (width: 1px) { }",
           "@container not not (width) { }", "@container (width > ) and style(--x) or (height) { }"}) {
    Parsed p(css);
    EXPECT_FALSE(p.res.valid) << css;
    EXPECT_EQ(p.a, nullptr) << css;
  }
  for (const char * css : {"@supports (display: grid) { }", "@supports not (foo: bar) { }", "@supports (foo) { }", "@supports selector(a > b) { }",
           "@container (width > 10px) { }", "@container card (min-width: 1px) { }", "@container style(--x: 1) { }", "@container (foo) { }"}) {
    Parsed p(css);
    EXPECT_TRUE(p.res.valid) << css;
    EXPECT_NE(p.a, nullptr) << css;
  }
}

TEST(CssAtrule, AConditionalGroupRuleNeedsABlockAndAnyPreludeOfAMediaRuleIsValid) {
  /* `@media screen;` is no rule (a group rule has a block); a media query list is never invalid, whatever it holds (it becomes `not all`). */
  for (const char * css : {"@media screen;", "@supports (display: grid);", "@container (width > 1px);", "@scope (.a);"}) {
    Parsed p(css);
    EXPECT_FALSE(p.res.valid) << css;
  }
  for (const char * css : {"@media { }", "@media not all { }", "@media screen and { }", "@media , { }", "@layer { }", "@layer a.b { }", "@layer a, b;", "@scope { }",
           "@scope (.a) to (.b) { }"}) {
    Parsed p(css);
    EXPECT_TRUE(p.res.valid) << css;
    EXPECT_NE(p.a, nullptr) << css;
  }
}

TEST(CssAtrule, AScopePreludeIsWrittenWithASpaceBeforeTo) {
  /* the pinned css/css-cascade/at-scope-parsing.html: `@scope (.a)to (.b)` is `@scope (.a) to (.b)` */
  auto text = [](const char * css) {
    Parsed p(css);
    EXPECT_NE(p.a, nullptr) << css;
    size_t n = 0;
    const char * t = p.a ? gtext_css_atrule_prelude_text(p.a, &n) : "";
    return std::string(t, n);
  };
  EXPECT_EQ(text("@scope (.a)to (.b) { }"), "(.a) to (.b)");
  EXPECT_EQ(text("@scope (.a) to (.b) { }"), "(.a) to (.b)");
  EXPECT_EQ(text("@scope to (.b) { }"), "to (.b)");
  EXPECT_EQ(text("@scope (.a) { }"), "(.a)");
  EXPECT_EQ(text("@scope ([x=\")to\"])to (.b) { }"), "([x=\")to\"]) to (.b)") << "the parenthesis inside a string is not the prelude's";
}

TEST(CssAtrule, ANameListHoldsNoUnquotedGenericFamily) {
  /* Fonts 2.1: a family name that is a keyword must be quoted. The names of @font-feature-values and the families of a palette are <family-name>s (web-platform-tests
   * font-palette-values-invalid.html: "multiple families are allowed, but not generics"). */
  EXPECT_FALSE(Parsed("@font-feature-values serif { @styleset { a: 1 } }").res.valid);
  EXPECT_FALSE(Parsed("@font-feature-values Foo, sans-serif { @styleset { a: 1 } }").res.valid);
  EXPECT_FALSE(Parsed("@font-feature-values foo inherit { }").res.valid);
  EXPECT_TRUE(Parsed("@font-feature-values Noto Color Emoji { @styleset { a: 1 } }").res.valid) << "GTEXT_CSS_READING_FAMILY_KEYWORD_ONLY_FIRST: only the first identifier is a generic family word";
  EXPECT_FALSE(Parsed("@font-feature-values emoji Foo { }").res.valid);
  EXPECT_TRUE(Parsed("@font-feature-values \"serif\", Foo Bar { @styleset { a: 1 } }").res.valid);
  EXPECT_EQ(Parsed("@font-palette-values --p { font-family: a, serif }").desc("font-family"), "-");
  EXPECT_EQ(Parsed("@font-palette-values --p { font-family: a, \"serif\" }").desc("font-family"), "a, \"serif\"");
}

TEST(CssAtrule, TheConditionOfAGroupRuleIsWrittenAsCssomWritesIt) {
  /* `mediaText`, `conditionText` and a container rule's condition are serializations of the parsed condition: an invalid media query is `not all`, a ratio has both numbers
   * (Values 4: "<ratio> is always serialized with both components"), names and features are in lower case, an unknown feature stays as it was. */
  EXPECT_EQ(Parsed("@media screen and { }").css(), "@media not all { }");
  EXPECT_EQ(Parsed("@media , { }").css(), "@media not all, not all { }");
  EXPECT_EQ(Parsed("@media { }").css(), "@media { }");
  EXPECT_EQ(Parsed("@media (MIN-WIDTH: 10PX) AND (aspect-ratio > 1) { }").css(), "@media (min-width: 10px) and (aspect-ratio > 1 / 1) { }");
  EXPECT_EQ(Parsed("@container (aspect-ratio > 1) { }").css(), "@container (aspect-ratio > 1 / 1) { }");
  EXPECT_EQ(Parsed("@container Card (width>1px) { }").css(), "@container Card (width > 1px) { }");
  EXPECT_EQ(Parsed("@supports (display:grid) and (foo: bar) { }").css(), "@supports (display:grid) and (foo: bar) { }") << "a supports condition is written as it was (web-platform-tests css-conditional/js/supports-conditionText.html, both browsers)";
}

TEST(CssAtrule, APreludeEndingInAnEscapedSpaceKeepsIt) {
  /* found by the at-rule fuzzer: the white space cut from the end of a prelude included a space that a backslash escapes, and the text then ended in a backslash that escaped
   * the `;` after it, so reading it back swallowed the rule. */
  const std::string once = Parsed("@custom-media --x ur\\ ").css();
  EXPECT_EQ(once, "@custom-media --x ur\\ ;");
  EXPECT_EQ(Parsed(once).css(), once);
  EXPECT_EQ(Parsed("@custom-media --x ur\\\\ ").css(), "@custom-media --x ur\\\\;") << "an escaped backslash is not an escape of the space";
}

/* Media Queries 5, Custom Media Queries: "@custom-media <extension-name> [ <media-query-list> | true | false ] ;" - the vectors of the pinned css/mediaqueries/at-custom-media-parsing.html, and the
   rest of the grammar: the name begins with two dashes and is an identifier (not a function token), `true` and `false` stand alone, a query list holds no invalid query, it is a statement. */
TEST(CssAtrule, ACustomMediaRuleNeedsADashedNameAndATruthValueOrAQueryList) {
  for (const char * ok : {"@custom-media --query (max-width: 30em);", "@custom-media --query (color), (hover);", "@custom-media --query not all and (hover: hover);",
                          "@custom-media --query true;", "@custom-media --query false;", "@custom-media -- true;", "@custom-media --foo/* */(width > 42px);",
                          "@custom-media --q TRUE;", "@custom-media --q screen and (color);"}) {
    EXPECT_TRUE(Parsed(ok).res.valid) << ok;
  }
  for (const char * bad : {"@custom-media query ();", "@custom-media query (max-width: 30em);", "@custom-media --query(max-width: 30em);", "@custom-media --query(max-width: 30em) !;",
                           "@custom-media -query(max-width: 30em);", "@custom-media --query true!;", "@custom-media --query false true;", "@custom-media --query;",
                           "@custom-media;", "@custom-media -q (color);", "@custom-media a-- true;", "@custom-media --q screen and;", "@custom-media --q (color), ;", "@custom-media --q true { }"}) {
    EXPECT_FALSE(Parsed(bad).res.valid) << bad;
  }
}

TEST(CssAtrule, DashedNamesTagsAndMarginBoxes) {
  /* A <dashed-ident> is a custom identifier that starts with two dashes, `--` included. */
  EXPECT_TRUE(Parsed("@font-palette-values -- { font-family: a }").res.valid);
  EXPECT_TRUE(Parsed("@position-try -- { top: 0 }").res.valid);
  EXPECT_FALSE(Parsed("@font-palette-values -x { font-family: a }").res.valid);
  EXPECT_FALSE(Parsed("@font-palette-values a { font-family: a }").res.valid);
  /* an axis tag is four ASCII characters, as a feature tag is */
  EXPECT_EQ(Parsed("@font-face { font-family: a; src: local(a); font-variation-settings: \"ab\" 1 }").desc("font-variation-settings"), "-");
  EXPECT_EQ(Parsed("@font-face { font-family: a; src: local(a); font-variation-settings: \"abcde\" 1 }").desc("font-variation-settings"), "-") << "a tag longer than four characters";
  EXPECT_EQ(Parsed("@font-face { font-family: a; src: local(a); font-variation-settings: \"wght\" 300, \"wdth\" 90 }").desc("font-variation-settings"), "\"wght\" 300, \"wdth\" 90");
  /* a margin box takes !important like a style rule; @position-try and a keyframe do not */
  Parsed m("@page { @top-left { content: \"x\" !important; color: red } }");
  ASSERT_EQ(gtext_css_atrule_child_count(m.a), 1u);
  EXPECT_EQ(m.css(), "@page {\n  @top-left { content: \"x\" !important; color: red; }\n}");
  EXPECT_EQ(Parsed("@position-try --a { top: 0 !important; left: 0 }").css(), "@position-try --a { left: 0px; }");
}

// Chromium 156 and Firefox 158 write a rule read from a sheet's text with the text of its <general-enclosed> as it was written (`( a )`). The model keeps that text beside the
// canonical prelude when it is given the source the spans of the rule index, for each query of an `@media` or `@import` media query list and for the one query of an `@container`.
TEST(CssAtrule, AMediaImportOrContainerPreludeKeepsTheQueriesThatAreNotWrittenAsTheModelWritesThem) {
  const auto read = [](const Parsed & p) {
    std::string out;
    for (size_t i = 0; i < gtext_css_atrule_prelude_read_count(p.a); i++) {
      size_t n = 0;
      const char * s = gtext_css_atrule_prelude_read(p.a, i, &n);
      out += (i ? "|" : "") + std::string(s ? s : "<same>");
    }
    return out;
  };
  Parsed media("@media screen and ( a ) , print , (b/**/c) , tv and (x:  y ) { }", GTEXT_CSS_ATRULE_PARENT_TOP, true);
  EXPECT_EQ(gtext_css_atrule_prelude_read_count(media.a), 4u);
  EXPECT_EQ(read(media), "screen and ( a )|<same>|<same>|tv and (x:  y )");
  size_t pl = 0;
  EXPECT_STREQ(gtext_css_atrule_prelude_text(media.a, &pl), "screen and (a), print, (b/**/c), tv and (x: y)") << "the canonical text is what it was";
  Parsed container("@container  foo ( a:  b ) { }", GTEXT_CSS_ATRULE_PARENT_TOP, true);
  EXPECT_EQ(read(container), "foo ( a:  b )");
  Parsed import("@import url(a.css) layer(x) screen and ( a ), print;", GTEXT_CSS_ATRULE_PARENT_TOP, true);
  EXPECT_EQ(read(import), "screen and ( a )|<same>") << "an import's list is the queries after the url, layer and supports";
  // nothing is kept for text that is written as the model writes it, or when the source is not given
  EXPECT_EQ(gtext_css_atrule_prelude_read_count(Parsed("@media screen and (min-width:1px) { }", GTEXT_CSS_ATRULE_PARENT_TOP, true).a), 0u);
  EXPECT_EQ(gtext_css_atrule_prelude_read_count(Parsed("@media screen and ( a ) { }").a), 0u) << "no source, no text as read";
  EXPECT_EQ(gtext_css_atrule_prelude_read_count(nullptr), 0u);
  EXPECT_EQ(gtext_css_atrule_prelude_read(media.a, 4, nullptr), nullptr);
}
