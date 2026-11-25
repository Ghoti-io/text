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
 * CSS Typed OM, CSSUnparsedValue, CSSVariableReferenceValue and CSSStyleValue.parse()/parseAll() (css_typed.h). The rows are those of the pinned web-platform-tests pages (stylevalue-objects/parse*.html,
 * stylevalue-subclasses/cssUnparsedValue*.html and cssVariableReferenceValue*.html, stylevalue-serialization/cssUnparsedValue.html) and the draft's example of "reify a list of component values".
 */

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/text/css.h>

#include "css_registry_test_support.h"
#include "markup_test_support.h"

namespace {

const char * kind_name(GTEXT_Typed_Value * v) {
  switch (gtext_typed_kind(v)) {
  case GTEXT_TYPED_KEYWORD: return "CSSKeywordValue";
  case GTEXT_TYPED_UNIT: return "CSSUnitValue";
  case GTEXT_TYPED_STYLE: return "CSSStyleValue";
  case GTEXT_TYPED_UNPARSED: return "CSSUnparsedValue";
  case GTEXT_TYPED_IMAGE: return "CSSImageValue";
  case GTEXT_TYPED_TRANSFORM: return "CSSTransformValue";
  case GTEXT_TYPED_VARREF: return "CSSVariableReferenceValue";
  case GTEXT_TYPED_STRING: return "string";
  default: return "CSSMathValue";
  }
}

std::string text_of(GTEXT_Typed_Value * v) {
  char * s = nullptr;
  size_t n = 0;
  EXPECT_EQ(gtext_typed_to_string(v, &s, &n), GTEXT_CSS_OK);
  std::string out(s, n);
  gtext_typed_string_free(nullptr, s);
  return out;
}

/// `kind(text)`.
std::string describe(GTEXT_Typed_Value * v) {
  return std::string(kind_name(v)) + "(" + text_of(v) + ")";
}

GTEXT_Typed_Value * str(const char * s) {
  GTEXT_Typed_Value * v = nullptr;
  EXPECT_EQ(gtext_typed_string_new(nullptr, s, strlen(s), &v), GTEXT_CSS_OK);
  return v;
}

/// `new CSSVariableReferenceValue(name, fallback)`; the fallback is taken over (the reference holds its own).
GTEXT_Typed_Value * ref(const char * name, GTEXT_Typed_Value * fallback = nullptr) {
  GTEXT_Typed_Value * v = nullptr;
  EXPECT_EQ(gtext_typed_varref_new(nullptr, name, strlen(name), fallback, &v), GTEXT_CSS_OK);
  gtext_typed_release(fallback);
  return v;
}

/// An unparsed value of the members (which this takes over: the value holds its own references).
GTEXT_Typed_Value * unparsed(std::vector<GTEXT_Typed_Value *> members) {
  GTEXT_Typed_Value * v = nullptr;
  EXPECT_EQ(gtext_typed_unparsed_new(nullptr, members.data(), members.size(), &v), GTEXT_CSS_OK);
  for (GTEXT_Typed_Value * m : members) {
    gtext_typed_release(m);
  }
  return v;
}

/// Every iteration of `parseAll(property, text)` as `kind(text)`, joined by " | "; a status as `<name>`.
std::string parse_all(const std::string & property, const std::string & text) {
  GTEXT_Typed_Value ** list = nullptr;
  size_t n = 0;
  const GTEXT_CSS_Status st = gtext_typed_parse(nullptr, reg::shared(), property.data(), property.size(), text.data(), text.size(), true, &list, &n);
  if (st != GTEXT_CSS_OK) {
    const char * name = gtext_typed_error_name(st);
    return std::string("<") + (name ? name : gtext_css_status_string(st)) + ">";
  }
  std::string out;
  for (size_t i = 0; i < n; i++) {
    out += (i ? " | " : "") + describe(list[i]);
  }
  gtext_typed_list_free(nullptr, list, n);
  return out;
}

std::string parse_one(const std::string & property, const std::string & text) {
  GTEXT_Typed_Value ** list = nullptr;
  size_t n = 0;
  const GTEXT_CSS_Status st = gtext_typed_parse(nullptr, reg::shared(), property.data(), property.size(), text.data(), text.size(), false, &list, &n);
  if (st != GTEXT_CSS_OK) {
    const char * name = gtext_typed_error_name(st);
    return std::string("<") + (name ? name : gtext_css_status_string(st)) + ">";
  }
  EXPECT_EQ(n, 1u);
  const std::string out = describe(list[0]);
  gtext_typed_list_free(nullptr, list, n);
  return out;
}

}  // namespace

// stylevalue-serialization/cssUnparsedValue.html
TEST(TypedUnparsed, SerializationOfStringsAndReferences) {
  GTEXT_Typed_Value * v = unparsed({str("lem"), str("on"), str("ade")});
  EXPECT_EQ(text_of(v), "lem/**/on/**/ade") << "two strings in a row are kept apart by an empty comment";
  gtext_typed_release(v);

  v = unparsed({ref("--A", unparsed({ref("--B")})), ref("--C")});
  EXPECT_EQ(text_of(v), "var(--A,var(--B))var(--C)");
  gtext_typed_release(v);

  v = unparsed({str("foo"), str("bar "), ref("--A", unparsed({str("baz "), ref("--B"), str("lemon")})), ref("--C", unparsed({str("ade")}))});
  EXPECT_EQ(text_of(v), "foo/**/bar var(--A,baz var(--B)lemon)var(--C,ade)");
  gtext_typed_release(v);

  GTEXT_Typed_Value * shared = ref("--A", unparsed({ref("--B")}));
  gtext_typed_retain(shared);   /* unparsed() takes over one reference for each place the value is in */
  v = unparsed({shared, shared});
  EXPECT_EQ(text_of(v), "var(--A,var(--B))var(--A,var(--B))") << "the same object in two places";
  gtext_typed_release(v);

  v = unparsed({str("")});
  EXPECT_EQ(text_of(v), "");
  gtext_typed_release(v);
  v = unparsed({str("var()")});
  EXPECT_EQ(text_of(v), "var()") << "a fragment is text, whatever it spells";
  gtext_typed_release(v);
}

// stylevalue-subclasses/cssUnparsedValue-length.html, -indexed-getter-setter.html
TEST(TypedUnparsed, IndexedAccess) {
  GTEXT_Typed_Value * v = unparsed({str("foo"), str("bar")});
  EXPECT_EQ(gtext_typed_unparsed_length(v), 2u);
  EXPECT_EQ(gtext_typed_unparsed_at(v, 3), nullptr) << "undefined";
  GTEXT_Typed_Value * a = ref("--A");
  EXPECT_EQ(gtext_typed_unparsed_set(v, 0, a), GTEXT_CSS_OK);
  EXPECT_EQ(gtext_typed_unparsed_at(v, 0), a);
  EXPECT_EQ(gtext_typed_unparsed_length(v), 2u);
  GTEXT_Typed_Value * lemon = str("lemon");
  EXPECT_EQ(gtext_typed_unparsed_set(v, 2, lemon), GTEXT_CSS_OK) << "one past the last is an append";
  EXPECT_EQ(gtext_typed_unparsed_length(v), 3u);
  EXPECT_EQ(gtext_typed_unparsed_set(v, 4, lemon), GTEXT_CSS_E_RANGE_ERROR);
  EXPECT_EQ(gtext_typed_unparsed_at(v, 4), nullptr) << "and nothing changed";
  EXPECT_EQ(gtext_typed_unparsed_length(v), 3u);
  gtext_typed_release(a);
  gtext_typed_release(lemon);
  gtext_typed_release(v);
}

// cycle-in-unparsed-value-crash.html: a reference whose fallback holds it is refused (the draft is silent), so nothing is left that no walk or release could end.
TEST(TypedUnparsed, ACycleIsRefused) {
  GTEXT_Typed_Value * v = unparsed({});
  GTEXT_Typed_Value * r = ref("--A", gtext_typed_retain(v));   /* the helper takes the fallback over; v is used below */
  EXPECT_EQ(gtext_typed_unparsed_set(v, 0, r), GTEXT_CSS_E_TYPE_ERROR);
  EXPECT_EQ(gtext_typed_unparsed_length(v), 0u);
  GTEXT_Typed_Value * other = unparsed({});
  EXPECT_EQ(gtext_typed_unparsed_set(other, 0, r), GTEXT_CSS_OK) << "the reference may be held by another value";
  gtext_typed_release(other);
  gtext_typed_release(r);
  gtext_typed_release(v);
}

// stylevalue-subclasses/cssVariableReferenceValue*.html
TEST(TypedUnparsed, VariableReferences) {
  GTEXT_Typed_Value * v = nullptr;
  EXPECT_EQ(gtext_typed_varref_new(nullptr, "", 0, nullptr, &v), GTEXT_CSS_E_TYPE_ERROR);
  EXPECT_EQ(gtext_typed_varref_new(nullptr, "bar", 3, nullptr, &v), GTEXT_CSS_E_TYPE_ERROR);
  EXPECT_EQ(gtext_typed_varref_new(nullptr, "--", 2, nullptr, &v), GTEXT_CSS_E_TYPE_ERROR) << "`--` alone is not a custom property name";
  v = ref("--foo");
  size_t n = 0;
  EXPECT_STREQ(gtext_typed_varref_variable(v, &n), "--foo");
  EXPECT_EQ(gtext_typed_varref_fallback(v), nullptr);
  EXPECT_EQ(gtext_typed_varref_set_variable(v, "--bar", 5), GTEXT_CSS_OK);
  EXPECT_STREQ(gtext_typed_varref_variable(v, &n), "--bar");
  EXPECT_EQ(gtext_typed_varref_set_variable(v, "", 0), GTEXT_CSS_E_TYPE_ERROR);
  EXPECT_EQ(gtext_typed_varref_set_variable(v, "bar", 3), GTEXT_CSS_E_TYPE_ERROR);
  EXPECT_STREQ(gtext_typed_varref_variable(v, &n), "--bar") << "unchanged";
  GTEXT_Typed_Value * s = str("x");
  GTEXT_Typed_Value * bad = nullptr;
  EXPECT_EQ(gtext_typed_varref_new(nullptr, "--a", 3, s, &bad), GTEXT_CSS_E_TYPE_ERROR) << "a fallback is an unparsed value";
  GTEXT_Typed_Value * members[1] = {gtext_typed_retain(v)};
  EXPECT_EQ(gtext_typed_unparsed_new(nullptr, members, 1, &bad), GTEXT_CSS_OK);
  gtext_typed_release(bad);
  gtext_typed_release(members[0]);
  GTEXT_Typed_Value * num = nullptr;
  ASSERT_EQ(gtext_typed_unit_new(nullptr, 1, "px", 2, &num), GTEXT_CSS_OK);
  GTEXT_Typed_Value * nums[1] = {num};
  EXPECT_EQ(gtext_typed_unparsed_new(nullptr, nums, 1, &bad), GTEXT_CSS_E_TYPE_ERROR) << "only strings and references are members";
  gtext_typed_release(num);
  gtext_typed_release(s);
  gtext_typed_release(v);
}

// "reify a list of component values": the draft's example.
TEST(TypedUnparsed, ReifyAListOfComponentValues) {
  const char * text = "calc(42px + var(--foo, 15em) + var(--bar, var(--far) + 15px))";
  GTEXT_Typed_Value * v = nullptr;
  ASSERT_EQ(gtext_typed_unparsed_from_text(nullptr, text, strlen(text), &v), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_typed_unparsed_length(v), 5u);
  size_t n = 0;
  EXPECT_STREQ(gtext_typed_string_text(gtext_typed_unparsed_at(v, 0), &n), "calc(42px + ");
  GTEXT_Typed_Value * foo = gtext_typed_unparsed_at(v, 1);
  EXPECT_STREQ(gtext_typed_varref_variable(foo, &n), "--foo");
  ASSERT_NE(gtext_typed_varref_fallback(foo), nullptr);
  EXPECT_EQ(gtext_typed_unparsed_length(gtext_typed_varref_fallback(foo)), 1u);
  EXPECT_STREQ(gtext_typed_string_text(gtext_typed_unparsed_at(gtext_typed_varref_fallback(foo), 0), &n), " 15em");
  EXPECT_STREQ(gtext_typed_string_text(gtext_typed_unparsed_at(v, 2), &n), " + ");
  GTEXT_Typed_Value * bar = gtext_typed_unparsed_at(v, 3);
  EXPECT_STREQ(gtext_typed_varref_variable(bar, &n), "--bar");
  GTEXT_Typed_Value * fb = gtext_typed_varref_fallback(bar);
  ASSERT_NE(fb, nullptr);
  ASSERT_EQ(gtext_typed_unparsed_length(fb), 3u);
  EXPECT_STREQ(gtext_typed_string_text(gtext_typed_unparsed_at(fb, 0), &n), " ");
  EXPECT_STREQ(gtext_typed_varref_variable(gtext_typed_unparsed_at(fb, 1), &n), "--far");
  EXPECT_EQ(gtext_typed_varref_fallback(gtext_typed_unparsed_at(fb, 1)), nullptr);
  EXPECT_STREQ(gtext_typed_string_text(gtext_typed_unparsed_at(fb, 2), &n), " + 15px");
  EXPECT_STREQ(gtext_typed_string_text(gtext_typed_unparsed_at(v, 4), &n), ")");
  gtext_typed_release(v);

  ASSERT_EQ(gtext_typed_unparsed_from_text(nullptr, "", 0, &v), GTEXT_CSS_OK);
  EXPECT_EQ(gtext_typed_unparsed_length(v), 0u);
  gtext_typed_release(v);
  const char * flat = "1px solid red";
  ASSERT_EQ(gtext_typed_unparsed_from_text(nullptr, flat, strlen(flat), &v), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_typed_unparsed_length(v), 1u) << "a run with no reference is one string";
  EXPECT_EQ(text_of(v), flat);
  gtext_typed_release(v);
  const char * block = "[a var(--x) b]";
  ASSERT_EQ(gtext_typed_unparsed_from_text(nullptr, block, strlen(block), &v), GTEXT_CSS_OK);
  EXPECT_EQ(text_of(v), "[a var(--x) b]") << "a reference inside a block is found, and the block is written back";
  EXPECT_EQ(gtext_typed_unparsed_length(v), 3u);
  gtext_typed_release(v);
}

// stylevalue-objects/parse.html, parse-invalid.html, parseAll.html, parseAll-invalid.html
TEST(TypedParse, ValidProperties) {
  EXPECT_EQ(parse_one("width", "10px"), "CSSUnitValue(10px)");
  EXPECT_EQ(parse_one("WiDtH", "10px"), "CSSUnitValue(10px)") << "not case sensitive";
  EXPECT_EQ(parse_one("transition-duration", "1s, 2s, 3s"), "CSSUnitValue(1s)") << "parse() is the first iteration";
  EXPECT_EQ(parse_all("transition-duration", "1s, 2s, 3s"), "CSSUnitValue(1s) | CSSUnitValue(2s) | CSSUnitValue(3s)");
  EXPECT_EQ(parse_all("width", "10px"), "CSSUnitValue(10px)");
  EXPECT_EQ(parse_one("margin", "1px 2px 3px 4px"), "CSSStyleValue(1px 2px 3px 4px)") << "a shorthand is one plain CSSStyleValue";
  EXPECT_EQ(parse_all("margin", "1px 2px 3px 4px"), "CSSStyleValue(1px 2px 3px 4px)");
  EXPECT_EQ(parse_all("transition", "opacity 1s, width 2s"), "CSSStyleValue(opacity 1s, width 2s)") << "and so is a shorthand of layers";
  EXPECT_EQ(parse_one("--foo", "auto"), "CSSUnparsedValue(auto)") << "an unregistered custom property is unparsed";
  EXPECT_EQ(parse_all("--foo", "auto"), "CSSUnparsedValue(auto)");
  EXPECT_EQ(parse_one("--Foo", "a/**/b"), "CSSUnparsedValue(a/**/b)") << "a custom property name keeps its case; two tokens that would run together stay two";
  EXPECT_EQ(parse_one("--x", "a /* c */ b"), "CSSUnparsedValue(a b)") << "a comment is not a token, and the white space around it is one";
  EXPECT_EQ(parse_one("width", "inherit"), "CSSKeywordValue(inherit)");
  EXPECT_EQ(parse_one("width", "var(--w)"), "CSSUnparsedValue(var(--w))") << "a var() is unparsed whatever the property";
  EXPECT_EQ(parse_one("width", "calc(var(--w) + 1px)"), "CSSUnparsedValue(calc(var(--w) + 1px))");
}

TEST(TypedParse, Invalid) {
  EXPECT_EQ(parse_one("", "auto"), "<TypeError>");
  EXPECT_EQ(parse_one("lemon", "auto"), "<TypeError>");
  EXPECT_EQ(parse_one("width", "10deg"), "<TypeError>");
  EXPECT_EQ(parse_one("margin", "10deg"), "<TypeError>");
  EXPECT_EQ(parse_one("--foo", ""), "<TypeError>");
  EXPECT_EQ(parse_one("--foo", "  "), "<TypeError>");
  EXPECT_EQ(parse_all("", "auto"), "<TypeError>");
  EXPECT_EQ(parse_all("lemon", "auto"), "<TypeError>");
  EXPECT_EQ(parse_all("width", "10deg"), "<TypeError>");
  EXPECT_EQ(parse_all("margin", "10deg"), "<TypeError>");
  EXPECT_EQ(parse_all("--foo", ""), "<TypeError>");
  EXPECT_EQ(parse_all("width", ""), "<TypeError>");
  EXPECT_EQ(parse_one("--", "a"), "<TypeError>") << "`--` alone is no property";
}

// stylevalue-normalization/normalize-image.html: a url and a gradient are a CSSImageValue.
TEST(TypedParse, Images) {
  EXPECT_EQ(parse_one("background-image", "url(\"/media/1x1-green.png\")"), "CSSImageValue(url(\"/media/1x1-green.png\"))");
  EXPECT_EQ(parse_one("background-image", "linear-gradient(red, orange)"), "CSSImageValue(linear-gradient(red, orange))");
  EXPECT_EQ(parse_all("background-image", "none, url(a)"), "CSSKeywordValue(none) | CSSImageValue(url(\"a\"))");
  EXPECT_EQ(parse_one("background-position", "10px 20px"), "CSSStyleValue(10px 20px)");
}

// stylevalue-normalization/transformvalue-normalization.tentative.html: parse() of a transform is a CSSTransformValue.
TEST(TypedParse, Transforms) {
  EXPECT_EQ(parse_one("transform", "translate(1px) rotate(2deg)"), "CSSTransformValue(translate(1px, 0px) rotate(2deg))");
  EXPECT_EQ(parse_one("transform", "none"), "CSSKeywordValue(none)");
  EXPECT_EQ(parse_one("transform", "matrix(1, 2, 3, 4, 5, 6)"), "CSSTransformValue(matrix(1, 2, 3, 4, 5, 6))");
  EXPECT_EQ(parse_one("transform", "matrix(sibling-index(), 2, 3, 4, 5, 6)"), "CSSStyleValue(matrix(sibling-index(), 2, 3, 4, 5, 6))") << "a function the objects have no class for: a plain CSSStyleValue";
  EXPECT_EQ(parse_one("width", "calc(sibling-index() * 1px)"), "CSSStyleValue(calc(1px * sibling-index()))") << "in the order the library writes it";
}

TEST(TypedParse, ReifiesTheIterationsWithTheRules) {
  EXPECT_EQ(parse_all("transition-property", "opacity, width"), "CSSStyleValue(opacity) | CSSStyleValue(width)") << "the draft gives transition-property no rule";
  EXPECT_EQ(parse_all("transition-timing-function", "ease, linear"), "CSSKeywordValue(ease) | CSSKeywordValue(linear)") << "the draft gives it no rule: a keyword is an identifier";
  EXPECT_EQ(parse_one("flex-flow", "row"), "CSSStyleValue(row)") << "a shorthand is a CSSStyleValue as a whole";
  EXPECT_EQ(parse_one("text-align", "start"), "CSSKeywordValue(start)") << "a shorthand the draft's list has a rule for (from before it was one) is reified by the rule";
  EXPECT_EQ(parse_all("box-shadow", "1px 1px red, 2px 2px blue"), "CSSStyleValue(red 1px 1px, blue 2px 2px)") << "and a shorthand with a rule is still one value, whatever commas it holds";
  EXPECT_EQ(parse_one("opacity", "0.5"), "CSSUnitValue(0.5)");
  EXPECT_EQ(parse_one("display", "BLOCK"), "CSSKeywordValue(block)") << "the grammar's keyword, as the library parses it";
}

// Failing every allocation in turn: the call reports the failure and leaves nothing behind, and the same call then goes through.
TEST(TypedParse, EveryAllocationMayFail) {
  struct Row { const char * property; const char * text; bool multiple; };
  const Row rows[] = {
      {"width", "calc(1px + 2em)", false},
      {"transition-duration", "1s, 2s, 3s", true},
      {"margin", "1px 2px 3px 4px", false},
      {"--foo", "calc(42px + var(--foo, 15em) + var(--bar, var(--far) + 15px))", false},
      {"width", "var(--w)", false},
      {"--x", "a/**/b [c var(--d) e]", true},
      {"opacity", "0.5", false},
      {"background-image", "none, url(a), linear-gradient(red, blue)", true},
  };
  for (const Row & r : rows) {
    size_t failures = 0;
    for (size_t n = 1; n < 4000; n++) {
      FaultAllocator fa;
      GTEXT_Typed_Value ** list = nullptr;
      size_t count = 0;
      fa.arm(n);
      GTEXT_CSS_Status st = gtext_typed_parse(&fa.alloc, reg::shared(), r.property, strlen(r.property), r.text, strlen(r.text), r.multiple, &list, &count);
      const bool parsed = st == GTEXT_CSS_OK;
      std::string serialized;
      for (size_t i = 0; st == GTEXT_CSS_OK && i < count; i++) {
        char * out = nullptr;
        size_t len = 0;
        st = gtext_typed_to_string(list[i], &out, &len);
        if (st == GTEXT_CSS_OK) {
          serialized.append(out, len);
          gtext_typed_string_free(&fa.alloc, out);
        }
      }
      const bool failed = fa.failed;
      fa.disarm();
      if (parsed) {
        gtext_typed_list_free(&fa.alloc, list, count);
      }
      if (st == GTEXT_CSS_OK) {
        EXPECT_FALSE(failed) << r.property << ": an allocation failed and the call went through";
        EXPECT_TRUE(fa.live.empty()) << r.property << " " << n;
        break;
      }
      failures++;
      EXPECT_EQ(st, GTEXT_CSS_E_OOM) << r.property << " " << n;
      EXPECT_TRUE(fa.live.empty()) << r.property << " " << n << ": " << fa.live.size() << " left";
      EXPECT_EQ(fa.bad_frees, 0u);
    }
    EXPECT_GT(failures, 0u) << r.property << ": the sweep failed nothing";
  }
}

TEST(TypedUnparsed, EveryAllocationOfTheObjectsMayFail) {
  for (size_t n = 1; n < 200; n++) {
    FaultAllocator fa;
    fa.arm(n);
    GTEXT_Typed_Value * s = nullptr;
    GTEXT_Typed_Value * ref = nullptr;
    GTEXT_Typed_Value * inner = nullptr;
    GTEXT_Typed_Value * v = nullptr;
    GTEXT_CSS_Status st = gtext_typed_string_new(&fa.alloc, "a", 1, &s);
    if (st == GTEXT_CSS_OK) {
      st = gtext_typed_unparsed_new(&fa.alloc, &s, 1, &inner);
    }
    if (st == GTEXT_CSS_OK) {
      st = gtext_typed_varref_new(&fa.alloc, "--x", 3, inner, &ref);
    }
    if (st == GTEXT_CSS_OK) {
      st = gtext_typed_unparsed_new(&fa.alloc, &ref, 1, &v);
    }
    if (st == GTEXT_CSS_OK) {
      GTEXT_Typed_Value * more = nullptr;
      st = gtext_typed_string_new(&fa.alloc, "b", 1, &more);
      if (st == GTEXT_CSS_OK) {
        st = gtext_typed_unparsed_set(v, 1, more);
        gtext_typed_release(more);
      }
    }
    const bool failed = fa.failed;
    fa.disarm();
    gtext_typed_release(v);
    gtext_typed_release(ref);
    gtext_typed_release(inner);
    gtext_typed_release(s);
    EXPECT_TRUE(fa.live.empty()) << n << ": " << fa.live.size() << " left";
    if (!failed) {
      EXPECT_EQ(st, GTEXT_CSS_OK);
      break;
    }
    EXPECT_EQ(st, GTEXT_CSS_E_OOM) << n;
  }
}

// A registered custom property's value is checked against its syntax (names are case-sensitive), and is unparsed when it is good.
TEST(TypedParse, ARegisteredCustomPropertyTakesItsSyntax) {
  reg::Builder b;
  GTEXT_CSS_Custom_Def def;
  memset(&def, 0, sizeof def);
  def.name = "--Reg";
  def.syntax = "<length>";
  def.inherits = true;
  def.initial_value = "0px";
  ASSERT_EQ(gtext_css_registry_register_custom(b.b, &def, nullptr), GTEXT_CSS_OK);
  reg::Owned r;
  ASSERT_EQ(b.freeze(r), GTEXT_CSS_OK);
  auto parse = [&](const std::string & name, const std::string & text) {
    GTEXT_Typed_Value ** list = nullptr;
    size_t n = 0;
    const GTEXT_CSS_Status st = gtext_typed_parse(nullptr, r.r, name.data(), name.size(), text.data(), text.size(), false, &list, &n);
    if (st != GTEXT_CSS_OK) {
      return std::string("<") + gtext_typed_error_name(st) + ">";
    }
    const std::string out = describe(list[0]);
    gtext_typed_list_free(nullptr, list, n);
    return out;
  };
  EXPECT_EQ(parse("--Reg", "10px"), "CSSUnparsedValue(10px)");
  EXPECT_EQ(parse("--Reg", "auto"), "<TypeError>") << "not a <length>";
  EXPECT_EQ(parse("--Reg", "var(--x)"), "CSSUnparsedValue(var(--x))") << "a substitution is checked when it is made";
  EXPECT_EQ(parse("--reg", "auto"), "CSSUnparsedValue(auto)") << "another name: not registered";
}
