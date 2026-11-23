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
 * Sampling the animations of one element at the times a caller gives (css_style.h, GTEXT_CSS_Style_Animation).
 *
 * The cascaded declarations of the element are computed once (the **base style**: "the computed value for that property in the absence of animations", the underlying value of
 * Web Animations 1). The `animation-*` longhands of that style are the effects. For each property a keyframe of an effect with a resolved time names, the value of the keyframe is
 * the property's computed value in the element's own context with the keyframe's declarations added to its cascade (so `em`, `var()`, `inherit` and `sibling-index()` in a keyframe
 * are the element's: "computed keyframes" are live). The effect value of Web Animations 1 is found between the two keyframes that bracket the progress, the effects of a property are
 * composited in the order of the names, and the result is declared in the animation origin, which overrides every normal declaration and nothing important. The style is then computed
 * again from that, so that what depends on the animated value (the children that inherit it, a `var()` that reads an animated custom property, an `em`) sees it.
 *
 * The time is the caller's: an effect whose time is not given is not sampled and its properties are reported (css_anim_untimed), so that a resolved value can say that the underlying
 * value stands for lack of a timeline.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <ghoti.io/text/animation/timing.h>
#include <ghoti.io/text/css/css_animation.h>
#include <ghoti.io/text/css/css_style.h>

#include "css_anim_internal.h"
#include "css_cascade_internal.h"
#include "css_compute_internal.h"
#include "css_creg.h"
#include "css_pseudo_apply.h"
#include "css_substitute_internal.h"

/// The iteration count of `infinite`, made by arithmetic on a volatile zero as the rest of the library does (no <math.h>).
static double infinite_count(void) {
  volatile double zero = 0.0;
  return 1.0 / zero;
}

#define MAX_KEYS 8192u

/* ---- values --------------------------------------------------------------------------------------------------------------------------------------- */

/// One value of one property: a typed computed value (retained), or for an unregistered custom property its text.
typedef struct {
  GTEXT_CSS_Value_Set * set;
  char * text;
  size_t length;
} val;

typedef struct {
  GTEXT_CSS_Property_Id id;   ///< A longhand, or 0 for a custom property.
  char * name;                ///< A custom property's name (owned).
  size_t name_length;
} key;

/// One effect with a resolved time.
typedef struct {
  GTEXT_CSS_Anim_Effect effect;
  const GTEXT_CSS_Keyframes * kf;
  uint32_t kf_context;               ///< The tree scope whose `@keyframes` rule `kf` is: what its declarations refer to by name (a `--f()` in a keyframe is that tree scope's function).
  GTEXT_CSS_Anim_Timing timing;
  int * cover;                       ///< By frame and key: the declaration of the frame that sets the key (the last one wins), -1 for none.
  GTEXT_CSS_Easing ** ease;          ///< By frame: the `animation-timing-function` the keyframe declares (owned), or NULL.
  int * comp;                        ///< By frame: the `animation-composition` the keyframe declares, -1 for none.
  GTEXT_CSS_Computed_Style ** frame; ///< By frame: the style computed with the frame's declarations added (owned), or NULL until needed.
  int sort_class;                    ///< The place in the composite order: 1 a transition's replaced effect, 2 an effect of the list (or a CSS animation's replaced one), 3 a script animation's.
  size_t sort_index;                 ///< Within a class: the place in the `animation-name` list (class 2: twice it, plus one; an effect of another owner is at the even place below the list's next effect).
  size_t sort_order;                 ///< Within a place: the place in the document's composite order (the effects of other owners stacked at one place).
  GTEXT_CSS_Keyframe * gframes;      ///< The keyframes of the `@keyframes` rule grouped as the effect has them (build_groups()), when the rule gives its blocks: `own_kf.frames`.
  GTEXT_CSS_Keyframe_Property ** gprops;   ///< The properties of each group (owned).
  size_t ngroups;
  bool script;                       ///< The effect of a script animation: `kf` is `own_kf`, `ease` and `comp` are the effect's and are not owned, and `timing` is the effect's.
  GTEXT_CSS_Keyframes own_kf;
  bool iteration_accumulate;         ///< The iteration composite operation is `accumulate`.
  double current_iteration;
} entry;

typedef struct {
  const GTEXT_CSS_Compute_Context * cc;
  const GTEXT_CSS_Registry * reg;
  GTEXT_Allocator al;
  const GTEXT_CSS_Style_Options * options;
  GTEXT_CSS_Element_Handle element;
  const GTEXT_CSS_Computed_Style * parent;
  const GTEXT_CSS_Declaration_Block * base;
  const css_anim_rollback * rollback;   ///< How `revert` is rolled back, or NULL.
  GTEXT_CSS_Computed_Style * base_style;
  GTEXT_CSS_Property_Id id_timing, id_composition;
  GTEXT_CSS_Easing * linear;            ///< The `linear` easing function: the keyframe-specific easing of a keyframe made from the underlying value, and of one that gave none.
  unsigned asked_pseudo;
  GTEXT_CSS_Compute_Result * failure;   ///< What the compute that failed said (the style's result carries it: which callback or property was missing).
  key * keys;
  size_t nkeys, capkeys;
  entry * entries;
  size_t nentries;
  size_t * ord;                         ///< The entries in composite order (indexes), when they are made.
} sampler;

static void val_free(const GTEXT_Allocator * al, val * v) {
  gtext_css_value_set_free(v->set);
  gtext_allocator_free(al, v->text);
  memset(v, 0, sizeof *v);
}

static const GTEXT_CSS_Value * val_root(const val * v) {
  return v->set ? gtext_css_value_set_root(v->set) : NULL;
}

/* ---- keys ------------------------------------------------------------------------------------------------------------------------------------------ */

static bool is_custom_name(const char * name, size_t n) {
  return n >= 2 && name[0] == '-' && name[1] == '-';
}

static size_t find_key(const sampler * s, GTEXT_CSS_Property_Id id, const char * name, size_t n) {
  for (size_t i = 0; i < s->nkeys; i++) {
    const key * k = &s->keys[i];
    if (id ? k->id == id : (k->id == 0 && k->name_length == n && memcmp(k->name, name, n) == 0)) {
      return i;
    }
  }
  return (size_t)-1;
}

static GTEXT_CSS_Status add_key(sampler * s, GTEXT_CSS_Property_Id id, const char * name, size_t n) {
  if (find_key(s, id, name, n) != (size_t)-1) {
    return GTEXT_CSS_OK;
  }
  if (s->nkeys >= MAX_KEYS) {
    return GTEXT_CSS_E_LIMIT_DECLARATIONS;
  }
  if (s->nkeys == s->capkeys) {
    const size_t grown = s->capkeys ? s->capkeys * 2 : 16;
    key * bigger = gtext_allocator_realloc(&s->al, s->keys, grown * sizeof *bigger);
    if (!bigger) {
      return GTEXT_CSS_E_OOM;
    }
    s->keys = bigger;
    s->capkeys = grown;
  }
  key * k = &s->keys[s->nkeys];
  memset(k, 0, sizeof *k);
  k->id = id;
  if (!id) {
    k->name = gtext_allocator_malloc(&s->al, n + 1);
    if (!k->name) {
      return GTEXT_CSS_E_OOM;
    }
    memcpy(k->name, name, n);
    k->name[n] = '\0';
    k->name_length = n;
  }
  s->nkeys++;
  return GTEXT_CSS_OK;
}

/// Whether an animation of the property is applied at all: it must be animatable, and apply to the pseudo-element the style is of.
static bool animatable(const sampler * s, GTEXT_CSS_Property_Id id) {
  GTEXT_CSS_Property_Info pi;
  if (!gtext_css_registry_property_info(s->reg, id, &pi)) {
    return false;
  }
  if (pi.animation == GTEXT_CSS_ANIM_NOT_ANIMATABLE) {
    return false;
  }
  return !s->asked_pseudo || css_pseudo_applies(s->asked_pseudo, &pi);
}

typedef GTEXT_CSS_Status (*longhand_fn)(sampler * s, void * user, GTEXT_CSS_Property_Id id, const char * name, size_t n);

/// Call `fn` for each longhand a declared property sets (the property itself for a longhand, the longhands of a shorthand, nested ones through the stack) or for the custom
/// property. `all` sets none: a keyframe that wrote it animates nothing here.
static GTEXT_CSS_Status each_longhand(sampler * s, GTEXT_CSS_Property_Id id, const char * name, size_t n, longhand_fn fn, void * user) {
  if (is_custom_name(name, n)) {
    return fn(s, user, 0, name, n);   /* the registry gives the pattern `--*` an id; the key is the name */
  }
  if (!id) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Property_Id stack[64];
  size_t top = 0;
  stack[top++] = gtext_css_registry_resolve_alias(s->reg, id);
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  while (top && st == GTEXT_CSS_OK) {
    const GTEXT_CSS_Property_Id cur = stack[--top];
    GTEXT_CSS_Property_Info pi;
    if (!gtext_css_registry_property_info(s->reg, cur, &pi)) {
      continue;
    }
    if (!(pi.flags & GTEXT_CSS_PROP_SHORTHAND)) {
      st = fn(s, user, cur, NULL, 0);
      continue;
    }
    if (pi.name_length == 3 && memcmp(pi.name, "all", 3) == 0) {
      continue;
    }
    for (int pass = 0; pass < 2; pass++) {
      for (size_t i = 0;; i++) {
        const GTEXT_CSS_Property_Id lh = pass == 0 ? gtext_css_registry_longhand(s->reg, cur, i) : gtext_css_registry_reset_longhand(s->reg, cur, i);
        if (!lh) {
          break;
        }
        if (top < sizeof stack / sizeof *stack) {
          stack[top++] = lh;
        }
      }
    }
  }
  return st;
}

static GTEXT_CSS_Status collect_fn(sampler * s, void * user, GTEXT_CSS_Property_Id id, const char * name, size_t n) {
  (void)user;
  if (id && !animatable(s, id)) {
    return GTEXT_CSS_OK;
  }
  return add_key(s, id, name, n);
}

typedef struct {
  entry * e;
  size_t frame;
  int index;
} cover_args;

static GTEXT_CSS_Status cover_fn(sampler * s, void * user, GTEXT_CSS_Property_Id id, const char * name, size_t n) {
  cover_args * c = user;
  const size_t k = find_key(s, id, name, n);
  if (k != (size_t)-1) {
    c->e->cover[c->frame * s->nkeys + k] = c->index;
  }
  return GTEXT_CSS_OK;
}

static bool is_frame_attribute(const sampler * s, GTEXT_CSS_Property_Id id) {
  return id && (id == s->id_timing || id == s->id_composition);
}

/* ---- the entries ------------------------------------------------------------------------------------------------------------------------------------ */

static void entry_free(sampler * s, entry * e) {
  const size_t nf = e->kf ? e->kf->frame_count : 0;
  for (size_t f = 0; f < nf; f++) {
    if (e->ease && !e->script) {
      gtext_css_easing_free(e->ease[f]);
    }
    if (e->frame) {
      gtext_css_computed_free(e->frame[f]);
    }
  }
  for (size_t g = 0; g < e->ngroups; g++) {
    gtext_allocator_free(&s->al, e->gprops[g]);
  }
  gtext_allocator_free(&s->al, e->gprops);
  gtext_allocator_free(&s->al, e->gframes);
  gtext_allocator_free(&s->al, e->cover);
  gtext_allocator_free(&s->al, e->ease);
  gtext_allocator_free(&s->al, e->comp);
  gtext_allocator_free(&s->al, e->frame);
}

/// The `animation-timing-function` and `animation-composition` a keyframe declares, read through the registry's grammar: `*easing` is a new easing function (the caller frees it) or NULL when the keyframe
/// declares none that is valid (a `var()` is not: "KeyframeEffect.getKeyframes() returns animation-wide easing for var() keyframe easing"), `*comp` a GTEXT_CSS_Anim_Composite or -1.
static GTEXT_CSS_Status block_attributes(sampler * s, const GTEXT_CSS_Keyframe * fr, GTEXT_CSS_Easing ** easing, int * comp) {
  *easing = NULL;
  *comp = -1;
  for (size_t i = 0; i < fr->property_count; i++) {
    const GTEXT_CSS_Keyframe_Property * p = &fr->properties[i];
    if (!is_frame_attribute(s, p->property)) {
      continue;
    }
    GTEXT_CSS_Property_Value pv;
    GTEXT_CSS_Property_Options po;
    memset(&po, 0, sizeof po);
    po.allocator = &s->al;
    GTEXT_CSS_Status st = gtext_css_parse_property_text(s->reg, p->name.data, p->name.length, p->text.data, p->text.length, &po, &pv);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    const GTEXT_CSS_Value * root = pv.outcome == GTEXT_CSS_PROP_RESULT_VALID ? gtext_css_value_set_root(pv.set) : NULL;
    if (root && p->property == s->id_timing) {
      const GTEXT_CSS_Value * first = root->kind == GTEXT_CSS_VAL_LIST && root->separator == GTEXT_CSS_SEP_COMMA && root->child_count ? &root->children[0] : root;
      bool valid = false;
      GTEXT_CSS_Easing * made = NULL;
      st = gtext_css_easing_from_value(first, &s->al, &valid, &made);
      if (st == GTEXT_CSS_OK && valid) {
        gtext_css_easing_free(*easing);
        *easing = made;
      }
    }
    else if (root && p->property == s->id_composition) {
      const GTEXT_CSS_Value * first = root->kind == GTEXT_CSS_VAL_LIST && root->separator == GTEXT_CSS_SEP_COMMA && root->child_count ? &root->children[0] : root;
      static const char * const WORDS[] = {"replace", "add", "accumulate"};
      for (int w = 0; w < 3; w++) {
        if (first->kind == GTEXT_CSS_VAL_KEYWORD && first->text.length == strlen(WORDS[w]) && memcmp(first->text.data, WORDS[w], first->text.length) == 0) {
          *comp = w;
        }
      }
    }
    gtext_css_property_value_free(&pv);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
  }
  return GTEXT_CSS_OK;
}

/// The `animation-timing-function` or `animation-composition` of a keyframe of an entry.
static GTEXT_CSS_Status frame_attributes(sampler * s, entry * e, size_t f) {
  GTEXT_CSS_Easing * made = NULL;
  int comp = -1;
  const GTEXT_CSS_Status st = block_attributes(s, &e->kf->frames[f], &made, &comp);
  if (st != GTEXT_CSS_OK) {
    gtext_css_easing_free(made);
    return st;
  }
  e->comp[f] = comp;
  if (made) {
    gtext_css_easing_free(e->ease[f]);
    e->ease[f] = made;
  }
  return GTEXT_CSS_OK;
}

/* ---- the keyframes of an effect, grouped ----------------------------------------------------------------------------------------------------------- */

typedef struct {
  double offset;
  bool has_range;           ///< Attached to a named timeline range (`range_name`, `range_percent`): `offset` is where the timeline puts it, NaN until placed.
  int range_name;
  double range_percent;
  char * easing;            ///< The easing function the keyframes of the group have, serialized (the effect's when they declare none).
  size_t easing_length;
  int comp;                 ///< The composite operation they declare, -1 for none.
  int effective;            ///< The one they have: the declared, or the effect's.
  GTEXT_CSS_Keyframe_Property * props;
  size_t n;
} group;

static char * easing_key(sampler * s, const GTEXT_CSS_Easing * easing, size_t * length) {
  char * text = NULL;
  size_t n = 0;
  if (gtext_css_easing_serialize_buffer(easing, &s->al, &text, &n) != GTEXT_CSS_OK) {
    return NULL;
  }
  *length = n;
  return text;
}

/// The timeline an effect is on, as far as the keyframes that are attached to its named ranges need it ("Named Timeline Range Keyframe Selectors"): the measured timeline and where the animation's attachment range
/// is on it. None for an effect on the document timeline, which has no named ranges, and for one whose timeline is not measured.
typedef struct {
  bool have;
  GTEXT_Anim_Timeline timeline;
  double start, end;        ///< The attachment range in the percent of the timeline.
} placer;

/// The effect's range offsets as the timeline model has them (the two enums of the named ranges are in one order).
static GTEXT_Anim_Range_Offset model_range(const GTEXT_CSS_Anim_Range * r) {
  return (GTEXT_Anim_Range_Offset){r->normal, (GTEXT_Anim_Range_Name)r->name, r->percent, r->px};
}

/// Make the placer of an effect from the timeline that was measured for it. `have` stays false when the timeline is inactive.
static void placer_make(placer * pl, const GTEXT_CSS_Anim_Effect * ef, const GTEXT_CSS_Anim_Progress * pg) {
  memset(pl, 0, sizeof *pl);
  if (!pg->has_timeline) {
    return;
  }
  pl->timeline = pg->timeline;
  const GTEXT_Anim_Range_Offset a = model_range(&ef->range_start), b = model_range(&ef->range_end);
  pl->have = gtext_anim_timeline_attachment_range(&pl->timeline, &a, &b, &pl->start, &pl->end);
}

/// "Keyframes are attached to the specified point in the timeline": where the point of a named range is as an offset of the animation, that is, in the animation's attachment range (the range is the animation's
/// 0% and 100%; a point before or after it has an offset below 0 or above 1). False: the timeline has no such range (a scroll timeline has only the whole timeline, the document timeline none), or the attachment range has
/// no length, and "any keyframes attached to points on that named timeline range are ignored".
static bool place_range(const placer * pl, int range_name, double percent, double * offset) {
  return pl && pl->have && gtext_anim_timeline_place_keyframe(&pl->timeline, pl->start, pl->end, (GTEXT_Anim_Range_Name)range_name, percent, offset);
}

/// "Collect Declared Keyframes" (CSS Animations 2, "Processing Keyframes"): the keyframe blocks that share their offset, their last declared `animation-timing-function` computed value (the effect's
/// where a block declares none) and their last declared `animation-composition` (none is `auto`) are one keyframe, whose declarations are the cascade of theirs, a later declaration of a property
/// winning; the keyframes are in the order of their earliest block, then by offset (the computed keyframe order: a stable sort). Easing functions that are the same function (`step-end` and
/// `steps(1)`) are the same computed value. The entry's keyframes are these; a rule that gives no blocks keeps its normalized list.
static double nan_value(void) {
  volatile double zero = 0.0;
  return zero / zero;
}

/// Whether a block is attached to the point the group is at.
static bool same_selector(const group * g, const GTEXT_CSS_Keyframe * b) {
  if (g->has_range != b->has_range) {
    return false;
  }
  return b->has_range ? g->range_name == b->range_name && g->range_percent == b->range_percent : g->offset == b->offset;
}

/// The groups in the computed keyframe order of CSS Animations 2 ("shifting any keyframes whose offset was specified as a <percentage>, from or to to the front of the list ... and performing a stable sort on these keyframes
/// by their keyframe offsets"; the ones attached to a named range "in their specified keyframe order ... after any <percentage> keyframes"): the numeric ones sorted, then the ranged ones as they were met.
static GTEXT_CSS_Status computed_order(sampler * s, group * groups, size_t ng) {
  group * tmp = gtext_allocator_malloc(&s->al, (ng ? ng : 1) * sizeof *tmp);
  if (!tmp) {
    return GTEXT_CSS_E_OOM;
  }
  size_t k = 0;
  for (size_t i = 0; i < ng; i++) {
    if (!groups[i].has_range) {
      tmp[k++] = groups[i];
    }
  }
  const size_t nnum = k;
  for (size_t i = 0; i < ng; i++) {
    if (groups[i].has_range) {
      tmp[k++] = groups[i];
    }
  }
  memcpy(groups, tmp, ng * sizeof *groups);
  gtext_allocator_free(&s->al, tmp);
  /* a stable sort by offset (insertion: the number of keyframes is small, and equal offsets keep the order of their earliest block) */
  for (size_t i = 1; i < nnum; i++) {
    for (size_t j = i; j > 0 && groups[j - 1].offset > groups[j].offset; j--) {
      const group t = groups[j - 1];
      groups[j - 1] = groups[j];
      groups[j] = t;
    }
  }
  return GTEXT_CSS_OK;
}

/// "The used order of keyframes ... is found by attaching the keyframes onto the animation effect's timeline ... and ordering them from earliest to latest, breaking ties by using the computed keyframe order": the
/// ranged groups are placed on the timeline (a group the timeline has no range for is dropped: "any keyframes attached to points on that named timeline range are ignored"), then all are sorted by their offsets, stably.
/// `*ng` is the number of groups left. A group that is dropped gives its properties back.
static void used_order(sampler * s, group * groups, size_t * ng, const placer * pl) {
  size_t keep = 0;
  for (size_t i = 0; i < *ng; i++) {
    group g = groups[i];
    double off = 0.0;
    if (g.has_range && !place_range(pl, g.range_name, g.range_percent, &off)) {
      gtext_allocator_free(&s->al, g.props);
      gtext_allocator_free(&s->al, g.easing);
      continue;
    }
    if (g.has_range) {
      g.offset = off;
    }
    groups[keep++] = g;
  }
  *ng = keep;
  for (size_t i = 1; i < keep; i++) {
    for (size_t j = i; j > 0 && groups[j - 1].offset > groups[j].offset; j--) {
      const group t = groups[j - 1];
      groups[j - 1] = groups[j];
      groups[j] = t;
    }
  }
}

/// `placing` false (what `getKeyframes()` reports): the groups stay in the computed order, a ranged one has the offset the timeline gives it when the placer has one and NaN when not. `placing` true (what the
/// effect is sampled from): the used order, with the unplaced ranged groups left out.
static GTEXT_CSS_Status build_groups(sampler * s, entry * e, const GTEXT_CSS_Keyframes * kf, const placer * pl, bool placing) {
  const size_t n = kf->entry_count;
  if (!kf->blocks || n == 0) {
    return GTEXT_CSS_OK;
  }
  group * groups = gtext_allocator_calloc(&s->al, n, sizeof *groups);
  GTEXT_CSS_Status st = groups ? GTEXT_CSS_OK : GTEXT_CSS_E_OOM;
  size_t ng = 0;
  for (size_t i = 0; i < n && st == GTEXT_CSS_OK; i++) {
    const GTEXT_CSS_Keyframe * b = &kf->blocks[i];
    GTEXT_CSS_Easing * made = NULL;
    int comp = -1;
    st = block_attributes(s, b, &made, &comp);
    size_t kl = 0;
    char * key = st == GTEXT_CSS_OK ? easing_key(s, made ? made : e->effect.easing, &kl) : NULL;
    gtext_css_easing_free(made);
    if (st == GTEXT_CSS_OK && !key) {
      st = GTEXT_CSS_E_OOM;
    }
    if (st != GTEXT_CSS_OK) {
      break;
    }
    /* "last declared 'animation-composition' computed value (defaulting to |default composite| if there is no such declaration)": the key is the operation a block has, declared or the effect's; the group
       keeps the one that was declared (none: `auto`) */
    const int effective = comp >= 0 ? comp : (int)e->effect.composite;
    size_t g = 0;
    while (g < ng && !(same_selector(&groups[g], b) && groups[g].effective == effective && groups[g].easing_length == kl && memcmp(groups[g].easing, key, kl) == 0)) {
      g++;
    }
    if (g == ng) {
      groups[g].offset = b->has_range ? nan_value() : b->offset;
      groups[g].has_range = b->has_range;
      groups[g].range_name = b->range_name;
      groups[g].range_percent = b->range_percent;
      groups[g].comp = comp;
      groups[g].effective = effective;
      groups[g].easing = key;
      groups[g].easing_length = kl;
      key = NULL;
      ng++;
    }
    gtext_allocator_free(&s->al, key);
    group * grp = &groups[g];
    GTEXT_CSS_Keyframe_Property * props = gtext_allocator_realloc(&s->al, grp->props, (grp->n + b->property_count + 1) * sizeof *props);
    if (!props) {
      st = GTEXT_CSS_E_OOM;
      break;
    }
    grp->props = props;
    if (comp >= 0) {
      grp->comp = comp;
    }
    for (size_t d = 0; d < b->property_count; d++) {
      const GTEXT_CSS_Keyframe_Property * p = &b->properties[d];
      /* a later declaration of a property replaces the earlier one and takes the later place: where a shorthand and a longhand overlap, the order of the declarations decides */
      for (size_t q = 0; q < grp->n; q++) {
        if (grp->props[q].name.length == p->name.length && memcmp(grp->props[q].name.data, p->name.data, p->name.length) == 0) {
          memmove(&grp->props[q], &grp->props[q + 1], (grp->n - q - 1) * sizeof *grp->props);
          grp->n--;
          break;
        }
      }
      grp->props[grp->n++] = *p;
    }
  }
  if (st == GTEXT_CSS_OK) {
    st = computed_order(s, groups, ng);
  }
  if (st == GTEXT_CSS_OK && placing) {
    used_order(s, groups, &ng, pl);
  }
  else if (st == GTEXT_CSS_OK) {
    for (size_t i = 0; i < ng; i++) {
      double off;
      if (groups[i].has_range && place_range(pl, groups[i].range_name, groups[i].range_percent, &off)) {
        groups[i].offset = off;
      }
    }
  }
  if (st == GTEXT_CSS_OK) {
    e->gframes = gtext_allocator_calloc(&s->al, ng + 1, sizeof *e->gframes);
    e->gprops = gtext_allocator_calloc(&s->al, ng + 1, sizeof *e->gprops);
    if (!e->gframes || !e->gprops) {
      st = GTEXT_CSS_E_OOM;
    }
  }
  for (size_t g = 0; g < ng; g++) {
    if (st == GTEXT_CSS_OK) {
      e->gprops[g] = groups[g].props;
      e->ngroups = g + 1;
      e->gframes[g].offset = groups[g].offset;
      e->gframes[g].has_range = groups[g].has_range;
      e->gframes[g].range_name = groups[g].range_name;
      e->gframes[g].range_percent = groups[g].range_percent;
      e->gframes[g].properties = groups[g].props;
      e->gframes[g].property_count = groups[g].n;
    }
    else {
      gtext_allocator_free(&s->al, groups[g].props);
    }
    gtext_allocator_free(&s->al, groups[g].easing);
  }
  gtext_allocator_free(&s->al, groups);
  if (st == GTEXT_CSS_OK) {
    e->own_kf.frames = e->gframes;
    e->own_kf.frame_count = ng;
    e->kf = &e->own_kf;
  }
  return st;
}

/// Declare `name: text` at the end of a block; a custom property goes through its own call. `*outcome` says what the parse of the value came to.
static GTEXT_CSS_Status add_declaration(sampler * s, GTEXT_CSS_Declaration_Block * b, const char * name, size_t name_length, const char * text, size_t length,
    GTEXT_CSS_Property_Outcome * outcome) {
  if (!is_custom_name(name, name_length)) {
    return gtext_css_block_add_text(b, name, name_length, text, length, false, NULL, outcome, NULL);
  }
  GTEXT_CSS_Property_Value pv;
  GTEXT_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &s->al;
  GTEXT_CSS_Status st = gtext_css_parse_property_text(s->reg, name, name_length, text, length, &po, &pv);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  *outcome = pv.outcome;
  if (pv.outcome == GTEXT_CSS_PROP_RESULT_VALID || pv.outcome == GTEXT_CSS_PROP_RESULT_WIDE || pv.outcome == GTEXT_CSS_PROP_RESULT_PENDING) {
    st = gtext_css_block_add_custom(b, name, name_length, &pv, false);
  }
  gtext_css_property_value_free(&pv);
  return st;
}

/* ---- the style of a frame --------------------------------------------------------------------------------------------------------------------------- */

static GTEXT_CSS_Status compute_block(sampler * s, const GTEXT_CSS_Declaration_Block * block, GTEXT_CSS_Computed_Style ** out) {
  GTEXT_CSS_Compute_Result res;
  const GTEXT_CSS_Status st = gtext_css_compute_style(s->cc, block, s->parent, s->element, out, &res);
  if (st != GTEXT_CSS_OK && s->failure) {
    *s->failure = res;
  }
  return st;
}

/// A CSS-wide keyword that rolls a declaration back, and how far (Cascade 5): `revert` leaves the animation and author origins, and is the value of the user and user-agent origins;
/// `revert-layer` and `revert-rule` leave only the animation origin ("The animation origin ... effectively forms its own cascade layer"; "The revert-rule keyword behaves like revert-layer in
/// the animation origin"), so they are the value the element would have without the declaration, the underlying value.
typedef enum { ROLL_NONE = 0, ROLL_LAYER, ROLL_ORIGIN } roll_kind;

static roll_kind roll_of(const GTEXT_CSS_Keyframe_Property * p) {
  static const struct {
    const char * word;
    roll_kind kind;
  } WORDS[] = {{"revert", ROLL_ORIGIN}, {"revert-layer", ROLL_LAYER}, {"revert-rule", ROLL_LAYER}};
  size_t a = 0, b = p->text.length;
  while (a < b && (p->text.data[a] == ' ' || p->text.data[a] == '\n' || p->text.data[a] == '\t')) {
    a++;
  }
  while (b > a && (p->text.data[b - 1] == ' ' || p->text.data[b - 1] == '\n' || p->text.data[b - 1] == '\t')) {
    b--;
  }
  for (size_t i = 0; i < sizeof WORDS / sizeof *WORDS; i++) {
    const size_t n = strlen(WORDS[i].word);
    if (b - a != n) {
      continue;
    }
    size_t k = 0;
    while (k < n && ((p->text.data[a + k] >= 'A' && p->text.data[a + k] <= 'Z') ? p->text.data[a + k] + 32 : p->text.data[a + k]) == WORDS[i].word[k]) {
      k++;
    }
    if (k == n) {
      return WORDS[i].kind;
    }
  }
  return ROLL_NONE;
}

/// Roll back what `name: revert` sets in the block of a frame: each longhand gets the winner of the cascade without the author and animation origins, or is taken out of the block when
/// nobody in those origins declares it (it is then `unset`: inherited, or initial).
static GTEXT_CSS_Status roll_back(sampler * s, GTEXT_CSS_Declaration_Block * b, const char * name, size_t name_length) {
  if (!s->rollback) {
    return GTEXT_CSS_OK;   /* no cascade to ask: the underlying value */
  }
  GTEXT_CSS_Declaration_Block * rolled = NULL;
  GTEXT_CSS_Status st = s->rollback->roll_back(s->rollback->user, name, name_length, &rolled);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  /* the longhands the declaration sets: the items its own expansion makes */
  GTEXT_CSS_Declaration_Options bo = gtext_css_declaration_options_default();
  bo.allocator = &s->al;
  GTEXT_CSS_Declaration_Block * names = NULL;
  st = gtext_css_block_new(s->reg, &bo, &names);
  GTEXT_CSS_Property_Outcome outcome;
  if (st == GTEXT_CSS_OK) {
    st = add_declaration(s, names, name, name_length, "revert", 6, &outcome);
  }
  const size_t n = st == GTEXT_CSS_OK ? gtext_css_block_count(names) : 0;
  for (size_t i = 0; i < n && st == GTEXT_CSS_OK; i++) {
    GTEXT_CSS_Declaration_Item want, got;
    if (!gtext_css_block_item(names, i, &want)) {
      break;
    }
    const bool custom = want.custom_name.length != 0;
    const bool found = gtext_css_block_find(rolled, custom ? 0 : want.property, custom ? want.custom_name.data : NULL, custom ? want.custom_name.length : 0, &got);
    if (!found) {
      st = gtext_css_block_remove(b, custom ? 0 : want.property, custom ? want.custom_name.data : NULL, custom ? want.custom_name.length : 0, NULL);
      continue;
    }
    GTEXT_CSS_Property_Value pv;
    memset(&pv, 0, sizeof pv);
    pv.outcome = got.outcome;
    pv.wide = got.wide;
    pv.property = got.property;
    pv.named = got.property;
    pv.set = (GTEXT_CSS_Value_Set *)(uintptr_t)got.set;   /* borrowed: the block takes its own count */
    st = custom ? gtext_css_block_set_custom(b, want.custom_name.data, want.custom_name.length, &pv, got.important, NULL) : gtext_css_block_set(b, &pv, got.important, NULL, NULL);
  }
  gtext_css_block_free(names);
  gtext_css_block_free(rolled);
  return st;
}

static GTEXT_CSS_Status frame_style(sampler * s, entry * e, size_t f, const GTEXT_CSS_Computed_Style ** out) {
  if (e->frame[f]) {
    *out = e->frame[f];
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Declaration_Block * b = NULL;
  GTEXT_CSS_Status st = gtext_css_block_clone(s->base, &b);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  const GTEXT_CSS_Keyframe * fr = &e->kf->frames[f];
  for (size_t i = 0; i < fr->property_count && st == GTEXT_CSS_OK; i++) {
    const GTEXT_CSS_Keyframe_Property * p = &fr->properties[i];
    if (is_frame_attribute(s, p->property)) {
      continue;
    }
    const roll_kind roll = roll_of(p);
    if (roll == ROLL_LAYER) {
      continue;   /* the underlying value */
    }
    if (roll == ROLL_ORIGIN) {
      st = roll_back(s, b, p->name.data, p->name.length);
      continue;
    }
    GTEXT_CSS_Property_Outcome outcome;
    const size_t mark = css_block_mark(b);
    st = add_declaration(s, b, p->name.data, p->name.length, p->text.data, p->text.length, &outcome);
    css_block_set_context_since(b, mark, e->kf_context);   /* the declarations of a keyframe refer to the names of the tree scope of the `@keyframes` rule */
  }
  if (st == GTEXT_CSS_OK) {
    st = compute_block(s, b, &e->frame[f]);
  }
  gtext_css_block_free(b);
  if (st == GTEXT_CSS_OK) {
    *out = e->frame[f];
  }
  return st;
}

/* ---- the value of a key ------------------------------------------------------------------------------------------------------------------------------ */

/// A registered custom property's value text as a typed value of its syntax; *set stays NULL when the property is unregistered or its syntax is universal.
static GTEXT_CSS_Status typed_custom(sampler * s, const key * k, const char * text, size_t n, GTEXT_CSS_Value_Set ** set) {
  *set = NULL;
  const css_ereg * reg = s->cc->nregs ? css_ctx_find_reg(s->cc, k->name, k->name_length, NULL) : NULL;
  if (!reg || reg->creg->syntax->universal) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Parse_Options po = gtext_css_parse_options_default();
  po.allocator = &s->al;
  GTEXT_CSS_Tree * tree = NULL;
  GTEXT_CSS_Status st = gtext_css_parse_component_values(text, n, &po, &tree, NULL);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  GTEXT_CSS_Match_Options mo = gtext_css_match_options_default();
  mo.allocator = &s->al;
  bool matched = false;
  css_syn_match m;
  memset(&m, 0, sizeof m);
  st = css_syntax_match(reg->creg->syntax, reg->creg->compiled, tree->values, tree->value_count, &mo, &matched, &m);
  if (st == GTEXT_CSS_OK && matched) {
    *set = m.set;   /* NULL for an identifier component */
  }
  else {
    gtext_css_value_set_free(m.set);
  }
  gtext_css_tree_free(tree);
  return st;
}

/// The text of a value that is out of its property's range, written so that the parse clamps it ("a calculation clamps it as the property says"): `calc(<value>)`, and for `font-style: oblique <angle>`
/// the angle alone is the calculation (`oblique calc(<angle>)`), since the keyword is not a term of one. The text is the allocator's, NUL-terminated; NULL on allocation failure.
static char * clamp_wrapped(const sampler * s, const char * property, size_t property_length, const char * text, size_t n, size_t * out_length) {
  size_t head = 0;
  if (property_length == 10 && memcmp(property, "font-style", 10) == 0 && n > 8 && memcmp(text, "oblique ", 8) == 0) {
    head = 8;
  }
  char * wrapped = gtext_allocator_malloc(&s->al, n + 8);
  if (!wrapped) {
    return NULL;
  }
  memcpy(wrapped, text, head);
  memcpy(wrapped + head, "calc(", 5);
  memcpy(wrapped + head + 5, text + head, n - head);
  memcpy(wrapped + n + 5, ")", 2);
  *out_length = n + 6;
  return wrapped;
}

static GTEXT_CSS_Status val_of_text(sampler * s, const key * k, const char * text, size_t n, val * out) {
  memset(out, 0, sizeof *out);
  out->text = gtext_allocator_malloc(&s->al, n + 1);
  if (!out->text) {
    return GTEXT_CSS_E_OOM;
  }
  memcpy(out->text, text, n);
  out->text[n] = '\0';
  out->length = n;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  if (k->id) {
    GTEXT_CSS_Property_Info pi;
    GTEXT_CSS_Property_Value pv;
    GTEXT_CSS_Property_Options po;
    memset(&po, 0, sizeof po);
    po.allocator = &s->al;
    if (!gtext_css_registry_property_info(s->reg, k->id, &pi)) {
      return GTEXT_CSS_E_INVALID;
    }
    st = gtext_css_parse_property_text(s->reg, pi.name, pi.name_length, text, n, &po, &pv);
    if (st == GTEXT_CSS_OK) {
      if (pv.outcome == GTEXT_CSS_PROP_RESULT_VALID) {
        out->set = gtext_css_value_set_retain(pv.set);
      }
      gtext_css_property_value_free(&pv);
    }
  }
  else {
    st = typed_custom(s, k, text, n, &out->set);
  }
  if (st != GTEXT_CSS_OK) {
    val_free(&s->al, out);
  }
  return st;
}

/// The value of a key in a computed style: the typed computed value of a property, the value text of a custom one.
static GTEXT_CSS_Status val_of_style(sampler * s, const GTEXT_CSS_Computed_Style * style, const key * k, val * out, bool * present) {
  memset(out, 0, sizeof *out);
  *present = false;
  if (k->id) {
    const GTEXT_CSS_Value_Set * set = NULL;
    const GTEXT_CSS_Status st = gtext_css_computed_value(style, k->id, &set);
    if (st == GTEXT_CSS_OK && set && gtext_css_value_set_root(set)) {
      out->set = gtext_css_value_set_retain(set);
      *present = true;
    }
    return GTEXT_CSS_OK;   /* a property the engine cannot compute has no value to animate */
  }
  const GTEXT_CSS_Custom_Value * cv = NULL;
  if (!gtext_css_computed_custom_find(style, k->name, k->name_length, &cv) || !cv) {
    return GTEXT_CSS_OK;
  }
  char * text = NULL;
  size_t n = 0;
  GTEXT_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = &s->al;
  GTEXT_CSS_Status st = gtext_css_custom_value_text(cv, &so, &text, &n);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  st = val_of_text(s, k, text, n, out);
  gtext_css_serialize_buffer_free(&so, text);
  *present = st == GTEXT_CSS_OK;
  return st;
}

/// The element's computed `color` (of the base style): what a `currentcolor` among colors being combined stands for.
static const GTEXT_CSS_Value * current_color(const sampler * s) {
  const GTEXT_CSS_Property_Id id = gtext_css_registry_find_property(s->reg, "color", 5);
  return id && s->base_style ? gtext_css_computed_root(s->base_style, id) : NULL;
}

/// Where a keyword of a property means a number of the other end's type, as its animation type says: `normal` is a zero `letter-spacing` (CSS Text 4: "a zero length is written normal"), and
/// `normal` is `oblique 0deg` for `font-style` (CSS Fonts 4: "normal animates as oblique 0deg"). The keyword is replaced by that value when the other end is not a keyword.
typedef struct {
  const char * property;
  const char * keyword;
  const char * value;
} keyword_value;

static const keyword_value KEYWORD_VALUES[] = {
  {"letter-spacing", "normal", "0px"},
  {"font-style", "normal", "oblique 0deg"},
  /* `auto` is "an inset amount" that the UA chooses (Text Decoration 4), and a length when it is combined with one (the pinned text-decoration-inset-auto page, csswg-drafts 13036): the amount the
     only engine that implements it chooses, eight hundredths of the font size, and not less than one pixel (Firefox: 1px at 10px, 1.28px at 16px, 3.2px at 40px). It is taken in the context of
     the element when the pair is combined, so a transition or a keyframed animation that has `auto` at an end follows the element's font size ("re-resolves the auto endpoint"). */
  {"text-decoration-inset", "auto", "max(1px, 0.08em)"},
};

/// The functions of a filter list: a list of them, one function, or none (the empty list). False for anything else (a `url()` is a function, and is not padded: see filter_identity()).
static bool filter_items(const GTEXT_CSS_Value * root, const GTEXT_CSS_Value ** items, size_t * n) {
  if (root->kind == GTEXT_CSS_VAL_KEYWORD && root->text.length == 4 && memcmp(root->text.data, "none", 4) == 0) {
    *items = NULL;
    *n = 0;
    return true;
  }
  if (root->kind == GTEXT_CSS_VAL_FUNCTION) {
    *items = root;
    *n = 1;
    return true;
  }
  if (root->kind == GTEXT_CSS_VAL_LIST && root->separator == GTEXT_CSS_SEP_SPACE && root->child_count > 0) {
    for (size_t i = 0; i < root->child_count; i++) {
      if (root->children[i].kind != GTEXT_CSS_VAL_FUNCTION) {
        return false;
      }
    }
    *items = root->children;
    *n = root->child_count;
    return true;
  }
  return false;
}

/// The identity of a filter function, "the initial values" Filter Effects 1 pads the shorter of two lists with: a function that does nothing. NULL for a function that has none here (`drop-shadow`,
/// `url`): the pair is then discrete, as it was.
static const char * filter_identity(const GTEXT_CSS_Value * fn) {
  static const struct {
    const char * name;
    const char * identity;
  } IDENTITIES[] = {{"blur", "blur(0px)"}, {"brightness", "brightness(1)"}, {"contrast", "contrast(1)"}, {"grayscale", "grayscale(0)"}, {"hue-rotate", "hue-rotate(0deg)"},
      {"invert", "invert(0)"}, {"opacity", "opacity(1)"}, {"saturate", "saturate(1)"}, {"sepia", "sepia(0)"}};
  for (size_t i = 0; i < sizeof IDENTITIES / sizeof *IDENTITIES; i++) {
    const size_t l = strlen(IDENTITIES[i].name);
    if (fn->text.length != l) {
      continue;
    }
    size_t k = 0;
    while (k < l && (fn->text.data[k] >= 'A' && fn->text.data[k] <= 'Z' ? fn->text.data[k] + 32 : fn->text.data[k]) == IDENTITIES[i].name[k]) {
      k++;
    }
    if (k == l) {
      return IDENTITIES[i].identity;
    }
  }
  return NULL;
}

static bool same_function_name(const GTEXT_CSS_Value * x, const GTEXT_CSS_Value * y) {
  if (x->text.length != y->text.length) {
    return false;
  }
  for (size_t i = 0; i < x->text.length; i++) {
    const char c = x->text.data[i] >= 'A' && x->text.data[i] <= 'Z' ? x->text.data[i] + 32 : x->text.data[i];
    const char d = y->text.data[i] >= 'A' && y->text.data[i] <= 'Z' ? y->text.data[i] + 32 : y->text.data[i];
    if (c != d) {
      return false;
    }
  }
  return true;
}

/// Filter Effects 1, "Interpolation of Filters": a list that is shorter than the one it is interpolated with is extended with the identity of each function it lacks (`none` is the empty list), as long
/// as the functions the two have in common are the same, one by one: `blur(5px) blur(10px)` and `blur(20px)` interpolate to `blur(12.5px) blur(5px)` at the middle. A pair that is not so is discrete.
static GTEXT_CSS_Status pad_filter_lists(sampler * s, const key * k, val * a, val * b) {
  const GTEXT_CSS_Value * ra = val_root(a);
  const GTEXT_CSS_Value * rb = val_root(b);
  const GTEXT_CSS_Value *ia = NULL, *ib = NULL;
  size_t na = 0, nb = 0;
  if (!ra || !rb || !filter_items(ra, &ia, &na) || !filter_items(rb, &ib, &nb) || na == nb) {
    return GTEXT_CSS_OK;
  }
  const bool a_short = na < nb;
  val * shorter = a_short ? a : b;
  const GTEXT_CSS_Value * short_root = a_short ? ra : rb;
  const GTEXT_CSS_Value * longer = a_short ? ib : ia;
  const GTEXT_CSS_Value * shorter_items = a_short ? ia : ib;
  const size_t ns = a_short ? na : nb, nl = a_short ? nb : na;
  for (size_t i = 0; i < ns; i++) {
    if (!same_function_name(&shorter_items[i], &longer[i])) {
      return GTEXT_CSS_OK;
    }
  }
  size_t extra = 0;
  for (size_t i = ns; i < nl; i++) {
    const char * id = filter_identity(&longer[i]);
    if (!id) {
      return GTEXT_CSS_OK;
    }
    extra += strlen(id) + 1;
  }
  GTEXT_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = &s->al;
  char * head = NULL;
  size_t nh = 0;
  GTEXT_CSS_Status st = ns ? gtext_css_serialize_value_buffer(short_root, &so, &head, &nh) : GTEXT_CSS_OK;
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  char * text = gtext_allocator_malloc(&s->al, nh + extra + 1);
  if (!text) {
    gtext_css_serialize_buffer_free(&so, head);
    return GTEXT_CSS_E_OOM;
  }
  size_t at = 0;
  if (nh) {
    memcpy(text, head, nh);
    at = nh;
  }
  for (size_t i = ns; i < nl; i++) {
    const char * id = filter_identity(&longer[i]);
    if (at) {
      text[at++] = ' ';
    }
    memcpy(text + at, id, strlen(id));
    at += strlen(id);
  }
  text[at] = '\0';
  gtext_css_serialize_buffer_free(&so, head);
  val padded;
  st = val_of_text(s, k, text, at, &padded);
  gtext_allocator_free(&s->al, text);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  val_free(&s->al, shorter);
  *shorter = padded;
  return GTEXT_CSS_OK;
}

/// The keywords of KEYWORD_VALUES that stand for a number of the other end's type, replaced by it. Interpolation and the addition of an effect to the underlying value both need this.
static GTEXT_CSS_Status replace_keywords(sampler * s, const key * k, val * a, val * b) {
  GTEXT_CSS_Property_Info pi;
  if (!k->id || !gtext_css_registry_property_info(s->reg, k->id, &pi)) {
    return GTEXT_CSS_OK;
  }
  for (size_t i = 0; i < sizeof KEYWORD_VALUES / sizeof *KEYWORD_VALUES; i++) {
    const keyword_value * kv = &KEYWORD_VALUES[i];
    if (strlen(kv->property) != pi.name_length || memcmp(kv->property, pi.name, pi.name_length) != 0) {
      continue;
    }
    for (int side = 0; side < 2; side++) {
      val * word = side == 0 ? a : b;
      const val * other = side == 0 ? b : a;
      const GTEXT_CSS_Value * wr = val_root(word);
      const GTEXT_CSS_Value * or_ = val_root(other);
      if (!wr || !or_ || wr->kind != GTEXT_CSS_VAL_KEYWORD || or_->kind == GTEXT_CSS_VAL_KEYWORD || wr->text.length != strlen(kv->keyword) ||
          memcmp(wr->text.data, kv->keyword, wr->text.length) != 0) {
        continue;
      }
      val replaced;
      const GTEXT_CSS_Status st = val_of_text(s, k, kv->value, strlen(kv->value), &replaced);
      if (st != GTEXT_CSS_OK) {
        return st;
      }
      val_free(&s->al, word);
      *word = replaced;
    }
  }
  return GTEXT_CSS_OK;
}

static GTEXT_CSS_Status prepare_pair(sampler * s, const key * k, val * a, val * b) {
  GTEXT_CSS_Property_Info pi;
  if (!k->id || !gtext_css_registry_property_info(s->reg, k->id, &pi)) {
    return GTEXT_CSS_OK;
  }
  if ((pi.name_length == 6 && memcmp(pi.name, "filter", 6) == 0) || (pi.name_length == 15 && memcmp(pi.name, "backdrop-filter", 15) == 0)) {
    return pad_filter_lists(s, k, a, b);
  }
  return replace_keywords(s, k, a, b);
}

/// Whether "value addition" of the property's lists is list concatenation, and with which separator: of shadow lists (Web Animations 1, "Animation types": "Addition of two shadow lists ... is defined as list
/// concatenation": a comma between) and of filter function lists (the pinned pages of Web Animations, `animation-composition`: `blur(5px) blur(10px)`, a space between). 0 for any other property.
static char concatenation_separator(const sampler * s, const key * k) {
  GTEXT_CSS_Property_Info pi;
  if (!k->id || !gtext_css_registry_property_info(s->reg, k->id, &pi)) {
    return 0;
  }
  static const struct {
    const char * name;
    char separator;
  } LISTS[] = {{"box-shadow", ','}, {"text-shadow", ','}, {"filter", ' '}, {"backdrop-filter", ' '}};
  for (size_t i = 0; i < sizeof LISTS / sizeof *LISTS; i++) {
    if (strlen(LISTS[i].name) == pi.name_length && memcmp(LISTS[i].name, pi.name, pi.name_length) == 0) {
      return LISTS[i].separator;
    }
  }
  return 0;
}

static bool is_none(const GTEXT_CSS_Value * v) {
  return v->kind == GTEXT_CSS_VAL_KEYWORD && v->text.length == 4 && memcmp(v->text.data, "none", 4) == 0;
}

/// CSS Display 4, "Animating and interpolating display": `display` is discrete, except that between `none` and any other value the other one is used for all of 0 < p < 1 (an element that is
/// animated into or out of the rendering is rendered for the whole animation, and not only for the half of it that the discrete flip gives the other value). The progress to blend at: 1 or 0
/// where that rule says the second or the first, else `p`.
static double display_progress(const GTEXT_CSS_Registry * reg, const key * k, css_blend_op op, const GTEXT_CSS_Value * a, const GTEXT_CSS_Value * b, double p) {
  GTEXT_CSS_Property_Info pi;
  if (op != CSS_BLEND_LERP || !(p > 0.0 && p < 1.0) || is_none(a) == is_none(b) || !k->id || !gtext_css_registry_property_info(reg, k->id, &pi) || pi.name_length != 7 ||
      memcmp(pi.name, "display", 7) != 0) {
    return p;
  }
  return is_none(a) ? 1.0 : 0.0;
}

/// Whether the key's animation type is "repeatable list": its lists of different lengths are repeated to a common length (css_anim_list.c).
static bool repeatable_list(const GTEXT_CSS_Registry * reg, const key * k) {
  GTEXT_CSS_Property_Info pi;
  return k->id && gtext_css_registry_property_info(reg, k->id, &pi) && pi.animation == GTEXT_CSS_ANIM_REPEATABLE_LIST;
}

/// Whether the key is a track list (`grid-template-columns`, `grid-template-rows`): "if the list lengths match, by computed value type per item in the computed track list; discrete otherwise"
/// (css_anim_list.c, css_interp_tracks()). The pin says it in words and gives the registry no type of its own for it.
static bool font_palette(const GTEXT_CSS_Registry * reg, const key * k) {
  GTEXT_CSS_Property_Info pi;
  return k->id && gtext_css_registry_property_info(reg, k->id, &pi) && pi.name_length == 12 && memcmp(pi.name, "font-palette", 12) == 0;
}

/// Whether the computed value of the property is a pair (the pin's prose for it says "pair of computed <length-percentage> values" or "two absolute lengths"; `text-decoration-inset` is written as one
/// or two `<length-percentage>` and its pin says the keyword): a value written with one member is the pair of it twice when it is combined with a pair (css_interp_pair()).
static bool pair_computed(const GTEXT_CSS_Registry * reg, const key * k) {
  GTEXT_CSS_Property_Info pi;
  if (!k->id || !gtext_css_registry_property_info(reg, k->id, &pi)) {
    return false;
  }
  if (pi.name_length == 21 && memcmp(pi.name, "text-decoration-inset", 21) == 0) {
    return true;
  }
  static const char one[] = "pair of computed <length-percentage> values", two[] = "two absolute lengths";
  return pi.computed_value && (strcmp(pi.computed_value, one) == 0 || strcmp(pi.computed_value, two) == 0);
}

static bool track_list(const GTEXT_CSS_Registry * reg, const key * k) {
  GTEXT_CSS_Property_Info pi;
  if (!k->id || !gtext_css_registry_property_info(reg, k->id, &pi)) {
    return false;
  }
  return (pi.name_length == 21 && memcmp(pi.name, "grid-template-columns", 21) == 0) || (pi.name_length == 18 && memcmp(pi.name, "grid-template-rows", 18) == 0);
}

/// The combination of two values of a key as a value: typed values by type, texts (unregistered custom properties) discrete.
static GTEXT_CSS_Status combine(sampler * s, const key * k, css_blend_op op, const val * a, const val * b, double p, val * out) {
  const GTEXT_CSS_Value * ra = val_root(a);
  const GTEXT_CSS_Value * rb = val_root(b);
  char * text = NULL;
  size_t n = 0;
  GTEXT_CSS_Status st;
  const char separator = ra && rb && op == CSS_BLEND_ADD ? concatenation_separator(s, k) : 0;
  if (separator) {
    /* "value addition" of two lists of these properties is concatenation (`none` is the empty list), where accumulation, which interpolation shares its rules with, adds the components of the functions */
    GTEXT_CSS_Serialize_Options so;
    memset(&so, 0, sizeof so);
    so.allocator = &s->al;
    char *ta = NULL, *tb = NULL;
    size_t na = 0, nb = 0;
    st = gtext_css_serialize_value_buffer(ra, &so, &ta, &na);
    if (st == GTEXT_CSS_OK) {
      st = gtext_css_serialize_value_buffer(rb, &so, &tb, &nb);
    }
    if (st == GTEXT_CSS_OK) {
      const bool none_a = is_none(ra), none_b = is_none(rb);
      if (none_a || none_b) {
        st = val_of_text(s, k, none_a ? tb : ta, none_a ? nb : na, out);
      }
      else {
        char * joined = gtext_allocator_malloc(&s->al, na + nb + 3);
        if (!joined) {
          st = GTEXT_CSS_E_OOM;
        }
        else {
          memcpy(joined, ta, na);
          size_t at = na;
          if (separator == ',') {
            joined[at++] = ',';
          }
          joined[at++] = ' ';
          memcpy(joined + at, tb, nb);
          at += nb;
          joined[at] = '\0';
          st = val_of_text(s, k, joined, at, out);
          gtext_allocator_free(&s->al, joined);
        }
      }
    }
    gtext_css_serialize_buffer_free(&so, ta);
    gtext_css_serialize_buffer_free(&so, tb);
    return st;
  }
  if (ra && rb) {
    bool unused = false;
    st = font_palette(s->reg, k) ? css_interp_palette(&s->al, op, ra, rb, p, &text, &n, &unused) : repeatable_list(s->reg, k) ? css_interp_repeatable(&s->al, op, ra, rb, p, current_color(s), &text, &n, &unused) : track_list(s->reg, k) ? css_interp_tracks(&s->al, op, ra, rb, p, current_color(s), &text, &n, &unused) : (pair_computed(s->reg, k) ? css_interp_pair : css_interp_text)(&s->al, op, ra, rb, display_progress(s->reg, k, op, ra, rb, p), current_color(s), &text, &n, NULL);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    st = val_of_text(s, k, text, n, out);
    GTEXT_CSS_Serialize_Options so;
    memset(&so, 0, sizeof so);
    so.allocator = &s->al;
    gtext_css_serialize_buffer_free(&so, text);
    return st;
  }
  const val * pick = (op == CSS_BLEND_LERP && p < 0.5) ? a : b;
  return val_of_text(s, k, pick->text ? pick->text : "", pick->text ? pick->length : 0, out);
}

typedef struct {
  double offset;
  int frame;               ///< The frame, or -1 for a keyframe made from the underlying value.
  const GTEXT_CSS_Easing * easing;
  int comp;                ///< The keyframe's composite operation, -1 for the effect's.
} pk;

static GTEXT_CSS_Status keyframe_value(sampler * s, entry * e, const pk * k, const key * ky, const val * under, val * out) {
  memset(out, 0, sizeof *out);
  bool present = false;
  GTEXT_CSS_Status st;
  if (k->frame < 0) {
    if (under->set) {
      out->set = gtext_css_value_set_retain(under->set);
    }
    if (under->text) {
      out->text = gtext_allocator_malloc(&s->al, under->length + 1);
      if (!out->text) {
        gtext_css_value_set_free(out->set);
        out->set = NULL;
        return GTEXT_CSS_E_OOM;
      }
      memcpy(out->text, under->text, under->length + 1);
      out->length = under->length;
    }
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Computed_Style * fs = NULL;
  st = frame_style(s, e, (size_t)k->frame, &fs);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  st = val_of_style(s, fs, ky, out, &present);
  if (st == GTEXT_CSS_OK && !present) {
    /* the keyframe's value for the property is not a value here (an invalid one at computed-value time): the underlying value stands */
    return keyframe_value(s, e, &(pk){k->offset, -1, k->easing, -1}, ky, under, out);
  }
  return st;
}

/// The text of a value that only has its typed value (a value read from a computed style): the declaration the result is written as needs it.
static GTEXT_CSS_Status val_ensure_text(sampler * s, val * v) {
  if (v->text || !v->set) {
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Value * root = gtext_css_value_set_root(v->set);
  if (!root) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Serialize_Options so;
  memset(&so, 0, sizeof so);
  so.allocator = &s->al;
  char * text = NULL;
  size_t n = 0;
  GTEXT_CSS_Status st = gtext_css_serialize_value_buffer(root, &so, &text, &n);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  v->text = gtext_allocator_malloc(&s->al, n + 1);
  if (!v->text) {
    gtext_css_serialize_buffer_free(&so, text);
    return GTEXT_CSS_E_OOM;
  }
  memcpy(v->text, text, n);
  v->text[n] = '\0';
  v->length = n;
  gtext_css_serialize_buffer_free(&so, text);
  return GTEXT_CSS_OK;
}

/// A copy of a value (a counted reference to its typed value, a copy of its text).
static GTEXT_CSS_Status val_copy(sampler * s, const val * v, val * out) {
  memset(out, 0, sizeof *out);
  if (v->text) {
    out->text = gtext_allocator_malloc(&s->al, v->length + 1);
    if (!out->text) {
      return GTEXT_CSS_E_OOM;
    }
    memcpy(out->text, v->text, v->length + 1);
    out->length = v->length;
  }
  if (v->set) {
    out->set = gtext_css_value_set_retain(v->set);
  }
  return GTEXT_CSS_OK;
}

/// `a` accumulated onto itself `count` times in front of `b`: the result of applying `V = accumulate(a, V)` to `b` that many times ("Effect accumulation", Web Animations 2). The accumulation is
/// associative for every type this layer combines, so a power of `a` made by repeated squaring is combined with `b` once: a count of a million is twenty steps, not a million.
static GTEXT_CSS_Status accumulate_times(sampler * s, const key * ky, const val * a, const val * b, double count, val * out) {
  const uint64_t limit = (uint64_t)1 << 53;
  uint64_t n = count >= 9007199254740992.0 ? limit : (uint64_t)count;
  val power, base, tmp;
  bool have_power = false;
  memset(&power, 0, sizeof power);
  GTEXT_CSS_Status st = val_copy(s, a, &base);
  while (n && st == GTEXT_CSS_OK) {
    if (n & 1) {
      if (!have_power) {
        st = val_copy(s, &base, &power);
        have_power = st == GTEXT_CSS_OK;
      }
      else {
        st = combine(s, ky, CSS_BLEND_ACCUMULATE, &power, &base, 0.0, &tmp);
        if (st == GTEXT_CSS_OK) {
          val_free(&s->al, &power);
          power = tmp;
        }
      }
    }
    n >>= 1;
    if (n && st == GTEXT_CSS_OK) {
      st = combine(s, ky, CSS_BLEND_ACCUMULATE, &base, &base, 0.0, &tmp);
      if (st == GTEXT_CSS_OK) {
        val_free(&s->al, &base);
        base = tmp;
      }
    }
  }
  if (st == GTEXT_CSS_OK) {
    st = have_power ? combine(s, ky, CSS_BLEND_ACCUMULATE, &power, b, 0.0, out) : val_copy(s, b, out);
  }
  val_free(&s->al, &power);
  val_free(&s->al, &base);
  return st;
}

/// "The effect value of a keyframe effect" of one property (Web Animations 1, with the iteration composite operation of Web Animations 2): `*has` false when the effect has no keyframe for it.
static GTEXT_CSS_Status effect_value(sampler * s, entry * e, size_t key_index, const val * under, val * out, bool * has) {
  const key * ky = &s->keys[key_index];
  const size_t nf = e->kf->frame_count;
  *has = false;
  pk * list = gtext_allocator_malloc(&s->al, (nf + 2) * sizeof *list);
  if (!list) {
    return GTEXT_CSS_E_OOM;
  }
  size_t n = 0;
  for (size_t f = 0; f < nf; f++) {
    if (e->cover[f * s->nkeys + key_index] < 0) {
      continue;
    }
    list[n].offset = e->kf->frames[f].offset;
    list[n].frame = (int)f;
    list[n].easing = e->ease[f] ? e->ease[f] : e->effect.easing;
    list[n].comp = e->comp[f];
    n++;
  }
  if (n == 0) {
    gtext_allocator_free(&s->al, list);
    return GTEXT_CSS_OK;
  }
  *has = true;
  /* "If there is no keyframe in property-specific keyframes with a computed keyframe offset of 0, create a new keyframe ... and prepend it", and the same at 1. A keyframe attached to a named timeline range can be
     outside the animation's interval, and "the automatic from (0%) and to (100%) keyframes are only generated for properties that don't have keyframes at or earlier than 0% or at or after 100% (respectively)" */
  bool has0 = false, has1 = false;
  for (size_t i = 0; i < n; i++) {
    has0 = has0 || list[i].offset <= 0.0;
    has1 = has1 || list[i].offset >= 1.0;
  }
  if (!has0) {
    memmove(list + 1, list, n * sizeof *list);
    list[0] = (pk){0.0, -1, e->effect.easing, -1};
    n++;
  }
  if (!has1) {
    list[n++] = (pk){1.0, -1, e->effect.easing, -1};
  }
  size_t at0 = 0, at1 = 0;
  for (size_t i = 0; i < n; i++) {
    at0 += list[i].offset == 0.0;
    at1 += list[i].offset == 1.0;
  }
  const double t = e->timing.progress;
  /* "Populate interval endpoints" */
  size_t a = 0, b = 0;
  bool single = false;
  if (t < 0.0 && at0 > 1) {
    a = 0;
    single = true;
  }
  else if (t >= 1.0 && at1 > 1) {
    a = n - 1;
    single = true;
  }
  else {
    bool found = false;
    for (size_t i = 0; i < n; i++) {
      if (list[i].offset <= t && list[i].offset < 1.0) {
        a = i;
        found = true;
      }
    }
    if (!found) {
      for (size_t i = 0; i < n; i++) {
        if (list[i].offset == 0.0) {
          a = i;   /* "add the last keyframe whose computed keyframe offset is 0" */
        }
      }
    }
    b = a + 1 < n ? a + 1 : a;
    single = a == b;
  }
  val va, vb;
  memset(&va, 0, sizeof va);
  memset(&vb, 0, sizeof vb);
  GTEXT_CSS_Status st = keyframe_value(s, e, &list[a], ky, under, &va);
  if (st == GTEXT_CSS_OK && !single) {
    st = keyframe_value(s, e, &list[b], ky, under, &vb);
  }
  const size_t ends = single ? 1 : 2;
  for (size_t side = 0; side < ends && st == GTEXT_CSS_OK; side++) {
    const pk * k = side == 0 ? &list[a] : &list[b];
    val * v = side == 0 ? &va : &vb;
    /* "If keyframe has a composite operation that is not replace, or no composite operation and the composite operation of this keyframe effect is not replace" */
    const int op = k->comp >= 0 ? k->comp : (int)e->effect.composite;
    if (k->frame >= 0 && op != (int)GTEXT_CSS_ANIM_COMPOSITE_REPLACE) {
      val combined, base;
      /* the underlying value as a copy that the pair is made of: a keyword that means a number of the other end's type (`auto` of `text-decoration-inset`, which "adds to a length as a length") is one */
      st = val_copy(s, under, &base);
      if (st == GTEXT_CSS_OK) {
        st = replace_keywords(s, ky, &base, v);
        if (st == GTEXT_CSS_OK) {
          st = combine(s, ky, op == (int)GTEXT_CSS_ANIM_COMPOSITE_ADD ? CSS_BLEND_ADD : CSS_BLEND_ACCUMULATE, &base, v, 0.0, &combined);
        }
        val_free(&s->al, &base);
      }
      if (st == GTEXT_CSS_OK) {
        val_free(&s->al, v);
        *v = combined;
      }
    }
    /* "If this keyframe effect has an iteration composite operation of accumulate, apply the following step current iteration times" */
    if (st == GTEXT_CSS_OK && e->iteration_accumulate && e->current_iteration >= 1.0 && e->current_iteration < 1e300) {
      val last, accumulated;
      /* "the property value on the final keyframe in property-specific keyframes": the keyframe being processed has had its composite operation applied, and the final keyframe is that one when it is the endpoint */
      const size_t at = side == 0 ? a : b;
      st = at == n - 1 ? val_copy(s, v, &last) : keyframe_value(s, e, &list[n - 1], ky, under, &last);
      if (st == GTEXT_CSS_OK) {
        st = accumulate_times(s, ky, &last, v, e->current_iteration, &accumulated);
        val_free(&s->al, &last);
      }
      if (st == GTEXT_CSS_OK) {
        val_free(&s->al, v);
        *v = accumulated;
      }
    }
  }
  if (st == GTEXT_CSS_OK) {
    if (single) {
      st = val_ensure_text(s, &va);   /* an endpoint that is not combined with anything is a value read from a style, which has no text yet */
      if (st == GTEXT_CSS_OK) {
        *out = va;
        memset(&va, 0, sizeof va);
      }
    }
    else {
      st = prepare_pair(s, ky, &va, &vb);
      const double d = (t - list[a].offset) / (list[b].offset - list[a].offset);
      const double eased = gtext_css_easing_output(list[a].easing, d, e->timing.before_flag);
      if (st == GTEXT_CSS_OK) {
        st = combine(s, ky, CSS_BLEND_LERP, &va, &vb, eased, out);
      }
    }
  }
  val_free(&s->al, &va);
  val_free(&s->al, &vb);
  gtext_allocator_free(&s->al, list);
  return st;
}

/* ---- the sampler ------------------------------------------------------------------------------------------------------------------------------------ */

static GTEXT_CSS_Status untimed_add(sampler * s, css_anim_untimed * u, const key * k);

void css_anim_untimed_free(const GTEXT_Allocator * al, css_anim_untimed * u) {
  if (!u) {
    return;
  }
  gtext_allocator_free(al, u->ids);
  for (size_t i = 0; u->id_under && i < u->nids; i++) {
    gtext_css_value_set_free(u->id_under[i]);
  }
  gtext_allocator_free(al, u->id_under);
  for (size_t i = 0; i < u->nnames; i++) {
    gtext_allocator_free(al, u->names[i]);
    if (u->name_under) {
      gtext_allocator_free(al, u->name_under[i]);
    }
  }
  gtext_allocator_free(al, u->names);
  gtext_allocator_free(al, u->name_lengths);
  gtext_allocator_free(al, u->name_under);
  gtext_allocator_free(al, u->name_under_lengths);
  memset(u, 0, sizeof *u);
}

/// Add a property an effect applied to the record of a style, with the value the effects were composited over (`under`). Each key of a sampling is added once.
static GTEXT_CSS_Status applied_add(sampler * s, css_anim_untimed * u, const key * k, const val * under) {
  const size_t nids = u->nids, nnames = u->nnames;
  GTEXT_CSS_Status st = untimed_add(s, u, k);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (u->nids > nids) {
    GTEXT_CSS_Value_Set ** bigger = gtext_allocator_realloc(&s->al, u->id_under, u->nids * sizeof *bigger);
    if (!bigger) {
      u->nids--;   /* the key is taken back: the two lists stay the same length */
      return GTEXT_CSS_E_OOM;
    }
    u->id_under = bigger;
    for (size_t i = nids; i < u->nids; i++) {
      bigger[i] = NULL;
    }
    bigger[u->nids - 1] = under->set ? gtext_css_value_set_retain(under->set) : NULL;
  }
  else if (u->nnames > nnames) {
    char ** texts = gtext_allocator_realloc(&s->al, u->name_under, u->nnames * sizeof *texts);
    if (texts) {
      u->name_under = texts;
      texts[u->nnames - 1] = NULL;
    }
    size_t * lens = texts ? gtext_allocator_realloc(&s->al, u->name_under_lengths, u->nnames * sizeof *lens) : NULL;
    if (lens) {
      u->name_under_lengths = lens;
      lens[u->nnames - 1] = 0;
    }
    char * copy = lens && under->text ? gtext_allocator_malloc(&s->al, under->length + 1) : NULL;
    if (!lens || (under->text && !copy)) {
      u->nnames--;   /* the key is taken back */
      gtext_allocator_free(&s->al, u->names[u->nnames]);
      return GTEXT_CSS_E_OOM;
    }
    if (copy) {
      memcpy(copy, under->text, under->length);
      copy[under->length] = '\0';
      texts[u->nnames - 1] = copy;
      lens[u->nnames - 1] = under->length;
    }
  }
  return GTEXT_CSS_OK;
}

static GTEXT_CSS_Status untimed_add(sampler * s, css_anim_untimed * u, const key * k) {
  if (k->id) {
    for (size_t i = 0; i < u->nids; i++) {
      if (u->ids[i] == k->id) {
        return GTEXT_CSS_OK;
      }
    }
    GTEXT_CSS_Property_Id * bigger = gtext_allocator_realloc(&s->al, u->ids, (u->nids + 1) * sizeof *bigger);
    if (!bigger) {
      return GTEXT_CSS_E_OOM;
    }
    u->ids = bigger;
    u->ids[u->nids++] = k->id;
    return GTEXT_CSS_OK;
  }
  for (size_t i = 0; i < u->nnames; i++) {
    if (u->name_lengths[i] == k->name_length && memcmp(u->names[i], k->name, k->name_length) == 0) {
      return GTEXT_CSS_OK;
    }
  }
  char ** names = gtext_allocator_realloc(&s->al, u->names, (u->nnames + 1) * sizeof *names);
  if (!names) {
    return GTEXT_CSS_E_OOM;
  }
  u->names = names;
  size_t * lens = gtext_allocator_realloc(&s->al, u->name_lengths, (u->nnames + 1) * sizeof *lens);
  if (!lens) {
    return GTEXT_CSS_E_OOM;
  }
  u->name_lengths = lens;
  char * copy = gtext_allocator_malloc(&s->al, k->name_length + 1);
  if (!copy) {
    return GTEXT_CSS_E_OOM;
  }
  memcpy(copy, k->name, k->name_length);
  copy[k->name_length] = '\0';
  u->names[u->nnames] = copy;
  u->name_lengths[u->nnames] = k->name_length;
  u->nnames++;
  return GTEXT_CSS_OK;
}

typedef struct {
  css_anim_untimed * u;
} untimed_args;

static GTEXT_CSS_Status untimed_fn(sampler * s, void * user, GTEXT_CSS_Property_Id id, const char * name, size_t n) {
  untimed_args * a = user;
  if (id && !animatable(s, id)) {
    return GTEXT_CSS_OK;
  }
  key k;
  k.id = id;
  k.name = (char *)(uintptr_t)name;
  k.name_length = n;
  return untimed_add(s, a->u, &k);
}

/// Every property a rule's keyframes set, by `fn`.
static GTEXT_CSS_Status each_kf_property(sampler * s, const GTEXT_CSS_Keyframes * kf, longhand_fn fn, void * user) {
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  for (size_t f = 0; f < kf->frame_count && st == GTEXT_CSS_OK; f++) {
    const GTEXT_CSS_Keyframe * fr = &kf->frames[f];
    for (size_t i = 0; i < fr->property_count && st == GTEXT_CSS_OK; i++) {
      const GTEXT_CSS_Keyframe_Property * p = &fr->properties[i];
      if (is_frame_attribute(s, p->property)) {
        continue;
      }
      st = each_longhand(s, p->property, p->name.data, p->name.length, fn, user);
    }
  }
  /* the keyframes attached to a named timeline range are not in the normalized list: a rule that has them and is read without a timeline to place them on (its properties are reported, not sampled) */
  for (size_t b = 0; kf->blocks && b < kf->entry_count && st == GTEXT_CSS_OK; b++) {
    const GTEXT_CSS_Keyframe * fr = &kf->blocks[b];
    if (!fr->has_range) {
      continue;
    }
    for (size_t i = 0; i < fr->property_count && st == GTEXT_CSS_OK; i++) {
      const GTEXT_CSS_Keyframe_Property * p = &fr->properties[i];
      if (!is_frame_attribute(s, p->property)) {
        st = each_longhand(s, p->property, p->name.data, p->name.length, fn, user);
      }
    }
  }
  return st;
}

static void sampler_free(sampler * s) {
  for (size_t i = 0; i < s->nentries; i++) {
    entry_free(s, &s->entries[i]);
  }
  gtext_allocator_free(&s->al, s->entries);
  gtext_allocator_free(&s->al, s->ord);
  for (size_t i = 0; i < s->nkeys; i++) {
    gtext_allocator_free(&s->al, s->keys[i].name);
  }
  gtext_allocator_free(&s->al, s->keys);
  gtext_css_computed_free(s->base_style);
  gtext_css_easing_free(s->linear);
}

static unsigned asked_pseudo(const GTEXT_CSS_Selector_List * l) {
  if (!l || l->count == 0 || l->complex[0].compound_count == 0) {
    return 0;
  }
  const GTEXT_CSS_Compound * pc = &l->complex[0].compounds[0];
  return pc->simple_count ? (unsigned)pc->simples[pc->simple_count - 1].pseudo : 0;
}

/// The declaration (a winner of the cascade) for a property is important: an animation does not override it.
static bool important_in(const GTEXT_CSS_Declaration_Block * base, const key * k) {
  GTEXT_CSS_Declaration_Item it;
  if (!gtext_css_block_find(base, k->id, k->id ? NULL : k->name, k->id ? 0 : k->name_length, &it)) {
    return false;
  }
  return it.important;
}

/// "The effect stack of a property": a running transition's effect is below the animations (Web Animations 1, "Animation classes": a CSS Transition has the lowest composite order), so its current value is
/// the underlying value of the effects above it: what the implicit keyframes, and the `add` and `accumulate` composite operations, compose with. The transition itself is declared by css_transition_sample()
/// for a property no animation applies; for one an animation applies, the animation's effect value (over this underlying value) is the result. `under` is left as it was when no transition runs on the key.
static GTEXT_CSS_Status transition_underlying(sampler * s, const key * ky, val * under) {
  const GTEXT_CSS_Style_Transitions * tr = s->options->transitions;
  const size_t n = tr && tr->set ? gtext_css_transition_set_running_count(tr->set) : 0;
  for (size_t i = 0; i < n; i++) {
    GTEXT_CSS_Transition_Info t;
    if (!gtext_css_transition_set_running_at(tr->set, i, &t) || !gtext_css_transition_set_in_effect_at(tr->set, i, tr->time_ms)) {
      continue;
    }
    const bool same = ky->id ? t.property == ky->id : (t.property == 0 && t.custom_name.length == ky->name_length && memcmp(t.custom_name.data, ky->name, ky->name_length) == 0);
    if (!same) {
      continue;
    }
    char * text = NULL;
    size_t len = 0;
    GTEXT_CSS_Status st = gtext_css_transition_current_value(s->cc, s->base_style, tr->set, i, tr->time_ms, &s->al, &text, &len);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    val made;
    st = val_of_text(s, ky, text, len, &made);
    GTEXT_CSS_Serialize_Options so;
    memset(&so, 0, sizeof so);
    so.allocator = &s->al;
    gtext_css_serialize_buffer_free(&so, text);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    if (!val_root(&made) && ky->id) {
      val_free(&s->al, &made);   /* a current value that is no value of the property (an easing that overshoots out of its range): the base value stands */
      return GTEXT_CSS_OK;
    }
    val_free(&s->al, under);
    *under = made;
    return GTEXT_CSS_OK;
  }
  return GTEXT_CSS_OK;
}

/// What an entry needs to be sampled, once the keys of the effects are known: which frame covers which key, the frames' timing functions and composite operations (a script effect's are its own and borrowed).
static GTEXT_CSS_Status entry_prepare(sampler * s, entry * e, const GTEXT_CSS_Script_Effect * se) {
  const size_t nf = e->kf->frame_count;
  e->cover = gtext_allocator_malloc(&s->al, (nf * s->nkeys + 1) * sizeof *e->cover);
  e->ease = gtext_allocator_calloc(&s->al, nf + 1, sizeof *e->ease);
  e->comp = gtext_allocator_malloc(&s->al, (nf + 1) * sizeof *e->comp);
  e->frame = gtext_allocator_calloc(&s->al, nf + 1, sizeof *e->frame);
  if (!e->cover || !e->ease || !e->comp || !e->frame) {
    return GTEXT_CSS_E_OOM;
  }
  for (size_t c = 0; c < nf * s->nkeys; c++) {
    e->cover[c] = -1;
  }
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  for (size_t f = 0; f < nf && st == GTEXT_CSS_OK; f++) {
    const GTEXT_CSS_Keyframe * fr = &e->kf->frames[f];
    for (size_t p = 0; p < fr->property_count && st == GTEXT_CSS_OK; p++) {
      if (is_frame_attribute(s, fr->properties[p].property)) {
        continue;
      }
      cover_args ca = {e, f, (int)p};
      st = each_longhand(s, fr->properties[p].property, fr->properties[p].name.data, fr->properties[p].name.length, cover_fn, &ca);
    }
    if (st == GTEXT_CSS_OK && se) {
      e->ease[f] = (GTEXT_CSS_Easing *)(uintptr_t)(se->easings ? se->easings[f] : NULL);   /* borrowed: the effect's */
      e->comp[f] = se->composites ? se->composites[f] : -1;
    }
    else if (st == GTEXT_CSS_OK) {
      st = frame_attributes(s, e, f);
    }
  }
  return st;
}


/* ---- the keyframes of an effect as getKeyframes() has them ------------------------------------------------------------------------------------------ */

void gtext_css_keyframes_probe_free(GTEXT_CSS_Keyframes_Probe * probe) {
  if (!probe || !probe->keyframes) {
    return;
  }
  GTEXT_Allocator a = probe->allocator ? *probe->allocator : *gtext_allocator_default();
  for (size_t i = 0; i < probe->keyframe_count; i++) {
    GTEXT_CSS_Computed_Keyframe * k = &probe->keyframes[i];
    for (size_t j = 0; j < k->property_count; j++) {
      gtext_allocator_free(&a, k->properties[j].name);
      gtext_allocator_free(&a, k->properties[j].value);
    }
    gtext_allocator_free(&a, k->properties);
    gtext_allocator_free(&a, k->easing);
  }
  gtext_allocator_free(&a, probe->keyframes);
  probe->keyframes = NULL;
  probe->keyframe_count = 0;
  probe->found = false;
}

static char * dup_text(const GTEXT_Allocator * al, const char * t, size_t n) {
  char * d = gtext_allocator_malloc(al, n + 1);
  if (d) {
    if (n) {
      memcpy(d, t, n);
    }
    d[n] = '\0';
  }
  return d;
}

/// A property of a computed keyframe: the key's name and the text of its value in `style`. `*present` false when the style has no value for the key (it is left out).
static GTEXT_CSS_Status probe_property(sampler * s, const GTEXT_Allocator * al, const GTEXT_CSS_Computed_Style * style, const key * ky, GTEXT_CSS_Computed_Keyframe_Property * out, bool * present) {
  val v;
  GTEXT_CSS_Status st = val_of_style(s, style, ky, &v, present);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (*present) {
    st = val_ensure_text(s, &v);
  }
  if (st == GTEXT_CSS_OK && (!*present || !v.text)) {
    *present = false;
  }
  if (st == GTEXT_CSS_OK && *present) {
    const char * nm = ky->name;
    size_t nl = ky->name_length;
    GTEXT_CSS_Property_Info pi;
    if (ky->id && gtext_css_registry_property_info(s->reg, ky->id, &pi)) {
      nm = pi.name;
      nl = pi.name_length;
    }
    out->name = dup_text(al, nm, nl);
    out->name_length = nl;
    out->value = dup_text(al, v.text, v.length);
    out->value_length = v.length;
    if (!out->name || !out->value) {
      gtext_allocator_free(al, out->name);
      gtext_allocator_free(al, out->value);
      memset(out, 0, sizeof *out);
      *present = false;
      st = GTEXT_CSS_E_OOM;
    }
  }
  val_free(&s->al, &v);
  return st;
}

static int property_by_name(const void * a, const void * b) {
  const GTEXT_CSS_Computed_Keyframe_Property * x = a;
  const GTEXT_CSS_Computed_Keyframe_Property * y = b;
  const size_t m = x->name_length < y->name_length ? x->name_length : y->name_length;
  const int c = memcmp(x->name, y->name, m);
  return c ? c : (x->name_length > y->name_length) - (x->name_length < y->name_length);
}

/// "Processing Keyframes" (CSS Animations 2), for the effect `probe->index`: the keyframes in the computed order, the initial and the final keyframe made from the computed values of the element where a
/// property of the rule is missing at 0% or at 100% (an existing keyframe at that offset with the animation's timing function takes them; otherwise a new one with the animation's timing function and
/// composite operation is added where it has any).
static GTEXT_CSS_Status run_probe(sampler * s, GTEXT_CSS_Keyframes_Probe * pr, const GTEXT_CSS_Anim_List * list, const GTEXT_CSS_Atrule_Set * rules) {
  const GTEXT_Allocator * al = pr->allocator ? pr->allocator : &s->al;
  gtext_css_keyframes_probe_free(pr);   /* a style computed more than once for the request (a highlight pseudo-element's chain) answers it last */
  pr->found = false;
  pr->keyframes = NULL;
  pr->keyframe_count = 0;
  GTEXT_CSS_Anim_Effect ef;
  bool have = false;
  for (size_t i = 0; i < gtext_css_anim_list_count(list) && !have; i++) {
    have = gtext_css_anim_list_at(list, i, &ef) && ef.index == pr->index;
  }
  uint32_t kf_context = 0;
  const GTEXT_CSS_Keyframes * kf = have ? gtext_css_atrule_set_keyframes_in(rules, ef.name.data, ef.name.length, &kf_context) : NULL;
  if (!kf) {
    return GTEXT_CSS_OK;
  }
  entry e;
  memset(&e, 0, sizeof e);
  e.effect = ef;
  e.kf = kf;
  e.kf_context = kf_context;
  /* the timeline the effect is on, where it has one, for the offsets of the keyframes that are attached to its named ranges */
  placer pl;
  memset(&pl, 0, sizeof pl);
  const GTEXT_CSS_Style_Animation * an = s->options->animation;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  if (!ef.timeline_auto && ef.timeline_kind != GTEXT_CSS_ANIM_TIMELINE_NONE && an && an->size >= offsetof(GTEXT_CSS_Style_Animation, progress) + sizeof an->progress && an->progress) {
    GTEXT_CSS_Anim_Progress pg;
    memset(&pg, 0, sizeof pg);
    st = an->progress(an->user, s->element, s->options->pseudo, &ef, &pg);
    placer_make(&pl, &ef, &pg);
  }
  if (st == GTEXT_CSS_OK) {
    st = build_groups(s, &e, kf, &pl, false);
  }
  if (st == GTEXT_CSS_OK) {
    st = each_kf_property(s, e.kf, collect_fn, NULL);
  }
  if (st == GTEXT_CSS_OK) {
    st = entry_prepare(s, &e, NULL);
  }
  GTEXT_CSS_Computed_Keyframe * out = NULL;
  size_t n = 0;
  const size_t nf = e.kf->frame_count;
  size_t def_len = 0;
  char * def = st == GTEXT_CSS_OK ? easing_key(s, ef.easing, &def_len) : NULL;
  if (st == GTEXT_CSS_OK && !def) {
    st = GTEXT_CSS_E_OOM;
  }
  if (st == GTEXT_CSS_OK) {
    out = gtext_allocator_calloc(al, nf + 2, sizeof *out);
    if (!out) {
      st = GTEXT_CSS_E_OOM;
    }
  }
  /* the offsets 0 and 1: which keys they have, and the keyframe that takes the others */
  size_t has0 = (size_t)-1, has1 = (size_t)-1;
  bool *at0 = NULL, *at1 = NULL;
  if (st == GTEXT_CSS_OK && s->nkeys) {
    at0 = gtext_allocator_calloc(&s->al, s->nkeys, sizeof *at0);
    at1 = gtext_allocator_calloc(&s->al, s->nkeys, sizeof *at1);
    if (!at0 || !at1) {
      st = GTEXT_CSS_E_OOM;
    }
  }
  for (size_t f = 0; f < nf && st == GTEXT_CSS_OK; f++) {
    const double off = e.kf->frames[f].offset;
    char * text = NULL;
    size_t tl = 0;
    if (e.kf->frames[f].has_range) {
      /* a keyframe attached to a named range that the timeline placed at or beyond the ends of the animation takes the property's place there: "only generated for properties that don't have keyframes at or earlier than 0% or at or after 100%" */
      for (size_t k = 0; k < s->nkeys; k++) {
        if (e.cover[f * s->nkeys + k] >= 0) {
          at0[k] = at0[k] || off <= 0.0;
          at1[k] = at1[k] || off >= 1.0;
        }
      }
      continue;
    }
    if (off == 0.0 || off == 1.0) {
      text = easing_key(s, e.ease[f] ? e.ease[f] : ef.easing, &tl);
      if (!text) {
        st = GTEXT_CSS_E_OOM;
        break;
      }
      const bool is_default = tl == def_len && memcmp(text, def, tl) == 0 && (e.comp[f] < 0 || e.comp[f] == (int)ef.composite);
      if (off == 0.0 && has0 == (size_t)-1 && is_default) {
        has0 = f;
      }
      if (off == 1.0 && has1 == (size_t)-1 && is_default) {
        has1 = f;
      }
      gtext_allocator_free(&s->al, text);
      for (size_t k = 0; k < s->nkeys; k++) {
        if (e.cover[f * s->nkeys + k] >= 0) {
          (off == 0.0 ? at0 : at1)[k] = true;
        }
      }
    }
  }
  /* the keyframes: the initial one if it is new, the groups, the final one if it is new */
  const GTEXT_CSS_Computed_Style * base = s->base_style;
  for (int pass = 0; pass < 3 && st == GTEXT_CSS_OK; pass++) {
    const bool initial = pass == 0, final_ = pass == 2;
    size_t from = pass == 1 ? 0 : 0, to = pass == 1 ? nf : 1;
    for (size_t idx = from; idx < to && st == GTEXT_CSS_OK; idx++) {
      GTEXT_CSS_Computed_Keyframe * k = &out[n];
      GTEXT_CSS_Computed_Keyframe_Property * props = NULL;
      size_t np = 0;
      if (pass == 1) {
        const GTEXT_CSS_Computed_Style * fs = NULL;
        st = frame_style(s, &e, idx, &fs);
        size_t cap = s->nkeys + 1;
        props = st == GTEXT_CSS_OK ? gtext_allocator_calloc(al, cap, sizeof *props) : NULL;
        if (st == GTEXT_CSS_OK && !props) {
          st = GTEXT_CSS_E_OOM;
        }
        for (size_t kk = 0; kk < s->nkeys && st == GTEXT_CSS_OK; kk++) {
          if (e.cover[idx * s->nkeys + kk] < 0) {
            continue;
          }
          bool present = false;
          st = probe_property(s, al, fs, &s->keys[kk], &props[np], &present);
          np += present ? 1 : 0;
        }
        /* an existing initial or final keyframe takes the properties that are missing at its offset */
        const bool takes = (idx == has0 && e.kf->frames[idx].offset == 0.0) || (idx == has1 && e.kf->frames[idx].offset == 1.0);
        if (takes && st == GTEXT_CSS_OK) {
          const bool zero = e.kf->frames[idx].offset == 0.0;
          for (size_t kk = 0; kk < s->nkeys && st == GTEXT_CSS_OK; kk++) {
            if (!(zero ? at0 : at1)[kk]) {
              bool present = false;
              st = probe_property(s, al, base, &s->keys[kk], &props[np], &present);
              np += present ? 1 : 0;
            }
          }
        }
        if (np == 0 && st == GTEXT_CSS_OK) {
          gtext_allocator_free(al, props);
          continue;   /* a keyframe with no animatable property (only a timing function, or non-animatable properties, or nothing) is not a keyframe of the effect */
        }
        char * et = st == GTEXT_CSS_OK ? easing_key(s, e.ease[idx] ? e.ease[idx] : ef.easing, &k->easing_length) : NULL;
        if (st == GTEXT_CSS_OK && !et) {
          st = GTEXT_CSS_E_OOM;
        }
        if (et) {
          k->easing = dup_text(al, et, k->easing_length);
          gtext_allocator_free(&s->al, et);
          if (!k->easing) {
            st = GTEXT_CSS_E_OOM;
          }
        }
        k->offset = e.kf->frames[idx].offset;
        k->has_range = e.kf->frames[idx].has_range;
        k->range_name = e.kf->frames[idx].range_name;
        k->range_percent = e.kf->frames[idx].range_percent;
        k->composite = e.comp[idx];
      }
      else {
        /* a generated keyframe: the properties the rule does not have at its offset, with the element's computed values; the animation's timing function and composite operation */
        if ((initial && has0 != (size_t)-1) || (final_ && has1 != (size_t)-1)) {
          continue;
        }
        props = gtext_allocator_calloc(al, s->nkeys + 1, sizeof *props);
        if (!props) {
          st = GTEXT_CSS_E_OOM;
          break;
        }
        for (size_t kk = 0; kk < s->nkeys && st == GTEXT_CSS_OK; kk++) {
          if ((initial ? at0 : at1)[kk]) {
            continue;
          }
          bool present = false;
          st = probe_property(s, al, base, &s->keys[kk], &props[np], &present);
          np += present ? 1 : 0;
        }
        if (np == 0 && st == GTEXT_CSS_OK) {
          gtext_allocator_free(al, props);
          continue;   /* "If initial keyframe's keyframe values is not empty, prepend it": it is empty */
        }
        k->offset = initial ? 0.0 : 1.0;
        k->easing = dup_text(al, def, def_len);
        k->easing_length = def_len;
        k->composite = (int)ef.composite;
        if (!k->easing && st == GTEXT_CSS_OK) {
          st = GTEXT_CSS_E_OOM;
        }
      }
      k->properties = props;
      k->property_count = np;
      if (np > 1 && st == GTEXT_CSS_OK) {
        qsort(props, np, sizeof *props, property_by_name);
      }
      n++;
    }
  }
  gtext_allocator_free(&s->al, at0);
  gtext_allocator_free(&s->al, at1);
  gtext_allocator_free(&s->al, def);
  entry_free(s, &e);
  if (st != GTEXT_CSS_OK) {
    GTEXT_CSS_Keyframes_Probe tmp = *pr;
    tmp.keyframes = out;
    tmp.keyframe_count = n < nf + 2 ? n + 1 : n;   /* the keyframe being made when it failed has what it had made */
    tmp.allocator = al;
    gtext_css_keyframes_probe_free(&tmp);
    return st;
  }
  pr->keyframes = out;
  pr->keyframe_count = n;
  pr->found = true;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status css_anim_sample(const GTEXT_CSS_Compute_Context * cc, const GTEXT_CSS_Style_Options * options, GTEXT_CSS_Element_Handle element,
    const GTEXT_CSS_Computed_Style * parent, const GTEXT_CSS_Declaration_Block * base, const css_anim_rollback * rollback, GTEXT_CSS_Declaration_Block ** animated,
    css_anim_untimed * untimed, css_anim_untimed * applied, GTEXT_CSS_Compute_Result * failure) {
  *animated = NULL;
  css_anim_untimed * const applied_out = applied;
  const GTEXT_CSS_Style_Animation * an = options->animation;
  sampler s;
  memset(&s, 0, sizeof s);
  s.cc = cc;
  s.reg = gtext_css_compute_context_registry(cc);
  s.al = cc->alloc;
  s.options = options;
  s.element = element;
  s.parent = parent;
  s.base = base;
  s.rollback = rollback;
  s.asked_pseudo = asked_pseudo(options->pseudo);
  s.failure = failure;
  const GTEXT_CSS_Property_Id name_id = gtext_css_registry_find_property(s.reg, "animation-name", 14);
  const bool named = an && an->keyframes && name_id && gtext_css_block_find(base, name_id, NULL, 0, NULL);
  /* the keyframe effects of script animations: "CSS animations have a lower composite order than animations of no class", so they are stacked above the named ones */
  const GTEXT_CSS_Script_Effect * script = NULL;
  size_t nscript = 0;
  if (an && an->size >= offsetof(GTEXT_CSS_Style_Animation, script_effects) + sizeof an->script_effects && an->script_effects) {
    const GTEXT_CSS_Status ss = an->script_effects(an->user, element, options->pseudo, &script, &nscript);
    if (ss != GTEXT_CSS_OK) {
      return ss;
    }
    if (!script) {
      nscript = 0;
    }
  }
  if (!named && !nscript) {
    return GTEXT_CSS_OK;   /* no animation is named by the cascade and no script animation has an effect: nothing to sample, nothing computed */
  }
  s.id_timing = gtext_css_registry_find_property(s.reg, "animation-timing-function", 25);
  s.id_composition = gtext_css_registry_find_property(s.reg, "animation-composition", 21);
  GTEXT_CSS_Anim_List * list = NULL;
  GTEXT_CSS_Declaration_Block * out_block = NULL;
  GTEXT_CSS_Status st = compute_block(&s, base, &s.base_style);
  if (st == GTEXT_CSS_OK && named) {
    st = gtext_css_anim_list_from_style(s.base_style, &s.al, &list);
  }
  if (st == GTEXT_CSS_OK && nscript) {
    st = css_easing_from_text(s.reg, &s.al, "linear", 6, &s.linear);
  }
  /* "The name of @keyframes is a tree-scoped name": the animations the `animation-name` of the cascade names are looked up from the tree scope of the declaration that named them */
  const GTEXT_CSS_Atrule_Set * kfs = an ? an->keyframes : NULL;
  if (an && an->size >= offsetof(GTEXT_CSS_Style_Animation, keyframes_in) + sizeof an->keyframes_in && an->keyframes_in && s.base_style) {
    kfs = an->keyframes_in(an->user, gtext_css_computed_animation_context(s.base_style));   /* none is none: a name the tree scope and the ones above it do not have finds nothing */
  }
  GTEXT_CSS_Keyframes_Probe * probe = an && an->size >= offsetof(GTEXT_CSS_Style_Animation, probe) + sizeof an->probe ? an->probe : NULL;
  if (st == GTEXT_CSS_OK && probe && list) {
    st = run_probe(&s, probe, list, kfs);
    gtext_css_anim_list_free(list);
    sampler_free(&s);
    return st;   /* a request for keyframes samples nothing */
  }
  const size_t neffects = st == GTEXT_CSS_OK ? gtext_css_anim_list_count(list) : 0;
  if (st == GTEXT_CSS_OK && neffects + nscript) {
    s.entries = gtext_allocator_calloc(&s.al, neffects + nscript, sizeof *s.entries);
    if (!s.entries) {
      st = GTEXT_CSS_E_OOM;
    }
  }
  /* the effects with keyframes whose time is known; the others are only reported */
  for (size_t i = 0; i < neffects && st == GTEXT_CSS_OK; i++) {
    GTEXT_CSS_Anim_Effect ef;
    gtext_css_anim_list_at(list, i, &ef);
    uint32_t kf_context = 0;
    const GTEXT_CSS_Keyframes * kf = gtext_css_atrule_set_keyframes_in(kfs, ef.name.data, ef.name.length, &kf_context);
    if (!kf || (!ef.timeline_auto && ef.timeline_kind != GTEXT_CSS_ANIM_TIMELINE_NONE && !an->progress)) {
      continue;   /* an effect on a progress-based timeline needs the caller's measure of it */
    }
    /* "After successfully setting the effect of a CSSAnimation to null or some AnimationEffect other than the original KeyframeEffect ... any change to matching @keyframes rules will not be reflected": the
       effect of the list at this place is script's now, and comes with the script effects, in this place */
    bool replaced = false;
    for (size_t r = 0; r < nscript; r++) {
      replaced = replaced || (script[r].css_class == 2 && !script[r].css_foreign && script[r].css_index == ef.index);
    }
    if (replaced) {
      continue;
    }
    double ms = 0;
    bool known = false;
    placer pl;
    memset(&pl, 0, sizeof pl);
    if (ef.timeline_kind == GTEXT_CSS_ANIM_TIMELINE_NONE) {
      /* CSS Animations 2, `animation-timeline: none`: the animation has no timeline, so its current time is held, and it is held at zero (css/scroll-animations/animation-timeline-none.html: "Animation
       * with animation-timeline:none holds current time at zero", both of the effect's keyframes at time 0 apply: a width of the `from` keyframe) */
      ms = 0;
      known = true;
    }
    else if (!ef.timeline_auto) {
      /* Scroll-driven Animations 1 and Web Animations 2: an effect on a progress-based timeline plays over its attachment range, its delays and its duration proportions of the range
       * (normalized timing), and its time is the timeline's less the start of the range; both are the caller's measure */
      GTEXT_CSS_Anim_Progress pg;
      memset(&pg, 0, sizeof pg);
      st = an->progress(an->user, element, options->pseudo, &ef, &pg);
      if (st != GTEXT_CSS_OK) {
        break;
      }
      const double range = pg.range_length;
      ms = pg.time;
      known = pg.known;
      placer_make(&pl, &ef, &pg);
      if (known) {
        GTEXT_Anim_Effect_Timing spec = gtext_anim_timing_default(), norm;
        spec.delay = ef.delay_start_ms;
        spec.end_delay = ef.delay_end_ms;
        spec.duration_auto = ef.duration_auto;
        spec.duration = ef.duration_ms;
        spec.iterations = ef.infinite ? infinite_count() : ef.iteration_count;
        if (gtext_anim_timing_normalize(&spec, range, &norm) != GTEXT_ANIM_OK) {
          known = false;
        }
        else {
          ef.delay_start_ms = norm.delay;
          ef.delay_end_ms = norm.end_delay;
          ef.duration_ms = norm.duration;
          ef.duration_auto = false;
        }
      }
    }
    else if (an->current_time) {
      st = an->current_time(an->user, element, options->pseudo, &ef, &ms, &known);
      if (st != GTEXT_CSS_OK) {
        break;
      }
    }
    if (!known) {
      if (untimed) {
        untimed_args ua = {untimed};
        st = each_kf_property(&s, kf, untimed_fn, &ua);
      }
      continue;
    }
    entry * e = &s.entries[s.nentries];
    e->effect = ef;
    e->kf = kf;
    e->kf_context = kf_context;
    e->sort_class = 2;
    e->sort_index = 2 * ef.index + 1;
    gtext_css_anim_timing(&ef, ms, &e->timing);
    if (!e->timing.in_effect) {
      continue;
    }
    st = build_groups(&s, e, kf, &pl, true);
    s.nentries++;
    if (st != GTEXT_CSS_OK) {
      break;
    }
  }
  /* the script effects, in composite order above those: each is in effect, and has its keyframes, easings and composite operations from the effect */
  for (size_t i = 0; i < nscript && st == GTEXT_CSS_OK; i++) {
    const GTEXT_CSS_Script_Effect * se = &script[i];
    entry * e = &s.entries[s.nentries++];
    e->script = true;
    e->sort_class = se->css_class == 1 ? 1 : (se->css_class == 2 ? 2 : 3);
    /* a transition's place among the transitions; an animation's in the list, or for one of another owner the place between the list's effects its owner sorts at */
    e->sort_index = se->css_class == 1 ? se->css_index : 0;
    if (se->css_class == 2) {
      e->sort_index = se->css_index == (size_t)-1 ? (size_t)-1 : (se->css_foreign ? 2 * se->css_index : 2 * se->css_index + 1);
      e->sort_order = se->css_order;
    }
    e->own_kf.frames = se->frames;
    e->own_kf.frame_count = se->frame_count;
    e->kf = &e->own_kf;
    e->effect.composite = se->composite;
    e->effect.easing = s.linear;
    e->timing.phase = GTEXT_CSS_ANIM_PHASE_ACTIVE;
    e->timing.in_effect = true;
    e->timing.progress = se->progress;
    e->timing.before_flag = se->before_flag;
    e->iteration_accumulate = se->iteration_accumulate;
    e->current_iteration = se->current_iteration;
  }
  /* the properties of all the effects, in the order they are first met */
  for (size_t i = 0; i < s.nentries && st == GTEXT_CSS_OK; i++) {
    st = each_kf_property(&s, s.entries[i].kf, collect_fn, NULL);
  }
  for (size_t i = 0; i < s.nentries && st == GTEXT_CSS_OK; i++) {
    entry * e = &s.entries[i];
    st = entry_prepare(&s, e, e->script ? &script[i - (s.nentries - nscript)] : NULL);
  }
  /* "the effect stack": by the animation class, then by the place in the list; the entries are in the order of the list, and then of the script effects, which a stable sort keeps among equals */
  if (st == GTEXT_CSS_OK && s.nentries) {
    s.ord = gtext_allocator_malloc(&s.al, s.nentries * sizeof *s.ord);
    if (!s.ord) {
      st = GTEXT_CSS_E_OOM;
    }
    for (size_t i = 0; st == GTEXT_CSS_OK && i < s.nentries; i++) {
      size_t j = i;
      const entry * a = &s.entries[i];
      while (j > 0 && (s.entries[s.ord[j - 1]].sort_class > a->sort_class ||
                 (s.entries[s.ord[j - 1]].sort_class == a->sort_class && (s.entries[s.ord[j - 1]].sort_index > a->sort_index ||
                     (s.entries[s.ord[j - 1]].sort_index == a->sort_index && s.entries[s.ord[j - 1]].sort_order > a->sort_order))))) {
        s.ord[j] = s.ord[j - 1];
        j--;
      }
      s.ord[j] = i;
    }
  }
  /* the stack of each property, in the order of the names: the last effect that has a value for it wins, composited over the ones before */
  if (st == GTEXT_CSS_OK && s.nkeys) {
    st = gtext_css_block_clone(base, &out_block);
  }
  size_t napplied = 0;
  for (size_t k = 0; k < s.nkeys && st == GTEXT_CSS_OK; k++) {
    const key * ky = &s.keys[k];
    if (important_in(base, ky)) {
      continue;
    }
    val under, cur;
    bool present = false;
    st = val_of_style(&s, s.base_style, ky, &under, &present);
    if (st == GTEXT_CSS_OK && an && an->size >= offsetof(GTEXT_CSS_Style_Animation, underlying) + sizeof an->underlying && an->underlying) {
      /* the caller's underlying value, for a style that stands for another moment's base (the before-change style of a style change event) */
      const char * ut = NULL;
      size_t ul = 0;
      st = an->underlying(an->user, element, options->pseudo, ky->id, ky->id ? NULL : ky->name, ky->id ? 0 : ky->name_length, &ut, &ul);
      if (st == GTEXT_CSS_OK && ut) {
        val_free(&s.al, &under);
        st = val_of_text(&s, ky, ut, ul, &under);
        present = st == GTEXT_CSS_OK && (val_root(&under) || !ky->id);
      }
    }
    if (st != GTEXT_CSS_OK) {
      val_free(&s.al, &under);
      break;
    }
    if (!present && ky->id) {
      val_free(&s.al, &under);
      continue;
    }
    st = transition_underlying(&s, ky, &under);
    if (st != GTEXT_CSS_OK) {
      val_free(&s.al, &under);
      break;
    }
    bool any = false;
    memset(&cur, 0, sizeof cur);
    for (size_t i = 0; i < s.nentries && st == GTEXT_CSS_OK; i++) {
      val next;
      bool has = false;
      st = effect_value(&s, &s.entries[s.ord[i]], k, any ? &cur : &under, &next, &has);
      if (st == GTEXT_CSS_OK && has) {
        val_free(&s.al, &cur);
        cur = next;
        any = true;
      }
    }
    if (st == GTEXT_CSS_OK && any && cur.text && (ky->id || cur.length)) {
      GTEXT_CSS_Property_Outcome outcome = GTEXT_CSS_PROP_RESULT_UNKNOWN;
      const char * nm = ky->name;
      size_t nl = ky->name_length;
      GTEXT_CSS_Property_Info pi;
      if (ky->id) {
        gtext_css_registry_property_info(s.reg, ky->id, &pi);
        nm = pi.name;
        nl = pi.name_length;
      }
      st = gtext_css_block_remove(out_block, ky->id, ky->id ? NULL : ky->name, ky->id ? 0 : ky->name_length, NULL);
      if (st == GTEXT_CSS_OK) {
        st = add_declaration(&s, out_block, nm, nl, cur.text, cur.length, &outcome);
      }
      if (st == GTEXT_CSS_OK && outcome != GTEXT_CSS_PROP_RESULT_VALID && outcome != GTEXT_CSS_PROP_RESULT_WIDE && ky->id) {
        /* the number is outside the range of its property: a calculation clamps it as the property says */
        size_t wl = 0;
        char * wrapped = clamp_wrapped(&s, nm, nl, cur.text, cur.length, &wl);
        if (!wrapped) {
          st = GTEXT_CSS_E_OOM;
        }
        else {
          st = add_declaration(&s, out_block, nm, nl, wrapped, wl, &outcome);
          gtext_allocator_free(&s.al, wrapped);
        }
      }
      if (st == GTEXT_CSS_OK && applied_out) {
        st = applied_add(&s, applied_out, ky, &under);
      }
      napplied++;
    }
    val_free(&s.al, &under);
    val_free(&s.al, &cur);
  }
  if (st == GTEXT_CSS_OK && napplied) {
    *animated = out_block;
    out_block = NULL;
  }
  gtext_css_block_free(out_block);
  gtext_css_anim_list_free(list);
  sampler_free(&s);
  return st;
}


/* ---- transitions ---------------------------------------------------------------------------------------------------------------------------------- */

bool css_property_is_discrete(const GTEXT_CSS_Registry * registry, GTEXT_CSS_Property_Id id, bool * animatable_out) {
  GTEXT_CSS_Property_Info pi;
  if (!gtext_css_registry_property_info(registry, id, &pi)) {
    *animatable_out = false;
    return true;
  }
  *animatable_out = pi.animation != GTEXT_CSS_ANIM_NOT_ANIMATABLE;
  return pi.animation == GTEXT_CSS_ANIM_DISCRETE || pi.animation == GTEXT_CSS_ANIM_NOT_ANIMATABLE;
}

GTEXT_CSS_Status css_blend_values_text(const GTEXT_CSS_Compute_Context * cc, const GTEXT_CSS_Computed_Style * color_style, GTEXT_CSS_Property_Id id, const char * a, size_t an, const char * b,
    size_t bn, double p, const GTEXT_Allocator * alloc, char ** text, size_t * length, bool * discrete) {
  return css_blend_key_text(cc, color_style, id, NULL, 0, a, an, b, bn, p, alloc, text, length, discrete);
}

GTEXT_CSS_Status css_blend_key_text(const GTEXT_CSS_Compute_Context * cc, const GTEXT_CSS_Computed_Style * color_style, GTEXT_CSS_Property_Id id, const char * name, size_t name_length,
    const char * a, size_t an, const char * b, size_t bn, double p, const GTEXT_Allocator * alloc, char ** text, size_t * length, bool * discrete) {
  sampler s;
  memset(&s, 0, sizeof s);
  s.cc = cc;
  s.reg = gtext_css_compute_context_registry(cc);
  s.al = alloc ? *alloc : cc->alloc;
  s.base_style = (GTEXT_CSS_Computed_Style *)(uintptr_t)color_style;
  key k;
  memset(&k, 0, sizeof k);
  k.id = id;
  k.name = (char *)(uintptr_t)name;   /* (read, never written or freed: the key of a blend is not the sampler's) */
  k.name_length = name_length;
  val va, vb;
  GTEXT_CSS_Status st = val_of_text(&s, &k, a, an, &va);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  st = val_of_text(&s, &k, b, bn, &vb);
  if (st != GTEXT_CSS_OK) {
    val_free(&s.al, &va);
    return st;
  }
  st = prepare_pair(&s, &k, &va, &vb);
  *text = NULL;
  *length = 0;
  *discrete = false;
  if (st == GTEXT_CSS_OK) {
    const GTEXT_CSS_Value * ra = val_root(&va);
    const GTEXT_CSS_Value * rb = val_root(&vb);
    if (ra && rb) {
      st = font_palette(s.reg, &k) ? css_interp_palette(&s.al, CSS_BLEND_LERP, ra, rb, p, text, length, discrete)
         : repeatable_list(s.reg, &k) ? css_interp_repeatable(&s.al, CSS_BLEND_LERP, ra, rb, p, current_color(&s), text, length, discrete)
                                      : track_list(s.reg, &k) ? css_interp_tracks(&s.al, CSS_BLEND_LERP, ra, rb, p, current_color(&s), text, length, discrete)
                                      : (pair_computed(s.reg, &k) ? css_interp_pair : css_interp_text)(&s.al, CSS_BLEND_LERP, ra, rb, display_progress(s.reg, &k, CSS_BLEND_LERP, ra, rb, p), current_color(&s), text, length, discrete);
    }
    else {
      /* a text that is no typed value of the property (the guaranteed-invalid value, a value that does not parse): discrete */
      const val * pick = p < 0.5 ? &va : &vb;
      *discrete = true;
      *length = pick->text ? pick->length : 0;
      *text = gtext_allocator_malloc(&s.al, *length + 1);
      if (!*text) {
        st = GTEXT_CSS_E_OOM;
      }
      else {
        if (*length) {
          memcpy(*text, pick->text, *length);
        }
        (*text)[*length] = '\0';
      }
    }
  }
  val_free(&s.al, &va);
  val_free(&s.al, &vb);
  return st;
}

GTEXT_CSS_Status css_easing_from_text(const GTEXT_CSS_Registry * registry, const GTEXT_Allocator * alloc, const char * text, size_t length, GTEXT_CSS_Easing ** out) {
  *out = NULL;
  GTEXT_CSS_Property_Value pv;
  GTEXT_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = alloc;
  GTEXT_CSS_Status st = gtext_css_parse_property_text(registry, "transition-timing-function", 26, text, length, &po, &pv);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  const GTEXT_CSS_Value * root = pv.outcome == GTEXT_CSS_PROP_RESULT_VALID && pv.set ? gtext_css_value_set_root(pv.set) : NULL;
  if (root && root->kind == GTEXT_CSS_VAL_LIST && root->separator == GTEXT_CSS_SEP_COMMA && root->child_count) {
    root = &root->children[0];   /* `transition-timing-function` is a list: the item is the easing function */
  }
  st = GTEXT_CSS_E_INVALID;
  if (root) {
    bool valid = false;
    st = gtext_css_easing_from_value(root, alloc, &valid, out);
    if (st == GTEXT_CSS_OK && !valid) {
      gtext_css_easing_free(*out);
      *out = NULL;
      st = GTEXT_CSS_E_INVALID;
    }
  }
  gtext_css_property_value_free(&pv);
  return st;
}

GTEXT_CSS_Status css_transition_sample(const GTEXT_CSS_Compute_Context * cc, const GTEXT_CSS_Style_Options * options, GTEXT_CSS_Element_Handle element, const GTEXT_CSS_Computed_Style * parent,
    const GTEXT_CSS_Declaration_Block * base, const css_anim_untimed * applied, GTEXT_CSS_Declaration_Block ** transitioned, GTEXT_CSS_Compute_Result * failure) {
  *transitioned = NULL;
  const GTEXT_CSS_Style_Transitions * tr = options->transitions;
  const size_t n = tr && tr->set ? gtext_css_transition_set_running_count(tr->set) : 0;
  if (!n) {
    return GTEXT_CSS_OK;
  }
  sampler s;
  memset(&s, 0, sizeof s);
  s.cc = cc;
  s.reg = gtext_css_compute_context_registry(cc);
  s.al = cc->alloc;
  s.options = options;
  s.element = element;
  s.parent = parent;
  s.base = base;
  s.asked_pseudo = asked_pseudo(options->pseudo);
  s.failure = failure;
  GTEXT_CSS_Declaration_Block * out_block = NULL;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  size_t done = 0;
  for (size_t i = 0; i < n && st == GTEXT_CSS_OK; i++) {
    GTEXT_CSS_Transition_Info t;
    if (!gtext_css_transition_set_running_at(tr->set, i, &t)) {
      continue;
    }
    /* "When a property on an element is undergoing a transition (that is, when or after the transition has started and before the end time of the transition) the transition adds a style
       called the current value to the cascade", and "if and only if that property is not currently undergoing a CSS Animation on the same element" */
    const bool custom = t.property == 0;
    /* "before the end time of the transition": at the time of its own Animation when one holds it, and not at all when that Animation is idle (script cancelled it: it has no effect) */
    if (!gtext_css_transition_set_in_effect_at(tr->set, i, tr->time_ms) || (!custom && !animatable(&s, t.property))) {
      continue;
    }
    bool animated_here = false;
    for (size_t k = 0; applied && !custom && k < applied->nids; k++) {
      animated_here = animated_here || applied->ids[k] == t.property;
    }
    for (size_t k = 0; applied && custom && k < applied->nnames; k++) {
      animated_here = animated_here || (applied->name_lengths[k] == t.custom_name.length && memcmp(applied->names[k], t.custom_name.data, t.custom_name.length) == 0);
    }
    if (animated_here) {
      continue;
    }
    if (!s.base_style) {
      st = compute_block(&s, base, &s.base_style);
      if (st != GTEXT_CSS_OK) {
        break;
      }
    }
    char * text = NULL;
    size_t len = 0;
    st = gtext_css_transition_current_value(cc, s.base_style, tr->set, i, tr->time_ms, &s.al, &text, &len);
    if (st != GTEXT_CSS_OK) {
      break;
    }
    if (!out_block) {
      st = gtext_css_block_clone(base, &out_block);
    }
    GTEXT_CSS_Property_Info pi;
    memset(&pi, 0, sizeof pi);
    if (custom) {
      pi.name = t.custom_name.data;
      pi.name_length = t.custom_name.length;
    }
    else if (st == GTEXT_CSS_OK && !gtext_css_registry_property_info(s.reg, t.property, &pi)) {
      st = GTEXT_CSS_E_INVALID;
    }
    if (st == GTEXT_CSS_OK) {
      st = gtext_css_block_remove(out_block, t.property, custom ? pi.name : NULL, custom ? pi.name_length : 0, NULL);
    }
    GTEXT_CSS_Property_Outcome outcome = GTEXT_CSS_PROP_RESULT_UNKNOWN;
    if (st == GTEXT_CSS_OK) {
      st = add_declaration(&s, out_block, pi.name, pi.name_length, text, len, &outcome);
      if (st == GTEXT_CSS_OK && custom && (outcome == GTEXT_CSS_PROP_RESULT_VALID || outcome == GTEXT_CSS_PROP_RESULT_PENDING) && gtext_css_transition_current_tainted(tr->set, i, tr->time_ms)) {
        /* a transition from or to an attr()-tainted value: the current value is made from it, so it is tainted as a whole (a url made of it is invalid at computed-value time) */
        css_block_mark_last_tainted(out_block);
      }
    }
    if (st == GTEXT_CSS_OK && !custom && outcome != GTEXT_CSS_PROP_RESULT_VALID && outcome != GTEXT_CSS_PROP_RESULT_WIDE) {
      /* the number is outside the range of its property (an easing that overshoots): a calculation clamps it as the property says */
      size_t wl = 0;
      char * wrapped = clamp_wrapped(&s, pi.name, pi.name_length, text, len, &wl);
      if (!wrapped) {
        st = GTEXT_CSS_E_OOM;
      }
      else {
        st = add_declaration(&s, out_block, pi.name, pi.name_length, wrapped, wl, &outcome);
        gtext_allocator_free(&s.al, wrapped);
      }
    }
    GTEXT_CSS_Serialize_Options so;
    memset(&so, 0, sizeof so);
    so.allocator = &s.al;
    gtext_css_serialize_buffer_free(&so, text);
    done++;
  }
  if (s.base_style) {
    gtext_css_computed_free(s.base_style);
  }
  if (st == GTEXT_CSS_OK && done) {
    *transitioned = out_block;
    out_block = NULL;
  }
  gtext_css_block_free(out_block);
  return st;
}
