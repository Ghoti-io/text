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
 * CSS Typed OM, reification of the value of a declaration (css_typed.h, gtext_typed_reify()): the rules of the draft's section "Property-specific Rules" as the table
 * src/css/typed_reify_rules.h (tools/css/gen-typed-reify.py) holds them, and "reify a numeric value".
 */

#include <string.h>

#include <ghoti.io/text/css/css_color.h>
#include <ghoti.io/text/css/css_math.h>
#include <ghoti.io/text/css/css_property.h>
#include <ghoti.io/text/css/css_typed.h>
#include <ghoti.io/text/css/css_value.h>

#include "typed_internal.h"
#include "typed_reify_rules.h"

/* ---- the rules ------------------------------------------------------------------------------------------------------------------------------------ */

static const typed_property_rule * find_rule(const char * property, size_t length) {
  size_t lo = 0, hi = sizeof typed_property_rules / sizeof typed_property_rules[0];
  while (lo < hi) {
    const size_t mid = (lo + hi) / 2;
    const char * name = typed_property_rules[mid].property;
    int c = strncmp(property, name, length);
    if (c == 0 && name[length] != '\0') {
      c = -1;   /* the property is a prefix of the name */
    }
    if (c == 0) {
      return &typed_property_rules[mid];
    }
    if (c < 0) {
      hi = mid;
    }
    else {
      lo = mid + 1;
    }
  }
  return NULL;
}

/* ---- the value ------------------------------------------------------------------------------------------------------------------------------------ */

static bool math_of(const GTEXT_CSS_Value * v, GTEXT_CSS_Math_Category * category) {
  if ((v->flags & GTEXT_CSS_VFLAG_MATH) && v->math) {
    *category = v->math->category;
    return true;
  }
  return false;
}

static bool is_numeric(const GTEXT_CSS_Value * v) {
  GTEXT_CSS_Math_Category c;
  switch (v->kind) {
  case GTEXT_CSS_VAL_NUMBER:
  case GTEXT_CSS_VAL_INTEGER:
  case GTEXT_CSS_VAL_PERCENTAGE:
  case GTEXT_CSS_VAL_ZERO:
    return true;
  case GTEXT_CSS_VAL_DIMENSION:
    return v->unit != GTEXT_CSS_UNIT_NONE;
  default:
    return math_of(v, &c);
  }
}

static bool is_length(const GTEXT_CSS_Value * v) {
  GTEXT_CSS_Math_Category c;
  if (v->kind == GTEXT_CSS_VAL_DIMENSION) {
    return gtext_css_unit_type(v->unit) == GTEXT_CSS_UNIT_TYPE_LENGTH;
  }
  return math_of(v, &c) && c == GTEXT_CSS_MATH_CAT_LENGTH;
}

static bool is_percentage(const GTEXT_CSS_Value * v) {
  GTEXT_CSS_Math_Category c;
  return v->kind == GTEXT_CSS_VAL_PERCENTAGE || (math_of(v, &c) && c == GTEXT_CSS_MATH_CAT_PERCENTAGE);
}

static bool is_number(const GTEXT_CSS_Value * v) {
  GTEXT_CSS_Math_Category c;
  return v->kind == GTEXT_CSS_VAL_NUMBER || v->kind == GTEXT_CSS_VAL_INTEGER || v->kind == GTEXT_CSS_VAL_ZERO || (math_of(v, &c) && c == GTEXT_CSS_MATH_CAT_NUMBER);
}

static bool is_angle(const GTEXT_CSS_Value * v) {
  GTEXT_CSS_Math_Category c;
  if (v->kind == GTEXT_CSS_VAL_DIMENSION) {
    return gtext_css_unit_type(v->unit) == GTEXT_CSS_UNIT_TYPE_ANGLE;
  }
  return math_of(v, &c) && c == GTEXT_CSS_MATH_CAT_ANGLE;
}

static bool is_keyword(const GTEXT_CSS_Value * v) {
  return v->kind == GTEXT_CSS_VAL_KEYWORD;
}

static bool text_is(const GTEXT_CSS_Value * v, const char * word) {
  const size_t n = strlen(word);
  if (v->text.length != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    char c = v->text.data[i];
    if (c >= 'A' && c <= 'Z') {
      c = (char)(c + 32);
    }
    if (c != word[i]) {
      return false;
    }
  }
  return true;
}

/// Whether the keyword is one of the space-separated lower-case words.
static bool keyword_in(const GTEXT_CSS_Value * v, const char * words) {
  if (!is_keyword(v)) {
    return false;
  }
  const char * p = words;
  while (*p) {
    const char * e = strchr(p, ' ');
    const size_t n = e ? (size_t)(e - p) : strlen(p);
    char word[32];
    if (n < sizeof word) {
      memcpy(word, p, n);
      word[n] = '\0';
      if (text_is(v, word)) {
        return true;
      }
    }
    p += n;
    while (*p == ' ') {
      p++;
    }
  }
  return false;
}

static bool is_pair(const GTEXT_CSS_Value * v, const char * a, const char * b) {
  return v->kind == GTEXT_CSS_VAL_LIST && v->child_count == 2 && v->separator == GTEXT_CSS_SEP_SPACE && is_keyword(&v->children[0]) && is_keyword(&v->children[1]) &&
      text_is(&v->children[0], a) && text_is(&v->children[1], b);
}

static bool test_value(typed_test test, const char * arg, const GTEXT_CSS_Value * v) {
  switch (test) {
  case TYPED_TEST_ALWAYS: return true;
  case TYPED_TEST_KEYWORDS: return keyword_in(v, arg);
  case TYPED_TEST_LENGTH: return is_length(v);
  case TYPED_TEST_LENGTH_OR_PERCENTAGE: return is_length(v) || is_percentage(v);
  case TYPED_TEST_PERCENTAGE: return is_percentage(v);
  case TYPED_TEST_NUMBER: return is_number(v);
  case TYPED_TEST_ANGLE: return is_angle(v);
  case TYPED_TEST_SELF_POSITION: return keyword_in(v, "center start end self-start self-end flex-start flex-end");
  case TYPED_TEST_SIZE_KEYWORD: return keyword_in(v, "xx-small x-small small medium large x-large xx-large xxx-large larger smaller");
  case TYPED_TEST_URL_FUNCTION: return v->kind == GTEXT_CSS_VAL_URL;
  case TYPED_TEST_SINGLE_KEYWORD: return is_keyword(v);
  case TYPED_TEST_SINGLE_OR_REPEATED_KEYWORD:
    return is_keyword(v) || (v->kind == GTEXT_CSS_VAL_LIST && v->child_count == 2 && is_keyword(&v->children[0]) && is_keyword(&v->children[1]) &&
        v->children[0].text.length == v->children[1].text.length && memcmp(v->children[0].text.data, v->children[1].text.data, v->children[0].text.length) == 0);
  case TYPED_TEST_REPEAT_NO_REPEAT: return is_pair(v, "repeat", "no-repeat");
  case TYPED_TEST_NO_REPEAT_REPEAT: return is_pair(v, "no-repeat", "repeat");
  case TYPED_TEST_BASELINE: return (is_keyword(v) && text_is(v, "baseline")) || is_pair(v, "first", "baseline");
  default: return false;
  }
}

/* ---- the actions ---------------------------------------------------------------------------------------------------------------------------------- */

static GTEXT_CSS_Status style_value(const GTEXT_Allocator * a, const char * property, size_t plen, const GTEXT_CSS_Value * v, GTEXT_Typed_Value ** out) {
  char * text = NULL;
  size_t n = 0;
  GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
  so.allocator = a;
  const GTEXT_CSS_Status st = gtext_css_serialize_value_buffer(v, &so, &text, &n);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  const GTEXT_CSS_Status made = gtext_typed_style_new(a, property, plen, text, n, out);
  gtext_css_serialize_buffer_free(&so, text);
  return made;
}

/// "reify an image" and "reify a url": a CSSImageValue, opaque.
static GTEXT_CSS_Status image_value(const GTEXT_Allocator * a, const GTEXT_CSS_Value * v, GTEXT_Typed_Value ** out) {
  char * text = NULL;
  size_t n = 0;
  GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
  so.allocator = a;
  const GTEXT_CSS_Status st = gtext_css_serialize_value_buffer(v, &so, &text, &n);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  const GTEXT_CSS_Status made = gtext_typed_image_new(a, text, n, out);
  gtext_css_serialize_buffer_free(&so, text);
  return made;
}

/// "reify a numeric value".
static GTEXT_CSS_Status numeric_value(const GTEXT_Allocator * a, const GTEXT_CSS_Value * v, bool computed, GTEXT_Typed_Value ** out) {
  GTEXT_CSS_Math_Category c;
  if (math_of(v, &c) && v->math) {
    return typed_reify_math(a, v->math, out);
  }
  switch (v->kind) {
  case GTEXT_CSS_VAL_PERCENTAGE:
    return gtext_typed_unit_new(a, v->number, "percent", 7, out);
  case GTEXT_CSS_VAL_NUMBER:
  case GTEXT_CSS_VAL_INTEGER:
    return gtext_typed_unit_new(a, v->number, "number", 6, out);
  case GTEXT_CSS_VAL_ZERO:
    return gtext_typed_unit_new(a, 0, "number", 6, out);
  case GTEXT_CSS_VAL_DIMENSION: {
    /* the unitless 0 that is a <dimension> is 0px; a computed value is in the canonical unit of its type with the number scaled */
    GTEXT_CSS_Unit unit = v->unit;
    double number = v->number;
    if (computed && gtext_css_unit_is_absolute(unit)) {
      double scaled = 0;
      const GTEXT_CSS_Unit canonical = gtext_css_unit_canonical(unit);
      if (canonical != GTEXT_CSS_UNIT_NONE && gtext_css_unit_to_canonical(unit, number, &scaled)) {
        unit = canonical;
        number = scaled;
      }
    }
    const char * name = gtext_css_unit_name(unit);
    return name ? gtext_typed_unit_new(a, number, name, strlen(name), out) : GTEXT_CSS_E_INVALID;
  }
  default:
    return GTEXT_CSS_E_INVALID;   /* is_numeric() took only the kinds above */
  }
}

static const char * wide_name(GTEXT_CSS_Wide_Keyword w) {
  return gtext_css_wide_keyword_name(w);
}

/// One iteration of a value (a list of one item is the item): the first rule of the property that takes it.
static GTEXT_CSS_Status reify_one(const GTEXT_Allocator * a, const char * property, size_t property_length, const GTEXT_CSS_Value * root, bool computed, GTEXT_Typed_Value ** out) {
  while (root->kind == GTEXT_CSS_VAL_LIST && root->child_count == 1) {
    root = &root->children[0];
  }
  if (property_length > 2 && property[0] == '-' && property[1] == '-') {
    /* a registered custom property (the value of an unregistered one is text, which gtext_typed_unparsed_from_text reads): "For specified values, reify a list of component values from the value" */
    char * text = NULL;
    size_t n = 0;
    GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
    so.allocator = a;
    GTEXT_CSS_Status st = gtext_css_serialize_value_buffer(root, &so, &text, &n);
    if (st == GTEXT_CSS_OK) {
      st = gtext_typed_unparsed_from_text(a, text, n, out);
      gtext_css_serialize_buffer_free(&so, text);
    }
    return st;
  }
  /* `currentcolor` is a keyword (an identifier), not a color, as the rules of the color properties read it */
  GTEXT_CSS_Value current;
  if (root->kind == GTEXT_CSS_VAL_COLOR && root->color && root->color->kind == GTEXT_CSS_COLOR_KEYWORD && root->color->keyword == GTEXT_CSS_COLOR_KW_CURRENTCOLOR) {
    current = *root;
    current.kind = GTEXT_CSS_VAL_KEYWORD;
    root = &current;
  }
  const typed_property_rule * rule = find_rule(property, property_length);
  if (!rule) {
    /* a shorthand, a descriptor-like name, a custom property: the draft's rules name longhands, and "not all internal representations are simple enough": reified as a CSSStyleValue */
    return style_value(a, property, property_length, root, out);
  }
  for (unsigned i = 0; i < rule->count; i++) {
    const typed_step * step = &typed_steps[rule->first + i];
    if (!test_value(step->test, step->test_arg, root)) {
      continue;
    }
    switch (step->action) {
    case TYPED_ACTION_IDENT:
      if (is_keyword(root) || root->kind == GTEXT_CSS_VAL_CUSTOM_IDENT) {
        return gtext_typed_keyword_new(a, root->text.data, root->text.length, out);
      }
      if (step->test == TYPED_TEST_SINGLE_OR_REPEATED_KEYWORD && root->kind == GTEXT_CSS_VAL_LIST && root->child_count == 2 && is_keyword(&root->children[0])) {
        return gtext_typed_keyword_new(a, root->children[0].text.data, root->children[0].text.length, out);   /* the draft: "the same keyword repeated twice" reifies an identifier from the keyword */
      }
      return style_value(a, property, property_length, root, out);   /* what an identifier cannot be: "reified as a CSSStyleValue" */
    case TYPED_ACTION_IDENT_LITERAL:
      return gtext_typed_keyword_new(a, step->action_arg, strlen(step->action_arg), out);
    case TYPED_ACTION_NUMERIC:
      if (is_numeric(root)) {
        return numeric_value(a, root, computed, out);
      }
      return style_value(a, property, property_length, root, out);
    case TYPED_ACTION_STYLE_VALUE:
      return style_value(a, property, property_length, root, out);
    case TYPED_ACTION_IMAGE:
    case TYPED_ACTION_URL:
      return image_value(a, root, out);
    case TYPED_ACTION_POSITION:
      /* "Dropped CSSPositionValue from this level" (the draft's changes): a position is what no class holds, reified as a CSSStyleValue */
      return style_value(a, property, property_length, root, out);
    default:
      return GTEXT_CSS_E_INVALID;   /* an action of the table that this file does not know: the table and the file disagree */
    }
  }
  return style_value(a, property, property_length, root, out);   /* no step takes it: "Unrepresentable Values" */
}

/// The value of a declaration as its iterations: a CSS-wide keyword and a value with a substitution are one each, a comma-separated list of a longhand is one for each item, anything else is one.
/// `roots` receives the values to reify (borrowed from `value`), or NULL with `*count` 1 for the two that are not made of values.
static GTEXT_CSS_Status iterations(const GTEXT_CSS_Property_Value * value, bool split, const GTEXT_CSS_Value ** root, size_t * count) {
  if (value->outcome == GTEXT_CSS_PROP_RESULT_WIDE) {
    *root = NULL;
    *count = 1;
    return GTEXT_CSS_OK;
  }
  if ((value->outcome != GTEXT_CSS_PROP_RESULT_VALID && value->outcome != GTEXT_CSS_PROP_RESULT_PENDING) || !value->set) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_CSS_Value * r = gtext_css_value_set_root(value->set);
  if (!r) {
    return GTEXT_CSS_E_INVALID;
  }
  *root = r;
  *count = 1;
  if (value->outcome == GTEXT_CSS_PROP_RESULT_VALID) {
    while (r->kind == GTEXT_CSS_VAL_LIST && r->child_count == 1) {
      r = &r->children[0];
    }
    if (split && r->kind == GTEXT_CSS_VAL_LIST && r->separator == GTEXT_CSS_SEP_COMMA) {
      *root = r->children;
      *count = r->child_count;
    }
    else {
      *root = r;
    }
  }
  return GTEXT_CSS_OK;
}

/// Iteration `index`.
static GTEXT_CSS_Status reify_iteration(const GTEXT_Allocator * a, const char * property, size_t property_length, const GTEXT_CSS_Property_Value * value, const GTEXT_CSS_Value * roots, size_t index,
    bool computed, GTEXT_Typed_Value ** out) {
  if (value->outcome == GTEXT_CSS_PROP_RESULT_WIDE) {
    const char * name = wide_name(value->wide);
    return name ? gtext_typed_keyword_new(a, name, strlen(name), out) : GTEXT_CSS_E_INVALID;
  }
  if (value->outcome == GTEXT_CSS_PROP_RESULT_PENDING) {
    /* "If an internal representation contains a var() reference, then it is reified by reifying a list of component values, regardless of what property it is for." */
    return roots->kind == GTEXT_CSS_VAL_PENDING ? gtext_typed_unparsed_from_text(a, roots->text.data, roots->text.length, out) : GTEXT_CSS_E_INVALID;
  }
  return reify_one(a, property, property_length, &roots[index], computed, out);
}

GTEXT_CSS_Status gtext_typed_reify(const GTEXT_Allocator * allocator, const char * property, size_t property_length, const GTEXT_CSS_Property_Value * value, bool computed,
    GTEXT_Typed_Value ** out) {
  if (!out || !property || !value || property_length == 0) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  const GTEXT_CSS_Value * roots = NULL;
  size_t count = 0;
  const GTEXT_CSS_Status st = iterations(value, true, &roots, &count);
  return st != GTEXT_CSS_OK ? st : reify_iteration(a, property, property_length, value, roots, 0, computed, out);
}

GTEXT_CSS_Status typed_reify_iterations(const GTEXT_Allocator * allocator, const char * property, size_t property_length, const GTEXT_CSS_Property_Value * value, bool computed, bool split,
    GTEXT_Typed_Value *** out, size_t * count) {
  if (!out || !count || !property || !value || property_length == 0) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  const GTEXT_CSS_Value * roots = NULL;
  size_t n = 0;
  GTEXT_CSS_Status st = iterations(value, split, &roots, &n);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  GTEXT_Typed_Value ** list = gtext_allocator_calloc(a, n, sizeof *list);
  if (!list) {
    return GTEXT_CSS_E_OOM;
  }
  for (size_t i = 0; i < n && st == GTEXT_CSS_OK; i++) {
    st = reify_iteration(a, property, property_length, value, roots, i, computed, &list[i]);
  }
  if (st != GTEXT_CSS_OK) {
    for (size_t i = 0; i < n; i++) {
      gtext_typed_release(list[i]);
    }
    gtext_allocator_free(a, list);
    return st;
  }
  *out = list;
  *count = n;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_reify_all(const GTEXT_Allocator * allocator, const char * property, size_t property_length, const GTEXT_CSS_Property_Value * value, bool computed,
    GTEXT_Typed_Value *** out, size_t * count) {
  return typed_reify_iterations(allocator, property, property_length, value, computed, true, out, count);
}

void gtext_typed_list_free(const GTEXT_Allocator * allocator, GTEXT_Typed_Value ** values, size_t count) {
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  for (size_t i = 0; values && i < count; i++) {
    gtext_typed_release(values[i]);
  }
  gtext_allocator_free(a, values);
}
