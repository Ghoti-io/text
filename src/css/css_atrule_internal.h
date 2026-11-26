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
 * What the at-rule files share (css_atrule.c, css_font_rules.c, css_counter_style.c, css_page.c, css_keyframes.c, css_atrule_set.c). Private.
 */

#ifndef GHOTI_IO_GTEXT_SRC_CSS_CSS_ATRULE_INTERNAL_H
#define GHOTI_IO_GTEXT_SRC_CSS_CSS_ATRULE_INTERNAL_H

#include <ghoti.io/cutil/atomic.h>
#include <ghoti.io/text/css/css_atrule.h>
#include <ghoti.io/text/css/css_page.h>
#include <ghoti.io/text/macros.h>

#include "css_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/// One valid descriptor or declaration of an at-rule.
typedef struct {
  char * name;
  size_t name_len;
  GTEXT_CSS_Descriptor_Id desc;
  GTEXT_CSS_Property_Id prop;
  bool property;
  bool important;
  GTEXT_CSS_Property_Value pv;
  char * text;
  size_t text_len;
  GTEXT_CSS_Id decl;
  GTEXT_CSS_Span span;
} atrule_desc;

struct GTEXT_CSS_Atrule {
  GCU_Atomic_Int refs;
  GTEXT_Allocator alloc;
  css_arena arena;
  const GTEXT_CSS_Registry * registry;
  GTEXT_CSS_Atrule_Kind kind;
  const char * name;
  size_t name_len;
  GTEXT_CSS_Span span;
  GTEXT_CSS_Id id;
  const char * prelude;
  size_t prelude_len;
  const char ** read;                ///< Per query of the media query list or the container query: the query as it was read when that differs from the canonical text, else NULL.
  size_t nread;
  GTEXT_CSS_String * names;
  bool * quoted;
  size_t nnames;
  size_t capnames, capquoted;        ///< The room of `names` and of `quoted`: they double, so that a prelude of n names is read in O(n).
  atrule_desc * ds;
  size_t nds, capds;
  struct GTEXT_CSS_Atrule ** kids;
  size_t nkids, capkids;
  GTEXT_CSS_Atrule_Diagnostic * diags;
  size_t ndiags, capdiags, diag_total;
  bool defines_nothing;
  bool statement;                    ///< The rule had no block (`@layer a, b;`): it is written with a semicolon.
  double * offsets;                  ///< A keyframe block: its offsets (0 to 1), in order, duplicates kept.
  size_t noffsets;
  char ** seltext;                   ///< Per offset: the selector as written when it is a calculation or names a timeline range, else NULL.
  int * selrange;                    ///< Per offset: the GTEXT_CSS_Anim_Range_Name the selector is attached to (the offset is then -1), or 0 for none. Parallel to `seltext`.
  double * selpct;                   ///< Per offset: with `selrange`, the percentage after the name, 0 to 100.
  GTEXT_CSS_Page_Selector * sels;    ///< A page: its selectors.
  size_t nsels;
  size_t max_children;
  size_t max_descriptors;
};

/// The row of the generated table for an at-rule name (lower case, no `@`), or NULL.
const void * css_atrule_row_find(const char * name, size_t length);

/// The kind of a row.
GTEXT_CSS_Atrule_Kind css_atrule_row_kind(const void * row);

/// Whether a keyframe block (a qualified rule inside `@keyframes`) has a valid selector list: `from`, `to` or a percentage, as the model reads it. A resource failure is the status.
GTEXT_CSS_Status css_atrule_keyframe_block_valid(const GTEXT_CSS_Registry * registry, const GTEXT_CSS_Rule * rule, bool * valid);

/// Read the selectors of a page rule's prelude. *valid false: the prelude is not a `<page-selector-list>`.
GTEXT_CSS_Status css_page_selectors_parse(const GTEXT_Allocator * alloc, css_arena * arena, const GTEXT_CSS_Component_Value * values, size_t count, size_t max,
    GTEXT_CSS_Page_Selector ** out, size_t * n, bool * valid);

/// Parse one keyframe block of a `@keyframes` rule (a qualified rule) on its own. `*out` is NULL when the block is not valid.
/// Whether a block of the at-rule (its name without the `@`; `keyframes` for a keyframe) takes a declaration of the property: the generated allow / ignore / keep rows.
bool css_atrule_property_taken(const char * atrule, const char * name, size_t len);
GTEXT_CSS_Status css_atrule_parse_keyframe(const GTEXT_CSS_Registry * registry, const GTEXT_CSS_Rule * rule, const GTEXT_Allocator * allocator, GTEXT_CSS_Atrule ** out);

/// The keyframe selectors of a keyframe block as `cssText` and `keyText` write them: the percentages (`from` is `0%`, `to` is `100%`, `.5%` is `0.5%`), a calculation or a range as written.
GTEXT_CSS_Status css_atrule_serialize_keys(const GTEXT_CSS_Atrule * keyframe, const GTEXT_Markup_Sink * sink);

/// A part of the serialization of a rule: its header (`@keyframes name`, `@page :first`, a keyframe's selectors) or its declarations (`a: b; c: d;`, nothing if there are none).
GTEXT_CSS_Status css_atrule_serialize_part(const GTEXT_CSS_Atrule * rule, bool declarations, const GTEXT_Markup_Sink * sink);

/// The find of a descriptor in an atrule by lower-case name (internal; returns the index or -1).
int css_atrule_find_index(const struct GTEXT_CSS_Atrule * a, const char * name, size_t length);

/// The canonical text of a descriptor, read as component values (the typed readers parse the registry's own serialization). *tree is NULL when the rule has no such descriptor. Free it with gtext_css_tree_free().
GTEXT_CSS_Status css_atrule_tokens(const struct GTEXT_CSS_Atrule * a, const char * name, GTEXT_CSS_Tree ** tree);

/// A descriptor's serialized value.
const atrule_desc * css_atrule_desc_at(const struct GTEXT_CSS_Atrule * a, size_t i);

/// The arena a typed view (a font face, a counter style, keyframes) keeps its strings and arrays in.
typedef struct {
  GTEXT_Allocator alloc;
  css_arena arena;
} holder;

static inline holder * holder_new(const GTEXT_Allocator * alloc) {
  holder * h = gtext_allocator_calloc(alloc, 1, sizeof *h);
  if (!h) {
    return NULL;
  }
  h->alloc = *alloc;
  css_arena_init(&h->arena, &h->alloc);
  return h;
}

static inline void holder_free(holder * h) {
  if (h) {
    const GTEXT_Allocator a = h->alloc;
    css_arena_free(&h->arena);
    gtext_allocator_free(&a, h);
  }
}

/// A number token as an integer, clamped to the range of the type (a cast of a huge double is undefined).
static inline uint32_t clamp_u32(double v) {
  return v >= 4294967295.0 ? 0xFFFFFFFFu : (v > 0 ? (uint32_t)v : 0u);
}

static inline int64_t clamp_i64(double v) {
  return v >= 9223372036854775807.0 ? INT64_MAX : (v <= -9223372036854775808.0 ? INT64_MIN : (int64_t)v);
}

/// Token readers the typed views share.
static inline const GTEXT_CSS_Component_Value * next_sig(const GTEXT_CSS_Component_Value * v, size_t n, size_t * i) {
  while (*i < n && v[*i].kind == GTEXT_CSS_VALUE_TOKEN && v[*i].type == GTEXT_CSS_TOKEN_WHITESPACE) {
    (*i)++;
  }
  return *i < n ? &v[(*i)++] : NULL;
}

static inline bool is_comma(const GTEXT_CSS_Component_Value * v) {
  return v->kind == GTEXT_CSS_VALUE_TOKEN && v->type == GTEXT_CSS_TOKEN_COMMA;
}

static inline bool is_ident(const GTEXT_CSS_Component_Value * v, const char * lit) {
  return v->kind == GTEXT_CSS_VALUE_TOKEN && v->type == GTEXT_CSS_TOKEN_IDENT && css_ascii_ieq(&v->value, lit);
}

static inline GTEXT_CSS_String copy_string(holder * h, const GTEXT_CSS_String * s, bool * oom) {
  GTEXT_CSS_String out = {NULL, 0};
  char * c = css_arena_strdup(&h->arena, s->data ? s->data : "", s->length);
  if (!c) {
    *oom = true;
    return out;
  }
  out.data = c;
  out.length = s->length;
  return out;
}

#ifdef __cplusplus
}
#endif

/// What an `@property` rule or statement defines, as the code that registers it reads it (css_at_property.c): the names of its prelude (pointers into the rule) and the descriptors that are
/// in effect. A descriptor that is invalid and ignored, or that is not there, is not here, and its default applies ("syntax" `*`, "inherits" true, no initial value: the guaranteed-invalid value).
typedef struct {
  GTEXT_CSS_String * names;      ///< The names, in order, owned (the strings are the rule's).
  size_t nnames;
  char * syntax;                 ///< The syntax string; NULL-terminated, owned.
  size_t syntax_len;
  bool has_syntax;
  bool inherits;
  bool has_inherits;
  char * initial;                ///< The initial value's text (trimmed; empty for an empty value); NULL-terminated, owned.
  size_t initial_len;
  bool has_initial;
} css_property_def;

/// Free what a definition owns (with the allocator the read was given); the definition is left empty.
void css_property_def_free(const GTEXT_Allocator * allocator, css_property_def * def);

/// Read an `@property` rule (a rule with a block, or a statement) as the code that registers it does: "While the <custom-property-name> is required, all of the descriptors are optional". `*valid`
/// says whether it is a rule: the prelude is `<custom-property-name>#` (a rule) or `<custom-property-name> <css-type>? [: <declaration-value>? ]?` (a statement), and an initial value that is
/// of the syntax can be computed without an element. When it is, `*def` is the definition (free it with css_property_def_free()); when it is not, `*why` is the sentence (static) that says why.
/// A registration of the same name by the caller does not make the rule invalid. GTEXT_CSS_OK, or a failure of the allocator or the registry.
GTEXT_CSS_Status css_at_property_rule_read(const GTEXT_CSS_Registry * registry, const GTEXT_Allocator * allocator, const GTEXT_CSS_Rule * rule, css_property_def * def, bool * valid,
    const char ** why);

#endif
