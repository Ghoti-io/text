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
 * The combination of two computed values by their type (Web Animations 1, "Combining effects"; CSS Values 4, "Combining values: interpolation, addition, and accumulation").
 *
 * **By computed value type.** Two values of one shape are combined leaf by leaf: a number, an integer, a percentage and a dimension by arithmetic on the number (an integer is
 * rounded), a length with a percentage (or a calculation) by a `calc()` that the computed layer simplifies, a color premultiplied in sRGB (legacy colors) or in Oklab (the others),
 * and a list, a function or a block by its items. A pair of another shape, or one whose keywords, strings or identifiers differ, is discrete: "flips at 50%". The result is written as
 * the text of a value, which the caller declares in the animation origin and the computed layer computes.
 */

#include <stdio.h>
#include <string.h>

#include <ghoti.io/math/basic.h>
#include <ghoti.io/math/elementary.h>

#include "css_anim_internal.h"
#include "css_compute_internal.h"
#include "css_readings.h"
#include "css_shorthand_internal.h"

#define MAX_DEPTH 48

typedef struct {
  css_vb vb;
  css_blend_op op;
  double p;
  const GTEXT_CSS_Value * current;   ///< The element's `color`, or NULL.
  GTEXT_CSS_Status status;
} bctx;

/* ---- the shape of two values ---------------------------------------------------------------------------------------------------------------------- */

static bool same_text(const GTEXT_CSS_String * a, const GTEXT_CSS_String * b) {
  if (a->length != b->length) {
    return false;
  }
  for (size_t i = 0; i < a->length; i++) {
    char x = a->data[i], y = b->data[i];
    if (x >= 'A' && x <= 'Z') {
      x = (char)(x + 32);
    }
    if (y >= 'A' && y <= 'Z') {
      y = (char)(y + 32);
    }
    if (x != y) {
      return false;
    }
  }
  return true;
}

static bool exact_text(const GTEXT_CSS_String * a, const GTEXT_CSS_String * b) {
  return a->length == b->length && (a->length == 0 || memcmp(a->data, b->data, a->length) == 0);
}

/// `currentcolor`, as a color value or as a keyword.
static bool is_current(const GTEXT_CSS_Value * v) {
  static const char word[] = "currentcolor";
  if ((v->kind != GTEXT_CSS_VAL_COLOR && v->kind != GTEXT_CSS_VAL_KEYWORD) || v->text.length != sizeof word - 1) {
    return false;
  }
  GTEXT_CSS_String w = {word, sizeof word - 1};
  return same_text(&v->text, &w);
}

static bool color_like(const GTEXT_CSS_Value * v) {
  return v->kind == GTEXT_CSS_VAL_COLOR || is_current(v);
}

static bool is_length_unit(GTEXT_CSS_Unit u) {
  return gtext_css_unit_type(u) == GTEXT_CSS_UNIT_TYPE_LENGTH;
}

/// A value that is a length or a percentage or a calculation of them: the pair that makes `calc()` of two different kinds.
static bool is_lp(const GTEXT_CSS_Value * v) {
  if (v->math) {
    return true;
  }
  return v->kind == GTEXT_CSS_VAL_PERCENTAGE || (v->kind == GTEXT_CSS_VAL_DIMENSION && is_length_unit(v->unit)) || (v->kind == GTEXT_CSS_VAL_ZERO && (v->flags & GTEXT_CSS_VFLAG_ZERO_LENGTH));
}

static bool is_plain_number(const GTEXT_CSS_Value * v) {
  return !v->math && (v->kind == GTEXT_CSS_VAL_NUMBER || v->kind == GTEXT_CSS_VAL_INTEGER || v->kind == GTEXT_CSS_VAL_PERCENTAGE || v->kind == GTEXT_CSS_VAL_ZERO || v->kind == GTEXT_CSS_VAL_DIMENSION);
}

/// The number a ratio is (its first term over its second), or 0 for a degenerate ratio (a term that is zero, negative or not finite: "a ratio is degenerate if either of its numbers is zero or infinite").
static double ratio_value(const GTEXT_CSS_Value * v) {
  const double x = v->number, y = v->number2;
  if (!(x > 0.0) || !(y > 0.0) || x > 1e300 || y > 1e300) {
    return 0.0;
  }
  const double r = x / y;
  return r > 0.0 && r < 1e300 ? r : 0.0;
}

static bool compat(const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b, int depth, css_blend_op op) {
  if (depth > MAX_DEPTH) {
    return false;
  }
  if (is_lp(a) && is_lp(b)) {
    return true;
  }
  if (color_like(a) && color_like(b)) {
    return true;
  }
  if (a->math || b->math) {
    return a->kind == b->kind && a->math && b->math;
  }
  if (a->kind != b->kind) {
    /* a unitless zero is a number as well as a length */
    return (a->kind == GTEXT_CSS_VAL_ZERO && b->kind == GTEXT_CSS_VAL_NUMBER) || (a->kind == GTEXT_CSS_VAL_NUMBER && b->kind == GTEXT_CSS_VAL_ZERO);
  }
  switch (a->kind) {
    case GTEXT_CSS_VAL_KEYWORD:
      return same_text(&a->text, &b->text);
    case GTEXT_CSS_VAL_CUSTOM_IDENT:
    case GTEXT_CSS_VAL_DASHED_IDENT:
    case GTEXT_CSS_VAL_STRING:
    case GTEXT_CSS_VAL_URL:
    case GTEXT_CSS_VAL_UNPARSED:
    case GTEXT_CSS_VAL_PENDING:
    case GTEXT_CSS_VAL_TOKEN:
      return exact_text(&a->text, &b->text);
    case GTEXT_CSS_VAL_NUMBER:
    case GTEXT_CSS_VAL_INTEGER:
    case GTEXT_CSS_VAL_PERCENTAGE:
    case GTEXT_CSS_VAL_ZERO:
      return true;
    case GTEXT_CSS_VAL_DIMENSION: {
      if (a->unit == b->unit) {
        return a->unit != GTEXT_CSS_UNIT_NONE;
      }
      const GTEXT_CSS_Unit_Type t = gtext_css_unit_type(a->unit);
      return t != GTEXT_CSS_UNIT_TYPE_NONE && t == gtext_css_unit_type(b->unit) && gtext_css_unit_is_absolute(a->unit) && gtext_css_unit_is_absolute(b->unit) &&
          t != GTEXT_CSS_UNIT_TYPE_FLEX;
    }
    case GTEXT_CSS_VAL_COLOR:
      return true;
    case GTEXT_CSS_VAL_LIST:
      if (a->separator != b->separator || a->child_count != b->child_count) {
        return false;
      }
      for (size_t i = 0; i < a->child_count; i++) {
        if (!compat(&a->children[i], &b->children[i], depth + 1, op)) {
          return false;
        }
      }
      return true;
    case GTEXT_CSS_VAL_FUNCTION:
    case GTEXT_CSS_VAL_BLOCK:
      if (!same_text(&a->text, &b->text) || a->child_count != b->child_count) {
        return false;
      }
      for (size_t i = 0; i < a->child_count; i++) {
        if (!compat(&a->children[i], &b->children[i], depth + 1, op)) {
          return false;
        }
      }
      return true;
    case GTEXT_CSS_VAL_RATIO:
      /* Values 4, "Combination of <ratio>": interpolated over the logarithm of the number a ratio is; "if either ratio is degenerate, the values cannot be interpolated", and "addition of
         ratios is not possible" */
      return op == CSS_BLEND_LERP && !a->child_count && !b->child_count && ratio_value(a) > 0.0 && ratio_value(b) > 0.0;
    default:
      return false;   /* a unicode range ...: discrete */
  }
}

/// Whether a length-percentage value has a percentage in it: a percentage, or a calculation that the parser found one in.
static bool has_percentage(const GTEXT_CSS_Value * v) {
  return v->math ? (v->flags & GTEXT_CSS_VFLAG_MATH_PERCENT) != 0 : v->kind == GTEXT_CSS_VAL_PERCENTAGE;
}

/// Whether two values that are combined have, at some leaf, a percentage on one side and a length on the other: the leaf is then a calculation of both whatever the progress, which keeps
/// the percentage even where its share is nothing.
static bool mixes_percentage(const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b, int depth) {
  if (depth > MAX_DEPTH) {
    return false;
  }
  if (is_lp(a) && is_lp(b) && has_percentage(a) != has_percentage(b)) {
    return true;
  }
  if (a->kind == b->kind && (a->kind == GTEXT_CSS_VAL_LIST || a->kind == GTEXT_CSS_VAL_FUNCTION || a->kind == GTEXT_CSS_VAL_BLOCK) && a->child_count == b->child_count) {
    for (size_t i = 0; i < a->child_count; i++) {
      if (mixes_percentage(&a->children[i], &b->children[i], depth + 1)) {
        return true;
      }
    }
  }
  return false;
}

bool css_interp_compatible(const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b) {
  return a && b && compat(a, b, 0, CSS_BLEND_LERP);
}

/* ---- arithmetic -------------------------------------------------------------------------------------------------------------------------------- */

static double comb(const bctx * c, double a, double b) {
  return c->op == CSS_BLEND_LERP ? a + (b - a) * c->p : a + b;
}

static double clamp(double v, double lo, double hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

/// A number as the shortest digits that read back as the same double (the math library's), NUL-terminated; `cap` is at least 40.
static size_t num_text(char * buf, size_t cap, double v) {
  (void)cap;
  const size_t n = css_exact_number(v, buf);
  buf[n] = '\0';
  return n;
}

static void free_text(const GTEXT_Allocator * alloc, char * text) {
  GTEXT_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = alloc;
  gtext_css_serialize_buffer_free(&so, text);
}

static char * value_text(const GTEXT_Allocator * alloc, const GTEXT_CSS_Value * v, size_t * length) {
  GTEXT_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = alloc;
  char * out = NULL;
  size_t n = 0;
  if (gtext_css_serialize_value_buffer(v, &so, &out, &n) != GTEXT_CSS_OK) {
    return NULL;
  }
  *length = n;
  return out;
}

/* ---- the leaves -------------------------------------------------------------------------------------------------------------------------------- */

static GTEXT_CSS_Value * text_node(bctx * c, const char * text, size_t n) {
  GTEXT_CSS_Value * v = css_vb_value(&c->vb);
  if (!v) {
    return NULL;
  }
  v->kind = GTEXT_CSS_VAL_UNPARSED;
  v->text.data = css_vb_str(&c->vb, text, n);
  v->text.length = n;
  return v->text.data ? v : NULL;
}

/// Whether a value that is combined at a weight is a length that is nothing in the result: a length (not a percentage, and not a calculation that has one) whose share is zero, or a plain length
/// that is zero.
static bool zero_length(const GTEXT_CSS_Value * v, double weight) {
  if (!is_lp(v) || has_percentage(v)) {
    return false;
  }
  const bool plain = !v->math && ((v->kind == GTEXT_CSS_VAL_DIMENSION && is_length_unit(v->unit)) || (v->kind == GTEXT_CSS_VAL_ZERO && (v->flags & GTEXT_CSS_VFLAG_ZERO_LENGTH)));
  return weight == 0.0 || (plain && v->number == 0.0);
}

/// A calculation of a pair that is a length and a percentage in some order: `calc((a) * wa + (b) * wb)` for the computed layer to simplify.
static const GTEXT_CSS_Value * calc_node(bctx * c, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b) {
  size_t na = 0, nb = 0;
  const GTEXT_Allocator * al = &c->vb.alloc;
  char * ta = value_text(al, a, &na);
  char * tb = value_text(al, b, &nb);
  if (!ta || !tb) {
    free_text(al, ta);
    free_text(al, tb);
    css_vb_fail(&c->vb, GTEXT_CSS_E_OOM);
    return NULL;
  }
  const double wa = c->op == CSS_BLEND_LERP ? 1.0 - c->p : 1.0;
  const double wb = c->op == CSS_BLEND_LERP ? c->p : 1.0;
  /* a length that is nothing in the result is not in it (`100%` and not `calc(0px + 100%)` for `10px` and `100%` at the end), where a percentage that is nothing stays (`calc(10px + 0%)` at the start):
     the result is a length-percentage because one of the two was, and both engines write it so */
  const bool drop_a = zero_length(a, wa) && !zero_length(b, wb), drop_b = zero_length(b, wb) && !zero_length(a, wa);
  if (drop_a || drop_b) {
    const GTEXT_CSS_Value * keep = drop_a ? b : a;
    const double w = drop_a ? wb : wa;
    char one[64];
    const size_t lo = num_text(one, sizeof one, w);
    size_t nk = 0;
    char * tk = value_text(al, keep, &nk);
    if (!tk) {
      css_vb_fail(&c->vb, GTEXT_CSS_E_OOM);
      return NULL;
    }
    char * single = gtext_allocator_malloc(al, 5 + 1 + nk + 4 + lo + 1 + 1);
    if (!single) {
      free_text(al, tk);
      css_vb_fail(&c->vb, GTEXT_CSS_E_OOM);
      return NULL;
    }
    size_t k = 0;
    memcpy(single, "calc((", 6);
    k = 6;
    memcpy(single + k, tk, nk);
    k += nk;
    memcpy(single + k, ") * ", 4);
    k += 4;
    memcpy(single + k, one, lo);
    k += lo;
    single[k++] = ')';
    free_text(al, ta);
    free_text(al, tb);
    free_text(al, tk);
    GTEXT_CSS_Value * v1 = text_node(c, single, k);
    gtext_allocator_free(al, single);
    return v1;
  }
  char na_[64], nb_[64];
  const size_t la = num_text(na_, sizeof na_, wa), lb = num_text(nb_, sizeof nb_, wb);
  const size_t total = 5 + 2 + na + 4 + la + 3 + 2 + nb + 4 + lb + 2 + 1;
  char * buf = gtext_allocator_malloc(al, total + 1);
  if (!buf) {
    free_text(al, ta);
    free_text(al, tb);
    css_vb_fail(&c->vb, GTEXT_CSS_E_OOM);
    return NULL;
  }
  size_t at = 0;
#define PUT(s, n) (memcpy(buf + at, (s), (n)), at += (n))
  PUT("calc(", 5);
  PUT("(", 1);
  PUT(ta, na);
  PUT(") * ", 4);
  PUT(na_, la);
  PUT(" + ", 3);
  PUT("(", 1);
  PUT(tb, nb);
  PUT(") * ", 4);
  PUT(nb_, lb);
  PUT(")", 1);
#undef PUT
  free_text(al, ta);
  free_text(al, tb);
  GTEXT_CSS_Value * v = text_node(c, buf, at);
  gtext_allocator_free(al, buf);
  return v;
}

/// The color a value stands for when it is combined: the element's own for `currentcolor` ("Interpolating to or from currentcolor is possible. The numerical value used for this
/// purpose is the used value", Color 4).
static const GTEXT_CSS_Value * used_color(const bctx * c, const GTEXT_CSS_Value * v) {
  return is_current(v) && c->current && c->current->kind == GTEXT_CSS_VAL_COLOR && !is_current(c->current) ? c->current : v;
}

static const GTEXT_CSS_Value * color_node(bctx * c, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b) {
  double ra[4], rb[4];
  char buf[200];
  a = used_color(c, a);
  b = used_color(c, b);
  if (a->color && b->color && gtext_css_color_srgb(a->color, ra) && gtext_css_color_srgb(b->color, rb)) {
    /* "premultiplied" legacy sRGB interpolation, as both browsers do for colors written as rgb(), hsl(), hex and names */
    const double alpha = clamp(comb(c, ra[3], rb[3]), 0.0, 1.0);
    double ch[3] = {0, 0, 0};
    if (alpha > 0.0) {
      for (int i = 0; i < 3; i++) {
        ch[i] = clamp(comb(c, ra[i] * ra[3], rb[i] * rb[3]) / alpha, 0.0, 255.0);
        if (GTEXT_CSS_READING_ANIMATED_SRGB_ROUNDED) {
          ch[i] = gmath_floor(ch[i] + 0.5);   /* to a whole 8-bit value, a half rounded towards +infinity ("rounded towards +∞, not truncated", Color 4) */
        }
      }
    }
    memcpy(buf, "rgb(", 4);
    size_t at = 4;
    for (int i = 0; i < 3; i++) {
      at += num_text(buf + at, 40, ch[i]);
      buf[at++] = i < 2 ? ' ' : (alpha < 1.0 ? ' ' : ')');
      if (i == 2 && alpha < 1.0) {
        buf[at++] = '/';
        buf[at++] = ' ';
        at += num_text(buf + at, 40, alpha);
        buf[at++] = ')';
      }
    }
    return text_node(c, buf, at);
  }
  if (c->op != CSS_BLEND_LERP) {
    return b;   /* "replace": addition of colors outside legacy sRGB is not made here */
  }
  /* any other pair is mixed in Oklab, which is what Color 4 gives the animation of colors that are not both legacy */
  const double p = clamp(c->p, 0.0, 1.0);
  char pa[64], pb[64];
  num_text(pa, sizeof pa, (1.0 - p) * 100.0);
  num_text(pb, sizeof pb, p * 100.0);
  const char * head = "color-mix(in oklab, ";
  char * big = gtext_allocator_malloc(&c->vb.alloc, a->text.length + b->text.length + 160);
  if (!big) {
    css_vb_fail(&c->vb, GTEXT_CSS_E_OOM);
    return NULL;
  }
  size_t at = 0;
#define PUT(s, n) (memcpy(big + at, (s), (n)), at += (n))
  PUT(head, strlen(head));
  PUT(a->text.data, a->text.length);
  PUT(" ", 1);
  PUT(pa, strlen(pa));
  PUT("%, ", 3);
  PUT(b->text.data, b->text.length);
  PUT(" ", 1);
  PUT(pb, strlen(pb));
  PUT("%)", 2);
#undef PUT
  GTEXT_CSS_Value * v = text_node(c, big, at);
  gtext_allocator_free(&c->vb.alloc, big);
  return v;
}

/// Whether the function has this name (ASCII case-insensitive).
static bool fn_is(const GTEXT_CSS_Value * f, const char * name) {
  const size_t n = strlen(name);
  if (f->text.length != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    char c = f->text.data[i];
    if (c >= 'A' && c <= 'Z') {
      c = (char)(c + 32);
    }
    if (c != name[i]) {
      return false;
    }
  }
  return true;
}

/// Clamp the numbers of the lists of a function's arguments that are radii, in the order they are written: `in_radii` starts true for the arguments of circle() and ellipse(), which end at the
/// literal `at`, and false for inset(), rect() and xywh(), whose radii follow the literal `round` (a literal of the grammar is a keyword or a preserved token, inside lists as the grammar
/// nests them).
static void clamp_walk(GTEXT_CSS_Value * list, bool circular, bool rounded, bool * in_radii) {
  for (size_t i = 0; i < list->child_count; i++) {
    /* a node of the value being built here, owned by its builder: not the caller's */
    GTEXT_CSS_Value * k = (GTEXT_CSS_Value *)(uintptr_t)&list->children[i];
    switch (k->kind) {
      case GTEXT_CSS_VAL_KEYWORD:
      case GTEXT_CSS_VAL_TOKEN:
        if (circular && k->text.length == 2 && k->text.data[0] == 'a' && k->text.data[1] == 't') {
          *in_radii = false;
        }
        else if (rounded && k->text.length == 5 && memcmp(k->text.data, "round", 5) == 0) {
          *in_radii = true;
        }
        break;
      case GTEXT_CSS_VAL_LIST:
        clamp_walk(k, circular, rounded, in_radii);
        break;
      case GTEXT_CSS_VAL_DIMENSION:
      case GTEXT_CSS_VAL_PERCENTAGE:
      case GTEXT_CSS_VAL_NUMBER:
        if (*in_radii && k->number < 0) {
          k->number = 0;
        }
        break;
      default:
        break;
    }
  }
}

/// CSS Values 4, "Interpolation": "the result of interpolation is clamped to the allowed range of the value"; in a basic shape (CSS Shapes 1) the radii of circle() and ellipse() (the arguments
/// before `at`) and the corner radii of inset(), rect() and xywh() (those after `round`) are `<length-percentage [0,∞]>`, and a timing function that overshoots (a negative easing) makes them
/// negative: the page basic-shape-interpolation.html expects `circle(0px)` for a radius that the easing took below zero. The offsets of inset() and the position after `at` may be negative.
static void clamp_radii(GTEXT_CSS_Value * f) {
  const bool circular = fn_is(f, "circle") || fn_is(f, "ellipse");
  const bool rounded = fn_is(f, "inset") || fn_is(f, "rect") || fn_is(f, "xywh");
  if (!circular && !rounded) {
    return;
  }
  bool in_radii = circular;
  clamp_walk(f, circular, rounded, &in_radii);
}

static const GTEXT_CSS_Value * blend(bctx * c, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b) {
  if (c->vb.status != GTEXT_CSS_OK) {
    return NULL;
  }
  /* the two lengths that differ in kind, or a calculation: one calculation */
  const bool both_plain = is_plain_number(a) && is_plain_number(b);
  if (is_lp(a) && is_lp(b) && !(both_plain && a->kind == b->kind && a->unit == b->unit)) {
    return calc_node(c, a, b);
  }
  if (color_like(a) && color_like(b)) {
    return color_node(c, a, b);
  }
  GTEXT_CSS_Value * v = css_vb_value(&c->vb);
  if (!v) {
    return NULL;
  }
  *v = *a;
  switch (a->kind) {
    case GTEXT_CSS_VAL_NUMBER:
    case GTEXT_CSS_VAL_INTEGER:
    case GTEXT_CSS_VAL_PERCENTAGE:
    case GTEXT_CSS_VAL_ZERO:
    case GTEXT_CSS_VAL_DIMENSION: {
      double x = a->number, y = b->number;
      GTEXT_CSS_Unit unit = a->unit;
      if (a->kind == GTEXT_CSS_VAL_DIMENSION && a->unit != b->unit) {
        if (!gtext_css_unit_to_canonical(a->unit, a->number, &x) || !gtext_css_unit_to_canonical(b->unit, b->number, &y)) {
          css_vb_fail(&c->vb, GTEXT_CSS_E_INTERNAL);
          return NULL;
        }
        unit = gtext_css_unit_canonical(a->unit);
      }
      double r = comb(c, x, y);
      v->kind = a->kind;
      if (a->kind == GTEXT_CSS_VAL_ZERO) {
        v->kind = GTEXT_CSS_VAL_NUMBER;   /* a number between a zero and a number; the other kinds do not reach here */
      }
      if (a->kind == GTEXT_CSS_VAL_INTEGER) {
        r = gmath_floor(r + 0.5);
      }
      v->number = r;
      v->unit = unit;
      v->flags = 0;
      v->component = 0;
      v->text.data = NULL;
      v->text.length = 0;
      return v;
    }
    case GTEXT_CSS_VAL_RATIO: {
      /* over the logarithm, and back: "interpreting the result as a <ratio> with the result as the first value and 1 as the second value" */
      const double la = gmath_log(ratio_value(a)), lb = gmath_log(ratio_value(b));
      v->number = gmath_exp(la + (lb - la) * c->p);
      v->number2 = 1.0;
      return v;
    }
    case GTEXT_CSS_VAL_LIST:
    case GTEXT_CSS_VAL_FUNCTION:
    case GTEXT_CSS_VAL_BLOCK: {
      GTEXT_CSS_Value * kids = css_vb_values(&c->vb, a->child_count);
      if (!kids) {
        return NULL;
      }
      for (size_t i = 0; i < a->child_count; i++) {
        const GTEXT_CSS_Value * k = blend(c, &a->children[i], &b->children[i]);
        if (!k) {
          return NULL;
        }
        kids[i] = *k;
      }
      v->children = kids;
      v->child_count = a->child_count;
      if (a->kind == GTEXT_CSS_VAL_FUNCTION) {
        clamp_radii(v);
      }
      return v;
    }
    default:
      return a;   /* equal keywords, strings, identifiers: the value itself */
  }
}

/* ---- the entry point ---------------------------------------------------------------------------------------------------------------------------- */

static GTEXT_CSS_Status finish(const GTEXT_Allocator * alloc, const GTEXT_CSS_Value * v, char ** text, size_t * length) {
  GTEXT_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = alloc;
  return gtext_css_serialize_value_buffer(v, &so, text, length);
}

GTEXT_CSS_Status css_interp_text(const GTEXT_Allocator * alloc, css_blend_op op, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b, double p, const GTEXT_CSS_Value * current_color,
    char ** text, size_t * length, bool * discrete) {
  if (discrete) {
    *discrete = false;
  }
  if (!a || !b || !text || !length) {
    return GTEXT_CSS_E_INVALID;
  }
  if (!alloc) {
    alloc = gtext_allocator_default();
  }
  /* "the value at the first or the last progress is the value itself", except where the pair mixes a length with a percentage: the result of combining them is a calculation that has both,
     `calc(10px + 0%)` at 0 for `10px` and `100%` (both engines: the percentage term stays when it is zero and the length term goes when it is, so the end is `100%`) */
  const bool mixed = op == CSS_BLEND_LERP && (p == 0.0 || p == 1.0) && compat(a, b, 0, op) && mixes_percentage(a, b, 0);
  if (op == CSS_BLEND_LERP && p == 0.0 && !mixed) {
    return finish(alloc, a, text, length);
  }
  if (op == CSS_BLEND_LERP && p == 1.0 && !mixed) {
    return finish(alloc, b, text, length);
  }
  {
    /* a list of transform functions (or `none`): Transforms 1 and 2, which combine functions of different names that share a primitive, and the rest through matrices */
    bool handled = false;
    const GTEXT_CSS_Status ts = css_interp_transform(alloc, op, a, b, p, text, length, discrete, &handled);
    if (handled || ts != GTEXT_CSS_OK) {
      return ts;
    }
  }
  if (!compat(a, b, 0, op)) {
    if (discrete) {
      *discrete = true;
    }
    return finish(alloc, op == CSS_BLEND_LERP && p < 0.5 ? a : b, text, length);
  }
  bctx c;
  c.op = op;
  c.p = p;
  c.current = current_color;
  c.status = GTEXT_CSS_OK;
  if (!css_vb_begin(&c.vb, alloc, 0)) {
    return c.vb.status;
  }
  const GTEXT_CSS_Value * r = blend(&c, a, b);
  GTEXT_CSS_Status st = c.vb.status;
  if (st == GTEXT_CSS_OK && r) {
    st = finish(alloc, r, text, length);
  }
  else if (st == GTEXT_CSS_OK) {
    st = GTEXT_CSS_E_INTERNAL;
  }
  css_vb_abort(&c.vb);
  return st;
}

/* ---- a pair ----------------------------------------------------------------------------------------------------------------------------------------- */

/// A pair of values: a list of two with the space separator.
static bool is_pair(const GTEXT_CSS_Value * v) {
  return v->kind == GTEXT_CSS_VAL_LIST && v->child_count == 2 && v->separator == GTEXT_CSS_SEP_SPACE;
}

/// The value a list of one item stands for (the declaration `20px` of a property of `<length-percentage>{1,2}` is a list of one), or the value itself.
static const GTEXT_CSS_Value * member_of(const GTEXT_CSS_Value * v) {
  return v->kind == GTEXT_CSS_VAL_LIST && v->child_count == 1 ? &v->children[0] : v;
}

GTEXT_CSS_Status css_interp_pair(const GTEXT_Allocator * alloc, css_blend_op op, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b, double p, const GTEXT_CSS_Value * current_color, char ** text,
    size_t * length, bool * discrete) {
  const bool a_is_pair = a && is_pair(a);
  const GTEXT_CSS_Value * single = !a || !b ? NULL : member_of(a_is_pair ? b : a);
  if (!single || a_is_pair == is_pair(b) || !is_lp(single) || is_pair(single)) {
    return css_interp_text(alloc, op, a, b, p, current_color, text, length, discrete);
  }
  /* the computed value of the property is a pair ("pair of computed <length-percentage> values"), and a value written with one of them is the pair of it twice: `20px` and `10px 30px` are two
     pairs and are combined by their members */
  css_vb vb;
  if (!css_vb_begin(&vb, alloc ? alloc : gtext_allocator_default(), 0)) {
    return vb.status;
  }
  GTEXT_CSS_Value * kids = css_vb_values(&vb, 2);
  GTEXT_CSS_Value * doubled = css_vb_value(&vb);
  if (!kids || !doubled) {
    GTEXT_CSS_Status st = vb.status;
    css_vb_abort(&vb);
    return st;
  }
  kids[0] = *single;
  kids[1] = *single;
  *doubled = *(a_is_pair ? a : b);
  doubled->children = kids;
  doubled->child_count = 2;
  const GTEXT_CSS_Status st = css_interp_text(alloc, op, a_is_pair ? a : doubled, a_is_pair ? doubled : b, p, current_color, text, length, discrete);
  css_vb_abort(&vb);
  return st;
}

/* ---- font-palette -------------------------------------------------------------------------------------------------------------------------------- */

GTEXT_CSS_Status css_interp_palette(const GTEXT_Allocator * alloc, css_blend_op op, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b, double p, char ** text, size_t * length, bool * discrete) {
  if (discrete) {
    *discrete = false;
  }
  if (!a || !b || !text || !length) {
    return GTEXT_CSS_E_INVALID;
  }
  if (!alloc) {
    alloc = gtext_allocator_default();
  }
  /* "Animation type: by computed value" (Fonts 4, `font-palette`): the palette that is the interpolation between the two is a `palette-mix()` of them, "interpolating, per [css-color-4#interpolation],
     for each palette color index", in the color space the function's default names (Oklab), and a mix cannot be outside its two palettes: the progress is clamped to [0, 1] (a percentage is in
     [0, 100]). Addition and accumulation are replacement ("<color> type is not additive", the pinned page), and two palettes that are one palette are that palette ("must be simplified to a
     single keyword or identifier if resulting palette is equivalent"). */
  GTEXT_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = alloc;
  char *ta = NULL, *tb = NULL;
  size_t na = 0, nb = 0;
  GTEXT_CSS_Status st = gtext_css_serialize_value_buffer(a, &so, &ta, &na);
  if (st == GTEXT_CSS_OK) {
    st = gtext_css_serialize_value_buffer(b, &so, &tb, &nb);
  }
  if (st != GTEXT_CSS_OK) {
    gtext_css_serialize_buffer_free(&so, ta);
    gtext_css_serialize_buffer_free(&so, tb);
    return st;
  }
  if (op != CSS_BLEND_LERP || p >= 1.0) {
    *text = tb;
    *length = nb;
    gtext_css_serialize_buffer_free(&so, ta);
    return GTEXT_CSS_OK;
  }
  if (p <= 0.0 || (na == nb && memcmp(ta, tb, na) == 0)) {
    *text = ta;
    *length = na;
    gtext_css_serialize_buffer_free(&so, tb);
    return GTEXT_CSS_OK;
  }
  /* the percentages are written by the library's own number writer (no host printf: the text is the same on every host) */
  char pct_b[330], pct_a[330];
  const size_t lb = css_cssom_number(p * 100.0, false, pct_b), la = css_cssom_number(100.0 - p * 100.0, false, pct_a);
  static const char head[] = "palette-mix(in oklab, ";
  const size_t need = (sizeof head - 1) + na + 1 + la + 3 + nb + 1 + lb + 2;
  char * out = gtext_allocator_malloc(alloc, need + 1);
  if (!out) {
    st = GTEXT_CSS_E_OOM;
  }
  else {
    size_t k = 0;
    memcpy(out + k, head, sizeof head - 1);
    k += sizeof head - 1;
    memcpy(out + k, ta, na);
    k += na;
    out[k++] = ' ';
    memcpy(out + k, pct_a, la);
    k += la;
    memcpy(out + k, "%, ", 3);
    k += 3;
    memcpy(out + k, tb, nb);
    k += nb;
    out[k++] = ' ';
    memcpy(out + k, pct_b, lb);
    k += lb;
    out[k++] = '%';
    out[k++] = ')';
    out[k] = '\0';
    *text = out;
    *length = k;
  }
  gtext_css_serialize_buffer_free(&so, ta);
  gtext_css_serialize_buffer_free(&so, tb);
  return st;
}
