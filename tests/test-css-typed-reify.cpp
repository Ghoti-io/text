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
 * CSS Typed OM, reification of a declaration's value (css_typed.h, gtext_typed_reify()): the draft's "Property-specific Rules" (tools/css/gen-typed-reify.py reads them into src/css/typed_reify_rules.h),
 * checked against the answers of Chromium 156 where they were probed (Firefox 158 has no Typed OM) and noted where the draft and Chromium differ.
 */

#include <string>

#include <gtest/gtest.h>

#include <ghoti.io/text/css.h>

#include "css_registry_test_support.h"

namespace {

/// "interface(text)" of the object a declaration reifies to: `CSSKeywordValue(auto)`, `CSSUnitValue(3px)`, `CSSMathSum(calc(1px + 2em))`, `CSSStyleValue(1px 2px)`.
std::string reify(const std::string & property, const std::string & text, bool computed = false) {
  GTEXT_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  GTEXT_CSS_Property_Value pv;
  const GTEXT_CSS_Status st = gtext_css_parse_property_text(reg::shared(), property.data(), property.size(), text.data(), text.size(), &po, &pv);
  if (st != GTEXT_CSS_OK) {
    return "<parse " + std::string(gtext_css_status_string(st)) + ">";
  }
  GTEXT_Typed_Value * v = nullptr;
  const GTEXT_CSS_Status rs = gtext_typed_reify(nullptr, property.data(), property.size(), &pv, computed, &v);
  gtext_css_property_value_free(&pv);
  if (rs != GTEXT_CSS_OK) {
    return rs == GTEXT_CSS_E_UNSUPPORTED ? "<unsupported>" : "<" + std::string(gtext_css_status_string(rs)) + ">";
  }
  char * s = nullptr;
  size_t n = 0;
  EXPECT_EQ(gtext_typed_to_string(v, &s, &n), GTEXT_CSS_OK);
  std::string out;
  switch (gtext_typed_kind(v)) {
  case GTEXT_TYPED_KEYWORD: out = "CSSKeywordValue"; break;
  case GTEXT_TYPED_UNIT: out = "CSSUnitValue"; break;
  case GTEXT_TYPED_STYLE: out = "CSSStyleValue"; break;
  case GTEXT_TYPED_UNPARSED: out = "CSSUnparsedValue"; break;
  case GTEXT_TYPED_IMAGE: out = "CSSImageValue"; break;
  default: {
    std::string op = gtext_typed_math_operator(v) ? gtext_typed_math_operator(v) : "?";
    op[0] = (char)toupper((unsigned char)op[0]);
    out = "CSSMath" + op;
    break;
  }
  }
  out += "(" + std::string(s, n) + ")";
  gtext_typed_string_free(nullptr, s);
  gtext_typed_release(v);
  return out;
}

// "For both specified and computed values: 1. If the value is auto, reify an identifier ... 2. If the value is a <length> or <percentage>, reify a numeric value" ('width'); Chromium 156 answers the same.
TEST(TypedReify, WidthIsAKeywordOrANumericValue) {
  EXPECT_EQ(reify("width", "auto"), "CSSKeywordValue(auto)");
  EXPECT_EQ(reify("width", "50%"), "CSSUnitValue(50%)");
  EXPECT_EQ(reify("width", "12px"), "CSSUnitValue(12px)");
  EXPECT_EQ(reify("width", "1in"), "CSSUnitValue(1in)") << "a declared value keeps its unit";
  EXPECT_EQ(reify("width", "1in", true), "CSSUnitValue(96px)") << "a computed value is in the canonical unit with the number scaled";
  EXPECT_EQ(reify("width", "calc(1px + 2em)"), "CSSMathSum(calc(1px + 2em))");
  EXPECT_EQ(reify("width", "inherit"), "CSSKeywordValue(inherit)") << "a CSS-wide keyword is a keyword value for every property";
  EXPECT_EQ(reify("height", "initial"), "CSSKeywordValue(initial)");
}

TEST(TypedReify, NumericAndKeywordProperties) {
  EXPECT_EQ(reify("opacity", "0.5"), "CSSUnitValue(0.5)");
  EXPECT_EQ(reify("display", "block"), "CSSKeywordValue(block)");
  EXPECT_EQ(reify("margin-top", "auto"), "CSSKeywordValue(auto)");
  EXPECT_EQ(reify("margin-top", "3px"), "CSSUnitValue(3px)");
  EXPECT_EQ(reify("line-height", "normal"), "CSSKeywordValue(normal)");
  EXPECT_EQ(reify("line-height", "1.5"), "CSSUnitValue(1.5)");
  // vertical-align is a shorthand since CSS Inline 3, and the pinned vertical-align.html expects a plain CSSStyleValue of every value of it
  EXPECT_EQ(reify("vertical-align", "baseline"), "CSSStyleValue(baseline)");
  EXPECT_EQ(reify("vertical-align", "middle"), "CSSStyleValue(middle)");
  EXPECT_EQ(reify("vertical-align", "5px"), "CSSStyleValue(5px)");
  // a property the draft's list has no rule for is reified by what the value is (accent-color, hyphens, column-count ...), and a keyword is written in lower case
  EXPECT_EQ(reify("hyphens", "auto"), "CSSKeywordValue(auto)");
  EXPECT_EQ(reify("column-count", "3"), "CSSUnitValue(3)");
  EXPECT_EQ(reify("shape-rendering", "optimizeSpeed"), "CSSKeywordValue(optimizespeed)");
  EXPECT_EQ(reify("border-image-source", "url(a.png)").substr(0, 13), "CSSImageValue");
  // a run of heads of the draft's list with one body between them is not a group: mix-blend-mode is not numeric with opacity, nor outline-width an identifier with outline-style
  EXPECT_EQ(reify("mix-blend-mode", "multiply"), "CSSKeywordValue(multiply)");
  EXPECT_EQ(reify("outline-width", "3px"), "CSSUnitValue(3px)");
  EXPECT_EQ(reify("font-weight", "bold"), "CSSKeywordValue(bold)");
  EXPECT_EQ(reify("font-weight", "700"), "CSSUnitValue(700)");
  EXPECT_EQ(reify("font-size", "large"), "CSSKeywordValue(large)");
  EXPECT_EQ(reify("font-size", "12px"), "CSSUnitValue(12px)");
  EXPECT_EQ(reify("border-top-width", "thin"), "CSSKeywordValue(thin)");
  EXPECT_EQ(reify("border-top-width", "3px"), "CSSUnitValue(3px)");
  EXPECT_EQ(reify("padding-left", "2em"), "CSSUnitValue(2em)") << "'padding-left' is the same as 'padding-top'";
  EXPECT_EQ(reify("block-size", "auto"), "CSSKeywordValue(auto)") << "'block-size' is the same as 'width'";
}

// "If the value is currentcolor, reify an identifier ... Otherwise, reify as a CSSStyleValue" ('color'); the pinned pages treat <color> as unsupported in level 1 (runUnsupportedPropertyTests).
TEST(TypedReify, AColorIsAKeywordOrAPlainStyleValue) {
  EXPECT_EQ(reify("color", "currentcolor"), "CSSKeywordValue(currentcolor)");
  EXPECT_EQ(reify("color", "red"), "CSSStyleValue(red)");
  EXPECT_EQ(reify("background-color", "blue"), "CSSStyleValue(blue)");
}

// A value no step of the property takes, and a list the draft says is a CSSStyleValue: "reify as a CSSStyleValue".
TEST(TypedReify, WhatNoRuleTakesIsAPlainStyleValue) {
  EXPECT_EQ(reify("margin", "1px 2px"), "CSSStyleValue(1px 2px)");
  EXPECT_EQ(reify("will-change", "opacity"), "CSSStyleValue(opacity)");
  EXPECT_EQ(reify("will-change", "auto"), "CSSKeywordValue(auto)");
}

// Where Chromium 156 and the draft differ the draft is followed: a <self-position> with no overflow position is an identifier (Chromium: a CSSStyleValue), and `repeat no-repeat` for
// 'background-repeat' is the identifier repeat-x (Chromium: a CSSStyleValue of the text repeat-x).
TEST(TypedReify, TheDraftIsFollowedWhereChromiumDiffers) {
  EXPECT_EQ(reify("align-items", "center"), "CSSKeywordValue(center)");
  EXPECT_EQ(reify("align-items", "first baseline"), "CSSKeywordValue(baseline)");
  EXPECT_EQ(reify("align-items", "normal"), "CSSKeywordValue(normal)");
  EXPECT_EQ(reify("background-repeat", "repeat no-repeat"), "CSSKeywordValue(repeat-x)");
  EXPECT_EQ(reify("background-repeat", "no-repeat repeat"), "CSSKeywordValue(repeat-y)");
  EXPECT_EQ(reify("background-repeat", "repeat repeat"), "CSSKeywordValue(repeat)");
  EXPECT_EQ(reify("background-repeat", "space"), "CSSKeywordValue(space)");
}

// The properties the pinned draft gives no body (will-change, word-spacing, writing-mode, x, y, z-index) answer as Chromium 156 does.
TEST(TypedReify, ThePropertiesTheDraftLeavesWithoutABodyAnswerAsChromiumDoes) {
  EXPECT_EQ(reify("z-index", "auto"), "CSSKeywordValue(auto)");
  EXPECT_EQ(reify("z-index", "3"), "CSSUnitValue(3)");
  EXPECT_EQ(reify("word-spacing", "normal"), "CSSKeywordValue(normal)");
  EXPECT_EQ(reify("word-spacing", "3px"), "CSSUnitValue(3px)");
  EXPECT_EQ(reify("writing-mode", "vertical-rl"), "CSSKeywordValue(vertical-rl)");
}

// "reify an image", "reify a url": a CSSImageValue, opaque; "reify a position": a plain CSSStyleValue (CSSPositionValue was dropped from the level); a var() and a custom property: unparsed.
TEST(TypedReify, ImagesPositionsAndTokens) {
  EXPECT_EQ(reify("background-image", "linear-gradient(red, blue)"), "CSSImageValue(linear-gradient(red, blue))");
  EXPECT_EQ(reify("background-image", "url(a.png)"), "CSSImageValue(url(\"a.png\"))");
  EXPECT_EQ(reify("background-image", "none"), "CSSKeywordValue(none)");
  EXPECT_EQ(reify("list-style-image", "url(a.png)"), "CSSImageValue(url(\"a.png\"))");
  EXPECT_EQ(reify("mask-image", "none"), "CSSKeywordValue(none)");
  EXPECT_EQ(reify("background-position", "left 10px top 20%"), "CSSStyleValue(left 10px top 20%)");
  EXPECT_EQ(reify("width", "var(--w)"), "CSSUnparsedValue(var(--w))") << "a var() is an unparsed value, whatever the property";
  EXPECT_EQ(reify("--x", "1px"), "CSSUnparsedValue(1px)") << "so is the value of a custom property";
}

// "reify as a CSSStyleValue ... whose [[associatedProperty]] is set to the property".
TEST(TypedReify, APlainStyleValueKnowsItsProperty) {
  GTEXT_Typed_Value * v = nullptr;
  ASSERT_EQ(gtext_typed_style_new(nullptr, "margin", 6, "1px 2px", 7, &v), GTEXT_CSS_OK);
  EXPECT_STREQ(gtext_typed_style_property(v), "margin");
  EXPECT_FALSE(gtext_typed_is_numeric(v));
  EXPECT_EQ(gtext_typed_kind(v), GTEXT_TYPED_STYLE);
  gtext_typed_release(v);
}

}  // namespace
