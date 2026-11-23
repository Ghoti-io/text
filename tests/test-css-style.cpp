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
 * The computed-style call (css_style.h) and the presentation attributes (css_presentation.h): the requirements of the specification of the computed-style layer,
 * one test each, the SVG fixtures of tests/data/css/svg/ computed and compared with their expected dumps byte for byte, and the dump and the hash.
 */

#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/security/sha256.h>
#include <ghoti.io/text/css.h>

#include "css_compute_test_support.h"
#include "css_markup_tree.h"
#include "css_svg_registry.h"

namespace {

using cmp::find;


const GTEXT_CSS_Registry * R() {
  return svgreg::shared();
}

const char * const kSvg = GTEXT_CSS_SVG_NAMESPACE;

std::string slurp(const std::string & path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::string find_file(const std::string & relative_to_tests) {
  std::vector<std::string> roots;
  const std::string here = __FILE__;
  const size_t slash = here.rfind('/');
  roots.push_back(slash == std::string::npos ? "." : here.substr(0, slash));
  roots.push_back("tests");
  roots.push_back("../..");
  for (const std::string & r : roots) {
    const std::string path = r + "/" + relative_to_tests;
    std::ifstream in(path, std::ios::binary);
    if (in) {
      return path;
    }
  }
  return "";
}

std::string hex(const unsigned char * d, size_t n) {
  static const char * digits = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; i++) {
    s += digits[d[i] >> 4];
    s += digits[d[i] & 15];
  }
  return s;
}

/// A document, the context over it and the style of every element.
struct Doc {
  cmt::Tree tree;
  GTEXT_CSS_Compute_Context * ctx = nullptr;
  GTEXT_CSS_Compute_Result result{};
  GTEXT_CSS_Status status = GTEXT_CSS_E_INTERNAL;

  Doc(const std::string & text, bool html = false, const GTEXT_CSS_Style_Options * options = nullptr, const GTEXT_CSS_Environment * env = nullptr,
      const GTEXT_CSS_Substitute_Options * limits = nullptr) {
    EXPECT_TRUE(tree.parse(text, html)) << text;
    tree.build();
    GTEXT_CSS_Compute_Options co = gtext_css_compute_options_default();
    co.elements = &tree.table;
    if (limits) {
      co.substitute = *limits;
    }
    GTEXT_CSS_Status st = gtext_css_compute_context_new(R(), env, &co, &ctx, &result);
    EXPECT_EQ(st, GTEXT_CSS_OK);
    status = tree.compute_all(ctx, options, &result);
  }
  Doc(const Doc &) = delete;
  Doc & operator=(const Doc &) = delete;
  ~Doc() {
    for (auto & i : tree.all) {
      gtext_css_computed_free(i->style);
      i->style = nullptr;
    }
    gtext_css_compute_context_free(ctx);
  }
  cmt::Inst * at(const std::string & path) {
    cmt::Inst * i = tree.find(path);
    EXPECT_NE(i, nullptr) << path;
    return i;
  }
  /// The computed value of a property of an element, serialized.
  std::string value(const std::string & path, const std::string & property) {
    cmt::Inst * i = at(path);
    if (!i || !i->style) {
      return "<no style>";
    }
    const GTEXT_CSS_Value_Set * set = nullptr;
    const GTEXT_CSS_Status st = gtext_css_computed_get_by_name(i->style, property.data(), property.size(), &set, nullptr);
    if (st != GTEXT_CSS_OK) {
      return std::string("<") + gtext_css_status_string(st) + ">";
    }
    const GTEXT_CSS_Value * root = gtext_css_value_set_root(set);
    if (!root) {
      return "";
    }
    char * out = nullptr;
    size_t n = 0;
    if (gtext_css_serialize_value_buffer(root, nullptr, &out, &n) != GTEXT_CSS_OK) {
      return "<serialize error>";
    }
    std::string text(out, n);
    gtext_css_serialize_buffer_free(nullptr, out);
    return text;
  }
};

std::string svg(const std::string & inner, const std::string & root_attrs = "") {
  return std::string("<svg xmlns=\"") + kSvg + "\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" id=\"root\" " + root_attrs + ">" + inner + "</svg>";
}

std::string dump_of(const GTEXT_CSS_Computed_Style * s) {
  std::string out;
  GTEXT_Markup_Sink sink;
  memset(&sink, 0, sizeof sink);
  sink.user = &out;
  sink.write = [](void * u, const char * b, size_t n) -> GTEXT_Markup_Status {
    static_cast<std::string *>(u)->append(b, n);
    return GTEXT_MARKUP_OK;
  };
  EXPECT_EQ(gtext_css_computed_dump(s, &sink), GTEXT_CSS_OK);
  return out;
}

/* ---- the matrix of the specification ------------------------------------------------------------------------------------ */

TEST(CssStyleRequirements, AnAttributeIsAPropertyOfTheElement) {
  /* | Attribute | `<rect stroke-width="2">`, no style | `stroke-width: 2px` computed | */
  Doc d(svg("<rect id=\"r\" stroke-width=\"2\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("r", "stroke-width"), "2px");
  EXPECT_EQ(d.value("root", "stroke-width"), "1px") << "the initial value, where nothing is written";
}

TEST(CssStyleRequirements, TheStyleAttributeBeatsThePresentationAttribute) {
  /* | Style wins | the same plus `style="stroke-width:5"` | `5px` | */
  Doc d(svg("<rect id=\"r\" stroke-width=\"2\" style=\"stroke-width:5\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("r", "stroke-width"), "5px");
  GTEXT_CSS_Cascade_Entry e;
  ASSERT_TRUE(gtext_css_computed_specified(d.at("r")->style, find(R(), "stroke-width"), &e));
  EXPECT_TRUE(e.element_attached);
  EXPECT_FALSE(e.presentational_hint);
}

TEST(CssStyleRequirements, AnAuthorRuleBeatsAPresentationAttribute) {
  /* | Hint loses | presentation attribute vs an author rule entry | the rule wins | */
  Doc d(svg("<rect id=\"r\" stroke-width=\"2\" fill=\"red\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  cmt::Inst * r = d.at("r");
  GTEXT_CSS_Style_Entry entry;
  memset(&entry, 0, sizeof entry);
  entry.keys.origin = GTEXT_CSS_ORIGIN_AUTHOR;
  entry.text = {"stroke-width: 7px", 17};
  GTEXT_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gtext_css_style_compute(d.ctx, r, nullptr, &entry, 1, nullptr, &s, nullptr), GTEXT_CSS_OK);
  const GTEXT_CSS_Value * v = gtext_css_computed_root(s, find(R(), "stroke-width"));
  char * out = nullptr;
  size_t n = 0;
  ASSERT_EQ(gtext_css_serialize_value_buffer(v, nullptr, &out, &n), GTEXT_CSS_OK);
  EXPECT_EQ(std::string(out, n), "7px");
  gtext_css_serialize_buffer_free(nullptr, out);
  GTEXT_CSS_Cascade_Entry e;
  ASSERT_TRUE(gtext_css_computed_specified(s, find(R(), "stroke-width"), &e));
  EXPECT_FALSE(e.presentational_hint) << "the rule's declaration is the specified value";
  ASSERT_TRUE(gtext_css_computed_specified(s, find(R(), "fill"), &e));
  EXPECT_TRUE(e.presentational_hint) << "what no rule sets is the attribute's";
  gtext_css_computed_free(s);
}

TEST(CssStyleRequirements, ABadAttributeIsDroppedWithADiagnosticAndTheValueIsInherited) {
  /* | Bad attribute | `fill="12px"` | ignored, `fill` inherited or initial (Chromium and Firefox) | diagnostic with offset into the value | */
  Doc d(svg("<g id=\"g\" fill=\"orange\"><rect id=\"r\" fill=\"12px\"/></g><rect id=\"alone\" fill=\"12px\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("r", "fill"), "rgb(255, 165, 0)") << "the attribute is ignored, as in Chromium and Firefox";
  EXPECT_EQ(d.value("alone", "fill"), "rgb(0, 0, 0)") << "initial";
  GTEXT_CSS_Style_Diagnostic diag;
  ASSERT_EQ(gtext_css_computed_diagnostic_total(d.at("r")->style), 1u);
  ASSERT_TRUE(gtext_css_computed_diagnostic(d.at("r")->style, 0, &diag));
  EXPECT_EQ(diag.kind, GTEXT_CSS_STYLE_DIAG_INVALID_VALUE);
  EXPECT_EQ(diag.source, GTEXT_CSS_STYLE_SOURCE_PRESENTATION);
  EXPECT_EQ(std::string(diag.name.data, diag.name.length), "fill");
  EXPECT_EQ(diag.offset, 0u) << "the place in the attribute's value";
  EXPECT_FALSE(gtext_css_computed_diagnostic(d.at("r")->style, 1, &diag));
}

TEST(CssStyleRequirements, AnInvalidAttributeIsIgnoredAndTheOptionMakesItTheInitialValue) {
  /* SVG 2, Attribute syntax: "When an attribute fails to parse ... the attribute is assumed to have been specified as the given initial value." Chromium 156 and Firefox 158 ignore the
     attribute instead (probed, 2026-11-19: `<g fill=red><rect fill=bogus>` is red in both), so that is the reading (GTEXT_CSS_READING_ATTRIBUTE_INVALID_IS_INITIAL 0); the option is the text's. */
  const std::string markup = "<g id=\"g\" fill=\"orange\" stroke-width=\"5\" opacity=\"0.5\"><rect id=\"r\" fill=\"\" stroke-width=\"bogus\" opacity=\"2x\"/>"
                             "<rect id=\"i\" fill=\"red !important\"/><rect id=\"ok\" fill=\"blue\"/></g>";
  GTEXT_CSS_Style_Options o = gtext_css_style_options_default();
  EXPECT_FALSE(o.presentation.invalid_is_initial) << "the reading";
  o.presentation.invalid_is_initial = true;
  Doc d(svg(markup), false, &o);
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("r", "fill"), "rgb(0, 0, 0)") << "an empty value is not a paint; it is the initial value, not the parent's";
  EXPECT_EQ(d.value("r", "stroke-width"), "1px");
  EXPECT_EQ(d.value("r", "opacity"), "1") << "(opacity is not inherited: the initial value is what it was anyway)";
  EXPECT_EQ(d.value("i", "fill"), "rgb(0, 0, 0)") << "\"an !important declaration within a presentation attribute will cause it to have an invalid value\"";
  EXPECT_EQ(d.value("ok", "fill"), "rgb(0, 0, 255)");
  EXPECT_EQ(gtext_css_computed_diagnostic_total(d.at("r")->style), 3u) << "the diagnostics are the same: each attribute is invalid";
  Doc e(svg(markup));
  ASSERT_EQ(e.status, GTEXT_CSS_OK) << e.result.name;
  EXPECT_EQ(e.value("r", "fill"), "rgb(255, 165, 0)") << "dropped: the inherited value stands";
  EXPECT_EQ(e.value("r", "stroke-width"), "5px");
  EXPECT_EQ(e.value("i", "fill"), "rgb(255, 165, 0)");
  EXPECT_EQ(gtext_css_computed_diagnostic_total(e.at("r")->style), 3u);
  /* the rule is SVG's: a table's rows that are not svg_namespace_only (HTML's presentational hints) are ignored when they do not parse, with the option on */
  static const GTEXT_CSS_Presentation_Row rows[] = {{"fill", "fill", false, NULL, GTEXT_CSS_PRESENTATION_CSS}};
  GTEXT_CSS_Presentation_Table table = {rows, 1};
  GTEXT_CSS_Style_Options h = gtext_css_style_options_default();
  h.presentation.table = &table;
  h.presentation.invalid_is_initial = true;
  Doc g(svg(markup), false, &h);
  ASSERT_EQ(g.status, GTEXT_CSS_OK) << g.result.name;
  EXPECT_EQ(g.value("r", "fill"), "rgb(255, 165, 0)") << "a row that is not SVG's is dropped";
  /* the options of a zeroed struct have none of the spellings, this one included */
  GTEXT_CSS_Style_Options z = gtext_css_style_options_default();
  memset(&z.presentation, 0, sizeof z.presentation);
  Doc f(svg(markup), false, &z);
  ASSERT_EQ(f.status, GTEXT_CSS_OK) << f.result.name;
  EXPECT_EQ(f.value("r", "fill"), "rgb(255, 165, 0)");
}

TEST(CssStyleRequirements, ADiagnosticIsAnOffsetIntoTheValuePlusTheBase) {
  Doc d(svg("<rect id=\"r\" fill=\"  12px \"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  GTEXT_CSS_Style_Diagnostic diag;
  ASSERT_TRUE(gtext_css_computed_diagnostic(d.at("r")->style, 0, &diag));
  EXPECT_EQ(diag.offset, 2u) << "white space at the ends is not the value";
  GTEXT_CSS_Style_Options o = gtext_css_style_options_default();
  o.presentation.base_offset = 100;
  Doc e(svg("<rect id=\"r\" fill=\"  12px \"/>"), false, &o);
  ASSERT_EQ(e.status, GTEXT_CSS_OK);
  ASSERT_TRUE(gtext_css_computed_diagnostic(e.at("r")->style, 0, &diag));
  EXPECT_EQ(diag.offset, 102u) << "plus where the value begins in the caller's document";
  o.presentation.trim_whitespace = false;
  Doc f(svg("<rect id=\"r\" fill=\"  12px \"/>"), false, &o);
  ASSERT_TRUE(gtext_css_computed_diagnostic(f.at("r")->style, 0, &diag));
  EXPECT_EQ(diag.offset, 100u) << "without the option the white space is part of the value";
}

TEST(CssStyleRequirements, ACloneOfAUseInheritsFromTheUseAndNotFromItsTreeParent) {
  /* | `<use>` | clone's `inheritance_parent` is the `<use>` | inherits from it, not its tree parent | */
  Doc d(svg("<defs><g id=\"src\" fill=\"red\"><rect id=\"inner\"/></g></defs><g fill=\"green\"><use id=\"u\" href=\"#inner\" fill=\"yellow\"/></g>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("inner", "fill"), "rgb(255, 0, 0)") << "the original inherits from its group";
  cmt::Inst * clone = d.at("u>inner");
  ASSERT_NE(clone, nullptr);
  EXPECT_EQ(clone->inherit, d.at("u"));
  EXPECT_NE(clone->parent, clone->inherit) << "the tree parent is where the original is";
  EXPECT_EQ(d.value("u>inner", "fill"), "rgb(255, 255, 0)") << "from the use";
}

TEST(CssStyleRequirements, TwoCascadesWithEqualResultsHaveTheSameDumpAndHash) {
  /* | Dump | two cascades with equal results | identical dump and hash | */
  Doc d(svg("<rect id=\"a\" fill=\"red\" stroke-width=\"2\"/>"
            "<rect id=\"b\" style=\"stroke-width: 2px; fill: red\"/>"
            "<rect id=\"c\" fill=\"blue\" style=\"fill: red\" stroke-width=\"1\" /><rect id=\"d\" fill=\"red\" stroke-width=\"3\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  const std::string a = dump_of(d.at("a")->style), b = dump_of(d.at("b")->style), c = dump_of(d.at("c")->style);
  EXPECT_EQ(a, b) << "where a value comes from is not in the dump";
  unsigned char ha[32], hb[32], hc[32];
  ASSERT_EQ(gtext_css_computed_hash(d.at("a")->style, ha), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_css_computed_hash(d.at("b")->style, hb), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_css_computed_hash(d.at("c")->style, hc), GTEXT_CSS_OK);
  EXPECT_EQ(memcmp(ha, hb, 32), 0);
  EXPECT_NE(memcmp(ha, hc, 32), 0) << "a different stroke-width";
  EXPECT_NE(a, c);
}

TEST(CssStyleRequirements, APropertyTheEngineCannotComputeIsUnsupportedAndNamed) {
  /* | Unsupported | a property outside the computed set | none | `E_UNSUPPORTED` naming it | */
  /* the pin gives the legacy -webkit-box-* properties no grammar, initial value or computed value, so no declaration of one is valid and the read names it */
  Doc d(svg("<rect id=\"r\" style=\"-webkit-box-align: start\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << "an invalid declaration is dropped";
  GTEXT_CSS_Compute_Result res;
  const GTEXT_CSS_Value_Set * set = nullptr;
  const GTEXT_CSS_Status st = gtext_css_computed_get(d.at("r")->style, find(R(), "-webkit-box-align"), &set, &res);
  EXPECT_EQ(st, GTEXT_CSS_E_UNSUPPORTED);
  EXPECT_EQ(std::string(res.name), "-webkit-box-align");
}

/* ---- the call ----------------------------------------------------------------------------------------------------------- */

TEST(CssStyleCall, ArgumentsAreChecked) {
  Doc d(svg("<rect id=\"r\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  cmt::Inst * r = d.at("r");
  GTEXT_CSS_Computed_Style * s = nullptr;
  GTEXT_CSS_Compute_Result res;
  EXPECT_EQ(gtext_css_style_compute(nullptr, r, nullptr, nullptr, 0, nullptr, &s, &res), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_style_compute(d.ctx, r, nullptr, nullptr, 0, nullptr, nullptr, &res), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_style_compute(d.ctx, r, nullptr, nullptr, 3, nullptr, &s, &res), GTEXT_CSS_E_INVALID) << "entries are counted and absent";
  EXPECT_EQ(gtext_css_style_compute(d.ctx, nullptr, nullptr, nullptr, 0, nullptr, &s, &res), GTEXT_CSS_E_INVALID) << "attributes are read, and there is no element";
  EXPECT_EQ(s, nullptr);
  /* an entry with a length and no text is not read past nothing */
  GTEXT_CSS_Style_Entry bad;
  memset(&bad, 0, sizeof bad);
  bad.text.data = nullptr;
  bad.text.length = 12;
  EXPECT_EQ(gtext_css_style_compute(d.ctx, r, nullptr, &bad, 1, nullptr, &s, &res), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(s, nullptr);
  bad.text.length = 0;
  EXPECT_EQ(gtext_css_style_compute(d.ctx, r, nullptr, &bad, 1, nullptr, &s, &res), GTEXT_CSS_OK) << "no text and no length is an empty list";
  gtext_css_computed_free(s);
  s = nullptr;
  /* a parent of another context */
  GTEXT_CSS_Compute_Context * other = nullptr;
  ASSERT_EQ(gtext_css_compute_context_new(R(), nullptr, nullptr, &other, nullptr), GTEXT_CSS_OK);
  GTEXT_CSS_Style_Options none;
  memset(&none, 0, sizeof none);
  EXPECT_EQ(gtext_css_style_compute(other, nullptr, d.at("root")->style, nullptr, 0, &none, &s, &res), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(s, nullptr);
  /* reading attributes needs an element interface */
  EXPECT_EQ(gtext_css_style_compute(other, r, nullptr, nullptr, 0, nullptr, &s, &res), GTEXT_CSS_E_UNSUPPORTED);
  EXPECT_EQ(std::string(res.name), "attribute");
  /* ... and with no sources the entries alone are enough */
  EXPECT_EQ(gtext_css_style_compute(other, nullptr, nullptr, nullptr, 0, &none, &s, &res), GTEXT_CSS_OK);
  gtext_css_computed_free(s);
  gtext_css_compute_context_free(other);
}

TEST(CssStyleCall, AMissingCallbackIsNamed) {
  /* an interface with no `namespace_uri` cannot tell an SVG element from another */
  Doc d(svg("<rect id=\"r\" fill=\"red\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  GTEXT_CSS_Element_Interface iface = d.tree.table;
  iface.namespace_uri = nullptr;
  GTEXT_CSS_Compute_Options co = gtext_css_compute_options_default();
  co.elements = &iface;
  GTEXT_CSS_Compute_Context * ctx = nullptr;
  ASSERT_EQ(gtext_css_compute_context_new(R(), nullptr, &co, &ctx, nullptr), GTEXT_CSS_OK);
  GTEXT_CSS_Computed_Style * s = nullptr;
  GTEXT_CSS_Compute_Result res;
  EXPECT_EQ(gtext_css_style_compute(ctx, d.at("r"), nullptr, nullptr, 0, nullptr, &s, &res), GTEXT_CSS_E_UNSUPPORTED);
  EXPECT_EQ(std::string(res.name), "namespace_uri");
  GTEXT_CSS_Style_Options only_style = gtext_css_style_options_default();
  only_style.sources = GTEXT_CSS_STYLE_STYLE_ATTRIBUTE;
  EXPECT_EQ(gtext_css_style_compute(ctx, d.at("r"), nullptr, nullptr, 0, &only_style, &s, &res), GTEXT_CSS_OK) << "the style attribute does not need it";
  gtext_css_computed_free(s);
  gtext_css_compute_context_free(ctx);
}

TEST(CssStyleCall, AStyleIsReferenceCountedAndOutlivesItsOwnersOneByOne) {
  Doc d(svg("<rect id=\"r\" fill=\"red\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  GTEXT_CSS_Computed_Style * s = d.at("r")->style;
  GTEXT_CSS_Computed_Style * t = gtext_css_computed_retain(s);
  EXPECT_EQ(t, s);
  EXPECT_EQ(gtext_css_computed_retain(nullptr), nullptr);
  gtext_css_computed_free(t);
  EXPECT_EQ(d.value("r", "fill"), "rgb(255, 0, 0)") << "one owner is still here";
}

TEST(CssStyleCall, ReadsByNameInRegistryOrderAndWithTheCustomProperties) {
  Doc d(svg("<rect id=\"r\" style=\"--k: 1; fill: red\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  cmt::Inst * r = d.at("r");
  const GTEXT_CSS_Value_Set * set = nullptr;
  EXPECT_EQ(gtext_css_computed_get_by_name(r->style, "FILL", 4, &set, nullptr), GTEXT_CSS_OK) << "property names are ASCII case-insensitive";
  EXPECT_EQ(gtext_css_computed_get_by_name(r->style, "--k", 3, &set, nullptr), GTEXT_CSS_E_INVALID) << "a custom property has its own read";
  EXPECT_EQ(gtext_css_computed_get_by_name(r->style, "no-such", 7, &set, nullptr), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_computed_get(r->style, find(R(), "margin"), &set, nullptr), GTEXT_CSS_E_INVALID) << "a shorthand has no value";
  const GTEXT_CSS_Custom_Value * cv = nullptr;
  EXPECT_TRUE(gtext_css_computed_custom_find(r->style, "--k", 3, &cv));
  size_t cursor = 0, count = 0;
  GTEXT_CSS_Property_Id id = 0, last = 0;
  while (gtext_css_computed_next(r->style, &cursor, &id, &set)) {
    EXPECT_GT(id, last);
    EXPECT_NE(set, nullptr);
    last = id;
    count++;
  }
  EXPECT_GT(count, 300u);
  EXPECT_FALSE(gtext_css_computed_next(r->style, &cursor, &id, &set)) << "the end stays the end";
}

TEST(CssStyleCall, TheSpecifiedValueHasItsProvenance) {
  Doc d(svg("<rect id=\"r\" fill=\"red\" stroke=\"blue\" style=\"fill: green !important; --k: 2\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  cmt::Inst * r = d.at("r");
  GTEXT_CSS_Cascade_Entry e;
  ASSERT_TRUE(gtext_css_computed_specified(r->style, find(R(), "fill"), &e));
  EXPECT_TRUE(e.important);
  EXPECT_TRUE(e.element_attached);
  EXPECT_EQ(e.origin, GTEXT_CSS_ORIGIN_AUTHOR);
  EXPECT_GT(e.span.end, e.span.offset);
  EXPECT_NE(e.set, nullptr);
  ASSERT_TRUE(gtext_css_computed_specified(r->style, find(R(), "stroke"), &e));
  EXPECT_TRUE(e.presentational_hint);
  EXPECT_FALSE(e.important);
  EXPECT_FALSE(gtext_css_computed_specified(r->style, find(R(), "opacity"), &e)) << "nothing declared it";
  EXPECT_FALSE(gtext_css_computed_specified(r->style, 0, &e));
  EXPECT_TRUE(gtext_css_computed_specified_custom(r->style, "--k", 3, &e));
  EXPECT_FALSE(gtext_css_computed_specified_custom(r->style, "--nope", 6, &e));
  EXPECT_NE(gtext_css_computed_cascaded(r->style), nullptr);
  EXPECT_FALSE(gtext_css_computed_specified(nullptr, find(R(), "fill"), &e));
  /* a style made from a block has no cascade */
  cmp::Context ctx(R());
  cmp::Block b(R(), "fill: red");
  cmp::Style s;
  s.compute(ctx, &b);
  EXPECT_FALSE(gtext_css_computed_specified(s.s, find(R(), "fill"), &e));
  EXPECT_EQ(gtext_css_computed_cascaded(s.s), nullptr);
  EXPECT_EQ(gtext_css_computed_diagnostic_total(s.s), 0u);
}

TEST(CssStyleCall, DroppedDeclarationsAreDiagnosticsAndTheRestStands) {
  Doc d(svg("<rect id=\"r\" style=\"fill: red; nonsense: 1; stroke-width: banana;\n  width: 3px\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  cmt::Inst * r = d.at("r");
  EXPECT_EQ(d.value("r", "fill"), "rgb(255, 0, 0)");
  EXPECT_EQ(d.value("r", "width"), "3px");
  EXPECT_EQ(gtext_css_computed_diagnostic_total(r->style), 2u);
  GTEXT_CSS_Style_Diagnostic g;
  ASSERT_TRUE(gtext_css_computed_diagnostic(r->style, 0, &g));
  EXPECT_EQ(g.kind, GTEXT_CSS_STYLE_DIAG_UNKNOWN_PROPERTY);
  EXPECT_EQ(g.source, GTEXT_CSS_STYLE_SOURCE_STYLE_ATTRIBUTE);
  EXPECT_EQ(std::string(g.name.data, g.name.length), "nonsense");
  EXPECT_EQ(g.offset, 11u);
  EXPECT_EQ(g.line, 1u);
  ASSERT_TRUE(gtext_css_computed_diagnostic(r->style, 1, &g));
  EXPECT_EQ(g.kind, GTEXT_CSS_STYLE_DIAG_INVALID_VALUE);
  EXPECT_EQ(std::string(g.name.data, g.name.length), "stroke-width");
  GTEXT_CSS_Style_Options o = gtext_css_style_options_default();
  o.style_attribute_offset = 1000;
  Doc e(svg("<rect id=\"r\" style=\"x: 1\"/>"), false, &o);
  ASSERT_TRUE(gtext_css_computed_diagnostic(e.at("r")->style, 0, &g));
  EXPECT_EQ(g.offset, 1000u);
}

/* ---- entries and the cascade -------------------------------------------------------------------------------------------- */

struct Entries {
  std::vector<GTEXT_CSS_Style_Entry> list;
  std::vector<std::string> texts;
  void add(const std::string & text, uint32_t rule, unsigned specificity_b = 0) {
    texts.push_back(text);
    GTEXT_CSS_Style_Entry e;
    memset(&e, 0, sizeof e);
    e.keys.origin = GTEXT_CSS_ORIGIN_AUTHOR;
    e.keys.rule = rule;
    e.keys.specificity.b = specificity_b;
    list.push_back(e);
  }
  void fix() {
    for (size_t i = 0; i < list.size(); i++) {
      list[i].text = {texts[i].data(), texts[i].size()};
    }
  }
};

TEST(CssStyleEntries, TheOrderOfTheCascadeHoldsAcrossAttributesStyleAndRules) {
  Doc d(svg("<rect id=\"r\" fill=\"red\" opacity=\"0.1\" stroke-width=\"1\" style=\"stroke-width: 4px\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  Entries e;
  e.add("fill: green; stroke-width: 9px !important", 1);
  e.add("fill: blue", 2);
  e.add("fill: teal", 0, 1);
  e.fix();
  GTEXT_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gtext_css_style_compute(d.ctx, d.at("r"), nullptr, e.list.data(), e.list.size(), nullptr, &s, nullptr), GTEXT_CSS_OK);
  auto val = [&](const char * name) {
    const GTEXT_CSS_Value * v = gtext_css_computed_root(s, find(R(), name));
    char * out = nullptr;
    size_t n = 0;
    EXPECT_EQ(gtext_css_serialize_value_buffer(v, nullptr, &out, &n), GTEXT_CSS_OK);
    std::string t(out, n);
    gtext_css_serialize_buffer_free(nullptr, out);
    return t;
  };
  EXPECT_EQ(val("fill"), "rgb(0, 128, 128)") << "specificity first, then the order of appearance; the attribute is under all of them";
  EXPECT_EQ(val("stroke-width"), "9px") << "an important rule beats the style attribute's normal declaration";
  EXPECT_EQ(val("opacity"), "0.1") << "the attribute where no rule says";
  gtext_css_computed_free(s);
}

TEST(CssStyleEntries, TheImportantStyleAttributeBeatsTheImportantRule) {
  Doc d(svg("<rect id=\"r\" style=\"fill: red !important\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  Entries e;
  e.add("fill: green !important", 1);
  e.fix();
  GTEXT_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gtext_css_style_compute(d.ctx, d.at("r"), nullptr, e.list.data(), e.list.size(), nullptr, &s, nullptr), GTEXT_CSS_OK);
  GTEXT_CSS_Cascade_Entry w;
  ASSERT_TRUE(gtext_css_computed_specified(s, find(R(), "fill"), &w));
  EXPECT_TRUE(w.element_attached);
  gtext_css_computed_free(s);
}

TEST(CssStyleEntries, TheDiagnosticsOfAnEntryNameItsIndex) {
  Doc d(svg("<rect id=\"r\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  Entries e;
  e.add("fill: red", 0);
  e.add("fill: nonsense; bogus: 1", 1);
  e.fix();
  e.list[1].base_offset = 500;
  GTEXT_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gtext_css_style_compute(d.ctx, d.at("r"), nullptr, e.list.data(), e.list.size(), nullptr, &s, nullptr), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_css_computed_diagnostic_total(s), 2u);
  GTEXT_CSS_Style_Diagnostic g;
  ASSERT_TRUE(gtext_css_computed_diagnostic(s, 0, &g));
  EXPECT_EQ(g.source, GTEXT_CSS_STYLE_SOURCE_ENTRY);
  EXPECT_EQ(g.entry, 1u);
  EXPECT_EQ(g.offset, 500u);
  gtext_css_computed_free(s);
}

TEST(CssStyleEntries, AnEntryThatContradictsItsKeysIsRefused) {
  Doc d(svg("<rect id=\"r\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  Entries e;
  e.add("fill: red", 0);
  e.fix();
  e.list[0].keys.layer = 5; /* a layer, and the call has no layer registry */
  GTEXT_CSS_Computed_Style * s = nullptr;
  GTEXT_CSS_Compute_Result res;
  EXPECT_EQ(gtext_css_style_compute(d.ctx, d.at("r"), nullptr, e.list.data(), e.list.size(), nullptr, &s, &res), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(s, nullptr);
  EXPECT_EQ(res.status, GTEXT_CSS_E_INVALID);
}

TEST(CssStyleEntries, TheCandidateLimitIsTheCallsLimit) {
  Doc d(svg("<rect id=\"r\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  GTEXT_CSS_Style_Options o = gtext_css_style_options_default();
  o.candidates.max_candidates = 2;
  Entries e;
  e.add("fill: red; stroke: blue; opacity: 0.5", 0);
  e.fix();
  GTEXT_CSS_Computed_Style * s = nullptr;
  GTEXT_CSS_Compute_Result res;
  EXPECT_EQ(gtext_css_style_compute(d.ctx, d.at("r"), nullptr, e.list.data(), e.list.size(), &o, &s, &res), GTEXT_CSS_E_LIMIT_CANDIDATES);
  EXPECT_EQ(s, nullptr);
  o.candidates.max_candidates = 3;
  EXPECT_EQ(gtext_css_style_compute(d.ctx, d.at("r"), nullptr, e.list.data(), e.list.size(), &o, &s, &res), GTEXT_CSS_OK) << "at the bound";
  gtext_css_computed_free(s);
}

/* ---- the presentation attributes ---------------------------------------------------------------------------------------- */

std::string text_of(const char * attribute, const std::string & value, const GTEXT_CSS_Presentation_Options * o = nullptr, size_t * err = nullptr) {
  const char * element = !strcmp(attribute, "d") ? "path" : !strcmp(attribute, "patternTransform") ? "pattern" : "rect";
  const GTEXT_CSS_Presentation_Row * row = gtext_css_presentation_find(nullptr, kSvg, strlen(kSvg), element, strlen(element), attribute, strlen(attribute));
  EXPECT_NE(row, nullptr) << attribute;
  if (!row) {
    return "<no row>";
  }
  char * out = nullptr;
  size_t n = 0;
  const GTEXT_CSS_Status st = gtext_css_presentation_value_text(row, value.data(), value.size(), o, nullptr, &out, &n, err);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + gtext_css_status_string(st) + ">";
  }
  std::string s(out, n);
  gtext_allocator_free(nullptr, out);
  return s;
}

TEST(CssPresentation, TheSvgTransformSyntaxIsCssTransformFunctions) {
  EXPECT_EQ(text_of("transform", "translate(10,20)"), "translate(10px, 20px)");
  EXPECT_EQ(text_of("transform", "translate(10)"), "translate(10px)");
  EXPECT_EQ(text_of("transform", "scale(2) scale(2 3)"), "scale(2) scale(2, 3)");
  EXPECT_EQ(text_of("transform", "rotate(45)"), "rotate(45deg)");
  EXPECT_EQ(text_of("transform", "rotate(45 10 20)"), "translate(10px, 20px) rotate(45deg) translate(-10px, -20px)");
  EXPECT_EQ(text_of("transform", "rotate(45, -10, 0)"), "translate(-10px, 0px) rotate(45deg) translate(10px, 0px)");
  EXPECT_EQ(text_of("transform", "skewX(30)skewY(-5)"), "skewX(30deg) skewY(-5deg)");
  EXPECT_EQ(text_of("transform", "matrix(1 0 0 1 5 6)"), "matrix(1, 0, 0, 1, 5, 6)");
  EXPECT_EQ(text_of("transform", "matrix(1,0,0,1,5,.5)"), "matrix(1, 0, 0, 1, 5, .5)");
  EXPECT_EQ(text_of("transform", "translate(1e1-2)"), "translate(1e1px, -2px)") << "numbers need no separator before a sign";
  EXPECT_EQ(text_of("transform", "  "), "none");
  EXPECT_EQ(text_of("transform", " translate(1 2) , rotate(3) "), "translate(1px, 2px) rotate(3deg)");
  EXPECT_EQ(text_of("patternTransform", "scale(2)"), "scale(2)");
}

TEST(CssPresentation, AValueThatIsNotSvgSyntaxIsNoValueOfTheTransformAttributeAndSaysWhereSvgFailed) {
  /* CSS Transforms 1: "the syntax of the transform, patternTransform, gradientTransform attributes differ from the syntax of the 'transform' CSS property"; Chromium 156 and
     Firefox 158.0.1 refuse each of these in the attribute (they answer `none`) and read the same text in a `style` attribute where the property takes it. */
  size_t err = 0;
  EXPECT_EQ(text_of("transform", "translate(10px)", nullptr, &err), "<invalid argument>");
  EXPECT_EQ(err, 12u) << "at the `px` after the number";
  EXPECT_EQ(text_of("transform", "rotate(1 2)", nullptr, &err), "<invalid argument>") << "two arguments are no rotate";
  EXPECT_EQ(err, 0u);
  EXPECT_EQ(text_of("transform", "translate(1,)", nullptr, &err), "<invalid argument>");
  EXPECT_EQ(text_of("transform", "translate(1) ,", nullptr, &err), "<invalid argument>");
  EXPECT_EQ(text_of("transform", "bogus(1)", nullptr, &err), "<invalid argument>");
  for (const char * v : {"translate(10px,20px)", "translate(10%)", "rotate(45deg)", "rotate(45deg 10 20)", "scale(2px)", "skewX(30deg)", "skew(30)", "skewx(30)", "SKEWX(30)",
           "TRANSLATE(10)", "translateX(10)", "translateY(10px)", "scaleX(2)", "translate3d(1,2,3)", "rotateZ(45deg)", "perspective(10px)", "matrix3d(1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1)",
           "matrix(1,0,0,1,10)", "none", "inherit", "translate(calc(10))", "translate(var(--x))", "translate(10) /*c*/ rotate(5)", "translate(10) , , rotate(45)", "translate(10) bogus(1)",
           "translate(10.)", "translate(1e)", "translate(1 2 3)", "translate()", "rotate(1 2 3 4)", "translate(10 px)"}) {
    EXPECT_EQ(text_of("transform", v, nullptr, &err), "<invalid argument>") << v;
    EXPECT_NE(err, (size_t)-1) << v;
  }
  size_t ok = 7;
  EXPECT_EQ(text_of("transform", "scale(2)", nullptr, &ok), "scale(2)");
  EXPECT_EQ(ok, (size_t)-1);
  GTEXT_CSS_Presentation_Options o = gtext_css_presentation_options_default();
  o.svg_transform = false;
  EXPECT_EQ(text_of("transform", "translate(10)", &o), "translate(10)") << "without the option the value is the property's own";
  EXPECT_EQ(text_of("transform", "translate(10px)", &o), "translate(10px)");
}

TEST(CssPresentation, TheTransformAttributeIsReadInSvgSyntaxAndInNoOtherAndTheStyleAttributeIsCss) {
  /* the three attributes of the text, in the SVG syntax, are the CSS functions; in the CSS syntax they are invalid (the initial value, `none`), as in both browsers */
  Doc d(svg("<rect id=\"a\" transform=\"translate(10 20)\"/><rect id=\"b\" transform=\"translate(10px)\"/><rect id=\"c\" transform=\"rotate(45)\"/>"
            "<rect id=\"d\" transform=\"rotate(45deg)\"/><rect id=\"e\" transform=\"scale(2) skewX(30)\"/><rect id=\"f\" transform=\"translateX(10)\"/>"
            "<rect id=\"s\" style=\"transform: translate(10px)\"/><rect id=\"t\" transform=\"translate(1)\" style=\"transform: translate(10px)\"/>"
            "<rect id=\"u\" transform=\"translate(10px)\" style=\"transform: translate(2px)\"/>"
            "<pattern id=\"p\" patternTransform=\"scale(2)\"/><linearGradient id=\"l\" gradientTransform=\"rotate(30 5 5)\"/><linearGradient id=\"m\" gradientTransform=\"scale(2px)\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("a", "transform"), "translate(10px, 20px)");
  EXPECT_EQ(d.value("b", "transform"), "none") << "translate(10px) is no value of the attribute";
  EXPECT_EQ(d.value("c", "transform"), "rotate(45deg)");
  EXPECT_EQ(d.value("d", "transform"), "none");
  EXPECT_EQ(d.value("e", "transform"), "scale(2) skewX(30deg)");
  EXPECT_EQ(d.value("f", "transform"), "none") << "translateX() is not a function of the attribute";
  EXPECT_EQ(d.value("s", "transform"), "translate(10px)") << "the style attribute is a declaration: the CSS syntax";
  EXPECT_EQ(d.value("t", "transform"), "translate(10px)") << "...and it is above the attribute";
  EXPECT_EQ(d.value("u", "transform"), "translate(2px)");
  EXPECT_EQ(d.value("p", "transform"), "scale(2)");
  EXPECT_EQ(d.value("l", "transform"), "translate(5px, 5px) rotate(30deg) translate(-5px, -5px)");
  EXPECT_EQ(d.value("m", "transform"), "none");
  EXPECT_EQ(gtext_css_computed_diagnostic_total(d.at("b")->style), 1u);
  GTEXT_CSS_Style_Diagnostic g;
  ASSERT_TRUE(gtext_css_computed_diagnostic(d.at("b")->style, 0, &g));
  EXPECT_EQ(g.kind, GTEXT_CSS_STYLE_DIAG_INVALID_VALUE);
  EXPECT_EQ(g.offset, 12u) << "the `px`, where the syntax of the attribute stopped";
}

TEST(CssPresentation, PathDataIsAString) {
  EXPECT_EQ(text_of("d", "M0 0 L10 10"), "\"M0 0 L10 10\"");
  EXPECT_EQ(text_of("d", " M0,0 \"x\\ "), "\"M0,0 \\\"x\\\\\"");
  EXPECT_EQ(text_of("d", "M0 0\nL1 1"), "\"M0 0\\a L1 1\"");
  EXPECT_EQ(text_of("d", ""), "none");
  GTEXT_CSS_Presentation_Options o = gtext_css_presentation_options_default();
  o.path_data = false;
  EXPECT_EQ(text_of("d", "path('M0 0')", &o), "path('M0 0')");
}

TEST(CssPresentation, TheTableSaysWhichAttributeIsOnWhichElement) {
  auto find_on = [](const char * ns, const char * element, const char * attribute) {
    return gtext_css_presentation_find(nullptr, ns, ns ? strlen(ns) : 0, element, strlen(element), attribute, strlen(attribute));
  };
  EXPECT_NE(find_on(kSvg, "circle", "cx"), nullptr);
  EXPECT_EQ(find_on(kSvg, "rect", "cx"), nullptr) << "cx is on circle and ellipse";
  EXPECT_NE(find_on(kSvg, "rect", "rx"), nullptr);
  EXPECT_EQ(find_on(kSvg, "circle", "rx"), nullptr);
  EXPECT_NE(find_on(kSvg, "path", "d"), nullptr);
  EXPECT_EQ(find_on(kSvg, "rect", "d"), nullptr);
  EXPECT_NE(find_on(kSvg, "anything", "fill"), nullptr);
  EXPECT_EQ(find_on(kSvg, "animate", "fill"), nullptr) << "an animation element's own fill attribute";
  EXPECT_NE(find_on(kSvg, "g", "transform"), nullptr);
  EXPECT_EQ(find_on(kSvg, "pattern", "transform"), nullptr);
  EXPECT_NE(find_on(kSvg, "pattern", "patternTransform"), nullptr);
  EXPECT_EQ(find_on(kSvg, "linearGradient", "transform"), nullptr);
  EXPECT_NE(find_on(kSvg, "radialGradient", "gradientTransform"), nullptr);
  EXPECT_EQ(find_on(kSvg, "rect", "patterntransform"), nullptr) << "attribute names are case-sensitive";
  EXPECT_EQ(find_on("http://www.w3.org/1999/xhtml", "rect", "fill"), nullptr) << "only in the SVG namespace";
  EXPECT_EQ(find_on(nullptr, "rect", "fill"), nullptr);
  EXPECT_EQ(find_on(kSvg, "rect", "no-such-attribute"), nullptr);
  const GTEXT_CSS_Presentation_Table * t = gtext_css_presentation_table_svg2();
  EXPECT_EQ(t->count, 72u);
  for (size_t i = 0; i < t->count; i++) {
    EXPECT_NE(find(R(), t->rows[i].property), 0u) << t->rows[i].property << " is a property of the registry";
  }
}

TEST(CssPresentation, ATableOfTheCallersIsUsedInstead) {
  static const GTEXT_CSS_Presentation_Row rows[] = {
      {"bgcolor", "background-color", false, "body,td", GTEXT_CSS_PRESENTATION_CSS},
      {"fill", "stroke", false, NULL, GTEXT_CSS_PRESENTATION_CSS},
  };
  GTEXT_CSS_Presentation_Table table = {rows, 2};
  GTEXT_CSS_Style_Options o = gtext_css_style_options_default();
  o.presentation.table = &table;
  Doc d(svg("<rect id=\"r\" fill=\"red\" bgcolor=\"blue\"/><td id=\"t\" bgcolor=\"green\" fill=\"red\"/>"), false, &o);
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("r", "fill"), "rgb(0, 0, 0)") << "the table does not have SVG's fill";
  EXPECT_EQ(d.value("r", "stroke"), "rgb(255, 0, 0)") << "it has its own";
  EXPECT_EQ(d.value("r", "background-color"), "rgba(0, 0, 0, 0)") << "bgcolor is on body and td only";
  EXPECT_EQ(d.value("t", "background-color"), "rgb(0, 128, 0)");
}

TEST(CssPresentation, UnitlessLengthsAreUserUnitsInAnyLengthProperty) {
  Doc d(svg("<rect id=\"r\" stroke-width=\"2\" font-size=\"12\" letter-spacing=\"-1\" stroke-dashoffset=\"3\" stroke-dasharray=\"4,5 6\" x=\"7\" width=\"8\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("r", "stroke-width"), "2px");
  EXPECT_EQ(d.value("r", "font-size"), "12px");
  EXPECT_EQ(d.value("r", "letter-spacing"), "-1px");
  EXPECT_EQ(d.value("r", "stroke-dashoffset"), "3px");
  EXPECT_EQ(d.value("r", "stroke-dasharray"), "4px, 5px, 6px");
  EXPECT_EQ(d.value("r", "x"), "7px");
  EXPECT_EQ(d.value("r", "width"), "8px");
  GTEXT_CSS_Style_Options o = gtext_css_style_options_default();
  o.presentation.unitless_lengths = false;
  Doc e(svg("<rect id=\"r\" font-size=\"12\" stroke-width=\"2\"/>"), false, &o);
  ASSERT_EQ(e.status, GTEXT_CSS_OK);
  EXPECT_EQ(e.value("r", "font-size"), "16px") << "without the option a number is no length: dropped, and the initial value stands";
  EXPECT_EQ(gtext_css_computed_diagnostic_total(e.at("r")->style), 1u) << "font-size: 12 is not valid; stroke-width takes a number";
}

TEST(CssPresentation, ADropShadowTakesBareNumbersAsUserUnits) {
  struct C {
    const char * attrs;
    const char * expect;
  };
  const C cases[] = {
      {"filter=\"drop-shadow(blue 4 5 6)\"", "drop-shadow(rgb(0, 0, 255) 4px 5px 6px)"},
      {"filter=\"drop-shadow(4 5 6 blue)\"", "drop-shadow(rgb(0, 0, 255) 4px 5px 6px)"},
      {"filter=\"drop-shadow(4 5 6)\"", "drop-shadow(currentcolor 4px 5px 6px)"},
      {"filter=\"drop-shadow(10 15)\"", "drop-shadow(currentcolor 10px 15px 0px)"},
      {"filter=\"drop-shadow(currentColor 10 20)\"", "drop-shadow(currentcolor 10px 20px 0px)"},
      {"filter=\"drop-shadow(blue 0 0 30)\"", "drop-shadow(rgb(0, 0, 255) 0px 0px 30px)"},
      {"filter=\"drop-shadow(blue 4px 5 6px)\"", "drop-shadow(rgb(0, 0, 255) 4px 5px 6px)"},
      {"filter=\"drop-shadow(blue -4 -5)\"", "drop-shadow(rgb(0, 0, 255) -4px -5px 0px)"},
      {"filter=\"drop-shadow(blue 4.5 5.5)\"", "drop-shadow(rgb(0, 0, 255) 4.5px 5.5px 0px)"},
      {"filter=\"drop-shadow(blue 4 5) drop-shadow(red 1 2)\"", "drop-shadow(rgb(0, 0, 255) 4px 5px 0px) drop-shadow(rgb(255, 0, 0) 1px 2px 0px)"},
      {"filter=\"drop-shadow(blue calc(4px) 5)\"", "drop-shadow(rgb(0, 0, 255) 4px 5px 0px)"},
      {"filter=\"DROP-SHADOW(blue 4 5)\"", "drop-shadow(rgb(0, 0, 255) 4px 5px 0px)"},
  };
  for (const C & c : cases) {
    Doc d(svg(std::string("<rect id=\"r\" color=\"black\" ") + c.attrs + "/>"));
    ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
    EXPECT_EQ(d.value("r", "filter"), c.expect) << c.attrs;
  }
}

TEST(CssPresentation, TheFunctionsThatTakeABareNumberAreTheOnesBothBrowsersTake) {
  const char * const accepted[] = {"inset(10)", "circle(10)", "circle(10 at 5 5)", "ellipse(5 6)", "polygon(0 0, 10 10, 0 10)", "inset(10 round 5)", "xywh(0 0 10 10)",
      "rect(0 10 10 0)", "shape(from 0 0, line to 10 10)", "INSET(1 2)", "circle(10) fill-box"};
  for (const char * v : accepted) {
    Doc d(svg(std::string("<rect id=\"r\" clip-path=\"") + v + "\"/>"));
    ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
    const std::string got = d.value("r", "clip-path");
    EXPECT_NE(got, "none") << v;
    EXPECT_NE(got.find("px"), std::string::npos) << v << " -> " << got << ": the numbers are px lengths";
  }
  Doc c(svg("<rect id=\"r\" clip-path=\"circle(10 at 5 5)\"/>"));
  EXPECT_EQ(c.value("r", "clip-path"), "circle(10px at 5px 5px)");
  Doc p(svg("<rect id=\"r\" clip-path=\"polygon(0 0, 10 10, 0 10)\"/>"));
  EXPECT_EQ(p.value("r", "clip-path"), "polygon(0px 0px, 10px 10px, 0px 10px)");
}

TEST(CssPresentation, EveryLengthOfTheGrammarTakesABareNumber) {
  /* SVG 2, Attribute syntax: every <length>, <length-percentage> and <angle> of the grammar is [<length> | <number>] and so on, in whatever property of whatever table
     (a table of the caller's can name any property), inside a function too. */
  static const GTEXT_CSS_Presentation_Row rows[] = {
      {"sh", "shape-outside", false, NULL, GTEXT_CSS_PRESENTATION_CSS},
      {"bf", "backdrop-filter", false, NULL, GTEXT_CSS_PRESENTATION_CSS},
      {"cp", "clip-path", false, NULL, GTEXT_CSS_PRESENTATION_CSS},
      {"fi", "filter", false, NULL, GTEXT_CSS_PRESENTATION_CSS},
  };
  GTEXT_CSS_Presentation_Table table = {rows, 4};
  GTEXT_CSS_Style_Options o = gtext_css_style_options_default();
  o.presentation.table = &table;
  o.presentation.invalid_is_initial = false;
  Doc d(svg("<rect id=\"r\" sh=\"circle(10)\" bf=\"drop-shadow(blue 4 5) hue-rotate(45deg)\" cp=\"drop-shadow(blue 4 5)\" fi=\"circle(10)\"/>"
            "<rect id=\"q\" sh=\"circle(10px)\" bf=\"drop-shadow(blue 4px 5px)\" cp=\"circle(10)\" fi=\"drop-shadow(blue 4 5) blur(2)\"/>"),
      false, &o);
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("r", "shape-outside"), "circle(10px)") << "no browser has the attribute; the grammar of the property has a <length> there";
  EXPECT_EQ(d.value("r", "backdrop-filter"), "drop-shadow(rgb(0, 0, 255) 4px 5px 0px) hue-rotate(45deg)");
  EXPECT_EQ(d.value("r", "clip-path"), "none") << "drop-shadow() is not a shape";
  EXPECT_EQ(d.value("r", "filter"), "none") << "circle() is not a filter function";
  EXPECT_EQ(d.value("q", "shape-outside"), "circle(10px)");
  EXPECT_EQ(d.value("q", "backdrop-filter"), "drop-shadow(rgb(0, 0, 255) 4px 5px 0px)");
  EXPECT_EQ(d.value("q", "clip-path"), "circle(10px)");
  EXPECT_EQ(d.value("q", "filter"), "drop-shadow(rgb(0, 0, 255) 4px 5px 0px) blur(2px)");
}

TEST(CssPresentation, BlurTakesABareNumberAndHueRotateDoesNot) {
  /* blur( <length>? ) and hue-rotate( [ <angle> | <zero> ]? ): SVG 2 makes the symbols of the grammar take a number. Firefox 158 reads blur(4) and Chromium 156 does not, so the text and Firefox decide;
     no engine reads hue-rotate(45) (Chromium, Firefox, resvg, Inkscape), so the angle is the reading GTEXT_CSS_READING_ATTRIBUTE_ANGLE_NUMBER, 0 (css_readings.h). */
  struct C {
    const char * value;
    const char * expect;
  };
  const C cases[] = {
      {"blur(4)", "blur(4px)"}, {"blur(2.5)", "blur(2.5px)"}, {"blur(0)", "blur(0px)"}, 
      {"hue-rotate(45deg)", "hue-rotate(45deg)"}, {"blur(4) hue-rotate(45deg) drop-shadow(red 1 2)", "blur(4px) hue-rotate(45deg) drop-shadow(rgb(255, 0, 0) 1px 2px 0px)"},
      {"BLUR(4)", "blur(4px)"}, 
  };
  for (const C & c : cases) {
    Doc d(svg(std::string("<rect id=\"r\" filter=\"") + c.value + "\"/>"));
    ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
    EXPECT_EQ(d.value("r", "filter"), c.expect) << c.value;
  }
  /* an angle is not a length and a length is not an angle: the symbol decides */
  for (const char * v : {"hue-rotate(45)", "hue-rotate(-90.5)", "hue-rotate(1e1)", "blur(4) hue-rotate(45)", "blur(4deg)", "hue-rotate(45px)", "hue-rotate(45%)", "blur(-4)", "blur(4 5)", "hue-rotate(45 90)", "hue-rotate(calc(45))", "blur(calc(4))"}) {
    Doc d(svg(std::string("<rect id=\"r\" filter=\"") + v + "\"/>"));
    ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
    EXPECT_EQ(d.value("r", "filter"), "none") << v << " is invalid: the initial value";
    EXPECT_EQ(gtext_css_computed_diagnostic_total(d.at("r")->style), 1u) << v;
  }
}

TEST(CssPresentation, ABareNumberIsNoLengthWhereTheTextAndTheBrowsersRefuseIt) {
  /* the cases that keep their outcome: the forms that are not the leniency */
  const char * const refused[] = {
      "filter=\"drop-shadow(4)\"", "filter=\"drop-shadow(blue 4 5 6 7)\"", "filter=\"drop-shadow(red, 10, 15)\"", "filter=\"drop-shadow()\"",
      "filter=\"drop-shadow(blue 3% 4% 5%)\"", "filter=\"drop-shadow(blue 4 5 -6)\"", "filter=\"drop-shadow(blue calc(1px + 3) 5)\"", "filter=\"drop-shadow(blue calc(4) 5)\"",
      "filter=\"drop-shadow(4 blue 5)\"", "filter=\"drop-shadow(blue 4 5 blur(1))\"", "filter=\"blur(4deg)\"", "filter=\"hue-rotate(45px)\"",
      "clip-path=\"circle(calc(10))\"", "clip-path=\"circle(-10)\"", "clip-path=\"polygon(0 0 10 10)\""};
  for (const char * a : refused) {
    Doc d(svg(std::string("<rect id=\"r\" ") + a + "/>"));
    ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
    EXPECT_EQ(gtext_css_computed_diagnostic_total(d.at("r")->style), 1u) << a << " is invalid, with a diagnostic";
  }
  /* the same text is not a length in a style attribute or in a sheet */
  Doc s(svg("<style>#q{filter:drop-shadow(blue 4 5 6)}</style><rect id=\"r\" style=\"filter:drop-shadow(blue 4 5 6)\"/><rect id=\"q\"/>"));
  ASSERT_EQ(s.status, GTEXT_CSS_OK) << s.result.name;
  EXPECT_EQ(s.value("r", "filter"), "none");
  EXPECT_EQ(s.value("q", "filter"), "none");
  /* ... nor a bare angle, nor a bare number in a function of any property */
  Doc t(svg("<style>#q{filter:hue-rotate(45); clip-path: circle(10)}</style><rect id=\"r\" style=\"filter:hue-rotate(45); clip-path: inset(1)\"/><rect id=\"q\"/>"));
  ASSERT_EQ(t.status, GTEXT_CSS_OK) << t.result.name;
  EXPECT_EQ(t.value("r", "filter"), "none");
  EXPECT_EQ(t.value("r", "clip-path"), "none");
  EXPECT_EQ(t.value("q", "filter"), "none");
  EXPECT_EQ(t.value("q", "clip-path"), "none");
}

TEST(CssPresentation, TheStyleAttributeOfAnHtmlElementIsReadAndItsAttributesAreNotPresentation) {
  Doc d("<!doctype html><html><body><div id=\"x\" fill=\"red\" style=\"color: red\">t</div></body></html>", true);
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("x", "color"), "rgb(255, 0, 0)");
  EXPECT_EQ(d.value("x", "fill"), "rgb(0, 0, 0)") << "an HTML element has no presentation attribute `fill`";
  cmt::Inst * x = d.at("x");
  EXPECT_EQ(gtext_css_computed_diagnostic_total(x->style), 0u);
}

TEST(CssPresentation, AddingAnAttributeToACandidateSetMakesAHint) {
  cmp::Context ctx(R());
  GTEXT_CSS_Candidates * set = nullptr;
  ASSERT_EQ(gtext_css_candidates_new(R(), nullptr, nullptr, &set), GTEXT_CSS_OK);
  const GTEXT_CSS_Presentation_Row * row = gtext_css_presentation_find(nullptr, kSvg, strlen(kSvg), "rect", 4, "fill", 4);
  ASSERT_NE(row, nullptr);
  GTEXT_CSS_Cascade_Entry keys;
  memset(&keys, 0, sizeof keys);
  keys.important = true;           /* ignored */
  keys.element_attached = true;    /* ignored */
  keys.specificity.a = 5;          /* ignored */
  GTEXT_CSS_Presentation_Diagnostic pd;
  ASSERT_EQ(gtext_css_candidates_add_presentation(set, &keys, row, "red", 3, nullptr, &pd, nullptr), GTEXT_CSS_OK);
  EXPECT_EQ(pd.outcome, GTEXT_CSS_PRESENTATION_OK);
  GTEXT_CSS_Presentation_Options initial = gtext_css_presentation_options_default();
  initial.invalid_is_initial = true;
  ASSERT_EQ(gtext_css_candidates_add_presentation(set, &keys, row, "nonsense", 8, nullptr, &pd, nullptr), GTEXT_CSS_OK);
  EXPECT_EQ(pd.outcome, GTEXT_CSS_PRESENTATION_INVALID_VALUE);
  EXPECT_EQ(gtext_css_candidates_count(set), 1u) << "ignored by default";
  ASSERT_EQ(gtext_css_candidates_add_presentation(set, &keys, row, "nonsense", 8, &initial, &pd, nullptr), GTEXT_CSS_OK);
  EXPECT_EQ(gtext_css_candidates_count(set), 2u) << "the attribute, and the initial value that SVG 2 makes of an invalid one";
  GTEXT_CSS_Cascade_Entry e;
  ASSERT_TRUE(gtext_css_candidates_entry(set, 0, &e));
  EXPECT_TRUE(e.presentational_hint);
  EXPECT_FALSE(e.important);
  EXPECT_FALSE(e.element_attached);
  EXPECT_EQ(e.specificity.a, 0u);
  EXPECT_EQ(e.origin, GTEXT_CSS_ORIGIN_AUTHOR);
  ASSERT_TRUE(gtext_css_candidates_entry(set, 1, &e));
  EXPECT_TRUE(e.presentational_hint) << "the initial value is a hint of the same kind";
  EXPECT_EQ(e.specificity.a, 0u);
  ASSERT_EQ(gtext_css_candidates_add_presentation(set, &keys, row, "nonsense", 8, nullptr, &pd, nullptr), GTEXT_CSS_OK);
  EXPECT_EQ(pd.outcome, GTEXT_CSS_PRESENTATION_INVALID_VALUE);
  EXPECT_EQ(gtext_css_candidates_count(set), 2u) << "dropped: nothing is added";
  EXPECT_EQ(gtext_css_candidates_add_presentation(nullptr, &keys, row, "red", 3, nullptr, &pd, nullptr), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_candidates_add_presentation(set, &keys, nullptr, "red", 3, nullptr, &pd, nullptr), GTEXT_CSS_E_INVALID);
  gtext_css_candidates_free(set);
  static const GTEXT_CSS_Presentation_Row unknown = {"x", "no-such-property", false, NULL, GTEXT_CSS_PRESENTATION_CSS};
  GTEXT_CSS_Candidates * set2 = nullptr;
  ASSERT_EQ(gtext_css_candidates_new(R(), nullptr, nullptr, &set2), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_css_candidates_add_presentation(set2, &keys, &unknown, "1", 1, nullptr, &pd, nullptr), GTEXT_CSS_OK);
  EXPECT_EQ(pd.outcome, GTEXT_CSS_PRESENTATION_UNKNOWN_PROPERTY);
  gtext_css_candidates_free(set2);
}

/* ---- one test for each layer the style call stands on (the planted defects of tools/oracle/CSS_STYLE_PLANTS are each seen to fail one of these) ---- */

TEST(CssStyleLayers, TheUnitsOfTheValuesEngineAreTheStandards) {
  /* Values 4, 6.2: 1in = 2.54cm = 25.4mm = 101.6Q = 72pt = 6pc = 96px */
  Doc d(svg("<rect id=\"r\" style=\"stroke-width: 3pt; letter-spacing: 1in; word-spacing: 6pc; text-indent: 2.54cm; margin-left: 25.4mm; margin-right: 101.6Q\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("r", "stroke-width"), "4px");
  EXPECT_EQ(d.value("r", "letter-spacing"), "96px");
  EXPECT_EQ(d.value("r", "word-spacing"), "96px");
  EXPECT_EQ(d.value("r", "text-indent"), "96px");
  EXPECT_EQ(d.value("r", "margin-left"), "96px");
  EXPECT_EQ(d.value("r", "margin-right"), "96px");
}

TEST(CssStyleLayers, ACalculationIsSimplified) {
  Doc d(svg("<rect id=\"r\" style=\"stroke-width: calc(2 * (1px + 2px)); letter-spacing: calc(1px + 2px - 0.5px); word-spacing: calc(10% + 5%); margin-top: calc(2 * (1px + 1em))\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("r", "stroke-width"), "6px");
  EXPECT_EQ(d.value("r", "letter-spacing"), "2.5px");
  EXPECT_EQ(d.value("r", "word-spacing"), "15%");
  EXPECT_EQ(d.value("r", "margin-top"), "34px") << "a number times a sum of unlike terms: 2px and 2em (32px)";
}

TEST(CssStyleLayers, AColorKeepsItsChannels) {
  Doc d(svg("<rect id=\"r\" stroke=\"#123456\" fill=\"rgb(10 20 30 / 0.5)\" color=\"#abc\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  const std::string stroke = d.value("r", "stroke");
  EXPECT_TRUE(stroke == "rgb(18, 52, 86)" || stroke == "#123456") << stroke;
  EXPECT_EQ(d.value("r", "fill"), "rgba(10, 20, 30, 0.5)");
  const std::string color = d.value("r", "color");
  EXPECT_TRUE(color == "rgb(170, 187, 204)" || color == "#abc" || color == "#aabbcc") << color;
  /* the channels are in the value, whatever the spelling: a color read back as another is another color */
  const GTEXT_CSS_Value * v = gtext_css_computed_root(d.at("r")->style, find(R(), "stroke"));
  ASSERT_NE(v, nullptr);
  ASSERT_EQ(v->kind, GTEXT_CSS_VAL_COLOR);
  ASSERT_NE(v->color, nullptr);
  ASSERT_GE(v->color->component_count, 3u);
  EXPECT_EQ(v->color->components[0].value, 18.0);
  EXPECT_EQ(v->color->components[1].value, 52.0);
  EXPECT_EQ(v->color->components[2].value, 86.0);
}

TEST(CssStyleLayers, InheritedPropertiesAreInheritedAndTheOthersAreNot) {
  Doc d(svg("<g id=\"g\" font-weight=\"bold\" font-style=\"italic\" opacity=\"0.5\" overflow-x=\"hidden\" fill=\"red\"><rect id=\"r\"/></g>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("r", "font-weight"), "700");
  EXPECT_EQ(d.value("r", "font-style"), "italic");
  EXPECT_EQ(d.value("r", "fill"), "rgb(255, 0, 0)");
  EXPECT_EQ(d.value("r", "opacity"), "1") << "not inherited";
  EXPECT_EQ(d.value("r", "overflow-x"), "visible") << "not inherited";
}

TEST(CssStyleLayers, AShorthandIsDistributedAsTheStandardSays) {
  Doc d(svg("<rect id=\"r\" style=\"margin: 1px 2px 3px\"/><rect id=\"s\" style=\"padding: 1px 2px\"/><rect id=\"t\" style=\"margin: 1px 2px 3px 4px\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("r", "margin-top"), "1px");
  EXPECT_EQ(d.value("r", "margin-right"), "2px");
  EXPECT_EQ(d.value("r", "margin-bottom"), "3px");
  EXPECT_EQ(d.value("r", "margin-left"), "2px");
  EXPECT_EQ(d.value("s", "padding-top"), "1px");
  EXPECT_EQ(d.value("s", "padding-right"), "2px");
  EXPECT_EQ(d.value("s", "padding-bottom"), "1px");
  EXPECT_EQ(d.value("s", "padding-left"), "2px");
  EXPECT_EQ(d.value("t", "margin-left"), "4px");
}

TEST(CssStyleLayers, TheRuleOfAppearanceIsComparedBeforeTheDeclarationsOfTheList) {
  Doc d(svg("<rect id=\"r\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  Entries e;
  e.add("fill: green", 1);
  e.add("fill: blue", 0);
  e.fix();
  GTEXT_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gtext_css_style_compute(d.ctx, d.at("r"), nullptr, e.list.data(), e.list.size(), nullptr, &s, nullptr), GTEXT_CSS_OK);
  const GTEXT_CSS_Value * v = gtext_css_computed_root(s, find(R(), "fill"));
  char * out = nullptr;
  size_t n = 0;
  ASSERT_EQ(gtext_css_serialize_value_buffer(v, nullptr, &out, &n), GTEXT_CSS_OK);
  EXPECT_EQ(std::string(out, n), "rgb(0, 128, 0)") << "rule 1 appears after rule 0, whichever the call was given first";
  gtext_css_serialize_buffer_free(nullptr, out);
  gtext_css_computed_free(s);
}

TEST(CssStyleLayers, TheBudgetOfSubstitutionStopsAValueThatDoubles) {
  GTEXT_CSS_Substitute_Options limits = gtext_css_substitute_options_default();
  limits.max_substituted_tokens = 400;
  limits.max_element_substituted_tokens = 3000;
  std::string style = "--n0: lol;";
  for (int i = 1; i <= 14; i++) {
    style += "--n" + std::to_string(i) + ": var(--n" + std::to_string(i - 1) + ") var(--n" + std::to_string(i - 1) + ");";
  }
  Doc d(svg("<rect id=\"r\" style=\"" + style + "\"/>"), false, nullptr, nullptr, &limits);
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  const GTEXT_CSS_Custom_Value * cv = nullptr;
  cmt::Inst * r = d.at("r");
  int highest = -1;
  for (int i = 0; i <= 14; i++) {
    const std::string name = "--n" + std::to_string(i);
    if (gtext_css_computed_custom_find(r->style, name.data(), name.size(), &cv)) {
      highest = i;
    }
  }
  EXPECT_EQ(highest, 7) << "255 tokens (128 words and the spaces between them) are under the budget of 400, 511 are over it";
  EXPECT_FALSE(gtext_css_computed_custom_find(r->style, "--n10", 5, &cv)) << "2,047 tokens are over it";
  EXPECT_FALSE(gtext_css_computed_custom_find(r->style, "--n14", 5, &cv));
}

TEST(CssStyleLayers, ThePresentationAttributeIsAHintNotARule) {
  /* a hint is under every rule whatever the order the rules and the attribute were met in */
  Doc d(svg("<rect id=\"r\" fill=\"red\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  Entries e;
  e.add("fill: green", 0);
  e.fix();
  e.list[0].keys.sheet = 0;
  GTEXT_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gtext_css_style_compute(d.ctx, d.at("r"), nullptr, e.list.data(), e.list.size(), nullptr, &s, nullptr), GTEXT_CSS_OK);
  GTEXT_CSS_Cascade_Entry w;
  ASSERT_TRUE(gtext_css_computed_specified(s, find(R(), "fill"), &w));
  EXPECT_FALSE(w.presentational_hint);
  gtext_css_computed_free(s);
}


/* ---- the dump and the hash ---------------------------------------------------------------------------------------------- */

TEST(CssStyleLayers, DisplayContentsComputesToNoneOnAnSvgElementThatIsNoContainerOfRenderedContent) {
  /* Display 3, Appendix B: "display: contents computes to display: none." on the svg element and on the shapes; a, g, switch, use, tspan and textPath are
     stripped from the box tree instead, and text is not rendered. */
  Doc d(svg("<g id=\"g\" display=\"contents\"><rect id=\"r\" display=\"contents\"/></g><text id=\"t\" display=\"contents\"><tspan id=\"s\" display=\"contents\">x</tspan></text>"
            "<use id=\"u\" display=\"contents\" xlink:href=\"#r\"/><svg id=\"n\" display=\"contents\"><rect id=\"nr\" display=\"contents\"/></svg><switch id=\"sw\" display=\"contents\"><rect id=\"swr\"/></switch><a id=\"an\" display=\"contents\"><rect/></a><symbol id=\"sy\" display=\"contents\"/>", "display=\"contents\""));
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("root", "display"), "none");
  EXPECT_EQ(d.value("g", "display"), "contents");
  EXPECT_EQ(d.value("r", "display"), "none");
  EXPECT_EQ(d.value("t", "display"), "none");
  EXPECT_EQ(d.value("s", "display"), "contents");
  EXPECT_EQ(d.value("u", "display"), "contents");
  EXPECT_EQ(d.value("n", "display"), "contents") << "a nested svg has no CSS box layout of its own: it is a container that is rendered";
  EXPECT_EQ(d.value("nr", "display"), "none");
  EXPECT_EQ(d.value("sw", "display"), "none") << "both browsers compute a switch to none, and the specification does not name it among the elements it hoists";
  EXPECT_EQ(d.value("an", "display"), "contents") << "a is a container that is rendered (Firefox; Chromium computes it to none)";
  EXPECT_EQ(d.value("sy", "display"), "none") << "a symbol is never rendered: it cannot be unboxed";
  Doc h("<div id=\"d\" style=\"display: contents\"><span id=\"s\" style=\"display: contents\"></span></div>", true);
  ASSERT_EQ(h.status, GTEXT_CSS_OK);
  EXPECT_EQ(h.value("d", "display"), "contents") << "an element of HTML is not an SVG element";
}

TEST(CssStyleLayers, TheUsedColorSchemeOfNormalIsTheUserAgentDefaultAndNotThePreference) {
  /* Color Adjust 1: "The element color scheme is the same as the page color scheme" and, with no support, "return the UA default color scheme". */
  GTEXT_CSS_Environment env = gtext_css_environment_default();
  env.color_scheme = GTEXT_CSS_SCHEME_DARK;
  Doc d(svg("<rect id=\"n\" fill=\"light-dark(red, blue)\"/><rect id=\"ld\" fill=\"light-dark(red, blue)\" style=\"color-scheme: light dark\"/>"
            "<rect id=\"l\" fill=\"light-dark(red, blue)\" style=\"color-scheme: light\"/>"), false, nullptr, &env);
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("n", "fill"), "rgb(255, 0, 0)") << "normal: the page declares no scheme";
  EXPECT_EQ(d.value("ld", "fill"), "rgb(0, 0, 255)") << "the element supports dark and the preference is dark";
  EXPECT_EQ(d.value("l", "fill"), "rgb(255, 0, 0)");
}

TEST(CssStyleLayers, TheDashArrayIsOneCommaSeparatedListAndNegativeDashesAreInvalid) {
  /* SVG 2: the computed value of stroke-dasharray is "as comma separated list of absolute lengths or percentages"; Fill and Stroke 3: "Negative values are invalid." */
  Doc d(svg("<rect id=\"a\" style=\"stroke-dasharray: 1 2 3\"/><rect id=\"b\" style=\"stroke-dasharray: 1em, 2 3\"/><rect id=\"c\" style=\"stroke-dasharray: 4\"/>"
            "<rect id=\"n\" style=\"stroke-dasharray: 5 -1\"/><rect id=\"k\" style=\"stroke-dasharray: none\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("a", "stroke-dasharray"), "1px, 2px, 3px");
  EXPECT_EQ(d.value("b", "stroke-dasharray"), "16px, 2px, 3px");
  EXPECT_EQ(d.value("c", "stroke-dasharray"), "4px");
  EXPECT_EQ(d.value("n", "stroke-dasharray"), "none") << "dropped; the initial value stands";
  EXPECT_EQ(d.value("k", "stroke-dasharray"), "none");
}

TEST(CssStyleLayers, PaintOrderKeepsTheOrderItIsWrittenIn) {
  /* SVG 2: "If any of the three keywords are omitted, they are painted last, in the order they would be painted with paint-order: normal." */
  Doc d(svg("<rect id=\"a\" style=\"paint-order: markers fill\"/><rect id=\"b\" style=\"paint-order: stroke fill markers\"/><rect id=\"c\" style=\"paint-order: markers stroke\"/>"
            "<rect id=\"e\" style=\"paint-order: fill stroke markers\"/><rect id=\"f\" paint-order=\"stroke markers\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("a", "paint-order"), "markers fill") << "computed value: as specified";
  EXPECT_EQ(d.value("b", "paint-order"), "stroke fill markers");
  EXPECT_EQ(d.value("c", "paint-order"), "markers stroke");
  EXPECT_EQ(d.value("e", "paint-order"), "fill stroke markers");
  EXPECT_EQ(d.value("f", "paint-order"), "stroke markers");
}

TEST(CssStyleLayers, NormalWordSpacingComputesToZeroAndAZeroLetterSpacingToNormal) {
  /* Text 3 gives word-spacing the computed value "an absolute length", and normal is no additional spacing. */
  Doc d(svg("<rect id=\"a\"/><rect id=\"b\" style=\"word-spacing: 0\"/><rect id=\"c\" style=\"letter-spacing: normal\"/><rect id=\"z\" style=\"letter-spacing: 0\"/><rect id=\"e\" style=\"letter-spacing: 2px\"/>", "style=\"word-spacing: normal\""));
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name;
  EXPECT_EQ(d.value("root", "word-spacing"), "0px");
  EXPECT_EQ(d.value("a", "word-spacing"), "0px");
  EXPECT_EQ(d.value("c", "letter-spacing"), "normal");
  EXPECT_EQ(d.value("z", "letter-spacing"), "normal");
  EXPECT_EQ(d.value("e", "letter-spacing"), "2px");
}

/* ---- what the review found alive under mutation ---------------------------------------------------------------------------- */

std::string repeat_declarations(size_t n) {
  std::string s;
  for (size_t i = 0; i < n; i++) {
    s += "nonsense" + std::to_string(i) + ": 1; ";
  }
  return s;
}

TEST(CssStyleDiagnostics, TheStyleKeepsTheFirst1024AndCountsTheRest) {
  Doc d(svg("<rect id=\"r\" style=\"" + repeat_declarations(1100) + "\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  const GTEXT_CSS_Computed_Style * s = d.at("r")->style;
  EXPECT_EQ(gtext_css_computed_diagnostic_total(s), 1100u);
  GTEXT_CSS_Style_Diagnostic g;
  EXPECT_TRUE(gtext_css_computed_diagnostic(s, 1023, &g)) << "the last kept";
  EXPECT_EQ(std::string(g.name.data, g.name.length), "nonsense1023");
  EXPECT_FALSE(gtext_css_computed_diagnostic(s, 1024, &g)) << "the first not kept";
  /* a bound of the caller's */
  GTEXT_CSS_Style_Options o = gtext_css_style_options_default();
  o.candidates.max_diagnostics = 3;
  Doc e(svg("<rect id=\"r\" style=\"" + repeat_declarations(5) + "\"/>"), false, &o);
  ASSERT_EQ(e.status, GTEXT_CSS_OK);
  EXPECT_EQ(gtext_css_computed_diagnostic_total(e.at("r")->style), 5u);
  EXPECT_TRUE(gtext_css_computed_diagnostic(e.at("r")->style, 2, &g));
  EXPECT_FALSE(gtext_css_computed_diagnostic(e.at("r")->style, 3, &g));
  o.candidates.max_diagnostics = 5;
  Doc f(svg("<rect id=\"r\" style=\"" + repeat_declarations(5) + "\"/>"), false, &o);
  EXPECT_TRUE(gtext_css_computed_diagnostic(f.at("r")->style, 4, &g)) << "a bound that is met keeps them all";
  EXPECT_FALSE(gtext_css_computed_diagnostic(f.at("r")->style, 5, &g));
}

TEST(CssStyleDiagnostics, ADiagnosticSaysHowManyBytesItCoversAndWhyItWasDropped) {
  Doc d(svg("<rect id=\"r\" style=\"nonsense: 1; stroke-width: banana; voice-family: x\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  const GTEXT_CSS_Computed_Style * s = d.at("r")->style;
  GTEXT_CSS_Style_Diagnostic g;
  ASSERT_TRUE(gtext_css_computed_diagnostic(s, 0, &g));
  EXPECT_EQ(g.kind, GTEXT_CSS_STYLE_DIAG_UNKNOWN_PROPERTY);
  EXPECT_EQ(g.length, std::string("nonsense: 1").size());
  ASSERT_TRUE(gtext_css_computed_diagnostic(s, 1, &g));
  EXPECT_EQ(g.kind, GTEXT_CSS_STYLE_DIAG_INVALID_VALUE);
  EXPECT_EQ(g.length, std::string("stroke-width: banana").size());
  EXPECT_EQ(g.offset, std::string("nonsense: 1; ").size());
  ASSERT_TRUE(gtext_css_computed_diagnostic(s, 2, &g));
  EXPECT_EQ(g.kind, GTEXT_CSS_STYLE_DIAG_UNJUDGEABLE) << "a property whose value this library cannot judge";
  EXPECT_EQ(std::string(g.name.data, g.name.length), "voice-family");
  /* the kinds of a presentation attribute, through a table of the caller's */
  static const GTEXT_CSS_Presentation_Row rows[] = {
      {"fill", "fill", false, NULL, GTEXT_CSS_PRESENTATION_CSS},
      {"zz", "no-such-property", false, NULL, GTEXT_CSS_PRESENTATION_CSS},
      {"vf", "voice-family", false, NULL, GTEXT_CSS_PRESENTATION_CSS},
  };
  GTEXT_CSS_Presentation_Table table = {rows, 3};
  GTEXT_CSS_Style_Options o = gtext_css_style_options_default();
  o.presentation.table = &table;
  Doc e(svg("<rect id=\"r\" fill=\"12px\" zz=\"1\" vf=\"x\"/>"), false, &o);
  ASSERT_EQ(e.status, GTEXT_CSS_OK);
  const GTEXT_CSS_Computed_Style * es = e.at("r")->style;
  ASSERT_EQ(gtext_css_computed_diagnostic_total(es), 3u);
  GTEXT_CSS_Style_Diagnostic kinds[3];
  for (size_t i = 0; i < 3; i++) {
    ASSERT_TRUE(gtext_css_computed_diagnostic(es, i, &kinds[i]));
    EXPECT_EQ(kinds[i].source, GTEXT_CSS_STYLE_SOURCE_PRESENTATION);
    EXPECT_EQ(kinds[i].length, 0u) << "a place, not a span";
  }
  EXPECT_EQ(kinds[0].kind, GTEXT_CSS_STYLE_DIAG_INVALID_VALUE);
  EXPECT_EQ(kinds[1].kind, GTEXT_CSS_STYLE_DIAG_UNKNOWN_PROPERTY);
  EXPECT_EQ(kinds[2].kind, GTEXT_CSS_STYLE_DIAG_UNJUDGEABLE);
}

TEST(CssStyleEntries, TheCallsOwnKeysAreNotTheCallersToSet) {
  /* "`presentational_hint` and `element_attached` are the call's own and are ignored here" */
  Doc d(svg("<rect id=\"r\" fill=\"green\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  Entries e;
  e.add("fill: red", 0, 1);
  e.add("fill: blue", 1, 0);
  e.fix();
  e.list[1].keys.element_attached = true; /* an attached declaration would beat a rule of any specificity */
  GTEXT_CSS_Computed_Style * s = nullptr;
  ASSERT_EQ(gtext_css_style_compute(d.ctx, d.at("r"), nullptr, e.list.data(), e.list.size(), nullptr, &s, nullptr), GTEXT_CSS_OK);
  GTEXT_CSS_Cascade_Entry w;
  ASSERT_TRUE(gtext_css_computed_specified(s, find(R(), "fill"), &w));
  EXPECT_FALSE(w.element_attached);
  EXPECT_EQ(w.specificity.b, 1u) << "the rule of the higher specificity wins: the flag of the entry is ignored";
  gtext_css_computed_free(s);
  Entries f;
  f.add("fill: red", 0, 0);
  f.add("fill: blue", 1, 0);
  f.fix();
  f.list[1].keys.presentational_hint = true; /* a hint would lose to every rule */
  ASSERT_EQ(gtext_css_style_compute(d.ctx, d.at("r"), nullptr, f.list.data(), f.list.size(), nullptr, &s, nullptr), GTEXT_CSS_OK);
  ASSERT_TRUE(gtext_css_computed_specified(s, find(R(), "fill"), &w));
  EXPECT_FALSE(w.presentational_hint);
  EXPECT_EQ(w.rule, 1u) << "the later of two equal rules wins: the entry is no hint";
  gtext_css_computed_free(s);
}

TEST(CssPresentation, TheEscapesOfAPathAreTheLineBreaksOfCss) {
  EXPECT_EQ(text_of("d", "M0 0\rL1 1"), "\"M0 0\\d L1 1\"");
  EXPECT_EQ(text_of("d", "M0 0\fL1 1"), "\"M0 0\\c L1 1\"");
  EXPECT_EQ(text_of("d", "M0 0\r\nL1 1"), "\"M0 0\\d \\a L1 1\"");
  EXPECT_EQ(text_of("d", "M0 0 \\ L"), "\"M0 0 \\\\ L\"");
}

TEST(CssPresentation, TheNumbersOfAnSvgTransformAreCssNumberTokensThatFitAFloat) {
  /* CSS Transforms 1: the numbers of the attribute are the <number-token> of CSS Syntax: `5.` and `1.e2` are not (both browsers refuse them), a number that does not fit
     a float is refused by both too (the text does not say). */
  EXPECT_EQ(text_of("transform", "translate(1E+2, 3e-1)"), "translate(1E+2px, 3e-1px)");
  EXPECT_EQ(text_of("transform", "translate(1e1.5)"), "translate(1e1px, .5px)") << "the exponent ends the number; `.5` is the next";
  EXPECT_EQ(text_of("transform", "translate(1.5.5)"), "translate(1.5px, .5px)");
  EXPECT_EQ(text_of("transform", "translate(.5.5)"), "translate(.5px, .5px)");
  EXPECT_EQ(text_of("transform", "translate(1-2)"), "translate(1px, -2px)");
  size_t err = 0;
  for (const char * v : {"translate(5.)", "translate(-5.)", "translate(1.e2)", "scale(2. 3)", "rotate(1. 2 3)", "translate(1e)", "translate(1e+)", "translate(-)", "translate(+.)"}) {
    EXPECT_EQ(text_of("transform", v, nullptr, &err), "<invalid argument>") << v;
  }
  EXPECT_EQ(text_of("transform", "translate(5.)", nullptr, &err), "<invalid argument>");
  EXPECT_EQ(err, 11u) << "at the point that no digit follows: the number ends before it";
  EXPECT_EQ(text_of("transform", "translate(1e)", nullptr, &err), "<invalid argument>") << "an exponent with no digits is not part of the number: the `e` is what fails";
  EXPECT_EQ(err, 11u);
  EXPECT_EQ(text_of("transform", "rotate(10 0 0)"), "translate(0px, 0px) rotate(10deg) translate(0px, 0px)") << "a zero has no sign when it is negated";
  EXPECT_EQ(text_of("transform", "rotate(10 -0 0.0)"), "translate(-0px, 0.0px) rotate(10deg) translate(0px, 0.0px)") << "...but the written one keeps its sign";
  /* the range of a float, 3.4028234663852886e38 */
  for (const char * ok : {"translate(1e38)", "translate(3.4e38)", "translate(340282346638528859811704183484516925440)", "translate(0.000000000000000000000000000000000000000000001)",
           "translate(1e-400)", "translate(0.0e999)", "translate(00000000000000000000000000000000000000001)", "translate(0.340282346638528859811704183484516925440e39)",
           "translate(340282346638528859811704183484516925440.0000000000000000000000000000000000000000000000000000)",
           "translate(340282346638528859811704183484516925440000000000000000000000000e-24)"}) {
    EXPECT_NE(text_of("transform", ok), "<invalid argument>") << ok;
  }
  for (const char * bad : {"translate(3.5e38)", "translate(1e39)", "translate(1e400)", "translate(-1e39)", "scale(1e39)", "rotate(1e39)", "rotate(1 1e39 0)", "matrix(1e39 0 0 1 0 0)",
           "translate(340282346638528860000000000000000000001)", "translate(3402823466385288600000000000000000000000)", "translate(0.34028236e39)", "translate(34028236e31)",
           "translate(3.4028236e38)", "translate(3.4028234663852886e38)", "translate(340282346638528859811704183484516925440.1)", "translate(340282346638528859811704183484516925441)",
           "translate(3402823466385288598117041834845169254400000000000000000000000000000001e-31)",
           "translate(340282346638528859811704183484516925440.0000000000000000000000000000000000000000000000000001)"}) {
    EXPECT_EQ(text_of("transform", bad, nullptr, &err), "<invalid argument>") << bad;
  }
}

TEST(CssPresentation, ACommaNeedsANumberAfterItAndSaysWhere) {
  size_t err = 99;
  EXPECT_EQ(text_of("transform", "translate(1,)", nullptr, &err), "<invalid argument>");
  EXPECT_EQ(err, 12u) << "at the parenthesis after the comma";
  err = 99;
  EXPECT_EQ(text_of("transform", "translate(1) ,", nullptr, &err), "<invalid argument>");
  EXPECT_EQ(err, 14u) << "at the end, where the transform the comma needs is not";
  err = 99;
  EXPECT_EQ(text_of("transform", "translate(1),scale(2)", nullptr, &err), "translate(1px) scale(2)") << "a comma between transforms is allowed";
  EXPECT_EQ(err, (size_t)-1);
}

TEST(CssPresentation, OnlyTheNamespaceOfSvgIsSvg) {
  const char * foreign = "http://www.w3.org/2000/svx"; /* as long as SVG's, and not it */
  ASSERT_EQ(strlen(foreign), strlen(kSvg));
  EXPECT_EQ(gtext_css_presentation_find(nullptr, foreign, strlen(foreign), "rect", 4, "fill", 4), nullptr);
  EXPECT_NE(gtext_css_presentation_find(nullptr, kSvg, strlen(kSvg), "rect", 4, "fill", 4), nullptr);
  /* display: contents is none on an element of SVG that is no container; on a foreign element of the same length of namespace it is what it says */
  Doc d(svg("<f:thing xmlns:f=\"http://www.w3.org/2000/svx\" id=\"f\" style=\"display: contents\"/><thing id=\"s\" style=\"display: contents\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("f", "display"), "contents");
  EXPECT_EQ(d.value("s", "display"), "none");
}

/* Color Adjust 1: for `normal`, "the element color scheme is the same as the page color scheme": below a root that declares `dark`, `color-scheme: normal` is dark. */
TEST(CssStyleComputedCompletion, NormalBelowADarkRootIsDark) {
  Doc d("<html style=\"color-scheme: dark\"><body><p id=\"a\" style=\"color-scheme: normal; color: light-dark(red, blue)\"></p></body></html>", true);
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("a", "color"), "rgb(0, 0, 255)");
  // the page is the root element: a dark element below a light root does not make the page dark
  Doc e("<html><body><div style=\"color-scheme: dark\"><p id=\"a\" style=\"color-scheme: normal; color: light-dark(red, blue)\"></p></div></body></html>", true);
  ASSERT_EQ(e.status, GTEXT_CSS_OK);
  EXPECT_EQ(e.value("a", "color"), "rgb(255, 0, 0)");
}

TEST(CssStyleDump, ALineBreakOfAnyKindInACustomValueIsASpaceInTheDump) {
  Doc d("<div id=\"x\" style=\"--s: a&#12;b&#13;c&#10;d\"></div>", true);
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  const std::string text = dump_of(d.at("x")->style);
  EXPECT_NE(text.find("\n--s: a b c d\n"), std::string::npos) << text.substr(0, 160);
}

// A custom property name is any string of two dashes and at least one more code point but U+0000 (Chromium and Firefox keep `--a b`, `--a+b`, `--a\` and a name with a control character, and write
// them as identifiers); the name is the string it is, so a backslash in it is a backslash.
TEST(CssBlockCustomNames, AnyNameOfTwoDashesAndMoreIsAProperty) {
  GTEXT_CSS_Declaration_Block * b = nullptr;
  ASSERT_EQ(gtext_css_block_new(R(), nullptr, &b), GTEXT_CSS_OK);
  struct Case {
    const char * name;
    bool ok;
  };
  for (const Case & c : {Case{"--a", true}, Case{"--\\123456 b", true}, Case{"--\\1234567 b", true}, Case{"--\\1234567b", true}, Case{"--\\12345 b", true},
           Case{"--\\41 ", true}, Case{"--a\\\t", true}, Case{"--", false}, Case{"---", true}, Case{"-a", false}, Case{"--a\\\f", true}, Case{"--a\\\r", true}, Case{"--a b", true}}) {
    const size_t before = gtext_css_block_count(b);
    GTEXT_CSS_Property_Outcome outcome = GTEXT_CSS_PROP_RESULT_UNKNOWN;
    ASSERT_EQ(gtext_css_block_add_text(b, c.name, strlen(c.name), "1", 1, false, nullptr, &outcome, nullptr), GTEXT_CSS_OK) << c.name;
    EXPECT_EQ(gtext_css_block_count(b) - before, c.ok ? 1u : 0u) << c.name;
  }
  gtext_css_block_free(b);
  /* the candidate set says the same of a name written as text */
  GTEXT_CSS_Candidates * set = nullptr;
  ASSERT_EQ(gtext_css_candidates_new(R(), nullptr, nullptr, &set), GTEXT_CSS_OK);
  GTEXT_CSS_Cascade_Entry keys;
  memset(&keys, 0, sizeof keys);
  keys.origin = GTEXT_CSS_ORIGIN_AUTHOR;
  GTEXT_CSS_Property_Outcome outcome = GTEXT_CSS_PROP_RESULT_VALID;
  ASSERT_EQ(gtext_css_candidates_add_text(set, &keys, "--a b", 5, "1", 1, nullptr, &outcome, nullptr), GTEXT_CSS_OK);
  EXPECT_EQ(outcome, GTEXT_CSS_PROP_RESULT_VALID) << "a name with a space is a property";
  outcome = GTEXT_CSS_PROP_RESULT_UNKNOWN;
  ASSERT_EQ(gtext_css_candidates_add_text(set, &keys, "--a\\+b", 6, "1", 1, nullptr, &outcome, nullptr), GTEXT_CSS_OK);
  EXPECT_EQ(outcome, GTEXT_CSS_PROP_RESULT_VALID);
  gtext_css_candidates_free(set);
}

/* Values 4, "calc()": a calculation is clamped to the range its slot allows when it is computed, and the grid line is `<integer [-inf,-1]> | <integer [1,inf]>` in
   the pin, an integer that is not zero: the slot is the union of the two ranges, so calc(3) is 3, calc(-2) is -2, and a value in the gap (0) goes to the nearest bound
   of the union, a tie to the lower one (both browsers compute 3 and 3 foo; the tie is recorded as the lower bound). */
TEST(CssStyleComputedCompletion, ACalculationInAGridLineIsClampedToTheUnionOfItsRanges) {
  Doc d("<div id=\"a\" style=\"grid-row-start: calc(3) foo\"></div><div id=\"b\" style=\"grid-row-start: calc(3)\"></div>"
        "<div id=\"c\" style=\"grid-row-start: calc(-2)\"></div><div id=\"e\" style=\"grid-row-start: calc(0)\"></div>"
        "<div id=\"g\" style=\"grid-row-start: calc(10) bar\"></div>", true);
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("a", "grid-row-start"), "3 foo");
  EXPECT_EQ(d.value("b", "grid-row-start"), "3");
  EXPECT_EQ(d.value("c", "grid-row-start"), "-2");
  EXPECT_EQ(d.value("e", "grid-row-start"), "-1");
  EXPECT_EQ(d.value("g", "grid-row-start"), "10 bar");
}

/* Easing 2, 2.3: "steps() = steps( <integer>, <step-position>? )" says nothing of the form of the integer; a tree-counting function is an integer (Values 5), so the
   count of steps is the element's index, and a count below the least the position allows is the least (2.3). Grid 2, 8.3: "Negative integers or zero are invalid" after
   span, so a calculation there is clamped to 1. The index of the third child is 3. */
TEST(CssStyleComputedCompletion, ATreeCountingFunctionIsTheCountOfSteps) {
  Doc d("<div id=\"a\" style=\"animation-timing-function: steps(sibling-index(), start); grid-row-start: span calc(sibling-index() - 2)\"></div>"
        "<div id=\"b\" style=\"animation-timing-function: steps(sibling-index() + 1, end)\"></div>"
        "<div id=\"c\" style=\"animation-timing-function: steps(calc(sibling-index() * 2), jump-both); grid-row-start: span calc(sibling-index() - 2)\"></div>", true);
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("a", "animation-timing-function"), "steps(1, start)");
  EXPECT_EQ(d.value("a", "grid-row-start"), "span 1");
  EXPECT_EQ(d.value("c", "animation-timing-function"), "steps(6, jump-both)");
  EXPECT_EQ(d.value("c", "grid-row-start"), "span 1");
}

/* Values 5, 6.1: sibling-index() and sibling-count() are <integer>s, so a channel of a color function may be a calculation of them (Color 4, 4.2: a channel is a <number>, and a
   math function that resolves to one stands in it). The color is then computed for the element: the third child of three is index 3, count 3. Both browsers answer the same
   (rgb(0, 0, 150) for the third child's `rgb(0 0 calc(sibling-index() * 50))`), and a color kept as written would not be a computed value. */
TEST(CssStyleComputedCompletion, ATreeCountingFunctionInAColorChannelIsTheElementsCount) {
  Doc d("<div id=\"a\" style=\"color: rgb(0 0 calc(sibling-index() * 50)); background-color: rgb(calc(sibling-count() * 10) 0 0)\"></div>"
        "<div id=\"b\" style=\"color: rgb(0 0 calc(sibling-index() * 50)); border-top-color: hsl(calc(sibling-index() * 60) 100% 50%)\"></div>"
        "<div id=\"c\" style=\"color: rgb(0 0 calc(sibling-index() * 50)); background-color: rgb(from red r g calc(sibling-index() * 50)); "
        "border-left-color: color-mix(in srgb, rgb(0 0 calc(sibling-index() * 50)), white 50%)\"></div>", true);
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("a", "color"), "rgb(0, 0, 50)");
  EXPECT_EQ(d.value("a", "background-color"), "rgb(30, 0, 0)");
  EXPECT_EQ(d.value("b", "color"), "rgb(0, 0, 100)");
  EXPECT_EQ(d.value("b", "border-top-color"), "rgb(0, 255, 0)");
  EXPECT_EQ(d.value("c", "color"), "rgb(0, 0, 150)");
  EXPECT_EQ(d.value("c", "background-color"), "color(srgb 1 0 0.588235)");
  EXPECT_EQ(d.value("c", "border-left-color"), "color(srgb 0.5 0.5 0.794118)");
}

/* The cases `sibling-color.1` to `.6` of the browsers' record (tools/conformance/css_browser_answers.jsonl, read in the place they were asked: the 31st to the 36th of 120
   siblings): Chromium 156.0.8078.47 and Firefox 158.0.1 give exactly these answers, except that for the color-mix() one Firefox ends in ...628 where Chromium (and this
   library) end in ...627. */
TEST(CssStyleComputedCompletion, TheTreeCountingColorsAreWhatBothRecordedBrowsersAnswer) {
  const char * const style[] = {"color: rgb(0 0 calc(sibling-index() * 1))", "background-color: rgb(calc(sibling-count() * 1) 0 0)",
      "border-top-color: hsl(calc(sibling-index() * 1) 100% 50%)", "background-image: linear-gradient(rgb(1 2 3), rgb(0 0 calc(sibling-index() * 1)))",
      "border-left-color: color-mix(in srgb, rgb(0 0 calc(sibling-index() * 1)), white 50%)", "background-color: rgb(from red r g calc(sibling-index()))"};
  const char * const prop[] = {"color", "background-color", "border-top-color", "background-image", "border-left-color", "background-color"};
  const char * const want[] = {"rgb(0, 0, 31)", "rgb(120, 0, 0)", "rgb(255, 140, 0)", "linear-gradient(rgb(1, 2, 3), rgb(0, 0, 34))", "color(srgb 0.5 0.5 0.568627)",
      "color(srgb 1 0 0.141176)"};
  std::string html;
  for (int i = 1; i <= 120; i++) {
    html += "<div id=\"n" + std::to_string(i) + "\"";
    if (i >= 31 && i <= 36) {
      html += std::string(" style=\"") + style[i - 31] + "\"";
    }
    html += "></div>";
  }
  Doc d(html.c_str(), true);
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  for (int i = 0; i < 6; i++) {
    EXPECT_EQ(d.value(("n" + std::to_string(31 + i)).c_str(), prop[i]), want[i]) << style[i];
  }
}

/* The colors inside an image are computed as the property `color` computes them (Images 3, 3.1.3: the stops are <color>s), so a gradient's stop is the element's number too. */
TEST(CssStyleComputedCompletion, ATreeCountingFunctionInAGradientStopIsTheElementsCount) {
  Doc d("<div id=\"a\" style=\"background-image: linear-gradient(rgb(1 2 3), rgb(0 0 calc(200 * sibling-index())))\"></div>"
        "<div id=\"b\" style=\"background-image: linear-gradient(rgb(1 2 3), rgb(0 0 calc(10 * sibling-index())))\"></div>", true);
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("a", "background-image"), "linear-gradient(rgb(1, 2, 3), rgb(0, 0, 200))");
  EXPECT_EQ(d.value("b", "background-image"), "linear-gradient(rgb(1, 2, 3), rgb(0, 0, 20))");
}

TEST(CssStyleDump, ItIsVersionedSortedByTheBytesOfTheNamesAndOneLineAProperty) {
  Doc d(svg("<rect id=\"r\" style=\"--b: 1; --a: 2; -x-unknown: 1; fill: red\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  const std::string text = dump_of(d.at("r")->style);
  const std::string head = std::string("css-computed 4\nregistry ") + gtext_css_registry_pin_commit() + "\n";
  ASSERT_EQ(text.compare(0, head.size(), head), 0);
  EXPECT_EQ(GTEXT_CSS_COMPUTED_DUMP_VERSION, 4);
  std::vector<std::string> names;
  size_t pos = head.size();
  size_t lines = 0;
  while (pos < text.size()) {
    const size_t nl = text.find('\n', pos);
    ASSERT_NE(nl, std::string::npos) << "every line ends with a line feed";
    const std::string line = text.substr(pos, nl - pos);
    const size_t colon = line.find(": ");
    ASSERT_NE(colon, std::string::npos) << line;
    names.push_back(line.substr(0, colon));
    pos = nl + 1;
    lines++;
  }
  for (size_t i = 1; i < names.size(); i++) {
    EXPECT_LT(names[i - 1], names[i]);
  }
  EXPECT_EQ(names[0], "--a");
  EXPECT_EQ(names[1], "--b");
  EXPECT_NE(text.find("\nfill: rgb(255, 0, 0)\n"), std::string::npos);
  EXPECT_NE(text.find("\n--a: 2\n"), std::string::npos);
  size_t cursor = 0, props = 0;
  while (gtext_css_computed_next(d.at("r")->style, &cursor, nullptr, nullptr)) {
    props++;
  }
  EXPECT_EQ(lines, props + 2) << "one line for each property with a value, and the two custom properties";
}

TEST(CssStyleDump, TheHashIsTheSha256OfTheDump) {
  Doc d(svg("<rect id=\"r\" fill=\"red\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  const std::string text = dump_of(d.at("r")->style);
  unsigned char want[GSEC_SHA256_DIGEST_LEN], got[GTEXT_CSS_COMPUTED_HASH_LENGTH];
  ASSERT_EQ(gsec_sha256(text.data(), text.size(), want), GSEC_OK);
  ASSERT_EQ(gtext_css_computed_hash(d.at("r")->style, got), GTEXT_CSS_OK);
  EXPECT_EQ(hex(got, 32), hex(want, 32));
  EXPECT_EQ(gtext_css_computed_hash(d.at("r")->style, nullptr), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_computed_hash(nullptr, got), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_computed_dump(nullptr, nullptr), GTEXT_CSS_E_INVALID);
  GTEXT_Markup_Sink sink;
  memset(&sink, 0, sizeof sink);
  EXPECT_EQ(gtext_css_computed_dump(d.at("r")->style, &sink), GTEXT_CSS_E_INVALID) << "a sink with no write";
  sink.write = [](void *, const char *, size_t) -> GTEXT_Markup_Status { return GTEXT_MARKUP_E_OOM; };
  EXPECT_EQ(gtext_css_computed_dump(d.at("r")->style, &sink), GTEXT_CSS_E_WRITE);
}

TEST(CssStyleDump, AWhiteSpaceTokenWithALineBreakInACustomValueIsOneSpaceInTheDump) {
  /* found by the fuzzer: a custom property keeps the white space it was written with, and the dump is one line a property */
  Doc d(svg("<rect id=\"r\" style=\"--s: 'q' \n  b\n; fill: red\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  const std::string text = dump_of(d.at("r")->style);
  size_t cursor = 0, props = 0, lines = 0;
  while (gtext_css_computed_next(d.at("r")->style, &cursor, nullptr, nullptr)) {
    props++;
  }
  for (char c : text) {
    lines += c == '\n';
  }
  EXPECT_EQ(lines, props + 1 + 2) << "one line for each property and the custom one, and the two of the header";
  EXPECT_NE(text.find("--s: 'q'    b\n"), std::string::npos) << text.substr(0, 120);
}

TEST(CssBlockCustomNames, ANameWithAnyByteButNulIsAPropertyAndIsWrittenAsAnIdentifier) {
  /* found by the fuzzer: a name with a byte that no identifier has could not be written in a cssText and read back. It is a property all the same (both browsers keep it), and the cssText writes
     it escaped, which reads back as the same name */
  GTEXT_CSS_Declaration_Block * b = nullptr;
  ASSERT_EQ(gtext_css_block_new(R(), nullptr, &b), GTEXT_CSS_OK);
  struct Case {
    const char * name;
    bool ok;
  };
  for (const Case & c : {Case{"--a", true}, Case{"--a-b_c9", true}, Case{"--\xc3\xa9", true}, Case{"--a\\+b", true}, Case{"--a\\3 b", true}, Case{"--a\\41", true},
           Case{"--a+b", true}, Case{"--a b", true}, Case{"--a\\", true}, Case{"--a\\\n", true}, Case{"--a\x03", true}, Case{"--", false}}) {
    const size_t before = gtext_css_block_count(b);
    GTEXT_CSS_Property_Outcome outcome = GTEXT_CSS_PROP_RESULT_UNKNOWN;
    ASSERT_EQ(gtext_css_block_add_text(b, c.name, strlen(c.name), "1", 1, false, nullptr, &outcome, nullptr), GTEXT_CSS_OK) << c.name;
    EXPECT_EQ(gtext_css_block_count(b) - before, c.ok ? 1u : 0u) << c.name;
  }
  gtext_css_block_free(b);
}

TEST(CssStyleDump, ADumpHasNoLineBreakInsideAValue) {
  Doc d(svg("<rect id=\"r\" style=\"--a: 'x\\a y'; --b: a /* c\n d */ b; font-family: 'q\\a r'; content: 'z\\d w'\"/>"));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  const std::string text = dump_of(d.at("r")->style);
  size_t cursor = 0, props = 0;
  while (gtext_css_computed_next(d.at("r")->style, &cursor, nullptr, nullptr)) {
    props++;
  }
  size_t lines = 0;
  for (char c : text) {
    lines += c == '\n';
  }
  EXPECT_EQ(lines, props + 2 + 2) << text.substr(0, 200);
}

/* ---- the fixtures ------------------------------------------------------------------------------------------------------- */

/// The expected text of a fixture: for each element with an id, the hash of its full dump and the lines of the properties the fixture names.
std::string expected_of(Doc & d, const std::string & props_line) {
  std::vector<std::string> props;
  size_t i = 0;
  while (i < props_line.size()) {
    size_t j = props_line.find_first_of(" \n", i);
    if (j == std::string::npos) {
      j = props_line.size();
    }
    if (j > i) {
      props.push_back(props_line.substr(i, j - i));
    }
    i = j + 1;
  }
  std::string out;
  for (cmt::Inst * x : d.tree.order) {
    if (x->id.empty() && !x->clone) {
      continue;
    }
    out += "## " + x->path + "\n";
    unsigned char h[32];
    EXPECT_EQ(gtext_css_computed_hash(x->style, h), GTEXT_CSS_OK);
    out += "hash " + hex(h, 32) + "\n";
    const std::string text = dump_of(x->style);
    for (const std::string & p : props) {
      const std::string key = "\n" + p + ": ";
      const size_t at = text.find(key);
      if (at == std::string::npos) {
        out += p + ": <none>\n";
        continue;
      }
      const size_t end = text.find('\n', at + 1);
      out += text.substr(at + 1, end - at) ;
    }
  }
  return out;
}

class CssStyleFixtures : public testing::TestWithParam<const char *> {};

TEST_P(CssStyleFixtures, ComputeToTheirExpectedDumpsByteForByte) {
  const std::string name = GetParam();
  const std::string svg_path = find_file("data/css/svg/" + name + ".svg");
  ASSERT_NE(svg_path, "") << name;
  const std::string props_path = find_file("data/css/svg/" + name + ".props");
  ASSERT_NE(props_path, "");
  Doc d(slurp(svg_path));
  ASSERT_EQ(d.status, GTEXT_CSS_OK) << d.result.name << " " << (d.result.detail ? d.result.detail : "");
  const std::string got = expected_of(d, slurp(props_path));
  const std::string expected_path = svg_path.substr(0, svg_path.size() - 4) + ".expected";
  if (getenv("GHOTI_REGENERATE_GOLDEN")) {
    std::ofstream(expected_path, std::ios::binary) << got;
  }
  const std::string want = slurp(expected_path);
  ASSERT_NE(want, "") << expected_path << " is missing: GHOTI_REGENERATE_GOLDEN=1 writes it";
  EXPECT_EQ(got, want) << name;
}

INSTANTIATE_TEST_SUITE_P(Svg, CssStyleFixtures, testing::Values("presentation-attributes", "inheritance", "use", "custom-properties", "display-contents"));

TEST(CssStyleFixturesSpot, TheValuesThatTheStandardGivesForTheFixtures) {
  Doc d(slurp(find_file("data/css/svg/presentation-attributes.svg")));
  ASSERT_EQ(d.status, GTEXT_CSS_OK);
  EXPECT_EQ(d.value("plain", "stroke-width"), "2px");
  EXPECT_EQ(d.value("plain", "fill"), "rgb(255, 0, 0)");
  EXPECT_EQ(d.value("plain", "opacity"), "0.5");
  EXPECT_EQ(d.value("style-wins", "fill"), "rgb(0, 128, 0)");
  EXPECT_EQ(d.value("style-wins", "stroke-width"), "5px");
  EXPECT_EQ(d.value("important", "fill"), "rgb(0, 128, 0)");
  EXPECT_EQ(d.value("bad-attribute", "fill"), "rgb(0, 0, 0)");
  EXPECT_EQ(d.value("bad-inherits", "fill"), "rgb(255, 165, 0)") << "an invalid attribute is ignored: the parent's value stands (Chromium, Firefox)";
  EXPECT_EQ(d.value("explicit-inherit", "stroke"), "none");
  EXPECT_EQ(d.value("initial", "stroke-width"), "1px");
  EXPECT_EQ(d.value("text-units", "font-size"), "12px");
  Doc u(slurp(find_file("data/css/svg/use.svg")));
  ASSERT_EQ(u.status, GTEXT_CSS_OK);
  EXPECT_EQ(u.value("u1>shape>shape-own", "fill"), "rgb(255, 0, 0)") << "inherit from the group that is the clone's parent in the use";
  EXPECT_EQ(u.value("u2>shape>shape-rect", "stroke"), "rgb(0, 0, 255)");
  EXPECT_EQ(u.value("u3>shape-rect", "stroke-width"), "7px") << "the clone inherits from the use";
}

} // namespace
