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
 * @file css_atrule_set.h
 * @brief The at-rules of a document's style sheets, collected in cascade order and found by name: font faces, feature values, palettes, color profiles, counter styles, keyframes,
 *   view transitions, position-try rules and pages.
 *
 * Normative text: CSS Cascading 5 (6.4 "Cascade Layers": a later layer wins; of two rules in one layer the later wins; names are scoped to their context), CSS Fonts 4 (4.3: "the later
 * rule wins" for one family and descriptor set), CSS Animations 1 (3: "If multiple @keyframes rules are defined with the same name, the last one in the highest layer wins"), CSS Counter
 * Styles 3 (2: "if multiple @counter-style rules define the same name, the last one wins"), CSS View Transitions 2 (`@view-transition`: "the last"), CSS Anchor Positioning 1
 * (`@position-try`: "last wins") and CSS Paged Media 3 (4.4, the page cascade), as served 2026-10-29.
 *
 * Make a set with gtext_css_atrule_set_new(), give it each sheet's tree in the order of the document with gtext_css_atrule_set_add_tree() (a conditional group rule holds when the set's
 * conditions say so; `@layer` orders the rules), call gtext_css_atrule_set_freeze(), and ask. Everything the finds return belongs to the set.
 */

#ifndef GHOTI_IO_GTEXT_CSS_CSS_ATRULE_SET_H
#define GHOTI_IO_GTEXT_CSS_CSS_ATRULE_SET_H

#include <ghoti.io/text/css/css_atrule.h>
#include <ghoti.io/text/css/css_condition.h>
#include <ghoti.io/text/css/css_counter_style.h>
#include <ghoti.io/text/css/css_font_rules.h>
#include <ghoti.io/text/css/css_keyframes.h>
#include <ghoti.io/text/css/css_layer.h>
#include <ghoti.io/text/css/css_page.h>
#include <ghoti.io/text/macros.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A set of at-rules. */
typedef struct GTEXT_CSS_Atrule_Set GTEXT_CSS_Atrule_Set;

/** @brief Options. A zeroed struct is the default. */
typedef struct {
  const GTEXT_Allocator * allocator;     ///< NULL for the registry's.
  const GTEXT_CSS_Conditions * conditions; ///< NULL: a conditional group rule that holds an at-rule the set collects is GTEXT_CSS_E_UNSUPPORTED (never a guess).
  GTEXT_CSS_Origin origin;               ///< The origin of the sheets (author by default).
  uint32_t context;                      ///< The tree-scoped context (the document is 0; each shadow tree has its own): names are found within one context.
  size_t max_rules;                      ///< Most at-rules the set holds. Default 1,000,000. One more is GTEXT_CSS_E_LIMIT_DESCRIPTORS.
  size_t max_rule_depth;                 ///< Deepest nesting of rules read. Default 4,096. One more is GTEXT_CSS_E_LIMIT_DEPTH.
  GTEXT_CSS_Atrule_Options atrule;       ///< How each rule is read (zeroed: the defaults).
  bool keyframes_only;                   ///< Collect `@keyframes` rules only; the other at-rules are skipped without being read (a document that only samples animations does not read its `@font-face` rules).
} GTEXT_CSS_Atrule_Set_Options;

/** @brief The defaults. */
GTEXT_API GTEXT_CSS_Atrule_Set_Options gtext_css_atrule_set_options_default(void);

/** @brief Make a set. @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID; GTEXT_CSS_E_OOM. */
GTEXT_API GTEXT_CSS_Status gtext_css_atrule_set_new(const GTEXT_CSS_Registry * registry, const GTEXT_CSS_Atrule_Set_Options * options, GTEXT_CSS_Atrule_Set ** out);

/** @brief Release a set and everything it holds; NULL is ignored. */
GTEXT_API void gtext_css_atrule_set_free(GTEXT_CSS_Atrule_Set * set);

/**
 * @brief Collect the at-rules of a tree, in document order. Rules the pin recognizes but the set does not collect are ignored; an at-rule invalid by the registry is dropped.
 *   The tree is only read: what the set collects is its own, and the tree may be freed as soon as the call returns.
 *
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID (a frozen set); GTEXT_CSS_E_UNSUPPORTED (see `conditions`); GTEXT_CSS_E_LIMIT_DEPTH; GTEXT_CSS_E_LIMIT_DESCRIPTORS; GTEXT_CSS_E_LIMIT_LAYERS; GTEXT_CSS_E_OOM.
 */
GTEXT_API GTEXT_CSS_Status gtext_css_atrule_set_add_tree(GTEXT_CSS_Atrule_Set * set, const GTEXT_CSS_Tree * tree);

/**
 * @brief Collect the at-rules of top-level rules that need not belong to one tree (a live style sheet keeps each rule in the tree of its own parse), in order, as gtext_css_atrule_set_add_tree()
 *   collects those of a tree: one more "tree" of the set. The rules are only read, and need not outlive the call.
 *
 * @param rules The rules, nodes of syntax trees. NULL only with a count of 0.
 * @param count Their number.
 * @return As gtext_css_atrule_set_add_tree().
 */
GTEXT_API GTEXT_CSS_Status gtext_css_atrule_set_add_rules(GTEXT_CSS_Atrule_Set * set, const GTEXT_CSS_Rule * const * rules, size_t count);

/** @brief Fix the layer ranks and the order; adds are then refused and the finds work. Idempotent. */
GTEXT_API GTEXT_CSS_Status gtext_css_atrule_set_freeze(GTEXT_CSS_Atrule_Set * set);

/** @brief One collected at-rule. */
typedef struct {
  const GTEXT_CSS_Atrule * rule;  ///< Borrowed: it lives as long as the set.
  GTEXT_CSS_Layer_Id layer;       ///< The layer the rule is in (GTEXT_CSS_LAYER_NONE: unlayered).
  size_t layer_rank;              ///< Its rank (the unlayered rules are last). Valid after freeze.
  size_t order;                   ///< The place among the collected rules (document order, across trees).
  size_t tree;                    ///< Which tree: 0 for the first given.
} GTEXT_CSS_Atrule_Entry;

/** @brief How many rules the set holds (all kinds). */
GTEXT_API size_t gtext_css_atrule_set_count(const GTEXT_CSS_Atrule_Set * set);

/** @brief Entry `index` in cascade order (a later layer, then a later place, is later). False: out of range or not frozen. */
GTEXT_API bool gtext_css_atrule_set_entry(const GTEXT_CSS_Atrule_Set * set, size_t index, GTEXT_CSS_Atrule_Entry * out);

/** @brief The layer registry the set declared (frozen by gtext_css_atrule_set_freeze()). */
GTEXT_API const GTEXT_CSS_Layer_Registry * gtext_css_atrule_set_layers(const GTEXT_CSS_Atrule_Set * set);

/**
 * @brief The defined faces of a family, in cascade order (the last wins where descriptors coincide), as many as `capacity`; the return is the total. A family key is the folded name
 *   (GTEXT_CSS_Font_Face::family_key); gtext_css_atrule_set_family_key() makes one.
 */
GTEXT_API size_t gtext_css_atrule_set_font_faces(const GTEXT_CSS_Atrule_Set * set, const char * family_key, size_t key_length, const GTEXT_CSS_Font_Face ** out, size_t capacity);

/** @brief As gtext_css_atrule_set_font_faces(), for a reference of a nested tree scope (gtext_css_atrule_set_set_parent()): the faces of the nearest tree scope, this set's or one above it, that defines
 *   the family; `*context` (if not NULL) is that set's context. 0 is returned, and `*context` is not written, when none does. */
GTEXT_API size_t gtext_css_atrule_set_font_faces_in(const GTEXT_CSS_Atrule_Set * set, const char * family_key, size_t key_length, const GTEXT_CSS_Font_Face ** out, size_t capacity,
    uint32_t * context);

/** @brief The folded key of a family name for the finds (written into `buffer`; the return is the length, 0 on a failure). */
GTEXT_API size_t gtext_css_atrule_set_family_key(const char * family, size_t length, char * buffer, size_t capacity);

/**
 * @brief The `@font-feature-values` of a family merged in cascade order: for each feature type, a later name replaces an earlier one. The result belongs to the set. NULL: none.
 */
GTEXT_API const GTEXT_CSS_Feature_Values * gtext_css_atrule_set_feature_values(const GTEXT_CSS_Atrule_Set * set, const char * family_key, size_t key_length);

/** @brief As gtext_css_atrule_set_feature_values(), from the nearest tree scope that has the family (gtext_css_atrule_set_font_faces_in()); the values of two trees are not merged. */
GTEXT_API const GTEXT_CSS_Feature_Values * gtext_css_atrule_set_feature_values_in(const GTEXT_CSS_Atrule_Set * set, const char * family_key, size_t key_length, uint32_t * context);

/** @brief The `@font-palette-values` with this dashed name for this family (the last in the highest layer wins). NULL: none. */
GTEXT_API const GTEXT_CSS_Palette_Values * gtext_css_atrule_set_palette_values(const GTEXT_CSS_Atrule_Set * set, const char * name, size_t name_length, const char * family_key,
    size_t key_length);

/** @brief As gtext_css_atrule_set_palette_values(), from the nearest tree scope that has the name for the family (gtext_css_atrule_set_font_faces_in()). */
GTEXT_API const GTEXT_CSS_Palette_Values * gtext_css_atrule_set_palette_values_in(const GTEXT_CSS_Atrule_Set * set, const char * name, size_t name_length, const char * family_key,
    size_t key_length, uint32_t * context);

/** @brief The `@color-profile` of this name (the last wins). NULL: none. */
GTEXT_API const GTEXT_CSS_Color_Profile * gtext_css_atrule_set_color_profile(const GTEXT_CSS_Atrule_Set * set, const char * name, size_t length);

/** @brief As gtext_css_atrule_set_color_profile(), from the nearest tree scope that has the name (gtext_css_atrule_set_font_faces_in()). */
GTEXT_API const GTEXT_CSS_Color_Profile * gtext_css_atrule_set_color_profile_in(const GTEXT_CSS_Atrule_Set * set, const char * name, size_t length, uint32_t * context);

/** @brief The `@counter-style` of this name (the last in the highest layer wins), its `extends` and `fallback` chains resolved. NULL: none. */
GTEXT_API const GTEXT_CSS_Counter_Style * gtext_css_atrule_set_counter_style(const GTEXT_CSS_Atrule_Set * set, const char * name, size_t length);

/** @brief As gtext_css_atrule_set_counter_style(), from the nearest tree scope that has the name (gtext_css_atrule_set_font_faces_in()). The `extends` and `fallback` chains of the style it returns
 *   were resolved in its own tree scope and the ones above it. */
GTEXT_API const GTEXT_CSS_Counter_Style * gtext_css_atrule_set_counter_style_in(const GTEXT_CSS_Atrule_Set * set, const char * name, size_t length, uint32_t * context);

/**
 * @brief Say that the tree scope of this set is nested in the tree scope of `parent`: its root is a shadow root whose host is in `parent`'s tree.
 *
 * "If a tree-scoped name is global (such as @font-face names), then when a tree-scoped reference is dereferenced to find it, first search only the tree-scoped names associated with the same
 * root as the tree-scoped reference. If no relevant tree-scoped name is found, and the root is a shadow root, then repeat this search in the root's host's node tree (recursively)" (CSS Shadow
 * Module 1, "Tree-Scoped Names and References"). The functions that look a global name up for a tree scope that is nested (the `@keyframes`, `@font-face`, `@font-feature-values`,
 * `@font-palette-values`, `@color-profile` and `@counter-style` finds) look in this set and then in the parent's, and the parent's own parent; a name the nearer tree has hides the one above.
 * The `extends` and `fallback` names of a counter style that the set does not define are looked up in the same way. The parent is borrowed: it must outlive the set, and must not be changed.
 * A set has one parent; no parent (the default) is the end of the search. Link the sets from the outside in (a set to its parent before the sets below it): the counter styles of a frozen set
 * are resolved against its parent when it is given one, and a parent that is given its own parent later is not followed.
 *
 * @param set The set. Not NULL.
 * @param parent The set of the tree scope above, or NULL. It must not be `set` or have `set` among its own ancestors.
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID (a NULL set, or a parent that would make a cycle); GTEXT_CSS_E_OOM (a frozen set could not resolve its counter styles again: the parent is kept).
 */
GTEXT_API GTEXT_CSS_Status gtext_css_atrule_set_set_parent(GTEXT_CSS_Atrule_Set * set, const GTEXT_CSS_Atrule_Set * parent);

/** @brief The context the set was made for (GTEXT_CSS_Atrule_Set_Options::context); 0 for NULL. */
GTEXT_API uint32_t gtext_css_atrule_set_context(const GTEXT_CSS_Atrule_Set * set);

/** @brief The `@keyframes` of this name (the last in the highest layer wins) that a reference from this set's tree scope finds: the set's own, else the parent's (gtext_css_atrule_set_set_parent()), else
 *   the parent's parent's. NULL: none. */
GTEXT_API const GTEXT_CSS_Keyframes * gtext_css_atrule_set_keyframes(const GTEXT_CSS_Atrule_Set * set, const char * name, size_t length);

/** @brief As gtext_css_atrule_set_keyframes(), and `*context` (if not NULL) is the context of the set the rules were found in: the tree scope that declared them, whose names the declarations in them refer to. */
GTEXT_API const GTEXT_CSS_Keyframes * gtext_css_atrule_set_keyframes_in(const GTEXT_CSS_Atrule_Set * set, const char * name, size_t length, uint32_t * context);

/** @brief The applicable `@view-transition` (the last in cascade order). NULL: none. */
GTEXT_API const GTEXT_CSS_Atrule * gtext_css_atrule_set_view_transition(const GTEXT_CSS_Atrule_Set * set);

/** @brief The `@position-try` of this dashed name (the last in the highest layer wins). NULL: none. */
GTEXT_API const GTEXT_CSS_Atrule * gtext_css_atrule_set_position_try(const GTEXT_CSS_Atrule_Set * set, const char * name, size_t length);

/** @brief One `@page` rule that matches a page. */
typedef struct {
  const GTEXT_CSS_Atrule * rule;
  GTEXT_CSS_Page_Specificity specificity;  ///< The highest of the selectors that match.
  GTEXT_CSS_Layer_Id layer;
  size_t layer_rank;
  size_t order;
} GTEXT_CSS_Page_Match;

/**
 * @brief The `@page` rules that match a page, in the order the page cascade applies them: layer rank, then specificity (f, g, h), then place; the later wins. The return is the total.
 *   Its margin rules and declarations are on the rule (child rules of kind GTEXT_CSS_ATRULE_PAGE_MARGIN, descriptors).
 */
GTEXT_API size_t gtext_css_atrule_set_page_collect(const GTEXT_CSS_Atrule_Set * set, const GTEXT_CSS_Page_Context * page, GTEXT_CSS_Page_Match * out, size_t capacity);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GTEXT_CSS_CSS_ATRULE_SET_H
