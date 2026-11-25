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
 * CSSTransformValue and the CSSTransformComponents of CSS Typed OM (the draft's "CSSTransformValue objects", their constructors, `toMatrix()`, and "CSSTransformValue and CSSTransformComponent
 * Serialization"). The equivalent matrices are those of css-transforms-1 "Mathematical Description of Transform Functions", in DOMMatrix order (column-major: m11, m12, m13, m14, m21 ...).
 */

#include "css_internal.h"
#include "css_shorthand_internal.h"
#include "typed_internal.h"

#include <string.h>

#include <ghoti.io/math/math.h>

/* ---- helpers -------------------------------------------------------------------------------------------------------------------------------------- */

static bool is_component_kind(GTEXT_Typed_Kind k) {
  return k >= GTEXT_TYPED_TRANSLATE && k <= GTEXT_TYPED_MATRIX;
}

bool gtext_typed_is_transform_component(const GTEXT_Typed_Value * value) {
  return value && is_component_kind(value->kind);
}

/// The operands a kind holds.
static size_t slots_of(GTEXT_Typed_Kind k) {
  switch (k) {
  case GTEXT_TYPED_TRANSLATE: return 3;
  case GTEXT_TYPED_ROTATE: return 4;
  case GTEXT_TYPED_SCALE: return 3;
  case GTEXT_TYPED_SKEW: return 2;
  case GTEXT_TYPED_SKEWX:
  case GTEXT_TYPED_SKEWY:
  case GTEXT_TYPED_PERSPECTIVE: return 1;
  default: return 0;
  }
}

static size_t depth_of(const GTEXT_Typed_Value * v) {
  size_t d = 0;
  for (size_t i = 0; i < v->count; i++) {
    if (v->items[i] && v->items[i]->depth > d) {
      d = v->items[i]->depth;
    }
  }
  return d + 1;
}

/// A component or transform value of `kind` holding the operands (retained), `count` of them.
static GTEXT_CSS_Status make(const GTEXT_Allocator * allocator, GTEXT_Typed_Kind kind, GTEXT_Typed_Value * const * operands, size_t count, bool is_2d, GTEXT_Typed_Value ** out) {
  GTEXT_Typed_Value * v = typed_node_new(allocator, kind);
  if (!v) {
    return GTEXT_CSS_E_OOM;
  }
  v->is_2d = is_2d;
  if (count) {
    v->items = gtext_allocator_calloc(&v->alloc, count, sizeof *v->items);
    if (!v->items) {
      gtext_typed_release(v);
      return GTEXT_CSS_E_OOM;
    }
    for (size_t i = 0; i < count; i++) {
      v->items[i] = gtext_typed_retain(operands[i]);
      v->count = i + 1;
    }
  }
  v->depth = depth_of(v);
  if (v->depth > TYPED_MAX_DEPTH) {
    gtext_typed_release(v);
    return GTEXT_CSS_E_LIMIT_DEPTH;
  }
  *out = v;
  return GTEXT_CSS_OK;
}

static GTEXT_CSS_Status need(GTEXT_Typed_Value * v, GTEXT_Typed_Base base, bool percentages) {
  if (!v) {
    return GTEXT_CSS_E_INVALID;
  }
  if (!gtext_typed_is_numeric(v)) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  bool ok = false;
  const GTEXT_CSS_Status st = gtext_typed_numeric_matches(v, base, percentages, &ok);
  return st != GTEXT_CSS_OK ? (st == GTEXT_CSS_E_INVALID ? GTEXT_CSS_E_TYPE_ERROR : st) : (ok ? GTEXT_CSS_OK : GTEXT_CSS_E_TYPE_ERROR);
}

/// `<length-percentage>`.
static GTEXT_CSS_Status need_length_percentage(GTEXT_Typed_Value * v) {
  GTEXT_CSS_Status st = need(v, GTEXT_TYPED_BASE_LENGTH, true);
  if (st == GTEXT_CSS_E_TYPE_ERROR && v && gtext_typed_is_numeric(v)) {
    st = need(v, GTEXT_TYPED_BASE_PERCENT, true);
  }
  return st;
}

/// The operands rectified from numberish values, which the caller releases (NULL entries for an operand not passed).
static GTEXT_CSS_Status rectify_number(const GTEXT_Allocator * a, const GTEXT_Typed_Numberish * n, GTEXT_Typed_Value ** out) {
  if (!n) {
    *out = NULL;
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Status st = typed_rectify(a, n, out);
  if (st == GTEXT_CSS_OK) {
    st = need(*out, GTEXT_TYPED_BASE_COUNT, false);
    if (st != GTEXT_CSS_OK) {
      gtext_typed_release(*out);
      *out = NULL;
    }
  }
  return st;
}

static GTEXT_Typed_Value * unit(const GTEXT_Allocator * a, double n, const char * u, GTEXT_CSS_Status * st) {
  GTEXT_Typed_Value * v = NULL;
  if (*st == GTEXT_CSS_OK) {
    *st = gtext_typed_unit_new(a, n, u, strlen(u), &v);
  }
  return v;
}

/* ---- the constructors ----------------------------------------------------------------------------------------------------------------------------- */

GTEXT_CSS_Status gtext_typed_translate_new(const GTEXT_Allocator * allocator, GTEXT_Typed_Value * x, GTEXT_Typed_Value * y, GTEXT_Typed_Value * z, GTEXT_Typed_Value ** out) {
  if (!out || !x || !y) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_CSS_Status st = need_length_percentage(x);
  if (st == GTEXT_CSS_OK) {
    st = need_length_percentage(y);
  }
  if (st == GTEXT_CSS_OK && z) {
    st = need(z, GTEXT_TYPED_BASE_LENGTH, false);
  }
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  GTEXT_Typed_Value * zero = NULL;
  if (!z) {
    zero = unit(allocator, 0, "px", &st);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
  }
  GTEXT_Typed_Value * ops[3] = {x, y, z ? z : zero};
  st = make(allocator, GTEXT_TYPED_TRANSLATE, ops, 3, z == NULL, out);
  gtext_typed_release(zero);
  return st;
}

GTEXT_CSS_Status gtext_typed_rotate_new(const GTEXT_Allocator * allocator, GTEXT_Typed_Value * angle, GTEXT_Typed_Value ** out) {
  if (!out || !angle) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_CSS_Status st = need(angle, GTEXT_TYPED_BASE_ANGLE, false);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  GTEXT_Typed_Value * x = unit(allocator, 0, "number", &st);
  GTEXT_Typed_Value * y = unit(allocator, 0, "number", &st);
  GTEXT_Typed_Value * z = unit(allocator, 1, "number", &st);
  if (st == GTEXT_CSS_OK) {
    GTEXT_Typed_Value * ops[4] = {x, y, z, angle};
    st = make(allocator, GTEXT_TYPED_ROTATE, ops, 4, true, out);
  }
  gtext_typed_release(x);
  gtext_typed_release(y);
  gtext_typed_release(z);
  return st;
}

GTEXT_CSS_Status gtext_typed_rotate3d_new(const GTEXT_Allocator * allocator, const GTEXT_Typed_Numberish * x, const GTEXT_Typed_Numberish * y, const GTEXT_Typed_Numberish * z, GTEXT_Typed_Value * angle,
    GTEXT_Typed_Value ** out) {
  if (!out || !x || !y || !z || !angle) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_CSS_Status st = need(angle, GTEXT_TYPED_BASE_ANGLE, false);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  GTEXT_Typed_Value * ops[4] = {NULL, NULL, NULL, angle};
  st = rectify_number(allocator, x, &ops[0]);
  if (st == GTEXT_CSS_OK) {
    st = rectify_number(allocator, y, &ops[1]);
  }
  if (st == GTEXT_CSS_OK) {
    st = rectify_number(allocator, z, &ops[2]);
  }
  if (st == GTEXT_CSS_OK) {
    st = make(allocator, GTEXT_TYPED_ROTATE, ops, 4, false, out);
  }
  for (int i = 0; i < 3; i++) {
    gtext_typed_release(ops[i]);
  }
  return st;
}

GTEXT_CSS_Status gtext_typed_scale_new(const GTEXT_Allocator * allocator, const GTEXT_Typed_Numberish * x, const GTEXT_Typed_Numberish * y, const GTEXT_Typed_Numberish * z, GTEXT_Typed_Value ** out) {
  if (!out || !x || !y) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Value * ops[3] = {NULL, NULL, NULL};
  GTEXT_CSS_Status st = rectify_number(allocator, x, &ops[0]);
  if (st == GTEXT_CSS_OK) {
    st = rectify_number(allocator, y, &ops[1]);
  }
  if (st == GTEXT_CSS_OK) {
    if (z) {
      st = rectify_number(allocator, z, &ops[2]);
    }
    else {
      ops[2] = unit(allocator, 1, "number", &st);
    }
  }
  if (st == GTEXT_CSS_OK) {
    st = make(allocator, GTEXT_TYPED_SCALE, ops, 3, z == NULL, out);
  }
  for (int i = 0; i < 3; i++) {
    gtext_typed_release(ops[i]);
  }
  return st;
}

GTEXT_CSS_Status gtext_typed_skew_new(const GTEXT_Allocator * allocator, GTEXT_Typed_Kind kind, GTEXT_Typed_Value * first, GTEXT_Typed_Value * second, GTEXT_Typed_Value ** out) {
  if (!out || !first || (kind != GTEXT_TYPED_SKEW && kind != GTEXT_TYPED_SKEWX && kind != GTEXT_TYPED_SKEWY) || (kind == GTEXT_TYPED_SKEW && !second)) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_CSS_Status st = need(first, GTEXT_TYPED_BASE_ANGLE, false);
  if (st == GTEXT_CSS_OK && kind == GTEXT_TYPED_SKEW) {
    st = need(second, GTEXT_TYPED_BASE_ANGLE, false);
  }
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  GTEXT_Typed_Value * ops[2] = {first, second};
  return make(allocator, kind, ops, kind == GTEXT_TYPED_SKEW ? 2 : 1, true, out);
}

static bool is_none(const GTEXT_Typed_Value * v) {
  return v->kind == GTEXT_TYPED_KEYWORD && v->text_length == 4 && (v->text[0] | 32) == 'n' && (v->text[1] | 32) == 'o' && (v->text[2] | 32) == 'n' && (v->text[3] | 32) == 'e';
}

static GTEXT_CSS_Status need_perspective(GTEXT_Typed_Value * v) {
  if (!v) {
    return GTEXT_CSS_E_INVALID;
  }
  if (v->kind == GTEXT_TYPED_KEYWORD) {
    return is_none(v) ? GTEXT_CSS_OK : GTEXT_CSS_E_TYPE_ERROR;
  }
  return need(v, GTEXT_TYPED_BASE_LENGTH, false);
}

GTEXT_CSS_Status gtext_typed_perspective_new(const GTEXT_Allocator * allocator, GTEXT_Typed_Value * length, GTEXT_Typed_Value ** out) {
  if (!out) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_CSS_Status st = need_perspective(length);
  return st != GTEXT_CSS_OK ? st : make(allocator, GTEXT_TYPED_PERSPECTIVE, &length, 1, false, out);
}

GTEXT_CSS_Status gtext_typed_matrix_new(const GTEXT_Allocator * allocator, const double m[16], bool matrix_is_2d, const bool * is2d_option, GTEXT_Typed_Value ** out) {
  if (!out || !m) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Value * v = NULL;
  GTEXT_CSS_Status st = make(allocator, GTEXT_TYPED_MATRIX, NULL, 0, is2d_option ? *is2d_option : matrix_is_2d, &v);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  v->matrix = gtext_allocator_malloc(&v->alloc, 16 * sizeof *v->matrix);
  if (!v->matrix) {
    gtext_typed_release(v);
    return GTEXT_CSS_E_OOM;
  }
  memcpy(v->matrix, m, 16 * sizeof *m);
  *out = v;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_matrix_get(const GTEXT_Typed_Value * component, double m[16]) {
  if (!component || component->kind != GTEXT_TYPED_MATRIX || !m) {
    return GTEXT_CSS_E_INVALID;
  }
  memcpy(m, component->matrix, 16 * sizeof *m);
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_matrix_set(GTEXT_Typed_Value * component, const double m[16]) {
  if (!component || component->kind != GTEXT_TYPED_MATRIX || !m) {
    return GTEXT_CSS_E_INVALID;
  }
  memcpy(component->matrix, m, 16 * sizeof *m);
  return GTEXT_CSS_OK;
}

/* ---- the transform value ------------------------------------------------------------------------------------------------------------------------- */

GTEXT_CSS_Status gtext_typed_transform_new(const GTEXT_Allocator * allocator, GTEXT_Typed_Value * const * components, size_t count, GTEXT_Typed_Value ** out) {
  if (!out || (!components && count)) {
    return GTEXT_CSS_E_INVALID;
  }
  if (count == 0) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  for (size_t i = 0; i < count; i++) {
    if (!gtext_typed_is_transform_component(components[i])) {
      return GTEXT_CSS_E_TYPE_ERROR;
    }
  }
  return make(allocator, GTEXT_TYPED_TRANSFORM, components, count, false, out);
}

size_t gtext_typed_transform_length(const GTEXT_Typed_Value * value) {
  return value && value->kind == GTEXT_TYPED_TRANSFORM ? value->count : 0;
}

GTEXT_Typed_Value * gtext_typed_transform_at(const GTEXT_Typed_Value * value, size_t index) {
  return value && value->kind == GTEXT_TYPED_TRANSFORM && index < value->count ? value->items[index] : NULL;
}

GTEXT_CSS_Status gtext_typed_transform_set(GTEXT_Typed_Value * value, size_t index, GTEXT_Typed_Value * component) {
  if (!value || value->kind != GTEXT_TYPED_TRANSFORM || !component) {
    return GTEXT_CSS_E_INVALID;
  }
  if (index > value->count) {
    return GTEXT_CSS_E_RANGE_ERROR;
  }
  if (!gtext_typed_is_transform_component(component) || component->depth + 1 > TYPED_MAX_DEPTH) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  if (index == value->count) {
    GTEXT_Typed_Value ** grown = gtext_allocator_realloc(&value->alloc, value->items, (value->count + 1) * sizeof *grown);
    if (!grown) {
      return GTEXT_CSS_E_OOM;
    }
    value->items = grown;
    value->items[value->count++] = gtext_typed_retain(component);
  }
  else {
    GTEXT_Typed_Value * old = value->items[index];
    value->items[index] = gtext_typed_retain(component);
    gtext_typed_release(old);
  }
  value->depth = depth_of(value);
  return GTEXT_CSS_OK;
}

bool gtext_typed_component_is_2d(const GTEXT_Typed_Value * component) {
  return component && is_component_kind(component->kind) && component->is_2d;
}

bool gtext_typed_transform_is_2d(const GTEXT_Typed_Value * value) {
  if (!value || value->kind != GTEXT_TYPED_TRANSFORM) {
    return false;
  }
  for (size_t i = 0; i < value->count; i++) {
    if (!value->items[i]->is_2d) {
      return false;
    }
  }
  return true;
}

GTEXT_CSS_Status gtext_typed_component_set_is_2d(GTEXT_Typed_Value * component, bool is_2d) {
  if (!component || !is_component_kind(component->kind)) {
    return GTEXT_CSS_E_INVALID;
  }
  if (component->kind != GTEXT_TYPED_SKEW && component->kind != GTEXT_TYPED_SKEWX && component->kind != GTEXT_TYPED_SKEWY && component->kind != GTEXT_TYPED_PERSPECTIVE) {
    component->is_2d = is_2d;
  }
  return GTEXT_CSS_OK;
}

GTEXT_Typed_Value * gtext_typed_component_get(const GTEXT_Typed_Value * component, GTEXT_Typed_Slot slot) {
  if (!component || !is_component_kind(component->kind) || (size_t)slot >= slots_of(component->kind)) {
    return NULL;
  }
  return component->items[slot];
}

GTEXT_CSS_Status gtext_typed_component_set(GTEXT_Typed_Value * component, GTEXT_Typed_Slot slot, const GTEXT_Typed_Numberish * value) {
  if (!component || !is_component_kind(component->kind) || !value || (size_t)slot >= slots_of(component->kind)) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Value * made = NULL;
  GTEXT_CSS_Status st;
  const GTEXT_Allocator * a = &component->alloc;
  switch (component->kind) {
  case GTEXT_TYPED_ROTATE:
  case GTEXT_TYPED_SCALE:
    if (component->kind == GTEXT_TYPED_ROTATE && slot == GTEXT_TYPED_SLOT_ANGLE) {
      made = value->value ? gtext_typed_retain(value->value) : NULL;
      st = need(made, GTEXT_TYPED_BASE_ANGLE, false);
    }
    else {
      st = rectify_number(a, value, &made);   /* "rectify a numberish value" from val */
    }
    break;
  case GTEXT_TYPED_TRANSLATE:
    made = value->value ? gtext_typed_retain(value->value) : NULL;
    st = slot == GTEXT_TYPED_SLOT_Z ? need(made, GTEXT_TYPED_BASE_LENGTH, false) : need_length_percentage(made);
    break;
  case GTEXT_TYPED_SKEW:
  case GTEXT_TYPED_SKEWX:
  case GTEXT_TYPED_SKEWY:
    made = value->value ? gtext_typed_retain(value->value) : NULL;
    st = need(made, GTEXT_TYPED_BASE_ANGLE, false);
    break;
  case GTEXT_TYPED_PERSPECTIVE:
    made = value->value ? gtext_typed_retain(value->value) : NULL;
    st = need_perspective(made);
    break;
  default:
    return GTEXT_CSS_E_INVALID;
  }
  if (st == GTEXT_CSS_E_INVALID) {
    st = GTEXT_CSS_E_TYPE_ERROR;   /* a missing or non-numeric value */
  }
  if (st != GTEXT_CSS_OK) {
    gtext_typed_release(made);
    return st;
  }
  GTEXT_Typed_Value * old = component->items[slot];
  component->items[slot] = made;
  gtext_typed_release(old);
  component->depth = depth_of(component);
  return GTEXT_CSS_OK;
}

/* ---- matrices ------------------------------------------------------------------------------------------------------------------------------------- */

static void identity(double m[16]) {
  memset(m, 0, 16 * sizeof *m);
  m[0] = m[5] = m[10] = m[15] = 1;
}

/// `out = a * b` (DOMMatrix's multiply: `b` applies first to a point).
static void multiply(const double a[16], const double b[16], double out[16]) {
  double r[16];
  for (int c = 0; c < 4; c++) {
    for (int row = 0; row < 4; row++) {
      double sum = 0;
      for (int k = 0; k < 4; k++) {
        sum += a[k * 4 + row] * b[c * 4 + k];
      }
      r[c * 4 + row] = sum;
    }
  }
  memcpy(out, r, sizeof r);
}

/// The value of a numeric operand in a unit ("compatible units with px" is what `to()` decides): GTEXT_CSS_E_TYPE_ERROR when it has none.
static GTEXT_CSS_Status in_unit(const GTEXT_Typed_Value * v, const char * unit_name, double * out) {
  GTEXT_Typed_Value * u = NULL;
  const GTEXT_CSS_Status st = gtext_typed_numeric_to(v, unit_name, strlen(unit_name), &u);
  if (st != GTEXT_CSS_OK) {
    return st == GTEXT_CSS_E_SYNTAX ? GTEXT_CSS_E_TYPE_ERROR : st;
  }
  *out = u->number;
  gtext_typed_release(u);
  return GTEXT_CSS_OK;
}

#define TYPED_PI 3.14159265358979323846

static GTEXT_CSS_Status component_matrix(const GTEXT_Typed_Value * c, double m[16]) {
  identity(m);
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  double a = 0, b = 0, z = 0;
  switch (c->kind) {
  case GTEXT_TYPED_TRANSLATE:
    st = in_unit(c->items[0], "px", &a);
    if (st == GTEXT_CSS_OK) {
      st = in_unit(c->items[1], "px", &b);
    }
    if (st == GTEXT_CSS_OK && !c->is_2d) {
      st = in_unit(c->items[2], "px", &z);
    }
    m[12] = a;
    m[13] = b;
    m[14] = z;
    return st;
  case GTEXT_TYPED_SCALE:
    z = 1;
    st = in_unit(c->items[0], "number", &a);
    if (st == GTEXT_CSS_OK) {
      st = in_unit(c->items[1], "number", &b);
    }
    if (st == GTEXT_CSS_OK && !c->is_2d) {
      st = in_unit(c->items[2], "number", &z);
    }
    m[0] = a;
    m[5] = b;
    m[10] = z;
    return st;
  case GTEXT_TYPED_ROTATE: {
    double x = 0, y = 0, rad = 0;
    z = 1;
    if (!c->is_2d) {
      st = in_unit(c->items[0], "number", &x);
      if (st == GTEXT_CSS_OK) {
        st = in_unit(c->items[1], "number", &y);
      }
      if (st == GTEXT_CSS_OK) {
        st = in_unit(c->items[2], "number", &z);
      }
    }
    if (st == GTEXT_CSS_OK) {
      st = in_unit(c->items[3], "rad", &rad);
    }
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    const double len = gmath_sqrt(x * x + y * y + z * z);
    if (len == 0) {
      return GTEXT_CSS_OK;   /* a zero axis is no rotation */
    }
    x /= len;
    y /= len;
    z /= len;
    const double s = gmath_sin(rad / 2), co = gmath_cos(rad / 2);
    const double sc = s * co, sq = s * s;
    m[0] = 1 - 2 * (y * y + z * z) * sq;
    m[1] = 2 * (x * y * sq + z * sc);
    m[2] = 2 * (x * z * sq - y * sc);
    m[4] = 2 * (x * y * sq - z * sc);
    m[5] = 1 - 2 * (x * x + z * z) * sq;
    m[6] = 2 * (y * z * sq + x * sc);
    m[8] = 2 * (x * z * sq + y * sc);
    m[9] = 2 * (y * z * sq - x * sc);
    m[10] = 1 - 2 * (x * x + y * y) * sq;
    return GTEXT_CSS_OK;
  }
  case GTEXT_TYPED_SKEW:
    st = in_unit(c->items[0], "rad", &a);
    if (st == GTEXT_CSS_OK) {
      st = in_unit(c->items[1], "rad", &b);
    }
    m[4] = gmath_tan(a);
    m[1] = gmath_tan(b);
    return st;
  case GTEXT_TYPED_SKEWX:
    st = in_unit(c->items[0], "rad", &a);
    m[4] = gmath_tan(a);
    return st;
  case GTEXT_TYPED_SKEWY:
    st = in_unit(c->items[0], "rad", &a);
    m[1] = gmath_tan(a);
    return st;
  case GTEXT_TYPED_PERSPECTIVE:
    if (c->items[0]->kind == GTEXT_TYPED_KEYWORD) {
      return GTEXT_CSS_OK;   /* none: no perspective */
    }
    st = in_unit(c->items[0], "px", &a);
    if (st == GTEXT_CSS_OK) {
      m[11] = -1 / (a < 1 ? 1 : a);   /* css-transforms-2: a distance under 1px is 1px */
    }
    return st;
  case GTEXT_TYPED_MATRIX:
    if (c->is_2d) {
      /* flattened to the six numbers of the 2D matrix */
      m[0] = c->matrix[0];
      m[1] = c->matrix[1];
      m[4] = c->matrix[4];
      m[5] = c->matrix[5];
      m[12] = c->matrix[12];
      m[13] = c->matrix[13];
    }
    else {
      memcpy(m, c->matrix, 16 * sizeof *m);
    }
    return GTEXT_CSS_OK;
  default:
    return GTEXT_CSS_E_INVALID;
  }
}

GTEXT_CSS_Status gtext_typed_to_matrix(const GTEXT_Typed_Value * value, double m[16], bool * is_2d) {
  if (!value || !m || !is_2d) {
    return GTEXT_CSS_E_INVALID;
  }
  if (is_component_kind(value->kind)) {
    double r[16];
    const GTEXT_CSS_Status st = component_matrix(value, r);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    memcpy(m, r, sizeof r);
    *is_2d = value->is_2d;
    return GTEXT_CSS_OK;
  }
  if (value->kind != GTEXT_TYPED_TRANSFORM) {
    return GTEXT_CSS_E_INVALID;
  }
  double acc[16];
  identity(acc);
  bool flat = true;
  for (size_t i = 0; i < value->count; i++) {
    double f[16];
    const GTEXT_CSS_Status st = component_matrix(value->items[i], f);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    multiply(acc, f, acc);
    flat = flat && value->items[i]->is_2d;
  }
  memcpy(m, acc, sizeof acc);
  *is_2d = flat;
  return GTEXT_CSS_OK;
}

/* ---- serialization -------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  const GTEXT_Allocator * a;
  char * data;
  size_t len, cap;
  bool oom;
  bool declaration;   /* the text is for a declaration, not for a person: a length is wrapped in calc() only when it is known to be below the minimum */
} text;

static void put(text * t, const char * s, size_t n) {
  if (t->oom) {
    return;
  }
  if (t->len + n + 1 > t->cap) {
    size_t cap = t->cap ? t->cap * 2 : 64;
    while (cap < t->len + n + 1) {
      cap *= 2;
    }
    char * grown = gtext_allocator_realloc(t->a, t->data, cap);
    if (!grown) {
      t->oom = true;
      return;
    }
    t->data = grown;
    t->cap = cap;
  }
  memcpy(t->data + t->len, s, n);
  t->len += n;
  t->data[t->len] = '\0';
}

static void puts_(text * t, const char * s) {
  put(t, s, strlen(s));
}

/// An operand's serialization; with `minimum_zero` a length that is below 0px, or whose size against 0px cannot be known, is wrapped in `calc()`.
static void operand(text * t, const GTEXT_Typed_Value * v, bool minimum_zero) {
  char * s = NULL;
  size_t n = 0;
  if (gtext_typed_to_string(v, &s, &n) != GTEXT_CSS_OK) {
    t->oom = true;
    return;
  }
  bool wrap = false;
  if (minimum_zero && v->kind == GTEXT_TYPED_UNIT) {
    double px = 0;
    /* "or the relative size ... can't be determined with the available information at this time": the text a person reads says so; the text of a declaration keeps `10em`, which is not below 0px */
    wrap = t->declaration ? gtext_typed_unit_value(v) < 0 : (in_unit(v, "px", &px) != GTEXT_CSS_OK || px < 0);
  }
  if (wrap) {
    puts_(t, "calc(");
  }
  put(t, s, n);
  if (wrap) {
    puts_(t, ")");
  }
  gtext_typed_string_free(&v->alloc, s);
}

static void number(text * t, double v) {
  char buf[400];
  if (v != v) {
    puts_(t, "NaN");
  }
  else if (v - v != 0.0) {
    puts_(t, v > 0 ? "Infinity" : "-Infinity");
  }
  else {
    put(t, buf, css_exact_number(v, buf));
  }
}

static bool is_zero_unit(const GTEXT_Typed_Value * v) {
  return v->kind == GTEXT_TYPED_UNIT && v->number == 0;
}

static void args(text * t, const GTEXT_Typed_Value * c, size_t first, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (i) {
      puts_(t, ", ");
    }
    operand(t, c->items[first + i], false);
  }
}

static void component(text * t, const GTEXT_Typed_Value * c) {
  switch (c->kind) {
  case GTEXT_TYPED_TRANSLATE:
    puts_(t, c->is_2d ? "translate(" : "translate3d(");
    args(t, c, 0, c->is_2d ? 2 : 3);
    puts_(t, ")");
    break;
  case GTEXT_TYPED_ROTATE:
    if (c->is_2d) {
      puts_(t, "rotate(");
      operand(t, c->items[3], false);
    }
    else {
      /* the draft writes "," with no space before the angle; the pinned cssTransformValue.tentative.html and Chromium write ", " as between the others */
      puts_(t, "rotate3d(");
      args(t, c, 0, 4);
    }
    puts_(t, ")");
    break;
  case GTEXT_TYPED_SCALE: {
    puts_(t, c->is_2d ? "scale(" : "scale3d(");
    bool same = false;
    if (c->is_2d && !c->from_cssom) {
      /* the draft's rule for a value made by a constructor; a value of a declaration is written as the CSSOM writes it (`scale(1.5, 1.5)`, as the pinned transform-interpolation-computed-value.html has it) */
      gtext_typed_numeric_equals(c->items[0], &(GTEXT_Typed_Numberish){0, c->items[1]}, 1, &same);
    }
    args(t, c, 0, c->is_2d ? (same ? 1 : 2) : 3);
    puts_(t, ")");
    break;
  }
  case GTEXT_TYPED_SKEW:
    puts_(t, "skew(");
    args(t, c, 0, is_zero_unit(c->items[1]) ? 1 : 2);
    puts_(t, ")");
    break;
  case GTEXT_TYPED_SKEWX:
    puts_(t, "skewX(");
    operand(t, c->items[0], false);
    puts_(t, ")");
    break;
  case GTEXT_TYPED_SKEWY:
    puts_(t, "skewY(");
    operand(t, c->items[0], false);
    puts_(t, ")");
    break;
  case GTEXT_TYPED_PERSPECTIVE:
    puts_(t, "perspective(");
    operand(t, c->items[0], true);
    puts_(t, ")");
    break;
  case GTEXT_TYPED_MATRIX:
    /* the stringification of a DOMMatrix: the six numbers of a 2D matrix, else the sixteen */
    if (c->is_2d) {
      static const int idx[6] = {0, 1, 4, 5, 12, 13};
      puts_(t, "matrix(");
      for (int i = 0; i < 6; i++) {
        if (i) {
          puts_(t, ", ");
        }
        number(t, c->matrix[idx[i]]);
      }
    }
    else {
      puts_(t, "matrix3d(");
      for (int i = 0; i < 16; i++) {
        if (i) {
          puts_(t, ", ");
        }
        number(t, c->matrix[i]);
      }
    }
    puts_(t, ")");
    break;
  default:
    break;
  }
}

GTEXT_CSS_Status typed_transform_serialize_decl(const GTEXT_Typed_Value * v, bool declaration, char ** out, size_t * length) {
  text t = {&v->alloc, NULL, 0, 0, false, declaration};
  if (v->kind == GTEXT_TYPED_TRANSFORM) {
    for (size_t i = 0; i < v->count; i++) {
      if (i) {
        puts_(&t, " ");
      }
      component(&t, v->items[i]);
    }
  }
  else {
    component(&t, v);
  }
  if (t.oom) {
    gtext_allocator_free(&v->alloc, t.data);
    return GTEXT_CSS_E_OOM;
  }
  if (!t.data) {
    t.data = gtext_allocator_calloc(&v->alloc, 1, 1);
    if (!t.data) {
      return GTEXT_CSS_E_OOM;
    }
  }
  *out = t.data;
  *length = t.len;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status typed_transform_serialize(const GTEXT_Typed_Value * v, char ** out, size_t * length) {
  return typed_transform_serialize_decl(v, false, out, length);
}
