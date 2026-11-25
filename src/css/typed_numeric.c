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
 * CSS Typed OM, the keyword and numeric values (css_typed.h): the objects, the type algebra ("create a type", "add two types", "multiply two types"), the sum values that `to()` and `toSum()`
 * read, the arithmetic of CSSNumericValue and the serialization of the numeric classes. The numbering of the steps in the comments is the pinned draft's.
 */

#include <stdlib.h>
#include <string.h>

#include <ghoti.io/math/decimal.h>
#include <ghoti.io/text/css/css_math.h>
#include <ghoti.io/text/css/css_parse.h>
#include <ghoti.io/text/css/css_typed.h>
#include <ghoti.io/text/css/css_value.h>

#include "css_internal.h"
#include "css_shorthand_internal.h"
#include "typed_internal.h"

/* ---- names ---------------------------------------------------------------------------------------------------------------------------------------- */

const char * gtext_typed_error_name(GTEXT_CSS_Status status) {
  switch (status) {
  case GTEXT_CSS_E_TYPE_ERROR: return "TypeError";
  case GTEXT_CSS_E_RANGE_ERROR: return "RangeError";
  case GTEXT_CSS_E_SYNTAX: return "SyntaxError";
  default: return NULL;
  }
}

static const char * const kind_operators[] = {NULL, NULL, "sum", "product", "negate", "invert", "min", "max", "clamp"};

static bool is_math_kind(GTEXT_Typed_Kind k) {
  return k >= GTEXT_TYPED_SUM && k <= GTEXT_TYPED_CLAMP;
}

/* ---- objects -------------------------------------------------------------------------------------------------------------------------------------- */

GTEXT_Typed_Value * typed_node_new(const GTEXT_Allocator * allocator, GTEXT_Typed_Kind kind) {
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  GTEXT_Typed_Value * v = gtext_allocator_calloc(a, 1, sizeof *v);
  if (!v) {
    return NULL;
  }
  v->alloc = *a;
  v->refs = 1;
  v->kind = kind;
  v->depth = 1;
  return v;
}

GTEXT_Typed_Value * gtext_typed_retain(GTEXT_Typed_Value * value) {
  if (value) {
    value->refs++;
  }
  return value;
}

void gtext_typed_release(GTEXT_Typed_Value * value) {
  if (!value || --value->refs) {
    return;
  }
  for (size_t i = 0; i < value->count; i++) {
    gtext_typed_release(value->items[i]);
  }
  GTEXT_Allocator a = value->alloc;
  gtext_allocator_free(&a, value->items);
  gtext_allocator_free(&a, value->text);
  gtext_allocator_free(&a, value->property);
  gtext_allocator_free(&a, value->matrix);
  gtext_allocator_free(&a, value);
}

GTEXT_Typed_Kind gtext_typed_kind(const GTEXT_Typed_Value * value) {
  return value ? value->kind : GTEXT_TYPED_KEYWORD;
}

bool gtext_typed_is_numeric(const GTEXT_Typed_Value * value) {
  return value && (value->kind == GTEXT_TYPED_UNIT || is_math_kind(value->kind));
}

GTEXT_CSS_Status gtext_typed_keyword_new(const GTEXT_Allocator * allocator, const char * text, size_t length, GTEXT_Typed_Value ** out) {
  if (!out || (!text && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  if (length == 0) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  GTEXT_Typed_Value * v = typed_node_new(allocator, GTEXT_TYPED_KEYWORD);
  if (!v) {
    return GTEXT_CSS_E_OOM;
  }
  v->text = gtext_allocator_malloc(&v->alloc, length + 1);
  if (!v->text) {
    gtext_typed_release(v);
    return GTEXT_CSS_E_OOM;
  }
  memcpy(v->text, text, length);
  v->text[length] = '\0';
  v->text_length = length;
  *out = v;
  return GTEXT_CSS_OK;
}

const char * gtext_typed_keyword_value(const GTEXT_Typed_Value * value, size_t * length) {
  if (!value || value->kind != GTEXT_TYPED_KEYWORD) {
    return NULL;
  }
  if (length) {
    *length = value->text_length;
  }
  return value->text;
}

GTEXT_CSS_Status gtext_typed_keyword_set_value(GTEXT_Typed_Value * value, const char * text, size_t length) {
  if (!value || value->kind != GTEXT_TYPED_KEYWORD || (!text && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  if (length == 0) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  char * copy = gtext_allocator_malloc(&value->alloc, length + 1);
  if (!copy) {
    return GTEXT_CSS_E_OOM;
  }
  memcpy(copy, text, length);
  copy[length] = '\0';
  gtext_allocator_free(&value->alloc, value->text);
  value->text = copy;
  value->text_length = length;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_style_new(const GTEXT_Allocator * allocator, const char * property, size_t property_length, const char * text, size_t length, GTEXT_Typed_Value ** out) {
  if (!out || (!property && property_length) || (!text && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Value * v = typed_node_new(allocator, GTEXT_TYPED_STYLE);
  if (!v) {
    return GTEXT_CSS_E_OOM;
  }
  v->text = gtext_allocator_malloc(&v->alloc, length + 1);
  v->property = gtext_allocator_malloc(&v->alloc, property_length + 1);
  if (!v->text || !v->property) {
    gtext_typed_release(v);
    return GTEXT_CSS_E_OOM;
  }
  memcpy(v->text, text, length);
  v->text[length] = '\0';
  v->text_length = length;
  memcpy(v->property, property, property_length);
  v->property[property_length] = '\0';
  *out = v;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_image_new(const GTEXT_Allocator * allocator, const char * text, size_t length, GTEXT_Typed_Value ** out) {
  if (!out || (!text && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Value * v = typed_node_new(allocator, GTEXT_TYPED_IMAGE);
  if (!v) {
    return GTEXT_CSS_E_OOM;
  }
  v->text = gtext_allocator_malloc(&v->alloc, length + 1);
  if (!v->text) {
    gtext_typed_release(v);
    return GTEXT_CSS_E_OOM;
  }
  if (length) {
    memcpy(v->text, text, length);
  }
  v->text[length] = '\0';
  v->text_length = length;
  *out = v;
  return GTEXT_CSS_OK;
}

const char * gtext_typed_style_property(const GTEXT_Typed_Value * value) {
  return value && value->kind == GTEXT_TYPED_STYLE ? value->property : NULL;
}

/* ---- units and types ------------------------------------------------------------------------------------------------------------------------------ */

/// The base type of a unit in the draft's sense, or -1: a number is no base type (its type is the empty map) and `percent` is the base type percent. `number` is reported as -2.
static int unit_base(const char * name) {
  if (strcmp(name, "number") == 0) {
    return -2;
  }
  if (strcmp(name, "percent") == 0) {
    return GTEXT_TYPED_BASE_PERCENT;
  }
  const GTEXT_CSS_Unit u = gtext_css_unit_lookup(name, strlen(name));
  switch (gtext_css_unit_type(u)) {
  case GTEXT_CSS_UNIT_TYPE_LENGTH: return GTEXT_TYPED_BASE_LENGTH;
  case GTEXT_CSS_UNIT_TYPE_ANGLE: return GTEXT_TYPED_BASE_ANGLE;
  case GTEXT_CSS_UNIT_TYPE_TIME: return GTEXT_TYPED_BASE_TIME;
  case GTEXT_CSS_UNIT_TYPE_FREQUENCY: return GTEXT_TYPED_BASE_FREQUENCY;
  case GTEXT_CSS_UNIT_TYPE_RESOLUTION: return GTEXT_TYPED_BASE_RESOLUTION;
  case GTEXT_CSS_UNIT_TYPE_FLEX: return GTEXT_TYPED_BASE_FLEX;
  default: return -1;
  }
}

/// A unit as the draft keeps it: the name in lower case when it has a base type (or is `number`), false when it has none.
static bool unit_normalize(const char * text, size_t length, char out[TYPED_UNIT_BYTES]) {
  if (!text || length == 0 || length >= TYPED_UNIT_BYTES) {
    return false;
  }
  for (size_t i = 0; i < length; i++) {
    const char c = text[i];
    out[i] = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
  }
  out[length] = '\0';
  return unit_base(out) != -1;
}

static void type_empty(GTEXT_Typed_Type * t) {
  memset(t, 0, sizeof *t);
  t->percent_hint = -1;
}

/// "create a type" from a unit that unit_normalize() accepted.
static void type_of_unit(const char * unit, GTEXT_Typed_Type * t) {
  type_empty(t);
  const int base = unit_base(unit);
  if (base >= 0) {
    t->power[base] = 1;
  }
}

/// "apply the percent hint" `hint` to a type without one.
static void apply_hint(GTEXT_Typed_Type * t, int hint) {
  t->percent_hint = hint;
  if (hint != GTEXT_TYPED_BASE_PERCENT && t->power[GTEXT_TYPED_BASE_PERCENT] != 0) {
    t->power[hint] += t->power[GTEXT_TYPED_BASE_PERCENT];
    t->power[GTEXT_TYPED_BASE_PERCENT] = 0;
  }
}

/// Whether every non-zero entry of `a` is in `b` with the same value, and the other way round.
static bool same_powers(const GTEXT_Typed_Type * a, const GTEXT_Typed_Type * b) {
  for (int i = 0; i < GTEXT_TYPED_BASE_COUNT; i++) {
    if (a->power[i] != b->power[i]) {
      return false;
    }
  }
  return true;
}

/// "add two types": false for failure.
static bool type_add(const GTEXT_Typed_Type * t1, const GTEXT_Typed_Type * t2, GTEXT_Typed_Type * out) {
  GTEXT_Typed_Type a = *t1, b = *t2;
  if (a.percent_hint >= 0 && b.percent_hint >= 0 && a.percent_hint != b.percent_hint) {
    return false;
  }
  if (a.percent_hint >= 0 && b.percent_hint < 0) {
    apply_hint(&b, a.percent_hint);
  }
  else if (b.percent_hint >= 0 && a.percent_hint < 0) {
    apply_hint(&a, b.percent_hint);
  }
  if (same_powers(&a, &b)) {
    *out = a;
    return true;
  }
  bool has_percent = a.power[GTEXT_TYPED_BASE_PERCENT] != 0 || b.power[GTEXT_TYPED_BASE_PERCENT] != 0;
  bool has_other = false;
  for (int i = 0; i < GTEXT_TYPED_BASE_PERCENT; i++) {
    if (a.power[i] != 0 || b.power[i] != 0) {
      has_other = true;
    }
  }
  if (!has_percent || !has_other) {
    return false;
  }
  for (int hint = 0; hint < GTEXT_TYPED_BASE_PERCENT; hint++) {
    GTEXT_Typed_Type x = a, y = b;
    if (x.percent_hint < 0) {
      apply_hint(&x, hint);
    }
    if (y.percent_hint < 0) {
      apply_hint(&y, hint);
    }
    if (same_powers(&x, &y)) {
      *out = x;
      out->percent_hint = hint;
      return true;
    }
  }
  return false;
}

/// "multiply two types": false for failure.
static bool type_multiply(const GTEXT_Typed_Type * t1, const GTEXT_Typed_Type * t2, GTEXT_Typed_Type * out) {
  GTEXT_Typed_Type a = *t1, b = *t2;
  if (a.percent_hint >= 0 && b.percent_hint >= 0 && a.percent_hint != b.percent_hint) {
    return false;
  }
  if (a.percent_hint >= 0 && b.percent_hint < 0) {
    apply_hint(&b, a.percent_hint);
  }
  else if (b.percent_hint >= 0 && a.percent_hint < 0) {
    apply_hint(&a, b.percent_hint);
  }
  for (int i = 0; i < GTEXT_TYPED_BASE_COUNT; i++) {
    out->power[i] = a.power[i] + b.power[i];
  }
  out->percent_hint = a.percent_hint;
  return true;
}

static void type_invert(const GTEXT_Typed_Type * t, GTEXT_Typed_Type * out) {
  for (int i = 0; i < GTEXT_TYPED_BASE_COUNT; i++) {
    out->power[i] = -t->power[i];
  }
  out->percent_hint = t->percent_hint;
}

/// The type of a value; false for failure (a math value whose operands cannot be combined).
static bool type_of(const GTEXT_Typed_Value * v, GTEXT_Typed_Type * t) {
  switch (v->kind) {
  case GTEXT_TYPED_UNIT:
    type_of_unit(v->unit, t);
    return true;
  case GTEXT_TYPED_NEGATE:
    return type_of(v->items[0], t);
  case GTEXT_TYPED_INVERT: {
    GTEXT_Typed_Type inner;
    if (!type_of(v->items[0], &inner)) {
      return false;
    }
    type_invert(&inner, t);
    return true;
  }
  case GTEXT_TYPED_PRODUCT:
  case GTEXT_TYPED_SUM:
  case GTEXT_TYPED_MIN:
  case GTEXT_TYPED_MAX:
  case GTEXT_TYPED_CLAMP: {
    GTEXT_Typed_Type acc;
    if (!type_of(v->items[0], &acc)) {
      return false;
    }
    for (size_t i = 1; i < v->count; i++) {
      GTEXT_Typed_Type next, combined;
      if (!type_of(v->items[i], &next)) {
        return false;
      }
      if (!(v->kind == GTEXT_TYPED_PRODUCT ? type_multiply(&acc, &next, &combined) : type_add(&acc, &next, &combined))) {
        return false;
      }
      acc = combined;
    }
    *t = acc;
    return true;
  }
  default:
    return false;
  }
}

GTEXT_CSS_Status gtext_typed_numeric_type(const GTEXT_Typed_Value * self, GTEXT_Typed_Type * out) {
  if (!self || !out || !gtext_typed_is_numeric(self)) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Type t;
  if (!type_of(self, &t)) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  *out = t;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_numeric_matches(const GTEXT_Typed_Value * value, GTEXT_Typed_Base base, bool percentages, bool * out) {
  if (!value || !out || !gtext_typed_is_numeric(value) || (base > GTEXT_TYPED_BASE_COUNT)) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Type t;
  if (!type_of(value, &t)) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  /* "A type matches <length> if its only non-zero entry is length: 1", likewise for the other bases and `<percentage>`; `<number>` has none */
  bool only = true;
  for (int i = 0; i < GTEXT_TYPED_BASE_COUNT; i++) {
    const int want = (int)base == i ? 1 : 0;
    if (t.power[i] != want) {
      only = false;
    }
  }
  bool hint;
  if (base == GTEXT_TYPED_BASE_PERCENT) {
    hint = t.percent_hint == -1 || t.percent_hint == GTEXT_TYPED_BASE_PERCENT;
  }
  else if (base == GTEXT_TYPED_BASE_COUNT) {
    hint = t.percent_hint == -1 || (percentages && t.percent_hint == GTEXT_TYPED_BASE_PERCENT);
  }
  else {
    hint = t.percent_hint == -1 || (percentages && t.percent_hint == (int32_t)base);
  }
  *out = only && hint;
  return GTEXT_CSS_OK;
}

/* ---- unit values and math values ------------------------------------------------------------------------------------------------------------------ */

GTEXT_CSS_Status gtext_typed_unit_new(const GTEXT_Allocator * allocator, double number, const char * unit, size_t length, GTEXT_Typed_Value ** out) {
  if (!out || (!unit && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  char name[TYPED_UNIT_BYTES];
  if (!unit_normalize(unit, length, name)) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  GTEXT_Typed_Value * v = typed_node_new(allocator, GTEXT_TYPED_UNIT);
  if (!v) {
    return GTEXT_CSS_E_OOM;
  }
  v->number = number;
  memcpy(v->unit, name, strlen(name) + 1);
  *out = v;
  return GTEXT_CSS_OK;
}

double gtext_typed_unit_value(const GTEXT_Typed_Value * value) {
  return value && value->kind == GTEXT_TYPED_UNIT ? value->number : 0.0;
}

GTEXT_CSS_Status gtext_typed_unit_set_value(GTEXT_Typed_Value * value, double number) {
  if (!value || value->kind != GTEXT_TYPED_UNIT) {
    return GTEXT_CSS_E_INVALID;
  }
  value->number = number;
  return GTEXT_CSS_OK;
}

const char * gtext_typed_unit_name(const GTEXT_Typed_Value * value) {
  return value && value->kind == GTEXT_TYPED_UNIT ? value->unit : NULL;
}

const char * gtext_typed_math_operator(const GTEXT_Typed_Value * value) {
  return value && is_math_kind(value->kind) ? kind_operators[value->kind] : NULL;
}

size_t gtext_typed_math_count(const GTEXT_Typed_Value * value) {
  return value && is_math_kind(value->kind) ? value->count : 0;
}

GTEXT_Typed_Value * gtext_typed_math_at(const GTEXT_Typed_Value * value, size_t index) {
  return value && is_math_kind(value->kind) && index < value->count ? value->items[index] : NULL;
}

/// A math value of `kind` over the operands (retained, not copied from `items` unless `take` is false: with `take`, the array is the new value's own and its counts are taken over).
static GTEXT_CSS_Status math_make(const GTEXT_Allocator * allocator, GTEXT_Typed_Kind kind, GTEXT_Typed_Value ** items, size_t count, bool take, GTEXT_Typed_Value ** out) {
  size_t depth = 1;
  for (size_t i = 0; i < count; i++) {
    if (items[i]->depth + 1 > depth) {
      depth = items[i]->depth + 1;
    }
  }
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  if (depth > TYPED_MAX_DEPTH) {
    st = GTEXT_CSS_E_LIMIT_MATH_NODES;
  }
  GTEXT_Typed_Value * v = st == GTEXT_CSS_OK ? typed_node_new(allocator, kind) : NULL;
  if (st == GTEXT_CSS_OK && !v) {
    st = GTEXT_CSS_E_OOM;
  }
  if (st == GTEXT_CSS_OK) {
    if (take) {
      v->items = items;
    }
    else {
      v->items = gtext_allocator_malloc(&v->alloc, (count ? count : 1) * sizeof *v->items);
      if (!v->items) {
        gtext_typed_release(v);
        return GTEXT_CSS_E_OOM;
      }
      for (size_t i = 0; i < count; i++) {
        v->items[i] = gtext_typed_retain(items[i]);
      }
    }
    v->count = count;
    v->depth = depth;
    *out = v;
    return GTEXT_CSS_OK;
  }
  if (take) {
    for (size_t i = 0; i < count; i++) {
      gtext_typed_release(items[i]);
    }
    GTEXT_Allocator a = allocator ? *allocator : *gtext_allocator_default();
    gtext_allocator_free(&a, items);
  }
  return st;
}

/// "rectify a numberish value": a retained numeric value (a number is a unit value `number`).
GTEXT_CSS_Status typed_rectify(const GTEXT_Allocator * allocator, const GTEXT_Typed_Numberish * n, GTEXT_Typed_Value ** out) {
  if (n->value) {
    if (!gtext_typed_is_numeric(n->value)) {
      return GTEXT_CSS_E_TYPE_ERROR;
    }
    *out = gtext_typed_retain(n->value);
    return GTEXT_CSS_OK;
  }
  return gtext_typed_unit_new(allocator, n->number, "number", 6, out);
}

/// The values of the arguments, rectified, into a new array with room for `extra` more in front (the caller fills them); NULL and a status on failure.
static GTEXT_CSS_Status rectify_all(const GTEXT_Allocator * allocator, const GTEXT_Typed_Numberish * args, size_t count, size_t extra, GTEXT_Typed_Value *** out) {
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  if (count > TYPED_MAX_TERMS || extra > TYPED_MAX_TERMS) {
    return GTEXT_CSS_E_LIMIT_MATH_NODES;
  }
  GTEXT_Typed_Value ** arr = gtext_allocator_calloc(a, extra + count + 1, sizeof *arr);
  if (!arr) {
    return GTEXT_CSS_E_OOM;
  }
  for (size_t i = 0; i < count; i++) {
    const GTEXT_CSS_Status st = typed_rectify(a, &args[i], &arr[extra + i]);
    if (st != GTEXT_CSS_OK) {
      for (size_t k = 0; k < extra + count; k++) {
        gtext_typed_release(arr[k]);
      }
      gtext_allocator_free(a, arr);
      return st;
    }
  }
  *out = arr;
  return GTEXT_CSS_OK;
}

static void free_array(const GTEXT_Allocator * allocator, GTEXT_Typed_Value ** arr, size_t count) {
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  for (size_t i = 0; i < count; i++) {
    gtext_typed_release(arr[i]);
  }
  gtext_allocator_free(a, arr);
}

/// Whether the types of all the values add (or multiply); false for failure.
static bool types_combine(GTEXT_Typed_Value ** items, size_t count, bool multiply) {
  GTEXT_Typed_Type acc;
  if (!type_of(items[0], &acc)) {
    return false;
  }
  for (size_t i = 1; i < count; i++) {
    GTEXT_Typed_Type next, combined;
    if (!type_of(items[i], &next) || !(multiply ? type_multiply(&acc, &next, &combined) : type_add(&acc, &next, &combined))) {
      return false;
    }
    acc = combined;
  }
  return true;
}

GTEXT_CSS_Status gtext_typed_math_new(const GTEXT_Allocator * allocator, GTEXT_Typed_Kind kind, const GTEXT_Typed_Numberish * args, size_t count, GTEXT_Typed_Value ** out) {
  if (!out || (!args && count)) {
    return GTEXT_CSS_E_INVALID;
  }
  const bool list = kind == GTEXT_TYPED_SUM || kind == GTEXT_TYPED_PRODUCT || kind == GTEXT_TYPED_MIN || kind == GTEXT_TYPED_MAX;
  if (!list && kind != GTEXT_TYPED_NEGATE && kind != GTEXT_TYPED_INVERT && kind != GTEXT_TYPED_CLAMP) {
    return GTEXT_CSS_E_INVALID;
  }
  if ((kind == GTEXT_TYPED_NEGATE || kind == GTEXT_TYPED_INVERT) && count != 1) {
    return GTEXT_CSS_E_INVALID;
  }
  if (kind == GTEXT_TYPED_CLAMP && count != 3) {
    return GTEXT_CSS_E_INVALID;
  }
  if (list && count == 0) {
    return GTEXT_CSS_E_SYNTAX;
  }
  GTEXT_Typed_Value ** items = NULL;
  GTEXT_CSS_Status st = rectify_all(allocator, args, count, 0, &items);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if ((list || kind == GTEXT_TYPED_CLAMP) && !types_combine(items, count, kind == GTEXT_TYPED_PRODUCT)) {
    free_array(allocator, items, count);
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  return math_make(allocator, kind, items, count, true, out);
}

/* ---- sum values ----------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  char unit[TYPED_UNIT_BYTES];
  int32_t power;
} term_unit;

typedef struct {
  double value;
  term_unit units[TYPED_MAX_UNITS];
  size_t nunits;
} term;

typedef struct {
  term * terms;
  size_t count, cap;
  const GTEXT_Allocator * alloc;
} sum;

typedef enum { SUM_OK = 0, SUM_FAIL, SUM_OOM } sum_status;

static void sum_free(sum * s) {
  gtext_allocator_free(s->alloc, s->terms);
  s->terms = NULL;
  s->count = s->cap = 0;
}

static sum_status sum_push(sum * s, const term * t) {
  if (s->count >= TYPED_MAX_TERMS) {
    return SUM_FAIL;
  }
  if (s->count == s->cap) {
    const size_t cap = s->cap ? s->cap * 2 : 4;
    term * grown = gtext_allocator_realloc(s->alloc, s->terms, cap * sizeof *grown);
    if (!grown) {
      return SUM_OOM;
    }
    s->terms = grown;
    s->cap = cap;
  }
  s->terms[s->count++] = *t;
  return SUM_OK;
}

static bool maps_equal(const term * a, const term * b) {
  if (a->nunits != b->nunits) {
    return false;
  }
  for (size_t i = 0; i < a->nunits; i++) {
    bool found = false;
    for (size_t k = 0; k < b->nunits; k++) {
      if (strcmp(a->units[i].unit, b->units[k].unit) == 0) {
        found = a->units[i].power == b->units[k].power;
        break;
      }
    }
    if (!found) {
      return false;
    }
  }
  return true;
}

/// A unit's canonical unit name and the value in it, for a unit with a fixed ratio.
static void to_canonical(const char * unit, double * value, char canonical[TYPED_UNIT_BYTES]) {
  memcpy(canonical, unit, strlen(unit) + 1);
  const GTEXT_CSS_Unit u = gtext_css_unit_lookup(unit, strlen(unit));
  if (u == GTEXT_CSS_UNIT_NONE || !gtext_css_unit_is_absolute(u)) {
    return;
  }
  const GTEXT_CSS_Unit c = gtext_css_unit_canonical(u);
  double v = 0;
  if (c != GTEXT_CSS_UNIT_NONE && gtext_css_unit_to_canonical(u, *value, &v)) {
    *value = v;
    const char * name = gtext_css_unit_name(c);
    size_t n = strlen(name);
    for (size_t i = 0; i < n && i < TYPED_UNIT_BYTES - 1; i++) {
      canonical[i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
    }
    canonical[n < TYPED_UNIT_BYTES - 1 ? n : TYPED_UNIT_BYTES - 1] = '\0';
  }
}

static void term_normalize_zero(term * t) {
  size_t o = 0;
  for (size_t i = 0; i < t->nunits; i++) {
    if (t->units[i].power != 0) {
      t->units[o++] = t->units[i];
    }
  }
  t->nunits = o;
}

/// The sum value of a value ("create a sum value").
static sum_status sum_of(const GTEXT_Typed_Value * v, sum * out) {
  out->terms = NULL;
  out->count = out->cap = 0;
  out->alloc = &v->alloc;
  sum_status st = SUM_OK;
  switch (v->kind) {
  case GTEXT_TYPED_UNIT: {
    term t;
    memset(&t, 0, sizeof t);
    t.value = v->number;
    char unit[TYPED_UNIT_BYTES];
    to_canonical(v->unit, &t.value, unit);
    if (strcmp(unit, "number") != 0) {
      memcpy(t.units[0].unit, unit, strlen(unit) + 1);
      t.units[0].power = 1;
      t.nunits = 1;
    }
    return sum_push(out, &t);
  }
  case GTEXT_TYPED_SUM: {
    for (size_t i = 0; i < v->count && st == SUM_OK; i++) {
      sum sub;
      st = sum_of(v->items[i], &sub);
      if (st != SUM_OK) {
        break;
      }
      for (size_t k = 0; k < sub.count && st == SUM_OK; k++) {
        bool merged = false;
        for (size_t m = 0; m < out->count; m++) {
          if (maps_equal(&out->terms[m], &sub.terms[k])) {
            out->terms[m].value += sub.terms[k].value;
            merged = true;
            break;
          }
        }
        if (!merged) {
          st = sum_push(out, &sub.terms[k]);
        }
      }
      sum_free(&sub);
    }
    if (st == SUM_OK) {
      /* the types of the terms have to add */
      GTEXT_Typed_Type acc;
      bool first = true;
      for (size_t i = 0; i < out->count && st == SUM_OK; i++) {
        GTEXT_Typed_Type t;
        type_empty(&t);
        for (size_t k = 0; k < out->terms[i].nunits; k++) {
          const int base = unit_base(out->terms[i].units[k].unit);
          if (base >= 0) {
            t.power[base] += out->terms[i].units[k].power;
          }
        }
        if (first) {
          acc = t;
          first = false;
        }
        else {
          GTEXT_Typed_Type combined;
          if (!type_add(&acc, &t, &combined)) {
            st = SUM_FAIL;
          }
          acc = combined;
        }
      }
    }
    break;
  }
  case GTEXT_TYPED_NEGATE:
    st = sum_of(v->items[0], out);
    for (size_t i = 0; st == SUM_OK && i < out->count; i++) {
      out->terms[i].value = -out->terms[i].value;
    }
    return st;
  case GTEXT_TYPED_PRODUCT: {
    term one;
    memset(&one, 0, sizeof one);
    one.value = 1;
    st = sum_push(out, &one);
    for (size_t i = 0; i < v->count && st == SUM_OK; i++) {
      sum next;
      st = sum_of(v->items[i], &next);
      if (st != SUM_OK) {
        break;
      }
      sum temp = {NULL, 0, 0, out->alloc};
      for (size_t a = 0; a < out->count && st == SUM_OK; a++) {
        for (size_t b = 0; b < next.count && st == SUM_OK; b++) {
          term t = out->terms[a];
          t.value = out->terms[a].value * next.terms[b].value;
          for (size_t k = 0; k < next.terms[b].nunits && st == SUM_OK; k++) {
            bool found = false;
            for (size_t m = 0; m < t.nunits; m++) {
              if (strcmp(t.units[m].unit, next.terms[b].units[k].unit) == 0) {
                t.units[m].power += next.terms[b].units[k].power;
                found = true;
                break;
              }
            }
            if (!found) {
              if (t.nunits >= TYPED_MAX_UNITS) {
                st = SUM_FAIL;
              }
              else {
                t.units[t.nunits++] = next.terms[b].units[k];
              }
            }
          }
          if (st == SUM_OK) {
            term_normalize_zero(&t);
            st = sum_push(&temp, &t);
          }
        }
      }
      sum_free(&next);
      sum_free(out);
      *out = temp;
    }
    break;
  }
  case GTEXT_TYPED_INVERT:
    st = sum_of(v->items[0], out);
    if (st == SUM_OK && out->count != 1) {
      st = SUM_FAIL;
    }
    if (st == SUM_OK) {
      out->terms[0].value = 1.0 / out->terms[0].value;
      for (size_t k = 0; k < out->terms[0].nunits; k++) {
        out->terms[0].units[k].power = -out->terms[0].units[k].power;
      }
    }
    break;
  case GTEXT_TYPED_MIN:
  case GTEXT_TYPED_MAX: {
    sum best = {NULL, 0, 0, out->alloc};
    bool have = false;
    for (size_t i = 0; i < v->count && st == SUM_OK; i++) {
      sum arg;
      st = sum_of(v->items[i], &arg);
      if (st != SUM_OK) {
        break;
      }
      if (arg.count != 1) {
        st = SUM_FAIL;
      }
      else if (!have) {
        st = sum_push(&best, &arg.terms[0]);
        have = st == SUM_OK;
      }
      else if (!maps_equal(&best.terms[0], &arg.terms[0])) {
        st = SUM_FAIL;
      }
      else if (v->kind == GTEXT_TYPED_MIN ? arg.terms[0].value < best.terms[0].value : arg.terms[0].value > best.terms[0].value) {
        best.terms[0] = arg.terms[0];
      }
      sum_free(&arg);
    }
    if (st == SUM_OK) {
      *out = best;
    }
    else {
      sum_free(&best);
    }
    break;
  }
  default:
    st = SUM_FAIL;
    break;
  }
  if (st != SUM_OK) {
    sum_free(out);
  }
  return st;
}

/* ---- conversion ----------------------------------------------------------------------------------------------------------------------------------- */

/// Whether two units are "compatible units": the same unit, or two units of one type with a fixed ratio.
static bool units_compatible(const char * a, const char * b) {
  if (strcmp(a, b) == 0) {
    return true;
  }
  const GTEXT_CSS_Unit ua = gtext_css_unit_lookup(a, strlen(a)), ub = gtext_css_unit_lookup(b, strlen(b));
  return ua != GTEXT_CSS_UNIT_NONE && ub != GTEXT_CSS_UNIT_NONE && gtext_css_unit_is_absolute(ua) && gtext_css_unit_is_absolute(ub) &&
      gtext_css_unit_type(ua) == gtext_css_unit_type(ub);
}

/// "convert a CSSUnitValue" to `unit`: false when the units are not compatible.
static bool convert(const char * from, double value, const char * unit, double * out) {
  if (!units_compatible(from, unit)) {
    return false;
  }
  if (strcmp(from, unit) == 0) {
    *out = value;
    return true;
  }
  double canon = 0, one = 0;
  const GTEXT_CSS_Unit uf = gtext_css_unit_lookup(from, strlen(from)), ut = gtext_css_unit_lookup(unit, strlen(unit));
  if (!gtext_css_unit_to_canonical(uf, value, &canon) || !gtext_css_unit_to_canonical(ut, 1.0, &one) || one == 0.0) {
    return false;
  }
  *out = canon / one;
  return true;
}

/// "create a CSSUnitValue from a sum value item": a new unit value, or a status (TYPE_ERROR for failure).
static GTEXT_CSS_Status unit_from_term(const GTEXT_Allocator * a, const term * t, GTEXT_Typed_Value ** out) {
  if (t->nunits > 1) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  if (t->nunits == 0) {
    return gtext_typed_unit_new(a, t->value, "number", 6, out);
  }
  if (t->units[0].power != 1) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  return gtext_typed_unit_new(a, t->value, t->units[0].unit, strlen(t->units[0].unit), out);
}

static GTEXT_CSS_Status sum_error(sum_status st) {
  return st == SUM_OOM ? GTEXT_CSS_E_OOM : GTEXT_CSS_E_TYPE_ERROR;
}

GTEXT_CSS_Status gtext_typed_numeric_to(const GTEXT_Typed_Value * self, const char * unit, size_t length, GTEXT_Typed_Value ** out) {
  if (!self || !out || !gtext_typed_is_numeric(self) || (!unit && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  char name[TYPED_UNIT_BYTES];
  if (!unit_normalize(unit, length, name)) {
    return GTEXT_CSS_E_SYNTAX;
  }
  sum s;
  const sum_status ss = sum_of(self, &s);
  if (ss != SUM_OK) {
    return sum_error(ss);
  }
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  GTEXT_Typed_Value * item = NULL;
  if (s.count != 1) {
    st = GTEXT_CSS_E_TYPE_ERROR;
  }
  else {
    st = unit_from_term(&self->alloc, &s.terms[0], &item);
  }
  sum_free(&s);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  double converted = 0;
  if (!convert(item->unit, item->number, name, &converted)) {
    gtext_typed_release(item);
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  item->number = converted;
  memcpy(item->unit, name, strlen(name) + 1);
  *out = item;
  return GTEXT_CSS_OK;
}

static int unit_cmp(const void * a, const void * b) {
  return strcmp((*(GTEXT_Typed_Value * const *)a)->unit, (*(GTEXT_Typed_Value * const *)b)->unit);
}

GTEXT_CSS_Status gtext_typed_numeric_to_sum(const GTEXT_Typed_Value * self, const char * const * units, const size_t * lengths, size_t count, GTEXT_Typed_Value ** out) {
  if (!self || !out || !gtext_typed_is_numeric(self) || (count && (!units || !lengths))) {
    return GTEXT_CSS_E_INVALID;
  }
  if (count > TYPED_MAX_TERMS) {
    return GTEXT_CSS_E_LIMIT_MATH_NODES;
  }
  char names[16][TYPED_UNIT_BYTES];
  if (count > 16) {
    return GTEXT_CSS_E_LIMIT_MATH_NODES;
  }
  for (size_t i = 0; i < count; i++) {
    if (!unit_normalize(units[i], lengths[i], names[i])) {
      return GTEXT_CSS_E_SYNTAX;
    }
  }
  sum s;
  const sum_status ss = sum_of(self, &s);
  if (ss != SUM_OK) {
    return sum_error(ss);
  }
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  GTEXT_Typed_Value ** values = gtext_allocator_calloc(&self->alloc, s.count + 1, sizeof *values);
  if (!values) {
    sum_free(&s);
    return GTEXT_CSS_E_OOM;
  }
  size_t n = 0;
  for (size_t i = 0; i < s.count && st == GTEXT_CSS_OK; i++) {
    st = unit_from_term(&self->alloc, &s.terms[i], &values[n]);
    if (st == GTEXT_CSS_OK) {
      n++;
    }
  }
  sum_free(&s);
  GTEXT_Typed_Value ** result = NULL;
  size_t nresult = 0;
  if (st == GTEXT_CSS_OK && count == 0) {
    qsort(values, n, sizeof *values, unit_cmp);
    result = values;
    nresult = n;
    values = NULL;
  }
  else if (st == GTEXT_CSS_OK) {
    result = gtext_allocator_calloc(&self->alloc, count + 1, sizeof *result);
    if (!result) {
      st = GTEXT_CSS_E_OOM;
    }
    for (size_t u = 0; st == GTEXT_CSS_OK && u < count; u++) {
      st = gtext_typed_unit_new(&self->alloc, 0, names[u], strlen(names[u]), &result[nresult]);
      if (st != GTEXT_CSS_OK) {
        break;
      }
      nresult++;
      for (size_t i = 0; i < n; i++) {
        double converted;
        if (values[i] && convert(values[i]->unit, values[i]->number, names[u], &converted)) {
          result[u]->number += converted;
          gtext_typed_release(values[i]);
          values[i] = NULL;
        }
      }
    }
    for (size_t i = 0; st == GTEXT_CSS_OK && i < n; i++) {
      if (values[i]) {
        st = GTEXT_CSS_E_TYPE_ERROR;   /* this had units that were not asked for */
      }
    }
  }
  if (values) {
    for (size_t i = 0; i < n; i++) {
      gtext_typed_release(values[i]);
    }
    gtext_allocator_free(&self->alloc, values);
  }
  if (st != GTEXT_CSS_OK) {
    if (result) {
      free_array(&self->alloc, result, nresult);
    }
    return st;
  }
  if (nresult > 1) {
    /* "Return a new CSSMathSum object whose values internal slot is set to result": a sum has the type of all its values, which the types of the units asked for (px and s) must add to */
    GTEXT_Typed_Type acc;
    bool good = type_of(result[0], &acc);
    for (size_t i = 1; good && i < nresult; i++) {
      GTEXT_Typed_Type t, sum;
      good = type_of(result[i], &t) && type_add(&acc, &t, &sum);
      acc = sum;
    }
    if (!good) {
      free_array(&self->alloc, result, nresult);
      return GTEXT_CSS_E_TYPE_ERROR;
    }
  }
  if (nresult == 0) {
    /* a sum of no terms cannot be made as a math value: CSSMathSum needs one; the sum of nothing is a zero of the first unit asked for, or a plain 0 */
    gtext_allocator_free(&self->alloc, result);
    return gtext_typed_unit_new(&self->alloc, 0, "number", 6, out);
  }
  return math_make(&self->alloc, GTEXT_TYPED_SUM, result, nresult, true, out);
}

/* ---- arithmetic ----------------------------------------------------------------------------------------------------------------------------------- */

/// "negate a CSSNumericValue"; a new retained value.
static GTEXT_CSS_Status negate(GTEXT_Typed_Value * v, GTEXT_Typed_Value ** out) {
  if (v->kind == GTEXT_TYPED_NEGATE) {
    *out = gtext_typed_retain(v->items[0]);
    return GTEXT_CSS_OK;
  }
  if (v->kind == GTEXT_TYPED_UNIT) {
    return gtext_typed_unit_new(&v->alloc, -v->number, v->unit, strlen(v->unit), out);
  }
  GTEXT_Typed_Value * items[1] = {v};
  return math_make(&v->alloc, GTEXT_TYPED_NEGATE, items, 1, false, out);
}

/// "invert a CSSNumericValue"; a new retained value.
static GTEXT_CSS_Status invert(GTEXT_Typed_Value * v, GTEXT_Typed_Value ** out) {
  if (v->kind == GTEXT_TYPED_INVERT) {
    *out = gtext_typed_retain(v->items[0]);
    return GTEXT_CSS_OK;
  }
  if (v->kind == GTEXT_TYPED_UNIT && strcmp(v->unit, "number") == 0) {
    if (v->number == 0.0) {
      return GTEXT_CSS_E_RANGE_ERROR;
    }
    return gtext_typed_unit_new(&v->alloc, 1.0 / v->number, "number", 6, out);
  }
  GTEXT_Typed_Value * items[1] = {v};
  return math_make(&v->alloc, GTEXT_TYPED_INVERT, items, 1, false, out);
}

GTEXT_CSS_Status gtext_typed_numeric_op(GTEXT_Typed_Value * self, GTEXT_Typed_Op op, const GTEXT_Typed_Numberish * args, size_t count, GTEXT_Typed_Value ** out) {
  if (!self || !out || !gtext_typed_is_numeric(self) || (!args && count)) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_Allocator * a = &self->alloc;
  /* 1: rectify each (and negate or invert for sub and div) */
  const GTEXT_Typed_Kind list_kind = op == GTEXT_TYPED_OP_ADD || op == GTEXT_TYPED_OP_SUB ? GTEXT_TYPED_SUM : op == GTEXT_TYPED_OP_MUL || op == GTEXT_TYPED_OP_DIV ? GTEXT_TYPED_PRODUCT :
      op == GTEXT_TYPED_OP_MIN ? GTEXT_TYPED_MIN : GTEXT_TYPED_MAX;
  /* 2: this's own values come first when it is of the same kind */
  const bool flatten = self->kind == list_kind;
  const size_t front = flatten ? self->count : 1;
  GTEXT_Typed_Value ** items = NULL;
  GTEXT_CSS_Status st = rectify_all(a, args, count, front, &items);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  size_t total = front + count;
  if (flatten) {
    for (size_t i = 0; i < front; i++) {
      items[i] = gtext_typed_retain(self->items[i]);
    }
  }
  else {
    items[0] = gtext_typed_retain(self);
  }
  if (op == GTEXT_TYPED_OP_SUB || op == GTEXT_TYPED_OP_DIV) {
    for (size_t i = front; i < total && st == GTEXT_CSS_OK; i++) {
      GTEXT_Typed_Value * changed = NULL;
      st = op == GTEXT_TYPED_OP_SUB ? negate(items[i], &changed) : invert(items[i], &changed);
      if (st == GTEXT_CSS_OK) {
        gtext_typed_release(items[i]);
        items[i] = changed;
      }
    }
  }
  if (st != GTEXT_CSS_OK) {
    free_array(a, items, total);
    return st;
  }
  /* 3: all unit values: fold them left to right */
  bool all_unit = true, same_unit = true, numbers_only = true;
  size_t non_number = 0;
  for (size_t i = 0; i < total; i++) {
    if (items[i]->kind != GTEXT_TYPED_UNIT) {
      all_unit = false;
      break;
    }
    if (strcmp(items[i]->unit, items[0]->unit) != 0) {
      same_unit = false;
    }
    if (strcmp(items[i]->unit, "number") != 0) {
      numbers_only = false;
      non_number++;
    }
  }
  if (all_unit && (list_kind == GTEXT_TYPED_PRODUCT ? numbers_only || non_number == 1 : same_unit)) {
    double acc = items[0]->number;
    for (size_t i = 1; i < total; i++) {
      const double x = items[i]->number;
      switch (list_kind) {
      case GTEXT_TYPED_SUM: acc = acc + x; break;
      case GTEXT_TYPED_PRODUCT: acc = acc * x; break;
      case GTEXT_TYPED_MIN: acc = x < acc ? x : acc; break;
      default: acc = x > acc ? x : acc; break;
      }
    }
    const char * unit = items[0]->unit;
    if (list_kind == GTEXT_TYPED_PRODUCT && !numbers_only) {
      for (size_t i = 0; i < total; i++) {
        if (strcmp(items[i]->unit, "number") != 0) {
          unit = items[i]->unit;
        }
      }
    }
    char keep[TYPED_UNIT_BYTES];
    memcpy(keep, unit, strlen(unit) + 1);
    free_array(a, items, total);
    return gtext_typed_unit_new(a, acc, keep, strlen(keep), out);
  }
  /* 4 and 5: the types have to combine, and the result is the math value */
  if (!types_combine(items, total, list_kind == GTEXT_TYPED_PRODUCT)) {
    free_array(a, items, total);
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  return math_make(a, list_kind, items, total, true, out);
}

/// "equal numeric values".
static bool numeric_equal(const GTEXT_Typed_Value * a, const GTEXT_Typed_Value * b) {
  if (a->kind != b->kind) {
    return false;
  }
  if (a->kind == GTEXT_TYPED_UNIT) {
    return a->number == b->number && strcmp(a->unit, b->unit) == 0;
  }
  if (a->count != b->count) {
    return false;
  }
  for (size_t i = 0; i < a->count; i++) {
    if (!numeric_equal(a->items[i], b->items[i])) {
      return false;
    }
  }
  return true;
}

GTEXT_CSS_Status gtext_typed_numeric_equals(const GTEXT_Typed_Value * self, const GTEXT_Typed_Numberish * args, size_t count, bool * out) {
  if (!self || !out || !gtext_typed_is_numeric(self) || (!args && count)) {
    return GTEXT_CSS_E_INVALID;
  }
  bool equal = true;
  for (size_t i = 0; i < count && equal; i++) {
    GTEXT_Typed_Value * v = NULL;
    const GTEXT_CSS_Status st = typed_rectify(&self->alloc, &args[i], &v);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    equal = numeric_equal(self, v);
    gtext_typed_release(v);
  }
  *out = equal;
  return GTEXT_CSS_OK;
}

/* ---- serialization -------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  const GTEXT_Allocator * alloc;
  char * data;
  size_t len, cap;
  bool oom;
} sbuf;

static void sb_put(sbuf * b, const char * s, size_t n) {
  if (b->oom) {
    return;
  }
  if (b->len + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 64;
    while (cap < b->len + n + 1) {
      cap *= 2;
    }
    char * grown = gtext_allocator_realloc(b->alloc, b->data, cap);
    if (!grown) {
      b->oom = true;
      return;
    }
    b->data = grown;
    b->cap = cap;
  }
  memcpy(b->data + b->len, s, n);
  b->len += n;
  b->data[b->len] = '\0';
}

static void sb_puts(sbuf * b, const char * s) {
  sb_put(b, s, strlen(s));
}

static GTEXT_Markup_Status sb_sink_write(void * user, const char * bytes, size_t len) {
  sb_put((sbuf *)user, bytes, len);
  return ((sbuf *)user)->oom ? GTEXT_MARKUP_E_OOM : GTEXT_MARKUP_OK;
}

/// "serialize a CSSKeywordValue": the draft returns the value as it is; the pinned cssKeywordValue.tentative.html expects the identifier it spells (`CSS.escape(' Hello World')`), and a value written
/// as it is would not read back as the keyword it was (`3`, a space), which is what a CSSStyleValue that is set back into a property has to do.
static void sb_identifier(sbuf * b, const char * s, size_t n) {
  GTEXT_Markup_Sink sink = {sb_sink_write, b};
  if (gtext_css_serialize_identifier(s, n, &sink) != GTEXT_CSS_OK) {
    b->oom = true;
  }
}

static void serialize_unit(const GTEXT_Typed_Value * v, sbuf * b) {
  char num[400];
  if (v->number != v->number) {
    sb_puts(b, "NaN");
  }
  else if (v->number - v->number != 0.0) {   /* infinity: the difference of an infinity and itself is not a number */
    sb_puts(b, v->number > 0 ? "Infinity" : "-Infinity");
  }
  else {
    const size_t n = css_exact_number(v->number, num);
    sb_put(b, num, n);
  }
  if (strcmp(v->unit, "percent") == 0) {
    sb_puts(b, "%");
  }
  else if (strcmp(v->unit, "number") != 0) {
    sb_puts(b, v->unit);
  }
}

/// "serialize a CSSMathValue" (and a unit value inside it as a unit value).
static void serialize_node(const GTEXT_Typed_Value * v, bool nested, bool parenless, sbuf * b) {
  if (v->kind == GTEXT_TYPED_STRING) {
    sb_put(b, v->text, v->text_length);
    return;
  }
  if (v->kind == GTEXT_TYPED_UNPARSED) {
    /* "serialize a CSSUnparsedValue": the fragments in order. Fragments written one after the other must read back as they were (the strings lem, on and ade are three tokens, not the one token
     * lemonade), so the serializer's empty comment goes between two that would run together (the pinned cssUnparsedValue.html and Chromium 156 write an empty comment between lem, on and ade); the draft's text appends
     * them as they are. A reference ends in a parenthesis and begins with `var(`. */
    const GTEXT_Typed_Value * last = NULL;
    for (size_t i = 0; i < v->count; i++) {
      const GTEXT_Typed_Value * item = v->items[i];
      if (item->kind == GTEXT_TYPED_STRING && !item->text_length) {
        continue;
      }
      bool need = false;
      if (last && last->kind == GTEXT_TYPED_STRING &&
          typed_fragments_need_comment(&v->alloc, last->text, last->text_length, item->kind == GTEXT_TYPED_STRING ? item->text : "var()", item->kind == GTEXT_TYPED_STRING ? item->text_length : 5,
              &need) != GTEXT_CSS_OK) {
        b->oom = true;
        return;
      }
      if (need) {
        sb_puts(b, "/**/");
      }
      serialize_node(item, false, false, b);
      last = item;
    }
    return;
  }
  if (v->kind == GTEXT_TYPED_VARREF) {
    /* "serialize a CSSVariableReferenceValue": `var(`, the name, the fallback and `)`. The draft puts ", " before the fallback, but the fallbacks of its own example begin with a space
     * (" 15em"): the comma alone is what the pinned test expects (`var(--A,var(--B))`) and what Chromium 156 writes. */
    sb_puts(b, "var(");
    sb_put(b, v->text, v->text_length);
    if (v->count) {
      sb_puts(b, ",");
      serialize_node(v->items[0], false, false, b);
    }
    sb_puts(b, ")");
    return;
  }
  if (v->kind == GTEXT_TYPED_UNIT) {
    serialize_unit(v, b);
    return;
  }
  if (v->kind == GTEXT_TYPED_MIN || v->kind == GTEXT_TYPED_MAX || v->kind == GTEXT_TYPED_CLAMP) {
    sb_puts(b, v->kind == GTEXT_TYPED_MIN ? "min(" : v->kind == GTEXT_TYPED_MAX ? "max(" : "clamp(");
    for (size_t i = 0; i < v->count; i++) {
      if (i) {
        sb_puts(b, ", ");
      }
      serialize_node(v->items[i], true, true, b);
    }
    sb_puts(b, ")");
    return;
  }
  if (!parenless) {
    sb_puts(b, nested ? "(" : "calc(");
  }
  switch (v->kind) {
  case GTEXT_TYPED_SUM:
    serialize_node(v->items[0], true, false, b);
    for (size_t i = 1; i < v->count; i++) {
      if (v->items[i]->kind == GTEXT_TYPED_NEGATE) {
        sb_puts(b, " - ");
        serialize_node(v->items[i]->items[0], true, false, b);
      }
      else {
        sb_puts(b, " + ");
        serialize_node(v->items[i], true, false, b);
      }
    }
    break;
  case GTEXT_TYPED_PRODUCT:
    serialize_node(v->items[0], true, false, b);
    for (size_t i = 1; i < v->count; i++) {
      if (v->items[i]->kind == GTEXT_TYPED_INVERT) {
        sb_puts(b, " / ");
        serialize_node(v->items[i]->items[0], true, false, b);
      }
      else {
        sb_puts(b, " * ");
        serialize_node(v->items[i], true, false, b);
      }
    }
    break;
  case GTEXT_TYPED_NEGATE:
    sb_puts(b, "-");
    serialize_node(v->items[0], true, false, b);
    break;
  default:
    sb_puts(b, "1 / ");
    serialize_node(v->items[0], true, false, b);
    break;
  }
  if (!parenless) {
    sb_puts(b, ")");
  }
}

GTEXT_CSS_Status gtext_typed_to_string(const GTEXT_Typed_Value * value, char ** out, size_t * length) {
  if (!value || !out) {
    return GTEXT_CSS_E_INVALID;
  }
  if (value->kind >= GTEXT_TYPED_TRANSFORM && value->kind <= GTEXT_TYPED_MATRIX) {
    return typed_transform_serialize(value, out, length);
  }
  if (value->kind >= GTEXT_TYPED_RGB && value->kind <= GTEXT_TYPED_COLOR) {
    return typed_color_serialize(value, out, length);
  }
  sbuf b = {&value->alloc, NULL, 0, 0, false};
  if (value->kind == GTEXT_TYPED_KEYWORD) {
    sb_identifier(&b, value->text, value->text_length);
  }
  else if (value->kind == GTEXT_TYPED_STYLE || value->kind == GTEXT_TYPED_IMAGE) {
    sb_put(&b, value->text, value->text_length);
  }
  else {
    serialize_node(value, false, false, &b);
  }
  if (b.oom) {
    gtext_allocator_free(&value->alloc, b.data);
    return GTEXT_CSS_E_OOM;
  }
  if (!b.data) {
    b.data = gtext_allocator_calloc(&value->alloc, 1, 1);
    if (!b.data) {
      return GTEXT_CSS_E_OOM;
    }
  }
  *out = b.data;
  if (length) {
    *length = b.len;
  }
  return GTEXT_CSS_OK;
}

void gtext_typed_string_free(const GTEXT_Allocator * allocator, char * text) {
  gtext_allocator_free(allocator ? allocator : gtext_allocator_default(), text);
}

/* ---- parse ---------------------------------------------------------------------------------------------------------------------------------------- */

static bool is_ws(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

/// A node of the simplified calculation tree as a Typed OM value ("reify a math expression"); anything the draft has no class for (`sin()`, `round()`, `sign()`...) is a SyntaxError.
static GTEXT_CSS_Status reify_math_node(const GTEXT_Allocator * a, const GTEXT_CSS_Math_Node * n, size_t depth, GTEXT_Typed_Value ** out) {
  if (depth > TYPED_MAX_DEPTH) {
    return GTEXT_CSS_E_LIMIT_MATH_NODES;
  }
  GTEXT_Typed_Kind kind;
  switch (n->op) {
  case GTEXT_CSS_MATH_NUMBER:
    return gtext_typed_unit_new(a, n->value, "number", 6, out);
  case GTEXT_CSS_MATH_PERCENT:
    return gtext_typed_unit_new(a, n->value, "percent", 7, out);
  case GTEXT_CSS_MATH_DIMENSION: {
    const char * name = gtext_css_unit_name(n->unit);
    return name ? gtext_typed_unit_new(a, n->value, name, strlen(name), out) : GTEXT_CSS_E_SYNTAX;
  }
  case GTEXT_CSS_MATH_SUM: kind = GTEXT_TYPED_SUM; break;
  case GTEXT_CSS_MATH_PRODUCT: kind = GTEXT_TYPED_PRODUCT; break;
  case GTEXT_CSS_MATH_NEGATE: kind = GTEXT_TYPED_NEGATE; break;
  case GTEXT_CSS_MATH_INVERT: kind = GTEXT_TYPED_INVERT; break;
  case GTEXT_CSS_MATH_MIN: kind = GTEXT_TYPED_MIN; break;
  case GTEXT_CSS_MATH_MAX: kind = GTEXT_TYPED_MAX; break;
  case GTEXT_CSS_MATH_CLAMP: kind = GTEXT_TYPED_CLAMP; break;
  default:
    return GTEXT_CSS_E_SYNTAX;
  }
  if (n->kid_count == 0 || n->kid_count > TYPED_MAX_TERMS) {
    return GTEXT_CSS_E_SYNTAX;
  }
  GTEXT_Typed_Value ** kids = gtext_allocator_calloc(a, n->kid_count + 1, sizeof *kids);
  if (!kids) {
    return GTEXT_CSS_E_OOM;
  }
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  for (size_t i = 0; i < n->kid_count && st == GTEXT_CSS_OK; i++) {
    st = reify_math_node(a, n->kids[i], depth + 1, &kids[i]);
    /* "Treat subtraction as instead being addition, with the RHS argument instead wrapped in a special negate node": the library's simplified tree folds the sign of a subtracted leaf
       into its value, so a negative leaf after the first term of a sum is read as the subtraction it nearly always was (`calc(9em - 8px + 1vh)`: the pinned parse.tentative.html), which
       reads `calc(1em + -8px)` the same way: the two are one tree after simplification. */
    if (st == GTEXT_CSS_OK && kind == GTEXT_TYPED_SUM && i > 0 && kids[i]->kind == GTEXT_TYPED_UNIT && kids[i]->number < 0) {
      GTEXT_Typed_Value * positive = kids[i];
      positive->number = -positive->number;
      GTEXT_Typed_Value * items[1] = {positive};
      GTEXT_Typed_Value * wrapped = NULL;
      st = math_make(a, GTEXT_TYPED_NEGATE, items, 1, false, &wrapped);
      gtext_typed_release(positive);
      kids[i] = st == GTEXT_CSS_OK ? wrapped : NULL;
    }
  }
  if (st == GTEXT_CSS_OK) {
    return math_make(a, kind, kids, n->kid_count, true, out);
  }
  free_array(a, kids, n->kid_count);
  return st;
}

/// "reify a math expression": a calculation of the library (simplified) as objects; a calculation of one value is a sum of that one value.
GTEXT_CSS_Status typed_reify_math(const GTEXT_Allocator * allocator, const GTEXT_CSS_Math * math, GTEXT_Typed_Value ** out) {
  GTEXT_Typed_Value * root = NULL;
  const GTEXT_CSS_Status st = reify_math_node(allocator ? allocator : gtext_allocator_default(), math->root, 1, &root);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (math->root->op == GTEXT_CSS_MATH_NUMBER || math->root->op == GTEXT_CSS_MATH_DIMENSION || math->root->op == GTEXT_CSS_MATH_PERCENT) {
    const GTEXT_Allocator * al = allocator ? allocator : gtext_allocator_default();
    GTEXT_Typed_Value ** items = gtext_allocator_malloc(al, sizeof *items);
    if (!items) {
      gtext_typed_release(root);
      return GTEXT_CSS_E_OOM;
    }
    items[0] = root;
    return math_make(allocator, GTEXT_TYPED_SUM, items, 1, true, out);
  }
  *out = root;
  return GTEXT_CSS_OK;
}

/// "reify a math expression" from the text of a math function (`calc()`, `min()`, `max()`, `clamp()`): the library's simplified calculation, which is what the pinned page parse.tentative.html reads
/// (`calc(1px + 1in)` is `CSSMathSum(CSS.px(97))`), as objects; a calculation with a single value is a sum of that one value.
static GTEXT_CSS_Status parse_math_function(const GTEXT_Allocator * allocator, const char * text, size_t length, GTEXT_Typed_Value ** out) {
  if (length == 0) {
    return GTEXT_CSS_E_SYNTAX;
  }
  GTEXT_CSS_Parse_Options po = gtext_css_parse_options_default();
  po.allocator = allocator;
  GTEXT_CSS_Tree * tree = NULL;
  GTEXT_CSS_Status st = gtext_css_parse_component_value(text, length, &po, &tree, NULL);
  if (st == GTEXT_CSS_E_OOM || st == GTEXT_CSS_E_INVALID) {
    return st;
  }
  if (st != GTEXT_CSS_OK || !tree || tree->value_count != 1 || tree->values[0].kind != GTEXT_CSS_VALUE_FUNCTION) {
    gtext_css_tree_free(tree);
    return st == GTEXT_CSS_OK || st == GTEXT_CSS_E_SYNTAX ? GTEXT_CSS_E_SYNTAX : st;
  }
  GTEXT_CSS_Math_Options mo = gtext_css_math_options_default();
  mo.allocator = allocator;
  GTEXT_CSS_Math * math = NULL;
  bool valid = false;
  st = gtext_css_math_parse(&tree->values[0], NULL, &mo, &valid, &math, NULL);
  if (st != GTEXT_CSS_OK || !valid || !math || math->has_symbols) {
    gtext_css_math_free(math);
    gtext_css_tree_free(tree);
    return st == GTEXT_CSS_OK ? GTEXT_CSS_E_SYNTAX : st;
  }
  st = typed_reify_math(allocator, math, out);
  gtext_css_math_free(math);
  gtext_css_tree_free(tree);
  return st;
}

GTEXT_CSS_Status gtext_typed_numeric_parse(const GTEXT_Allocator * allocator, const char * text, size_t length, GTEXT_Typed_Value ** out) {
  if (!out || (!text && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  size_t i = 0, end = length;
  while (i < end && is_ws(text[i])) {
    i++;
  }
  while (end > i && is_ws(text[end - 1])) {
    end--;
  }
  /* <number-token>: [+-]? digits? (. digits)? ([eE] [+-]? digits)? with at least one digit before the exponent */
  const size_t start = i;
  const size_t start0 = i;
  if (i < end && (text[i] == '+' || text[i] == '-')) {
    i++;
  }
  size_t digits = 0;
  while (i < end && text[i] >= '0' && text[i] <= '9') {
    i++;
    digits++;
  }
  if (i + 1 < end && text[i] == '.' && text[i + 1] >= '0' && text[i + 1] <= '9') {
    i++;
    while (i < end && text[i] >= '0' && text[i] <= '9') {
      i++;
      digits++;
    }
  }
  if (digits == 0) {
    return parse_math_function(allocator, text + start0, end - start0, out);
  }
  if (i < end && (text[i] == 'e' || text[i] == 'E')) {
    size_t k = i + 1;
    if (k < end && (text[k] == '+' || text[k] == '-')) {
      k++;
    }
    if (k < end && text[k] >= '0' && text[k] <= '9') {
      while (k < end && text[k] >= '0' && text[k] <= '9') {
        k++;
      }
      i = k;
    }
  }
  double number = 0;
  size_t consumed = 0;
  if (gmath_decimal_parse(text + start, i - start, &number, &consumed, NULL) != GMATH_OK || consumed != i - start) {
    return GTEXT_CSS_E_SYNTAX;
  }
  if (i == end) {
    return gtext_typed_unit_new(allocator, number, "number", 6, out);
  }
  if (text[i] == '%' && i + 1 == end) {
    return gtext_typed_unit_new(allocator, number, "percent", 7, out);
  }
  /* <dimension-token>: an identifier of letters, digits, `-` and `_` that starts with a letter (a `e` that would make an exponent was taken above) */
  size_t u = i;
  if (!((text[u] >= 'a' && text[u] <= 'z') || (text[u] >= 'A' && text[u] <= 'Z'))) {
    return GTEXT_CSS_E_SYNTAX;
  }
  while (u < end && ((text[u] >= 'a' && text[u] <= 'z') || (text[u] >= 'A' && text[u] <= 'Z') || (text[u] >= '0' && text[u] <= '9') || text[u] == '-' || text[u] == '_')) {
    u++;
  }
  if (u != end) {
    return GTEXT_CSS_E_SYNTAX;
  }
  /* a unit that is `number` or `percent` by name is not a dimension */
  char name[TYPED_UNIT_BYTES];
  if (!unit_normalize(text + i, end - i, name) || strcmp(name, "number") == 0 || strcmp(name, "percent") == 0) {
    return GTEXT_CSS_E_SYNTAX;
  }
  return gtext_typed_unit_new(allocator, number, name, strlen(name), out);
}
