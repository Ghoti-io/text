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

/*
 * CSSStyleValue.parse() and parseAll() of CSS Typed OM: the draft's "parse a CSSStyleValue".
 */

#include "css_internal.h"
#include "css_registry_internal.h"
#include "typed_internal.h"

#include <string.h>

static bool blank(const char * text, size_t length) {
  for (size_t i = 0; i < length; i++) {
    const char c = text[i];
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f') {
      return false;
    }
  }
  return true;
}

static GTEXT_CSS_Status single(GTEXT_Typed_Value * v, GTEXT_Typed_Value *** out, size_t * count, const GTEXT_Allocator * a) {
  GTEXT_Typed_Value ** list = gtext_allocator_calloc(a, 1, sizeof *list);
  if (!list) {
    gtext_typed_release(v);
    return GTEXT_CSS_E_OOM;
  }
  list[0] = v;
  *out = list;
  *count = 1;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_parse(const GTEXT_Allocator * allocator, const GTEXT_CSS_Registry * registry, const char * property, size_t property_length, const char * text, size_t length,
    bool multiple, GTEXT_Typed_Value *** out, size_t * count) {
  if (!registry || !out || !count || (!property && property_length) || (!text && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  if (property_length == 0) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  /* 1. A name that is not a custom property name is lower-cased. */
  char * name = gtext_allocator_malloc(a, property_length + 1);
  if (!name) {
    return GTEXT_CSS_E_OOM;
  }
  const bool custom = property_length > 2 && property[0] == '-' && property[1] == '-';
  for (size_t i = 0; i < property_length; i++) {
    const char c = property[i];
    name[i] = !custom && c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
  }
  name[property_length] = '\0';
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  GTEXT_Typed_Value * one = NULL;
  GTEXT_CSS_Property_Value pv;
  memset(&pv, 0, sizeof pv);
  if (strlen(name) != property_length) {
    st = GTEXT_CSS_E_TYPE_ERROR;   /* a NUL is in no name */
  }
  else if (custom) {
    /* A custom property takes any value if it is not registered, and a value of its syntax if it is ("attempt to parse cssText according to property's grammar"); an empty value is refused
     * either way, as the pinned parse-invalid.html has it. Its value, specified, is "reify a list of component values" (Properties and Values API, "reify a registered custom property value"). */
    if (blank(text, length)) {
      st = GTEXT_CSS_E_TYPE_ERROR;
    }
    else {
      const css_creg * creg = css_registry_find_creg(registry, name, property_length, NULL);
      if (creg && creg->compiled) {
        GTEXT_CSS_Parse_Options po = gtext_css_parse_options_default();
        po.allocator = a;
        GTEXT_CSS_Tree * tree = NULL;
        st = gtext_css_parse_component_values(text, length, &po, &tree, NULL);
        bool pending = false;
        if (st == GTEXT_CSS_OK && tree) {
          st = gtext_css_has_arbitrary_substitution(tree->values, tree->value_count, a, &pending);
        }
        if (st == GTEXT_CSS_OK && tree && !pending) {
          GTEXT_CSS_Match_Options mo = gtext_css_match_options_default();
          mo.allocator = a;
          bool matched = false;
          css_syn_match m;
          memset(&m, 0, sizeof m);
          st = css_syntax_match(creg->syntax, creg->compiled, tree->values, tree->value_count, &mo, &matched, &m);
          gtext_css_value_set_free(m.set);
          if (st == GTEXT_CSS_OK && !matched) {
            st = GTEXT_CSS_E_TYPE_ERROR;
          }
        }
        gtext_css_tree_free(tree);
        st = st == GTEXT_CSS_E_SYNTAX ? GTEXT_CSS_E_TYPE_ERROR : st;
      }
      if (st == GTEXT_CSS_OK) {
        st = gtext_typed_unparsed_from_text(a, text, length, &one);
        st = st == GTEXT_CSS_E_SYNTAX ? GTEXT_CSS_E_TYPE_ERROR : st;
      }
    }
    if (st == GTEXT_CSS_OK) {
      st = single(one, out, count, a);
    }
  }
  else {
    /* 2 and 3. A valid CSS property, and the text read by its grammar. */
    GTEXT_CSS_Property_Options po;
    memset(&po, 0, sizeof po);
    po.allocator = a;
    st = gtext_css_parse_property_text(registry, name, property_length, text ? text : "", length, &po, &pv);
    if (st == GTEXT_CSS_OK) {
      switch (pv.outcome) {
      case GTEXT_CSS_PROP_RESULT_UNKNOWN:
      case GTEXT_CSS_PROP_RESULT_INVALID:
        st = GTEXT_CSS_E_TYPE_ERROR;
        break;
      default:
        break;
      }
    }
    else if (st == GTEXT_CSS_E_UNSUPPORTED && pv.property != 0) {
      /* a property the registry knows and has no grammar for: its text is what there is, "reified as a CSSStyleValue" */
      st = blank(text, length) ? GTEXT_CSS_E_TYPE_ERROR : gtext_typed_style_new(a, name, property_length, text, length, &one);
      if (st == GTEXT_CSS_OK) {
        st = single(one, out, count, a);
      }
      gtext_css_property_value_free(&pv);
      gtext_allocator_free(a, name);
      return st;
    }
    if (st == GTEXT_CSS_OK) {
      /* 4 and 5. Subdivide into iterations (a shorthand is one; so is a custom property), and reify each. */
      GTEXT_CSS_Property_Info info;
      const bool shorthand = pv.property && gtext_css_registry_property_info(registry, pv.property, &info) && info.longhand_count > 0;
      /* a logical property (border-inline-start-width) is made of one longhand, the physical one it maps to: it is a longhand to Typed OM (the pinned logical.html reads its keywords and lengths) */
      const bool one_value_of_its_own = shorthand && info.longhand_count == 1;
      if (shorthand && !one_value_of_its_own && pv.outcome == GTEXT_CSS_PROP_RESULT_VALID && typed_shorthand_is_style_value(name, property_length)) {
        /* a shorthand is made of the values of its longhands, which no Typed OM class holds: "reified as a CSSStyleValue", whatever a rule of the draft's list says of the name (the list has
           `vertical-align`, `flex-flow`, `mask` ... from before they were shorthands; the pinned properties/ pages expect a CSSStyleValue of each) */
        st = gtext_typed_style_new(a, name, property_length, text ? text : "", length, &one);
        if (st == GTEXT_CSS_OK) {
          st = single(one, out, count, a);
        }
        gtext_css_property_value_free(&pv);
        gtext_allocator_free(a, name);
        return st;
      }
      GTEXT_Typed_Value ** list = NULL;
      size_t n = 0;
      st = typed_reify_iterations(a, name, property_length, &pv, false, !shorthand, &list, &n);
      if (st == GTEXT_CSS_OK) {
        if (multiple || n == 1) {
          *out = list;
          *count = n;
        }
        else {
          /* 6. Without parseMultiple, the first. */
          GTEXT_Typed_Value * first = gtext_typed_retain(list[0]);
          gtext_typed_list_free(a, list, n);
          st = single(first, out, count, a);
        }
      }
    }
  }
  gtext_css_property_value_free(&pv);
  gtext_allocator_free(a, name);
  return st;
}
