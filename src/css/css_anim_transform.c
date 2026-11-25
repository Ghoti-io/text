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
 * The combination of two `<transform-list>` values (CSS Transforms 1, "Interpolation of Transforms" and "Interpolation of primitives and derived transform functions"; CSS Transforms 2, "Interpolation of
 * Matrices", "Interpolation of 3D matrices" and "Addition and accumulation of transform lists"; both pinned among the drafts).
 *
 * **The steps.** A list is the functions it names (`none` is the empty list). Two `none` are `none`. The shorter list is extended with the identity transform function of the function at each missing
 * position of the longer one. Then, from the start, a pair of functions that have the same name, or are derivatives of one primitive (translate(), scale() in the plane; translate3d(), scale3d() and
 * rotate3d() in space), is combined number by number into one function of that primitive's kind: `translateX(0%)` and `translateY(50%)` into `translate(25%)`, `scaleZ(1)` and `scale(2)` into
 * `scale3d(1.5, 1.5, 1)`, `rotate(0deg)` and `rotateZ(90deg)` into `rotate3d(0, 0, 1, 45deg)`. The first pair that shares neither is the end of that: what is left of each list is multiplied into one
 * 4x4 matrix, the two matrices are decomposed (translation, scale, skew, perspective, a rotation as a quaternion), the components are combined (a quaternion by Slerp) and recomposed into one
 * `matrix3d()`. `matrix()` with `matrix()` is decomposed in the plane and written as `matrix()`; `perspective()` is a matrix whose only component is the perspective one.
 *
 * **Addition** of two lists is concatenation. **Accumulation** takes the same steps and adds where interpolation interpolates, except a number whose value in the identity function is one (a scale, a
 * matrix diagonal, the last component of a perspective), which adds as `a + b - 1`. A rotation about one axis adds its angles; two rotations about different axes compose as quaternions.
 *
 * **A pair that cannot be combined is discrete** (the whole value flips at the middle, "the used animation function must fall-back to a discrete animation"): a matrix that is not invertible (a scale of
 * zero), and a function whose argument is a percentage, a calculation or a font-relative length when it has to become a matrix, because that needs the used size of the box, which the style does not
 * have. Interpolating two functions that stay functions combines percentages and calculations as lengths do.
 *
 * **What is written.** The function of the pair as the browsers write it (Transforms 1: "omitting components when possible without changing the meaning"): `translate(x)` when y is zero, `scale(x)` when
 * y is x, `skew(x)` when y is zero, `rotate3d()` with a normalized axis, and `translate3d()`, `scale3d()` and `matrix3d()` with every component.
 *
 * **Notes on the pinned pseudo-code.** The recomposition of a 3D matrix builds the rotation matrix from the quaternion with the indexes written as [row][column] where the rest of the pseudo-code
 * writes [column][row]; the rotation matrix is the standard one (the one that rotates by the angle the quaternion says), which is the one the decomposition inverts. The recomposition of a 2D matrix
 * applies the translation through the matrix of what is left, which does not give back the matrix that was decomposed; the translation is recomposed as it was decomposed, so that a decomposition
 * followed by a recomposition is the identity, which is what both browsers' pages (css-transforms/animation/transform-interpolation-*.html) show. The 2D path is the one of "Interpolation of 2D
 * matrices" for a pair of `matrix()`; any other pair is 3D, as both browsers have it (see remainder_combine()).
 */

#include <string.h>

#include <ghoti.io/math/basic.h>
#include <ghoti.io/math/elementary.h>

#include "css_anim_internal.h"
#include "css_shorthand_internal.h"

#define PI 3.14159265358979323846
#define MAX_FUNCTIONS 4096

/* ---- the list -------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  GTEXT_CSS_Transform_Function f;
} tfn;

typedef struct {
  const GTEXT_Allocator * al;
  tfn * v;
  size_t n, cap;
} tlist;

static void tlist_free(tlist * l) {
  gtext_allocator_free(l->al, l->v);
  l->v = NULL;
  l->n = l->cap = 0;
}

static bool tlist_push(tlist * l, const tfn * f) {
  if (l->n == l->cap) {
    const size_t cap = l->cap ? l->cap * 2 : 4;
    tfn * nv = gtext_allocator_malloc(l->al, cap * sizeof *nv);
    if (!nv) {
      return false;
    }
    if (l->n) {
      memcpy(nv, l->v, l->n * sizeof *nv);
    }
    gtext_allocator_free(l->al, l->v);
    l->v = nv;
    l->cap = cap;
  }
  l->v[l->n++] = *f;
  return true;
}

static bool is_none(const GTEXT_CSS_Value * v) {
  return v->kind == GTEXT_CSS_VAL_KEYWORD && v->text.length == 4 && memcmp(v->text.data, "none", 4) == 0;
}

typedef enum { READ_NO = 0, READ_YES, READ_OOM } read_result;

/// A `<transform-list>` value: `none` (the empty list), one function, or a space-separated list of them. READ_NO for any other value (no function of another kind is admitted).
static read_result tlist_read(tlist * l, const GTEXT_CSS_Value * root) {
  const GTEXT_CSS_Value * items = NULL;
  size_t n = 0;
  if (is_none(root)) {
    return READ_YES;
  }
  if (root->kind == GTEXT_CSS_VAL_FUNCTION) {
    items = root;
    n = 1;
  }
  else if (root->kind == GTEXT_CSS_VAL_LIST && root->separator == GTEXT_CSS_SEP_SPACE && root->child_count > 0 && root->child_count <= MAX_FUNCTIONS) {
    items = root->children;
    n = root->child_count;
  }
  else {
    return READ_NO;
  }
  for (size_t i = 0; i < n; i++) {
    tfn f;
    bool valid = false;
    const GTEXT_CSS_Status st = gtext_css_transform_function_from_value(&items[i], l->al, &valid, &f.f);
    if (st == GTEXT_CSS_E_OOM) {
      return READ_OOM;
    }
    if (st != GTEXT_CSS_OK || !valid) {
      l->n = 0;
      return READ_NO;
    }
    if (!tlist_push(l, &f)) {
      return READ_OOM;
    }
  }
  return READ_YES;
}

/* ---- the arguments ----------------------------------------------------------------------------------------------------------------------------- */

typedef GTEXT_CSS_Transform_Op top;

static bool is_translate_family(top o) {
  return o == GTEXT_CSS_TRANSFORM_TRANSLATE || o == GTEXT_CSS_TRANSFORM_TRANSLATE_X || o == GTEXT_CSS_TRANSFORM_TRANSLATE_Y || o == GTEXT_CSS_TRANSFORM_TRANSLATE_Z || o == GTEXT_CSS_TRANSFORM_TRANSLATE_3D;
}

static bool is_scale_family(top o) {
  return o == GTEXT_CSS_TRANSFORM_SCALE || o == GTEXT_CSS_TRANSFORM_SCALE_X || o == GTEXT_CSS_TRANSFORM_SCALE_Y || o == GTEXT_CSS_TRANSFORM_SCALE_Z || o == GTEXT_CSS_TRANSFORM_SCALE_3D;
}

static bool is_rotate_family(top o) {
  return o == GTEXT_CSS_TRANSFORM_ROTATE || o == GTEXT_CSS_TRANSFORM_ROTATE_X || o == GTEXT_CSS_TRANSFORM_ROTATE_Y || o == GTEXT_CSS_TRANSFORM_ROTATE_Z || o == GTEXT_CSS_TRANSFORM_ROTATE_3D;
}

/// Whether a translate or scale function is one of the two-dimensional primitive's family (the primitive is translate() or scale(); translateZ() and translate3d() belong to the three-dimensional one).
static bool is_plane(top o) {
  return o == GTEXT_CSS_TRANSFORM_TRANSLATE || o == GTEXT_CSS_TRANSFORM_TRANSLATE_X || o == GTEXT_CSS_TRANSFORM_TRANSLATE_Y || o == GTEXT_CSS_TRANSFORM_SCALE || o == GTEXT_CSS_TRANSFORM_SCALE_X ||
      o == GTEXT_CSS_TRANSFORM_SCALE_Y;
}

/// The identity transform function of a function ("a function that is equivalent to an identity 4x4 matrix"): the same function with the arguments of the identity. A rotation keeps its axis.
static tfn identity_of(const tfn * f) {
  tfn r;
  memset(&r, 0, sizeof r);
  r.f.op = f->f.op;
  r.f.arg_count = f->f.arg_count;
  for (size_t i = 0; i < f->f.arg_count; i++) {
    GTEXT_CSS_Transform_Arg * a = &r.f.args[i];
    a->unit = GTEXT_CSS_UNIT_NONE;
    a->source = NULL;
    a->value = 0.0;
    switch (f->f.op) {
      case GTEXT_CSS_TRANSFORM_TRANSLATE:
      case GTEXT_CSS_TRANSFORM_TRANSLATE_X:
      case GTEXT_CSS_TRANSFORM_TRANSLATE_Y:
      case GTEXT_CSS_TRANSFORM_TRANSLATE_Z:
      case GTEXT_CSS_TRANSFORM_TRANSLATE_3D:
        a->kind = GTEXT_CSS_TARG_LENGTH;
        a->unit = GTEXT_CSS_UNIT_PX;
        break;
      case GTEXT_CSS_TRANSFORM_SCALE:
      case GTEXT_CSS_TRANSFORM_SCALE_X:
      case GTEXT_CSS_TRANSFORM_SCALE_Y:
      case GTEXT_CSS_TRANSFORM_SCALE_Z:
      case GTEXT_CSS_TRANSFORM_SCALE_3D:
        a->kind = GTEXT_CSS_TARG_NUMBER;
        a->value = 1.0;
        break;
      case GTEXT_CSS_TRANSFORM_ROTATE_3D:
        if (i < 3) {
          a->kind = GTEXT_CSS_TARG_NUMBER;
          a->value = f->f.args[i].value;
          a->source = f->f.args[i].source;
        }
        else {
          a->kind = GTEXT_CSS_TARG_ANGLE;
        }
        break;
      case GTEXT_CSS_TRANSFORM_MATRIX:
        a->kind = GTEXT_CSS_TARG_NUMBER;
        a->value = (i == 0 || i == 3) ? 1.0 : 0.0;
        break;
      case GTEXT_CSS_TRANSFORM_MATRIX_3D:
        a->kind = GTEXT_CSS_TARG_NUMBER;
        a->value = (i % 5 == 0) ? 1.0 : 0.0;
        break;
      case GTEXT_CSS_TRANSFORM_PERSPECTIVE:
        a->kind = GTEXT_CSS_TARG_NONE;
        break;
      default:
        a->kind = GTEXT_CSS_TARG_ANGLE;   /* rotate*, skew* */
        break;
    }
  }
  return r;
}

/// A leaf value for an argument that is a length or a percentage (or a calculation): the value it was read from, or a made one for an argument that has none (an identity's).
/// `like` says the kind of zero a missing argument is when it is combined with another: a percentage meets `0%`, anything else `0px`.
static const GTEXT_CSS_Value * lp_leaf(const GTEXT_CSS_Transform_Arg * arg, GTEXT_CSS_Value * tmp, const GTEXT_CSS_Value * like) {
  if (arg && arg->source) {
    return arg->source;
  }
  memset(tmp, 0, sizeof *tmp);
  if (like && like->kind == GTEXT_CSS_VAL_PERCENTAGE && (!arg || arg->value == 0.0)) {
    tmp->kind = GTEXT_CSS_VAL_PERCENTAGE;
    tmp->number = 0.0;
    return tmp;
  }
  tmp->kind = GTEXT_CSS_VAL_DIMENSION;
  tmp->unit = arg && arg->unit != GTEXT_CSS_UNIT_NONE ? arg->unit : GTEXT_CSS_UNIT_PX;
  tmp->number = arg ? arg->value : 0.0;
  return tmp;
}

/// An argument that is a number or a percentage, as a number ("a percentage is its fraction").
static double num_of(const GTEXT_CSS_Transform_Arg * arg, double missing) {
  if (!arg) {
    return missing;
  }
  return arg->kind == GTEXT_CSS_TARG_PERCENT ? arg->value / 100.0 : arg->value;
}

/// An angle argument: its value in degrees, and the unit it was written in (NONE for a unitless zero or a made one).
typedef struct {
  double deg;
  double raw;
  GTEXT_CSS_Unit unit;
} angle;

static angle angle_of(const GTEXT_CSS_Transform_Arg * arg) {
  angle a = {0.0, 0.0, GTEXT_CSS_UNIT_NONE};
  if (!arg) {
    return a;
  }
  a.deg = arg->value;
  if (arg->source && arg->source->kind == GTEXT_CSS_VAL_DIMENSION) {
    a.unit = arg->source->unit;
    a.raw = arg->source->number;
  }
  return a;
}

/// Two angles as numbers in one unit: the unit both were written in, the unit of the one that has one (the other is a zero), or degrees.
static GTEXT_CSS_Unit angle_unit(const angle * a, const angle * b, double * x, double * y) {
  if (a->unit != GTEXT_CSS_UNIT_NONE && a->unit == b->unit) {
    *x = a->raw;
    *y = b->raw;
    return a->unit;
  }
  if (a->unit != GTEXT_CSS_UNIT_NONE && b->unit == GTEXT_CSS_UNIT_NONE && b->deg == 0.0) {
    *x = a->raw;
    *y = 0.0;
    return a->unit;
  }
  if (b->unit != GTEXT_CSS_UNIT_NONE && a->unit == GTEXT_CSS_UNIT_NONE && a->deg == 0.0) {
    *x = 0.0;
    *y = b->raw;
    return b->unit;
  }
  *x = a->deg;
  *y = b->deg;
  return GTEXT_CSS_UNIT_DEG;
}

/* ---- text -------------------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  const GTEXT_Allocator * al;
  css_blend_op op;
  double p;
  tbuf out;
  bool oom;
  GTEXT_CSS_Status status;   ///< What failed, when something did (`oom` says that one did).
} ctx;

static void put(ctx * c, const char * s) {
  if (!tb_puts(&c->out, s)) {
    c->oom = true;
  }
}

static void put_number(ctx * c, double v) {
  char buf[80];
  if (v == 0.0) {
    v = 0.0;   /* no negative zero */
  }
  const size_t n = css_exact_number(v, buf);
  buf[n] = '\0';
  put(c, buf);
}

static void put_dim(ctx * c, double v, GTEXT_CSS_Unit unit) {
  put_number(c, v);
  put(c, gtext_css_unit_name(unit));
}

static double nb(const ctx * c, double a, double b, bool one_based) {
  if (c->op == CSS_BLEND_LERP) {
    return a + (b - a) * c->p;
  }
  return one_based ? a + b - 1.0 : a + b;
}

/// The text of the combination of two length-percentage arguments (`sa`/`sb` NULL is a zero): the library's own combination of the two leaves, so that a length and a percentage become a
/// calculation and the same unit stays one number.
static char * lp_text(ctx * c, const GTEXT_CSS_Transform_Arg * xa, const GTEXT_CSS_Transform_Arg * xb, size_t * n) {
  GTEXT_CSS_Value ta, tb;
  const GTEXT_CSS_Value * la = lp_leaf(xa, &ta, xb && xb->source ? xb->source : NULL);
  const GTEXT_CSS_Value * lb = lp_leaf(xb, &tb, xa && xa->source ? xa->source : NULL);
  char * text = NULL;
  size_t len = 0;
  const GTEXT_CSS_Status st = css_interp_text(c->al, c->op, la, lb, c->p, NULL, &text, &len, NULL);
  if (st != GTEXT_CSS_OK) {
    c->oom = true;
    c->status = st;
    return NULL;
  }
  *n = len;
  return text;
}

static void free_text(ctx * c, char * text) {
  gtext_allocator_free(c->al, text);
}

static bool text_is_zero(const char * t, size_t n) {
  return (n == 1 && t[0] == '0') || (n == 2 && t[0] == '0' && (t[1] == '%')) || (n == 3 && memcmp(t, "0px", 3) == 0);
}

static void put_text(ctx * c, const char * t, size_t n) {
  if (!tb_put(&c->out, t, n)) {
    c->oom = true;
  }
}

/* ---- matrices ---------------------------------------------------------------------------------------------------------------------------------- */

/// A 4x4 matrix in the order of matrix3d(): m[column * 4 + row].
typedef struct {
  double m[16];
} mat;

#define M(a, r, c) ((a)->m[(c) * 4 + (r)])

static mat mat_identity(void) {
  mat r;
  memset(&r, 0, sizeof r);
  r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0;
  return r;
}

/// a * b (b is applied first).
static mat mat_mul(const mat * a, const mat * b) {
  mat r;
  for (int c = 0; c < 4; c++) {
    for (int row = 0; row < 4; row++) {
      double s = 0.0;
      for (int k = 0; k < 4; k++) {
        s += M(a, row, k) * M(b, k, c);
      }
      M(&r, row, c) = s;
    }
  }
  return r;
}

static double deg2rad(double d) {
  return d * (PI / 180.0);
}

static double rad2deg(double r) {
  return r * (180.0 / PI);
}

static mat rotation_matrix(double x, double y, double z, double deg) {
  mat r = mat_identity();
  const double len = gmath_sqrt(x * x + y * y + z * z);
  if (len == 0.0) {
    return r;   /* "a direction vector that cannot be normalized will cause the rotation to not be applied" */
  }
  x /= len;
  y /= len;
  z /= len;
  const double half = deg2rad(deg) / 2.0;
  const double sc = gmath_sin(half) * gmath_cos(half);
  const double sq = gmath_sin(half) * gmath_sin(half);
  r.m[0] = 1.0 - 2.0 * (y * y + z * z) * sq;
  r.m[1] = 2.0 * (x * y * sq + z * sc);
  r.m[2] = 2.0 * (x * z * sq - y * sc);
  r.m[4] = 2.0 * (x * y * sq - z * sc);
  r.m[5] = 1.0 - 2.0 * (x * x + z * z) * sq;
  r.m[6] = 2.0 * (y * z * sq + x * sc);
  r.m[8] = 2.0 * (x * z * sq + y * sc);
  r.m[9] = 2.0 * (y * z * sq - x * sc);
  r.m[10] = 1.0 - 2.0 * (x * x + y * y) * sq;
  return r;
}

/// A length argument in pixels. False for a percentage, a calculation, or a font-relative or viewport-relative unit: those need the used size of the box or of the environment.
static bool px_of(const GTEXT_CSS_Transform_Arg * arg, double * out) {
  if (!arg) {
    *out = 0.0;
    return true;
  }
  if (arg->kind == GTEXT_CSS_TARG_NUMBER) {
    *out = arg->value;
    return arg->value == 0.0;
  }
  if (arg->kind != GTEXT_CSS_TARG_LENGTH) {
    return false;   /* a percentage or a calculation: it needs the used size of the box */
  }
  if (arg->unit == GTEXT_CSS_UNIT_NONE || arg->unit == GTEXT_CSS_UNIT_PX) {
    *out = arg->value;
    return true;
  }
  return gtext_css_unit_to_canonical(arg->unit, arg->value, out);
}

/// The 4x4 matrix of a function. False when an argument cannot be a number of pixels (see px_of()) or the function is a perspective of a length that has no matrix.
static bool fn_matrix(const tfn * f, mat * out) {
  const GTEXT_CSS_Transform_Arg * a = f->f.args;
  const size_t n = f->f.arg_count;
  mat r = mat_identity();
  double x = 0, y = 0, z = 0;
  switch (f->f.op) {
    case GTEXT_CSS_TRANSFORM_TRANSLATE:
      if (!px_of(&a[0], &x) || (n > 1 && !px_of(&a[1], &y))) {
        return false;
      }
      r.m[12] = x;
      r.m[13] = y;
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_X:
      if (!px_of(&a[0], &x)) {
        return false;
      }
      r.m[12] = x;
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_Y:
      if (!px_of(&a[0], &y)) {
        return false;
      }
      r.m[13] = y;
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_Z:
      if (!px_of(&a[0], &z)) {
        return false;
      }
      r.m[14] = z;
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_3D:
      if (!px_of(&a[0], &x) || !px_of(&a[1], &y) || !px_of(&a[2], &z)) {
        return false;
      }
      r.m[12] = x;
      r.m[13] = y;
      r.m[14] = z;
      break;
    case GTEXT_CSS_TRANSFORM_SCALE:
      r.m[0] = num_of(&a[0], 1.0);
      r.m[5] = n > 1 ? num_of(&a[1], 1.0) : r.m[0];
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_X:
      r.m[0] = num_of(&a[0], 1.0);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_Y:
      r.m[5] = num_of(&a[0], 1.0);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_Z:
      r.m[10] = num_of(&a[0], 1.0);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_3D:
      r.m[0] = num_of(&a[0], 1.0);
      r.m[5] = num_of(&a[1], 1.0);
      r.m[10] = num_of(&a[2], 1.0);
      break;
    case GTEXT_CSS_TRANSFORM_ROTATE:
    case GTEXT_CSS_TRANSFORM_ROTATE_Z:
      r = rotation_matrix(0, 0, 1, a[0].value);
      break;
    case GTEXT_CSS_TRANSFORM_ROTATE_X:
      r = rotation_matrix(1, 0, 0, a[0].value);
      break;
    case GTEXT_CSS_TRANSFORM_ROTATE_Y:
      r = rotation_matrix(0, 1, 0, a[0].value);
      break;
    case GTEXT_CSS_TRANSFORM_ROTATE_3D:
      r = rotation_matrix(a[0].value, a[1].value, a[2].value, a[3].value);
      break;
    case GTEXT_CSS_TRANSFORM_SKEW:
      r.m[4] = gmath_tan(deg2rad(a[0].value));
      r.m[1] = n > 1 ? gmath_tan(deg2rad(a[1].value)) : 0.0;
      break;
    case GTEXT_CSS_TRANSFORM_SKEW_X:
      r.m[4] = gmath_tan(deg2rad(a[0].value));
      break;
    case GTEXT_CSS_TRANSFORM_SKEW_Y:
      r.m[1] = gmath_tan(deg2rad(a[0].value));
      break;
    case GTEXT_CSS_TRANSFORM_MATRIX:
      r.m[0] = a[0].value;
      r.m[1] = a[1].value;
      r.m[4] = a[2].value;
      r.m[5] = a[3].value;
      r.m[12] = a[4].value;
      r.m[13] = a[5].value;
      break;
    case GTEXT_CSS_TRANSFORM_MATRIX_3D:
      for (size_t i = 0; i < 16; i++) {
        r.m[i] = a[i].value;
      }
      break;
    case GTEXT_CSS_TRANSFORM_PERSPECTIVE:
      if (a[0].kind == GTEXT_CSS_TARG_NONE) {
        break;
      }
      if (!px_of(&a[0], &z) || z == 0.0) {
        return false;
      }
      r.m[11] = -1.0 / z;
      break;
    default:
      return false;
  }
  for (int i = 0; i < 16; i++) {
    if (!(r.m[i] == r.m[i]) || r.m[i] > 1e300 || r.m[i] < -1e300) {
      return false;
    }
  }
  *out = r;
  return true;
}

/// The product of the functions from `from` to the end: the matrix a list's remainder stands for.
static bool list_matrix(const tlist * l, size_t from, mat * out) {
  mat acc = mat_identity();
  for (size_t i = from; i < l->n; i++) {
    mat f;
    if (!fn_matrix(&l->v[i], &f)) {
      return false;
    }
    acc = mat_mul(&acc, &f);
  }
  *out = acc;
  return true;
}

/// The determinant of the 4x4 matrix, and (when `inv` is not NULL) its inverse, by Gauss-Jordan with partial pivoting. False when it is singular.
static bool mat_invert(const mat * a, mat * inv, double * det_out) {
  double w[4][8];
  for (int r = 0; r < 4; r++) {
    for (int c = 0; c < 4; c++) {
      w[r][c] = M(a, r, c);
      w[r][4 + c] = r == c ? 1.0 : 0.0;
    }
  }
  double det = 1.0;
  for (int col = 0; col < 4; col++) {
    int piv = col;
    for (int r = col + 1; r < 4; r++) {
      if (gmath_fabs(w[r][col]) > gmath_fabs(w[piv][col])) {
        piv = r;
      }
    }
    if (w[piv][col] == 0.0) {
      if (det_out) {
        *det_out = 0.0;
      }
      return false;
    }
    if (piv != col) {
      for (int c = 0; c < 8; c++) {
        const double t = w[col][c];
        w[col][c] = w[piv][c];
        w[piv][c] = t;
      }
      det = -det;
    }
    const double d = w[col][col];
    det *= d;
    for (int c = 0; c < 8; c++) {
      w[col][c] /= d;
    }
    for (int r = 0; r < 4; r++) {
      if (r == col) {
        continue;
      }
      const double f = w[r][col];
      if (f != 0.0) {
        for (int c = 0; c < 8; c++) {
          w[r][c] -= f * w[col][c];
        }
      }
    }
  }
  if (det_out) {
    *det_out = det;
  }
  if (inv) {
    for (int r = 0; r < 4; r++) {
      for (int c = 0; c < 4; c++) {
        M(inv, r, c) = w[r][4 + c];
      }
    }
  }
  return true;
}

/* ---- decomposition ----------------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  double t[3], s[3], k[3], p[4], q[4];
} dec3;

static double dot3(const double * a, const double * b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void normalize3(double * a) {
  const double l = gmath_sqrt(dot3(a, a));
  if (l != 0.0) {
    a[0] /= l;
    a[1] /= l;
    a[2] /= l;
  }
}

static void combine3(double * out, const double * a, const double * b, double as, double bs) {
  for (int i = 0; i < 3; i++) {
    out[i] = as * a[i] + bs * b[i];
  }
}

/// "Decomposing a 3D matrix" (Transforms 2), the pseudo-code as written. False when the matrix cannot be decomposed.
static bool decompose3(const mat * in, dec3 * d) {
  mat m = *in;
  if (m.m[15] == 0.0) {
    return false;
  }
  for (int i = 0; i < 16; i++) {
    m.m[i] /= in->m[15];
  }
  mat pm = m;
  for (int i = 0; i < 3; i++) {
    pm.m[i * 4 + 3] = 0.0;
  }
  pm.m[15] = 1.0;
  double det = 0.0;
  mat inv;
  if (!mat_invert(&pm, &inv, &det) || det == 0.0) {
    return false;
  }
  if (m.m[3] != 0.0 || m.m[7] != 0.0 || m.m[11] != 0.0) {
    /* p = transpose(inverse(pm)) * rhs, where rhs is the last row of the matrix */
    const double rhs[4] = {m.m[3], m.m[7], m.m[11], m.m[15]};
    for (int i = 0; i < 4; i++) {
      double s = 0.0;
      for (int j = 0; j < 4; j++) {
        s += M(&inv, j, i) * rhs[j];
      }
      d->p[i] = s;
    }
  }
  else {
    d->p[0] = d->p[1] = d->p[2] = 0.0;
    d->p[3] = 1.0;
  }
  for (int i = 0; i < 3; i++) {
    d->t[i] = m.m[12 + i];
  }
  double row[3][3];
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 3; j++) {
      row[i][j] = m.m[i * 4 + j];
    }
  }
  d->s[0] = gmath_sqrt(dot3(row[0], row[0]));
  normalize3(row[0]);
  d->k[0] = dot3(row[0], row[1]);
  combine3(row[1], row[1], row[0], 1.0, -d->k[0]);
  d->s[1] = gmath_sqrt(dot3(row[1], row[1]));
  normalize3(row[1]);
  d->k[0] /= d->s[1];
  d->k[1] = dot3(row[0], row[2]);
  combine3(row[2], row[2], row[0], 1.0, -d->k[1]);
  d->k[2] = dot3(row[1], row[2]);
  combine3(row[2], row[2], row[1], 1.0, -d->k[2]);
  d->s[2] = gmath_sqrt(dot3(row[2], row[2]));
  normalize3(row[2]);
  d->k[1] /= d->s[2];
  d->k[2] /= d->s[2];
  const double cross[3] = {row[1][1] * row[2][2] - row[1][2] * row[2][1], row[1][2] * row[2][0] - row[1][0] * row[2][2], row[1][0] * row[2][1] - row[1][1] * row[2][0]};
  if (dot3(row[0], cross) < 0.0) {
    for (int i = 0; i < 3; i++) {
      d->s[i] = -d->s[i];
      for (int j = 0; j < 3; j++) {
        row[i][j] = -row[i][j];
      }
    }
  }
  d->q[0] = 0.5 * gmath_sqrt(gmath_fmax(1.0 + row[0][0] - row[1][1] - row[2][2], 0.0));
  d->q[1] = 0.5 * gmath_sqrt(gmath_fmax(1.0 - row[0][0] + row[1][1] - row[2][2], 0.0));
  d->q[2] = 0.5 * gmath_sqrt(gmath_fmax(1.0 - row[0][0] - row[1][1] + row[2][2], 0.0));
  d->q[3] = 0.5 * gmath_sqrt(gmath_fmax(1.0 + row[0][0] + row[1][1] + row[2][2], 0.0));
  if (row[2][1] > row[1][2]) {
    d->q[0] = -d->q[0];
  }
  if (row[0][2] > row[2][0]) {
    d->q[1] = -d->q[1];
  }
  if (row[1][0] > row[0][1]) {
    d->q[2] = -d->q[2];
  }
  return true;
}

/// "Recomposing to a 3D matrix": perspective, translation, rotation, skew, scale, in that order.
static mat recompose3(const dec3 * d) {
  mat m = mat_identity();
  for (int i = 0; i < 4; i++) {
    m.m[i * 4 + 3] = d->p[i];
  }
  for (int i = 0; i < 4; i++) {
    for (int j = 0; j < 3; j++) {
      m.m[12 + i] += d->t[j] * m.m[j * 4 + i];
    }
  }
  const double x = d->q[0], y = d->q[1], z = d->q[2], w = d->q[3];
  mat rot = mat_identity();
  M(&rot, 0, 0) = 1.0 - 2.0 * (y * y + z * z);
  M(&rot, 0, 1) = 2.0 * (x * y - z * w);
  M(&rot, 0, 2) = 2.0 * (x * z + y * w);
  M(&rot, 1, 0) = 2.0 * (x * y + z * w);
  M(&rot, 1, 1) = 1.0 - 2.0 * (x * x + z * z);
  M(&rot, 1, 2) = 2.0 * (y * z - x * w);
  M(&rot, 2, 0) = 2.0 * (x * z - y * w);
  M(&rot, 2, 1) = 2.0 * (y * z + x * w);
  M(&rot, 2, 2) = 1.0 - 2.0 * (x * x + y * y);
  m = mat_mul(&m, &rot);
  mat tmp = mat_identity();
  if (d->k[2] != 0.0) {
    M(&tmp, 1, 2) = d->k[2];
    m = mat_mul(&m, &tmp);
  }
  if (d->k[1] != 0.0) {
    M(&tmp, 1, 2) = 0.0;
    M(&tmp, 0, 2) = d->k[1];
    m = mat_mul(&m, &tmp);
  }
  if (d->k[0] != 0.0) {
    M(&tmp, 0, 2) = 0.0;
    M(&tmp, 0, 1) = d->k[0];
    m = mat_mul(&m, &tmp);
  }
  for (int i = 0; i < 3; i++) {
    for (int j = 0; j < 4; j++) {
      m.m[i * 4 + j] *= d->s[i];
    }
  }
  return m;
}

/// Slerp of two quaternions (Transforms 2).
static void slerp(double * out, const double * a, const double * b, double t) {
  double product = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
  product = gmath_fmin(product, 1.0);
  product = gmath_fmax(product, -1.0);
  if (gmath_fabs(product) == 1.0) {
    memcpy(out, a, 4 * sizeof(double));
    return;
  }
  const double theta = gmath_acos(product);
  const double w = gmath_sin(t * theta) / gmath_sqrt(1.0 - product * product);
  const double sa = gmath_cos(t * theta) - product * w;
  for (int i = 0; i < 4; i++) {
    out[i] = a[i] * sa + b[i] * w;
  }
}

/// The Hamilton product a * b: the rotation b followed by a.
static void quat_mul(double * out, const double * a, const double * b) {
  out[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
  out[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
  out[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
  out[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}

static dec3 dec3_combine(const ctx * c, const dec3 * a, const dec3 * b) {
  dec3 r;
  for (int i = 0; i < 3; i++) {
    r.t[i] = nb(c, a->t[i], b->t[i], false);
    r.s[i] = nb(c, a->s[i], b->s[i], true);
    r.k[i] = nb(c, a->k[i], b->k[i], false);
  }
  for (int i = 0; i < 3; i++) {
    r.p[i] = nb(c, a->p[i], b->p[i], false);
  }
  r.p[3] = nb(c, a->p[3], b->p[3], true);
  if (c->op == CSS_BLEND_LERP) {
    slerp(r.q, a->q, b->q, c->p);
  }
  else {
    quat_mul(r.q, a->q, b->q);
  }
  return r;
}

/// The decomposition of a 2D matrix (Transforms 1, "Decomposing a 2D matrix").
typedef struct {
  double t[2], s[2], angle, m[4];   ///< m11, m12, m21, m22 of what is left
} dec2;

static bool decompose2(const mat * in, dec2 * d) {
  double r0x = in->m[0], r0y = in->m[1], r1x = in->m[4], r1y = in->m[5];
  d->t[0] = in->m[12];
  d->t[1] = in->m[13];
  d->s[0] = gmath_sqrt(r0x * r0x + r0y * r0y);
  d->s[1] = gmath_sqrt(r1x * r1x + r1y * r1y);
  const double det = r0x * r1y - r0y * r1x;
  if (det < 0.0) {
    if (r0x < r1y) {
      d->s[0] = -d->s[0];
    }
    else {
      d->s[1] = -d->s[1];
    }
  }
  if (d->s[0] != 0.0) {
    r0x *= 1.0 / d->s[0];
    r0y *= 1.0 / d->s[0];
  }
  if (d->s[1] != 0.0) {
    r1x *= 1.0 / d->s[1];
    r1y *= 1.0 / d->s[1];
  }
  double angle = gmath_atan2(r0y, r0x);
  double m11 = r0x, m12 = r0y, m21 = r1x, m22 = r1y;
  if (angle != 0.0) {
    const double sn = -r0y, cs = r0x;
    const double a11 = r0x, a12 = r0y, a21 = r1x, a22 = r1y;
    m11 = cs * a11 + sn * a21;
    m12 = cs * a12 + sn * a22;
    m21 = -sn * a11 + cs * a21;
    m22 = -sn * a12 + cs * a22;
  }
  d->m[0] = m11;
  d->m[1] = m12;
  d->m[2] = m21;
  d->m[3] = m22;
  d->angle = rad2deg(angle);
  return true;
}

/// The cosine and sine of an angle in degrees, exact at the multiples of 90 (cos(2*pi) in floating point is not the 1 and sin(2*pi) the 0 that 360 degrees are, and the 2D interpolation of two matrices that
/// are not rotated gives them the angle 360 by the pseudo-code: the interpolated matrix of two scales would carry 1e-16 where both browsers write 0).
static void cos_sin_deg(double deg, double * cs, double * sn) {
  const double turns = deg / 90.0;
  if (turns == gmath_floor(turns) && gmath_fabs(turns) < 1e9) {
    const long q = (long)turns % 4;
    const long k = q < 0 ? q + 4 : q;
    static const double c[4] = {1.0, 0.0, -1.0, 0.0}, s[4] = {0.0, 1.0, 0.0, -1.0};
    *cs = c[k];
    *sn = s[k];
    return;
  }
  const double a = deg2rad(deg);
  *cs = gmath_cos(a);
  *sn = gmath_sin(a);
}

static mat recompose2(const dec2 * d) {
  mat m = mat_identity();
  double cs, sn;
  cos_sin_deg(d->angle, &cs, &sn);
  /* decompose2() removed the rotation by post-multiplying with its inverse, so the matrix of what is left, [m11 m21; m12 m22] (its columns are (m11, m12) and (m21, m22)), is post-multiplied with the
     rotation again: column 0 is cos * (m11, m12) + sin * (m21, m22), column 1 is -sin * (m11, m12) + cos * (m21, m22). The translation is recomposed as it was decomposed. */
  const double c0x = cs * d->m[0] + sn * d->m[2], c0y = cs * d->m[1] + sn * d->m[3];
  const double c1x = -sn * d->m[0] + cs * d->m[2], c1y = -sn * d->m[1] + cs * d->m[3];
  m.m[0] = c0x * d->s[0];
  m.m[1] = c0y * d->s[0];
  m.m[4] = c1x * d->s[1];
  m.m[5] = c1y * d->s[1];
  m.m[12] = d->t[0];
  m.m[13] = d->t[1];
  return m;
}

/// The interpolation (or accumulation) of two decomposed 2D matrices, with the fixes the pseudo-code makes before it ("if the x-axis of one is flipped, and the y-axis of the other", "don't rotate
/// the long way around").
static dec2 dec2_combine(const ctx * c, dec2 a, dec2 b) {
  if ((a.s[0] < 0 && b.s[1] < 0) || (a.s[1] < 0 && b.s[0] < 0)) {
    a.s[0] = -a.s[0];
    a.s[1] = -a.s[1];
    a.angle += a.angle < 0 ? 180.0 : -180.0;
  }
  if (a.angle == 0.0) {
    a.angle = 360.0;
  }
  if (b.angle == 0.0) {
    b.angle = 360.0;
  }
  if (gmath_fabs(a.angle - b.angle) > 180.0) {
    if (a.angle > b.angle) {
      a.angle -= 360.0;
    }
    else {
      b.angle -= 360.0;
    }
  }
  dec2 r;
  for (int i = 0; i < 2; i++) {
    r.t[i] = nb(c, a.t[i], b.t[i], false);
    r.s[i] = nb(c, a.s[i], b.s[i], true);
  }
  r.angle = nb(c, a.angle, b.angle, false);
  r.m[0] = nb(c, a.m[0], b.m[0], true);
  r.m[1] = nb(c, a.m[1], b.m[1], false);
  r.m[2] = nb(c, a.m[2], b.m[2], false);
  r.m[3] = nb(c, a.m[3], b.m[3], true);
  return r;
}

static void put_matrix3d(ctx * c, const mat * m) {
  put(c, "matrix3d(");
  for (int i = 0; i < 16; i++) {
    if (i) {
      put(c, ", ");
    }
    put_number(c, m->m[i]);
  }
  put(c, ")");
}

static bool mat_finite(const mat * m) {
  for (int i = 0; i < 16; i++) {
    if (!(m->m[i] == m->m[i]) || m->m[i] > 1e300 || m->m[i] < -1e300) {
      return false;
    }
  }
  return true;
}

/// What is left of each list from `from`, combined through matrices, written as one function. The 3D decomposition is used for every pair of remainders, including two that are 2D matrices, where "Interpolation
/// of Matrices" has a 2D algorithm: both browsers write what the 3D algorithm gives for the pages they were asked (skewY(30deg) against skewX(60deg), a rotation against a translation), and the pseudo-code of
/// the 2D recomposition does not give back what its decomposition took apart as it is published. (A `matrix()` against a `matrix()` is the one 2D pair: pair_matrix().) False (the whole value is discrete)
/// when a matrix cannot be made or decomposed, or the result is not a finite matrix.
static bool remainder_combine(ctx * c, const tlist * la, const tlist * lb, size_t from) {
  mat ma, mb;
  if (!list_matrix(la, from, &ma) || !list_matrix(lb, from, &mb) || !mat_finite(&ma) || !mat_finite(&mb)) {
    return false;
  }
  dec3 da, db;
  if (!decompose3(&ma, &da) || !decompose3(&mb, &db)) {
    return false;
  }
  const dec3 r = dec3_combine(c, &da, &db);
  const mat m = recompose3(&r);
  if (!mat_finite(&m)) {
    return false;
  }
  put_matrix3d(c, &m);
  return true;
}

/* ---- pairs ------------------------------------------------------------------------------------------------------------------------------------- */

/// The x, y and z arguments of a function of the translate family (NULL: zero), by what the function says.
static void translate_slots(const tfn * f, const GTEXT_CSS_Transform_Arg ** x, const GTEXT_CSS_Transform_Arg ** y, const GTEXT_CSS_Transform_Arg ** z) {
  *x = *y = *z = NULL;
  const GTEXT_CSS_Transform_Arg * a = f->f.args;
  switch (f->f.op) {
    case GTEXT_CSS_TRANSFORM_TRANSLATE:
      *x = &a[0];
      *y = f->f.arg_count > 1 ? &a[1] : NULL;
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_X:
      *x = &a[0];
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_Y:
      *y = &a[0];
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_Z:
      *z = &a[0];
      break;
    default:
      *x = &a[0];
      *y = &a[1];
      *z = &a[2];
      break;
  }
}

/// The three scale factors of a function of the scale family.
static void scale_slots(const tfn * f, double * x, double * y, double * z) {
  *x = *y = *z = 1.0;
  const GTEXT_CSS_Transform_Arg * a = f->f.args;
  switch (f->f.op) {
    case GTEXT_CSS_TRANSFORM_SCALE:
      *x = num_of(&a[0], 1.0);
      *y = f->f.arg_count > 1 ? num_of(&a[1], 1.0) : *x;
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_X:
      *x = num_of(&a[0], 1.0);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_Y:
      *y = num_of(&a[0], 1.0);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_Z:
      *z = num_of(&a[0], 1.0);
      break;
    default:
      *x = num_of(&a[0], 1.0);
      *y = num_of(&a[1], 1.0);
      *z = num_of(&a[2], 1.0);
      break;
  }
}

/// The axis and the angle of a rotation function (the axis not normalized).
static void rotate_slots(const tfn * f, double * axis, angle * ang) {
  const GTEXT_CSS_Transform_Arg * a = f->f.args;
  axis[0] = axis[1] = axis[2] = 0.0;
  switch (f->f.op) {
    case GTEXT_CSS_TRANSFORM_ROTATE:
    case GTEXT_CSS_TRANSFORM_ROTATE_Z:
      axis[2] = 1.0;
      *ang = angle_of(&a[0]);
      break;
    case GTEXT_CSS_TRANSFORM_ROTATE_X:
      axis[0] = 1.0;
      *ang = angle_of(&a[0]);
      break;
    case GTEXT_CSS_TRANSFORM_ROTATE_Y:
      axis[1] = 1.0;
      *ang = angle_of(&a[0]);
      break;
    default:
      axis[0] = a[0].value;
      axis[1] = a[1].value;
      axis[2] = a[2].value;
      *ang = angle_of(&a[3]);
      break;
  }
}

/// Whether two functions are combined as a pair (the same name, or derivatives of one primitive), and if so which primitive writes the result. `*prim` is the function the result is written as.
static bool pairable(const tfn * a, const tfn * b, top * prim) {
  const top x = a->f.op, y = b->f.op;
  if (x == y) {
    *prim = x;
    return true;
  }
  if (is_translate_family(x) && is_translate_family(y)) {
    *prim = is_plane(x) && is_plane(y) ? GTEXT_CSS_TRANSFORM_TRANSLATE : GTEXT_CSS_TRANSFORM_TRANSLATE_3D;
    return true;
  }
  if (is_scale_family(x) && is_scale_family(y)) {
    *prim = is_plane(x) && is_plane(y) ? GTEXT_CSS_TRANSFORM_SCALE : GTEXT_CSS_TRANSFORM_SCALE_3D;
    return true;
  }
  if (is_rotate_family(x) && is_rotate_family(y)) {
    *prim = GTEXT_CSS_TRANSFORM_ROTATE_3D;
    return true;
  }
  return false;
}

static void pair_translate(ctx * c, const tfn * a, const tfn * b, top prim) {
  const GTEXT_CSS_Transform_Arg *ax, *ay, *az, *bx, *by, *bz;
  translate_slots(a, &ax, &ay, &az);
  translate_slots(b, &bx, &by, &bz);
  size_t nx = 0, ny = 0, nz = 0;
  char * tx = NULL;
  char * ty = NULL;
  char * tz = NULL;
  switch (prim) {
    case GTEXT_CSS_TRANSFORM_TRANSLATE_X:
      tx = lp_text(c, ax, bx, &nx);
      put(c, "translateX(");
      if (tx) {
        put_text(c, tx, nx);
      }
      put(c, ")");
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_Y:
      ty = lp_text(c, ay, by, &ny);
      put(c, "translateY(");
      if (ty) {
        put_text(c, ty, ny);
      }
      put(c, ")");
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_Z:
      tz = lp_text(c, az, bz, &nz);
      put(c, "translateZ(");
      if (tz) {
        put_text(c, tz, nz);
      }
      put(c, ")");
      break;
    case GTEXT_CSS_TRANSFORM_TRANSLATE_3D:
      tx = lp_text(c, ax, bx, &nx);
      ty = lp_text(c, ay, by, &ny);
      tz = lp_text(c, az, bz, &nz);
      put(c, "translate3d(");
      if (tx && ty && tz) {
        put_text(c, tx, nx);
        put(c, ", ");
        put_text(c, ty, ny);
        put(c, ", ");
        put_text(c, tz, nz);
      }
      put(c, ")");
      break;
    default:
      tx = lp_text(c, ax, bx, &nx);
      ty = lp_text(c, ay, by, &ny);
      put(c, "translate(");
      if (tx && ty) {
        put_text(c, tx, nx);
        if (!text_is_zero(ty, ny)) {
          put(c, ", ");
          put_text(c, ty, ny);
        }
      }
      put(c, ")");
      break;
  }
  free_text(c, tx);
  free_text(c, ty);
  free_text(c, tz);
}

static void pair_scale(ctx * c, const tfn * a, const tfn * b, top prim) {
  double ax, ay, az, bx, by, bz;
  scale_slots(a, &ax, &ay, &az);
  scale_slots(b, &bx, &by, &bz);
  const double x = nb(c, ax, bx, true), y = nb(c, ay, by, true), z = nb(c, az, bz, true);
  switch (prim) {
    case GTEXT_CSS_TRANSFORM_SCALE_X:
      put(c, "scaleX(");
      put_number(c, x);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_Y:
      put(c, "scaleY(");
      put_number(c, y);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_Z:
      put(c, "scaleZ(");
      put_number(c, z);
      break;
    case GTEXT_CSS_TRANSFORM_SCALE_3D:
      put(c, "scale3d(");
      put_number(c, x);
      put(c, ", ");
      put_number(c, y);
      put(c, ", ");
      put_number(c, z);
      break;
    default:
      put(c, "scale(");
      put_number(c, x);
      if (y != x) {
        put(c, ", ");
        put_number(c, y);
      }
      break;
  }
  put(c, ")");
}

/// Two rotations of any of the rotate family: the same function (the angles are combined, the name kept), or rotate3d() ("the direction vectors get normalized first. If the normalized vectors are not
/// equal and both rotation angles are non-zero" they are combined through matrices; "otherwise the rotation angle gets interpolated numerically and the rotation vector of the non-zero angle is used or
/// (0, 0, 1) if both angles are zero"). The quaternion of the first case is written back as an axis and an angle.
static void pair_rotate(ctx * c, const tfn * a, const tfn * b, top prim) {
  double xa[3], xb[3];
  angle aa, ab;
  rotate_slots(a, xa, &aa);
  rotate_slots(b, xb, &ab);
  double ua, ub;
  const GTEXT_CSS_Unit unit = angle_unit(&aa, &ab, &ua, &ub);
  const double len_a = gmath_sqrt(dot3(xa, xa)), len_b = gmath_sqrt(dot3(xb, xb));
  /* a direction vector that cannot be normalized: the rotation is not applied */
  const bool zero_a = len_a == 0.0 || aa.deg == 0.0, zero_b = len_b == 0.0 || ab.deg == 0.0;
  if (len_a != 0.0) {
    normalize3(xa);
  }
  if (len_b != 0.0) {
    normalize3(xb);
  }
  const bool same_axis = len_a != 0.0 && len_b != 0.0 && xa[0] == xb[0] && xa[1] == xb[1] && xa[2] == xb[2];
  if (prim != GTEXT_CSS_TRANSFORM_ROTATE_3D) {
    const double v = nb(c, len_a == 0.0 ? 0.0 : ua, len_b == 0.0 ? 0.0 : ub, false);
    const char * name = prim == GTEXT_CSS_TRANSFORM_ROTATE ? "rotate(" : prim == GTEXT_CSS_TRANSFORM_ROTATE_X ? "rotateX(" : prim == GTEXT_CSS_TRANSFORM_ROTATE_Y ? "rotateY(" : "rotateZ(";
    put(c, name);
    put_dim(c, v, unit);
    put(c, ")");
    return;
  }
  double axis[3] = {0.0, 0.0, 1.0};
  if (same_axis || zero_a || zero_b) {
    const double x = zero_a ? 0.0 : ua, y = zero_b ? 0.0 : ub;
    const double v = nb(c, x, y, false);
    if (!zero_a) {
      memcpy(axis, xa, sizeof axis);
    }
    else if (!zero_b) {
      memcpy(axis, xb, sizeof axis);
    }
    /* "(0, 0, 1) if both angles are zero" */
    put(c, "rotate3d(");
    put_number(c, axis[0]);
    put(c, ", ");
    put_number(c, axis[1]);
    put(c, ", ");
    put_number(c, axis[2]);
    put(c, ", ");
    put_dim(c, v, unit);
    put(c, ")");
    return;
  }
  /* two rotations about different axes: Slerp of their quaternions (what the decomposition of their matrices does) */
  double qa[4], qb[4], q[4];
  const double ha = deg2rad(aa.deg) / 2.0, hb = deg2rad(ab.deg) / 2.0;
  for (int i = 0; i < 3; i++) {
    qa[i] = xa[i] * gmath_sin(ha);
    qb[i] = xb[i] * gmath_sin(hb);
  }
  qa[3] = gmath_cos(ha);
  qb[3] = gmath_cos(hb);
  /* the quaternion of a decomposition has a non-negative w (the pseudo-code takes the square root): a rotation of more than half a turn is the same rotation as its negative */
  if (qa[3] < 0.0) {
    for (int i = 0; i < 4; i++) {
      qa[i] = -qa[i];
    }
  }
  if (qb[3] < 0.0) {
    for (int i = 0; i < 4; i++) {
      qb[i] = -qb[i];
    }
  }
  if (c->op == CSS_BLEND_LERP) {
    slerp(q, qa, qb, c->p);
  }
  else {
    quat_mul(q, qa, qb);
  }
  const double s = gmath_sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
  double deg = 0.0;
  if (s > 0.0) {
    axis[0] = q[0] / s;
    axis[1] = q[1] / s;
    axis[2] = q[2] / s;
    deg = rad2deg(2.0 * gmath_atan2(s, q[3]));
  }
  put(c, "rotate3d(");
  put_number(c, axis[0]);
  put(c, ", ");
  put_number(c, axis[1]);
  put(c, ", ");
  put_number(c, axis[2]);
  put(c, ", ");
  put_dim(c, deg, GTEXT_CSS_UNIT_DEG);
  put(c, ")");
}

static void pair_skew(ctx * c, const tfn * a, const tfn * b) {
  const GTEXT_CSS_Transform_Arg * xa = a->f.args;
  const GTEXT_CSS_Transform_Arg * xb = b->f.args;
  double ux, uy, vx, vy;
  angle ax = angle_of(&xa[0]), bx = angle_of(&xb[0]);
  angle ay = a->f.op == GTEXT_CSS_TRANSFORM_SKEW && a->f.arg_count > 1 ? angle_of(&xa[1]) : (angle){0.0, 0.0, GTEXT_CSS_UNIT_NONE};
  angle by = b->f.op == GTEXT_CSS_TRANSFORM_SKEW && b->f.arg_count > 1 ? angle_of(&xb[1]) : (angle){0.0, 0.0, GTEXT_CSS_UNIT_NONE};
  if (a->f.op != GTEXT_CSS_TRANSFORM_SKEW) {
    put(c, a->f.op == GTEXT_CSS_TRANSFORM_SKEW_X ? "skewX(" : "skewY(");
    const GTEXT_CSS_Unit u = angle_unit(&ax, &bx, &ux, &vx);
    put_dim(c, nb(c, ux, vx, false), u);
    put(c, ")");
    return;
  }
  const GTEXT_CSS_Unit u1 = angle_unit(&ax, &bx, &ux, &vx);
  const GTEXT_CSS_Unit u2 = angle_unit(&ay, &by, &uy, &vy);
  const double y = nb(c, uy, vy, false);
  put(c, "skew(");
  put_dim(c, nb(c, ux, vx, false), u1);
  if (y != 0.0) {
    put(c, ", ");
    put_dim(c, y, u2);
  }
  put(c, ")");
}

/// The one pair of `matrix()`, `matrix3d()` or `perspective()`: converted to 4x4 matrices and combined as matrices. `matrix()` with `matrix()` is decomposed in the plane and written as `matrix()`;
/// `perspective()` with `perspective()` is written as one (the matrix of a perspective has only its perspective component). False when a matrix cannot be decomposed.
static bool pair_matrix(ctx * c, const tfn * a, const tfn * b) {
  mat ma, mb;
  if (!fn_matrix(a, &ma) || !fn_matrix(b, &mb)) {
    return false;
  }
  if (a->f.op == GTEXT_CSS_TRANSFORM_MATRIX) {
    dec2 da, db;
    double det = 0.0;
    if (!mat_invert(&ma, NULL, &det) || !mat_invert(&mb, NULL, &det) || !decompose2(&ma, &da) || !decompose2(&mb, &db)) {
      return false;
    }
    const dec2 r = dec2_combine(c, da, db);
    const mat m = recompose2(&r);
    if (!mat_finite(&m)) {
      return false;
    }
    put(c, "matrix(");
    const int idx[6] = {0, 1, 4, 5, 12, 13};
    for (int i = 0; i < 6; i++) {
      if (i) {
        put(c, ", ");
      }
      put_number(c, m.m[idx[i]]);
    }
    put(c, ")");
    return true;
  }
  if (a->f.op == GTEXT_CSS_TRANSFORM_PERSPECTIVE) {
    /* the perspective component m34 = -1/d, combined as the number it is (one-based: the identity's m44 is the 1 of the perspective vector, not m34) */
    const double m34 = nb(c, ma.m[11], mb.m[11], false);
    if (m34 == 0.0) {
      put(c, "perspective(none)");
    }
    else if (m34 < 0.0) {
      put(c, "perspective(");
      put_dim(c, -1.0 / m34, GTEXT_CSS_UNIT_PX);
      put(c, ")");
    }
    else {
      mat m = mat_identity();
      m.m[11] = m34;
      put_matrix3d(c, &m);
    }
    return true;
  }
  dec3 da, db;
  if (!decompose3(&ma, &da) || !decompose3(&mb, &db)) {
    return false;
  }
  const dec3 r = dec3_combine(c, &da, &db);
  const mat m = recompose3(&r);
  if (!mat_finite(&m)) {
    return false;
  }
  put_matrix3d(c, &m);
  return true;
}

static bool is_matrix_like(top o) {
  return o == GTEXT_CSS_TRANSFORM_MATRIX || o == GTEXT_CSS_TRANSFORM_MATRIX_3D || o == GTEXT_CSS_TRANSFORM_PERSPECTIVE;
}

/// A pair of functions combined as one function. False: the pair cannot be a function pair (no common name or primitive, or both are matrices), `*is_pair` says which.
static bool combine_pair(ctx * c, const tfn * a, const tfn * b, bool * ok) {
  *ok = true;
  top prim;
  if (a->f.op == b->f.op && is_matrix_like(a->f.op)) {
    *ok = pair_matrix(c, a, b);
    return true;
  }
  if (!pairable(a, b, &prim)) {
    return false;
  }
  if (is_translate_family(prim)) {
    pair_translate(c, a, b, prim);
  }
  else if (is_scale_family(prim)) {
    pair_scale(c, a, b, prim);
  }
  else if (is_rotate_family(prim)) {
    pair_rotate(c, a, b, prim);
  }
  else {
    pair_skew(c, a, b);
  }
  return true;
}

/* ---- the entry point --------------------------------------------------------------------------------------------------------------------------- */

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

GTEXT_CSS_Status css_interp_transform(const GTEXT_Allocator * alloc, css_blend_op op, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b, double p, char ** text, size_t * length, bool * discrete,
    bool * handled) {
  *handled = false;
  tlist la = {alloc, NULL, 0, 0}, lb = {alloc, NULL, 0, 0};
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  const read_result ra = tlist_read(&la, a);
  const read_result rb = ra == READ_YES ? tlist_read(&lb, b) : READ_NO;
  if (ra == READ_OOM || rb == READ_OOM) {
    st = GTEXT_CSS_E_OOM;
    goto done;
  }
  if (ra != READ_YES || rb != READ_YES || (la.n == 0 && lb.n == 0)) {
    goto done;
  }
  *handled = true;
  if (op == CSS_BLEND_ADD) {
    /* "Addition of two transform lists is list concatenation" */
    const GTEXT_CSS_Value * pick = la.n == 0 ? b : (lb.n == 0 ? a : NULL);
    if (pick) {
      char * t = value_text(alloc, pick, length);
      if (!t) {
        st = GTEXT_CSS_E_OOM;
        goto done;
      }
      *text = t;
      goto done;
    }
    size_t na = 0, nb_ = 0;
    char * ta = value_text(alloc, a, &na);
    char * tb = value_text(alloc, b, &nb_);
    char * joined = ta && tb ? gtext_allocator_malloc(alloc, na + nb_ + 2) : NULL;
    if (joined) {
      memcpy(joined, ta, na);
      joined[na] = ' ';
      memcpy(joined + na + 1, tb, nb_);
      joined[na + 1 + nb_] = '\0';
      *text = joined;
      *length = na + 1 + nb_;
    }
    else {
      st = GTEXT_CSS_E_OOM;
    }
    gtext_allocator_free(alloc, ta);
    gtext_allocator_free(alloc, tb);
    goto done;
  }
  /* "extend the shorter list to the length of the longer list, setting the function at each additional position to the identity transform function matching the function at the corresponding position
     in the longer list" */
  tlist * shorter = la.n < lb.n ? &la : &lb;
  const tlist * longer = la.n < lb.n ? &lb : &la;
  for (size_t i = shorter->n; i < longer->n; i++) {
    const tfn id = identity_of(&longer->v[i]);
    if (!tlist_push(shorter, &id)) {
      st = GTEXT_CSS_E_OOM;
      goto done;
    }
  }
  ctx c;
  c.al = alloc;
  c.op = op;
  c.p = p;
  c.oom = false;
  c.status = GTEXT_CSS_E_OOM;
  tb_init(&c.out, alloc);
  bool failed = false;
  for (size_t i = 0; i < la.n && !failed && !c.oom; i++) {
    if (i) {
      put(&c, " ");
    }
    bool ok = true;
    if (combine_pair(&c, &la.v[i], &lb.v[i], &ok)) {
      failed = !ok;
      continue;
    }
    /* no common name or primitive: "post-multiply the remaining transform functions in each of V_a and V_b respectively to produce two 4x4 matrices", combine those, and stop */
    failed = !remainder_combine(&c, &la, &lb, i);
    break;
  }
  if (c.oom) {
    tb_free(&c.out);
    st = c.status;
    goto done;
  }
  if (failed) {
    tb_free(&c.out);
    const GTEXT_CSS_Value * pick = op == CSS_BLEND_LERP && p < 0.5 ? a : b;
    char * t = value_text(alloc, pick, length);
    if (!t) {
      st = GTEXT_CSS_E_OOM;
      goto done;
    }
    *text = t;
    if (discrete) {
      *discrete = true;
    }
    goto done;
  }
  *text = tb_take(&c.out, length);
  if (!*text) {
    st = GTEXT_CSS_E_OOM;
  }
done:
  tlist_free(&la);
  tlist_free(&lb);
  return st;
}
