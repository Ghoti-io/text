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
 * CSS Typed OM, the computed StylePropertyMap (css_typed.h, gtext_typed_computed_*): `get`, `getAll`, `has`, the keys and their order, the computed values against the resolved ones, and an element with no
 * style. The rows are those of the pinned web-platform-tests pages in the directory computed of the-stylepropertymap.
 */

#include <algorithm>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "cssom_computed_test_support.h"

using namespace cc;

namespace {

using V = GTEXT_Typed_Value *;

const char * kPage =
    "<!DOCTYPE html><html><head><style id=s>"
    "#t{height:10px;--foo:auto;width:50%;margin:1px 2px 3px 4px;transition-duration:1s,2s;position:sticky;color:red;padding-top:1in} #u{--A:A;--C:C;--B:B;--\\1F4A9:x}"
    "</style></head><body><div id=t style=\"top:5px;--bar:5\"><p id=u>x</p></div></body></html>";

std::string describe(V v) {
  const char * kind = "CSSMathValue";
  switch (gtext_typed_kind(v)) {
  case GTEXT_TYPED_KEYWORD: kind = "CSSKeywordValue"; break;
  case GTEXT_TYPED_UNIT: kind = "CSSUnitValue"; break;
  case GTEXT_TYPED_STYLE: kind = "CSSStyleValue"; break;
  case GTEXT_TYPED_UNPARSED: kind = "CSSUnparsedValue"; break;
  default: break;
  }
  char * s = nullptr;
  size_t n = 0;
  EXPECT_EQ(gtext_typed_to_string(v, &s, &n), GTEXT_CSS_OK);
  const std::string out = std::string(kind) + "(" + std::string(s, n) + ")";
  gtext_typed_string_free(nullptr, s);
  return out;
}

std::string tget(GTEXT_CSSOM_Decl * d, const std::string & p) {
  V v = nullptr;
  const GTEXT_CSS_Status st = gtext_typed_computed_get(nullptr, d, p.data(), p.size(), &v);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + (gtext_typed_error_name(st) ? gtext_typed_error_name(st) : gtext_css_status_string(st)) + ">";
  }
  if (!v) {
    return "undefined";
  }
  const std::string out = describe(v);
  gtext_typed_release(v);
  return out;
}

std::string tall(GTEXT_CSSOM_Decl * d, const std::string & p) {
  V * list = nullptr;
  size_t n = 0;
  const GTEXT_CSS_Status st = gtext_typed_computed_get_all(nullptr, d, p.data(), p.size(), &list, &n);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + (gtext_typed_error_name(st) ? gtext_typed_error_name(st) : gtext_css_status_string(st)) + ">";
  }
  std::string out = "[";
  for (size_t i = 0; i < n; i++) {
    out += (i ? ", " : "") + describe(list[i]);
  }
  gtext_typed_list_free(nullptr, list, n);
  return out + "]";
}

std::string thas(GTEXT_CSSOM_Decl * d, const std::string & p) {
  bool b = false;
  const GTEXT_CSS_Status st = gtext_typed_computed_has(d, p.data(), p.size(), &b);
  return st != GTEXT_CSS_OK ? std::string("<") + (gtext_typed_error_name(st) ? gtext_typed_error_name(st) : "?") + ">" : b ? "true" : "false";
}

std::vector<std::string> tkeys(GTEXT_CSSOM_Decl * d) {
  char ** k = nullptr;
  size_t n = 0;
  EXPECT_EQ(gtext_typed_computed_keys(nullptr, d, &k, &n), GTEXT_CSS_OK);
  std::vector<std::string> out;
  for (size_t i = 0; i < n; i++) {
    out.push_back(k[i]);
  }
  gtext_typed_keys_free(nullptr, k, n);
  return out;
}

}  // namespace

// computed.tentative.html, get.html
TEST(TypedComputed, ValuesAreComputedNotResolved) {
  Cs m(kPage);
  Decl d = m.computed("#t");
  EXPECT_EQ(tget(d.d, "height"), "CSSUnitValue(10px)");
  EXPECT_EQ(tget(d.d, "top"), "CSSUnitValue(5px)") << "from the inline style";
  EXPECT_EQ(tget(d.d, "wIdTh"), "CSSUnitValue(50%)") << "the computed value: a percentage, not the resolved length";
  EXPECT_EQ(tget(d.d, "--foo"), "CSSUnparsedValue(auto)");
  EXPECT_EQ(tget(d.d, "--bar"), "CSSUnparsedValue(5)");
  EXPECT_EQ(tget(d.d, "--Foo"), "undefined") << "a custom property name is case-sensitive";
  EXPECT_EQ(tget(d.d, "transition-duration"), "CSSUnitValue(1s)") << "a list-valued property: the first";
  EXPECT_EQ(tall(d.d, "transition-duration"), "[CSSUnitValue(1s), CSSUnitValue(2s)]");
  EXPECT_EQ(tget(d.d, "position"), "CSSKeywordValue(sticky)");
  EXPECT_EQ(tget(d.d, "padding-top"), "CSSUnitValue(96px)") << "a computed absolute length is in the canonical unit";
  EXPECT_EQ(tget(d.d, "lemon"), "<TypeError>");
  EXPECT_EQ(tget(d.d, "z-index"), "CSSKeywordValue(auto)") << "an initial value is a computed value";
}

// css-color/relative-color-with-system-color.html. Color 5, 10.2: a relative color that uses currentcolor computes to the function with its origin resolved, so that a child inherits the
// keyword; the resolved origin has the scheme's side of a light-dark(), and a calculation that needs nothing of the origin is a number.
TEST(TypedComputed, ARelativeColorOfCurrentcolorKeepsItsFunctionWithTheOriginResolved) {
  Cs m("<!DOCTYPE html><html><head><style>#t{background-color:hsl(from light-dark(currentColor, red) h s calc(32 + l))} #u{background-color:hsl(from light-dark(currentColor, red) h s sibling-index())}"
       " #v{color-scheme:dark;background-color:hsl(from light-dark(currentColor, red) h s l)}</style></head><body><div id=t></div><div id=u></div><div id=v></div></body></html>");
  EXPECT_EQ(tget(m.computed("#t").d, "background-color"), "CSSStyleValue(hsl(from currentcolor h s calc(32 + l)))");
  EXPECT_EQ(tget(m.computed("#u").d, "background-color"), "CSSStyleValue(hsl(from currentcolor h s 2))") << "the second child of the body";
  EXPECT_EQ(tget(m.computed("#v").d, "background-color"), "CSSStyleValue(color(srgb 1 0 0))") << "the dark side has no currentcolor left, so it is the absolute color";
}

// A property whose computed value no class holds is a CSSStyleValue of the computed text, not of the resolved one getComputedStyle() reads: `currentcolor` computes to itself (Color 4).
TEST(TypedComputed, AStyleValueOfAComputedValueIsTheComputedTextNotTheResolvedOne) {
  Cs m("<!DOCTYPE html><html><head><style>#t{column-rule-color:currentcolor; row-rule-color:red, blue; color:lime}</style></head><body><div id=t></div></body></html>");
  EXPECT_EQ(tget(m.computed("#t").d, "column-rule-color"), "CSSStyleValue(currentcolor)");
  EXPECT_EQ(tget(m.computed("#t").d, "row-rule-color"), "CSSStyleValue(rgb(255, 0, 0), rgb(0, 0, 255))");
}

// Gap Decorations 1: an inset is a <length-percentage>, and "the computed value of a length is the specified length resolved to an absolute length" (Values 4).
TEST(TypedComputed, AGapDecorationInsetComputesToAnAbsoluteLength) {
  Cs m("<!DOCTYPE html><html><head><style>#t{font-size:40px; column-rule-inset-cap-start:0.5em; row-rule-inset-junction-end:calc(0.5em + 10px); column-rule-inset-cap-end:25%}</style></head><body><div id=t></div></body></html>");
  EXPECT_EQ(tget(m.computed("#t").d, "column-rule-inset-cap-start"), "CSSUnitValue(20px)");
  EXPECT_EQ(tget(m.computed("#t").d, "row-rule-inset-junction-end"), "CSSUnitValue(30px)");
  EXPECT_EQ(tget(m.computed("#t").d, "column-rule-inset-cap-end"), "CSSUnitValue(25%)") << "a percentage is of the gap, which only layout has";
}

// get-shorthand.html, getAll-shorthand.html, has.tentative.html
TEST(TypedComputed, ShorthandsAndHas) {
  Cs m(kPage);
  Decl d = m.computed("#t");
  EXPECT_EQ(tget(d.d, "margin").substr(0, 15), "CSSStyleValue(1") << tget(d.d, "margin");
  EXPECT_EQ(tall(d.d, "margin").substr(0, 16), "[CSSStyleValue(1");
  Decl u = m.computed("#u");
  EXPECT_EQ(tget(u.d, "margin").substr(0, 14), "CSSStyleValue(") << "a shorthand of the initial style is a base CSSStyleValue too";
  EXPECT_EQ(thas(d.d, "width"), "true");
  EXPECT_EQ(thas(d.d, "wIdTh"), "true");
  EXPECT_EQ(thas(d.d, "margin"), "true");
  EXPECT_EQ(thas(d.d, "--foo"), "true");
  EXPECT_EQ(thas(d.d, "--Foo"), "false");
  EXPECT_EQ(thas(d.d, "transition-duration"), "true");
  EXPECT_EQ(thas(d.d, "lemon"), "<TypeError>");
}

// iterable.tentative.html: "StylePropertyMap iterates properties in correct order"
TEST(TypedComputed, KeysAreTheLonghandsThenTheCustomProperties) {
  Cs m(kPage);
  Decl d = m.computed("#u");
  const std::vector<std::string> k = tkeys(d.d);
  ASSERT_GT(k.size(), 400u);
  size_t first_custom = k.size();
  for (size_t i = 0; i < k.size(); i++) {
    if (k[i].compare(0, 2, "--") == 0) {
      first_custom = i;
      break;
    }
  }
  ASSERT_LT(first_custom, k.size());
  const std::vector<std::string> customs(k.begin() + first_custom, k.end());
  ASSERT_GE(customs.size(), 4u);
  for (size_t i = 0; i < first_custom; i++) {
    EXPECT_NE(k[i].compare(0, 2, "--"), 0) << k[i];
    if (i > 0 && k[i - 1][0] != '-' && k[i][0] != '-') {
      EXPECT_LT(k[i - 1], k[i]) << "increasing order";
    }
    if (i > 0 && k[i][0] != '-') {
      EXPECT_NE(k[i - 1][0], '-') << "a standard name after a vendor-prefixed one: " << k[i - 1] << " " << k[i];
    }
  }
  for (size_t i = 1; i < customs.size(); i++) {
    EXPECT_LT(customs[i - 1], customs[i]) << "custom properties in increasing code-point order";
  }
  EXPECT_NE(std::find(customs.begin(), customs.end(), "--A"), customs.end());
  EXPECT_NE(std::find(customs.begin(), customs.end(), "--\xF0\x9F\x92\xA9"), customs.end());
  for (const std::string & name : k) {
    EXPECT_EQ(thas(d.d, name), "true") << name;
  }
}

// iterable.tentative.html, its five tests: each makes an element with a style attribute under the body. The fifth expects the order of UTF-16 code units; the specification sorts custom
// properties "in increasing code-point order", which puts U+F900 before U+1F4A9, and that is what is asserted.
TEST(TypedComputed, ThePinnedIterableTests) {
  auto page = [](const char * style) { return std::string("<!DOCTYPE html><html><head></head><body><div id=t style=\"") + style + "\"></div></body></html>"; };
  {
    Cs m(page("--A: A; width: 10px; --C: C; transition-duration: 1s, 2s; color: red; --B: B;"));
    Decl body = m.computed("body");
    std::vector<std::string> expected;
    for (size_t i = 0; i < length(body.d); i++) {
      expected.push_back(item(body.d, i));
    }
    ASSERT_GT(expected.size(), 400u);
    // The page's comparePropertyNames: a name that starts with '-' after every other, then by code unit.
    std::sort(expected.begin(), expected.end(), [](const std::string & a, const std::string & b) {
      return (a[0] == '-') == (b[0] == '-') ? a < b : b[0] == '-';
    });
    expected.insert(expected.end(), {"--A", "--B", "--C"});
    EXPECT_EQ(tkeys(m.computed("#t").d), expected);
  }
  {
    Cs m(page("width: 10px; transition-duration: 1s, 2s; height: 20px"));
    Decl d = m.computed("#t");
    EXPECT_EQ(tall(d.d, "width"), "[CSSUnitValue(10px)]");
    EXPECT_EQ(tall(d.d, "transition-duration"), "[CSSUnitValue(1s), CSSUnitValue(2s)]");
  }
  {
    Cs m(page("--A: A; --C: C; color: red; --B: B;"));
    Decl d = m.computed("#t");
    EXPECT_EQ(tall(d.d, "--A"), "[CSSUnparsedValue(A)]");
    EXPECT_EQ(tall(d.d, "--B"), "[CSSUnparsedValue(B)]");
    EXPECT_EQ(tall(d.d, "--C"), "[CSSUnparsedValue(C)]");
  }
  {
    Cs m(page("--\xEF\xA4\x80: \xEF\xA4\x80; --\xF0\x9F\x92\xA9: \xF0\x9F\x92\xA9;"));
    const std::vector<std::string> k = tkeys(m.computed("#t").d);
    ASSERT_GE(k.size(), 2u);
    EXPECT_EQ(k[k.size() - 2], "--\xEF\xA4\x80");
    EXPECT_EQ(k[k.size() - 1], "--\xF0\x9F\x92\xA9");
  }
}

// get-disconnected-element.html, getAll-disconnected-element-crash.html
TEST(TypedComputed, AnElementWithNoStyleHasNoEntries) {
  Cs m(kPage);
  GTEXT_Markup_Node * loose = make(m.markup(), "p");
  GTEXT_CSSOM_Decl * raw = nullptr;
  ASSERT_EQ(gtext_cssom_computed_style(m.d(), gtext_css_markup_handle(loose), nullptr, 0, &raw), GTEXT_CSS_OK);
  Decl d(raw);
  EXPECT_EQ(tget(d.d, "width"), "undefined");
  EXPECT_EQ(tall(d.d, "margin"), "[]");
  EXPECT_EQ(thas(d.d, "width"), "false");
  EXPECT_TRUE(tkeys(d.d).empty());
  EXPECT_EQ(tget(d.d, "lemon"), "<TypeError>");
  detach(loose);
  gtext_markup_node_free(loose);
}

TEST(TypedComputed, OnlyAComputedDeclarationIsAComputedMap) {
  cot::Doc doc;
  cot::Decl decl(doc);
  V v = nullptr;
  EXPECT_EQ(gtext_typed_computed_get(nullptr, decl.d, "width", 5, &v), GTEXT_CSS_E_INVALID);
}

// Failing every allocation in turn.
TEST(TypedComputed, EveryAllocationMayFail) {
  for (int op = 0; op < 4; op++) {
    size_t failures = 0;
    for (size_t n = 1; n < 6000; n++) {
      FaultAllocator fa;
      bool failed = false;
      GTEXT_CSS_Status st = GTEXT_CSS_OK;
      {
        Cs m(kPage);
        Decl d = m.computed("#t");
        V * list = nullptr;
        size_t count = 0;
        char ** k = nullptr;
        V one = nullptr;
        fa.arm(n);
        if (op == 0) {
          st = gtext_typed_computed_get_all(&fa.alloc, d.d, "width", 5, &list, &count);
        }
        else if (op == 1) {
          st = gtext_typed_computed_get_all(&fa.alloc, d.d, "transition-duration", 19, &list, &count);
        }
        else if (op == 2) {
          st = gtext_typed_computed_get(&fa.alloc, d.d, "--foo", 5, &one);
        }
        else {
          st = gtext_typed_computed_keys(&fa.alloc, d.d, &k, &count);
        }
        failed = fa.failed;
        fa.disarm();
        gtext_typed_list_free(&fa.alloc, list, op == 3 ? 0 : count);
        gtext_typed_release(one);
        gtext_typed_keys_free(&fa.alloc, k, count);
      }
      EXPECT_TRUE(fa.live.empty()) << op << " " << n << ": " << fa.live.size() << " left";
      if (!failed) {
        EXPECT_EQ(st, GTEXT_CSS_OK) << op;
        break;
      }
      failures++;
      EXPECT_EQ(st, GTEXT_CSS_E_OOM) << op << " " << n;
    }
    EXPECT_GT(failures, 0u) << op;
  }
}
