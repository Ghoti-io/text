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
