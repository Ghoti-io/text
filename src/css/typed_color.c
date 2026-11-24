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
 * CSSColorValue and its subclasses of CSS Typed OM (the draft's "CSSColorValue objects": the rectification of the channel types, the constructors and setters, `CSSColorValue.parse()`, and
 * "reify a color value"). The draft has no stringifier for them ("Issue: TODO add stringifiers"): they are written as the CSS function with the channels separated by spaces and the alpha after a
 * slash, left out when it is 100%.
 */

#include "css_internal.h"
#include "typed_internal.h"

#include <string.h>

#include <ghoti.io/text/css/css_color.h>
#include <ghoti.io/text/css/css_parse.h>

bool gtext_typed_is_color(const GTEXT_Typed_Value * value) {
  return value && value->kind >= GTEXT_TYPED_RGB && value->kind <= GTEXT_TYPED_COLOR;
}

/* ---- rectification -------------------------------------------------------------------------------------------------------------------------------- */

typedef enum { R_RGBCOMP, R_PERCENT, R_NUMBER, R_ANGLE } rectify_kind;

static bool is_none_text(const char * t, size_t n) {
  return n == 4 && (t[0] | 32) == 'n' && (t[1] | 32) == 'o' && (t[2] | 32) == 'n' && (t[3] | 32) == 'e';
}

/// "rectify a CSSColorRGBComp / CSSColorPercent / CSSColorNumber / CSSColorAngle": a retained numeric or keyword value, or GTEXT_CSS_E_SYNTAX.
static GTEXT_CSS_Status rectify_channel(const GTEXT_Allocator * a, const GTEXT_Typed_Channel * c, rectify_kind kind, GTEXT_Typed_Value ** out) {
  *out = NULL;
  if (!c) {
    return GTEXT_CSS_E_SYNTAX;   /* undefined is none of them */
  }
  switch (c->kind) {
  case GTEXT_TYPED_CHANNEL_NUMBER:
    switch (kind) {
    case R_RGBCOMP:
    case R_PERCENT: return gtext_typed_unit_new(a, c->number * 100, "percent", 7, out);
    case R_NUMBER: return gtext_typed_unit_new(a, c->number, "number", 6, out);
    default: return gtext_typed_unit_new(a, c->number, "deg", 3, out);
    }
  case GTEXT_TYPED_CHANNEL_STRING:
    if (!c->text && c->length) {
      return GTEXT_CSS_E_INVALID;
    }
    if (!is_none_text(c->text, c->length)) {
      return GTEXT_CSS_E_SYNTAX;   /* "rectifying a keywordish value" gives a keyword, and only none is one */
    }
    return gtext_typed_keyword_new(a, c->text, c->length, out);
  case GTEXT_TYPED_CHANNEL_VALUE: {
    GTEXT_Typed_Value * v = c->value;
    if (!v) {
      return GTEXT_CSS_E_SYNTAX;
    }
    if (v->kind == GTEXT_TYPED_KEYWORD) {
      if (!is_none_text(v->text, v->text_length)) {
        return GTEXT_CSS_E_SYNTAX;
      }
      *out = gtext_typed_retain(v);
      return GTEXT_CSS_OK;
    }
    if (!gtext_typed_is_numeric(v)) {
      return GTEXT_CSS_E_SYNTAX;
    }
    bool number = false, percent = false, angle = false;
    GTEXT_CSS_Status st = gtext_typed_numeric_matches(v, GTEXT_TYPED_BASE_COUNT, false, &number);
    if (st == GTEXT_CSS_OK) {
      st = gtext_typed_numeric_matches(v, GTEXT_TYPED_BASE_PERCENT, false, &percent);
    }
    if (st == GTEXT_CSS_OK) {
      st = gtext_typed_numeric_matches(v, GTEXT_TYPED_BASE_ANGLE, false, &angle);
    }
    if (st != GTEXT_CSS_OK) {
      return GTEXT_CSS_E_SYNTAX;
    }
    const bool ok = kind == R_RGBCOMP ? (number || percent) : kind == R_PERCENT ? percent : kind == R_NUMBER ? number : angle;
    if (!ok) {
      return GTEXT_CSS_E_SYNTAX;
    }
    *out = gtext_typed_retain(v);
    return GTEXT_CSS_OK;
  }
  }
  return GTEXT_CSS_E_INVALID;
}

/// The rectification each slot of each kind asks for; `alpha` is slot 3.
static rectify_kind slot_kind(GTEXT_Typed_Kind kind, size_t slot) {
  if (slot == 3) {
    return R_PERCENT;
  }
  switch (kind) {
  case GTEXT_TYPED_RGB: return R_RGBCOMP;
  case GTEXT_TYPED_HSL:
  case GTEXT_TYPED_HWB: return slot == 0 ? R_ANGLE : R_PERCENT;
  case GTEXT_TYPED_LAB:
  case GTEXT_TYPED_OKLAB: return slot == 0 ? R_PERCENT : R_NUMBER;
  case GTEXT_TYPED_LCH:
  case GTEXT_TYPED_OKLCH: return slot == 2 ? R_ANGLE : R_PERCENT;
  default: return R_PERCENT;   /* the channels of color() */
  }
}

/// The error of a channel the draft's IDL does not take at all: a `CSSHWB` hue is a `CSSNumericValue` (a TypeError for a number, a string or nothing).
static GTEXT_CSS_Status hwb_hue_check(const GTEXT_Typed_Channel * c) {
  return !c || c->kind != GTEXT_TYPED_CHANNEL_VALUE || !c->value || !gtext_typed_is_numeric(c->value) ? GTEXT_CSS_E_TYPE_ERROR : GTEXT_CSS_OK;
}

static GTEXT_CSS_Status rectify_slot(const GTEXT_Allocator * a, GTEXT_Typed_Kind kind, size_t slot, const GTEXT_Typed_Channel * c, GTEXT_Typed_Value ** out) {
  if (kind == GTEXT_TYPED_HWB && slot == 0) {
    const GTEXT_CSS_Status st = hwb_hue_check(c);
    if (st != GTEXT_CSS_OK) {
      *out = NULL;
      return st;
    }
  }
  return rectify_channel(a, c, slot_kind(kind, slot), out);
}

/* ---- the objects ---------------------------------------------------------------------------------------------------------------------------------- */

static size_t depth_of(const GTEXT_Typed_Value * v) {
  size_t d = 0;
  for (size_t i = 0; i < v->count; i++) {
    if (v->items[i]->depth > d) {
      d = v->items[i]->depth;
    }
  }
  return d + 1;
}

/// A color of `kind` that owns the `count` operands (the caller's references are given up, also on failure).
static GTEXT_CSS_Status take(const GTEXT_Allocator * a, GTEXT_Typed_Kind kind, GTEXT_Typed_Value ** items, size_t count, GTEXT_Typed_Value ** out) {
  GTEXT_Typed_Value * v = typed_node_new(a, kind);
  if (!v) {
    for (size_t i = 0; i < count; i++) {
      gtext_typed_release(items[i]);
    }
    return GTEXT_CSS_E_OOM;
  }
  v->items = gtext_allocator_calloc(&v->alloc, count, sizeof *v->items);
  if (!v->items) {
    gtext_typed_release(v);
    for (size_t i = 0; i < count; i++) {
      gtext_typed_release(items[i]);
    }
    return GTEXT_CSS_E_OOM;
  }
  for (size_t i = 0; i < count; i++) {
    v->items[i] = items[i];
  }
  v->count = count;
  v->depth = depth_of(v);
  if (v->depth > TYPED_MAX_DEPTH) {
    gtext_typed_release(v);
    return GTEXT_CSS_E_LIMIT_DEPTH;
  }
  *out = v;
  return GTEXT_CSS_OK;
}

static void release_all(GTEXT_Typed_Value ** items, size_t n) {
  for (size_t i = 0; i < n; i++) {
    gtext_typed_release(items[i]);
  }
}

GTEXT_CSS_Status gtext_typed_color_new(const GTEXT_Allocator * allocator, GTEXT_Typed_Kind kind, const GTEXT_Typed_Channel * c0, const GTEXT_Typed_Channel * c1, const GTEXT_Typed_Channel * c2,
    const GTEXT_Typed_Channel * alpha, GTEXT_Typed_Value ** out) {
  if (!out || kind < GTEXT_TYPED_RGB || kind > GTEXT_TYPED_OKLCH) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_Typed_Channel * in[4] = {c0, c1, c2, alpha};
  GTEXT_Typed_Value * items[4] = {NULL, NULL, NULL, NULL};
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  for (size_t i = 0; i < 4 && st == GTEXT_CSS_OK; i++) {
    if (i == 3 && !alpha) {
      st = gtext_typed_unit_new(allocator, 100, "percent", 7, &items[3]);   /* "optional alpha = 1": a CSSColorPercent of 1 is 100% */
    }
    else {
      st = rectify_slot(allocator, kind, i, in[i], &items[i]);
    }
  }
  if (st != GTEXT_CSS_OK) {
    release_all(items, 4);
    return st;
  }
  return take(allocator, kind, items, 4, out);
}

GTEXT_CSS_Status gtext_typed_color_function_new(const GTEXT_Allocator * allocator, const GTEXT_Typed_Channel * color_space, const GTEXT_Typed_Channel * channels, size_t count,
    const GTEXT_Typed_Channel * alpha, GTEXT_Typed_Value ** out) {
  if (!out || !color_space || (!channels && count)) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Value ** items = gtext_allocator_calloc(allocator ? allocator : gtext_allocator_default(), count + 2, sizeof *items);
  if (!items) {
    return GTEXT_CSS_E_OOM;
  }
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  /* "rectify a keywordish value": a string is a keyword, a keyword value is itself */
  if (color_space->kind == GTEXT_TYPED_CHANNEL_NUMBER || (color_space->kind == GTEXT_TYPED_CHANNEL_VALUE && (!color_space->value || color_space->value->kind != GTEXT_TYPED_KEYWORD))) {
    st = GTEXT_CSS_E_TYPE_ERROR;
  }
  else if (color_space->kind == GTEXT_TYPED_CHANNEL_STRING) {
    st = gtext_typed_keyword_new(allocator, color_space->text, color_space->length, &items[0]);
  }
  else {
    items[0] = gtext_typed_retain(color_space->value);
  }
  if (st == GTEXT_CSS_OK) {
    st = alpha ? rectify_channel(allocator, alpha, R_PERCENT, &items[1]) : gtext_typed_unit_new(allocator, 100, "percent", 7, &items[1]);
  }
  for (size_t i = 0; i < count && st == GTEXT_CSS_OK; i++) {
    st = rectify_channel(allocator, &channels[i], R_PERCENT, &items[2 + i]);
  }
  if (st != GTEXT_CSS_OK) {
    release_all(items, count + 2);
    gtext_allocator_free(allocator ? allocator : gtext_allocator_default(), items);
    return st;
  }
  const GTEXT_CSS_Status made = take(allocator, GTEXT_TYPED_COLOR, items, count + 2, out);
  gtext_allocator_free(allocator ? allocator : gtext_allocator_default(), items);
  return made;
}

/// The index in `items` of a slot: a `CSSColor` keeps the space and the alpha in front of its channels.
static size_t item_index(const GTEXT_Typed_Value * c, size_t slot, bool * ok) {
  *ok = true;
  if (c->kind == GTEXT_TYPED_COLOR) {
    if (slot == 3) {
      return 1;
    }
    *ok = slot + 2 < c->count;
    return slot + 2;
  }
  *ok = slot < 4;
  return slot;
}

GTEXT_Typed_Value * gtext_typed_color_get(const GTEXT_Typed_Value * color, size_t slot) {
  if (!gtext_typed_is_color(color)) {
    return NULL;
  }
  bool ok;
  const size_t i = item_index(color, slot, &ok);
  return ok ? color->items[i] : NULL;
}

GTEXT_CSS_Status gtext_typed_color_set(GTEXT_Typed_Value * color, size_t slot, const GTEXT_Typed_Channel * value) {
  if (!gtext_typed_is_color(color)) {
    return GTEXT_CSS_E_INVALID;
  }
  bool ok;
  const size_t i = item_index(color, slot, &ok);
  if (!ok) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Value * made = NULL;
  const GTEXT_CSS_Status st = rectify_slot(&color->alloc, color->kind, slot, value, &made);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  gtext_typed_release(color->items[i]);
  color->items[i] = made;
  color->depth = depth_of(color);
  return GTEXT_CSS_OK;
}

GTEXT_Typed_Value * gtext_typed_color_space(const GTEXT_Typed_Value * color) {
  return color && color->kind == GTEXT_TYPED_COLOR ? color->items[0] : NULL;
}

GTEXT_CSS_Status gtext_typed_color_set_space(GTEXT_Typed_Value * color, const GTEXT_Typed_Channel * color_space) {
  if (!color || color->kind != GTEXT_TYPED_COLOR || !color_space) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Value * made = NULL;
  if (color_space->kind == GTEXT_TYPED_CHANNEL_STRING) {
    const GTEXT_CSS_Status st = gtext_typed_keyword_new(&color->alloc, color_space->text, color_space->length, &made);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
  }
  else if (color_space->kind == GTEXT_TYPED_CHANNEL_VALUE && color_space->value && color_space->value->kind == GTEXT_TYPED_KEYWORD) {
    made = gtext_typed_retain(color_space->value);
  }
  else {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  gtext_typed_release(color->items[0]);
  color->items[0] = made;
  return GTEXT_CSS_OK;
}

size_t gtext_typed_color_channel_count(const GTEXT_Typed_Value * color) {
  return color && color->kind == GTEXT_TYPED_COLOR ? color->count - 2 : 0;
}

GTEXT_CSS_Status gtext_typed_color_channel_set(GTEXT_Typed_Value * color, size_t index, const GTEXT_Typed_Channel * value) {
  if (!color || color->kind != GTEXT_TYPED_COLOR || !value) {
    return GTEXT_CSS_E_INVALID;
  }
  const size_t n = color->count - 2;
  if (index > n) {
    return GTEXT_CSS_E_RANGE_ERROR;
  }
  GTEXT_Typed_Value * made = NULL;
  GTEXT_CSS_Status st = rectify_channel(&color->alloc, value, R_PERCENT, &made);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (index == n) {
    GTEXT_Typed_Value ** grown = gtext_allocator_realloc(&color->alloc, color->items, (color->count + 1) * sizeof *grown);
    if (!grown) {
      gtext_typed_release(made);
      return GTEXT_CSS_E_OOM;
    }
    color->items = grown;
    color->items[color->count++] = made;
  }
  else {
    gtext_typed_release(color->items[2 + index]);
    color->items[2 + index] = made;
  }
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_color_channel_delete(GTEXT_Typed_Value * color, size_t index) {
  if (!color || color->kind != GTEXT_TYPED_COLOR) {
    return GTEXT_CSS_E_INVALID;
  }
  if (index >= color->count - 2) {
    return GTEXT_CSS_E_RANGE_ERROR;
  }
  gtext_typed_release(color->items[2 + index]);
  memmove(&color->items[2 + index], &color->items[3 + index], (color->count - 3 - index) * sizeof *color->items);
  color->count--;
  return GTEXT_CSS_OK;
}

/* ---- serialization -------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  const GTEXT_Allocator * a;
  char * data;
  size_t len, cap;
  bool oom;
} out_text;

static void put(out_text * t, const char * s, size_t n) {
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

/// A channel's own serialization.
static void put_value(out_text * t, const GTEXT_Typed_Value * v) {
  char * s = NULL;
  size_t n = 0;
  if (gtext_typed_to_string(v, &s, &n) != GTEXT_CSS_OK) {
    t->oom = true;
    return;
  }
  put(t, s, n);
  gtext_typed_string_free(t->a, s);
}

GTEXT_CSS_Status typed_color_serialize(const GTEXT_Typed_Value * v, char ** out, size_t * length) {
  static const char * const names[] = {"rgb", "hsl", "hwb", "lab", "lch", "oklab", "oklch", "color"};
  const char * name = names[v->kind - GTEXT_TYPED_RGB];
  out_text t = {&v->alloc, NULL, 0, 0, false};
  put(&t, name, strlen(name));
  put(&t, "(", 1);
  const size_t first = v->kind == GTEXT_TYPED_COLOR ? 2 : 0;
  const size_t last = v->kind == GTEXT_TYPED_COLOR ? v->count : 3;
  bool spaced = false;
  if (v->kind == GTEXT_TYPED_COLOR) {
    put(&t, v->items[0]->text, v->items[0]->text_length);
    spaced = true;
  }
  for (size_t i = first; i < last; i++) {
    if (spaced) {
      put(&t, " ", 1);
    }
    spaced = true;
    put_value(&t, v->items[i]);
  }
  const GTEXT_Typed_Value * alpha = v->kind == GTEXT_TYPED_COLOR ? v->items[1] : v->items[3];
  if (!(alpha->kind == GTEXT_TYPED_UNIT && alpha->number == 100 && strcmp(alpha->unit, "percent") == 0)) {
    put(&t, " / ", 3);
    put_value(&t, alpha);
  }
  put(&t, ")", 1);
  if (t.oom) {
    gtext_allocator_free(&v->alloc, t.data);
    return GTEXT_CSS_E_OOM;
  }
  *out = t.data;
  *length = t.len;
  return GTEXT_CSS_OK;
}

/* ---- "reify a color value" and CSSColorValue.parse() --------------------------------------------------------------------------------------------- */

/// A channel as the page of the color gave it: a number, a percentage, an angle (degrees), none, a calculation. GTEXT_CSS_E_UNSUPPORTED for a channel keyword of a relative color.
static GTEXT_CSS_Status reify_component(const GTEXT_Allocator * a, const GTEXT_CSS_Color_Component * c, bool hue, GTEXT_Typed_Value ** out) {
  switch (c->kind) {
  case GTEXT_CSS_COMP_NUMBER: return hue ? gtext_typed_unit_new(a, c->value, "deg", 3, out) : gtext_typed_unit_new(a, c->value, "number", 6, out);   /* a hue written as a number is in degrees */
  case GTEXT_CSS_COMP_PERCENT: return gtext_typed_unit_new(a, c->value, "percent", 7, out);
  case GTEXT_CSS_COMP_ANGLE: return gtext_typed_unit_new(a, c->value, "deg", 3, out);
  case GTEXT_CSS_COMP_NONE: return gtext_typed_keyword_new(a, "none", 4, out);
  case GTEXT_CSS_COMP_MATH: return c->math ? typed_reify_math(a, c->math, out) : GTEXT_CSS_E_INVALID;
  default: return GTEXT_CSS_E_UNSUPPORTED;
  }
}

/// The alpha of a color, as a percentage when it is a number.
static GTEXT_CSS_Status reify_alpha(const GTEXT_Allocator * a, const GTEXT_CSS_Color * c, GTEXT_Typed_Value ** out) {
  if (!c->alpha_written) {
    return gtext_typed_unit_new(a, 100, "percent", 7, out);
  }
  if (c->alpha.kind == GTEXT_CSS_COMP_NUMBER) {
    return gtext_typed_unit_new(a, c->alpha.value * 100, "percent", 7, out);
  }
  return reify_component(a, &c->alpha, false, out);
}

static GTEXT_CSS_Status style_of_color(const GTEXT_Allocator * a, const GTEXT_CSS_Color * c, GTEXT_Typed_Value ** out) {
  char * text = NULL;
  size_t n = 0;
  GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
  so.allocator = a;
  GTEXT_CSS_Status st = gtext_css_color_serialize_buffer(c, &so, &text, &n);
  if (st == GTEXT_CSS_OK) {
    st = gtext_typed_style_new(a, "", 0, text, n, out);
    gtext_css_serialize_buffer_free(&so, text);
  }
  return st;
}

static GTEXT_CSS_Status reify_color(const GTEXT_Allocator * a, const GTEXT_CSS_Color * c, GTEXT_Typed_Value ** out) {
  GTEXT_Typed_Value * items[16];
  size_t n = 0;
  GTEXT_Typed_Kind kind = GTEXT_TYPED_RGB;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  if (c->kind == GTEXT_CSS_COLOR_KEYWORD) {
    if (c->keyword == GTEXT_CSS_COLOR_KW_TRANSPARENT) {
      for (int i = 0; i < 3 && st == GTEXT_CSS_OK; i++) {
        st = gtext_typed_unit_new(a, 0, "number", 6, &items[n]);
        n += st == GTEXT_CSS_OK;
      }
      if (st == GTEXT_CSS_OK) {
        st = gtext_typed_unit_new(a, 0, "percent", 7, &items[n]);
        n += st == GTEXT_CSS_OK;
      }
    }
    else if (c->keyword == GTEXT_CSS_COLOR_KW_NAMED && c->component_count == 3) {
      for (size_t i = 0; i < 3 && st == GTEXT_CSS_OK; i++) {
        st = reify_component(a, &c->components[i], false, &items[n]);
        n += st == GTEXT_CSS_OK;
      }
      if (st == GTEXT_CSS_OK) {
        st = gtext_typed_unit_new(a, 100, "percent", 7, &items[n]);
        n += st == GTEXT_CSS_OK;
      }
    }
    else {
      /* any other color keyword: "reify an identifier" */
      return gtext_typed_keyword_new(a, c->name.data, c->name.length, out);
    }
    if (st != GTEXT_CSS_OK) {
      release_all(items, n);
      return st;
    }
    return take(a, GTEXT_TYPED_RGB, items, 4, out);
  }
  if (c->kind != GTEXT_CSS_COLOR_HEX && c->kind != GTEXT_CSS_COLOR_FUNCTION) {
    return style_of_color(a, c, out);   /* color-mix(), light-dark()...: no class */
  }
  if (c->origin || c->has_unresolved) {
    return style_of_color(a, c, out);   /* a relative color, a channel keyword: no object can hold it */
  }
  size_t channels = 3;
  if (c->kind == GTEXT_CSS_COLOR_HEX) {
    kind = GTEXT_TYPED_RGB;
  }
  else {
    switch (c->function) {
    case GTEXT_CSS_COLOR_FN_RGB: kind = GTEXT_TYPED_RGB; break;
    case GTEXT_CSS_COLOR_FN_HSL: kind = GTEXT_TYPED_HSL; break;
    case GTEXT_CSS_COLOR_FN_HWB: kind = GTEXT_TYPED_HWB; break;
    case GTEXT_CSS_COLOR_FN_LAB: kind = GTEXT_TYPED_LAB; break;
    case GTEXT_CSS_COLOR_FN_LCH: kind = GTEXT_TYPED_LCH; break;
    case GTEXT_CSS_COLOR_FN_OKLAB: kind = GTEXT_TYPED_OKLAB; break;
    case GTEXT_CSS_COLOR_FN_OKLCH: kind = GTEXT_TYPED_OKLCH; break;
    case GTEXT_CSS_COLOR_FN_COLOR:
      kind = GTEXT_TYPED_COLOR;
      channels = c->component_count;
      break;
    default: return style_of_color(a, c, out);
    }
  }
  if (c->component_count != channels || channels + 2 > 16) {
    return style_of_color(a, c, out);
  }
  GTEXT_Typed_Value * space = NULL;
  if (kind == GTEXT_TYPED_COLOR) {
    const char * name = c->space == GTEXT_CSS_SPACE_CUSTOM ? NULL : gtext_css_color_space_name(c->space);
    st = name ? gtext_typed_keyword_new(a, name, strlen(name), &space) : GTEXT_CSS_E_UNSUPPORTED;
    if (st != GTEXT_CSS_OK && st != GTEXT_CSS_E_UNSUPPORTED) {
      return st;
    }
    if (st == GTEXT_CSS_E_UNSUPPORTED) {
      return style_of_color(a, c, out);   /* a custom color space: a --name: no class */
    }
  }
  GTEXT_Typed_Value * alpha = NULL;
  st = reify_alpha(a, c, &alpha);
  for (size_t i = 0; i < channels && st == GTEXT_CSS_OK; i++) {
    const bool hue = ((kind == GTEXT_TYPED_HSL || kind == GTEXT_TYPED_HWB) && i == 0) || ((kind == GTEXT_TYPED_LCH || kind == GTEXT_TYPED_OKLCH) && i == 2);
    st = reify_component(a, &c->components[i], hue, &items[n]);
    n += st == GTEXT_CSS_OK;
  }
  if (st == GTEXT_CSS_E_UNSUPPORTED) {
    release_all(items, n);
    gtext_typed_release(space);
    gtext_typed_release(alpha);
    return style_of_color(a, c, out);
  }
  if (st != GTEXT_CSS_OK) {
    release_all(items, n);
    gtext_typed_release(space);
    gtext_typed_release(alpha);
    return st;
  }
  if (kind == GTEXT_TYPED_COLOR) {
    GTEXT_Typed_Value * all[16];
    all[0] = space;
    all[1] = alpha;
    for (size_t i = 0; i < n; i++) {
      all[2 + i] = items[i];
    }
    return take(a, kind, all, n + 2, out);
  }
  items[3] = alpha;
  return take(a, kind, items, 4, out);
}

GTEXT_CSS_Status gtext_typed_color_parse(const GTEXT_Allocator * allocator, const char * text, size_t length, GTEXT_Typed_Value ** out) {
  if (!out || (!text && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  GTEXT_CSS_Parse_Options po = gtext_css_parse_options_default();
  po.allocator = a;
  GTEXT_CSS_Tree * tree = NULL;
  GTEXT_CSS_Status st = gtext_css_parse_component_value(text ? text : "", length, &po, &tree, NULL);
  if (st != GTEXT_CSS_OK || !tree || tree->value_count != 1) {
    gtext_css_tree_free(tree);
    return st == GTEXT_CSS_OK || st == GTEXT_CSS_E_SYNTAX ? GTEXT_CSS_E_SYNTAX : st;
  }
  GTEXT_CSS_Color_Options co = gtext_css_color_options_default();
  co.allocator = a;
  bool valid = false;
  GTEXT_CSS_Color * color = NULL;
  st = gtext_css_color_parse(&tree->values[0], &co, &valid, &color, NULL);
  if (st == GTEXT_CSS_OK && !valid) {
    st = GTEXT_CSS_E_SYNTAX;
  }
  if (st == GTEXT_CSS_OK) {
    st = reify_color(a, color, out);
  }
  gtext_css_color_free(color);
  gtext_css_tree_free(tree);
  return st;
}
