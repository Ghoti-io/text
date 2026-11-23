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
 * The at-rule set (css_atrule_set.h): collection through conditions and layers, cascade order, and the finds.
 */

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/text/css.h>

#include "css_cascade_test_support.h"
#include "css_test_support.h"

using cas::R;

namespace {

struct Conds {
  GTEXT_CSS_Conditions * c = nullptr;
  explicit Conds(double width = 1280) {
    GTEXT_CSS_Media_Environment env = gtext_css_media_environment_default(nullptr);
    env.viewport.width = width;
    GTEXT_CSS_Conditions_Options o = gtext_css_conditions_options_default();
    o.media = &env;
    EXPECT_EQ(gtext_css_conditions_new(R(), &o, &c), GTEXT_CSS_OK);
  }
  Conds(const Conds &) = delete;
  Conds & operator=(const Conds &) = delete;
  ~Conds() {
    gtext_css_conditions_free(c);
  }
};

struct Sheets {
  std::vector<css_test::Parsed *> trees;
  GTEXT_CSS_Atrule_Set * set = nullptr;
  GTEXT_CSS_Status add_status = GTEXT_CSS_OK;
  Sheets(std::initializer_list<const char *> css, const GTEXT_CSS_Conditions * conds) {
    GTEXT_CSS_Atrule_Set_Options o = gtext_css_atrule_set_options_default();
    o.conditions = conds;
    EXPECT_EQ(gtext_css_atrule_set_new(R(), &o, &set), GTEXT_CSS_OK);
    for (const char * c : css) {
      auto * p = new css_test::Parsed();
      css_test::parse_into(*p, gtext_css_parse_stylesheet, c);
      trees.push_back(p);
      const GTEXT_CSS_Status st = gtext_css_atrule_set_add_tree(set, p->tree);
      if (st != GTEXT_CSS_OK) {
        add_status = st;
      }
    }
    if (add_status == GTEXT_CSS_OK) {
      EXPECT_EQ(gtext_css_atrule_set_freeze(set), GTEXT_CSS_OK);
    }
  }
  Sheets(const Sheets &) = delete;
  Sheets & operator=(const Sheets &) = delete;
  ~Sheets() {
    gtext_css_atrule_set_free(set);
    for (auto * p : trees) {
      delete p;
    }
  }
};

std::string S(const GTEXT_CSS_String & s) {
  return s.data ? std::string(s.data, s.length) : std::string();
}

}  // namespace

TEST(CssAtruleSet, KeyframesLastInHighestLayerWins) {
  Conds cd;
  Sheets s({"@layer a, b; @layer b { @keyframes k { from { color: red } } } @layer a { @keyframes k { from { color: blue } } } @keyframes k { from { color: green } }"}, cd.c);
  const GTEXT_CSS_Keyframes * k = gtext_css_atrule_set_keyframes(s.set, "k", 1);
  ASSERT_NE(k, nullptr);
  ASSERT_EQ(k->frame_count, 1u);
  EXPECT_EQ(S(k->frames[0].properties[0].text), "green");  // unlayered beats every layer
  EXPECT_EQ(gtext_css_atrule_set_keyframes(s.set, "other", 5), nullptr);
}

TEST(CssAtruleSet, LayerOrderBeatsDocumentOrder) {
  Conds cd;
  Sheets s({"@layer a, b; @layer b { @keyframes k { from { color: red } } } @layer a { @keyframes k { from { color: blue } } }"}, cd.c);
  const GTEXT_CSS_Keyframes * k = gtext_css_atrule_set_keyframes(s.set, "k", 1);
  ASSERT_NE(k, nullptr);
  EXPECT_EQ(S(k->frames[0].properties[0].text), "red");  // b is declared after a, so it is the higher layer though it appears first
}

TEST(CssAtruleSet, ConditionsGateRules) {
  Conds narrow(400);
  Sheets s({"@media (min-width: 800px) { @keyframes k { from { color: red } } } @media (max-width: 800px) { @keyframes j { from { color: blue } } }"}, narrow.c);
  EXPECT_EQ(gtext_css_atrule_set_keyframes(s.set, "k", 1), nullptr);
  EXPECT_NE(gtext_css_atrule_set_keyframes(s.set, "j", 1), nullptr);
}

TEST(CssAtruleSet, FalseGroupDeclaresNoLayer) {
  Conds narrow(400);
  Sheets s({"@media (min-width: 800px) { @layer z { } } @layer a { @keyframes k { from { color: red } } }"}, narrow.c);
  EXPECT_EQ(gtext_css_layer_find(gtext_css_atrule_set_layers(s.set), GTEXT_CSS_ORIGIN_AUTHOR, GTEXT_CSS_LAYER_NONE, "z", 1), GTEXT_CSS_LAYER_NONE);
  EXPECT_NE(gtext_css_layer_find(gtext_css_atrule_set_layers(s.set), GTEXT_CSS_ORIGIN_AUTHOR, GTEXT_CSS_LAYER_NONE, "a", 1), GTEXT_CSS_LAYER_NONE);
}

TEST(CssAtruleSet, NoConditionsIsUnsupportedNeverAGuess) {
  Sheets s({"@media screen { @keyframes k { from { color: red } } }"}, nullptr);
  EXPECT_EQ(s.add_status, GTEXT_CSS_E_UNSUPPORTED);
  // a group with nothing the set collects is no problem
  Sheets t({"@media screen { a { color: red } }"}, nullptr);
  EXPECT_EQ(t.add_status, GTEXT_CSS_OK);
}

TEST(CssAtruleSet, FontFacesInCascadeOrder) {
  Conds cd;
  Sheets s({"@font-face { font-family: A; src: local(x); font-weight: 400 }", "@font-face { font-family: a; src: local(y); font-weight: 700 } @font-face { font-family: B; src: local(z) } "
            "@font-face { font-family: A }"}, cd.c);
  char key[16];
  const size_t kn = gtext_css_atrule_set_family_key("A", 1, key, sizeof key);
  const GTEXT_CSS_Font_Face * faces[4];
  ASSERT_EQ(gtext_css_atrule_set_font_faces(s.set, key, kn, faces, 4), 2u);  // the face without src is not defined
  EXPECT_EQ(faces[0]->weight_min, 400);
  EXPECT_EQ(faces[1]->weight_min, 700);
  EXPECT_EQ(gtext_css_atrule_set_font_faces(s.set, "nope", 4, faces, 4), 0u);
}

TEST(CssAtruleSet, FeatureValuesMerge) {
  Conds cd;
  Sheets s({"@font-feature-values A { @styleset { nice: 1; keep: 5 } }", "@font-feature-values A, B { @styleset { nice: 2 } @swash { s: 3 } }"}, cd.c);
  const GTEXT_CSS_Feature_Values * v = gtext_css_atrule_set_feature_values(s.set, "a", 1);
  ASSERT_NE(v, nullptr);
  ASSERT_EQ(v->value_count[GTEXT_CSS_FEATURE_STYLESET], 2u);
  // sorted by name: keep, nice (the later nice replaced the earlier)
  EXPECT_EQ(S(v->values[GTEXT_CSS_FEATURE_STYLESET][0].name), "keep");
  EXPECT_EQ(v->values[GTEXT_CSS_FEATURE_STYLESET][1].values[0], 2u);
  EXPECT_EQ(v->value_count[GTEXT_CSS_FEATURE_SWASH], 1u);
  const GTEXT_CSS_Feature_Values * b = gtext_css_atrule_set_feature_values(s.set, "b", 1);
  ASSERT_NE(b, nullptr);
  EXPECT_EQ(b->value_count[GTEXT_CSS_FEATURE_STYLESET], 1u);
}

TEST(CssAtruleSet, PaletteAndProfile) {
  Conds cd;
  Sheets s({"@font-palette-values --p { font-family: A; base-palette: 1 } @font-palette-values --p { font-family: A; base-palette: 2 } @color-profile --c { src: url(a.icc) }"}, cd.c);
  const GTEXT_CSS_Palette_Values * p = gtext_css_atrule_set_palette_values(s.set, "--p", 3, "a", 1);
  ASSERT_NE(p, nullptr);
  EXPECT_EQ(p->base_index, 2u);
  EXPECT_EQ(gtext_css_atrule_set_palette_values(s.set, "--p", 3, "b", 1), nullptr);
  EXPECT_NE(gtext_css_atrule_set_color_profile(s.set, "--c", 3), nullptr);
}

TEST(CssAtruleSet, CounterStyleChains) {
  Conds cd;
  Sheets s({"@counter-style a { system: extends b; suffix: \"1\" } @counter-style b { system: extends c } @counter-style c { system: alphabetic; symbols: x y } "
            "@counter-style p { system: extends q } @counter-style q { system: extends p } @counter-style r { system: extends p } "
            "@counter-style f1 { system: cyclic; symbols: a; fallback: f2 } @counter-style f2 { system: cyclic; symbols: a; fallback: f1 } "
            "@counter-style u { system: extends nowhere }"}, cd.c);
  const GTEXT_CSS_Counter_Style * a = gtext_css_atrule_set_counter_style(s.set, "a", 1);
  ASSERT_NE(a, nullptr);
  EXPECT_EQ(a->resolved_system, GTEXT_CSS_COUNTER_ALPHABETIC);
  ASSERT_NE(a->base, nullptr);
  EXPECT_EQ(S(a->base->name), "c");
  EXPECT_FALSE(a->extends_cycle);
  const GTEXT_CSS_Counter_Style * p = gtext_css_atrule_set_counter_style(s.set, "p", 1);
  EXPECT_TRUE(p->extends_cycle);
  EXPECT_EQ(p->resolved_system, GTEXT_CSS_COUNTER_NUMERIC);
  const GTEXT_CSS_Counter_Style * r = gtext_css_atrule_set_counter_style(s.set, "r", 1);
  EXPECT_FALSE(r->extends_cycle);  // it extends a style in a cycle, which extends decimal
  EXPECT_EQ(r->resolved_system, GTEXT_CSS_COUNTER_NUMERIC);
  const GTEXT_CSS_Counter_Style * f1 = gtext_css_atrule_set_counter_style(s.set, "f1", 2);
  EXPECT_TRUE(f1->fallback_cycle);
  EXPECT_EQ(f1->fallback_style, nullptr);
  const GTEXT_CSS_Counter_Style * u = gtext_css_atrule_set_counter_style(s.set, "u", 1);
  EXPECT_EQ(u->resolved_system, GTEXT_CSS_COUNTER_NUMERIC);
  EXPECT_EQ(u->base, nullptr);
}

TEST(CssAtruleSet, ViewTransitionAndPositionTry) {
  Conds cd;
  Sheets s({"@view-transition { navigation: auto } @view-transition { navigation: none } @position-try --a { top: 0 } @position-try --a { top: 1px }"}, cd.c);
  const GTEXT_CSS_Atrule * vt = gtext_css_atrule_set_view_transition(s.set);
  ASSERT_NE(vt, nullptr);
  GTEXT_CSS_Atrule_Descriptor d;
  ASSERT_TRUE(gtext_css_atrule_descriptor_find(vt, "navigation", 10, &d));
  EXPECT_EQ(S(d.text), "none");
  const GTEXT_CSS_Atrule * t = gtext_css_atrule_set_position_try(s.set, "--a", 3);
  ASSERT_NE(t, nullptr);
  ASSERT_TRUE(gtext_css_atrule_descriptor_find(t, "top", 3, &d));
  EXPECT_EQ(S(d.text), "1px");
}

TEST(CssAtruleSet, PageCollectSpecificityOrder) {
  Conds cd;
  Sheets s({"@page { margin: 1px } @page :first { margin: 2px } @page :left { margin: 3px } @page named:first { margin: 4px } @page :first { margin: 5px }"}, cd.c);
  GTEXT_CSS_Page_Context pc;
  pc.name.data = "named";
  pc.name.length = 5;
  pc.first = true;
  pc.blank = false;
  pc.side = GTEXT_CSS_PAGE_SIDE_RIGHT;
  GTEXT_CSS_Page_Match m[8];
  const size_t n = gtext_css_atrule_set_page_collect(s.set, &pc, m, 8);
  ASSERT_EQ(n, 4u);  // not :left
  GTEXT_CSS_Atrule_Descriptor d;
  std::vector<std::string> margins;
  for (size_t i = 0; i < n; i++) {
    ASSERT_TRUE(gtext_css_atrule_descriptor_find(m[i].rule, "margin", 6, &d));
    margins.push_back(S(d.text));
  }
  // least specific first: (0,0,0) 1px, (0,1,0) 2px then 5px by order, (1,1,0) 4px last
  EXPECT_EQ((std::vector<std::string>{"1px", "2px", "5px", "4px"}), margins);
  pc.name.data = nullptr;
  pc.name.length = 0;
  pc.first = false;
  pc.side = GTEXT_CSS_PAGE_SIDE_LEFT;
  EXPECT_EQ(gtext_css_atrule_set_page_collect(s.set, &pc, m, 8), 2u);
}

TEST(CssAtruleSet, EntriesAndLimits) {
  Conds cd;
  Sheets s({"@keyframes a { from { color: red } } @layer l { @keyframes b { from { color: red } } }"}, cd.c);
  ASSERT_EQ(gtext_css_atrule_set_count(s.set), 2u);
  GTEXT_CSS_Atrule_Entry e0, e1;
  ASSERT_TRUE(gtext_css_atrule_set_entry(s.set, 0, &e0));
  ASSERT_TRUE(gtext_css_atrule_set_entry(s.set, 1, &e1));
  EXPECT_LT(e0.layer_rank, e1.layer_rank);  // the layered rule first, the unlayered last
  EXPECT_FALSE(gtext_css_atrule_set_entry(s.set, 2, &e0));
  // adds after freeze are refused
  css_test::Parsed p;
  css_test::parse_into(p, gtext_css_parse_stylesheet, "@keyframes z { from { color: red } }");
  EXPECT_EQ(gtext_css_atrule_set_add_tree(s.set, p.tree), GTEXT_CSS_E_INVALID);
  // the rule limit
  GTEXT_CSS_Atrule_Set_Options o = gtext_css_atrule_set_options_default();
  o.conditions = cd.c;
  o.max_rules = 1;
  GTEXT_CSS_Atrule_Set * set = nullptr;
  ASSERT_EQ(gtext_css_atrule_set_new(R(), &o, &set), GTEXT_CSS_OK);
  css_test::Parsed q;
  css_test::parse_into(q, gtext_css_parse_stylesheet, "@keyframes a { from { color: red } } @keyframes b { from { color: red } }");
  EXPECT_EQ(gtext_css_atrule_set_add_tree(set, q.tree), GTEXT_CSS_E_LIMIT_DESCRIPTORS);
  gtext_css_atrule_set_free(set);
}

// Deep nesting does not recurse: the depth limit is a status, and a deep legal nest works.
TEST(CssAtruleSet, DeepNesting) {
  Conds cd;
  std::string css;
  const int depth = 200;
  for (int i = 0; i < depth; i++) {
    css += "@media all { ";
  }
  css += "@keyframes k { from { color: red } }";
  for (int i = 0; i < depth; i++) {
    css += " }";
  }
  Sheets s({css.c_str()}, cd.c);
  ASSERT_EQ(s.add_status, GTEXT_CSS_OK);
  EXPECT_NE(gtext_css_atrule_set_keyframes(s.set, "k", 1), nullptr);
}

// A layer name may hold an escaped dot, and a CSS-wide keyword is no layer: neither is an error of the set.
TEST(CssAtruleSet, LayerNamesWithEscapesAndKeywords) {
  Conds cd;
  Sheets s({"@layer \\.b { @layer a.b { @keyframes k { from { color: red } } } } @layer initial { @keyframes j { from { color: red } } } @layer a, revert;"}, cd.c);
  EXPECT_EQ(s.add_status, GTEXT_CSS_OK);
  EXPECT_NE(gtext_css_atrule_set_keyframes(s.set, "k", 1), nullptr);
}

namespace {

/// An allocator that overwrites a block with 0xA5 as it frees it, so a read of freed memory reads garbage in an ordinary build rather than whatever happened to be left
/// there. Each block carries its size in a 16-byte header.
struct PoisoningAllocator {
  GTEXT_Allocator allocator{};
  static constexpr size_t kHeader = 16;
  static void * grab(size_t size) {
    unsigned char * p = static_cast<unsigned char *>(std::malloc(kHeader + size));
    if (!p) {
      return nullptr;
    }
    std::memcpy(p, &size, sizeof size);
    return p + kHeader;
  }
  static void poison_and_free(void * memory) {
    if (!memory) {
      return;
    }
    unsigned char * p = static_cast<unsigned char *>(memory) - kHeader;
    size_t size;
    std::memcpy(&size, p, sizeof size);
    std::memset(p, 0xA5, kHeader + size);
    std::free(p);
  }
  PoisoningAllocator() {
    allocator.ctx = this;
    allocator.malloc_fn = [](void *, size_t size) -> void * { return grab(size ? size : 1); };
    allocator.calloc_fn = [](void *, size_t count, size_t size) -> void * {
      if (size && count > (SIZE_MAX - kHeader) / size) {
        return nullptr;
      }
      const size_t n = count && size ? count * size : 1;
      void * p = grab(n);
      if (p) {
        std::memset(p, 0, n);
      }
      return p;
    };
    allocator.realloc_fn = [](void *, void * old, size_t size) -> void * {
      void * p = grab(size ? size : 1);
      if (p && old) {
        size_t was;
        std::memcpy(&was, static_cast<unsigned char *>(old) - kHeader, sizeof was);
        std::memcpy(p, old, was < size ? was : size);
        poison_and_free(old);
      }
      return p;
    };
    allocator.free_fn = [](void *, void * memory) { poison_and_free(memory); };
  }
};

}  // namespace

// The set only reads the trees it is given: what it collects is its own, so a tree may be freed as soon as it is added. A test harness kept its tree for the life of the
// process on the opposite belief. Asked with an allocator that poisons what it frees, so that a set still pointing into the tree reads 0xA5 rather than the old bytes.
TEST(CssAtruleSet, ASetDoesNotBorrowFromItsTrees) {
  PoisoningAllocator poison;
  GTEXT_CSS_Parse_Options po = gtext_css_parse_options_default();
  po.allocator = &poison.allocator;
  const char css[] = "@keyframes spin { from { color: red; width: 0 } to { color: blue; width: 100px } } @layer a { @keyframes \"quoted\" { 50% { opacity: .5 } } }";
  GTEXT_CSS_Tree * tree = nullptr;
  ASSERT_EQ(gtext_css_parse_stylesheet(css, sizeof css - 1, &po, &tree, nullptr), GTEXT_CSS_OK);
  GTEXT_CSS_Atrule_Set_Options o = gtext_css_atrule_set_options_default();
  GTEXT_CSS_Atrule_Set * set = nullptr;
  ASSERT_EQ(gtext_css_atrule_set_new(R(), &o, &set), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_css_atrule_set_add_tree(set, tree), GTEXT_CSS_OK);
  gtext_css_tree_free(tree);
  ASSERT_EQ(gtext_css_atrule_set_freeze(set), GTEXT_CSS_OK);

  const GTEXT_CSS_Keyframes * k = gtext_css_atrule_set_keyframes(set, "spin", 4);
  ASSERT_NE(k, nullptr);
  EXPECT_EQ(S(k->name), "spin");
  ASSERT_EQ(k->frame_count, 2u);
  ASSERT_EQ(k->frames[0].property_count, 2u);
  EXPECT_EQ(S(k->frames[0].properties[0].name), "color");
  EXPECT_EQ(S(k->frames[0].properties[0].text), "red");
  EXPECT_EQ(S(k->frames[1].properties[1].name), "width");
  EXPECT_EQ(S(k->frames[1].properties[1].text), "100px");
  size_t length = 0;
  const char * at = gtext_css_atrule_name(k->rule, &length);
  EXPECT_EQ(std::string(at, length), "keyframes");

  const GTEXT_CSS_Keyframes * q = gtext_css_atrule_set_keyframes(set, "quoted", 6);
  ASSERT_NE(q, nullptr);
  EXPECT_TRUE(q->name_is_string);
  ASSERT_EQ(q->frame_count, 1u);
  EXPECT_EQ(q->frames[0].offset, 0.5);
  EXPECT_EQ(S(q->frames[0].properties[0].text), "0.5");
  gtext_css_atrule_set_free(set);
}

/* ---- tree scopes ---------------------------------------------------------------------------------------------------------------------------------------- */

// CSS Shadow Module 1, "Tree-Scoped Names and References": for a global name, "first search only the tree-scoped names associated with the same root as the tree-scoped reference. If no relevant
// tree-scoped name is found, and the root is a shadow root, then repeat this search in the root's host's node tree (recursively)". A set for each tree scope, linked to the one above it.
TEST(CssAtruleSetScoped, AnAnimationNameIsLookedUpInTheSetOfItsTreeAndThenThoseAbove) {
  Conds cd;
  const char * doc_css = "@keyframes k { from { color: red } } @keyframes only-doc { from { color: red } }";
  const char * mid_css = "@keyframes k { from { color: blue } } @keyframes only-mid { from { color: blue } }";
  const char * low_css = "@keyframes only-low { from { color: green } }";
  auto make = [&](const char * css, uint32_t context, std::vector<css_test::Parsed *> & keep) {
    GTEXT_CSS_Atrule_Set_Options o = gtext_css_atrule_set_options_default();
    o.conditions = cd.c;
    o.context = context;
    GTEXT_CSS_Atrule_Set * set = nullptr;
    EXPECT_EQ(gtext_css_atrule_set_new(R(), &o, &set), GTEXT_CSS_OK);
    auto * p = new css_test::Parsed();
    css_test::parse_into(*p, gtext_css_parse_stylesheet, css);
    keep.push_back(p);
    EXPECT_EQ(gtext_css_atrule_set_add_tree(set, p->tree), GTEXT_CSS_OK);
    EXPECT_EQ(gtext_css_atrule_set_freeze(set), GTEXT_CSS_OK);
    return set;
  };
  std::vector<css_test::Parsed *> keep;
  GTEXT_CSS_Atrule_Set * doc = make(doc_css, 0, keep);
  GTEXT_CSS_Atrule_Set * mid = make(mid_css, 3, keep);
  GTEXT_CSS_Atrule_Set * low = make(low_css, 7, keep);
  EXPECT_EQ(gtext_css_atrule_set_context(low), 7u);
  EXPECT_EQ(gtext_css_atrule_set_context(nullptr), 0u);
  ASSERT_EQ(gtext_css_atrule_set_set_parent(mid, doc), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_css_atrule_set_set_parent(low, mid), GTEXT_CSS_OK);
  uint32_t context = 99;
  EXPECT_NE(gtext_css_atrule_set_keyframes_in(low, "only-low", 8, &context), nullptr);
  EXPECT_EQ(context, 7u) << "its own";
  EXPECT_NE(gtext_css_atrule_set_keyframes_in(low, "only-mid", 8, &context), nullptr);
  EXPECT_EQ(context, 3u) << "the tree above";
  EXPECT_NE(gtext_css_atrule_set_keyframes_in(low, "only-doc", 8, &context), nullptr);
  EXPECT_EQ(context, 0u) << "and the one above that";
  const GTEXT_CSS_Keyframes * k = gtext_css_atrule_set_keyframes_in(low, "k", 1, &context);
  ASSERT_NE(k, nullptr);
  EXPECT_EQ(context, 3u) << "the nearest tree that has the name";
  EXPECT_EQ(k, gtext_css_atrule_set_keyframes(mid, "k", 1));
  EXPECT_EQ(gtext_css_atrule_set_keyframes(doc, "only-low", 8), nullptr) << "not downwards";
  EXPECT_EQ(gtext_css_atrule_set_keyframes(mid, "only-low", 8), nullptr);
  EXPECT_EQ(gtext_css_atrule_set_keyframes(low, "nothing", 7), nullptr);
  EXPECT_NE(gtext_css_atrule_set_keyframes(low, "k", 1), nullptr);
  EXPECT_NE(gtext_css_atrule_set_keyframes(low, "k", 1), gtext_css_atrule_set_keyframes(doc, "k", 1));
  /* a tree is not nested in itself or in what is nested in it */
  EXPECT_EQ(gtext_css_atrule_set_set_parent(doc, doc), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_atrule_set_set_parent(doc, low), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_atrule_set_set_parent(nullptr, doc), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_css_atrule_set_set_parent(low, nullptr), GTEXT_CSS_OK) << "no parent ends the search";
  EXPECT_EQ(gtext_css_atrule_set_keyframes(low, "only-mid", 8), nullptr);
  gtext_css_atrule_set_free(low);
  gtext_css_atrule_set_free(mid);
  gtext_css_atrule_set_free(doc);
  for (auto * p : keep) {
    delete p;
  }
}

// The other global names of CSS Shadow Module 1's list ("@font-face, @font-feature-values, @counter-style, @color-profile, @font-palette-values") are looked up the same way as `@keyframes`:
// the tree scope's own names first, then those of the scopes above it; a name the nearer tree has hides the one above whatever it holds.
namespace {

struct Scopes {
  Conds cd;
  std::vector<css_test::Parsed *> keep;
  std::vector<GTEXT_CSS_Atrule_Set *> sets;
  GTEXT_CSS_Atrule_Set * make(const char * css, uint32_t context, bool freeze = true) {
    GTEXT_CSS_Atrule_Set_Options o = gtext_css_atrule_set_options_default();
    o.conditions = cd.c;
    o.context = context;
    GTEXT_CSS_Atrule_Set * set = nullptr;
    EXPECT_EQ(gtext_css_atrule_set_new(R(), &o, &set), GTEXT_CSS_OK);
    auto * p = new css_test::Parsed();
    css_test::parse_into(*p, gtext_css_parse_stylesheet, css);
    keep.push_back(p);
    EXPECT_EQ(gtext_css_atrule_set_add_tree(set, p->tree), GTEXT_CSS_OK);
    if (freeze) {
      EXPECT_EQ(gtext_css_atrule_set_freeze(set), GTEXT_CSS_OK);
    }
    sets.push_back(set);
    return set;
  }
  ~Scopes() {
    for (auto * s : sets) {
      gtext_css_atrule_set_free(s);
    }
    for (auto * p : keep) {
      delete p;
    }
  }
};

}  // namespace

TEST(CssAtruleSetScoped, AFontFamilyIsLookedUpInTheNearestTreeThatDefinesItAndTheFacesAreNotMerged) {
  Scopes sc;
  GTEXT_CSS_Atrule_Set * doc = sc.make("@font-face { font-family: foo; src: local(doc); font-weight: 400 } @font-face { font-family: only-doc; src: local(d) }", 0);
  GTEXT_CSS_Atrule_Set * mid = sc.make("@font-face { font-family: foo; src: local(mid); font-weight: 700 } @font-face { font-family: only-mid; src: local(m) }", 3);
  GTEXT_CSS_Atrule_Set * low = sc.make("@font-face { font-family: only-low; src: local(l) }", 7);
  ASSERT_EQ(gtext_css_atrule_set_set_parent(mid, doc), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_css_atrule_set_set_parent(low, mid), GTEXT_CSS_OK);
  char key[32];
  const GTEXT_CSS_Font_Face * faces[4];
  uint32_t context = 99;
  size_t kn = gtext_css_atrule_set_family_key("foo", 3, key, sizeof key);
  ASSERT_EQ(gtext_css_atrule_set_font_faces_in(low, key, kn, faces, 4, &context), 1u);
  EXPECT_EQ(faces[0]->weight_min, 700) << "the nearest tree that has the family: the middle one's face, not the document's";
  EXPECT_EQ(context, 3u);
  ASSERT_EQ(gtext_css_atrule_set_font_faces_in(doc, key, kn, faces, 4, &context), 1u);
  EXPECT_EQ(faces[0]->weight_min, 400);
  EXPECT_EQ(context, 0u);
  kn = gtext_css_atrule_set_family_key("only-doc", 8, key, sizeof key);
  ASSERT_EQ(gtext_css_atrule_set_font_faces_in(low, key, kn, faces, 4, &context), 1u);
  EXPECT_EQ(context, 0u) << "two trees up";
  EXPECT_EQ(gtext_css_atrule_set_font_faces(low, key, kn, nullptr, 0), 1u) << "the plain find searches the same way, and a NULL buffer only counts";
  kn = gtext_css_atrule_set_family_key("only-low", 8, key, sizeof key);
  EXPECT_EQ(gtext_css_atrule_set_font_faces(doc, key, kn, faces, 4), 0u) << "not downwards";
  context = 99;
  EXPECT_EQ(gtext_css_atrule_set_font_faces_in(low, "nope", 4, faces, 4, &context), 0u);
  EXPECT_EQ(context, 99u) << "the context is written when something is found";
}

TEST(CssAtruleSetScoped, FeatureValuesPalettesAndProfilesAreLookedUpInTheNearestTree) {
  Scopes sc;
  GTEXT_CSS_Atrule_Set * doc = sc.make("@font-feature-values A { @styleset { nice: 1; doc: 9 } } @font-palette-values --p { font-family: A; base-palette: 1 } "
                                       "@color-profile --c { src: url(a.icc) } @color-profile --d { src: url(d.icc) } @font-feature-values Z { @swash { z: 1 } }", 0);
  GTEXT_CSS_Atrule_Set * mid = sc.make("@font-feature-values A { @styleset { nice: 2 } } @font-palette-values --p { font-family: A; base-palette: 2 } @color-profile --c { src: url(b.icc) }", 3);
  ASSERT_EQ(gtext_css_atrule_set_set_parent(mid, doc), GTEXT_CSS_OK);
  uint32_t context = 99;
  const GTEXT_CSS_Feature_Values * v = gtext_css_atrule_set_feature_values_in(mid, "a", 1, &context);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(context, 3u);
  ASSERT_EQ(v->value_count[GTEXT_CSS_FEATURE_STYLESET], 1u) << "the document's `doc` is not merged into the nearer tree's values";
  EXPECT_EQ(v->values[GTEXT_CSS_FEATURE_STYLESET][0].values[0], 2u);
  v = gtext_css_atrule_set_feature_values_in(mid, "z", 1, &context);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(context, 0u);
  const GTEXT_CSS_Palette_Values * p = gtext_css_atrule_set_palette_values_in(mid, "--p", 3, "a", 1, &context);
  ASSERT_NE(p, nullptr);
  EXPECT_EQ(p->base_index, 2u);
  EXPECT_EQ(context, 3u);
  EXPECT_EQ(gtext_css_atrule_set_palette_values(doc, "--p", 3, "a", 1)->base_index, 1u);
  EXPECT_EQ(gtext_css_atrule_set_palette_values_in(mid, "--p", 3, "b", 1, &context), nullptr) << "the family is part of the key";
  const GTEXT_CSS_Color_Profile * c = gtext_css_atrule_set_color_profile_in(mid, "--c", 3, &context);
  ASSERT_NE(c, nullptr);
  EXPECT_EQ(context, 3u);
  EXPECT_NE(c, gtext_css_atrule_set_color_profile(doc, "--c", 3));
  ASSERT_NE(gtext_css_atrule_set_color_profile_in(mid, "--d", 3, &context), nullptr);
  EXPECT_EQ(context, 0u);
  EXPECT_EQ(gtext_css_atrule_set_color_profile(doc, "--nope", 6), nullptr);
}

TEST(CssAtruleSetScoped, ACounterStyleAndTheNamesItExtendsAreLookedUpInTheTreeAndThoseAbove) {
  Scopes sc;
  GTEXT_CSS_Atrule_Set * doc = sc.make("@counter-style base { system: alphabetic; symbols: x y } @counter-style hop { system: extends base } @counter-style loop-a { system: extends loop-b } "
                                       "@counter-style loop-b { system: extends loop-a } @counter-style plain { system: cyclic; symbols: o; fallback: base }", 0);
  /* a shadow tree's `extends` and `fallback` name styles it does not define: those of the document, as a reference is searched up the trees */
  GTEXT_CSS_Atrule_Set * mid = sc.make("@counter-style up { system: extends hop; suffix: \"!\" } @counter-style fb { system: cyclic; symbols: a; fallback: plain } "
                                       "@counter-style local { system: extends mine } @counter-style mine { system: numeric; symbols: 0 1 } @counter-style base { system: fixed; symbols: q }"
                                       " @counter-style shadows { system: extends base } @counter-style nowhere { system: extends not-defined-anywhere }", 3);
  ASSERT_EQ(gtext_css_atrule_set_set_parent(mid, doc), GTEXT_CSS_OK);
  uint32_t context = 99;
  const GTEXT_CSS_Counter_Style * up = gtext_css_atrule_set_counter_style_in(mid, "up", 2, &context);
  ASSERT_NE(up, nullptr);
  EXPECT_EQ(context, 3u);
  EXPECT_EQ(up->resolved_system, GTEXT_CSS_COUNTER_ALPHABETIC) << "extends hop, a style of the document, which extends the document's base";
  ASSERT_NE(up->base, nullptr);
  EXPECT_EQ(S(up->base->name), "base");
  EXPECT_EQ(up->base, gtext_css_atrule_set_counter_style(doc, "base", 4)) << "the document's base: `hop` was resolved in the document's tree";
  const GTEXT_CSS_Counter_Style * fb = gtext_css_atrule_set_counter_style(mid, "fb", 2);
  ASSERT_NE(fb, nullptr);
  EXPECT_EQ(fb->fallback_style, gtext_css_atrule_set_counter_style(doc, "plain", 5));
  const GTEXT_CSS_Counter_Style * local = gtext_css_atrule_set_counter_style(mid, "local", 5);
  ASSERT_NE(local, nullptr);
  EXPECT_EQ(local->resolved_system, GTEXT_CSS_COUNTER_NUMERIC);
  EXPECT_EQ(local->base, gtext_css_atrule_set_counter_style(mid, "mine", 4));
  const GTEXT_CSS_Counter_Style * shadows = gtext_css_atrule_set_counter_style(mid, "shadows", 7);
  ASSERT_NE(shadows, nullptr);
  EXPECT_EQ(shadows->resolved_system, GTEXT_CSS_COUNTER_FIXED) << "a name the nearer tree defines hides the document's";
  EXPECT_EQ(shadows->base, gtext_css_atrule_set_counter_style(mid, "base", 4));
  const GTEXT_CSS_Counter_Style * nowhere = gtext_css_atrule_set_counter_style(mid, "nowhere", 7);
  ASSERT_NE(nowhere, nullptr);
  EXPECT_EQ(nowhere->resolved_system, GTEXT_CSS_COUNTER_NUMERIC);
  EXPECT_EQ(nowhere->base, nullptr);
  EXPECT_EQ(gtext_css_atrule_set_counter_style_in(mid, "loop-a", 6, &context), gtext_css_atrule_set_counter_style(doc, "loop-a", 6));
  EXPECT_EQ(context, 0u);
  EXPECT_TRUE(gtext_css_atrule_set_counter_style(doc, "loop-a", 6)->extends_cycle);
  /* the parent given after the freeze resolves what the set names above it; giving none again takes it back */
  ASSERT_EQ(gtext_css_atrule_set_set_parent(mid, nullptr), GTEXT_CSS_OK);
  EXPECT_EQ(gtext_css_atrule_set_counter_style(mid, "up", 2)->resolved_system, GTEXT_CSS_COUNTER_NUMERIC) << "no parent: `hop` is not defined";
  EXPECT_EQ(gtext_css_atrule_set_counter_style(mid, "up", 2)->base, nullptr);
  EXPECT_EQ(gtext_css_atrule_set_counter_style(mid, "fb", 2)->fallback_style, nullptr);
  EXPECT_EQ(gtext_css_atrule_set_counter_style(mid, "shadows", 7)->resolved_system, GTEXT_CSS_COUNTER_FIXED);
  ASSERT_EQ(gtext_css_atrule_set_set_parent(mid, doc), GTEXT_CSS_OK);
  EXPECT_EQ(gtext_css_atrule_set_counter_style(mid, "up", 2)->resolved_system, GTEXT_CSS_COUNTER_ALPHABETIC);
  /* a set that is not frozen has no names and the search goes on to its parent */
  GTEXT_CSS_Atrule_Set * raw = sc.make("@counter-style hidden { system: cyclic; symbols: z }", 9, false);
  ASSERT_EQ(gtext_css_atrule_set_set_parent(raw, mid), GTEXT_CSS_OK);
  EXPECT_EQ(gtext_css_atrule_set_counter_style(raw, "hidden", 6), nullptr);
  EXPECT_EQ(gtext_css_atrule_set_counter_style(raw, "up", 2), gtext_css_atrule_set_counter_style(mid, "up", 2));
}
