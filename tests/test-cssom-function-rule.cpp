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
 * `@function` as a rule of a style sheet: CSSFunctionRule, CSSFunctionDeclarations and CSSFunctionDescriptors (CSS Functions and Mixins 1, the Editor's Draft pinned in
 * tools/css/DRAFTS_COMMIT, section "CSSOM"). Every test quotes the sentence it checks.
 */

#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include "cssom_test_support.h"
#include "markup_test_support.h"

using namespace cot;

namespace {

std::string shape_of(const std::string & css) {
  Doc doc;
  Sheet s(doc, css);
  EXPECT_EQ(s.status, GTEXT_CSS_OK) << css;
  return shape(s);
}

std::string attribute(const Rule & r, const char * name) {
  char * out = nullptr;
  size_t n = 0;
  bool is_null = false;
  const GTEXT_CSS_Status st = gtext_cssom_rule_get_attribute(r.r, name, std::strlen(name), &out, &n, &is_null);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + gtext_css_status_string(st) + ">";
  }
  std::string text(out, n);
  gtext_cssom_buffer_free(&reinterpret_cast<css_obj *>(r.r)->core->alloc, out);
  return text;
}

std::string iface(const Rule & r) {
  return gtext_cssom_rule_interface_name(r.r);
}

// "consecutive segments of declarations appear as if wrapped in CSSFunctionDeclarations rules"
TEST(CssomFunctionRule, TheDeclarationsOfABodyAreFunctionDeclarationsRules) {
  EXPECT_EQ(shape_of("@function --f() {}"), "function");
  EXPECT_EQ(shape_of("@function --f() { result: 1px }"), "function[function-declarations]");
  EXPECT_EQ(shape_of("@function --f() { --x: 1px; --y: 2px; result: 3px }"), "function[function-declarations]");
  EXPECT_EQ(shape_of("@function --f() { --x: 1px; @media (width) { result: 2px } result: 3px }"), "function[function-declarations,media[function-declarations],function-declarations]");
}

TEST(CssomFunctionRule, TheInterfaceNamesAreTheirs) {
  Doc doc;
  Sheet s(doc, "@function --f() { result: 1px }");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  EXPECT_EQ(iface(path(s, {0})), "CSSFunctionRule");
  EXPECT_EQ(iface(path(s, {0, 0})), "CSSFunctionDeclarations");
}

// "The CSSFunctionDescriptors ... `result`"; local variables are custom properties; unknown descriptors are dropped; "!important invalidates declarations in function bodies"
TEST(CssomFunctionRule, TheDescriptorsAreResultAndTheLocalVariables) {
  Doc doc;
  Sheet s(doc, "@function --f() { --x: 1px; syntax: \"<length>\"; --y: 2px; color: red; unknown: unknown; result: 3px; result: 4px !important; --x: 5px !important }");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  Rule decls = path(s, {0, 0});
  ASSERT_TRUE(decls);
  GTEXT_CSS_Status ss = GTEXT_CSS_OK;
  Decl d = style_of(decls.r, &ss);
  ASSERT_EQ(ss, GTEXT_CSS_OK);
  ASSERT_TRUE(d.d);
  EXPECT_EQ(get(d.d, "--x"), "1px");
  EXPECT_EQ(get(d.d, "--y"), "2px");
  EXPECT_EQ(get(d.d, "result"), "3px");
  EXPECT_EQ(get(d.d, "color"), "");
  EXPECT_EQ(text_of(d.d), "--x: 1px; --y: 2px; result: 3px;");
}

TEST(CssomFunctionRule, TheLastOfARepeatedDescriptorWins) {
  Doc doc;
  Sheet s(doc, "@function --f() { result: 100px; result: 101px }");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  Decl d = style_of(path(s, {0, 0}).r);
  EXPECT_EQ(get(d.d, "result"), "101px");
}

TEST(CssomFunctionRule, AConditionalGroupInTheBodyHoldsFunctionDeclarations) {
  Doc doc;
  Sheet s(doc, "@function --f() { @supports (width: 100px) { result: 1px; result: 2px !important } result: 200px }");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  EXPECT_EQ(shape(s), "function[supports[function-declarations],function-declarations]");
  EXPECT_EQ(get(style_of(path(s, {0, 0, 0}).r).d, "result"), "1px");
  EXPECT_EQ(get(style_of(path(s, {0, 1}).r).d, "result"), "200px");
}

TEST(CssomFunctionRule, NameAndReturnType) {
  Doc doc;
  Sheet s(doc, "@function --a() {} @function --b() returns <length> {}");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  EXPECT_EQ(attribute(path(s, {0}), "name"), "--a");
  EXPECT_EQ(attribute(path(s, {0}), "returnType"), "*");
  EXPECT_EQ(attribute(path(s, {1}), "returnType"), "<length>");
}

// The serialization keeps the body and reads back as the same rule.
TEST(CssomFunctionRule, TheTextKeepsTheBodyAndRoundTrips) {
  const char * texts[] = {
    "@function --f() { result: 1px; }",
    "@function --f(--a <length>: 2px, --b) returns <length> { --x: 1px; @media (width) { result: 2px; } result: var(--x); }",
  };
  for (const char * t : texts) {
    Doc doc;
    Sheet s(doc, t);
    ASSERT_EQ(s.status, GTEXT_CSS_OK);
    const std::string once = css(path(s, {0}).r);
    EXPECT_NE(once.find("result"), std::string::npos) << once;
    Doc d2;
    Sheet s2(d2, once);
    ASSERT_EQ(s2.status, GTEXT_CSS_OK);
    EXPECT_EQ(css(path(s2, {0}).r), once);
    EXPECT_EQ(shape(s2), shape(s));
  }
}

// The cssText cases of the pinned page css-mixins/functions/at-function-cssom.html: what a rule is written as, and the cases that do not round-trip as they are.
TEST(CssomFunctionRule, TheTextOfARuleIsWhatThePinnedPageSays) {
  struct Case {
    const char * actual;
    const char * expected;
  };
  const Case cases[] = {
    {"@function --empty() { }", nullptr},
    {"@function --ret-length() returns <length> { }", nullptr},
    {"@function --ret-length-auto() returns type(<length> | auto) { }", nullptr},
    {"@function --param-single(--x) { }", nullptr},
    {"@function --param-typed(--x <length>) { }", nullptr},
    {"@function --param-typed-default(--x <length>: 10px) { }", nullptr},
    {"@function --param-default(--x: 10px) { }", nullptr},
    {"@function --param-multi(--x, --y) { }", nullptr},
    {"@function --param-multi-mixed(--x: 10px, --y, --z <length>) { }", nullptr},
    {"@function --body-result() { result: 10px; }", nullptr},
    {"@function --body-locals() { --x: 1px; --y: 2px; result: 10px; }", nullptr},
    {"@function --param-type-fn(--x type(<length>)) { }", "@function --param-type-fn(--x <length>) { }"},
    {"@function --param-type-fn-uni(--x type(*)) { }", "@function --param-type-fn-uni(--x) { }"},
    {"@function --ret-type-fn() returns type(*) { }", "@function --ret-type-fn() { }"},
    {"@function --body-result-multi() { result: 10px; result: 20px; }", "@function --body-result-multi() { result: 20px; }"},
    {"@function --escaped-\\9 -tab(--param-\\9 -tab) { --local-\\9 -tab: 1px; }", nullptr},
    {"@function --identy(--a I\\ dent) returns type(I\\ dent) { }", "@function --identy(--a I\\ dent) returns I\\ dent { }"},
  };
  for (const Case & c : cases) {
    Doc doc;
    Sheet s(doc, c.actual);
    ASSERT_EQ(s.status, GTEXT_CSS_OK) << c.actual;
    ASSERT_EQ(gtext_cssom_rule_list_length(s.rules()), 1u) << c.actual;
    EXPECT_EQ(css(path(s, {0}).r), c.expected ? c.expected : c.actual);
  }
}

TEST(CssomFunctionRule, TheReturnTypeIsASyntaxString) {
  Doc doc;
  Sheet s(doc, "@function --f0() {} @function --f1() returns <length> {} @function --f2() returns <length>+ {} @function --f3() returns type(*) {} @function --f4() returns type(<length> | auto) {}");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  const char * want[] = {"*", "<length>", "<length>+", "*", "<length> | auto"};
  for (size_t i = 0; i < 5; i++) {
    EXPECT_EQ(attribute(path(s, {i}), "returnType"), want[i]) << i;
  }
}

TEST(CssomFunctionRule, TheNameOfAParameterIsAsItIs) {
  Doc doc;
  Sheet s(doc, "@function --f(--param-\\9 -tab <length>: 1px, --b) {}");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  GTEXT_CSSOM_Function_Parameters ps;
  ASSERT_EQ(gtext_cssom_function_get_parameters(path(s, {0}).r, &ps), GTEXT_CSS_OK);
  ASSERT_EQ(ps.count, 2u);
  EXPECT_EQ(std::string(ps.items[0].name, ps.items[0].name_length), "--param-\t-tab");
  EXPECT_EQ(std::string(ps.items[0].type, ps.items[0].type_length), "<length>");
  EXPECT_TRUE(ps.items[0].has_default);
  EXPECT_EQ(std::string(ps.items[1].type, ps.items[1].type_length), "*");
  EXPECT_FALSE(ps.items[1].has_default);
  gtext_cssom_buffer_free(&reinterpret_cast<css_obj *>(path(s, {0}).r)->core->alloc, static_cast<char *>(ps.block));
}

TEST(CssomFunctionRule, TheEscapesOfANameAreRead) {
  Doc doc;
  Sheet s(doc, "@function --escaped-\\9 -tab(--param-\\9 -tab) { --local-\\9 -tab: 1px; }");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  EXPECT_EQ(attribute(path(s, {0}), "name"), "--escaped-\t-tab");
  EXPECT_EQ(get(style_of(path(s, {0, 0}).r).d, "--local-\t-tab"), "1px");
}

// The page's "Unknown descriptors (mutation)": the cssText setter of the descriptors keeps `result` and the local variables and drops the rest, as the parse of the rule's body does.
TEST(CssomFunctionRule, TheTextSetterOfTheDescriptorsKeepsOnlyWhatIsADescriptor) {
  Doc doc;
  Sheet s(doc, "@function --foo() { --x: 1px; }");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  Decl d = style_of(path(s, {0, 0}).r);
  ASSERT_TRUE(d.d);
  EXPECT_TRUE(gtext_cssom_decl_is_function_descriptors(d.d));
  size_t n = 0;
  ASSERT_EQ(gtext_cssom_decl_length(d.d, &n), GTEXT_CSS_OK);
  EXPECT_EQ(n, 1u);
  const std::string text = "--x: 1px; color: red; result: 3px; --y: 2px;";
  ASSERT_EQ(gtext_cssom_decl_set_css_text(d.d, text.data(), text.size(), nullptr), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_cssom_decl_length(d.d, &n), GTEXT_CSS_OK);
  EXPECT_EQ(n, 3u);
  EXPECT_EQ(text_of(d.d), "--x: 1px; result: 3px; --y: 2px;");
  EXPECT_EQ(item(d.d, 0), "--x");
  EXPECT_EQ(item(d.d, 1), "result");
  Decl plain(doc);
  EXPECT_FALSE(gtext_cssom_decl_is_function_descriptors(plain.d));
}

// `CSSFunctionDescriptors.result`: the attribute reads and writes the descriptor of that name; a block that is not one has no such attribute.
TEST(CssomFunctionRule, TheResultAttributeIsTheResultDescriptor) {
  Doc doc;
  Sheet s(doc, "@function --f() { --x: 1px; result: 2px }");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  Decl d = style_of(path(s, {0, 0}).r);
  ASSERT_TRUE(d.d);
  EXPECT_TRUE(gtext_cssom_decl_has_attribute(d.d, "result", 6));
  char * out = nullptr;
  size_t n = 0;
  ASSERT_EQ(gtext_cssom_decl_idl_get(d.d, "result", 6, &out, &n), GTEXT_CSS_OK);
  EXPECT_EQ(std::string(out, n), "2px");
  gtext_cssom_buffer_free(&reinterpret_cast<css_obj *>(d.d)->core->alloc, out);
  ASSERT_EQ(gtext_cssom_decl_idl_set(d.d, "result", 6, "5px", 3, nullptr), GTEXT_CSS_OK);
  EXPECT_EQ(text_of(d.d), "--x: 1px; result: 5px;");
  Decl plain(doc);
  EXPECT_FALSE(gtext_cssom_decl_has_attribute(plain.d, "result", 6));
}

TEST(CssomFunctionRule, InsertRuleIntoABody) {
  Doc doc;
  Sheet s(doc, "@function --f() { result: 1px }");
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  Rule f = path(s, {0});
  Ins a = insert_rule(f.r, "@media (width) { result: 2px }", 1);
  EXPECT_EQ(a.st, GTEXT_CSS_OK);
  EXPECT_EQ(shape(s), "function[function-declarations,media[function-declarations]]");
  Ins b = insert_rule(f.r, "div { color: red }", 0);
  EXPECT_EQ(b.st, GTEXT_CSS_E_HIERARCHY) << "a style rule is not a rule of a function body";
  EXPECT_EQ(delete_rule(f.r, 0), GTEXT_CSS_OK);
  EXPECT_EQ(shape(s), "function[media[function-declarations]]");
}

}  // namespace
