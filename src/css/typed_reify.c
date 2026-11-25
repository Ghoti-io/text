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
#include <ghoti.io/text/css/css_function.h>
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

bool typed_shorthand_is_style_value(const char * property, size_t length) {
  const typed_property_rule * rule = find_rule(property, length);
  return !rule || (rule->count == 1 && typed_steps[rule->first].test == TYPED_TEST_ALWAYS && typed_steps[rule->first].action == TYPED_ACTION_STYLE_VALUE);
}

/// "reify an identifier" from a value: a CSSKeywordValue of its text. A keyword of the grammar is written in lower case (ASCII), which is how it is looked up ("case-folding rules are in effect
/// normally for that <ident>"); the spelling a grammar gives it (`optimizeSpeed`, `visiblePainted`, `sRGB`) is its canonical one in a style declaration and is not the identifier's value here
/// (the pinned properties/ pages: `optimizespeed` set is `optimizespeed` got). A custom identifier is case-sensitive and is as written.
static GTEXT_CSS_Status ident_value(const GTEXT_Allocator * a, const GTEXT_CSS_Value * v, GTEXT_Typed_Value ** out) {
  if (v->kind != GTEXT_CSS_VAL_KEYWORD || v->text.length == 0 || v->text.length > 256) {
    return gtext_typed_keyword_new(a, v->text.data, v->text.length, out);
  }
  char lower[256];
  for (size_t i = 0; i < v->text.length; i++) {
    const char c = v->text.data[i];
    lower[i] = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
  }
  return gtext_typed_keyword_new(a, lower, v->text.length, out);
}

/// Whether a function is an <image>: a gradient, image-set(), cross-fade(), element(), image(), paint().
static bool is_image_function(const GTEXT_CSS_Value * v) {
  const char * n = v->text.data;
  const size_t l = v->text.length;
  if (l >= 8 && memcmp(n + l - 8, "gradient", 8) == 0) {
    return true;
  }
  static const char * const names[] = {"image-set", "-webkit-image-set", "cross-fade", "-webkit-cross-fade", "element", "image", "paint"};
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (l == strlen(names[i])) {
      size_t k = 0;
      while (k < l && (n[k] >= 'A' && n[k] <= 'Z' ? n[k] + 32 : n[k]) == names[i][k]) {
        k++;
      }
      if (k == l) {
        return true;
      }
    }
  }
  return false;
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

/* ---- transforms ----------------------------------------------------------------------------------------------------------------------------------- */

/// The reification of the numeric argument `i` of a transform function: its source value, keeping its unit; a bare zero is a zero of the unit the slot takes.
static GTEXT_CSS_Status transform_arg(const GTEXT_Allocator * a, const GTEXT_CSS_Transform_Function * f, size_t i, bool computed, GTEXT_Typed_Value ** out) {
  const GTEXT_CSS_Transform_Arg * arg = &f->args[i];
  if (arg->kind == GTEXT_CSS_TARG_NONE) {
    return gtext_typed_keyword_new(a, "none", 4, out);
  }
  if (arg->source && arg->source->kind == GTEXT_CSS_VAL_ZERO) {
    if (arg->kind == GTEXT_CSS_TARG_ANGLE) {
      return gtext_typed_unit_new(a, 0, "deg", 3, out);
    }
    if (arg->kind == GTEXT_CSS_TARG_LENGTH) {
      return gtext_typed_unit_new(a, 0, "px", 2, out);
    }
  }
  if (arg->source) {
    return numeric_value(a, arg->source, computed, out);
  }
  return GTEXT_CSS_E_INVALID;
}

/// "reify a <transform-function>": the component of one function; GTEXT_CSS_E_TYPE_ERROR when the draft's constructor would refuse what the function holds.
static GTEXT_CSS_Status transform_function(const GTEXT_Allocator * a, const GTEXT_CSS_Transform_Function * f, bool computed, GTEXT_Typed_Value ** out) {
  GTEXT_Typed_Value * v[16];
  size_t n = 0;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  for (size_t i = 0; i < f->arg_count && st == GTEXT_CSS_OK; i++) {
    st = transform_arg(a, f, i, computed, &v[n]);
    if (st == GTEXT_CSS_OK) {
      n++;
    }
  }
  /* the defaults of an argument left out: 0px, 0deg, 1 */
  GTEXT_Typed_Value * px0 = NULL;
  GTEXT_Typed_Value * deg0 = NULL;
  GTEXT_Typed_Value * one = NULL;
  GTEXT_Typed_Value * px0b = NULL;
  GTEXT_Typed_Value * one2 = NULL;
  if (st == GTEXT_CSS_OK) {
    st = gtext_typed_unit_new(a, 0, "px", 2, &px0);
  }
  if (st == GTEXT_CSS_OK) {
    st = gtext_typed_unit_new(a, 0, "px", 2, &px0b);
  }
  if (st == GTEXT_CSS_OK) {
    st = gtext_typed_unit_new(a, 0, "deg", 3, &deg0);
  }
  if (st == GTEXT_CSS_OK) {
    st = gtext_typed_unit_new(a, 1, "number", 6, &one);
  }
  if (st == GTEXT_CSS_OK) {
    st = gtext_typed_unit_new(a, 1, "number", 6, &one2);
  }
  GTEXT_Typed_Value * made = NULL;
  if (st == GTEXT_CSS_OK) {
    GTEXT_Typed_Numberish nx, ny, nz;
    switch (f->op) {
    case GTEXT_CSS_TRANSFORM_MATRIX:
    case GTEXT_CSS_TRANSFORM_MATRIX_3D: {
      double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
      bool ok = true;
      for (size_t i = 0; i < n; i++) {
        ok = ok && v[i]->kind == GTEXT_TYPED_UNIT;
      }
      if (!ok || (f->op == GTEXT_CSS_TRANSFORM_MATRIX && n != 6) || (f->op == GTEXT_CSS_TRANSFORM_MATRIX_3D && n != 16)) {
        st = GTEXT_CSS_E_TYPE_ERROR;
        break;
      }
      if (f->op == GTEXT_CSS_TRANSFORM_MATRIX) {
        const int at[6] = {0, 1, 4, 5, 12, 13};   /* a b c d e f */
        for (int i = 0; i < 6; i++) {
          m[at[i]] = v[i]->number;
        }
      }
      else {
        for (size_t i = 0; i < 16; i++) {
          m[i] = v[i]->number;
        }
      }
      st = gtext_typed_matrix_new(a, m, f->op == GTEXT_CSS_TRANSFORM_MATRIX, NULL, &made);
      break;
    }
    case GTEXT_CSS_TRANSFORM_TRANSLATE:
      st = n >= 1 ? gtext_typed_translate_new(a, v[0], n > 1 ? v[1] : px0, NULL, &made) : GTEXT_CSS_E_INVALID;
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_X:
      st = n >= 1 ? gtext_typed_translate_new(a, v[0], px0, NULL, &made) : GTEXT_CSS_E_INVALID;
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_Y:
      st = n >= 1 ? gtext_typed_translate_new(a, px0, v[0], NULL, &made) : GTEXT_CSS_E_INVALID;
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_Z:
      st = n >= 1 ? gtext_typed_translate_new(a, px0, px0b, v[0], &made) : GTEXT_CSS_E_INVALID;
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_3D:
      st = n >= 3 ? gtext_typed_translate_new(a, v[0], v[1], v[2], &made) : GTEXT_CSS_E_INVALID;
      break;
    case GTEXT_CSS_TRANSFORM_SCALE:
      if (n < 1) {
        st = GTEXT_CSS_E_INVALID;
        break;
      }
      nx = (GTEXT_Typed_Numberish){0, v[0]};
      ny = (GTEXT_Typed_Numberish){0, n > 1 ? v[1] : v[0]};
      st = gtext_typed_scale_new(a, &nx, &ny, NULL, &made);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_X:
      if (n < 1) {
        st = GTEXT_CSS_E_INVALID;
        break;
      }
      nx = (GTEXT_Typed_Numberish){0, v[0]};
      ny = (GTEXT_Typed_Numberish){0, one};
      st = gtext_typed_scale_new(a, &nx, &ny, NULL, &made);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_Y:
      if (n < 1) {
        st = GTEXT_CSS_E_INVALID;
        break;
      }
      nx = (GTEXT_Typed_Numberish){0, one};
      ny = (GTEXT_Typed_Numberish){0, v[0]};
      st = gtext_typed_scale_new(a, &nx, &ny, NULL, &made);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_Z:
      if (n < 1) {
        st = GTEXT_CSS_E_INVALID;
        break;
      }
      nx = (GTEXT_Typed_Numberish){0, one};
      ny = (GTEXT_Typed_Numberish){0, one2};
      nz = (GTEXT_Typed_Numberish){0, v[0]};
      st = gtext_typed_scale_new(a, &nx, &ny, &nz, &made);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_3D:
      if (n < 3) {
        st = GTEXT_CSS_E_INVALID;
        break;
      }
      nx = (GTEXT_Typed_Numberish){0, v[0]};
      ny = (GTEXT_Typed_Numberish){0, v[1]};
      nz = (GTEXT_Typed_Numberish){0, v[2]};
      st = gtext_typed_scale_new(a, &nx, &ny, &nz, &made);
      break;
    case GTEXT_CSS_TRANSFORM_ROTATE:
      st = n >= 1 ? gtext_typed_rotate_new(a, v[0], &made) : GTEXT_CSS_E_INVALID;
      break;
    case GTEXT_CSS_TRANSFORM_ROTATE_3D:
      if (n < 4) {
        st = GTEXT_CSS_E_INVALID;
        break;
      }
      nx = (GTEXT_Typed_Numberish){0, v[0]};
      ny = (GTEXT_Typed_Numberish){0, v[1]};
      nz = (GTEXT_Typed_Numberish){0, v[2]};
      st = gtext_typed_rotate3d_new(a, &nx, &ny, &nz, v[3], &made);
      break;
    case GTEXT_CSS_TRANSFORM_ROTATE_X:
    case GTEXT_CSS_TRANSFORM_ROTATE_Y:
    case GTEXT_CSS_TRANSFORM_ROTATE_Z: {
      if (n < 1) {
        st = GTEXT_CSS_E_INVALID;
        break;
      }
      /* the axis of rotateX(), rotateY() and rotateZ() are the implicit ones; the function is 3D */
      nx = (GTEXT_Typed_Numberish){f->op == GTEXT_CSS_TRANSFORM_ROTATE_X ? 1.0 : 0.0, NULL};
      ny = (GTEXT_Typed_Numberish){f->op == GTEXT_CSS_TRANSFORM_ROTATE_Y ? 1.0 : 0.0, NULL};
      nz = (GTEXT_Typed_Numberish){f->op == GTEXT_CSS_TRANSFORM_ROTATE_Z ? 1.0 : 0.0, NULL};
      st = gtext_typed_rotate3d_new(a, &nx, &ny, &nz, v[0], &made);
      break;
    }
    case GTEXT_CSS_TRANSFORM_SKEW:
      st = n >= 1 ? gtext_typed_skew_new(a, GTEXT_TYPED_SKEW, v[0], n > 1 ? v[1] : deg0, &made) : GTEXT_CSS_E_INVALID;
      break;
    case GTEXT_CSS_TRANSFORM_SKEW_X:
      st = n >= 1 ? gtext_typed_skew_new(a, GTEXT_TYPED_SKEWX, v[0], NULL, &made) : GTEXT_CSS_E_INVALID;
      break;
    case GTEXT_CSS_TRANSFORM_SKEW_Y:
      st = n >= 1 ? gtext_typed_skew_new(a, GTEXT_TYPED_SKEWY, v[0], NULL, &made) : GTEXT_CSS_E_INVALID;
      break;
    case GTEXT_CSS_TRANSFORM_PERSPECTIVE:
      st = n >= 1 ? gtext_typed_perspective_new(a, v[0], &made) : GTEXT_CSS_E_INVALID;
      break;
    default:
      st = GTEXT_CSS_E_INVALID;
      break;
    }
  }
  for (size_t i = 0; i < n; i++) {
    gtext_typed_release(v[i]);
  }
  gtext_typed_release(px0);
  gtext_typed_release(px0b);
  gtext_typed_release(deg0);
  gtext_typed_release(one);
  gtext_typed_release(one2);
  if (st == GTEXT_CSS_OK) {
    made->from_cssom = true;
    *out = made;
  }
  return st;
}

/// "reify a <transform-list>": a transform value of the components of the functions; GTEXT_CSS_E_INVALID (not reified: the caller takes the value as a plain CSSStyleValue) for a value that is not a list
/// of transform functions the readers understand, such as one with a calculation that needs the element.
static GTEXT_CSS_Status transform_list(const GTEXT_Allocator * a, const GTEXT_CSS_Value * root, bool computed, GTEXT_Typed_Value ** out) {
  if (is_keyword(root)) {
    return ident_value(a, root, out);   /* `none`: "reify an identifier" */
  }
  const GTEXT_CSS_Value * items = root;
  size_t count = 1;
  if (root->kind == GTEXT_CSS_VAL_LIST) {
    items = root->children;
    count = root->child_count;
  }
  if (count == 0) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Value ** parts = gtext_allocator_calloc(a, count, sizeof *parts);
  if (!parts) {
    return GTEXT_CSS_E_OOM;
  }
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  for (size_t i = 0; i < count && st == GTEXT_CSS_OK; i++) {
    GTEXT_CSS_Transform_Function f;
    bool valid = false;
    st = gtext_css_transform_function_from_value(&items[i], a, &valid, &f);
    if (st == GTEXT_CSS_OK && !valid) {
      st = GTEXT_CSS_E_INVALID;
    }
    if (st == GTEXT_CSS_OK) {
      st = transform_function(a, &f, computed, &parts[i]);
    }
  }
  if (st == GTEXT_CSS_OK) {
    st = gtext_typed_transform_new(a, parts, count, out);
  }
  for (size_t i = 0; i < count; i++) {
    gtext_typed_release(parts[i]);
  }
  gtext_allocator_free(a, parts);
  return st;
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
  if (property_length == 9 && memcmp(property, "transform", 9) == 0) {
    /* the draft's rule for the property is the general one: "reify a <transform-list>" (the pinned transformvalue-normalization.tentative.html); a list it cannot reify is a CSSStyleValue */
    const GTEXT_CSS_Status st = transform_list(a, root, computed, out);
    if (st != GTEXT_CSS_E_INVALID && st != GTEXT_CSS_E_TYPE_ERROR && st != GTEXT_CSS_E_SYNTAX) {
      return st;
    }
    return style_value(a, property, property_length, root, out);
  }
  /* `currentcolor` is a keyword (an identifier), not a color, as the rules of the color properties read it */
  GTEXT_CSS_Value current;
  if (root->kind == GTEXT_CSS_VAL_COLOR && root->color && root->color->kind == GTEXT_CSS_COLOR_KEYWORD && root->color->keyword == GTEXT_CSS_COLOR_KW_CURRENTCOLOR) {
    current = *root;
    current.kind = GTEXT_CSS_VAL_KEYWORD;
    root = &current;
  }
  if (property_length == 15 && memcmp(property, "background-size", 15) == 0 && root->kind == GTEXT_CSS_VAL_LIST && root->separator == GTEXT_CSS_SEP_SPACE && root->child_count == 2 &&
      is_keyword(&root->children[1]) && text_is(&root->children[1], "auto") && !is_keyword(&root->children[0])) {
    root = &root->children[0];   /* `<bg-size>` of one length is that length with a height of `auto`: the length is the value (the pinned background-size.html, and Chromium) */
  }
  if (property_length == 16 && memcmp(property, "font-size-adjust", 16) == 0 && root->kind == GTEXT_CSS_VAL_LIST && root->child_count == 2 && is_keyword(&root->children[0]) &&
      text_is(&root->children[0], "ex-height")) {
    root = &root->children[1];   /* `ex-height`, the metric of a value that names none, is not written: `ex-height 0.5` is the number 0.5 */
  }
  const typed_property_rule * rule = find_rule(property, property_length);
  if (!rule) {
    /* a property the draft's list does not have (it is older than the properties of the pinned tests: accent-color, column-count, hyphens ...): "reify an identifier" for a keyword and "reify a
       numeric value" for a number, a percentage or a dimension, as the draft's rules for the properties it does list do for those values; anything else is "not simple enough": a CSSStyleValue.
       (A shorthand is a CSSStyleValue before it gets here: its value is made of the values of its longhands.) */
    if (is_keyword(root) || root->kind == GTEXT_CSS_VAL_CUSTOM_IDENT || root->kind == GTEXT_CSS_VAL_DASHED_IDENT) {
      return ident_value(a, root, out);
    }
    if (root->kind == GTEXT_CSS_VAL_LIST && root->child_count == 2 && is_keyword(&root->children[0]) && is_keyword(&root->children[1]) &&
        root->children[0].text.length == root->children[1].text.length && memcmp(root->children[0].text.data, root->children[1].text.data, root->children[0].text.length) == 0) {
      /* the same keyword written for both of two (`auto auto`, what a property of a pair of values holds for `auto`): "reify an identifier from the keyword", as the draft says for its own repeated keywords */
      return ident_value(a, &root->children[0], out);
    }
    if (is_numeric(root)) {
      const GTEXT_CSS_Status st = numeric_value(a, root, computed, out);
      if (st != GTEXT_CSS_E_SYNTAX) {
        return st;
      }
    }
    if (root->kind == GTEXT_CSS_VAL_URL || (root->kind == GTEXT_CSS_VAL_FUNCTION && is_image_function(root))) {
      return image_value(a, root, out);   /* an <image> is "reify an image": opaque */
    }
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
        return ident_value(a, root, out);
      }
      if (step->test == TYPED_TEST_SINGLE_OR_REPEATED_KEYWORD && root->kind == GTEXT_CSS_VAL_LIST && root->child_count == 2 && is_keyword(&root->children[0])) {
        return gtext_typed_keyword_new(a, root->children[0].text.data, root->children[0].text.length, out);   /* the draft: "the same keyword repeated twice" reifies an identifier from the keyword */
      }
      return style_value(a, property, property_length, root, out);   /* what an identifier cannot be: "reified as a CSSStyleValue" */
    case TYPED_ACTION_IDENT_LITERAL:
      return gtext_typed_keyword_new(a, step->action_arg, strlen(step->action_arg), out);
    case TYPED_ACTION_NUMERIC:
      if (is_numeric(root)) {
        const GTEXT_CSS_Status st = numeric_value(a, root, computed, out);
        if (st != GTEXT_CSS_E_SYNTAX) {
          return st;
        }
        /* a calculation the objects cannot hold (a function the math values have no class for): "reified as a CSSStyleValue" */
      }
      else if (is_keyword(root) || root->kind == GTEXT_CSS_VAL_CUSTOM_IDENT) {
        /* a keyword where the rule says "reify a numeric value": the draft's list gives a run of properties one body in the order of the list (mix-blend-mode, object-fit, offset-rotate ... share the
           body of opacity), which is no rule for a keyword; a keyword is an identifier, as it is for a property the list does not have (the pinned properties/ pages say so) */
        return ident_value(a, root, out);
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
