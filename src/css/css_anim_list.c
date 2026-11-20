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
 * The combination of two lists whose animation type is "repeatable list" (CSS Values 4, "Combining values", and CSS Gaps 1, "Interpolation of list values").
 *
 * **Repeatable lists.** The two comma-separated lists are repeated to the length of their least common multiple and combined item by item, each pair by its own type: `10px` and
 * `20px, 30px` are `10px, 10px` and `20px, 30px`. Interpolation, addition and accumulation take these steps alike.
 *
 * **Repeaters** (CSS Gaps 1, 'rule-color', 'rule-width'). An integer repeater, `repeat(2, 5px, 10px)`, is expanded into its values first. A list that has an *auto repeater*,
 * `10px, repeat(auto, 20px), 30px`, is split into the values before it (leading), those inside (auto) and those after it (trailing): if only one of the two lists has one, or the numbers of
 * leading values, or of trailing values, differ, the pair is discrete; otherwise the leading and the trailing values are combined item by item and the auto values as repeatable lists, and the
 * result has the auto repeater with the combined auto values.
 *
 * A pair whose least common multiple would be more than MAX_ITEMS items is discrete, and so is a value that is not a list of this shape.
 */

#include <string.h>

#include "css_anim_internal.h"
#include "css_shorthand_internal.h"

/// The most items a list is expanded to (the length of the least common multiple of two lists is the product of their lengths when they are coprime).
#define MAX_ITEMS 4096

typedef struct {
  const GTEXT_Allocator * al;
  const GTEXT_CSS_Value ** v;
  size_t n, cap;
  bool has_auto;
  size_t auto_at, auto_n;
  bool bad;   ///< The value is not of this shape (or has too many items): the pair is discrete.
  bool oom;
} seq;

static void seq_free(seq * s) {
  gtext_allocator_free(s->al, (void *)s->v);
  s->v = NULL;
}

static bool seq_push(seq * s, const GTEXT_CSS_Value * v) {
  if (s->n >= MAX_ITEMS) {
    s->bad = true;
    return false;
  }
  if (s->n == s->cap) {
    const size_t cap = s->cap ? s->cap * 2 : 8;
    const GTEXT_CSS_Value ** bigger = gtext_allocator_realloc(s->al, (void *)s->v, cap * sizeof *bigger);
    if (!bigger) {
      s->bad = true;
      s->oom = true;
      return false;
    }
    s->v = bigger;
    s->cap = cap;
  }
  s->v[s->n++] = v;
  return true;
}

static bool is_word(const GTEXT_CSS_Value * v, const char * w) {
  const size_t n = strlen(w);
  if (v->kind != GTEXT_CSS_VAL_KEYWORD || v->text.length != n) {
    return false;
  }
  for (size_t i = 0; i < n; i++) {
    char c = v->text.data[i];
    if (c >= 'A' && c <= 'Z') {
      c = (char)(c + 32);
    }
    if (c != w[i]) {
      return false;
    }
  }
  return true;
}

static bool is_comma_token(const GTEXT_CSS_Value * v) {
  return v->kind == GTEXT_CSS_VAL_TOKEN && v->text.length == 1 && v->text.data[0] == ',';
}

static bool is_repeat(const GTEXT_CSS_Value * v) {
  if (v->kind != GTEXT_CSS_VAL_FUNCTION || v->text.length != 6) {
    return false;
  }
  static const char w[] = "repeat";
  for (size_t i = 0; i < 6; i++) {
    char c = v->text.data[i];
    if (c >= 'A' && c <= 'Z') {
      c = (char)(c + 32);
    }
    if (c != w[i]) {
      return false;
    }
  }
  return true;
}

/// Whether a value has the structure of a comma list with a repeater in it: a comma token, a repeat() function, or a list that has one inside it.
static bool has_structure(const GTEXT_CSS_Value * v, int depth) {
  if (is_comma_token(v) || is_repeat(v)) {
    return true;
  }
  if (v->kind != GTEXT_CSS_VAL_LIST || depth > 4) {
    return false;
  }
  for (size_t i = 0; i < v->child_count; i++) {
    if (has_structure(&v->children[i], depth + 1)) {
      return true;
    }
  }
  return false;
}

/// Whether a list is a list of this layer's kind: comma separated, or the space-separated list the grammar makes of a comma list that has a repeater in it (its commas are tokens, and the
/// values after a repeater are nested lists).
static bool is_item_list(const GTEXT_CSS_Value * v) {
  if (v->kind != GTEXT_CSS_VAL_LIST) {
    return false;
  }
  return v->separator == GTEXT_CSS_SEP_COMMA || (v->separator == GTEXT_CSS_SEP_SPACE && has_structure(v, 0));
}

/// The items of a value in order, the integer repeaters expanded, and where the auto repeater's values are.
static void walk(seq * s, const GTEXT_CSS_Value * v, int depth) {
  if (s->bad || depth > 16) {
    s->bad = true;
    return;
  }
  if (v->kind == GTEXT_CSS_VAL_LIST && v->separator == GTEXT_CSS_SEP_SPACE && v->child_count == 1) {
    walk(s, &v->children[0], depth + 1);   /* the grammar's one-item list: `repeat(auto, ...)` alone */
    return;
  }
  if (is_item_list(v)) {
    for (size_t i = 0; i < v->child_count && !s->bad; i++) {
      if (!is_comma_token(&v->children[i])) {
        walk(s, &v->children[i], depth + 1);
      }
    }
    return;
  }
  if (is_repeat(v)) {
    const GTEXT_CSS_Value * args = v->child_count == 1 ? &v->children[0] : NULL;
    if (!args || args->kind != GTEXT_CSS_VAL_LIST || args->child_count != 2) {
      s->bad = true;
      return;
    }
    const GTEXT_CSS_Value * count = &args->children[0];
    const GTEXT_CSS_Value * inner = &args->children[1];
    if (is_word(count, "auto")) {
      if (s->has_auto) {
        s->bad = true;
        return;
      }
      s->has_auto = true;
      s->auto_at = s->n;
      walk(s, inner, depth + 1);
      s->auto_n = s->n - s->auto_at;
      return;
    }
    if ((count->kind != GTEXT_CSS_VAL_INTEGER && count->kind != GTEXT_CSS_VAL_NUMBER) || count->number < 1.0 || count->number > MAX_ITEMS || count->number != (double)(size_t)count->number) {
      s->bad = true;
      return;
    }
    const size_t start = s->n;
    walk(s, inner, depth + 1);
    const size_t len = s->n - start;
    for (size_t r = 1; r < (size_t)count->number && !s->bad && len; r++) {
      for (size_t i = 0; i < len && !s->bad; i++) {
        seq_push(s, s->v[start + i]);
      }
    }
    return;
  }
  seq_push(s, v);
}

static size_t gcd(size_t a, size_t b) {
  while (b) {
    const size_t t = a % b;
    a = b;
    b = t;
  }
  return a;
}

typedef struct {
  const GTEXT_Allocator * al;
  css_blend_op op;
  double p;
  const GTEXT_CSS_Value * current;
  tbuf out;
  bool first;
  bool oom;
  bool bad;   ///< The pair is discrete.
} gen;

static void put_text(gen * g, const char * t, size_t n) {
  if (!tb_put(&g->out, t, n)) {
    g->oom = true;
  }
}

/// One item pair, combined by its own type, as the next item of the output.
static void put_item(gen * g, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b) {
  char * t = NULL;
  size_t n = 0;
  bool discrete = false;
  const GTEXT_CSS_Status st = css_interp_text(g->al, g->op, a, b, g->p, g->current, &t, &n, &discrete);
  if (st != GTEXT_CSS_OK) {
    g->oom = true;
    return;
  }
  if (!g->first) {
    put_text(g, ", ", 2);
  }
  g->first = false;
  put_text(g, t, n);
  gtext_allocator_free(g->al, t);
}

/// The items of `x` and `y` repeated to their least common multiple, combined one by one. False when the length is too much.
static bool put_repeated(gen * g, const GTEXT_CSS_Value * const * x, size_t nx, const GTEXT_CSS_Value * const * y, size_t ny) {
  if (nx == 0 || ny == 0) {
    return nx == ny;
  }
  const size_t l = nx / gcd(nx, ny) * ny;
  if (l > MAX_ITEMS) {
    return false;
  }
  for (size_t i = 0; i < l && !g->oom; i++) {
    put_item(g, x[i % nx], y[i % ny]);
  }
  return true;
}

GTEXT_CSS_Status css_interp_repeatable(const GTEXT_Allocator * alloc, css_blend_op op, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b, double p, const GTEXT_CSS_Value * current_color,
    char ** text, size_t * length, bool * discrete) {
  if (!alloc) {
    alloc = gtext_allocator_default();
  }
  *discrete = false;
  seq sa = {alloc, NULL, 0, 0, false, 0, 0, false, false}, sb = {alloc, NULL, 0, 0, false, 0, 0, false, false};
  walk(&sa, a, 0);
  walk(&sb, b, 0);
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  gen g;
  g.al = alloc;
  g.op = op;
  g.p = p;
  g.current = current_color;
  g.first = true;
  g.oom = false;
  g.bad = sa.bad || sb.bad;
  tb_init(&g.out, alloc);
  if (!g.bad && sa.has_auto != sb.has_auto) {
    g.bad = true;   /* "If only one of from or to contains an auto-repeater, we fall back to discrete interpolation" */
  }
  const size_t lead_a = sa.has_auto ? sa.auto_at : sa.n, lead_b = sb.has_auto ? sb.auto_at : sb.n;
  const size_t trail_a = sa.has_auto ? sa.n - sa.auto_at - sa.auto_n : 0, trail_b = sb.has_auto ? sb.n - sb.auto_at - sb.auto_n : 0;
  if (!g.bad && sa.has_auto && (lead_a != lead_b || trail_a != trail_b)) {
    g.bad = true;   /* the leading values or the trailing values differ in number */
  }
  if (!g.bad && !sa.has_auto) {
    g.bad = !put_repeated(&g, sa.v, sa.n, sb.v, sb.n);
  }
  else if (!g.bad) {
    for (size_t i = 0; i < lead_a && !g.oom; i++) {
      put_item(&g, sa.v[i], sb.v[i]);
    }
    if (!g.first) {
      put_text(&g, ", ", 2);
    }
    put_text(&g, "repeat(auto, ", 13);
    g.first = true;
    g.bad = !put_repeated(&g, sa.v + sa.auto_at, sa.auto_n, sb.v + sb.auto_at, sb.auto_n) || (sa.auto_n == 0 || sb.auto_n == 0);
    put_text(&g, ")", 1);
    g.first = false;
    for (size_t i = 0; i < trail_a && !g.oom; i++) {
      put_item(&g, sa.v[sa.auto_at + sa.auto_n + i], sb.v[sb.auto_at + sb.auto_n + i]);
    }
  }
  const bool seq_oom = sa.oom || sb.oom;
  seq_free(&sa);
  seq_free(&sb);
  g.oom = g.oom || seq_oom;
  if (g.oom) {
    st = GTEXT_CSS_E_OOM;
    tb_free(&g.out);
    return st;
  }
  if (g.bad) {
    tb_free(&g.out);
    *discrete = true;
    const GTEXT_CSS_Value * pick = op == CSS_BLEND_LERP && p < 0.5 ? a : b;
    GTEXT_CSS_Serialize_Options so;
    memset(&so, 0, sizeof so);
    so.allocator = alloc;
    return gtext_css_serialize_value_buffer(pick, &so, text, length);
  }
  *text = tb_take(&g.out, length);
  return *text ? GTEXT_CSS_OK : GTEXT_CSS_E_OOM;
}

/* ---- track lists --------------------------------------------------------------------------------------------------------------------------------- */

/// A track list (`grid-template-columns`, `grid-template-rows`) as its tracks and the line names around them: `tracks[i]` is the i-th track size and `names[i]` the line names before it (NULL for
/// none), `names[n]` those after the last.
typedef struct {
  const GTEXT_Allocator * al;
  const GTEXT_CSS_Value ** tracks;
  const GTEXT_CSS_Value ** names;   ///< One more than the tracks.
  size_t n, cap;
  const GTEXT_CSS_Value * pending;  ///< The line names read and not yet followed by a track.
  bool bad;
  bool oom;
} tracks;

static bool is_names_block(const GTEXT_CSS_Value * v) {
  return v->kind == GTEXT_CSS_VAL_BLOCK && v->text.length == 1 && v->text.data[0] == '[';
}

static void tracks_free(tracks * t) {
  gtext_allocator_free(t->al, (void *)t->tracks);
  gtext_allocator_free(t->al, (void *)t->names);
}

/// The tracks of a value in order. The grammar wraps each item in lists of one or two values (a track, or its line names and the track), so any list is walked through; a block `[...]` is line names,
/// and any other value is a track, except for a `repeat()`, whose combination is the generic one's (§ 7.2.3.3): the list is `bad` for this reading.
static void tracks_walk(tracks * t, const GTEXT_CSS_Value * v, int depth) {
  if (t->bad || depth > 8) {
    t->bad = true;
    return;
  }
  if (is_names_block(v)) {
    if (t->pending) {
      t->bad = true;   /* two names in a row: not what the grammar makes */
    }
    t->pending = v;
    return;
  }
  if (v->kind == GTEXT_CSS_VAL_LIST) {
    for (size_t i = 0; i < v->child_count && !t->bad; i++) {
      tracks_walk(t, &v->children[i], depth + 1);
    }
    return;
  }
  if (v->kind == GTEXT_CSS_VAL_FUNCTION && v->text.length == 6 && is_repeat(v)) {
    t->bad = true;
    return;
  }
  if (t->n + 1 >= t->cap) {
    const size_t cap = t->cap ? t->cap * 2 : 16;
    const GTEXT_CSS_Value ** tr = gtext_allocator_realloc(t->al, (void *)t->tracks, cap * sizeof *tr);
    if (!tr) {
      t->bad = t->oom = true;
      return;
    }
    t->tracks = tr;
    const GTEXT_CSS_Value ** nm = gtext_allocator_realloc(t->al, (void *)t->names, (cap + 1) * sizeof *nm);
    if (!nm) {
      t->bad = t->oom = true;
      return;
    }
    t->names = nm;
    t->cap = cap;
  }
  t->names[t->n] = t->pending;
  t->pending = NULL;
  t->tracks[t->n++] = v;
}

GTEXT_CSS_Status css_interp_tracks(const GTEXT_Allocator * alloc, css_blend_op op, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b, double p, const GTEXT_CSS_Value * current_color,
    char ** text, size_t * length, bool * discrete) {
  if (!alloc) {
    alloc = gtext_allocator_default();
  }
  *discrete = false;
  GTEXT_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = alloc;
  tracks ta = {alloc, NULL, NULL, 0, 0, NULL, false, false}, tb = {alloc, NULL, NULL, 0, 0, NULL, false, false};
  if (a->kind == GTEXT_CSS_VAL_LIST && b->kind == GTEXT_CSS_VAL_LIST) {
    tracks_walk(&ta, a, 0);
    tracks_walk(&tb, b, 0);
    if (!ta.bad && !tb.bad && ta.n && ta.pending) {
      ta.names[ta.n] = ta.pending;
    }
    else if (!ta.bad && ta.n) {
      ta.names[ta.n] = NULL;
    }
    if (!tb.bad && tb.n && tb.pending) {
      tb.names[tb.n] = tb.pending;
    }
    else if (!tb.bad && tb.n) {
      tb.names[tb.n] = NULL;
    }
  }
  else {
    ta.bad = true;
  }
  if (ta.oom || tb.oom) {
    tracks_free(&ta);
    tracks_free(&tb);
    return GTEXT_CSS_E_OOM;
  }
  if (ta.bad || tb.bad || ta.n == 0 || ta.n != tb.n) {
    /* "if the list lengths match, by computed value type per item ...; discrete otherwise", and a list with a repeat() or a keyword is not read as tracks here */
    const bool whole_discrete = !ta.bad && !tb.bad && ta.n != tb.n;
    tracks_free(&ta);
    tracks_free(&tb);
    if (whole_discrete) {
      *discrete = true;
      return gtext_css_serialize_value_buffer(op == CSS_BLEND_LERP && p < 0.5 ? a : b, &so, text, length);
    }
    return css_interp_text(alloc, op, a, b, p, current_color, text, length, discrete);
  }
  /* "by computed value type per item": each pair of tracks by its own type, a pair that cannot be combined discrete by itself, and the line names are the end a discrete value gives */
  const tracks * names = op == CSS_BLEND_LERP && p < 0.5 ? &ta : &tb;
  tbuf out;
  tb_init(&out, alloc);
  bool oom = false;
  bool first = true;
  for (size_t i = 0; i <= ta.n && !oom; i++) {
    if (names->names[i]) {
      char * t = NULL;
      size_t n = 0;
      if (gtext_css_serialize_value_buffer(names->names[i], &so, &t, &n) != GTEXT_CSS_OK) {
        oom = true;
        break;
      }
      oom = (!first && !tb_put(&out, " ", 1)) || !tb_put(&out, t, n);
      first = false;
      gtext_css_serialize_buffer_free(&so, t);
    }
    if (i == ta.n || oom) {
      break;
    }
    char * t = NULL;
    size_t n = 0;
    bool item_discrete = false;
    GTEXT_CSS_Status st = css_interp_text(alloc, op, ta.tracks[i], tb.tracks[i], p, current_color, &t, &n, &item_discrete);
    if (st != GTEXT_CSS_OK) {
      oom = true;
      break;
    }
    oom = (!first && !tb_put(&out, " ", 1)) || !tb_put(&out, t, n);
    first = false;
    gtext_css_serialize_buffer_free(&so, t);
  }
  tracks_free(&ta);
  tracks_free(&tb);
  if (oom) {
    tb_free(&out);
    return GTEXT_CSS_E_OOM;
  }
  *text = tb_take(&out, length);
  return *text ? GTEXT_CSS_OK : GTEXT_CSS_E_OOM;
}
