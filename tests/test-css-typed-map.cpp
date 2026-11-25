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
 * CSS Typed OM, the StylePropertyMap of a declaration (css_typed.h): `get`, `getAll`, `has`, `size`, the order of the entries, `set`, `append`, `delete` and `clear`. The rows are those of the pinned
 * web-platform-tests pages the directories declared and inline of the-stylepropertymap.
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/text/css.h>

#include "cssom_test_support.h"

namespace {

using V = GTEXT_Typed_Value *;

const char * err(GTEXT_CSS_Status st) {
  const char * n = gtext_typed_error_name(st);
  return n ? n : gtext_css_status_string(st);
}

std::string describe(V v) {
  const char * kind = "CSSMathValue";
  switch (gtext_typed_kind(v)) {
  case GTEXT_TYPED_KEYWORD: kind = "CSSKeywordValue"; break;
  case GTEXT_TYPED_UNIT: kind = "CSSUnitValue"; break;
  case GTEXT_TYPED_STYLE: kind = "CSSStyleValue"; break;
  case GTEXT_TYPED_UNPARSED: kind = "CSSUnparsedValue"; break;
  case GTEXT_TYPED_IMAGE: kind = "CSSImageValue"; break;
  case GTEXT_TYPED_TRANSFORM: kind = "CSSTransformValue"; break;
  default: break;
  }
  char * s = nullptr;
  size_t n = 0;
  EXPECT_EQ(gtext_typed_to_string(v, &s, &n), GTEXT_CSS_OK);
  const std::string out = std::string(kind) + "(" + std::string(s, n) + ")";
  gtext_typed_string_free(nullptr, s);
  return out;
}

struct Map {
  cot::Doc doc;
  cot::Decl decl;
  explicit Map(const std::string & css = "") : decl(doc) {
    EXPECT_EQ(gtext_cssom_decl_set_css_text(decl.d, css.data(), css.size(), nullptr), GTEXT_CSS_OK);
    doc.events.clear();
  }
  std::string get(const std::string & p) {
    V v = nullptr;
    const GTEXT_CSS_Status st = gtext_typed_map_get(nullptr, decl.d, p.data(), p.size(), &v);
    if (st != GTEXT_CSS_OK) {
      return std::string("<") + err(st) + ">";
    }
    if (!v) {
      return "undefined";
    }
    const std::string out = describe(v);
    gtext_typed_release(v);
    return out;
  }
  std::string all(const std::string & p) {
    V * list = nullptr;
    size_t n = 0;
    const GTEXT_CSS_Status st = gtext_typed_map_get_all(nullptr, decl.d, p.data(), p.size(), &list, &n);
    if (st != GTEXT_CSS_OK) {
      return std::string("<") + err(st) + ">";
    }
    std::string out = "[";
    for (size_t i = 0; i < n; i++) {
      out += (i ? ", " : "") + describe(list[i]);
    }
    gtext_typed_list_free(nullptr, list, n);
    return out + "]";
  }
  std::string has(const std::string & p) {
    bool b = false;
    const GTEXT_CSS_Status st = gtext_typed_map_has(decl.d, p.data(), p.size(), &b);
    return st != GTEXT_CSS_OK ? std::string("<") + err(st) + ">" : b ? "true" : "false";
  }
  std::string keys() {
    size_t n = 0;
    EXPECT_EQ(gtext_typed_map_size(decl.d, &n), GTEXT_CSS_OK);
    std::string out;
    for (size_t i = 0; i < n; i++) {
      char * k = nullptr;
      size_t len = 0;
      EXPECT_EQ(gtext_typed_map_key_at(decl.d, i, &k, &len), GTEXT_CSS_OK);
      out += (i ? " " : "") + cot::take(reinterpret_cast<css_obj *>(decl.d)->core, k);
    }
    return out;
  }
  std::string css() {
    return cot::text_of(decl.d);
  }
};

GTEXT_Typed_Map_Arg value(V v) {
  return {v, nullptr, 0};
}
GTEXT_Typed_Map_Arg text(const char * s) {
  return {nullptr, s, strlen(s)};
}
V px(double n) {
  V v = nullptr;
  EXPECT_EQ(gtext_typed_unit_new(nullptr, n, "px", 2, &v), GTEXT_CSS_OK);
  return v;
}
V unit(double n, const char * u) {
  V v = nullptr;
  EXPECT_EQ(gtext_typed_unit_new(nullptr, n, u, strlen(u), &v), GTEXT_CSS_OK);
  return v;
}

struct Hold {
  std::vector<V> held;
  V operator()(V v) {
    held.push_back(v);
    return v;
  }
  ~Hold() {
    for (V v : held) {
      gtext_typed_release(v);
    }
  }
};

std::string set(Map & m, const std::string & p, std::vector<GTEXT_Typed_Map_Arg> args) {
  const GTEXT_CSS_Status st = gtext_typed_map_set(m.decl.d, p.data(), p.size(), args.data(), args.size());
  return st == GTEXT_CSS_OK ? "ok" : std::string("<") + err(st) + ">";
}
std::string append(Map & m, const std::string & p, std::vector<GTEXT_Typed_Map_Arg> args) {
  const GTEXT_CSS_Status st = gtext_typed_map_append(m.decl.d, p.data(), p.size(), args.data(), args.size());
  return st == GTEXT_CSS_OK ? "ok" : std::string("<") + err(st) + ">";
}

}  // namespace

// declared/get.html, inline/get.html, get-invalid.html, get-shorthand.html
TEST(TypedMap, Get) {
  Map m("--foo: auto; --bar: 10px");
  EXPECT_EQ(m.get("--Foo"), "undefined") << "a custom property name is case-sensitive";
  EXPECT_EQ(m.get("--foo"), "CSSUnparsedValue(auto)");
  EXPECT_EQ(m.get("width"), "undefined");
  Map w("width: 10px; transition-duration: 1s, 2s; height: 10px;");
  EXPECT_EQ(w.get("width"), "CSSUnitValue(10px)");
  EXPECT_EQ(w.get("wIdTh"), "CSSUnitValue(10px)") << "not case-sensitive";
  EXPECT_EQ(w.get("transition-duration"), "CSSUnitValue(1s)") << "a list-valued property: the first";
  EXPECT_EQ(w.get("lemon"), "<TypeError>");
  EXPECT_EQ(w.get(""), "<TypeError>");
  Map s("margin: 1px 2px 3px 4px");
  EXPECT_EQ(s.get("margin"), "CSSStyleValue(1px 2px 3px 4px)") << "a shorthand written out whole is a base CSSStyleValue";
  Map part("margin-top: 1px");
  EXPECT_EQ(part.get("margin"), "undefined") << "a shorthand that is partly set is not there";
  EXPECT_EQ(part.get("margin-top"), "CSSUnitValue(1px)");
  Map v("width: var(--w)");
  EXPECT_EQ(v.get("width"), "CSSUnparsedValue(var(--w))");
  Map k("display: inherit");
  EXPECT_EQ(k.get("display"), "CSSKeywordValue(inherit)");
}

TEST(TypedMap, GetAllAndHas) {
  Map w("width: 10px; --foo: auto; transition-duration: 1s, 2s");
  EXPECT_EQ(w.all("transition-duration"), "[CSSUnitValue(1s), CSSUnitValue(2s)]");
  EXPECT_EQ(w.all("width"), "[CSSUnitValue(10px)]");
  EXPECT_EQ(w.all("height"), "[]");
  EXPECT_EQ(w.all("lemon"), "<TypeError>");
  EXPECT_EQ(w.has("height"), "false");
  EXPECT_EQ(w.has("--Foo"), "false");
  EXPECT_EQ(w.has("margin"), "false");
  EXPECT_EQ(w.has("width"), "true");
  EXPECT_EQ(w.has("wIdTh"), "true");
  EXPECT_EQ(w.has("--foo"), "true");
  EXPECT_EQ(w.has("transition-duration"), "true");
  EXPECT_EQ(w.has("lemon"), "<TypeError>");
  Map s("margin: 1px 2px 3px 4px");
  EXPECT_EQ(s.all("margin"), "[CSSStyleValue(1px 2px 3px 4px)]");
  Map part("margin-top: 1px");
  EXPECT_EQ(part.all("margin"), "[]");
}

// iterable.tentative.html: "StylePropertyMap iterates properties in inline style order"
TEST(TypedMap, EntriesInDeclarationOrder) {
  Map e("");
  EXPECT_EQ(e.keys(), "");
  Map m("--A: A; width: 10px; --C: C; transition-duration: 1s, 2s; color: red; --B: B;");
  EXPECT_EQ(m.keys(), "--A width --C transition-duration color --B");
  size_t n = 0;
  EXPECT_EQ(gtext_typed_map_size(m.decl.d, &n), GTEXT_CSS_OK);
  EXPECT_EQ(n, 6u);
}

// set.tentative.html, set-shorthand.html
TEST(TypedMap, Set) {
  Hold h;
  Map m("");
  EXPECT_EQ(set(m, "width", {value(h(px(5)))}), "ok");
  EXPECT_EQ(m.get("width"), "CSSUnitValue(5px)");
  EXPECT_EQ(m.css(), "width: 5px;");
  EXPECT_EQ(m.doc.events.size(), 1u) << "one change, as setProperty() makes it";
  EXPECT_EQ(set(m, "WIDTH", {text("7px")}), "ok") << "a string is parsed";
  EXPECT_EQ(m.css(), "width: 7px;");
  EXPECT_EQ(set(m, "width", {text("10s")}), "<TypeError>");
  EXPECT_EQ(m.css(), "width: 7px;") << "a failed set changes nothing";
  EXPECT_EQ(set(m, "width", {value(h(unit(1, "deg")))}), "<TypeError>") << "a value that does not match the grammar";
  EXPECT_EQ(set(m, "width", {value(h(px(1))), value(h(px(2)))}), "<TypeError>") << "a single-valued property takes one value";
  EXPECT_EQ(set(m, "lemon", {value(h(px(1)))}), "<TypeError>");
  EXPECT_EQ(set(m, "transition", {text("opacity 1s"), text("width 2s")}), "<TypeError>") << "a shorthand is single-valued";
  EXPECT_EQ(set(m, "transition-duration", {value(h(unit(1, "s"))), value(h(unit(2, "s")))}), "ok");
  EXPECT_EQ(m.css(), "width: 7px; transition-duration: 1s, 2s;");
  EXPECT_EQ(set(m, "opacity", {value(h(unit(3, "number")))}), "ok") << "a number outside the range of the grammar";
  EXPECT_EQ(set(m, "width", {value(h(px(-5)))}), "ok") << "a negative width is a calculation of itself";
  EXPECT_NE(m.css().find("calc(-5px)"), std::string::npos) << m.css();
  // a plain CSSStyleValue is valid for the property it was made for only
  V margin = nullptr;
  Map s("margin: 1px 2px 3px 4px");
  EXPECT_EQ(gtext_typed_map_get(nullptr, s.decl.d, "margin", 6, &margin), GTEXT_CSS_OK);
  h(margin);
  EXPECT_EQ(set(m, "padding", {value(margin)}), "<TypeError>");
  EXPECT_EQ(set(m, "margin", {value(margin)}), "ok");
  EXPECT_NE(m.css().find("margin: 1px 2px 3px 4px"), std::string::npos) << m.css();
  EXPECT_EQ(set(m, "margin", {value(h(unit(0, "deg")))}), "<TypeError>");
  EXPECT_EQ(set(m, "margin", {text("10s")}), "<TypeError>");
  EXPECT_EQ(set(m, "margin", {text("1px 2px 3px 4px")}), "ok");
  // a keyword
  V auto_ = nullptr;
  ASSERT_EQ(gtext_typed_keyword_new(nullptr, "auto", 4, &auto_), GTEXT_CSS_OK);
  h(auto_);
  EXPECT_EQ(set(m, "width", {value(auto_)}), "ok");
  EXPECT_EQ(m.get("width"), "CSSKeywordValue(auto)");
  // no values removes
  EXPECT_EQ(set(m, "width", {}), "ok");
  EXPECT_EQ(m.get("width"), "undefined");
}

TEST(TypedMap, SetWithUnparsedValues) {
  Hold h;
  Map m("");
  V seg = nullptr;
  ASSERT_EQ(gtext_typed_string_new(nullptr, "var(--x)", 8, &seg), GTEXT_CSS_OK);
  h(seg);
  V un = nullptr;
  ASSERT_EQ(gtext_typed_unparsed_new(nullptr, &seg, 1, &un), GTEXT_CSS_OK);
  h(un);
  EXPECT_EQ(set(m, "width", {value(un)}), "ok");
  EXPECT_EQ(m.get("width"), "CSSUnparsedValue(var(--x))");
  EXPECT_EQ(set(m, "transition-duration", {value(un), value(h(unit(1, "s")))}), "<TypeError>") << "two or more values and an unparsed one";
  EXPECT_EQ(set(m, "--c", {value(un)}), "ok");
  EXPECT_EQ(set(m, "--c", {text("")}), "ok") << "a custom property may be written empty by a string";
}

// append.tentative.html
TEST(TypedMap, Append) {
  Hold h;
  Map m("transition-duration: 1s");
  EXPECT_EQ(append(m, "transition-duration", {value(h(unit(2, "s"))), text("3s")}), "ok");
  EXPECT_EQ(m.all("transition-duration"), "[CSSUnitValue(1s), CSSUnitValue(2s), CSSUnitValue(3s)]");
  EXPECT_EQ(append(m, "width", {value(h(px(1)))}), "<TypeError>") << "not list-valued";
  EXPECT_EQ(append(m, "--foo", {text("a")}), "<TypeError>");
  EXPECT_EQ(append(m, "transition-duration", {text("var(--a)")}), "<TypeError>") << "a var() among the values";
  EXPECT_EQ(append(m, "transition-duration", {text("inherit")}), "<TypeError>") << "a CSS-wide keyword is the whole value";
  V initial = nullptr;
  ASSERT_EQ(gtext_typed_keyword_new(nullptr, "initial", 7, &initial), GTEXT_CSS_OK);
  h(initial);
  EXPECT_EQ(append(m, "transition-duration", {value(initial)}), "<TypeError>");
  EXPECT_EQ(append(m, "transition-duration", {text("1s"), text("unset")}), "<TypeError>");
  EXPECT_EQ(append(m, "transition-duration", {value(h(unit(1, "deg")))}), "<TypeError>");
  EXPECT_EQ(m.all("transition-duration"), "[CSSUnitValue(1s), CSSUnitValue(2s), CSSUnitValue(3s)]");
  Map e("");
  EXPECT_EQ(append(e, "transition-duration", {value(h(unit(2, "s")))}), "ok") << "to a property that is not there";
  EXPECT_EQ(e.css(), "transition-duration: 2s;");
  Map w("");
  EXPECT_EQ(append(w, "transition-duration", {text("inherit")}), "<TypeError>") << "a wide keyword, where no value precedes it to refuse the list";
  EXPECT_EQ(append(w, "transition-duration", {value(initial)}), "<TypeError>") << "the same, as a value";
  EXPECT_EQ(w.css(), "");
  Map v("transition-duration: var(--d)");
  EXPECT_EQ(append(v, "transition-duration", {value(h(unit(1, "s")))}), "<TypeError>") << "a value with var()";
}

// margin.html and background.html: a shorthand is not a number, a length or a calculation; a number is not a length though the text 0 is one; a list of what no class holds is one value
TEST(TypedMap, ShorthandsAndNumbersAndListsOfUnsupportedValues) {
  Hold h;
  Map m("");
  EXPECT_EQ(set(m, "margin", {value(h(px(1)))}), "<TypeError>") << "a shorthand takes no length";
  EXPECT_EQ(set(m, "margin-top", {value(h(unit(0, "number")))}), "<TypeError>") << "the number 0 is not a length";
  EXPECT_EQ(set(m, "margin-top", {value(h(px(0)))}), "ok");
  EXPECT_EQ(set(m, "orphans", {value(h(unit(-3.14, "number")))}), "ok") << "out of the range of the grammar: wrapped in a calculation";
  EXPECT_EQ(m.get("orphans"), "CSSMathValue(calc(-3.14))");
  Map l("will-change: contents, foo, scroll-position");
  EXPECT_EQ(l.get("will-change"), "CSSStyleValue(contents, foo, scroll-position)") << "every item, which setting it on another element keeps";
  EXPECT_EQ(l.all("will-change"), "[CSSStyleValue(contents, foo, scroll-position)]");
}

// A value set as an object is kept as the object has it and is that object again; the same text written by a string is parsed and written in its canonical form (opacity.html, column-rule-width.html,
// paint-order.html, grid-start-end.html, background-size.html, logical.html, set.tentative.html).
TEST(TypedMap, AValueSetAsAnObjectIsKeptAsAuthored) {
  Hold h;
  Map m("");
  EXPECT_EQ(set(m, "opacity", {value(h(unit(3.14, "percent")))}), "ok");
  EXPECT_EQ(m.css(), "opacity: 3.14%;");
  EXPECT_EQ(m.get("opacity"), "CSSUnitValue(3.14%)");
  EXPECT_EQ(set(m, "opacity", {text("3.14%")}), "ok");
  EXPECT_EQ(m.css(), "opacity: 0.0314;") << "a string is parsed, and the specified value written in its canonical form";
  EXPECT_EQ(m.get("opacity"), "CSSUnitValue(0.0314)");

  Map w("column-rule-width: thin");
  EXPECT_EQ(w.get("column-rule-width"), "CSSStyleValue(thin)") << "a value a style sheet wrote is a value of the whole list";
  V thin = nullptr;
  ASSERT_EQ(gtext_typed_keyword_new(nullptr, "thin", 4, &thin), GTEXT_CSS_OK);
  EXPECT_EQ(set(w, "column-rule-width", {value(h(thin))}), "ok");
  EXPECT_EQ(w.css(), "column-rule-width: thin;");
  EXPECT_EQ(w.get("column-rule-width"), "CSSKeywordValue(thin)") << "the same text, set as an object, is that object";
  EXPECT_EQ(set(w, "column-rule-width", {text("thin")}), "ok");
  EXPECT_EQ(w.get("column-rule-width"), "CSSStyleValue(thin)");

  EXPECT_EQ(Map("grid-row-start: auto").get("grid-row-start"), "CSSKeywordValue(auto)");
  EXPECT_EQ(Map("grid-row-start: 3").get("grid-row-start"), "CSSStyleValue(3)");
  EXPECT_EQ(Map("grid-row-end: span 2").get("grid-row-end"), "CSSStyleValue(span 2)");
  EXPECT_EQ(Map("paint-order: fill stroke").get("paint-order"), "CSSStyleValue(fill)");
  EXPECT_EQ(Map("anchor-scope: --a, --b").get("anchor-scope"), "CSSStyleValue(--a, --b)");
  EXPECT_EQ(Map("background-size: 3px").get("background-size"), "CSSUnitValue(3px)") << "the height of one length is auto";
  EXPECT_EQ(Map("background-size: 3px 4px").get("background-size"), "CSSStyleValue(3px 4px)");
  EXPECT_EQ(Map("font-size-adjust: ex-height 0.5").get("font-size-adjust"), "CSSUnitValue(0.5)");
  EXPECT_EQ(Map("border-inline-start-width: thin").get("border-inline-start-width"), "CSSKeywordValue(thin)") << "a logical longhand is a longhand";
  EXPECT_EQ(Map("transition-duration: 1s").get("transition-duration"), "CSSUnitValue(1s)");
  Map v("");
  EXPECT_EQ(set(v, "transition-duration", {text("1s"), text("var(--A)")}), "<TypeError>") << "a var() in one of two strings";
  Map f("");
  EXPECT_EQ(cot::set(f.decl.d, "font", "Caption").o.kind, GTEXT_CSSOM_CHANGED) << "a system font is kept as written";
  EXPECT_EQ(f.css(), "font: caption;");
  EXPECT_EQ(f.get("font"), "CSSStyleValue(caption)");
}

// The pinned crash tests of css-typed-om, which assert nothing but that nothing crashes: set-invalid-untyped-value-crash.html, set-css-wide-in-custom-property-crash.html, the two
// crashtests/chrome-575201*.js, cssInvertValue-zero.html, cssTransform-Internal-value.html and perspective-typed-arithmetic-crash.html.
TEST(TypedMap, ThePinnedCrashTests) {
  Hold h;
  Map m("");
  for (const char * e : {"var()", "var(,)", "var(0)", "env()", "env(,)", "env(0)", "attr()", "attr(,)", "attr(0)", "if()", "if(,)", "if(0)", "--f()", "--f(,)", "--f(0)", "thing!!!", "var(--x) !important",
           "if(supports(list-style-type: disc): 13px)", "if(supports(animation: a): 1px)"}) {
    V text_value = nullptr;
    V unparsed = nullptr;
    ASSERT_EQ(gtext_typed_string_new(nullptr, e, strlen(e), &text_value), GTEXT_CSS_OK) << e;
    ASSERT_EQ(gtext_typed_unparsed_new(nullptr, &text_value, 1, &unparsed), GTEXT_CSS_OK) << e;
    gtext_typed_release(text_value);
    set(m, "width", {value(h(unparsed))});
    m.get("width");
    char * out = nullptr;
    size_t n = 0;
    EXPECT_EQ(gtext_typed_to_string(unparsed, &out, &n), GTEXT_CSS_OK) << e;
    gtext_typed_string_free(nullptr, out);
  }
  for (const char * k : {"initial", "inherit", "unset", "revert", "revert-layer"}) {
    V v = nullptr;
    ASSERT_EQ(gtext_typed_keyword_new(nullptr, k, strlen(k), &v), GTEXT_CSS_OK);
    set(m, "--x", {value(h(v))});
    m.get("--x");
  }
  const GTEXT_Typed_Numberish zero{0, nullptr};
  V inverted = nullptr;
  ASSERT_EQ(gtext_typed_math_new(nullptr, GTEXT_TYPED_INVERT, &zero, 1, &inverted), GTEXT_CSS_OK);
  h(inverted);
  V converted = nullptr;
  gtext_typed_numeric_to(inverted, "number", 6, &converted);
  gtext_typed_release(converted);
  const GTEXT_Typed_Numberish nz{0, nullptr};
  const GTEXT_Typed_Numberish ni{0, inverted};
  V rotate = nullptr;
  ASSERT_EQ(gtext_typed_rotate3d_new(nullptr, &ni, &nz, &nz, h(unit(0, "deg")), &rotate), GTEXT_CSS_OK);
  char * out = nullptr;
  size_t n = 0;
  for (V v : {inverted, h(rotate)}) {
    EXPECT_EQ(gtext_typed_to_string(v, &out, &n), GTEXT_CSS_OK);
    gtext_typed_string_free(nullptr, out);
  }
  V one = h(px(1));
  V ratio = nullptr;
  const GTEXT_Typed_Numberish by{0, one};
  ASSERT_EQ(gtext_typed_numeric_op(one, GTEXT_TYPED_OP_DIV, &by, 1, &ratio), GTEXT_CSS_OK);
  V product = nullptr;
  const GTEXT_Typed_Numberish by2{0, h(ratio)};
  ASSERT_EQ(gtext_typed_numeric_op(one, GTEXT_TYPED_OP_MUL, &by2, 1, &product), GTEXT_CSS_OK);
  V translate = nullptr;
  ASSERT_EQ(gtext_typed_translate_new(nullptr, h(product), one, one, &translate), GTEXT_CSS_OK);
  EXPECT_EQ(gtext_typed_to_string(h(translate), &out, &n), GTEXT_CSS_OK);
  gtext_typed_string_free(nullptr, out);
}

// delete.html, delete-invalid.html, delete-shorthand.html, clear.html
TEST(TypedMap, DeleteAndClear) {
  Map m("width: 1px; height: 2px; margin: 3px");
  EXPECT_EQ(gtext_typed_map_delete(m.decl.d, "WIDTH", 5), GTEXT_CSS_OK);
  EXPECT_EQ(m.has("width"), "false");
  EXPECT_EQ(gtext_typed_map_delete(m.decl.d, "lemon", 5), GTEXT_CSS_E_TYPE_ERROR);
  EXPECT_EQ(gtext_typed_map_delete(m.decl.d, "margin", 6), GTEXT_CSS_OK);
  EXPECT_EQ(m.css(), "height: 2px;") << "a shorthand removes its longhands";
  EXPECT_EQ(gtext_typed_map_delete(m.decl.d, "margin", 6), GTEXT_CSS_OK) << "and is a no-op when it is not there";
  EXPECT_EQ(gtext_typed_map_clear(m.decl.d), GTEXT_CSS_OK);
  EXPECT_EQ(m.css(), "");
}

// Failing every allocation in turn (the document's and the objects'): the call says so and the declaration is as it was.
TEST(TypedMap, EveryAllocationMayFail) {
  for (int op = 0; op < 4; op++) {
    size_t failures = 0;
    for (size_t n = 1; n < 4000; n++) {
      FaultAllocator fa;
      GTEXT_CSS_Status st = GTEXT_CSS_OK;
      bool failed = false;
      std::string before, after;
      {
        cot::Doc doc([&](GTEXT_CSSOM_Config & c) { c.allocator = &fa.alloc; });
        cot::Decl d(doc);
        const char * css = "width: 10px; transition-duration: 1s, 2s; --a: b var(--c)";
        EXPECT_EQ(gtext_cssom_decl_set_css_text(d.d, css, strlen(css), nullptr), GTEXT_CSS_OK);
        before = cot::text_of(d.d);
        V * list = nullptr;
        size_t count = 0;
        V one = nullptr;
        fa.arm(n);
        if (op == 0) {
          st = gtext_typed_map_get_all(&fa.alloc, d.d, "transition-duration", 19, &list, &count);
        }
        else if (op == 1) {
          st = gtext_typed_map_get(&fa.alloc, d.d, "--a", 3, &one);
        }
        else if (op == 2) {
          GTEXT_Typed_Map_Arg a = {nullptr, "3s", 2};
          st = gtext_typed_map_append(d.d, "transition-duration", 19, &a, 1);
        }
        else {
          GTEXT_Typed_Map_Arg a = {nullptr, "20px", 4};
          st = gtext_typed_map_set(d.d, "width", 5, &a, 1);
        }
        failed = fa.failed;
        fa.disarm();
        gtext_typed_list_free(&fa.alloc, list, count);
        gtext_typed_release(one);
        after = cot::text_of(d.d);
      }
      EXPECT_TRUE(fa.live.empty()) << op << " " << n << ": " << fa.live.size() << " left";
      if (!failed) {
        EXPECT_EQ(st, GTEXT_CSS_OK) << op;
        break;
      }
      failures++;
      EXPECT_TRUE(st == GTEXT_CSS_E_OOM) << op << " " << n << ": " << st;
      if (op >= 2) {
        EXPECT_EQ(before, after) << op << " " << n << ": a failed call changes nothing";
      }
    }
    EXPECT_GT(failures, 0u) << op;
  }
}
