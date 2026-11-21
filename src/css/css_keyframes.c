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
 * `@keyframes` as a typed struct (css_keyframes.h): the blocks as written, normalized to one frame per offset in ascending order.
 */

#include <stdlib.h>
#include <string.h>

#include <ghoti.io/math/decimal.h>
#include <ghoti.io/text/css/css_keyframes.h>

#include "css_atrule_internal.h"

typedef struct {
  double offset;
  size_t order;       ///< The block's place among the blocks (document order).
  const GTEXT_CSS_Atrule * block;
  bool has_range;     ///< Attached to a named timeline range: `range` and `percent`, and no offset.
  int range;
  double percent;
} slot;

/// `<timeline-range-name> <percentage [0,100]>` as the parser kept a selector that needs a timeline (css_atrule.c keyframe_selectors()): the serialized text. A `calc()` or anything else is not read.
static bool range_selector(const char * text, int * range, double * percent) {
  static const char * const NAMES[] = {"cover", "contain", "entry", "exit", "entry-crossing", "exit-crossing"};   /* GTEXT_CSS_ANIM_RANGE_COVER.. in order */
  if (!text) {
    return false;
  }
  size_t i = 0;
  while (text[i] && text[i] != ' ') {
    i++;
  }
  if (!text[i]) {
    return false;
  }
  int found = 0;
  for (int k = 0; k < 6; k++) {
    const size_t n = strlen(NAMES[k]);
    if (i == n) {
      size_t c = 0;
      while (c < n && ((text[c] >= 'A' && text[c] <= 'Z' ? text[c] + 32 : text[c]) == NAMES[k][c])) {
        c++;
      }
      if (c == n) {
        found = k + 1;
      }
    }
  }
  if (!found) {
    return false;
  }
  while (text[i] == ' ') {
    i++;
  }
  double v = 0.0;
  size_t used = 0;
  const size_t rest = strlen(text + i);
  if (!(text[i] >= '0' && text[i] <= '9') && text[i] != '.') {
    return false;
  }
  if (gmath_decimal_parse(text + i, rest, &v, &used, NULL) != GMATH_OK || used + 1 != rest || text[i + used] != '%' || !(v >= 0.0 && v <= 100.0)) {
    return false;
  }
  *range = found;
  *percent = v;
  return true;
}

static int slot_cmp(const void * a, const void * b) {
  const slot * x = a;
  const slot * y = b;
  if (x->offset != y->offset) {
    return x->offset < y->offset ? -1 : 1;
  }
  return x->order < y->order ? -1 : (x->order > y->order);
}

void gtext_css_keyframes_free(GTEXT_CSS_Keyframes * k) {
  if (k) {
    holder * h = k->priv_;
    const GTEXT_Allocator a = h->alloc;
    holder_free(h);
    gtext_allocator_free(&a, k);
  }
}

GTEXT_CSS_Status gtext_css_keyframes_from_atrule(const GTEXT_CSS_Atrule * rule, GTEXT_CSS_Keyframes ** out) {
  if (!rule || !out || gtext_css_atrule_kind(rule) != GTEXT_CSS_ATRULE_KEYFRAMES) {
    return GTEXT_CSS_E_INVALID;
  }
  *out = NULL;
  const GTEXT_Allocator * al = &rule->alloc;
  GTEXT_CSS_Keyframes * k = gtext_allocator_calloc(al, 1, sizeof *k);
  if (!k) {
    return GTEXT_CSS_E_OOM;
  }
  holder * h = holder_new(al);
  if (!h) {
    gtext_allocator_free(al, k);
    return GTEXT_CSS_E_OOM;
  }
  k->priv_ = h;
  k->rule = rule;
  bool oom = false;
  GTEXT_CSS_String nm;
  bool quoted = false;
  if (gtext_css_atrule_name_at(rule, 0, &nm, &quoted)) {
    k->name = copy_string(h, &nm, &oom);
    k->name_is_string = quoted;
  }
  k->block_count = rule->nkids;
  size_t total = 0;
  for (size_t i = 0; i < rule->nkids; i++) {
    total += rule->kids[i]->noffsets;
  }
  slot * slots = gtext_allocator_malloc(al, (total ? total : 1) * sizeof *slots);
  if (!slots) {
    gtext_css_keyframes_free(k);
    return GTEXT_CSS_E_OOM;
  }
  size_t n = 0;
  for (size_t i = 0; i < rule->nkids; i++) {
    const GTEXT_CSS_Atrule * b = rule->kids[i];
    for (size_t j = 0; j < b->noffsets; j++) {
      memset(&slots[n], 0, sizeof slots[n]);
      if (b->offsets[j] < 0) {
        /* a selector that needs a timeline is attached to a named range; one that needs sibling-index() or a calc() is not read */
        if (!range_selector(b->seltext ? b->seltext[j] : NULL, &slots[n].range, &slots[n].percent)) {
          continue;
        }
        slots[n].has_range = true;
      }
      else {
        slots[n].offset = b->offsets[j];
      }
      slots[n].order = n;
      slots[n].block = b;
      n++;
    }
  }
  /* the blocks as written, one for each selector that has an offset, before the sort */
  GTEXT_CSS_Keyframe * entries = css_arena_alloc(&h->arena, (n ? n : 1) * sizeof *entries);
  if (!entries) {
    oom = true;
  }
  for (size_t i = 0; entries && i < n && !oom; i++) {
    const GTEXT_CSS_Atrule * b = slots[i].block;
    GTEXT_CSS_Keyframe_Property * arr = css_arena_alloc(&h->arena, (b->nds ? b->nds : 1) * sizeof *arr);
    if (!arr) {
      oom = true;
      break;
    }
    size_t np = 0;
    for (size_t d = 0; d < b->nds; d++) {
      const atrule_desc * ds = &b->ds[d];
      GTEXT_CSS_Keyframe_Property p;
      p.property = ds->prop;
      p.name.data = ds->name;
      p.name.length = ds->name_len;
      p.text.data = ds->text;
      p.text.length = ds->text_len;
      p.set = ds->pv.set;
      for (size_t q = 0; q < np; q++) {
        if (arr[q].name.length == p.name.length && memcmp(arr[q].name.data, p.name.data, p.name.length) == 0) {
          memmove(&arr[q], &arr[q + 1], (np - q - 1) * sizeof *arr);
          np--;
          break;
        }
      }
      arr[np++] = p;
    }
    entries[i].offset = slots[i].offset;
    entries[i].properties = arr;
    entries[i].property_count = np;
    entries[i].has_range = slots[i].has_range;
    entries[i].range_name = slots[i].range;
    entries[i].range_percent = slots[i].percent;
  }
  /* the normalized list is of the keyframes that have an offset: the ones attached to a named range are placed by the sampler, which knows the timeline */
  size_t keep = 0;
  for (size_t i = 0; i < n; i++) {
    if (!slots[i].has_range) {
      slots[keep++] = slots[i];
    }
  }
  const size_t blocks_total = n;
  n = keep;
  qsort(slots, n, sizeof *slots, slot_cmp);
  GTEXT_CSS_Keyframe * frames = css_arena_alloc(&h->arena, (n ? n : 1) * sizeof *frames);
  if (!frames) {
    oom = true;
  }
  size_t nf = 0;
  for (size_t i = 0; frames && i < n && !oom;) {
    size_t j = i;
    size_t props = 0;
    while (j < n && slots[j].offset == slots[i].offset) {
      props += slots[j].block->nds;
      j++;
    }
    GTEXT_CSS_Keyframe_Property * arr = css_arena_alloc(&h->arena, (props ? props : 1) * sizeof *arr);
    if (!arr) {
      oom = true;
      break;
    }
    size_t np = 0;
    for (size_t s = i; s < j; s++) {
      const GTEXT_CSS_Atrule * b = slots[s].block;
      for (size_t d = 0; d < b->nds; d++) {
        const atrule_desc * ds = &b->ds[d];
        GTEXT_CSS_Keyframe_Property p;
        p.property = ds->prop;
        p.name.data = ds->name;
        p.name.length = ds->name_len;
        p.text.data = ds->text;
        p.text.length = ds->text_len;
        p.set = ds->pv.set;
        /* a later declaration of a property replaces the earlier one, and takes the place of the later: where a shorthand and a longhand overlap, the order of the declarations decides */
        for (size_t q = 0; q < np; q++) {
          if (arr[q].name.length == p.name.length && memcmp(arr[q].name.data, p.name.data, p.name.length) == 0) {
            memmove(&arr[q], &arr[q + 1], (np - q - 1) * sizeof *arr);
            np--;
            break;
          }
        }
        arr[np++] = p;
      }
    }
    frames[nf].offset = slots[i].offset;
    frames[nf].properties = arr;
    frames[nf].property_count = np;
    nf++;
    i = j;
  }
  gtext_allocator_free(al, slots);
  if (oom) {
    gtext_css_keyframes_free(k);
    return GTEXT_CSS_E_OOM;
  }
  k->frames = frames;
  k->frame_count = nf;
  k->blocks = entries;
  k->entry_count = blocks_total;
  *out = k;
  return GTEXT_CSS_OK;
}
