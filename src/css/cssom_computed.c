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
 * `getComputedStyle()` (css_cssom_computed.h): the computed declaration, the document's session, the style cache.
 *
 * **The declaration is a block of resolved values.** A computed declaration is an ordinary `GTEXT_CSSOM_Decl` whose block is made again, whole, whenever a read finds the pair
 * (generation, tree version) moved: `length`, `item`, `getPropertyValue`, `getPropertyPriority` and the typed value are the code every owner uses, over a block that
 * cssom_resolved.c made. Nothing is added to the read path but the validation at its start.
 *
 * **The chain.** The style of an element is computed from the style of its inheritance parent. A read walks up from the element until it meets a cached style (or the root),
 * then computes down, caching each, so that n reads over a chain of depth d cost d computes the first time and none after (`computed_computes`). The cache is dropped whole when
 * the pair moves, so no entry ever answers for a state it was not made in; it is bounded (`max_cached_styles`), the entry cached first going first, so that what it holds is
 * a function of the sequence of reads and never of a clock, and the answer never depends on it.
 */

#include <stdio.h>
#include <string.h>

#include <ghoti.io/text/css/css_container.h>
#include <ghoti.io/text/animation/css_animations.h>
#include "css_anim_internal.h"
#include "css_compute_internal.h"
#include "css_match_internal.h"
#include "css_readings.h"
#include "css_internal.h"
#include "cssom_computed_internal.h"
#include "cssom_doc_internal.h"

#define DEFAULT_MAX_CACHED_STYLES 65536u
#define MAX_CHAIN 100000u

/* ---- the session ---------------------------------------------------------------------------------------------------------------------------------- */

css_cmps * css_cmps_get(css_core * core) {
  if (!core->cs) {
    core->cs = gtext_allocator_calloc(&core->alloc, 1, sizeof(css_cmps));
  }
  return core->cs;
}

static size_t max_cached(const css_core * core) {
  return core->config.max_cached_styles ? core->config.max_cached_styles : DEFAULT_MAX_CACHED_STYLES;
}

static size_t hash_element(const void * p) {
  uint64_t x = (uint64_t)(uintptr_t)p;
  x ^= x >> 33;
  x *= 0xff51afd7ed558ccdULL;
  x ^= x >> 33;
  return (size_t)x;
}

static css_rec * rec_find(const css_cmps * cs, const void * element) {
  if (!cs->nbuckets) {
    return NULL;
  }
  for (css_rec * r = cs->buckets[hash_element(element) & (cs->nbuckets - 1)]; r; r = r->hnext) {
    if (r->element == element) {
      return r;
    }
  }
  return NULL;
}

static void rec_grow(css_core * core, css_cmps * cs) {
  const size_t cap = cs->nbuckets ? cs->nbuckets * 2 : 64;
  css_rec ** fresh = gtext_allocator_calloc(&core->alloc, cap, sizeof *fresh);
  if (!fresh) {
    return;   /* the chains just stay longer */
  }
  for (size_t i = 0; i < cs->nbuckets; i++) {
    css_rec * r = cs->buckets[i];
    while (r) {
      css_rec * next = r->hnext;
      const size_t at = hash_element(r->element) & (cap - 1);
      r->hnext = fresh[at];
      fresh[at] = r;
      r = next;
    }
  }
  gtext_allocator_free(&core->alloc, cs->buckets);
  cs->buckets = fresh;
  cs->nbuckets = cap;
}

/// The record of an element, made if there is none; NULL on memory.
static css_rec * rec_get(css_core * core, css_cmps * cs, const void * element) {
  css_rec * r = rec_find(cs, element);
  if (r) {
    return r;
  }
  if (cs->nrecs >= cs->nbuckets * 2) {
    rec_grow(core, cs);
  }
  if (!cs->nbuckets) {
    return NULL;
  }
  r = gtext_allocator_calloc(&core->alloc, 1, sizeof *r);
  if (!r) {
    return NULL;
  }
  r->element = element;
  const size_t at = hash_element(element) & (cs->nbuckets - 1);
  r->hnext = cs->buckets[at];
  cs->buckets[at] = r;
  cs->nrecs++;
  return r;
}

static void rec_unlink_free(css_core * core, css_cmps * cs, css_rec * r) {
  css_rec ** pp = &cs->buckets[hash_element(r->element) & (cs->nbuckets - 1)];
  while (*pp && *pp != r) {
    pp = &(*pp)->hnext;
  }
  if (*pp) {
    *pp = r->hnext;
  }
  cs->nrecs--;
  gtext_allocator_free(&core->alloc, r);
}

static void rec_maybe_free(css_core * core, css_cmps * cs, css_rec * r) {
  if (!r->style && !r->decls) {
    rec_unlink_free(core, cs, r);
  }
}

static void fifo_remove(css_cmps * cs, css_rec * r) {
  if (!r->in_fifo) {
    return;
  }
  if (r->fprev) {
    r->fprev->fnext = r->fnext;
  }
  else {
    cs->fifo_head = r->fnext;
  }
  if (r->fnext) {
    r->fnext->fprev = r->fprev;
  }
  else {
    cs->fifo_tail = r->fprev;
  }
  r->fprev = r->fnext = NULL;
  r->in_fifo = false;
}

static void rec_drop_style(css_cmps * cs, css_rec * r) {
  if (r->style) {
    gtext_css_computed_free(r->style);
    r->style = NULL;
    cs->nstyles--;
  }
  fifo_remove(cs, r);
}

/// Cache a style for an element (one count taken); the oldest entries go past the bound.
static void cache_put(css_core * core, css_cmps * cs, const void * element, GTEXT_CSS_Computed_Style * style) {
  css_rec * r = rec_get(core, cs, element);
  if (!r) {
    return;   /* not cached: the answer does not depend on it */
  }
  rec_drop_style(cs, r);
  r->style = gtext_css_computed_retain(style);
  cs->nstyles++;
  r->in_fifo = true;
  r->fprev = cs->fifo_tail;
  r->fnext = NULL;
  if (cs->fifo_tail) {
    cs->fifo_tail->fnext = r;
  }
  else {
    cs->fifo_head = r;
  }
  cs->fifo_tail = r;
  while (cs->nstyles > max_cached(core) && cs->fifo_head) {
    css_rec * old = cs->fifo_head;
    rec_drop_style(cs, old);
    core->counters.computed_cache_evictions++;
    if (old != r) {
      rec_maybe_free(core, cs, old);
    }
    else {
      break;   /* a bound of one: the entry just made stays only until the next */
    }
  }
}

static void cache_clear(css_core * core, css_cmps * cs) {
  while (cs->fifo_head) {
    css_rec * r = cs->fifo_head;
    rec_drop_style(cs, r);
    rec_maybe_free(core, cs, r);
  }
}

size_t css_computed_cached_styles(const css_core * core) {
  return core->cs ? core->cs->nstyles : 0;
}

/* ---- the registry of computed declarations -------------------------------------------------------------------------------------------------------- */

static void chain_link(css_core * core, css_cmps * cs, GTEXT_CSSOM_Decl * d, css_rec * rec) {
  css_comp * c = d->comp;
  c->rec = rec;
  c->rec_prev = NULL;
  c->rec_next = rec->decls;
  if (rec->decls) {
    rec->decls->comp->rec_prev = d;
  }
  rec->decls = d;
  c->all_prev = NULL;
  c->all_next = cs->all_head;
  if (cs->all_head) {
    cs->all_head->comp->all_prev = d;
  }
  cs->all_head = d;
  (void)core;
}

static void all_unlink(css_cmps * cs, GTEXT_CSSOM_Decl * d) {
  css_comp * c = d->comp;
  if (c->all_prev) {
    c->all_prev->comp->all_next = c->all_next;
  }
  else if (cs->all_head == d) {
    cs->all_head = c->all_next;
  }
  if (c->all_next) {
    c->all_next->comp->all_prev = c->all_prev;
  }
  c->all_prev = c->all_next = NULL;
}

static void rec_unchain(css_core * core, css_cmps * cs, GTEXT_CSSOM_Decl * d) {
  css_comp * c = d->comp;
  css_rec * rec = c->rec;
  if (!rec) {
    return;
  }
  if (c->rec_prev) {
    c->rec_prev->comp->rec_next = c->rec_next;
  }
  else {
    rec->decls = c->rec_next;
  }
  if (c->rec_next) {
    c->rec_next->comp->rec_prev = c->rec_prev;
  }
  c->rec_prev = c->rec_next = NULL;
  c->rec = NULL;
  rec_maybe_free(core, cs, rec);
}

/// Freeze a declaration: it keeps the declarations it has and reads nothing more.
static void comp_detach(css_core * core, css_cmps * cs, GTEXT_CSSOM_Decl * d) {
  css_comp * c = d->comp;
  c->detached = true;
  rec_unchain(core, cs, d);
}

void css_computed_forget(GTEXT_CSSOM_Decl * d) {
  css_comp * c = d->comp;
  if (!c) {
    return;
  }
  css_core * core = d->obj.core;
  css_cmps * cs = core->cs;
  if (cs) {
    rec_unchain(core, cs, d);
    all_unlink(cs, d);
  }
  gtext_css_selector_list_free(c->pseudo);
  gtext_allocator_free(&core->alloc, c->origins);
  gtext_allocator_free(&core->alloc, c->untimed_custom);
  gtext_allocator_free(&core->alloc, c->position);
  gtext_allocator_free(&core->alloc, c);
  d->comp = NULL;
}

static void release_now(css_core * core, css_cmps * cs, const void * element) {
  css_rec * r = rec_find(cs, element);
  if (!r) {
    return;
  }
  rec_drop_style(cs, r);
  while (r->decls) {
    GTEXT_CSSOM_Decl * d = r->decls;
    css_comp * c = d->comp;
    c->detached = true;
    /* unchain without freeing the record while it is walked */
    r->decls = c->rec_next;
    if (c->rec_next) {
      c->rec_next->comp->rec_prev = NULL;
    }
    c->rec_prev = c->rec_next = NULL;
    c->rec = NULL;
  }
  rec_maybe_free(core, cs, r);
}

void css_computed_element_released(css_core * core, const void * element) {
  css_cmps * cs = core->cs;
  if (!cs) {
    return;
  }
  if (core->computing == 0) {
    release_now(core, cs, element);
    return;
  }
  /* a callback of a read: the read holds its place in the records and the cache, and a style it makes after this call would be cached for the old element. It goes when the
     outermost read ends */
  if (cs->nreleased == cs->released_cap) {
    const size_t grown = cs->released_cap ? cs->released_cap * 2 : 8;
    const void ** bigger = gtext_allocator_realloc(&core->alloc, (void *)cs->released, grown * sizeof *bigger);
    if (!bigger) {
      cs->released_lost = true;
      return;
    }
    cs->released = bigger;
    cs->released_cap = grown;
  }
  cs->released[cs->nreleased++] = element;
}

/// The outermost read ended: the releases made during it take effect.
static void flush_released(css_core * core, css_cmps * cs) {
  if (cs->released_lost) {
    /* an element could not be written down: which records to drop is not known, so all of them go (every declaration is frozen, as at the release of the document) */
    cs->released_lost = false;
    cs->nreleased = 0;
    css_computed_teardown(core);
    return;
  }
  for (size_t i = 0; i < cs->nreleased; i++) {
    release_now(core, cs, cs->released[i]);
  }
  cs->nreleased = 0;
}

static void session_free_contexts(css_cmps * cs) {
  gtext_css_selector_match_context_free(cs->match);
  cs->match = NULL;
  if (cs->call_init) {
    gtext_css_condition_call_free(&cs->call);
    cs->call_init = false;
  }
  cs->pair_valid = false;
}

void css_computed_teardown(css_core * core) {
  css_cmps * cs = core->cs;
  if (!cs) {
    return;
  }
  cs->nreleased = 0;
  cs->released_lost = false;
  cache_clear(core, cs);
  while (cs->all_head) {
    GTEXT_CSSOM_Decl * d = cs->all_head;
    all_unlink(cs, d);
    comp_detach(core, cs, d);
  }
  session_free_contexts(cs);
  gtext_css_compute_context_free(cs->own);
  cs->own = NULL;
  cs->own_exported = false;
  cs->ctx = NULL;
}

void css_computed_teardown_soon(css_core * core) {
  if (core->computing > 0) {
    /* a callback of the caller's tree or layout released the handle in the middle of a read: the read goes on with the contexts and the cache it holds */
    core->computed_teardown_pending = true;
    return;
  }
  css_computed_teardown(core);
}

void css_computed_free(css_core * core) {
  css_cmps * cs = core->cs;
  if (!cs) {
    return;
  }
  css_computed_teardown(core);
  for (size_t i = 0; i < cs->nretired; i++) {
    gtext_css_compute_context_free(cs->retired[i].ctx);
    gtext_css_at_property_set_free(cs->retired[i].props);
    gtext_css_function_set_free(cs->retired[i].fns);
  }
  gtext_allocator_free(&core->alloc, cs->retired);
  gtext_allocator_free(&core->alloc, (void *)cs->released);
  gtext_allocator_free(&core->alloc, cs->buckets);
  gtext_allocator_free(&core->alloc, cs);
  core->cs = NULL;
}

GTEXT_CSS_Status gtext_cssom_document_set_compute_context(GTEXT_CSSOM_Document * document, const GTEXT_CSS_Compute_Context * context) {
  if (!document) {
    return GTEXT_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  if (core->computing > 0 || core->in_callback || core->in_finalizer) {
    return GTEXT_CSS_E_REENTRANT;   /* the read that is running holds the contexts this would free */
  }
  core->config.compute_context = context;
  css_cmps * cs = core->cs;
  if (!cs) {
    return GTEXT_CSS_OK;
  }
  /* every cached style belongs to the context that made it; the values a declaration holds are counted values and outlive it */
  cache_clear(core, cs);
  for (GTEXT_CSSOM_Decl * d = cs->all_head; d; d = d->comp->all_next) {
    d->comp->valid = false;
  }
  session_free_contexts(cs);
  gtext_css_compute_context_free(cs->own);
  cs->own = NULL;
  cs->own_exported = false;
  cs->ctx = NULL;
  cs->cepoch++;
  return GTEXT_CSS_OK;
}

void css_computed_properties_changed(css_core * core, GTEXT_CSS_At_Property_Set * props, GTEXT_CSS_Function_Set * fns) {
  GTEXT_CSS_At_Property_Set * old = core->props == props ? NULL : core->props;
  GTEXT_CSS_Function_Set * old_fns = core->fns == fns ? NULL : core->fns;
  core->props = props;
  core->fns = fns;
  css_cmps * cs = core->cs;
  if (!cs || core->config.compute_context) {
    /* no context of the document's own has been made, or the caller's is in use and keeps its own registrations: nothing was computed with the old set */
    gtext_css_at_property_set_free(old);
    gtext_css_function_set_free(old_fns);
    return;
  }
  /* every cached style belongs to the context that made it, and a computed declaration read before holds values computed with the old registrations */
  cache_clear(core, cs);
  for (GTEXT_CSSOM_Decl * d = cs->all_head; d; d = d->comp->all_next) {
    d->comp->valid = false;
  }
  session_free_contexts(cs);
  if (cs->own) {
    core->counters.property_context_rebuilds++;
    if (cs->own_exported && cs->nretired < cs->retired_cap) {
      /* a conditions object may hold the context (gtext_cssom_document_container_interface()): it stays valid, with the registrations it borrows, until the document goes; the room was
         reserved when it was handed out */
      cs->retired[cs->nretired].ctx = cs->own;
      cs->retired[cs->nretired].props = old;
      cs->retired[cs->nretired].fns = old_fns;
      cs->nretired++;
      old = NULL;
      old_fns = NULL;
    }
    else {
      gtext_css_compute_context_free(cs->own);
    }
  }
  gtext_css_at_property_set_free(old);
  gtext_css_function_set_free(old_fns);
  cs->own = NULL;
  cs->own_exported = false;
  cs->ctx = NULL;
  cs->cepoch++;
}

/* ---- the failure note ------------------------------------------------------------------------------------------------------------------------------ */

void css_computed_note_failure(css_core * core, GTEXT_CSS_Status status, const char * callback, size_t callback_length, GTEXT_CSS_Property_Id property) {
  css_cmps * cs = core->cs;
  if (!cs) {
    return;
  }
  cs->failure.status = status;
  cs->failure.property = property;
  size_t n = callback ? callback_length : 0;
  if (n >= sizeof cs->failure.callback) {
    n = sizeof cs->failure.callback - 1;
  }
  if (n) {
    memcpy(cs->failure.callback, callback, n);
  }
  cs->failure.callback[n] = '\0';
}

GTEXT_CSS_Status gtext_cssom_computed_failure(const GTEXT_CSSOM_Document * document, GTEXT_CSSOM_Computed_Failure * out) {
  if (!document || !out) {
    return GTEXT_CSS_E_INVALID;
  }
  memset(out, 0, sizeof *out);
  const css_core * core = css_document_core((GTEXT_CSSOM_Document *)(uintptr_t)document);
  if (core->cs) {
    *out = core->cs->failure;
  }
  return GTEXT_CSS_OK;
}

/* ---- computing ---------------------------------------------------------------------------------------------------------------------------------------- */

static GTEXT_CSS_Tristate environment_condition(void * user, GTEXT_CSS_Condition_Kind kind, const GTEXT_CSS_String * text, GTEXT_CSS_Element_Handle element) {
  (void)element;
  const css_core * core = user;
  return gtext_css_conditions_condition(core->conditions, kind, text);
}

/// The same for the conditional rules of a function body, which can ask for the element the function is called on (the container kinds), with the document's call context (the memo of one
/// snapshot of the tree), and which fail naming the callback they need.
static GTEXT_CSS_Status environment_condition_status(void * user, GTEXT_CSS_Condition_Kind kind, const GTEXT_CSS_String * text, GTEXT_CSS_Element_Handle element, GTEXT_CSS_Tristate * answer,
    const char ** detail) {
  css_core * core = user;
  return gtext_css_conditions_condition_element(core->conditions, kind, text, element, core->cs ? &core->cs->call : NULL, answer, detail);
}

/// The context in use: the caller's, or one the document makes from the registry, the default environment and the element interface.
static GTEXT_CSS_Status ensure_context(css_core * core, css_cmps * cs) {
  if (cs->ctx) {
    return GTEXT_CSS_OK;
  }
  if (core->config.compute_context) {
    cs->ctx = core->config.compute_context;
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Compute_Options co = gtext_css_compute_options_default();
  co.allocator = &core->alloc;
  co.elements = core->config.element_interface;
  /* the registrations of the document's `@property` rules (cssom_index.c keeps them current with the index; a read makes the index current before it asks for the context) */
  co.property_rules = core->props;
  co.function_rules = core->fns;
  /* the environment of a context the document makes answers `if(media())` and `if(supports())` with the conditions object the document evaluates with, as it is now
     (the document, not the object, is the `user`, so that an environment change that replaces the object is followed) */
  GTEXT_CSS_Environment env = gtext_css_environment_default();
  if (core->has_env) {
    env = core->env;   /* the consumer's: its callbacks are its own; the document answers the conditions only where it left none */
  }
  if (!env.condition && !env.user) {
    env.user = core;
    env.condition = environment_condition;
    env.condition_status = environment_condition_status;
  }
  GTEXT_CSS_Compute_Result res;
  memset(&res, 0, sizeof res);
  const GTEXT_CSS_Status st = gtext_css_compute_context_new(core->registry, &env, &co, &cs->own, &res);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  cs->ctx = cs->own;
  return GTEXT_CSS_OK;
}

/// The match context and the condition call of the tree as it is now.
static GTEXT_CSS_Status ensure_match(css_core * core, css_cmps * cs) {
  if (!cs->call_init) {
    gtext_css_condition_call_init(&cs->call);
    cs->call_init = true;
  }
  if (cs->match) {
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Element_Interface * iface = core->config.element_interface;
  if (!iface) {
    css_computed_note_failure(core, GTEXT_CSS_E_UNSUPPORTED, "element_interface", 17, 0);
    return GTEXT_CSS_E_UNSUPPORTED;
  }
  GTEXT_CSS_Selector_Match_Options mo = core->has_match ? core->match : gtext_css_selector_match_options_default();
  mo.allocator = &core->alloc;
  if (!core->has_match) {
    mo.quirks = core->config.quirks;
  }
  return gtext_css_selector_match_context_new(iface, &mo, &cs->match);
}

/// The version of the animation timeline the caller keeps (GTEXT_CSSOM_Layout_Interface::timeline_version), 0 when it keeps none. A caller that gives the time of animations and no version cannot
/// have a style kept across reads while the document has `@keyframes` to sample: the time could be anything, so `*cacheable` is cleared.
static uint64_t timeline_version(const css_core * core, bool * cacheable) {
  /* what script animations would give is a part of the same key */
  const uint64_t script = 0xD1B54A32D192ED03ull * core->script_version;
  if (!core->has_layout) {
    return script;
  }
  uint64_t v = script;
  if (core->layout.timeline_version) {
    v += core->layout.timeline_version(core->layout.user);
  }
  else if ((core->layout.animation_time || core->layout.animation_progress) && (css_core_has_keyframes(core) || core->script.effects)) {
    *cacheable = false;
  }
  /* the version of the transitions is a part of the same key; a layout that gives transitions and no version keeps no style across reads */
  if (core->layout.transition_version) {
    v += 0x9E3779B97F4A7C15ull * (core->layout.transition_version(core->layout.user) + 1);
  }
  else if (core->layout.transitions) {
    *cacheable = false;
  }
  return v;
}

/// The cache and the match context are for one state of the document and the tree: a read in another drops both.
static void sync_pair(css_core * core, css_cmps * cs, bool cacheable, uint64_t tree, uint64_t time) {
  const bool same = cs->pair_valid && cacheable && cs->pgen == core->generation && cs->ptree == tree && cs->pepoch == core->tree_epoch && cs->pcepoch == cs->cepoch && cs->ptime == time;
  if (same) {
    return;
  }
  cache_clear(core, cs);
  gtext_css_selector_match_context_free(cs->match);
  cs->match = NULL;
  if (cs->call_init) {
    gtext_css_condition_call_reset(&cs->call);
  }
  cs->pgen = core->generation;
  cs->ptree = tree;
  cs->pepoch = core->tree_epoch;
  cs->pcepoch = cs->cepoch;
  cs->ptime = time;
  cs->pair_valid = cacheable;
}

/// The time of an animation of the caller's layout, for the sampler of a style (css_style.h).
static GTEXT_CSS_Status animation_time(void * user, GTEXT_CSS_Element_Handle element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Anim_Effect * effect, double * time_ms, bool * known) {
  css_core * core = user;
  *known = false;
  if (!core->has_layout || !core->layout.animation_time) {
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Status st = core->layout.animation_time(core->layout.user, element, pseudo, effect, time_ms, known);
  if (st != GTEXT_CSS_OK) {
    *known = false;
    if (core->cs) {
      core->cs->anim_failed = true;
    }
  }
  return st;
}

static bool css_tracker_progress(struct GTEXT_CSSOM_Transition_Tracker * tracker, const void * element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Anim_Effect * effect, GTEXT_CSS_Anim_Progress * out);

/// The progress of an animation on a scroll or view timeline, for the sampler of a style (css_style.h): the Animation the tracker holds for the effect says (its time is the one the last frame left it at: "stale timelines"
/// of Scroll-driven Animations 1), and an effect the tracker holds nothing for is read from the caller's layout as it is now.
static GTEXT_CSS_Status animation_progress(void * user, GTEXT_CSS_Element_Handle element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Anim_Effect * effect, GTEXT_CSS_Anim_Progress * out) {
  css_core * core = user;
  memset(out, 0, sizeof *out);
  if (core->tracker && css_tracker_progress(core->tracker, element, pseudo, effect, out)) {
    return GTEXT_CSS_OK;
  }
  if (!core->has_layout || !core->layout.animation_progress) {
    return GTEXT_CSS_OK;
  }
  GTEXT_Anim_Timeline tl;
  memset(&tl, 0, sizeof tl);
  bool known = false;
  const GTEXT_CSS_Status st = core->layout.animation_progress(core->layout.user, element, pseudo, effect, &tl, &known);
  if (st != GTEXT_CSS_OK) {
    if (core->cs) {
      core->cs->anim_failed = true;
    }
    return st;
  }
  if (!known || (tl.kind != GTEXT_ANIM_TIMELINE_SCROLL && tl.kind != GTEXT_ANIM_TIMELINE_VIEW)) {
    return GTEXT_CSS_OK;
  }
  /* what an animation made for the effect would read at its first frame: it runs over its attachment range and is at the timeline's time less the start of the range */
  const GTEXT_Anim_Range_Offset a = {effect->range_start.normal, (GTEXT_Anim_Range_Name)effect->range_start.name, effect->range_start.percent, effect->range_start.px};
  const GTEXT_Anim_Range_Offset b = {effect->range_end.normal, (GTEXT_Anim_Range_Name)effect->range_end.name, effect->range_end.percent, effect->range_end.px};
  const GTEXT_Anim_Time t = gtext_anim_timeline_time(&tl);
  double rs, re;
  out->has_timeline = true;
  out->timeline = tl;
  if (t.resolved && gtext_anim_timeline_attachment_range(&tl, &a, &b, &rs, &re)) {
    out->known = true;
    out->range_length = re - rs;
    out->time = t.ms - rs;
  }
  return GTEXT_CSS_OK;
}

static void pseudo_key(const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Flow * flow, char * buf, size_t cap, const char ** key, size_t * length);

/// The key an effect's target, a pseudo-element being sampled and the owner of an animation are compared by (css_pseudo_target()): the pseudo-element as it serializes, without its colons ("before",
/// "scroll-button(up)", "view-transition-group(x)"), so that pseudo-elements of one name and different arguments are not one target. `*key` is the allocator's.
static GTEXT_CSS_Status effect_key(const GTEXT_CSS_Selector_List * l, const GTEXT_Allocator * allocator, char ** key, size_t * key_length) {
  *key = NULL;
  *key_length = 0;
  char * text = NULL;
  size_t n = 0;
  const GTEXT_CSS_Status st = gtext_css_selector_serialize_buffer(l, allocator, &text, &n);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  size_t skip = 0;
  while (skip < n && skip < 2 && text[skip] == ':') {
    skip++;
  }
  char * copy = gtext_allocator_malloc(allocator, n - skip + 1);
  if (copy) {
    memcpy(copy, text + skip, n - skip);
    copy[n - skip] = '\0';
  }
  gtext_css_selector_buffer_free(allocator, text);
  if (!copy) {
    return GTEXT_CSS_E_OOM;
  }
  *key = copy;
  *key_length = n - skip;
  return GTEXT_CSS_OK;
}

/// The keyframe effects of script animations of the element or pseudo-element, for the sampler of a style (css_style.h).
static GTEXT_CSS_Status script_effects(void * user, GTEXT_CSS_Element_Handle element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Script_Effect ** effects, size_t * count) {
  css_core * core = user;
  *effects = NULL;
  *count = 0;
  if (!core->script.effects) {
    return GTEXT_CSS_OK;
  }
  if (!pseudo) {
    return core->script.effects(core->script.user, element, "", 0, effects, count);
  }
  char * key = NULL;
  size_t kl = 0;
  GTEXT_CSS_Status st = effect_key(pseudo, &core->alloc, &key, &kl);
  if (st == GTEXT_CSS_OK) {
    st = core->script.effects(core->script.user, element, key, kl, effects, count);
  }
  gtext_allocator_free(&core->alloc, key);
  return st;
}

/// The `@keyframes` an animation name is looked up in, for the tree scope of the declaration that names it (css_style.h, GTEXT_CSS_Style_Animation::keyframes_in).
static const GTEXT_CSS_Atrule_Set * keyframes_in(void * user, uint32_t context) {
  return css_core_keyframes_for(user, context);
}

/// The underlying value of the property a before-change style is made for (css_core::before_change), for the sampler of that style (css_style.h).
static GTEXT_CSS_Status before_change_underlying(void * user, GTEXT_CSS_Element_Handle element, const GTEXT_CSS_Selector_List * pseudo, GTEXT_CSS_Property_Id property, const char * name,
    size_t name_length, const char ** text, size_t * length) {
  const css_core * core = user;
  const struct css_before_change_request * r = core->before_change;
  *text = NULL;
  *length = 0;
  if (r && r->element == element && r->pseudo == (pseudo != NULL) && r->id == property &&
      (property || (r->name_length == name_length && memcmp(r->name, name, name_length) == 0))) {
    *text = r->text;
    *length = r->length;
  }
  return GTEXT_CSS_OK;
}

/// The context of the tree scope the element is in: the scope registered for the handle its tree says (the document's, 0, for an element that is in no shadow tree).
static uint32_t element_tree_context(const css_core * core, const void * element) {
  const GTEXT_CSS_Element_Interface * iface = core->config.element_interface;
  GTEXT_CSS_Element_Handle host = NULL;
  const void * handle = NULL;
  if (!iface || gtext_css_element_get_containing_host(iface, (GTEXT_CSS_Element_Handle)element, &host, NULL) != GTEXT_CSS_OK || !host ||
      gtext_css_element_get_tree_scope(iface, (GTEXT_CSS_Element_Handle)element, &handle, NULL) != GTEXT_CSS_OK || !handle) {
    return 0;
  }
  for (size_t i = 0; i < core->nscopes; i++) {
    if (!core->scopes[i]->is_document && core->scopes[i]->handle == handle) {
      return core->scopes[i]->context;
    }
  }
  return 0;
}

static GTEXT_CSS_Status compute_one_hl(css_core * core, css_cmps * cs, const GTEXT_CSS_Rule_Index * index, const void * element, const GTEXT_CSS_Computed_Style * parent,
    const GTEXT_CSS_Selector_List * pseudo, bool highlight, const GTEXT_CSS_Computed_Style * highlight_parent, GTEXT_CSS_Computed_Style ** out) {
  GTEXT_CSS_Style_Options so = gtext_css_style_options_default();
  so.quirks = core->config.quirks;
  so.highlight = highlight;
  so.highlight_parent = highlight_parent;
  so.rules = index;
  so.match = cs->match;
  so.container_call = &cs->call;
  so.starting_style = core->starting_apply;
  so.tree_context = element_tree_context(core, element);
  GTEXT_CSS_Flow origin_flow;
  if (pseudo) {
    so.pseudo = pseudo;
    so.sources = 0;   /* the element's own style attribute and presentation attributes are not the pseudo-element's */
    /* `parent` is the originating element's style: its writing mode says which button of a scroll container `::scroll-button(up)` and `::scroll-button(block-start)` are */
    origin_flow = gtext_css_computed_flow(parent);
    so.pseudo_flow = &origin_flow;
  }
  /* the animations of the sheets' `@keyframes`, sampled at the times the caller's layout gives */
  GTEXT_CSS_Style_Animation anim;
  if ((css_core_has_keyframes(core) || core->script.effects) && !core->no_animations) {
    memset(&anim, 0, sizeof anim);
    anim.size = sizeof anim;
    anim.keyframes = css_core_keyframes_any(core);   /* says there are some: the tree scope of the animation's name chooses the set (keyframes_in) */
    anim.keyframes_in = keyframes_in;
    anim.user = core;
    anim.current_time = animation_time;
    anim.progress = core->has_layout && core->layout.animation_progress ? animation_progress : NULL;
    anim.script_effects = core->script.effects ? script_effects : NULL;
    anim.probe = core->kf_probe;
    anim.underlying = core->before_change && core->before_change->element == element && core->before_change->pseudo == (pseudo != NULL) ? before_change_underlying : NULL;
    so.animation = &anim;
  }
  /* the running transitions of the element the caller's layout keeps, at its time (the after-change styles are made without them) */
  GTEXT_CSS_Style_Transitions tr;
  memset(&tr, 0, sizeof tr);
  if (!core->no_transitions && core->has_layout && core->layout.transitions) {
    tr.size = sizeof tr;
    const GTEXT_CSS_Status ts = core->layout.transitions(core->layout.user, element, pseudo, &tr.set, &tr.time_ms);
    if (ts != GTEXT_CSS_OK) {
      css_computed_note_failure(core, ts, "transitions", 11, 0);
      return ts;
    }
    if (tr.set) {
      so.transitions = &tr;
    }
  }
  if (!pseudo) {
    /* the element's own declaration object keeps the numbers the page gave; the attribute has at most six decimals of them (css_inline_cascade_text()) */
    const GTEXT_CSS_Status is = css_inline_cascade_text(core, element, &so.style_attribute_text, &so.style_attribute_text_length);
    if (is != GTEXT_CSS_OK) {
      css_computed_note_failure(core, is, "style", 5, 0);
      return is;
    }
  }
  cs->anim_failed = false;
  GTEXT_CSS_Compute_Result res;
  memset(&res, 0, sizeof res);
  core->counters.computed_computes++;
  const GTEXT_CSS_Status st = gtext_css_style_compute(cs->ctx, element, parent, NULL, 0, &so, out, &res);
  if (st != GTEXT_CSS_OK) {
    if (cs->anim_failed) {
      css_computed_note_failure(core, st, "animation_time", 14, 0);
    }
    else {
      css_computed_note_failure(core, st, res.name, css_name_length(res.name, sizeof res.name), res.property);
    }
  }
  return st;
}

static GTEXT_CSS_Status compute_one(css_core * core, css_cmps * cs, const GTEXT_CSS_Rule_Index * index, const void * element, const GTEXT_CSS_Computed_Style * parent,
    const GTEXT_CSS_Selector_List * pseudo, GTEXT_CSS_Computed_Style ** out) {
  return compute_one_hl(core, cs, index, element, parent, pseudo, false, NULL, out);
}

/// Whether the pseudo-element is a highlight pseudo-element (CSS Pseudo-Elements 4, "Highlight Pseudo-elements"): `::selection`, `::target-text`, `::search-text`, `::spelling-error`,
/// `::grammar-error` or `::highlight()`. The list is one pseudo-element and nothing else (parse_pseudo()).
static bool is_highlight_pseudo(const GTEXT_CSS_Selector_List * pseudo) {
  if (!pseudo || pseudo->count != 1 || pseudo->complex[0].compound_count != 1 || pseudo->complex[0].compounds[0].simple_count != 1) {
    return false;
  }
  const GTEXT_CSS_Simple * s = &pseudo->complex[0].compounds[0].simples[0];
  static const char * const names[] = {"selection", "target-text", "search-text", "spelling-error", "grammar-error", "highlight"};
  if (s->kind != GTEXT_CSS_SIMPLE_PSEUDO_ELEMENT) {
    return false;
  }
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (s->name.length == strlen(names[i]) && memcmp(s->name.data, names[i], s->name.length) == 0) {
      return true;
    }
  }
  return false;
}

static GTEXT_CSS_Status parent_of(css_core * core, const void * element, const void ** parent);
static GTEXT_CSS_Status style_of(css_core * core, css_cmps * cs, const GTEXT_CSS_Rule_Index * index, const void * element, GTEXT_CSS_Computed_Style ** out);

/// The style of a pseudo-element of an element. A highlight pseudo-element inherits from the same pseudo-element of the parent element (css_style.h, GTEXT_CSS_Style_Options::highlight), which
/// inherits from its parent's: the styles are made from the root element down, each from the one above, and only the last is kept. The chain is not cached (a style of an element is, and a
/// highlight is read rarely); the cost of a read is the depth of the element times a cascade of the pseudo-element.
static GTEXT_CSS_Status pseudo_style_of(css_core * core, css_cmps * cs, const GTEXT_CSS_Rule_Index * index, const void * element, const GTEXT_CSS_Computed_Style * of_element,
    const GTEXT_CSS_Selector_List * pseudo, GTEXT_CSS_Computed_Style ** out) {
  if (!is_highlight_pseudo(pseudo)) {
    return compute_one(core, cs, index, element, of_element, pseudo, out);
  }
  const void ** chain = NULL;
  size_t n = 0, cap = 0;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  const void * e = element;
  while (e) {
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 16;
      const void ** bigger = gtext_allocator_realloc(&core->alloc, (void *)chain, grown * sizeof *chain);
      if (!bigger) {
        st = GTEXT_CSS_E_OOM;
        break;
      }
      chain = bigger;
      cap = grown;
    }
    if (n >= MAX_CHAIN) {
      st = GTEXT_CSS_E_LIMIT_ELEMENTS;
      break;
    }
    chain[n++] = e;
    st = parent_of(core, e, &e);
    if (st != GTEXT_CSS_OK) {
      break;
    }
  }
  GTEXT_CSS_Computed_Style * above = NULL;   /* the highlight of the element above the one to compute */
  for (size_t i = n; st == GTEXT_CSS_OK && i-- > 0;) {
    GTEXT_CSS_Computed_Style * made = NULL;
    if (i == 0) {
      st = compute_one_hl(core, cs, index, element, of_element, pseudo, true, above, &made);
    }
    else {
      GTEXT_CSS_Computed_Style * es = NULL;
      st = style_of(core, cs, index, chain[i], &es);
      if (st == GTEXT_CSS_OK) {
        st = compute_one_hl(core, cs, index, chain[i], es, pseudo, true, above, &made);
        gtext_css_computed_free(es);
      }
    }
    gtext_css_computed_free(above);
    above = st == GTEXT_CSS_OK ? made : NULL;
  }
  gtext_allocator_free(&core->alloc, (void *)chain);
  if (st != GTEXT_CSS_OK) {
    gtext_css_computed_free(above);
    return st;
  }
  *out = above;
  return GTEXT_CSS_OK;
}

/// The inheritance parent of an element through the caller's interface: NULL at the root.
static GTEXT_CSS_Status parent_of(css_core * core, const void * element, const void ** parent) {
  GTEXT_CSS_Element_Result er;
  memset(&er, 0, sizeof er);
  const GTEXT_CSS_Status st = gtext_css_element_get_inheritance_parent(core->config.element_interface, element, parent, &er);
  if (st != GTEXT_CSS_OK) {
    css_computed_note_failure(core, st, "parent", 6, 0);
  }
  return st;
}

/// The style of an element: from the cache, or computed down the chain from the nearest cached ancestor. `*out` has one count of the caller's.
static GTEXT_CSS_Status style_of(css_core * core, css_cmps * cs, const GTEXT_CSS_Rule_Index * index, const void * element, GTEXT_CSS_Computed_Style ** out) {
  css_rec * hit = rec_find(cs, element);
  if (hit && hit->style) {
    core->counters.computed_cache_hits++;
    *out = gtext_css_computed_retain(hit->style);
    return GTEXT_CSS_OK;
  }
  const void ** chain = NULL;
  size_t n = 0, cap = 0;
  GTEXT_CSS_Computed_Style * base = NULL;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  for (const void * e = element; e;) {
    css_rec * r = rec_find(cs, e);
    if (e != element && r && r->style) {
      core->counters.computed_cache_hits++;
      base = gtext_css_computed_retain(r->style);
      break;
    }
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 16;
      const void ** bigger = gtext_allocator_realloc(&core->alloc, (void *)chain, grown * sizeof *chain);
      if (!bigger) {
        st = GTEXT_CSS_E_OOM;
        break;
      }
      chain = bigger;
      cap = grown;
    }
    if (n >= MAX_CHAIN) {
      st = GTEXT_CSS_E_LIMIT_ELEMENTS;
      break;
    }
    chain[n++] = e;
    const void * up = NULL;
    st = parent_of(core, e, &up);
    if (st != GTEXT_CSS_OK) {
      break;
    }
    e = up;
  }
  GTEXT_CSS_Computed_Style * current = base;   /* the style of the element above the one to compute */
  for (size_t i = n; st == GTEXT_CSS_OK && i-- > 0;) {
    GTEXT_CSS_Computed_Style * made = NULL;
    st = compute_one(core, cs, index, chain[i], current, NULL, &made);
    if (st != GTEXT_CSS_OK) {
      break;
    }
    cache_put(core, cs, chain[i], made);
    gtext_css_computed_free(current);
    current = made;
  }
  gtext_allocator_free(&core->alloc, (void *)chain);
  if (st != GTEXT_CSS_OK) {
    gtext_css_computed_free(current);
    return st;
  }
  *out = current;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status css_computed_parent_style(const css_resolve_in * in, GTEXT_CSS_Computed_Style ** out) {
  *out = NULL;
  if (in->pseudo) {
    *out = gtext_css_computed_retain((GTEXT_CSS_Computed_Style *)(uintptr_t)in->element_style);
    return GTEXT_CSS_OK;
  }
  const void * up = NULL;
  GTEXT_CSS_Status st = parent_of(in->core, in->element, &up);
  if (st != GTEXT_CSS_OK || !up) {
    return st;
  }
  return style_of(in->core, in->cs, in->index, up, out);
}

GTEXT_CSS_Status css_computed_in_display_none(const css_resolve_in * in, bool * yes) {
  *yes = false;
  const GTEXT_CSS_Property_Id display = gtext_css_registry_find_property(in->core->registry, "display", 7);
  if (!display) {
    return GTEXT_CSS_OK;
  }
  const void * e = in->element;
  if (!in->pseudo) {
    GTEXT_CSS_Status st = parent_of(in->core, e, &e);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
  }
  for (size_t steps = 0; e && steps < MAX_CHAIN; steps++) {
    GTEXT_CSS_Computed_Style * s = NULL;
    GTEXT_CSS_Status st = style_of(in->core, in->cs, in->index, e, &s);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    const GTEXT_CSS_Value * root = gtext_css_computed_root(s, display);
    const bool none = root && root->kind == GTEXT_CSS_VAL_KEYWORD && root->text.length == 4 && memcmp(root->text.data, "none", 4) == 0;
    gtext_css_computed_free(s);
    if (none) {
      *yes = true;
      return GTEXT_CSS_OK;
    }
    st = parent_of(in->core, e, &e);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
  }
  return GTEXT_CSS_OK;
}

/* ---- the first steps ---------------------------------------------------------------------------------------------------------------------------------- */

/// "elt is connected, part of the flat tree, and its shadow-including root has a browsing context ... being rendered".
static GTEXT_CSS_Status is_rendered(css_core * core, const css_comp * c, bool * ok) {
  *ok = true;
  if (core->config.element_state) {
    const uint32_t flags = core->config.element_state(core->config.element_state_user, c->element);
    if ((flags & GTEXT_CSSOM_ELEMENT_STATE_ALL) != GTEXT_CSSOM_ELEMENT_STATE_ALL) {
      *ok = false;
      return GTEXT_CSS_OK;
    }
  }
  else if (core->has_match && core->match.root_given) {
    /* no hook: the document element is the one the caller named, and an element is connected when the top of its chain is it (a loose element is its own top) */
    const void * top = c->element;
    for (size_t steps = 0; steps < MAX_CHAIN; steps++) {
      const void * up = NULL;
      const GTEXT_CSS_Status st = parent_of(core, top, &up);
      if (st != GTEXT_CSS_OK) {
        return st;
      }
      if (!up) {
        break;
      }
      top = up;
    }
    if (top != core->match.root) {
      *ok = false;
      return GTEXT_CSS_OK;
    }
  }
  if (core->has_layout && core->layout.is_rendered) {
    bool r = true;
    const GTEXT_CSS_Status st = core->layout.is_rendered(core->layout.user, c->element, c->pseudo, &r);
    if (st != GTEXT_CSS_OK) {
      css_computed_note_failure(core, st, "is_rendered", 11, 0);
      return st;
    }
    *ok = r;
  }
  return GTEXT_CSS_OK;
}

/* ---- the refresh -------------------------------------------------------------------------------------------------------------------------------------- */

/// The computed `background-position` as the computed layer writes it: "a list, each item a pair of offsets (horizontal and vertical) from the top left origin" (Backgrounds 4, 2.7),
/// which is what both browsers answer for the shorthand (`5px 9px`, `0% 0%`, `calc(100% - 10px) 50%`). The declarations of the block are the longhands', which keep the origin keyword (2.6),
/// so the shorthand written from them (`left 5px top 9px`) is not the computed value. NULL where the style has no such property (a registry without it).
static GTEXT_CSS_Status position_text(css_core * core, const GTEXT_CSS_Computed_Style * style, char ** out, size_t * out_length) {
  *out = NULL;
  *out_length = 0;
  const GTEXT_CSS_Property_Id id = gtext_css_registry_find_property(core->registry, "background-position", 19);
  if (!id || !style) {
    return GTEXT_CSS_OK;
  }
  char * text = NULL;
  size_t n = 0;
  const GTEXT_CSS_Status st = gtext_css_computed_shorthand_text(style, id, &text, &n, NULL);
  if (st == GTEXT_CSS_E_UNSUPPORTED) {
    return GTEXT_CSS_OK;   /* a longhand the engine cannot compute: the block's own shorthand stands */
  }
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  *out = css_core_dup(core, text, n);
  gtext_css_serialize_buffer_free(NULL, text);
  if (!*out) {
    return GTEXT_CSS_E_OOM;
  }
  *out_length = n;
  return GTEXT_CSS_OK;
}

static GTEXT_CSS_Status refresh_read(GTEXT_CSSOM_Decl * d) {
  css_comp * c = d->comp;
  css_core * core = d->obj.core;
  if (!c || c->detached || !css_document_alive(core)) {
    return GTEXT_CSS_OK;
  }
  css_cmps * cs = core->cs;
  bool hook = false;
  const uint64_t tree = css_core_tree_version(core, &hook);
  bool cacheable = hook || core->tree_epoch > 0 || core->config.computed_trust_tree_changed;
  const uint64_t time = timeline_version(core, &cacheable);
  if (c->valid && cacheable && c->gen == core->generation && c->tree == tree && c->epoch == core->tree_epoch && c->cepoch == cs->cepoch && c->time == time) {
    return GTEXT_CSS_OK;
  }
  core->counters.computed_refreshes++;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  GTEXT_CSS_Declaration_Block * block = NULL;
  GTEXT_CSS_Computed_Style * style = NULL;
  uint8_t * origins = NULL;
  size_t norigins = 0;
  char * untimed_custom = NULL;
  char * position = NULL;
  size_t position_length = 0;
  bool empty = c->null_obj;
  core->in_callback++;   /* a mutation attempted from a callback of the caller's tree or layout is refused */
  if (!empty) {
    bool ok = true;
    st = is_rendered(core, c, &ok);
    empty = st == GTEXT_CSS_OK && !ok;
  }
  core->in_callback--;
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (empty) {
    GTEXT_CSS_Declaration_Options o = gtext_css_declaration_options_default();
    o.allocator = &core->alloc;
    o.max_declarations = core->config.max_declarations;
    o.max_output_bytes = core->config.max_output_bytes;
    st = gtext_css_block_new(core->registry, &o, &block);
  }
  else {
    const GTEXT_CSS_Rule_Index * index = NULL;
    /* the index first: building it can replace the context the document made (the registrations of its `@property` rules changed) */
    st = css_index_current(core, &index);
    if (st == GTEXT_CSS_OK) {
      st = ensure_context(core, cs);
    }
    if (st == GTEXT_CSS_OK) {
      core->in_callback++;
      sync_pair(core, cs, cacheable, tree, time);
      st = ensure_match(core, cs);
      GTEXT_CSS_Computed_Style * of_element = NULL;
      if (st == GTEXT_CSS_OK) {
        st = style_of(core, cs, index, c->element, &of_element);
      }
      if (st == GTEXT_CSS_OK && c->pseudo) {
        st = pseudo_style_of(core, cs, index, c->element, of_element, c->pseudo, &style);
      }
      else {
        style = of_element;
      }
      if (st == GTEXT_CSS_OK) {
        css_resolve_in in = {core, cs, c->element, c->pseudo, index, c->pseudo ? of_element : NULL};
        st = css_resolved_build(&in, style, &block, &origins, &norigins, &untimed_custom);
      }
      if (st == GTEXT_CSS_OK) {
        st = position_text(core, style, &position, &position_length);
      }
      if (c->pseudo) {
        gtext_css_computed_free(of_element);
      }
      core->in_callback--;
    }
  }
  if (st != GTEXT_CSS_OK) {
    gtext_css_computed_free(style);
    gtext_css_block_free(block);
    gtext_allocator_free(&core->alloc, origins);
    gtext_allocator_free(&core->alloc, untimed_custom);
    gtext_allocator_free(&core->alloc, position);
    return st;
  }
  gtext_allocator_free(&core->alloc, c->untimed_custom);
  c->untimed_custom = untimed_custom;
  gtext_allocator_free(&core->alloc, c->position);
  c->position = position;
  c->position_length = position_length;
  gtext_css_block_free(d->block);
  d->block = block;
  gtext_allocator_free(&core->alloc, c->origins);
  c->origins = origins;
  c->norigins = norigins;
  gtext_css_computed_free(style);   /* the declarations hold counted values, not the style */
  c->valid = true;
  c->empty = empty;
  c->gen = core->generation;
  c->tree = tree;
  c->epoch = core->tree_epoch;
  c->cepoch = cs->cepoch;
  c->time = time;
  d->version++;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status css_computed_refresh(GTEXT_CSSOM_Decl * d) {
  css_core * core = d->obj.core;   /* the declaration holds the core, so the core outlives the read whatever the callbacks do to the handle */
  core->computing++;
  const GTEXT_CSS_Status st = refresh_read(d);
  if (--core->computing == 0) {
    if (core->computed_teardown_pending) {
      core->computed_teardown_pending = false;
      css_computed_teardown(core);
    }
    if (core->cs && (core->cs->nreleased || core->cs->released_lost)) {
      flush_released(core, core->cs);
    }
  }
  return st;
}

/// The computed style (not the resolved declarations: those are what getComputedStyle() reads) of the element and pseudo-element of a computed declaration, for `computedStyleMap()`: made as the refresh
/// makes it, and given to the caller (one count). NULL, with GTEXT_CSS_OK, for an element that has no style (disconnected, not rendered, a pseudo-element the style does not have).
static GTEXT_CSS_Status style_for_read(GTEXT_CSSOM_Decl * d, GTEXT_CSS_Computed_Style ** out) {
  css_comp * c = d->comp;
  css_core * core = d->obj.core;
  *out = NULL;
  if (!c || c->detached || c->empty || c->null_obj || !css_document_alive(core)) {
    return GTEXT_CSS_OK;
  }
  css_cmps * cs = core->cs;
  bool hook = false;
  const uint64_t tree = css_core_tree_version(core, &hook);
  bool cacheable = hook || core->tree_epoch > 0 || core->config.computed_trust_tree_changed;
  const uint64_t time = timeline_version(core, &cacheable);
  const GTEXT_CSS_Rule_Index * index = NULL;
  GTEXT_CSS_Status st = css_index_current(core, &index);
  if (st == GTEXT_CSS_OK) {
    st = ensure_context(core, cs);
  }
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  core->in_callback++;
  sync_pair(core, cs, cacheable, tree, time);
  st = ensure_match(core, cs);
  GTEXT_CSS_Computed_Style * of_element = NULL;
  GTEXT_CSS_Computed_Style * style = NULL;
  if (st == GTEXT_CSS_OK) {
    st = style_of(core, cs, index, c->element, &of_element);
  }
  if (st == GTEXT_CSS_OK && c->pseudo) {
    st = pseudo_style_of(core, cs, index, c->element, of_element, c->pseudo, &style);
    gtext_css_computed_free(of_element);
  }
  else {
    style = of_element;
  }
  core->in_callback--;
  if (st != GTEXT_CSS_OK) {
    gtext_css_computed_free(style);
    return st;
  }
  *out = style;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status css_computed_style_for(GTEXT_CSSOM_Decl * d, GTEXT_CSS_Computed_Style ** out) {
  *out = NULL;
  GTEXT_CSS_Status st = css_computed_refresh(d);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  css_core * core = d->obj.core;
  core->computing++;
  st = style_for_read(d, out);
  if (--core->computing == 0) {
    if (core->computed_teardown_pending) {
      core->computed_teardown_pending = false;
      css_computed_teardown(core);
    }
    if (core->cs && (core->cs->nreleased || core->cs->released_lost)) {
      flush_released(core, core->cs);
    }
  }
  return st;
}

/* ---- the entry points ----------------------------------------------------------------------------------------------------------------------------------- */

/// "If pseudoElt is provided, is not the empty string, and starts with a colon, then: Parse pseudoElt as a <pseudo-element-selector>, and let type be the result. If type is failure,
/// or is a ::slotted() or ::part() pseudo-element, let obj be null."
static GTEXT_CSS_Status parse_pseudo(css_core * core, const char * text, size_t length, GTEXT_CSS_Selector_List ** list, bool * null_obj) {
  *list = NULL;
  *null_obj = false;
  if (!text || length == 0 || text[0] != ':') {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Selector_Options so = gtext_css_selector_options_default();
  so.allocator = &core->alloc;
  GTEXT_CSS_Selector_List * l = NULL;
  GTEXT_CSS_Selector_Result res;
  memset(&res, 0, sizeof res);
  GTEXT_CSS_Status st = gtext_css_selector_parse(text, length, &so, &l, &res);
  gtext_css_selector_result_free(&res);
  if (st == GTEXT_CSS_E_OOM) {
    return st;
  }
  if (st != GTEXT_CSS_OK || !l) {
    *null_obj = true;   /* failure, or a limit of the parse: not a pseudo-element selector */
    return GTEXT_CSS_OK;
  }
  /* a <pseudo-element-selector> is one pseudo-element and nothing else */
  /* ... and the whole string: white space after a complete selector is not part of it ("::before " is the empty declaration in both browsers; "::highlight( name " is not trailing, the
     unclosed function takes it) */
  bool good = l->count == 1 && l->complex[0].compound_count == 1 && l->complex[0].compounds[0].simple_count == 1 && !l->complex[0].relative && l->complex[0].span.end == length;
  if (good) {
    const GTEXT_CSS_Simple * s = &l->complex[0].compounds[0].simples[0];
    good = s->kind == GTEXT_CSS_SIMPLE_PSEUDO_ELEMENT && !(s->name.length == 7 && memcmp(s->name.data, "slotted", 7) == 0) &&
        !(s->name.length == 4 && memcmp(s->name.data, "part", 4) == 0);
  }
  if (!good) {
    gtext_css_selector_list_free(l);
    *null_obj = true;
    return GTEXT_CSS_OK;
  }
  *list = l;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status css_pseudo_target(css_core * core, const GTEXT_Allocator * allocator, const char * text, size_t length, char ** key, size_t * key_length, bool * valid) {
  *key = NULL;
  *key_length = 0;
  *valid = false;
  /* "If value is not null and is an invalid <pseudo-element-selector>": one pseudo-element and the whole text (the single-colon forms of Selectors 2 are the two-colon ones) */
  if (!text || length == 0 || text[0] != ':') {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Selector_Options so = gtext_css_selector_options_default();
  so.allocator = &core->alloc;
  GTEXT_CSS_Selector_List * l = NULL;
  GTEXT_CSS_Selector_Result res;
  memset(&res, 0, sizeof res);
  GTEXT_CSS_Status st = gtext_css_selector_parse(text, length, &so, &l, &res);
  gtext_css_selector_result_free(&res);
  if (st == GTEXT_CSS_E_OOM) {
    return st;
  }
  if (st != GTEXT_CSS_OK || !l) {
    return GTEXT_CSS_OK;
  }
  const bool good = l->count == 1 && l->complex[0].compound_count == 1 && l->complex[0].compounds[0].simple_count == 1 && !l->complex[0].relative && l->complex[0].span.end == length &&
      l->complex[0].compounds[0].simples[0].kind == GTEXT_CSS_SIMPLE_PSEUDO_ELEMENT;
  if (good) {
    st = effect_key(l, allocator, key, key_length);
    *valid = st == GTEXT_CSS_OK;
  }
  gtext_css_selector_list_free(l);
  return st == GTEXT_CSS_E_OOM ? st : GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_cssom_computed_style(GTEXT_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GTEXT_CSSOM_Decl ** out) {
  if (!document || !element || !out || (!pseudo && pseudo_length)) {
    return GTEXT_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  if (!core->config.element_interface) {
    return GTEXT_CSS_E_UNSUPPORTED;
  }
  css_cmps * cs = css_cmps_get(core);
  if (!cs) {
    return GTEXT_CSS_E_OOM;
  }
  GTEXT_CSS_Selector_List * list = NULL;
  bool null_obj = false;
  GTEXT_CSS_Status st = parse_pseudo(core, pseudo, pseudo_length, &list, &null_obj);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  css_rec * rec = rec_get(core, cs, element);
  css_comp * c = gtext_allocator_calloc(&core->alloc, 1, sizeof *c);
  GTEXT_CSSOM_Decl * d = NULL;
  if (!rec || !c) {
    st = GTEXT_CSS_E_OOM;
  }
  else {
    st = css_decl_create(core, GTEXT_CSSOM_DECL_COMPUTED, 0, 1, 0, &d);
  }
  if (st != GTEXT_CSS_OK) {
    gtext_allocator_free(&core->alloc, c);
    gtext_css_selector_list_free(list);
    if (rec) {
      rec_maybe_free(core, cs, rec);
    }
    return st;
  }
  c->element = element;
  c->pseudo = list;
  c->null_obj = null_obj;
  d->comp = c;
  chain_link(core, cs, d, rec);
  *out = d;
  return GTEXT_CSS_OK;
}

static GTEXT_CSS_Status after_change_style_from(GTEXT_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, bool starting, bool transitions,
    GTEXT_CSS_Keyframes_Probe * probe, const GTEXT_CSS_Computed_Style * parent_style, GTEXT_CSS_Computed_Style ** out);

/// The after-change style of an element or pseudo-element, or its starting style (`starting`: the rules under `@starting-style` take part in the cascade of that one style, and only of it: it
/// "inherits from the parent's after-change style just like [the] after-change style does").
static GTEXT_CSS_Status after_change_style(GTEXT_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, bool starting, bool transitions,
    GTEXT_CSS_Keyframes_Probe * probe, GTEXT_CSS_Computed_Style ** out) {
  return after_change_style_from(document, element, pseudo, pseudo_length, starting, transitions, probe, NULL, out);
}

/// after_change_style() of an element whose parent's style the caller has already made (the element's own style is made from it, and only it: the chain above is not made again). `parent_style` is
/// the style the whole chain would have made for the parent, which the caller knows because nothing the styles are made from has changed since it made that one (the tracker flush says when).
static GTEXT_CSS_Status after_change_style_from(GTEXT_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, bool starting, bool transitions,
    GTEXT_CSS_Keyframes_Probe * probe, const GTEXT_CSS_Computed_Style * parent_style, GTEXT_CSS_Computed_Style ** out) {
  if (!document || !element || !out || (!pseudo && pseudo_length)) {
    return GTEXT_CSS_E_INVALID;
  }
  *out = NULL;
  css_core * core = css_document_core(document);
  if (!core->config.element_interface) {
    return GTEXT_CSS_E_UNSUPPORTED;
  }
  css_cmps * cs = css_cmps_get(core);
  if (!cs) {
    return GTEXT_CSS_E_OOM;
  }
  GTEXT_CSS_Selector_List * list = NULL;
  bool null_obj = false;
  GTEXT_CSS_Status st = parse_pseudo(core, pseudo, pseudo_length, &list, &null_obj);
  if (st != GTEXT_CSS_OK || null_obj) {
    return st;
  }
  /* an element that is not rendered (not in the document, say) has no after-change style, as it has no computed style to read: "being rendered" is the one test of getComputedStyle() */
  {
    css_comp probe;
    memset(&probe, 0, sizeof probe);
    probe.element = element;
    probe.pseudo = list;
    bool rendered = true;
    core->in_callback++;
    st = is_rendered(core, &probe, &rendered);
    core->in_callback--;
    if (st != GTEXT_CSS_OK || !rendered) {
      gtext_css_selector_list_free(list);
      return st;
    }
  }
  core->computing++;
  bool hook = false;
  const uint64_t tree = css_core_tree_version(core, &hook);
  bool cacheable = hook || core->tree_epoch > 0 || core->config.computed_trust_tree_changed;
  const uint64_t time = timeline_version(core, &cacheable);
  const GTEXT_CSS_Rule_Index * index = NULL;
  st = css_index_current(core, &index);
  if (st == GTEXT_CSS_OK) {
    st = ensure_context(core, cs);
  }
  const void ** chain = NULL;
  size_t n = 0, cap = 0;
  GTEXT_CSS_Computed_Style * current = NULL;
  if (st == GTEXT_CSS_OK) {
    core->in_callback++;
    core->no_transitions = !transitions;
    sync_pair(core, cs, cacheable, tree, time);
    st = ensure_match(core, cs);
    for (const void * e = element; st == GTEXT_CSS_OK && e;) {
      if (n == cap) {
        const size_t grown = cap ? cap * 2 : 16;
        const void ** bigger = gtext_allocator_realloc(&core->alloc, (void *)chain, grown * sizeof *chain);
        if (!bigger) {
          st = GTEXT_CSS_E_OOM;
          break;
        }
        chain = bigger;
        cap = grown;
      }
      if (n >= MAX_CHAIN) {
        st = GTEXT_CSS_E_LIMIT_ELEMENTS;
        break;
      }
      chain[n++] = e;
      if (parent_style) {
        break;   /* the parent's style is the caller's: the chain is the element alone */
      }
      const void * up = NULL;
      st = parent_of(core, e, &up);
      e = up;
    }
    if (parent_style) {
      current = gtext_css_computed_retain((GTEXT_CSS_Computed_Style *)parent_style);
    }
    for (size_t i = n; st == GTEXT_CSS_OK && i-- > 0;) {
      GTEXT_CSS_Computed_Style * made = NULL;
      core->starting_apply = starting && i == 0 && !list;
      core->kf_probe = i == 0 && !list ? probe : NULL;
      st = compute_one(core, cs, index, chain[i], current, NULL, &made);
      core->kf_probe = NULL;
      core->starting_apply = false;
      gtext_css_computed_free(current);
      current = st == GTEXT_CSS_OK ? made : NULL;
    }
    if (st == GTEXT_CSS_OK && list) {
      GTEXT_CSS_Computed_Style * of_pseudo = NULL;
      core->starting_apply = starting;
      core->kf_probe = probe;
      st = pseudo_style_of(core, cs, index, element, current, list, &of_pseudo);
      core->kf_probe = NULL;
      core->starting_apply = false;
      gtext_css_computed_free(current);
      current = st == GTEXT_CSS_OK ? of_pseudo : NULL;
    }
    core->no_transitions = false;
    /* what the pass learned (the answers of the container queries it asked, the match context) belongs to the after-change styles and not to the styles a read shows: the next read starts
       from nothing, as it does after the tree changes. A query that could not be answered (a size the layout was not asked for) is answered once, with its status, and the read must ask again. */
    sync_pair(core, cs, false, tree, time);
    core->in_callback--;
  }
  gtext_allocator_free(&core->alloc, (void *)chain);
  gtext_css_selector_list_free(list);
  if (--core->computing == 0 && core->computed_teardown_pending) {
    core->computed_teardown_pending = false;
    css_computed_teardown(core);
  }
  if (st != GTEXT_CSS_OK) {
    gtext_css_computed_free(current);
    return st;
  }
  *out = current;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_cssom_document_after_change_style(GTEXT_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length,
    GTEXT_CSS_Computed_Style ** out) {
  return after_change_style(document, element, pseudo, pseudo_length, false, false, NULL, out);
}

GTEXT_CSS_Status css_document_declared_style(GTEXT_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GTEXT_CSS_Computed_Style ** out) {
  if (!document) {
    return GTEXT_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  core->no_animations = true;
  const GTEXT_CSS_Status st = after_change_style(document, element, pseudo, pseudo_length, false, false, NULL, out);
  core->no_animations = false;
  return st;
}

GTEXT_CSS_Status css_document_effect_style(GTEXT_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GTEXT_CSS_Computed_Style ** out) {
  return after_change_style(document, element, pseudo, pseudo_length, false, true, NULL, out);
}

GTEXT_CSS_Status css_document_keyframes_probe(GTEXT_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length, GTEXT_CSS_Keyframes_Probe * probe) {
  GTEXT_CSS_Computed_Style * style = NULL;
  const GTEXT_CSS_Status st = after_change_style(document, element, pseudo, pseudo_length, false, false, probe, &style);
  gtext_css_computed_free(style);
  return st;
}

GTEXT_CSS_Status gtext_cssom_document_starting_style(GTEXT_CSSOM_Document * document, const void * element, const char * pseudo, size_t pseudo_length,
    GTEXT_CSS_Computed_Style ** out) {
  return after_change_style(document, element, pseudo, pseudo_length, true, false, NULL, out);
}

/* ---- the transition tracker ----------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  const void * element;
  char * key;                        ///< The pseudo-element's canonical name, "" for the element.
  size_t key_length;
  GTEXT_CSS_Transition_Set * set;
  GTEXT_Anim_Css_Set * anims;        ///< The CSS animations of the element or pseudo-element (animation/css_animations.h).
  GTEXT_CSS_Computed_Style * before; ///< The after-change style of the previous style change event, or NULL before the first.
  char * display;                    ///< `TransitionEvent.pseudoElement`: the pseudo-element's name with its two colons as first flushed, "" for the element.
  size_t display_length;
  uint64_t element_seq;              ///< The order the tracker first saw the entry's element in (the entries of one element share it).
} tracker_entry;

struct GTEXT_CSSOM_Transition_Tracker {
  GTEXT_CSSOM_Document * document;
  GTEXT_Allocator alloc;
  tracker_entry * entries;
  size_t count, cap;
  tracker_entry * retired;           ///< Entries of elements that were forgotten with transitions cancelled, kept until their transitioncancel events are reported.
  size_t nretired, capretired;
  uint64_t seq;
  uint64_t id_high;                  ///< The greatest transition id any of the tracker's sets gave: a set made later starts after it, so an id is never given twice for one tracker.
  double time_ms;
  bool frame_pending;                ///< The next frame is one at which the transitions are not ready (gtext_cssom_transition_tracker_set_frame_pending()).
  uint64_t version;
};

GTEXT_CSS_Status gtext_cssom_transition_tracker_new(GTEXT_CSSOM_Document * document, const GTEXT_Allocator * allocator, GTEXT_CSSOM_Transition_Tracker ** out) {
  if (!document || !out) {
    return GTEXT_CSS_E_INVALID;
  }
  *out = NULL;
  GTEXT_Allocator a = allocator ? *allocator : *gtext_allocator_default();
  GTEXT_CSSOM_Transition_Tracker * t = gtext_allocator_calloc(&a, 1, sizeof *t);
  if (!t) {
    return GTEXT_CSS_E_OOM;
  }
  t->document = document;
  t->alloc = a;
  css_document_core(document)->tracker = t;   /* the sampler of the document's styles reads the animations the tracker holds */
  *out = t;
  return GTEXT_CSS_OK;
}

static void entry_release(GTEXT_CSSOM_Transition_Tracker * t, tracker_entry * e) {
  gtext_css_transition_set_free(e->set);
  gtext_anim_css_set_free(e->anims);
  gtext_css_computed_free(e->before);
  gtext_allocator_free(&t->alloc, e->key);
  gtext_allocator_free(&t->alloc, e->display);
  memset(e, 0, sizeof *e);
}

void gtext_cssom_transition_tracker_free(GTEXT_CSSOM_Transition_Tracker * tracker) {
  if (!tracker) {
    return;
  }
  {
    css_core * core = css_document_core(tracker->document);
    if (core->tracker == tracker) {
      core->tracker = NULL;
    }
  }
  for (size_t i = 0; i < tracker->count; i++) {
    entry_release(tracker, &tracker->entries[i]);
  }
  for (size_t i = 0; i < tracker->nretired; i++) {
    entry_release(tracker, &tracker->retired[i]);
  }
  GTEXT_Allocator a = tracker->alloc;
  gtext_allocator_free(&a, tracker->retired);
  gtext_allocator_free(&a, tracker->entries);
  gtext_allocator_free(&a, tracker);
}

void gtext_cssom_transition_tracker_set_time(GTEXT_CSSOM_Transition_Tracker * tracker, double time_ms) {
  if (tracker && time_ms == time_ms && tracker->time_ms != time_ms) {   /* a time that is not a number is not a time */
    tracker->time_ms = time_ms;
    tracker->version++;
  }
}

void css_tracker_touch(GTEXT_CSSOM_Transition_Tracker * tracker) {
  if (tracker) {
    tracker->version++;
  }
}

void gtext_cssom_transition_tracker_set_frame_pending(GTEXT_CSSOM_Transition_Tracker * tracker, bool pending) {
  if (tracker) {
    tracker->frame_pending = pending;
  }
}

uint64_t gtext_cssom_transition_tracker_version(const GTEXT_CSSOM_Transition_Tracker * tracker) {
  return tracker ? tracker->version : 0;
}

static tracker_entry * entry_find(GTEXT_CSSOM_Transition_Tracker * t, const void * element, const char * key, size_t key_length) {
  for (size_t i = 0; i < t->count; i++) {
    tracker_entry * e = &t->entries[i];
    if (e->element == element && e->key_length == key_length && (key_length == 0 || memcmp(e->key, key, key_length) == 0)) {
      return e;
    }
  }
  return NULL;
}

/// The `pseudoElement` of an event: the pseudo-element's name "beginning with two colons"; the legacy single-colon spelling gets its second.
static char * display_name(const GTEXT_Allocator * a, const char * pseudo, size_t length, size_t * out_length) {
  const size_t extra = length == 0 ? 0 : (pseudo[0] == ':' ? (length > 1 && pseudo[1] == ':' ? 0 : 1) : 2);
  char * d = gtext_allocator_malloc((GTEXT_Allocator *)a, length + extra + 1);
  if (d) {
    for (size_t i = 0; i < extra; i++) {
      d[i] = ':';
    }
    if (length) {
      memcpy(d + extra, pseudo, length);
    }
    d[length + extra] = '\0';
    *out_length = length + extra;
  }
  return d;
}

static GTEXT_CSS_Status entry_get(GTEXT_CSSOM_Transition_Tracker * t, const void * element, const char * key, size_t key_length, const char * pseudo, size_t pseudo_length, tracker_entry ** out) {
  tracker_entry * e = entry_find(t, element, key, key_length);
  if (e) {
    *out = e;
    return GTEXT_CSS_OK;
  }
  if (t->count == t->cap) {
    const size_t cap = t->cap ? t->cap * 2 : 8;
    tracker_entry * bigger = gtext_allocator_realloc(&t->alloc, t->entries, cap * sizeof *bigger);
    if (!bigger) {
      return GTEXT_CSS_E_OOM;
    }
    t->entries = bigger;
    t->cap = cap;
  }
  tracker_entry fresh;
  memset(&fresh, 0, sizeof fresh);
  fresh.element = element;
  fresh.key = gtext_allocator_malloc(&t->alloc, key_length + 1);
  if (!fresh.key) {
    return GTEXT_CSS_E_OOM;
  }
  if (key_length) {
    memcpy(fresh.key, key, key_length);
  }
  fresh.key[key_length] = '\0';
  fresh.key_length = key_length;
  fresh.element_seq = 0;
  for (size_t i = 0; i < t->count; i++) {
    if (t->entries[i].element == element) {
      fresh.element_seq = t->entries[i].element_seq;
      break;
    }
  }
  if (!fresh.element_seq) {
    fresh.element_seq = ++t->seq;
  }
  fresh.display = display_name(&t->alloc, pseudo, pseudo_length, &fresh.display_length);
  GTEXT_CSS_Status st = fresh.display ? gtext_css_transition_set_new(&t->alloc, &fresh.set) : GTEXT_CSS_E_OOM;
  if (st == GTEXT_CSS_OK) {
    st = gtext_anim_css_set_new(&t->alloc, &fresh.anims);
  }
  if (st != GTEXT_CSS_OK) {
    gtext_css_transition_set_free(fresh.set);
    gtext_allocator_free(&t->alloc, fresh.key);
    gtext_allocator_free(&t->alloc, fresh.display);
    return st;
  }
  t->entries[t->count] = fresh;
  *out = &t->entries[t->count++];
  return GTEXT_CSS_OK;
}

static void note_ids(GTEXT_CSSOM_Transition_Tracker * t, const tracker_entry * e) {
  uint64_t last = gtext_css_transition_set_last_id(e->set);
  const uint64_t anim_last = gtext_anim_css_set_last_id(e->anims);
  if (anim_last > last) {
    last = anim_last;
  }
  if (last > t->id_high) {
    t->id_high = last;
  }
}

/// Move an entry whose transitions were cancelled to the retired ones when the next frame owes events for them, else release it.
static GTEXT_CSS_Status retire_or_release(GTEXT_CSSOM_Transition_Tracker * t, tracker_entry * e) {
  size_t ne, nb, na, nab;
  gtext_css_transition_set_frame_bound(e->set, &ne, &nb);
  gtext_anim_css_set_frame_bound(e->anims, &na, &nab);
  if (!ne && !na) {
    entry_release(t, e);
    return GTEXT_CSS_OK;
  }
  if (t->nretired == t->capretired) {
    const size_t cap = t->capretired ? t->capretired * 2 : 4;
    tracker_entry * bigger = gtext_allocator_realloc(&t->alloc, t->retired, cap * sizeof *bigger);
    if (!bigger) {
      return GTEXT_CSS_E_OOM;
    }
    t->retired = bigger;
    t->capretired = cap;
  }
  gtext_css_computed_free(e->before);
  e->before = NULL;
  t->retired[t->nretired++] = *e;
  memset(e, 0, sizeof *e);
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_cssom_transition_tracker_forget(GTEXT_CSSOM_Transition_Tracker * tracker, const void * element, size_t * gone) {
  if (gone) {
    *gone = 0;
  }
  if (!tracker || !element) {
    return GTEXT_CSS_E_INVALID;
  }
  /* "If an element is no longer in the document, implementations must cancel any running transitions on it": the cancellations are the element's events, which the next frame reports. */
  size_t room = 0;
  for (size_t i = 0; i < tracker->count; i++) {
    if (tracker->entries[i].element == element) {
      room++;
    }
  }
  if (tracker->nretired + room > tracker->capretired) {
    size_t cap = tracker->capretired ? tracker->capretired : 4;
    while (cap < tracker->nretired + room) {
      cap *= 2;
    }
    tracker_entry * bigger = gtext_allocator_realloc(&tracker->alloc, tracker->retired, cap * sizeof *bigger);
    if (!bigger) {
      return GTEXT_CSS_E_OOM;
    }
    tracker->retired = bigger;
    tracker->capretired = cap;
  }
  /* each entry is forgotten whole (cancelled, then moved or released, which cannot fail now that the room is reserved), so a failure of a later one leaves the earlier ones forgotten and the tracker consistent */
  size_t n = 0;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  for (size_t i = 0; i < tracker->count && st == GTEXT_CSS_OK;) {
    if (tracker->entries[i].element != element) {
      i++;
      continue;
    }
    st = gtext_css_transition_set_cancel_all(tracker->entries[i].set, tracker->time_ms);
    if (st == GTEXT_CSS_OK) {
      st = gtext_anim_css_set_cancel_all(tracker->entries[i].anims, tracker->time_ms);
    }
    if (st != GTEXT_CSS_OK) {
      break;
    }
    note_ids(tracker, &tracker->entries[i]);
    (void)retire_or_release(tracker, &tracker->entries[i]);   /* the room is reserved */
    memmove(&tracker->entries[i], &tracker->entries[i + 1], (tracker->count - i - 1) * sizeof *tracker->entries);
    tracker->count--;
    n++;
  }
  if (n) {
    tracker->version++;
  }
  if (gone) {
    *gone = n;
  }
  return st;
}

/// The flow that says which button of a scroll container `::scroll-button(up)` is: the one of the originating element as of the last style change event the tracker saw for it (the initial flow
/// before there was one, and no pseudo-element has a set before there is one).
static GTEXT_CSS_Flow origin_flow(GTEXT_CSSOM_Transition_Tracker * t, const void * element) {
  const tracker_entry * e = entry_find(t, element, "", 0);
  if (e && e->before) {
    return gtext_css_computed_flow(e->before);
  }
  const GTEXT_CSS_Flow initial = {GTEXT_CSS_WRITING_MODE_HORIZONTAL_TB, GTEXT_CSS_DIRECTION_LTR, GTEXT_CSS_TEXT_ORIENTATION_MIXED};
  return initial;
}

/// The name that keys a pseudo-element: the canonical name of its one pseudo-element selector, and for `::scroll-button()` the button, so that `(up)` and `(block-start)` of one scroll container
/// are the one pseudo-element they are: "Four distinct ::scroll-button() pseudo-elements can exist on a scroll container, each associated with a flow-relative direction" (CSS Overflow 5).
/// `buf` holds the key of a button.
static void pseudo_key(const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Flow * flow, char * buf, size_t cap, const char ** key, size_t * length) {
  *key = "";
  *length = 0;
  if (pseudo && pseudo->count == 1 && pseudo->complex[0].compound_count == 1 && pseudo->complex[0].compounds[0].simple_count == 1) {
    const GTEXT_CSS_Simple * s = &pseudo->complex[0].compounds[0].simples[0];
    *key = s->name.data ? s->name.data : "";
    *length = s->name.data ? s->name.length : 0;
    if (s->pseudo == GTEXT_CSS_SEL_PE_SCROLL_BUTTON_FN && flow) {
      const int slot = css_scroll_button_slot(s, flow);
      if (slot >= 0) {
        /* the slot is a button of the four, 0..3: written by hand because src/css reaches no C library for a number */
        static const char prefix[] = "scroll-button(";
        const size_t n = sizeof prefix - 1 + 2;
        if (slot <= 3 && n < cap) {
          memcpy(buf, prefix, sizeof prefix - 1);
          buf[sizeof prefix - 1] = (char)('0' + slot);
          buf[sizeof prefix] = ')';
          buf[n] = '\0';
          *key = buf;
          *length = n;
        }
      }
    }
  }
}

GTEXT_CSS_Status gtext_cssom_transition_tracker_lookup(GTEXT_CSSOM_Transition_Tracker * tracker, const void * element, const GTEXT_CSS_Selector_List * pseudo,
    const GTEXT_CSS_Transition_Set ** set, double * time_ms) {
  if (!tracker || !set || !time_ms) {
    return GTEXT_CSS_E_INVALID;
  }
  const char * key;
  size_t kl;
  char buf[32];
  const GTEXT_CSS_Flow flow = pseudo ? origin_flow(tracker, element) : (GTEXT_CSS_Flow){GTEXT_CSS_WRITING_MODE_HORIZONTAL_TB, GTEXT_CSS_DIRECTION_LTR, GTEXT_CSS_TEXT_ORIENTATION_MIXED};
  pseudo_key(pseudo, &flow, buf, sizeof buf, &key, &kl);
  tracker_entry * e = entry_find(tracker, element, key, kl);
  *set = e && gtext_css_transition_set_running_count(e->set) ? e->set : NULL;
  *time_ms = tracker->time_ms;
  return GTEXT_CSS_OK;
}

/// Whether a style says its element is not being rendered (Transitions 2): `display: none` (the element has no box, and neither has anything below it), and `display: contents` only under the
/// reading that says it is not (css_readings.h, GTEXT_CSS_READING_DISPLAY_CONTENTS_RENDERED).
static bool style_is_not_rendered(css_core * core, const GTEXT_CSS_Computed_Style * style) {
  const GTEXT_CSS_Property_Id display = gtext_css_registry_find_property(core->registry, "display", 7);
  const GTEXT_CSS_Value * root = display ? gtext_css_computed_root(style, display) : NULL;
  if (!root || root->kind != GTEXT_CSS_VAL_KEYWORD) {
    return false;
  }
  if (root->text.length == 4 && memcmp(root->text.data, "none", 4) == 0) {
    return true;
  }
  return !GTEXT_CSS_READING_DISPLAY_CONTENTS_RENDERED && root->text.length == 8 && memcmp(root->text.data, "contents", 8) == 0;
}

static bool ascii_ieq(const char * a, const char * lower, size_t n) {
  for (size_t i = 0; i < n; i++) {
    const char c = a[i] >= 'A' && a[i] <= 'Z' ? (char)(a[i] + 32) : a[i];
    if (c != lower[i]) {
      return false;
    }
  }
  return true;
}

/// Whether `display` computes to a list item (`list-item`, alone or among the keywords of the two-value form).
static bool display_is_list_item(css_core * core, const GTEXT_CSS_Computed_Style * style) {
  const GTEXT_CSS_Property_Id display = gtext_css_registry_find_property(core->registry, "display", 7);
  const GTEXT_CSS_Value * root = display ? gtext_css_computed_root(style, display) : NULL;
  if (!root) {
    return false;
  }
  const size_t n = root->kind == GTEXT_CSS_VAL_LIST ? root->child_count : 1;
  for (size_t i = 0; i < n; i++) {
    const GTEXT_CSS_Value * v = root->kind == GTEXT_CSS_VAL_LIST ? &root->children[i] : root;
    if (v->kind == GTEXT_CSS_VAL_KEYWORD && v->text.length == 9 && memcmp(v->text.data, "list-item", 9) == 0) {
      return true;
    }
  }
  return false;
}

/// Whether a pseudo-element is not generated, so that it is not being rendered and its running transitions are cancelled ("implementations must also cancel any running transitions on elements that are
/// no longer being rendered", Transitions 2). `::before` and `::after` are generated only if `content` computes to something other than `normal` or `none` (CSS Pseudo-Elements 4: "the element is
/// generated only if the content property computes to a value other than normal or none"), and `::marker` only for a list item ("the marker pseudo-element ... is generated by list items": the pinned
/// `non-rendered-element-004.tentative.html`, which changes the parent's `display` from `list-item` to `block`). `after` is the pseudo-element's after-change style.
static GTEXT_CSS_Status pseudo_not_generated(GTEXT_CSSOM_Transition_Tracker * tracker, css_core * core, const void * element, const GTEXT_CSS_Computed_Style * after, const char * pseudo,
    size_t pseudo_length, bool * not_generated) {
  *not_generated = false;
  size_t at = 0;
  while (at < pseudo_length && pseudo[at] == ':') {
    at++;
  }
  const size_t n = pseudo_length - at;
  const bool before = n == 6 && ascii_ieq(pseudo + at, "before", 6);
  const bool trailing = n == 5 && ascii_ieq(pseudo + at, "after", 5);
  const bool marker = n == 6 && ascii_ieq(pseudo + at, "marker", 6);
  if (marker) {
    GTEXT_CSS_Computed_Style * owner = NULL;
    const GTEXT_CSS_Status st = gtext_cssom_document_after_change_style(tracker->document, element, NULL, 0, &owner);
    if (st == GTEXT_CSS_OK) {
      *not_generated = owner && !display_is_list_item(core, owner);
    }
    gtext_css_computed_free(owner);
    return st;
  }
  if (!before && !trailing) {
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Property_Id content = gtext_css_registry_find_property(core->registry, "content", 7);
  const GTEXT_CSS_Value * root = content ? gtext_css_computed_root(after, content) : NULL;
  if (root && root->kind == GTEXT_CSS_VAL_KEYWORD) {
    *not_generated = (root->text.length == 4 && memcmp(root->text.data, "none", 4) == 0) || (root->text.length == 6 && memcmp(root->text.data, "normal", 6) == 0);
  }
  return GTEXT_CSS_OK;
}

/// Whether the entry has a running transition of `display`.
static bool entry_transitions_display(GTEXT_CSSOM_Transition_Tracker * t, css_core * core, const void * element, const char * key, size_t key_length) {
  const tracker_entry * e = entry_find(t, element, key, key_length);
  const GTEXT_CSS_Property_Id display = gtext_css_registry_find_property(core->registry, "display", 7);
  GTEXT_CSS_Transition_Info info;
  for (size_t i = 0; e && display && gtext_css_transition_set_running_at(e->set, i, &info); i++) {
    if (info.property == display) {
      return true;
    }
  }
  return false;
}

/// An element (key NULL) or one pseudo-element that is not being rendered: its running transitions are cancelled, its completed ones removed, and it has no before-change style for the next event.
static GTEXT_CSS_Status tracker_unrender(GTEXT_CSSOM_Transition_Tracker * t, const void * element, const char * key, size_t key_length) {
  for (size_t i = 0; i < t->count; i++) {
    tracker_entry * e = &t->entries[i];
    if (e->element != element || (key && !(e->key_length == key_length && (key_length == 0 || memcmp(e->key, key, key_length) == 0)))) {
      continue;
    }
    const uint64_t was = gtext_css_transition_set_version(e->set), was_anims = gtext_anim_css_set_version(e->anims);
    /* the arrays of the animations' update first (a failure to make them changes nothing), then the transitions, then the animations */
    GTEXT_CSS_Status st = gtext_anim_css_set_reserve(e->anims, NULL);
    if (st == GTEXT_CSS_OK) {
      st = gtext_css_transition_set_cancel_all(e->set, t->time_ms);
    }
    if (st == GTEXT_CSS_OK) {
      /* "terminate running animations with this owning element" when its display is none */
      st = gtext_anim_css_set_cancel_all(e->anims, t->time_ms);
    }
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    if (gtext_css_transition_set_version(e->set) != was || gtext_anim_css_set_version(e->anims) != was_anims) {
      t->version++;
    }
    gtext_css_computed_free(e->before);
    e->before = NULL;
  }
  return GTEXT_CSS_OK;
}

/// One style change event of one element or pseudo-element: update its set against the style of the previous event, and keep this one.
/// The element (or pseudo-element) a style change event is for, for the before-change style of a property whose transition script replaced the effect of.
typedef struct {
  GTEXT_CSSOM_Transition_Tracker * t;
  const void * element;
  const char * pseudo;   ///< "" for the element.
  size_t pseudo_length;
} tracker_bc;

/// The before-change style of the event for one property (css_before_change_fn): the style of the element as it is shown at the time of the event (its animations, the effects script gave its
/// transitions, the running transitions) with `underlying` as the property's value under its animations, which is the previous event's.
static GTEXT_CSS_Status tracker_before_change(void * user, GTEXT_CSS_Property_Id id, const char * name, size_t name_length, const char * underlying, size_t underlying_length,
    GTEXT_CSS_Computed_Style ** out) {
  const tracker_bc * bc = user;
  css_core * core = css_document_core(bc->t->document);
  const struct css_before_change_request r = {bc->element, bc->pseudo_length != 0, id, name, name_length, underlying, underlying_length};
  const struct css_before_change_request * was = core->before_change;
  core->before_change = &r;
  const GTEXT_CSS_Status st = css_document_effect_style(bc->t->document, bc->element, bc->pseudo_length ? bc->pseudo : NULL, bc->pseudo_length, out);
  core->before_change = was;
  return st;
}

/// The host's measure of the timeline of an effect of one entry, for the set of that entry: the question is `animation_progress` of the layout interface, asked about the entry's element and pseudo-element.
typedef struct {
  GTEXT_CSSOM_Transition_Tracker * t;
  const void * element;
  const char * pseudo;                 ///< The pseudo-element's name with its colons, or NULL for the element.
  size_t pseudo_length;
} tracker_measure;

static GTEXT_CSS_Status tracker_measure_fn(void * user, const GTEXT_CSS_Anim_Effect * effect, GTEXT_Anim_Timeline * timeline, bool * known) {
  const tracker_measure * m = user;
  css_core * core = css_document_core(m->t->document);
  *known = false;
  if (!core->has_layout || !core->layout.animation_progress) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Selector_List * list = NULL;
  bool null_obj = false;
  GTEXT_CSS_Status st = parse_pseudo(core, m->pseudo, m->pseudo_length, &list, &null_obj);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (!null_obj) {
    st = core->layout.animation_progress(core->layout.user, m->element, list, effect, timeline, known);
  }
  gtext_css_selector_list_free(list);
  return st;
}

static GTEXT_CSS_Status tracker_step(GTEXT_CSSOM_Transition_Tracker * t, const void * element, const char * key, size_t key_length, const char * pseudo, size_t pseudo_length,
    GTEXT_CSS_Computed_Style * after) {
  tracker_entry * e = NULL;
  GTEXT_CSS_Status st = entry_get(t, element, key, key_length, pseudo, pseudo_length, &e);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  const uint64_t was = gtext_css_transition_set_version(e->set);
  /* the ids of the sets of one tracker are one numbering: whatever another element's set gave since this one was made is behind it (an Animation is found by its id) */
  gtext_css_transition_set_start_ids_after(e->set, t->id_high);
  gtext_anim_css_set_start_ids_after(e->anims, t->id_high);
  /* a style made in another context (the registrations of the document changed between the two events) is not comparable: it is as if the element had no before-change style */
  const GTEXT_CSS_Computed_Style * before = e->before && e->before->cc == after->cc ? e->before : NULL;
  GTEXT_CSS_Computed_Style * starting = NULL;
  if (!before) {
    /* Transitions 2, "@starting-style": "If an element does not have a before-change style for a given style change event, the starting style is used instead of the before-change style to
       compare with the after-change style". Only a document with an `@starting-style` rule has one that can differ from the after-change style, so only it pays for the second style. */
    css_core * core = css_document_core(t->document);
    const GTEXT_CSS_Rule_Index * index = NULL;
    st = css_index_current(core, &index);
    if (st == GTEXT_CSS_OK && gtext_css_rule_index_has_starting_style(index)) {
      st = gtext_cssom_document_starting_style(t->document, element, pseudo_length ? pseudo : NULL, pseudo_length, &starting);
      before = starting;
    }
    if (st != GTEXT_CSS_OK) {
      gtext_css_computed_free(starting);
      return st;
    }
  }
  /* what the animations' update of this event needs, made before the transitions' update changes anything: a failure to make it leaves the element as it was (the update of the transitions is whole or
     not at all, and so is this event up to the allocations the animations' own update makes for the animations it starts) */
  GTEXT_CSS_Anim_List * list = NULL;
  css_core * core = css_document_core(t->document);
  if (st == GTEXT_CSS_OK && css_core_has_keyframes(core)) {
    st = gtext_css_anim_list_from_style(after, &t->alloc, &list);
    if (st == GTEXT_CSS_E_UNSUPPORTED) {
      st = GTEXT_CSS_OK;   /* a registry with no `animation-name`: no animations */
      list = NULL;
    }
  }
  if (st == GTEXT_CSS_OK) {
    st = gtext_anim_css_set_reserve(e->anims, list);
  }
  if (st != GTEXT_CSS_OK) {
    gtext_css_anim_list_free(list);
    gtext_css_computed_free(starting);
    return st;
  }
  tracker_bc bc = {t, element, pseudo, pseudo_length};
  st = css_transitions_update_with(after->cc, e->set, before, after, t->time_ms, tracker_before_change, &bc, NULL);
  gtext_css_computed_free(starting);
  if (st != GTEXT_CSS_OK) {
    gtext_css_anim_list_free(list);
    return st;
  }
  note_ids(t, e);   /* the ids the update gave are taken, whether or not what follows it in this event succeeds */
  if (gtext_css_transition_set_version(e->set) != was) {
    t->version++;
  }
  /* the CSS animations of the element, from the `animation-*` properties of the after-change style: made, updated and cancelled by the same event (CSS Animations 2, "Animations"), from the list and
     with the arrays made above. A failure here (an allocation of the update for an animation it starts) leaves the transitions updated and `before` unchanged: a retry runs the same update again, which a
     transition already running to the same end value takes as no change. */
  {
    const uint64_t was_anims = gtext_anim_css_set_version(e->anims);
    /* an animation on a scroll or view timeline asks the caller's layout for the timeline (`animation_progress`) when it is made or changes its timeline */
    tracker_measure mc = {t, element, pseudo_length ? e->display : NULL, pseudo_length ? e->display_length : 0};
    gtext_anim_css_set_host(e->anims, tracker_measure_fn, &mc);
    st = gtext_anim_css_set_update(e->anims, list, css_core_keyframes_for(core, gtext_css_computed_animation_context(after)), t->time_ms, NULL);
    gtext_anim_css_set_host(e->anims, NULL, NULL);
    gtext_css_anim_list_free(list);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    if (gtext_anim_css_set_version(e->anims) != was_anims) {
      t->version++;
    }
  }
  note_ids(t, e);
  gtext_css_computed_free(e->before);
  e->before = gtext_css_computed_retain(after);
  return GTEXT_CSS_OK;
}

bool gtext_cssom_transition_tracker_pseudo_possible(GTEXT_CSSOM_Transition_Tracker * tracker, const void * element, const char * pseudo, size_t pseudo_length) {
  if (!tracker || !element || !pseudo || !pseudo_length) {
    return true;
  }
  size_t at = 0;
  while (at < pseudo_length && pseudo[at] == ':') {
    at++;
  }
  const size_t n = pseudo_length - at;
  const bool before = n == 6 && ascii_ieq(pseudo + at, "before", 6);
  const bool trailing = n == 5 && ascii_ieq(pseudo + at, "after", 5);
  const bool marker = n == 6 && ascii_ieq(pseudo + at, "marker", 6);
  if (!before && !trailing && !marker) {
    return true;   /* another pseudo-element: not the ones this answers for */
  }
  css_core * core = css_document_core(tracker->document);
  const GTEXT_CSS_Rule_Index * index = NULL;
  if (css_index_current(core, &index) != GTEXT_CSS_OK || !index || gtext_css_rule_index_has_pseudo_element_rules(index)) {
    return true;
  }
  for (size_t i = 0; i < tracker->count; i++) {
    if (tracker->entries[i].element == element && tracker->entries[i].key_length) {
      return true;   /* it has been flushed before (a rule that is gone since): its running transitions and its before-change style are to be ended or kept */
    }
  }
  if (!marker) {
    return false;
  }
  /* `::marker` of a list item is generated whatever the rules say: its before-change style is what a rule inserted later transitions from */
  GTEXT_CSS_Computed_Style * owner = NULL;
  const GTEXT_CSS_Status st = gtext_cssom_document_after_change_style(tracker->document, element, NULL, 0, &owner);
  const bool item = st != GTEXT_CSS_OK || (owner && display_is_list_item(core, owner));
  gtext_css_computed_free(owner);
  return item;
}

GTEXT_CSS_Status gtext_cssom_transition_tracker_flush(GTEXT_CSSOM_Transition_Tracker * tracker, const void * element, const char * pseudo, size_t pseudo_length) {
  if (!tracker || !element || (!pseudo && pseudo_length)) {
    return GTEXT_CSS_E_INVALID;
  }
  css_core * core = css_document_core(tracker->document);
  if (!core->config.element_interface) {
    return GTEXT_CSS_E_UNSUPPORTED;
  }
  /* the chain from the root, each element's after-change style made from its parent's */
  const void ** chain = NULL;
  size_t n = 0, cap = 0;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  core->in_callback++;
  for (const void * e = element; e && st == GTEXT_CSS_OK;) {
    if (n == cap) {
      const size_t grown = cap ? cap * 2 : 16;
      const void ** bigger = gtext_allocator_realloc(&tracker->alloc, (void *)chain, grown * sizeof *chain);
      if (!bigger) {
        st = GTEXT_CSS_E_OOM;
        break;
      }
      chain = bigger;
      cap = grown;
    }
    if (n >= MAX_CHAIN) {
      st = GTEXT_CSS_E_LIMIT_ELEMENTS;
      break;
    }
    chain[n++] = e;
    const void * up = NULL;
    st = parent_of(core, e, &up);
    e = up;
  }
  core->in_callback--;
  GTEXT_CSS_Flow element_flow = {GTEXT_CSS_WRITING_MODE_HORIZONTAL_TB, GTEXT_CSS_DIRECTION_LTR, GTEXT_CSS_TEXT_ORIENTATION_MIXED};   /* the originating element's, for a pseudo-element's key */
  bool hidden = false;   /* an element with `display: none` has no box, and neither has anything below it */
  GTEXT_CSS_Computed_Style * above = NULL;   /* the after-change style of the element above the one being made, and the state of the tracker it was made in */
  uint64_t above_version = 0;
  size_t above_count = 0;
  for (size_t i = n; st == GTEXT_CSS_OK && i-- > 0;) {
    /* each element's own after-change style: the chain above it is computed again, which keeps this call free of any cache the shown styles use. The step of the element above may have changed what
       the styles are made from (an animation it began is sampled in its style and inherited from it, and an element the tracker had not seen has a time only from its entry on): the version and the
       number of entries of the tracker say so, and when neither moved the style that was made for it is the style the chain would make again, which is not made again. */
    GTEXT_CSS_Computed_Style * after = NULL;
    const bool reuse = above && above_version == tracker->version && above_count == tracker->count;
    above_version = tracker->version;
    above_count = tracker->count;
    st = hidden ? GTEXT_CSS_OK : after_change_style_from(tracker->document, chain[i], NULL, 0, false, false, NULL, reuse ? above : NULL, &after);
    if (st == GTEXT_CSS_OK && after && i == 0) {
      element_flow = gtext_css_computed_flow(after);
    }
    if (st == GTEXT_CSS_OK && after) {
      st = tracker_step(tracker, chain[i], "", 0, "", 0, after);
      /* an after-change style with `display: none` is not rendered unless a transition of `display` (`allow-discrete`, Transitions 2) is holding the element: "Transitions and animations should not
         occur on display:none elements" (the pinned `display-none-no-animations.html`), but the element that fades out and then goes away is being rendered while it does */
      bool unrendered = st == GTEXT_CSS_OK && style_is_not_rendered(core, after) && !entry_transitions_display(tracker, core, chain[i], "", 0);
      if (unrendered) {
        /* the `display: none` may be the value of an animation of `display` at the moment (CSS Display 4: `display` animates from or to `none` and the element is rendered for the animation, which the page
           display-none-to-display-block-dont-cancel holds): only a `none` of the cascade is "not being rendered" */
        GTEXT_CSS_Computed_Style * declared = NULL;
        st = css_document_declared_style(tracker->document, chain[i], NULL, 0, &declared);
        unrendered = st == GTEXT_CSS_OK && (!declared || style_is_not_rendered(core, declared));
        gtext_css_computed_free(declared);
      }
      if (st == GTEXT_CSS_OK && unrendered) {
        hidden = true;
        st = tracker_unrender(tracker, chain[i], NULL, 0);
      }
    }
    else if (st == GTEXT_CSS_OK) {
      /* an element that is not rendered: "Transitions and animations should not occur on display:none elements" (the pinned `display-none-no-animations.html`), and "implementations must also
         cancel any running transitions on elements that are no longer being rendered and remove transitions on them from the set of completed transitions" (Transitions 2); with no
         before-change style, since it has none when it is rendered again */
      hidden = true;
      st = tracker_unrender(tracker, chain[i], NULL, 0);
    }
    gtext_css_computed_free(above);
    above = after;
  }
  gtext_css_computed_free(above);
  gtext_allocator_free(&tracker->alloc, (void *)chain);
  if (st == GTEXT_CSS_OK && pseudo && pseudo_length && gtext_cssom_transition_tracker_pseudo_possible(tracker, element, pseudo, pseudo_length)) {
    GTEXT_CSS_Computed_Style * after = NULL;
    st = hidden ? GTEXT_CSS_OK : gtext_cssom_document_after_change_style(tracker->document, element, pseudo, pseudo_length, &after);
    bool none = st == GTEXT_CSS_OK && after && style_is_not_rendered(core, after);
    if (st == GTEXT_CSS_OK && after && !none) {
      st = pseudo_not_generated(tracker, core, element, after, pseudo, pseudo_length, &none);
    }
    if (st == GTEXT_CSS_OK && after) {
      GTEXT_CSS_Selector_List * list = NULL;
      bool null_obj = false;
      st = parse_pseudo(core, pseudo, pseudo_length, &list, &null_obj);
      if (st == GTEXT_CSS_OK && list) {
        const char * key;
        size_t kl;
        char buf[32];
        pseudo_key(list, &element_flow, buf, sizeof buf, &key, &kl);
        st = tracker_step(tracker, element, key, kl, pseudo, pseudo_length, after);
        if (st == GTEXT_CSS_OK && none && !entry_transitions_display(tracker, core, element, key, kl)) {
          st = tracker_unrender(tracker, element, key, kl);
        }
      }
      gtext_css_selector_list_free(list);
    }
    else if (st == GTEXT_CSS_OK) {
      /* a pseudo-element that is not generated is not being rendered */
      GTEXT_CSS_Selector_List * list = NULL;
      bool null_obj = false;
      st = parse_pseudo(core, pseudo, pseudo_length, &list, &null_obj);
      if (st == GTEXT_CSS_OK && list) {
        const char * key;
        size_t kl;
        char buf[32];
        pseudo_key(list, &element_flow, buf, sizeof buf, &key, &kl);
        st = tracker_unrender(tracker, element, key, kl);
      }
      gtext_css_selector_list_free(list);
    }
    gtext_css_computed_free(after);
  }
  return st;
}

/* ---- the events of the tracker ------------------------------------------------------------------------------------------------------------------- */

struct GTEXT_CSSOM_Transition_Events {
  GTEXT_Allocator alloc;
  GTEXT_CSS_Transition_Events * list;
  const void ** element;      ///< For each event.
  size_t * owner;             ///< For each event: the entry's index among the owners (below).
  size_t n, cap;
  char ** names;              ///< The `pseudoElement` of each owner (owned).
  size_t * name_lengths;
  size_t nowners;
};

void gtext_cssom_transition_events_free(GTEXT_CSSOM_Transition_Events * events) {
  if (!events) {
    return;
  }
  for (size_t i = 0; i < events->nowners; i++) {
    gtext_allocator_free(&events->alloc, events->names[i]);
  }
  GTEXT_Allocator a = events->alloc;
  gtext_css_transition_events_free(events->list);
  gtext_allocator_free(&a, events->element);
  gtext_allocator_free(&a, events->owner);
  gtext_allocator_free(&a, events->names);
  gtext_allocator_free(&a, events->name_lengths);
  gtext_allocator_free(&a, events);
}

size_t gtext_cssom_transition_events_count(const GTEXT_CSSOM_Transition_Events * events) {
  return events ? events->n : 0;
}

bool gtext_cssom_transition_events_at(const GTEXT_CSSOM_Transition_Events * events, size_t index, GTEXT_CSSOM_Transition_Event * out) {
  if (!events || !out || index >= events->n || !gtext_css_transition_events_at(events->list, index, &out->event)) {
    return false;
  }
  out->element = events->element[index];
  out->pseudo_element = (GTEXT_CSS_String){events->names[events->owner[index]], events->name_lengths[events->owner[index]]};
  return true;
}

/// The place of a pseudo-element among those of one element (Transitions 2, "Animation composite order"): the element, `::marker`, `::before`, any other by the codepoints of its name, `::after`.
static int pseudo_rank(const tracker_entry * e) {
  if (e->display_length == 0) {
    return 0;
  }
  static const char * const fixed[] = {"::marker", "::before", "::after"};
  static const int rank[] = {1, 2, 4};
  for (size_t k = 0; k < 3; k++) {
    const size_t n = strlen(fixed[k]);
    if (e->display_length == n) {
      size_t i = 0;
      while (i < n && (e->display[i] | 0x20) == (fixed[k][i] | 0x20)) {
        i++;
      }
      if (i == n) {
        return rank[k];
      }
    }
  }
  return 3;
}

static bool entry_after(const tracker_entry * a, const tracker_entry * b) {
  if (a->element_seq != b->element_seq) {
    return a->element_seq > b->element_seq;
  }
  const int ra = pseudo_rank(a), rb = pseudo_rank(b);
  if (ra != rb) {
    return ra > rb;
  }
  const size_t m = a->display_length < b->display_length ? a->display_length : b->display_length;
  const int c = m ? memcmp(a->display, b->display, m) : 0;
  return c ? c > 0 : a->display_length > b->display_length;
}

GTEXT_CSS_Status gtext_cssom_transition_tracker_events(GTEXT_CSSOM_Transition_Tracker * tracker, GTEXT_CSSOM_Transition_Events ** out) {
  if (!tracker || !out) {
    return GTEXT_CSS_E_INVALID;
  }
  *out = NULL;
  /* the entries that have something to report, in the composite order of their owners: by element (the order the tracker first saw it in: a flush brings an element's ancestors in before it), then
     the pseudo-element's place; the order of the elements is not the tree order of the document, which the library does not see, and a caller that needs it sorts the events by element */
  const size_t total = tracker->count + tracker->nretired;
  const tracker_entry ** order = gtext_allocator_calloc(&tracker->alloc, total ? total : 1, sizeof *order);
  if (!order) {
    return GTEXT_CSS_E_OOM;
  }
  size_t m = 0, need_events = 0, need_names = 0;
  for (size_t i = 0; i < total; i++) {
    const tracker_entry * e = i < tracker->count ? &tracker->entries[i] : &tracker->retired[i - tracker->count];
    size_t ne, nb;
    gtext_css_transition_set_frame_bound(e->set, &ne, &nb);
    if (ne) {
      size_t j = m++;
      while (j > 0 && entry_after(order[j - 1], e)) {
        order[j] = order[j - 1];
        j--;
      }
      order[j] = e;
      need_events += ne;
      need_names += nb;
    }
  }
  GTEXT_CSSOM_Transition_Events * ev = gtext_allocator_calloc(&tracker->alloc, 1, sizeof *ev);
  GTEXT_CSS_Status st = ev ? GTEXT_CSS_OK : GTEXT_CSS_E_OOM;
  if (ev) {
    ev->alloc = tracker->alloc;
    st = gtext_css_transition_events_new(&tracker->alloc, &ev->list);
  }
  if (st == GTEXT_CSS_OK) {
    st = gtext_css_transition_events_reserve(ev->list, need_events, need_names);
  }
  if (st == GTEXT_CSS_OK) {
    ev->element = gtext_allocator_calloc(&tracker->alloc, need_events ? need_events : 1, sizeof *ev->element);
    ev->owner = gtext_allocator_calloc(&tracker->alloc, need_events ? need_events : 1, sizeof *ev->owner);
    ev->names = gtext_allocator_calloc(&tracker->alloc, m ? m : 1, sizeof *ev->names);
    ev->name_lengths = gtext_allocator_calloc(&tracker->alloc, m ? m : 1, sizeof *ev->name_lengths);
    if (!ev->element || !ev->owner || !ev->names || !ev->name_lengths) {
      st = GTEXT_CSS_E_OOM;
    }
  }
  /* what the sort by scheduled event time needs, so that nothing can fail once the sets have moved on */
  size_t * from = NULL;
  void * scratch = NULL;
  const void ** element2 = NULL;
  size_t * owner2 = NULL;
  if (st == GTEXT_CSS_OK) {
    from = gtext_allocator_calloc(&tracker->alloc, need_events ? need_events : 1, sizeof *from);
    scratch = gtext_allocator_malloc(&tracker->alloc, css_transition_events_sort_bytes(need_events) + 1);
    element2 = gtext_allocator_calloc(&tracker->alloc, need_events ? need_events : 1, sizeof *element2);
    owner2 = gtext_allocator_calloc(&tracker->alloc, need_events ? need_events : 1, sizeof *owner2);
    if (!from || !scratch || !element2 || !owner2) {
      st = GTEXT_CSS_E_OOM;
    }
  }
  for (size_t i = 0; i < m && st == GTEXT_CSS_OK; i++) {
    ev->names[i] = gtext_allocator_malloc(&tracker->alloc, order[i]->display_length + 1);
    if (!ev->names[i]) {
      st = GTEXT_CSS_E_OOM;
      break;
    }
    if (order[i]->display_length) {
      memcpy(ev->names[i], order[i]->display, order[i]->display_length);
    }
    ev->names[i][order[i]->display_length] = '\0';
    ev->name_lengths[i] = order[i]->display_length;
    ev->nowners = i + 1;
  }
  /* the Animations that hold transitions get the room for the notes and events a frame makes in them, so that no frame below can fail */
  for (size_t i = 0; i < m && st == GTEXT_CSS_OK; i++) {
    st = gtext_css_transition_set_frame_reserve(order[i]->set);
  }
  /* everything is reserved: no frame below can fail, so the sets move on together or not at all */
  for (size_t i = 0; i < m && st == GTEXT_CSS_OK; i++) {
    const size_t before = gtext_css_transition_events_count(ev->list);
    tracker_entry * e = (tracker_entry *)order[i];
    st = tracker->frame_pending ? gtext_css_transition_set_frame_pending(e->set, tracker->time_ms, ev->list) : gtext_css_transition_set_frame(e->set, tracker->time_ms, ev->list);
    for (size_t k = before; st == GTEXT_CSS_OK && k < gtext_css_transition_events_count(ev->list); k++) {
      ev->element[k] = e->element;
      ev->owner[k] = i;
    }
  }
  gtext_allocator_free(&tracker->alloc, (void *)order);
  if (st == GTEXT_CSS_OK) {
    /* "Perform a stable sort of the animation events ... Sort the events by their scheduled event time ... Within events with equal scheduled event times, sort by their composite order": the
       list is in composite order (the order of the owners, then of each set), and a stable sort by the time keeps it between equal ones */
    css_transition_events_sort_by_time(ev->list, from, scratch);
    const size_t made = gtext_css_transition_events_count(ev->list);
    for (size_t k = 0; k < made; k++) {
      element2[k] = ev->element[from[k]];
      owner2[k] = ev->owner[from[k]];
    }
    memcpy(ev->element, element2, made * sizeof *element2);
    memcpy(ev->owner, owner2, made * sizeof *owner2);
  }
  gtext_allocator_free(&tracker->alloc, from);
  gtext_allocator_free(&tracker->alloc, scratch);
  gtext_allocator_free(&tracker->alloc, (void *)element2);
  gtext_allocator_free(&tracker->alloc, owner2);
  if (st != GTEXT_CSS_OK) {
    gtext_cssom_transition_events_free(ev);
    return st;
  }
  ev->n = gtext_css_transition_events_count(ev->list);
  ev->cap = need_events;
  /* a retired entry has told everything its transitions owed; one whose CSS animations still owe stays until they have told (css_tracker_animation_events()) */
  size_t kept = 0;
  for (size_t i = 0; i < tracker->nretired; i++) {
    size_t na, nab;
    gtext_anim_css_set_frame_bound(tracker->retired[i].anims, &na, &nab);
    if (na) {
      tracker->retired[kept++] = tracker->retired[i];
    }
    else {
      entry_release(tracker, &tracker->retired[i]);
    }
  }
  tracker->nretired = kept;
  *out = ev;
  return GTEXT_CSS_OK;
}

/* ---- the animations of the tracker --------------------------------------------------------------------------------------------------------------- */

size_t css_tracker_entry_count(const GTEXT_CSSOM_Transition_Tracker * tracker) {
  return tracker ? tracker->count : 0;
}

bool css_tracker_entry_at(const GTEXT_CSSOM_Transition_Tracker * tracker, size_t index, css_tracker_entry_view * out) {
  if (!tracker || !out || index >= tracker->count) {
    return false;
  }
  const tracker_entry * e = &tracker->entries[index];
  out->element = e->element;
  out->pseudo = e->display;
  out->pseudo_length = e->display_length;
  out->pseudo_rank = pseudo_rank(e);
  out->element_seq = e->element_seq;
  out->transitions = e->set;
  out->animations = e->anims;
  return true;
}

double css_tracker_time(const GTEXT_CSSOM_Transition_Tracker * tracker) {
  return tracker ? tracker->time_ms : 0.0;
}

GTEXT_CSS_Status css_tracker_context(GTEXT_CSSOM_Transition_Tracker * tracker, const GTEXT_CSS_Compute_Context ** ctx) {
  if (!tracker || !ctx) {
    return GTEXT_CSS_E_INVALID;
  }
  css_core * core = css_document_core(tracker->document);
  css_cmps * cs = css_cmps_get(core);
  if (!cs) {
    return GTEXT_CSS_E_OOM;
  }
  const GTEXT_CSS_Status st = ensure_context(core, cs);
  *ctx = st == GTEXT_CSS_OK ? cs->ctx : NULL;
  return st;
}

GTEXT_Anim_Status css_tracker_update_animation_timing(GTEXT_CSSOM_Transition_Tracker * tracker, const GTEXT_CSS_Registry * registry, uint64_t id, const GTEXT_Anim_Optional_Timing * input, const char * easing,
    size_t easing_length) {
  if (!tracker) {
    return GTEXT_ANIM_INVALID;
  }
  for (size_t i = 0; i < tracker->count; i++) {
    tracker_entry * e = &tracker->entries[i];
    for (size_t k = 0; k < gtext_anim_css_set_count(e->anims); k++) {
      GTEXT_Anim_Css_Info info;
      if (gtext_anim_css_set_info(e->anims, k, tracker->time_ms, &info) == GTEXT_CSS_OK && info.id == id) {
        return gtext_anim_css_set_update_timing(e->anims, registry, id, input, easing, easing_length);
      }
    }
  }
  return GTEXT_ANIM_INVALID;
}

GTEXT_CSS_Status css_tracker_bind_animation(GTEXT_CSSOM_Transition_Tracker * tracker, uint64_t id, GTEXT_Anim_Animation * animation, const void ** element, const char ** pseudo, size_t * pseudo_length) {
  if (!tracker) {
    return GTEXT_CSS_E_INVALID;
  }
  for (size_t i = 0; i < tracker->count; i++) {
    tracker_entry * e = &tracker->entries[i];
    for (size_t k = 0; k < gtext_anim_css_set_count(e->anims); k++) {
      GTEXT_Anim_Css_Info info;
      if (gtext_anim_css_set_info(e->anims, k, tracker->time_ms, &info) == GTEXT_CSS_OK && info.id == id) {
        const GTEXT_Anim_Status st = animation ? gtext_anim_css_set_bind(e->anims, id, animation, tracker->time_ms) : GTEXT_ANIM_OK;
        if (st != GTEXT_ANIM_OK) {
          return st == GTEXT_ANIM_OOM ? GTEXT_CSS_E_OOM : GTEXT_CSS_E_INVALID;
        }
        *element = e->element;
        *pseudo = e->display;
        *pseudo_length = e->display_length;
        return GTEXT_CSS_OK;
      }
    }
  }
  return GTEXT_CSS_E_INVALID;
}

GTEXT_CSS_Status css_tracker_bind_transition(GTEXT_CSSOM_Transition_Tracker * tracker, uint64_t id, GTEXT_Anim_Animation * animation, const void ** element, const char ** pseudo, size_t * pseudo_length) {
  if (!tracker) {
    return GTEXT_CSS_E_INVALID;
  }
  for (size_t i = 0; i < tracker->count; i++) {
    tracker_entry * e = &tracker->entries[i];
    GTEXT_CSS_Transition_Info info;
    for (size_t k = 0; gtext_css_transition_set_running_at(e->set, k, &info); k++) {
      if (info.id == id) {
        const GTEXT_Anim_Status st = animation ? gtext_css_transition_set_bind(e->set, id, animation, tracker->time_ms) : GTEXT_ANIM_OK;
        if (st != GTEXT_ANIM_OK) {
          return st == GTEXT_ANIM_OOM ? GTEXT_CSS_E_OOM : GTEXT_CSS_E_INVALID;
        }
        *element = e->element;
        *pseudo = e->display;
        *pseudo_length = e->display_length;
        return GTEXT_CSS_OK;
      }
    }
  }
  return GTEXT_CSS_E_INVALID;
}

GTEXT_CSS_Status css_tracker_replace(GTEXT_CSSOM_Transition_Tracker * tracker, bool transition, uint64_t id, bool has_effect) {
  if (!tracker) {
    return GTEXT_CSS_E_INVALID;
  }
  for (size_t i = 0; i < tracker->count; i++) {
    tracker_entry * e = &tracker->entries[i];
    const GTEXT_Anim_Status st = transition ? gtext_css_transition_set_replace(e->set, id) : gtext_anim_css_set_replace(e->anims, id, has_effect);
    if (st == GTEXT_ANIM_OK) {
      css_tracker_touch(tracker);
      return GTEXT_CSS_OK;
    }
  }
  return GTEXT_CSS_E_INVALID;
}

void css_tracker_detach_transition(GTEXT_CSSOM_Transition_Tracker * tracker, uint64_t id) {
  for (size_t i = 0; tracker && i < tracker->count; i++) {
    gtext_css_transition_set_detach(tracker->entries[i].set, id, tracker->time_ms);
  }
}

void css_tracker_detach_animation(GTEXT_CSSOM_Transition_Tracker * tracker, uint64_t id) {
  for (size_t i = 0; tracker && i < tracker->count; i++) {
    gtext_anim_css_set_detach(tracker->entries[i].anims, id);
  }
}

/// What the tracker reads of an effect's animation for the sampler of a style: the Animation of its record, when the animation is on a progress-based timeline.
static bool css_tracker_progress(GTEXT_CSSOM_Transition_Tracker * tracker, const void * element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Anim_Effect * effect, GTEXT_CSS_Anim_Progress * out) {
  const char * key;
  size_t kl;
  char buf[32];
  const GTEXT_CSS_Flow flow = pseudo ? origin_flow(tracker, element) : (GTEXT_CSS_Flow){GTEXT_CSS_WRITING_MODE_HORIZONTAL_TB, GTEXT_CSS_DIRECTION_LTR, GTEXT_CSS_TEXT_ORIENTATION_MIXED};
  pseudo_key(pseudo, &flow, buf, sizeof buf, &key, &kl);
  const tracker_entry * e = entry_find(tracker, element, key, kl);
  return e && gtext_anim_css_set_progress(e->anims, &effect->name, effect->index, out);
}

/// Measure the timelines of every animation of the tracker that is on a progress-based one (the half of the frame that can fail): the measures wait in the sets for the frame, or for gtext_cssom_transition_tracker_update_timelines().
static GTEXT_CSS_Status tracker_measure_all(GTEXT_CSSOM_Transition_Tracker * t) {
  for (size_t i = 0; i < t->count; i++) {
    tracker_entry * e = &t->entries[i];
    if (!gtext_anim_css_set_progress_count(e->anims)) {
      continue;
    }
    tracker_measure mc = {t, e->element, e->display_length ? e->display : NULL, e->display_length};
    gtext_anim_css_set_host(e->anims, tracker_measure_fn, &mc);
    const GTEXT_CSS_Status st = gtext_anim_css_set_measure(e->anims);
    gtext_anim_css_set_host(e->anims, NULL, NULL);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
  }
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_cssom_transition_tracker_update_timelines(GTEXT_CSSOM_Transition_Tracker * tracker) {
  if (!tracker) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_CSS_Status st = tracker_measure_all(tracker);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  size_t applied = 0;
  for (size_t i = 0; i < tracker->count; i++) {
    applied += gtext_anim_css_set_apply_timelines(tracker->entries[i].anims);
  }
  if (applied) {
    tracker->version++;
  }
  return GTEXT_CSS_OK;
}

GTEXT_Anim_Animation * css_tracker_peek_animation(GTEXT_CSSOM_Transition_Tracker * tracker, uint64_t id) {
  for (size_t i = 0; tracker && i < tracker->count; i++) {
    GTEXT_Anim_Animation * a = gtext_anim_css_set_peek(tracker->entries[i].anims, id);
    if (a) {
      return a;
    }
  }
  return NULL;
}

bool css_tracker_adopt_animation(GTEXT_CSSOM_Transition_Tracker * tracker, uint64_t id) {
  for (size_t i = 0; tracker && i < tracker->count; i++) {
    if (gtext_anim_css_set_adopt(tracker->entries[i].anims, id)) {
      return true;
    }
  }
  return false;
}

GTEXT_CSS_Status css_tracker_animation_events(GTEXT_CSSOM_Transition_Tracker * tracker, GTEXT_Anim_Events ** out) {
  if (!tracker || !out) {
    return GTEXT_CSS_E_INVALID;
  }
  *out = NULL;
  /* "Frame Calculation Details": the timelines are measured first (they can fail, and the frame must not), and the frame of each set applies what was measured before it runs the pending tasks */
  {
    const GTEXT_CSS_Status ms = tracker_measure_all(tracker);
    if (ms != GTEXT_CSS_OK) {
      return ms;
    }
  }
  /* the entries that have something to report, in the order of the transitions' events: by element (the order the tracker first saw it in), then the pseudo-element's place */
  const size_t total = tracker->count + tracker->nretired;
  const tracker_entry ** order = gtext_allocator_calloc(&tracker->alloc, total ? total : 1, sizeof *order);
  if (!order) {
    return GTEXT_CSS_E_OOM;
  }
  size_t m = 0, need_events = 0, need_names = 0, widest = 0, widest_names = 0;
  for (size_t i = 0; i < total; i++) {
    const tracker_entry * e = i < tracker->count ? &tracker->entries[i] : &tracker->retired[i - tracker->count];
    size_t ne, nb;
    gtext_anim_css_set_frame_bound(e->anims, &ne, &nb);
    if (ne) {
      size_t j = m++;
      while (j > 0 && entry_after(order[j - 1], e)) {
        order[j] = order[j - 1];
        j--;
      }
      order[j] = e;
      need_events += ne;
      need_names += nb + ne * e->display_length;
      widest = ne > widest ? ne : widest;
      widest_names = nb > widest_names ? nb : widest_names;
    }
  }
  GTEXT_Anim_Events * ev = NULL;
  GTEXT_Anim_Events * tmp = NULL;
  GTEXT_CSS_Status st = gtext_anim_events_new(&tracker->alloc, &ev) == GTEXT_ANIM_OK ? GTEXT_CSS_OK : GTEXT_CSS_E_OOM;
  if (st == GTEXT_CSS_OK) {
    st = gtext_anim_events_new(&tracker->alloc, &tmp) == GTEXT_ANIM_OK ? GTEXT_CSS_OK : GTEXT_CSS_E_OOM;
  }
  if (st == GTEXT_CSS_OK) {
    st = gtext_anim_events_reserve(ev, need_events, need_names) == GTEXT_ANIM_OK && gtext_anim_events_reserve(tmp, widest, widest_names) == GTEXT_ANIM_OK ? GTEXT_CSS_OK : GTEXT_CSS_E_OOM;
  }
  /* everything is reserved: no frame below can fail, so the sets move on together or not at all */
  for (size_t i = 0; i < m && st == GTEXT_CSS_OK; i++) {
    tracker_entry * e = (tracker_entry *)order[i];
    gtext_anim_events_clear(tmp);
    st = gtext_anim_css_set_frame(e->anims, tracker->time_ms, tmp);
    for (size_t k = 0; st == GTEXT_CSS_OK && k < gtext_anim_events_count(tmp); k++) {
      GTEXT_Anim_Event event;
      (void)gtext_anim_events_at(tmp, k, &event);
      event.element = e->element;
      event.pseudo_element = (GTEXT_CSS_String){e->display, e->display_length};
      (void)gtext_anim_events_append(ev, &event);
    }
  }
  gtext_allocator_free(&tracker->alloc, (void *)order);
  gtext_anim_events_free(tmp);
  if (st != GTEXT_CSS_OK) {
    gtext_anim_events_free(ev);
    return st;
  }
  /* a retired entry whose transitions have told everything, and whose animations now have, is released */
  size_t kept = 0;
  for (size_t i = 0; i < tracker->nretired; i++) {
    size_t ne, nb;
    gtext_css_transition_set_frame_bound(tracker->retired[i].set, &ne, &nb);
    if (ne) {
      tracker->retired[kept++] = tracker->retired[i];
    }
    else {
      entry_release(tracker, &tracker->retired[i]);
    }
  }
  tracker->nretired = kept;
  if (m) {
    tracker->version++;
  }
  *out = ev;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_cssom_transition_tracker_animation_time(GTEXT_CSSOM_Transition_Tracker * tracker, const void * element, const GTEXT_CSS_Selector_List * pseudo,
    const GTEXT_CSS_Anim_Effect * effect, double * time_ms, bool * known) {
  if (!tracker || !effect || !time_ms || !known) {
    return GTEXT_CSS_E_INVALID;
  }
  *known = false;
  const char * key;
  size_t kl;
  char buf[32];
  const GTEXT_CSS_Flow flow = pseudo ? origin_flow(tracker, element) : (GTEXT_CSS_Flow){GTEXT_CSS_WRITING_MODE_HORIZONTAL_TB, GTEXT_CSS_DIRECTION_LTR, GTEXT_CSS_TEXT_ORIENTATION_MIXED};
  pseudo_key(pseudo, &flow, buf, sizeof buf, &key, &kl);
  const tracker_entry * e = entry_find(tracker, element, key, kl);
  double ms = 0;
  if (e && gtext_anim_css_set_current_time(e->anims, &effect->name, effect->index, tracker->time_ms, &ms)) {
    *time_ms = ms;
    *known = true;
  }
  return GTEXT_CSS_OK;
}

static GTEXT_CSSOM_Decl * require_computed(GTEXT_CSSOM_Decl * decl) {
  return decl && decl->owner_kind == GTEXT_CSSOM_DECL_COMPUTED && decl->comp ? decl : NULL;
}

GTEXT_CSS_Status gtext_cssom_computed_is_empty(GTEXT_CSSOM_Decl * decl, bool * empty) {
  if (!require_computed(decl) || !empty) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_CSS_Status st = css_computed_refresh(decl);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  *empty = decl->comp->empty || gtext_css_block_count(decl->block) == 0;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_cssom_computed_origin(GTEXT_CSSOM_Decl * decl, const char * name, size_t length, GTEXT_CSSOM_Origin * origin, bool * found) {
  if (!require_computed(decl) || !origin || !found || (!name && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_CSS_Status st = css_computed_refresh(decl);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  css_core * core = decl->obj.core;
  *origin = GTEXT_CSSOM_ORIGIN_COMPUTED;
  *found = false;
  GTEXT_CSS_Declaration_Item probe;
  const css_comp * c = decl->comp;
  const GTEXT_CSS_Property_Id id = gtext_css_registry_find_property(core->registry, name, length);
  if (!id) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Property_Info info;
  if (!gtext_css_registry_property_info(core->registry, id, &info)) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Property_Id target = info.flags & GTEXT_CSS_PROP_ALIAS ? info.alias_of : id;
  if (info.flags & GTEXT_CSS_PROP_CUSTOM) {
    *found = gtext_css_block_find(decl->block, 0, name, length, &probe);
    for (const char * u = c->untimed_custom; *found && u && *u; u += strlen(u) + 1) {
      if (strlen(u) == length && memcmp(u, name, length) == 0) {
        *origin = GTEXT_CSSOM_ORIGIN_ABSENT_TIMELINE;
      }
    }
    return GTEXT_CSS_OK;
  }
  if (!gtext_css_registry_property_info(core->registry, target, &info)) {
    return GTEXT_CSS_OK;
  }
  if (!(info.flags & GTEXT_CSS_PROP_SHORTHAND)) {
    *found = gtext_css_block_find(decl->block, target, NULL, 0, &probe);
    if (*found && target < c->norigins) {
      *origin = (GTEXT_CSSOM_Origin)c->origins[target];
    }
    return GTEXT_CSS_OK;
  }
  /* a shorthand: the strongest of its longhands (nested shorthands are walked through an explicit stack) */
  bool any = false;
  GTEXT_CSS_Property_Id stack[128];
  size_t top = 0;
  stack[top++] = target;
  while (top) {
    const GTEXT_CSS_Property_Id sh = stack[--top];
    for (size_t i = 0;; i++) {
      const GTEXT_CSS_Property_Id lh = gtext_css_registry_longhand(core->registry, sh, i);
      if (!lh) {
        break;
      }
      GTEXT_CSS_Property_Info li;
      if (!gtext_css_registry_property_info(core->registry, lh, &li)) {
        continue;
      }
      if (li.flags & GTEXT_CSS_PROP_SHORTHAND) {
        if (top < sizeof stack / sizeof *stack) {
          stack[top++] = lh;
        }
        continue;
      }
      if (!gtext_css_block_find(decl->block, lh, NULL, 0, &probe)) {
        continue;
      }
      any = true;
      if (lh < c->norigins) {
        const GTEXT_CSSOM_Origin o = (GTEXT_CSSOM_Origin)c->origins[lh];
        if (o == GTEXT_CSSOM_ORIGIN_USED || ((o == GTEXT_CSSOM_ORIGIN_ABSENT_LAYOUT || o == GTEXT_CSSOM_ORIGIN_ABSENT_TIMELINE) && *origin == GTEXT_CSSOM_ORIGIN_COMPUTED)) {
          *origin = o;
        }
      }
    }
  }
  *found = any;
  return GTEXT_CSS_OK;
}

/* ---- the container interface --------------------------------------------------------------------------------------------------------------------------- */

static const GTEXT_CSS_Computed_Style * container_computed_style(void * user, GTEXT_CSS_Element_Handle element) {
  const css_core * core = css_document_core((GTEXT_CSSOM_Document *)user);
  const css_cmps * cs = core->cs;
  if (!cs || !element) {
    return NULL;
  }
  const css_rec * r = rec_find(cs, element);
  return r ? r->style : NULL;
}

GTEXT_CSS_Status gtext_cssom_document_container_interface(GTEXT_CSSOM_Document * document, GTEXT_CSS_Container_Interface * out) {
  if (!document || !out) {
    return GTEXT_CSS_E_INVALID;
  }
  memset(out, 0, sizeof *out);
  out->size = sizeof *out;
  out->user = document;
  out->computed_style = container_computed_style;
  css_core * core = css_document_core(document);
  css_cmps * cs = css_cmps_get(core);
  /* the context the document computes in: the caller's, else the one it makes (a style query computes the queried value in the context that made the container's style) */
  if (cs) {
    const GTEXT_CSS_Rule_Index * index = NULL;
    GTEXT_CSS_Status st = css_index_current(core, &index);   /* the registrations of the `@property` rules are current with it */
    if (st == GTEXT_CSS_OK) {
      st = ensure_context(core, cs);
    }
    if (st == GTEXT_CSS_OK && cs->own && cs->ctx == cs->own && !cs->own_exported) {
      /* the context is handed out: a later replacement keeps it, and the room for that is reserved now so that it cannot fail then */
      if (cs->nretired == cs->retired_cap) {
        const size_t grown = cs->retired_cap ? cs->retired_cap * 2 : 4;
        css_retired * bigger = gtext_allocator_realloc(&core->alloc, cs->retired, grown * sizeof *bigger);
        if (!bigger) {
          st = GTEXT_CSS_E_OOM;
        }
        else {
          cs->retired = bigger;
          cs->retired_cap = grown;
        }
      }
      cs->own_exported = st == GTEXT_CSS_OK;
    }
    if (st != GTEXT_CSS_OK) {
      memset(out, 0, sizeof *out);
      return st;
    }
    out->compute_context = cs->ctx;
  }
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_cssom_document_property_rules(GTEXT_CSSOM_Document * document, const GTEXT_CSS_At_Property_Set ** set, bool * applied) {
  if (!document || !set) {
    return GTEXT_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  const GTEXT_CSS_Rule_Index * index = NULL;
  const GTEXT_CSS_Status st = css_index_current(core, &index);   /* the set is current with the index */
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  *set = core->props;
  if (applied) {
    *applied = core->config.compute_context == NULL;
  }
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_cssom_document_function_rules(GTEXT_CSSOM_Document * document, const GTEXT_CSS_Function_Set ** set, bool * applied) {
  if (!document || !set) {
    return GTEXT_CSS_E_INVALID;
  }
  css_core * core = css_document_core(document);
  const GTEXT_CSS_Rule_Index * index = NULL;
  const GTEXT_CSS_Status st = css_index_current(core, &index);   /* the set is current with the index */
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  *set = core->fns;
  if (applied) {
    *applied = core->config.compute_context == NULL;
  }
  return GTEXT_CSS_OK;
}

bool css_computed_position_text(const GTEXT_CSSOM_Decl * d, const char ** text, size_t * length) {
  if (!d || !d->comp || !d->comp->position) {
    return false;
  }
  *text = d->comp->position;
  *length = d->comp->position_length;
  return true;
}
