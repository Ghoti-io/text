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
 * The matcher (css_match.h): a compound selector against an element, a complex selector right to left with every step memoized, the pseudo-classes, and the context and its
 * options. `:nth-*` is css_match_nth.c, `:has()` css_match_has.c, `:lang()` css_match_lang.c, the memo css_match_memo.c and the ancestor filter css_match_bloom.c.
 */

#include <string.h>

#include "css_match_internal.h"

#define DEFAULT_MAX_MEMO ((size_t)1 << 21)
#define DEFAULT_MAX_WORK ((size_t)1 << 26)
#define XHTML_NS "http://www.w3.org/1999/xhtml"

/* ---- the context -------------------------------------------------------------------------------------------- */

GTEXT_CSS_Selector_Match_Options gtext_css_selector_match_options_default(void) {
  GTEXT_CSS_Selector_Match_Options o;
  memset(&o, 0, sizeof o);
  o.max_memo_entries = DEFAULT_MAX_MEMO;
  o.max_work = DEFAULT_MAX_WORK;
  return o;
}

GTEXT_CSS_Status gtext_css_selector_match_context_new(const GTEXT_CSS_Element_Interface * iface, const GTEXT_CSS_Selector_Match_Options * options,
    GTEXT_CSS_Selector_Match_Context ** out) {
  if (!iface || !out || iface->size < offsetof(GTEXT_CSS_Element_Interface, user) + sizeof iface->user) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_CSS_Selector_Match_Options o = options ? *options : gtext_css_selector_match_options_default();
  if (!o.max_memo_entries) {
    o.max_memo_entries = DEFAULT_MAX_MEMO;
  }
  if (!o.max_work) {
    o.max_work = DEFAULT_MAX_WORK;
  }
  const GTEXT_Allocator * ap = o.allocator ? o.allocator : gtext_allocator_default();
  GTEXT_Allocator a = *ap;
  struct GTEXT_CSS_Selector_Match_Context * ctx = gtext_allocator_calloc(&a, 1, sizeof *ctx);
  if (!ctx) {
    return GTEXT_CSS_E_OOM;
  }
  ctx->alloc = a;
  o.allocator = NULL;
  ctx->opt = o;
  const size_t n = iface->size < sizeof ctx->iface ? iface->size : sizeof ctx->iface;
  memcpy(&ctx->iface, iface, n);
  ctx->iface.size = n;
  for (int cb = 0; cb < (int)GTEXT_CSS_ELEMENT_CB_COUNT; cb++) {
    if (gtext_css_element_has(&ctx->iface, (GTEXT_CSS_Element_Callback)cb)) {
      ctx->avail |= 1ull << cb;
    }
  }
  ctx->scope = o.scope;
  ctx->tree_scope = o.tree_scope;
  *out = ctx;
  return GTEXT_CSS_OK;
}

void gtext_css_selector_match_context_free(GTEXT_CSS_Selector_Match_Context * ctx) {
  if (!ctx) {
    return;
  }
  GTEXT_Allocator a = ctx->alloc;
  gtext_allocator_free(&a, ctx->tab);
  gtext_allocator_free(&a, ctx->bloom);
  gtext_allocator_free(&a, ctx->path);
  gtext_allocator_free(&a, ctx->pathv);
  gtext_allocator_free(&a, ctx);
}

void gtext_css_selector_match_reset(GTEXT_CSS_Selector_Match_Context * ctx) {
  if (!ctx) {
    return;
  }
  css_memo_clear(ctx);
  css_bloom_clear(ctx);
}

void gtext_css_selector_match_set_scope(GTEXT_CSS_Selector_Match_Context * ctx, GTEXT_CSS_Element_Handle scope, const void * tree_scope) {
  if (!ctx) {
    return;
  }
  ctx->scope = scope;
  ctx->tree_scope = tree_scope;
  css_memo_clear(ctx);
}

GTEXT_CSS_Selector_Match_Counters gtext_css_selector_match_counters(const GTEXT_CSS_Selector_Match_Context * ctx) {
  GTEXT_CSS_Selector_Match_Counters c;
  memset(&c, 0, sizeof c);
  if (ctx) {
    c = ctx->ctr;
    c.memo_entries = ctx->used;
  }
  return c;
}

void gtext_css_selector_match_counters_reset(GTEXT_CSS_Selector_Match_Context * ctx) {
  if (ctx) {
    const size_t entries = ctx->used;
    memset(&ctx->ctr, 0, sizeof ctx->ctr);
    ctx->ctr.memo_entries = entries;
  }
}

/* ---- failing, counting -------------------------------------------------------------------------------------- */

bool css_match_fail(struct GTEXT_CSS_Selector_Match_Context * ctx, GTEXT_CSS_Status st) {
  if (ctx->status == GTEXT_CSS_OK) {
    ctx->status = st;
  }
  return false;
}

bool css_match_missing(struct GTEXT_CSS_Selector_Match_Context * ctx, GTEXT_CSS_Element_Callback cb) {
  if (ctx->status == GTEXT_CSS_OK) {
    ctx->status = GTEXT_CSS_E_UNSUPPORTED;
    ctx->missing = gtext_css_element_callback_name(cb);
  }
  return false;
}

bool css_match_work(struct GTEXT_CSS_Selector_Match_Context * ctx) {
  if (++ctx->ctr.work > ctx->opt.max_work) {
    return css_match_fail(ctx, GTEXT_CSS_E_LIMIT_MATCH_WORK);
  }
  return ctx->status == GTEXT_CSS_OK;
}

#define HAVE(ctx, cb) (((ctx)->avail >> (cb)) & 1u)

/* ---- reading the element -------------------------------------------------------------------------------------- */

static El e_parent(struct GTEXT_CSS_Selector_Match_Context * ctx, El e) {
  return ctx->iface.parent(ctx->iface.user, e);
}

static bool e_ns(struct GTEXT_CSS_Selector_Match_Context * ctx, El e, GTEXT_CSS_String * ns) {
  ns->data = NULL;
  ns->length = 0;
  if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_NAMESPACE_URI)) {
    return false;
  }
  if (!ctx->iface.namespace_uri(ctx->iface.user, e, ns) || !ns->data || ns->length == 0) {
    ns->data = NULL;
    ns->length = 0;
    return false;
  }
  return true;
}

bool css_match_is_html(struct GTEXT_CSS_Selector_Match_Context * ctx, El element) {
  if (!ctx->opt.html_document) {
    return false;
  }
  if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_NAMESPACE_URI)) {
    return true;
  }
  GTEXT_CSS_String ns;
  if (!e_ns(ctx, element, &ns)) {
    return true; // "An element whose namespace the interface does not give is taken as HTML" (GTEXT_CSS_Selector_Match_Options::html_document)
  }
  return ns.length == sizeof XHTML_NS - 1 && memcmp(ns.data, XHTML_NS, ns.length) == 0;
}

bool css_match_is_shadow_slot(struct GTEXT_CSS_Selector_Match_Context * ctx, El element) {
  if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_LOCAL_NAME) || !HAVE(ctx, GTEXT_CSS_ELEMENT_CB_CONTAINING_HOST) || !ctx->iface.containing_host(ctx->iface.user, element)) {
    return false;
  }
  GTEXT_CSS_String ln = {NULL, 0}, ns;
  if (!ctx->iface.local_name(ctx->iface.user, element, &ln) || ln.length != 4 || memcmp(ln.data, "slot", 4) != 0) {
    return false;
  }
  return !e_ns(ctx, element, &ns) || (ns.length == sizeof XHTML_NS - 1 && memcmp(ns.data, XHTML_NS, ns.length) == 0);
}

static bool s_eq(const char * a, size_t an, const char * b, size_t bn, bool ci) {
  if (an != bn) {
    return false;
  }
  if (!ci) {
    return an == 0 || memcmp(a, b, an) == 0;
  }
  return css_sel_ieq(a, an, b, bn);
}

static bool is_root(struct GTEXT_CSS_Selector_Match_Context * ctx, El e) {
  if (ctx->opt.root_given) {
    return e == ctx->opt.root;
  }
  if (e_parent(ctx, e)) {
    return false;
  }
  return !(HAVE(ctx, GTEXT_CSS_ELEMENT_CB_CONTAINING_HOST) && ctx->iface.containing_host(ctx->iface.user, e));
}

static bool is_scope(struct GTEXT_CSS_Selector_Match_Context * ctx, El e) {
  return ctx->scope ? e == ctx->scope : is_root(ctx, e);
}

El css_flat_parent(struct GTEXT_CSS_Selector_Match_Context * ctx, El e) {
  if (HAVE(ctx, GTEXT_CSS_ELEMENT_CB_ASSIGNED_SLOT)) {
    El slot = ctx->iface.assigned_slot(ctx->iface.user, e);
    if (slot) {
      return slot;
    }
  }
  El p = e_parent(ctx, e);
  if (p) {
    return p;
  }
  return HAVE(ctx, GTEXT_CSS_ELEMENT_CB_CONTAINING_HOST) ? ctx->iface.containing_host(ctx->iface.user, e) : NULL;
}

/* ---- simple selectors ------------------------------------------------------------------------------------------ */

static bool ns_ok(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Simple * s, El e) {
  const GTEXT_CSS_String * want = NULL;
  bool none = false;
  switch (s->ns_kind) {
  case GTEXT_CSS_NS_ANY: return true;
  case GTEXT_CSS_NS_NONE: none = true; break;
  case GTEXT_CSS_NS_NAMED: want = &s->ns_uri; break;
  case GTEXT_CSS_NS_UNSPECIFIED:
    if (!s->ns_from_default) {
      return true;
    }
    want = &s->ns_uri;
    break;
  }
  if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_NAMESPACE_URI)) {
    return css_match_missing(ctx, GTEXT_CSS_ELEMENT_CB_NAMESPACE_URI);
  }
  GTEXT_CSS_String ns;
  const bool has = e_ns(ctx, e, &ns);
  if (none) {
    return !has;
  }
  return has && ns.length == want->length && memcmp(ns.data, want->data, ns.length) == 0;
}

static bool match_type(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Simple * s, El e) {
  if (!ns_ok(ctx, s, e)) {
    return false;
  }
  if (s->kind == GTEXT_CSS_SIMPLE_UNIVERSAL) {
    return true;
  }
  GTEXT_CSS_String ln;
  if (!ctx->iface.local_name(ctx->iface.user, e, &ln) || !ln.data) {
    return false;
  }
  return s_eq(s->name.data, s->name.length, ln.data, ln.length, css_match_is_html(ctx, e));
}

static bool match_id(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Simple * s, El e) {
  GTEXT_CSS_String id;
  if (!ctx->iface.id(ctx->iface.user, e, &id) || !id.data) {
    return false;
  }
  return s_eq(s->name.data, s->name.length, id.data, id.length, ctx->opt.quirks);
}

static bool match_class(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Simple * s, El e) {
  const size_t n = ctx->iface.class_count(ctx->iface.user, e);
  for (size_t i = 0; i < n; i++) {
    GTEXT_CSS_String c;
    if (ctx->iface.class_at(ctx->iface.user, e, i, &c) && c.data && s_eq(s->name.data, s->name.length, c.data, c.length, ctx->opt.quirks)) {
      return true;
    }
    if (!css_match_work(ctx)) {
      return false;
    }
  }
  return false;
}

static bool ws(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\f' || c == '\r';
}

static bool in_ci_list(const char * name, size_t n) {
  for (size_t i = 0; i < sizeof html_ci_attributes / sizeof html_ci_attributes[0]; i++) {
    if (strlen(html_ci_attributes[i]) == n && memcmp(html_ci_attributes[i], name, n) == 0) {
      return true;
    }
  }
  return false;
}

/// Matching with `name`, already folded to lower case when the element is an HTML element and the selector has no namespace.
static bool match_attribute_named(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Simple * s, El e, GTEXT_CSS_String name, bool html) {
  const bool unnamespaced = s->ns_kind != GTEXT_CSS_NS_NAMED; // `*|name` is compared as the name of an attribute without a namespace is
  GTEXT_CSS_String nsstr;
  const GTEXT_CSS_String * ns = NULL;
  if (s->ns_kind == GTEXT_CSS_NS_ANY) {
    ns = gtext_css_namespace_any();
  }
  else if (s->ns_kind == GTEXT_CSS_NS_NAMED) {
    nsstr = s->ns_uri;
    ns = &nsstr;
  }
  GTEXT_CSS_String v;
  if (!ctx->iface.attribute(ctx->iface.user, e, ns, &name, &v) || !v.data) {
    return false;
  }
  if (s->op == GTEXT_CSS_ATTR_EXISTS) {
    return true;
  }
  bool ci;
  switch (s->attr_case) {
  case GTEXT_CSS_ATTR_CASE_INSENSITIVE: ci = true; break;
  case GTEXT_CSS_ATTR_CASE_SENSITIVE: ci = false; break;
  default: ci = html && unnamespaced && in_ci_list(name.data, name.length); break;
  }
  const char * w = s->value.data;
  const size_t wn = s->value.length;
  switch (s->op) {
  case GTEXT_CSS_ATTR_EQUALS: return s_eq(v.data, v.length, w, wn, ci);
  case GTEXT_CSS_ATTR_INCLUDES: {
    if (wn == 0) {
      return false;
    }
    for (size_t i = 0; i < wn; i++) {
      if (ws(w[i])) {
        return false;
      }
    }
    size_t i = 0;
    while (i < v.length) {
      while (i < v.length && ws(v.data[i])) {
        i++;
      }
      size_t j = i;
      while (j < v.length && !ws(v.data[j])) {
        j++;
      }
      if (j > i && s_eq(v.data + i, j - i, w, wn, ci)) {
        return true;
      }
      i = j;
    }
    return false;
  }
  case GTEXT_CSS_ATTR_DASH:
    if (s_eq(v.data, v.length, w, wn, ci)) {
      return true;
    }
    return v.length > wn && v.data[wn] == '-' && s_eq(v.data, wn, w, wn, ci);
  case GTEXT_CSS_ATTR_PREFIX: return wn > 0 && v.length >= wn && s_eq(v.data, wn, w, wn, ci);
  case GTEXT_CSS_ATTR_SUFFIX: return wn > 0 && v.length >= wn && s_eq(v.data + v.length - wn, wn, w, wn, ci);
  case GTEXT_CSS_ATTR_SUBSTRING:
    if (wn == 0 || v.length < wn) {
      return false;
    }
    for (size_t i = 0; i + wn <= v.length; i++) {
      if (s_eq(v.data + i, wn, w, wn, ci)) {
        return true;
      }
      if ((i & 1023u) == 1023u && !css_match_work(ctx)) {
        return false;
      }
    }
    return false;
  default: return false;
  }
}

static bool match_attribute(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Simple * s, El e) {
  const bool html = css_match_is_html(ctx, e);
  GTEXT_CSS_String name = s->name;
  if (!html || s->ns_kind == GTEXT_CSS_NS_NAMED) {
    return match_attribute_named(ctx, s, e, name, html);
  }
  char small[128];
  char * heap = NULL, * lower = small;
  if (name.length >= sizeof small) { // a name of any length is folded: the buffer is as long as the name
    heap = gtext_allocator_malloc(&ctx->alloc, name.length + 1);
    if (!heap) {
      return css_match_fail(ctx, GTEXT_CSS_E_OOM);
    }
    lower = heap;
  }
  for (size_t i = 0; i < name.length; i++) {
    lower[i] = (char)css_sel_lower((unsigned char)name.data[i]);
  }
  lower[name.length] = '\0';
  name.data = lower;
  const bool r = match_attribute_named(ctx, s, e, name, html);
  gtext_allocator_free(&ctx->alloc, heap);
  return r;
}

static bool match_nesting(struct GTEXT_CSS_Selector_Match_Context * ctx, El e) {
  const css_nest * n = ctx->nest;
  if (!n || !n->list) {
    return is_scope(ctx, e);
  }
  ctx->nest = n->parent;
  const bool r = css_match_any(ctx, n->list, e);
  ctx->nest = n;
  return r;
}

/* ---- pseudo-classes ----------------------------------------------------------------------------------------- */

static uint64_t state_of(struct GTEXT_CSS_Selector_Match_Context * ctx, El e) {
  uint64_t st = ctx->iface.state(ctx->iface.user, e);
  if (ctx->opt.visited == GTEXT_CSS_VISITED_NEVER) {
    if (st & GTEXT_CSS_STATE_VISITED) {
      st |= GTEXT_CSS_STATE_LINK;
    }
    st &= ~(uint64_t)GTEXT_CSS_STATE_VISITED;
  }
  return st;
}

/// The level of an HTML heading element (1 to 6), or 0.
static int heading_level(struct GTEXT_CSS_Selector_Match_Context * ctx, El e) {
  GTEXT_CSS_String ln;
  if (!ctx->iface.local_name(ctx->iface.user, e, &ln) || !ln.data || ln.length != 2 || css_sel_lower((unsigned char)ln.data[0]) != 'h' ||
      ln.data[1] < '1' || ln.data[1] > '6') {
    return 0;
  }
  GTEXT_CSS_String ns;
  if (HAVE(ctx, GTEXT_CSS_ELEMENT_CB_NAMESPACE_URI)) {
    if (!e_ns(ctx, e, &ns) || ns.length != sizeof XHTML_NS - 1 || memcmp(ns.data, XHTML_NS, ns.length) != 0) {
      return 0;
    }
  }
  return ln.data[1] - '0';
}

static bool eval_pseudo_class(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Simple * s, El e) {
  const sel_row * r = css_sel_row_of(s);
  if (r->status == SELS_PARSE_ONLY && (s->pseudo == GTEXT_CSS_SEL_PC_CURRENT_FN || s->pseudo == GTEXT_CSS_SEL_PC_ACTIVE_VIEW_TRANSITION_TYPE_FN)) {
    if (ctx->status == GTEXT_CSS_OK) {
      ctx->status = GTEXT_CSS_E_UNSUPPORTED;
      ctx->unsupported = r->name;
    }
    return false;
  }
  switch (s->pseudo) {
  case GTEXT_CSS_SEL_PC_IS_FN:
  case GTEXT_CSS_SEL_PC_WHERE_FN: return css_match_any(ctx, s->list, e);
  case GTEXT_CSS_SEL_PC_NOT_FN: {
    /* On the featureless host a compound that has a simple selector the host may not match matches nothing, and the negation of it matches nothing either (`:not(:host.c)` and
       `:not(.c:host)` are not true of the host: css-selectors/featureless-006.html, both browsers), where `:not(:host(.c))` and `:not(:not(:host))` are the answers of their parts. */
    const bool saved = ctx->featureless_hit;
    const bool saved_memo = ctx->opt.disable_memo;
    ctx->featureless_hit = false;
    ctx->opt.disable_memo = saved_memo || ctx->tree_scope != NULL; // a memoized answer would not carry the flag, and the flag decides: inside a shadow tree the argument is matched afresh
    const bool m = css_match_any(ctx, s->list, e);
    ctx->opt.disable_memo = saved_memo;
    const bool hit = ctx->featureless_hit;
    ctx->featureless_hit = saved;   // the flag is this :not()'s own: a poisoned compound under it makes it false, and what it answers is all the :not() above it sees
    return ctx->status == GTEXT_CSS_OK && !m && !hit;
  }
  case GTEXT_CSS_SEL_PC_HAS_FN: return css_match_has(ctx, s, e);
  case GTEXT_CSS_SEL_PC_ROOT: return is_root(ctx, e);
  case GTEXT_CSS_SEL_PC_SCOPE: return is_scope(ctx, e);
  case GTEXT_CSS_SEL_PC_EMPTY: return (ctx->iface.child_content(ctx->iface.user, e) & (GTEXT_CSS_CHILD_TEXT | GTEXT_CSS_CHILD_ELEMENT)) == 0;
  case GTEXT_CSS_SEL_PC_FIRST_CHILD: return ctx->iface.previous_sibling(ctx->iface.user, e) == NULL;
  case GTEXT_CSS_SEL_PC_LAST_CHILD: return ctx->iface.next_sibling(ctx->iface.user, e) == NULL;
  case GTEXT_CSS_SEL_PC_ONLY_CHILD:
    return ctx->iface.previous_sibling(ctx->iface.user, e) == NULL && ctx->iface.next_sibling(ctx->iface.user, e) == NULL;
  case GTEXT_CSS_SEL_PC_NTH_CHILD_FN:
  case GTEXT_CSS_SEL_PC_NTH_LAST_CHILD_FN:
  case GTEXT_CSS_SEL_PC_NTH_OF_TYPE_FN:
  case GTEXT_CSS_SEL_PC_NTH_LAST_OF_TYPE_FN: return css_match_nth(ctx, s, e);
  case GTEXT_CSS_SEL_PC_FIRST_OF_TYPE:
  case GTEXT_CSS_SEL_PC_LAST_OF_TYPE:
  case GTEXT_CSS_SEL_PC_ONLY_OF_TYPE: return css_match_of_type(ctx, s->pseudo, e);
  case GTEXT_CSS_SEL_PC_NTH_COL_FN:
  case GTEXT_CSS_SEL_PC_NTH_LAST_COL_FN: return false;
  case GTEXT_CSS_SEL_PC_DIR_FN: {
    const GTEXT_CSS_String w = s->strings[0];
    const bool ltr = w.length == 3 && memcmp(w.data, "ltr", 3) == 0, rtl = w.length == 3 && memcmp(w.data, "rtl", 3) == 0;
    if (!ltr && !rtl) {
      return false; // valid, and matches nothing
    }
    return (ctx->iface.direction(ctx->iface.user, e) == GTEXT_CSS_DIRECTION_RTL) == rtl;
  }
  case GTEXT_CSS_SEL_PC_LANG_FN: return css_match_lang(ctx, s, e);
  case GTEXT_CSS_SEL_PC_HEADING: return heading_level(ctx, e) != 0;
  case GTEXT_CSS_SEL_PC_HEADING_FN: {
    const int level = heading_level(ctx, e);
    for (size_t i = 0; level && i < s->level_count; i++) {
      if (s->levels[i] == level) {
        return true;
      }
    }
    return false;
  }
  case GTEXT_CSS_SEL_PC_HOST: return ctx->tree_scope && !ctx->host_arg && ctx->iface.shadow_scope(ctx->iface.user, e) == ctx->tree_scope; // in the argument of `:host()` or `:host-context()` it is a selector the argument does not take: it matches nothing (css-shadow/host-in-host-context-selector.html)
  case GTEXT_CSS_SEL_PC_HOST_FN: {
    if (!ctx->tree_scope || ctx->iface.shadow_scope(ctx->iface.user, e) != ctx->tree_scope) {
      return false;
    }
    const bool saved = ctx->host_arg;
    ctx->host_arg = true;
    const bool r = css_match_any(ctx, s->list, e);
    ctx->host_arg = saved;
    return r;
  }
  case GTEXT_CSS_SEL_PC_HOST_CONTEXT_FN: {
    if (!ctx->tree_scope || ctx->iface.shadow_scope(ctx->iface.user, e) != ctx->tree_scope) {
      return false;
    }
    const bool saved = ctx->host_arg;
    ctx->host_arg = true;
    bool found = false;
    for (El x = e; x && !found; x = css_flat_parent(ctx, x)) {
      found = css_match_any(ctx, s->list, x);
      if (!found && (ctx->status != GTEXT_CSS_OK || !css_match_work(ctx))) {
        break;
      }
    }
    ctx->host_arg = saved;
    return found;
  }
  case GTEXT_CSS_SEL_PC_STATE_FN: return ctx->iface.custom_state(ctx->iface.user, e, &s->strings[0]);
  default: break;
  }
  if (r->state) {
    return (state_of(ctx, e) & r->state) != 0;
  }
  return false;
}

static bool eval_simple(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Simple * s, El e) {
  switch (s->kind) {
  case GTEXT_CSS_SIMPLE_TYPE:
  case GTEXT_CSS_SIMPLE_UNIVERSAL: return match_type(ctx, s, e);
  case GTEXT_CSS_SIMPLE_ID: return match_id(ctx, s, e);
  case GTEXT_CSS_SIMPLE_CLASS: return match_class(ctx, s, e);
  case GTEXT_CSS_SIMPLE_ATTRIBUTE: return match_attribute(ctx, s, e);
  case GTEXT_CSS_SIMPLE_NESTING: return match_nesting(ctx, e);
  case GTEXT_CSS_SIMPLE_PSEUDO_CLASS: return eval_pseudo_class(ctx, s, e);
  case GTEXT_CSS_SIMPLE_PSEUDO_ELEMENT: return true;
  }
  return false;
}

/// The quirk of the Quirks Mode Standard, 4.1: a compound selector of nothing but `:hover` and `:active` matches only what `:any-link` matches.
static bool hover_active_quirk_applies(const GTEXT_CSS_Compound * cmp, size_t limit) {
  bool any = false;
  for (size_t i = 0; i < limit; i++) {
    const GTEXT_CSS_Simple * s = &cmp->simples[i];
    if (s->kind == GTEXT_CSS_SIMPLE_UNIVERSAL && s->ns_kind != GTEXT_CSS_NS_NAMED) {
      continue;
    }
    if (s->kind != GTEXT_CSS_SIMPLE_PSEUDO_CLASS || (s->pseudo != GTEXT_CSS_SEL_PC_HOVER && s->pseudo != GTEXT_CSS_SEL_PC_ACTIVE)) {
      return false;
    }
    any = true;
  }
  return any;
}

/// Whether the element is the host of the shadow tree the selectors are being matched in, seen from inside it: "featureless", matched by `:host`, `:host()` and `:host-context()` alone
/// (CSS Shadow 1): not by a type, a class, an id, an attribute or another pseudo-class, so `:host.c` and `:host:hover` match nothing. The argument of `:host()` and of
/// `:host-context()` is matched against the host as the tree it is in sees it, which `host_arg` marks.
static bool is_featureless_host(struct GTEXT_CSS_Selector_Match_Context * ctx, El element) {
  return ctx->tree_scope && !ctx->host_arg && HAVE(ctx, GTEXT_CSS_ELEMENT_CB_SHADOW_SCOPE) && ctx->iface.shadow_scope(ctx->iface.user, element) == ctx->tree_scope;
}

/// Whether a simple selector may be on a compound that the featureless host matches: besides the host's own pseudo-classes, `:scope` "can match the featureless shadow host when that host is the
/// scoping root element" (CSS Cascade 6, the changes of the Level 6 draft that follow), which `scoped` says it is.
static bool host_allows(const GTEXT_CSS_Simple * s, bool scoped) {
  return s->kind == GTEXT_CSS_SIMPLE_NESTING || (scoped && s->kind == GTEXT_CSS_SIMPLE_PSEUDO_CLASS && s->pseudo == GTEXT_CSS_SEL_PC_SCOPE) ||
      (s->kind == GTEXT_CSS_SIMPLE_PSEUDO_CLASS && (s->pseudo == GTEXT_CSS_SEL_PC_HOST || s->pseudo == GTEXT_CSS_SEL_PC_HOST_FN || s->pseudo == GTEXT_CSS_SEL_PC_HOST_CONTEXT_FN ||
          s->pseudo == GTEXT_CSS_SEL_PC_IS_FN || s->pseudo == GTEXT_CSS_SEL_PC_WHERE_FN || s->pseudo == GTEXT_CSS_SEL_PC_NOT_FN));
}

bool css_match_compound(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Compound * cmp, El element, size_t limit) {
  ctx->ctr.compounds_tested++;
  if (!css_match_work(ctx)) {
    return false;
  }
  if (ctx->opt.quirks && HAVE(ctx, GTEXT_CSS_ELEMENT_CB_STATE) && hover_active_quirk_applies(cmp, limit)) {
    if ((state_of(ctx, element) & (GTEXT_CSS_STATE_LINK | GTEXT_CSS_STATE_VISITED)) == 0) {
      return false;
    }
  }
  const bool featureless = is_featureless_host(ctx, element);
  if (cmp->implied_ns_uri.data) {
    /* the implied universal selector of a default namespace: no featureless element is matched by a universal selector, and another element is matched when it is in the namespace */
    if (featureless) {
      ctx->featureless_hit = true;
      return false;
    }
    if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_NAMESPACE_URI)) {
      return css_match_missing(ctx, GTEXT_CSS_ELEMENT_CB_NAMESPACE_URI);
    }
    GTEXT_CSS_String ns;
    if (!e_ns(ctx, element, &ns) || ns.length != cmp->implied_ns_uri.length || memcmp(ns.data, cmp->implied_ns_uri.data, ns.length) != 0) {
      return false;
    }
  }
  if (featureless) {
    const bool scoped = ctx->scope == element;
    if (limit == 0) {
      /* the implied universal selector of a compound that has only a pseudo-element (`::part(a)`, `::before`): "no featureless element is matched by a universal selector" */
      ctx->featureless_hit = true;
      return false;
    }
    for (size_t i = 0; i < limit; i++) {
      if (!host_allows(&cmp->simples[i], scoped)) {
        ctx->featureless_hit = true; // whatever the order of the simple selectors: the compound matches nothing, and the :not() around it says so
        return false;
      }
    }
  }
  for (size_t i = 0; i < limit; i++) {
    const GTEXT_CSS_Simple * s = &cmp->simples[i];
    if (s->never) {
      return false;
    }
    if (!eval_simple(ctx, s, element)) {
      return false;
    }
  }
  return ctx->status == GTEXT_CSS_OK;
}

/* ---- complex selectors -------------------------------------------------------------------------------------- */

bool css_match_any(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Selector_List * list, El element) {
  if (!list) {
    return false;
  }
  for (size_t i = 0; i < list->count; i++) {
    const GTEXT_CSS_Complex * cx = &list->complex[i];
    if (cx->never || cx->raw.data || cx->has_pseudo_element) {
      continue; // a pseudo-element in the list a `&` stands for represents nothing (CSS Nesting 1); no other list that is matched this way holds one
    }
    if (css_match_chain(ctx, list, cx, cx->compound_count - 1, element)) {
      return true;
    }
    if (ctx->status != GTEXT_CSS_OK) {
      return false;
    }
  }
  return false;
}

static bool list_names_host(const GTEXT_CSS_Selector_List * l, unsigned depth);

/// Whether a compound has `:host`, `:host()` or `:host-context()` among its simple selectors, or `&`, which may stand for a selector that has (the matching of `&` decides), or a
/// `:is()`, `:where()` or `:not()` one of whose selectors does (looked through to a fixed depth; deeper is taken as yes, which only offers the host to a compound that then fails).
static bool compound_names_host_depth(const GTEXT_CSS_Compound * cmp, unsigned depth) {
  for (size_t i = 0; i < cmp->simple_count; i++) {
    const GTEXT_CSS_Simple * s = &cmp->simples[i];
    if (s->kind == GTEXT_CSS_SIMPLE_NESTING) {
      return true;
    }
    if (s->kind == GTEXT_CSS_SIMPLE_PSEUDO_CLASS) {
      if (s->pseudo == GTEXT_CSS_SEL_PC_HOST || s->pseudo == GTEXT_CSS_SEL_PC_HOST_FN || s->pseudo == GTEXT_CSS_SEL_PC_HOST_CONTEXT_FN || s->pseudo == GTEXT_CSS_SEL_PC_SCOPE) {
        return true;   /* `:scope` may be the host, when the host is the scoping root */
      }
      if ((s->pseudo == GTEXT_CSS_SEL_PC_IS_FN || s->pseudo == GTEXT_CSS_SEL_PC_WHERE_FN || s->pseudo == GTEXT_CSS_SEL_PC_NOT_FN) && list_names_host(s->list, depth + 1)) {
        return true;
      }
    }
  }
  return false;
}

static bool list_names_host(const GTEXT_CSS_Selector_List * l, unsigned depth) {
  if (depth > 6) {
    return true;
  }
  for (size_t i = 0; l && i < l->count; i++) {
    const GTEXT_CSS_Complex * cx = &l->complex[i];
    if (cx->compound_count && compound_names_host_depth(&cx->compounds[cx->compound_count - 1], depth)) {
      return true;
    }
  }
  return false;
}

bool css_compound_names_host(const GTEXT_CSS_Compound * cmp) {
  return compound_names_host_depth(cmp, 0);
}

/// The parent of an element for the combinators of a selector read in a shadow tree: the tree parent, and above the top of the shadow tree the host, which only a compound that
/// names `:host` may be matched against ("the shadow host is the parent of the top-level elements of its shadow tree" for `:host > *` and `:host p`, and no other compound of an
/// outer tree is reachable from inside one).
static El parent_for(struct GTEXT_CSS_Selector_Match_Context * ctx, El e, const GTEXT_CSS_Compound * target) {
  El p = e_parent(ctx, e);
  if (is_featureless_host(ctx, e)) {
    return NULL; // the host is the top of the tree its shadow selectors see: `div :host` does not reach the host's own ancestors, whether it has a parent or is itself the top of a shadow tree
  }
  if (p || !ctx->tree_scope || !HAVE(ctx, GTEXT_CSS_ELEMENT_CB_CONTAINING_HOST) || !css_compound_names_host(target)) {
    return p;
  }
  return ctx->iface.containing_host(ctx->iface.user, e);
}

static const void * memo_aux_for(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Complex * cx) {
  if (!cx->anchor_dependent && ctx->implied_cx != cx) {
    return NULL;
  }
  return ctx->scope ? (const void *)ctx->scope : (const void *)&ctx->scope;
}

static bool exists_above(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Selector_List * list, const GTEXT_CSS_Complex * cx, size_t j, El el,
    bool siblings, const void * aux);

bool css_match_chain(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Selector_List * list, const GTEXT_CSS_Complex * cx, size_t index, El element) {
  const GTEXT_CSS_Compound * cmp = &cx->compounds[index];
  const size_t limit = index == cx->compound_count - 1 ? cmp->first_pseudo_element : cmp->simple_count;
  if (cx->compound_count == 1) {
    // a selector of one compound has nothing to the left to share: the answer is as cheap to find again as to look up, and keeping it would cost an entry for each
    // (selector, element) pair, which a list of ten thousand class selectors over a few hundred elements turns into the memo limit
    return css_match_compound(ctx, cmp, element, limit) && ctx->status == GTEXT_CSS_OK;
  }
  const void * aux = memo_aux_for(ctx, cx);
  css_memo_ent m;
  if (css_memo_get(ctx, list->uid, MK_M, (uint32_t)cmp->id, element, aux, &m)) {
    return m.val == 2;
  }
  bool ok = css_match_compound(ctx, cmp, element, limit);
  if (ok && index > 0) {
    switch (cmp->combinator) {
    case GTEXT_CSS_COMBINATOR_CHILD: {
      El p = parent_for(ctx, element, &cx->compounds[index - 1]);
      if (p && ctx->implied_cx == cx && p == ctx->scope) {
        p = NULL; /* the implied `:where(:scope) ` puts every compound of the selector below the scoping root */
      }
      ok = p && css_match_chain(ctx, list, cx, index - 1, p);
      break;
    }
    case GTEXT_CSS_COMBINATOR_DESCENDANT: ok = exists_above(ctx, list, cx, index - 1, element, false, aux); break;
    case GTEXT_CSS_COMBINATOR_NEXT_SIBLING: {
      El q = ctx->iface.previous_sibling(ctx->iface.user, element);
      ok = q && css_match_chain(ctx, list, cx, index - 1, q);
      break;
    }
    case GTEXT_CSS_COMBINATOR_SUBSEQUENT_SIBLING: ok = exists_above(ctx, list, cx, index - 1, element, true, aux); break;
    default: ok = false; break;
    }
  }
  if (ctx->status != GTEXT_CSS_OK) {
    return false;
  }
  css_memo_put(ctx, list->uid, MK_M, (uint32_t)cmp->id, element, aux, ok ? 2 : 1, 0, 0);
  return ok && ctx->status == GTEXT_CSS_OK;
}

static El step_up(struct GTEXT_CSS_Selector_Match_Context * ctx, El e, bool siblings, const GTEXT_CSS_Compound * target) {
  return siblings ? ctx->iface.previous_sibling(ctx->iface.user, e) : parent_for(ctx, e, target);
}

/// Some proper ancestor (or, with `siblings`, earlier sibling) of `el` matches the compound `j` and the chain to its left. Iterative, and the answer is kept for every element climbed
/// past, so that the next element of the same parent or run is answered from the memo.
static bool exists_above(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Selector_List * list, const GTEXT_CSS_Complex * cx, size_t j, El el,
    bool siblings, const void * aux) {
  const uint16_t kind = siblings ? MK_S : MK_D;
  const uint32_t step = (uint32_t)cx->compounds[j].id;
  css_memo_ent m;
  if (css_memo_get(ctx, list->uid, kind, step, el, aux, &m)) {
    return m.val == 2;
  }
  bool result = false;
  El stop = NULL; // the element whose own answer is not known: the first climbed past that matched
  for (El x = el;;) {
    El p = step_up(ctx, x, siblings, &cx->compounds[j]);
    if (!p || (!siblings && ctx->implied_cx == cx && p == ctx->scope)) {
      result = false;
      break;
    }
    if (!css_match_work(ctx)) {
      return false;
    }
    if (css_match_chain(ctx, list, cx, j, p)) {
      result = true;
      stop = p;
      break;
    }
    if (ctx->status != GTEXT_CSS_OK) {
      return false;
    }
    if (css_memo_get(ctx, list->uid, kind, step, p, aux, &m)) {
      result = m.val == 2;
      stop = p; // its answer is kept, and what is above it is not this climb's to say
      break;
    }
    x = p;
  }
  // the second climb: every element from `el` up to the stop gets the answer
  for (El x = el; x && x != stop;) {
    if (!css_memo_put(ctx, list->uid, kind, step, x, aux, result ? 2 : 1, 0, 0)) {
      return false;
    }
    x = step_up(ctx, x, siblings, &cx->compounds[j]);
  }
  return result;
}

/* ---- a complex selector with pseudo-elements and the shadow selectors ------------------------------------------------- */

/// `::scroll-button()`: "Four distinct ::scroll-button() pseudo-elements can exist on a scroll container, each associated with a flow-relative direction, based on their originating
/// element's writing mode: in order, block-start, inline-start, inline-end, and block-end", and the argument "selects the ::scroll-button() corresponding to the given physical direction"
/// (`up`, `down`, `left`, `right`) or "the indicated" flow-relative one; `*` "selects all four". The slot (0 to 3, in that order) of the button an argument names in `flow`, or -1 for `*`.
/// The argument is as the parser keeps it: the row's own spelling, in lower case.
int css_scroll_button_slot(const GTEXT_CSS_Simple * s, const GTEXT_CSS_Flow * flow) {
  if (s->anb_a == 1 || s->string_count != 1) {
    return -1;
  }
  const GTEXT_CSS_String * w = &s->strings[0];
  struct {
    const char * name;
    int slot;     /* the flow-relative direction it is, or -1 for a physical one */
    GTEXT_CSS_Side side;
  } const names[] = {
      {"block-start", 0, GTEXT_CSS_SIDE_TOP}, {"inline-start", 1, GTEXT_CSS_SIDE_TOP}, {"inline-end", 2, GTEXT_CSS_SIDE_TOP}, {"block-end", 3, GTEXT_CSS_SIDE_TOP},
      {"up", -1, GTEXT_CSS_SIDE_TOP}, {"right", -1, GTEXT_CSS_SIDE_RIGHT}, {"down", -1, GTEXT_CSS_SIDE_BOTTOM}, {"left", -1, GTEXT_CSS_SIDE_LEFT},
  };
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (w->length != strlen(names[i].name) || memcmp(w->data, names[i].name, w->length) != 0) {
      continue;
    }
    if (names[i].slot >= 0) {
      return names[i].slot;
    }
    const GTEXT_CSS_Side sides[4] = {gtext_css_flow_block_side(flow, false), gtext_css_flow_inline_side(flow, false), gtext_css_flow_inline_side(flow, true),
        gtext_css_flow_block_side(flow, true)};
    for (int k = 0; k < 4; k++) {
      if (sides[k] == names[i].side) {
        return k;
      }
    }
  }
  return -1;
}

static bool same_pe(const struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Simple * a, const GTEXT_CSS_Simple * b) {
  if (a->pseudo == GTEXT_CSS_SEL_PE_SCROLL_BUTTON_FN && b->pseudo == a->pseudo) {
    static const GTEXT_CSS_Flow initial = {GTEXT_CSS_WRITING_MODE_HORIZONTAL_TB, GTEXT_CSS_DIRECTION_LTR, GTEXT_CSS_TEXT_ORIENTATION_MIXED};
    const GTEXT_CSS_Flow * flow = ctx->request_flow ? ctx->request_flow : &initial;
    const int sa = css_scroll_button_slot(a, flow), sb = css_scroll_button_slot(b, flow);
    if (a->anb_a == 1) {
      return true;   /* `*`: all four buttons (and the request that says `*`) */
    }
    return b->anb_a != 1 && sa >= 0 && sa == sb;
  }
  if (a->pseudo != b->pseudo || a->anb_a != b->anb_a || a->anb_b != b->anb_b || a->string_count != b->string_count) {
    return false;
  }
  if ((sel_rows[a->pseudo].flags & SELF_WEBKIT) && (a->name.length != b->name.length || (a->name.length && memcmp(a->name.data, b->name.data, a->name.length)))) {
    return false;   /* two ::-webkit- pseudo-elements are the same when their names are */
  }
  for (size_t i = 0; i < a->string_count; i++) {
    if (a->strings[i].length != b->strings[i].length || (a->strings[i].length && memcmp(a->strings[i].data, b->strings[i].data, a->strings[i].length))) {
      return false;
    }
  }
  return true;
}

bool css_match_complex_full(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Selector_List * list, const GTEXT_CSS_Complex * cx, El element,
    const GTEXT_CSS_Complex * request, El slot, El host) {
  if (cx->never || cx->raw.data || cx->relative) {
    return false;
  }
  const size_t n = cx->compound_count;
  const GTEXT_CSS_Compound * last = &cx->compounds[n - 1];
  const size_t k = last->first_pseudo_element;
  if (ctx->bloom_live && element == ctx->bloom_for && !ctx->opt.disable_bloom && !css_bloom_may_match(ctx, cx)) {
    return false;
  }
  if (k == last->simple_count) {
    return request == NULL && css_match_chain(ctx, list, cx, n - 1, element);
  }
  const GTEXT_CSS_Simple * first = &last->simples[k];
  size_t after = k;
  El origin = element;
  if (first->pseudo == GTEXT_CSS_SEL_PE_SLOTTED_FN) {
    if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_ASSIGNED_SLOT)) {
      return css_match_missing(ctx, GTEXT_CSS_ELEMENT_CB_ASSIGNED_SLOT);
    }
    // "the elements assigned, after flattening, to a slot": a `slot` of a shadow tree that is assigned to another slot is replaced by what is assigned to it
    El s = slot ? slot : (css_match_is_shadow_slot(ctx, element) ? NULL : ctx->iface.assigned_slot(ctx->iface.user, element));
    if (!s || !css_match_any(ctx, first->list, element) || ctx->status != GTEXT_CSS_OK) {
      return false;
    }
    origin = s;
    after = k + 1;
  }
  else if (first->pseudo == GTEXT_CSS_SEL_PE_PART_FN) {
    if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_HAS_PART)) {
      return css_match_missing(ctx, GTEXT_CSS_ELEMENT_CB_HAS_PART);
    }
    if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_CONTAINING_HOST)) {
      return css_match_missing(ctx, GTEXT_CSS_ELEMENT_CB_CONTAINING_HOST);
    }
    bool found = false;
    for (El h = host ? host : ctx->iface.containing_host(ctx->iface.user, element); h && !found;
        h = host ? NULL : ctx->iface.containing_host(ctx->iface.user, h)) {
      bool all = true;
      for (size_t i = 0; i < first->string_count && all; i++) {
        all = ctx->iface.has_part(ctx->iface.user, element, h, &first->strings[i]);
      }
      if (all && css_match_chain(ctx, list, cx, n - 1, h)) {
        found = true;
      }
      if (ctx->status != GTEXT_CSS_OK || !css_match_work(ctx)) {
        return false;
      }
    }
    if (!found) {
      return false;
    }
    origin = element; // the pseudo-classes that follow are the part's
    after = k + 1;
  }
  else {
    if (!css_match_chain(ctx, list, cx, n - 1, element)) {
      return false;
    }
    after = k;
  }
  if (first->pseudo == GTEXT_CSS_SEL_PE_SLOTTED_FN && !css_match_chain(ctx, list, cx, n - 1, origin)) {
    return false;
  }
  // the pseudo-classes that follow the pseudo-element are tests of the element
  size_t chain = 0;
  for (size_t i = k; i < last->simple_count; i++) {
    const GTEXT_CSS_Simple * s = &last->simples[i];
    if (s->kind == GTEXT_CSS_SIMPLE_PSEUDO_ELEMENT) {
      if (i >= after) {
        chain++;
      }
      continue;
    }
    if (s->never || !eval_simple(ctx, s, element) || ctx->status != GTEXT_CSS_OK) {
      return false;
    }
  }
  if (!request) {
    return chain == 0;
  }
  const GTEXT_CSS_Compound * rc = &request->compounds[0];
  if (chain != rc->simple_count) {
    return false;
  }
  size_t ri = 0;
  for (size_t i = after; i < last->simple_count; i++) {
    const GTEXT_CSS_Simple * s = &last->simples[i];
    if (s->kind == GTEXT_CSS_SIMPLE_PSEUDO_ELEMENT && !same_pe(ctx, s, &rc->simples[ri++])) {
      return false;
    }
  }
  return true;
}

/* ---- the public match ------------------------------------------------------------------------------------------- */

static void begin_call(struct GTEXT_CSS_Selector_Match_Context * ctx) {
  ctx->status = GTEXT_CSS_OK;
  ctx->missing = NULL;
  ctx->unsupported = NULL;
  ctx->ctr.work = 0;
}

static GTEXT_CSS_Status finish_call(struct GTEXT_CSS_Selector_Match_Context * ctx, GTEXT_CSS_Selector_Match_Result * result, bool matched, size_t index,
    GTEXT_CSS_Specificity spec) {
  const GTEXT_CSS_Status st = ctx->status;
  if (result) {
    memset(result, 0, sizeof *result);
    result->status = st;
    result->message = gtext_css_status_string(st);
    result->callback = st == GTEXT_CSS_E_UNSUPPORTED ? ctx->missing : NULL;
    result->selector = st == GTEXT_CSS_E_UNSUPPORTED ? ctx->unsupported : NULL;
    result->matched = st == GTEXT_CSS_OK && matched;
    result->complex_index = index;
    result->specificity = spec;
    result->span = ctx->fail_span;
  }
  return st;
}

/// The callbacks a list asks for that the table lacks; fails the call naming the first.
static bool callbacks_present(struct GTEXT_CSS_Selector_Match_Context * ctx, const GTEXT_CSS_Selector_List * list) {
  const uint64_t missing = list->callbacks & ~ctx->avail;
  if (!missing) {
    return true;
  }
  for (int cb = 0; cb < (int)GTEXT_CSS_ELEMENT_CB_COUNT; cb++) {
    if (missing >> cb & 1u) {
      return css_match_missing(ctx, (GTEXT_CSS_Element_Callback)cb);
    }
  }
  return false;
}

GTEXT_CSS_Status gtext_css_selector_match(const GTEXT_CSS_Selector_List * list, GTEXT_CSS_Selector_Match_Context * ctx, GTEXT_CSS_Element_Handle element,
    const GTEXT_CSS_Selector_List * pseudo, GTEXT_CSS_Selector_Match_Result * result) {
  return gtext_css_selector_match_in_flow(list, ctx, element, pseudo, NULL, result);
}

GTEXT_CSS_Status gtext_css_selector_match_in_flow(const GTEXT_CSS_Selector_List * list, GTEXT_CSS_Selector_Match_Context * ctx, GTEXT_CSS_Element_Handle element,
    const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Flow * flow, GTEXT_CSS_Selector_Match_Result * result) {
  if (!list || !ctx || !element) {
    return GTEXT_CSS_E_INVALID;
  }
  ctx->request_flow = flow;
  const GTEXT_CSS_Complex * request = NULL;
  if (pseudo) {
    if (pseudo->count != 1 || pseudo->complex[0].compound_count != 1 || pseudo->complex[0].compounds[0].first_pseudo_element != 0 ||
        pseudo->complex[0].compounds[0].simple_count == 0) {
      return GTEXT_CSS_E_INVALID;
    }
    request = &pseudo->complex[0];
  }
  begin_call(ctx);
  if (!callbacks_present(ctx, list)) {
    return finish_call(ctx, result, false, 0, gtext_css_specificity_make(0, 0, 0));
  }
  bool found = false;
  size_t best = 0;
  GTEXT_CSS_Specificity bs = gtext_css_specificity_make(0, 0, 0);
  for (size_t i = 0; i < list->count && ctx->status == GTEXT_CSS_OK; i++) {
    const GTEXT_CSS_Complex * cx = &list->complex[i];
    if (css_match_complex_full(ctx, list, cx, element, request, NULL, NULL)) {
      if (!found || gtext_css_specificity_compare(cx->specificity, bs) > 0) {
        best = i;
        bs = cx->specificity;
      }
      found = true;
    }
  }
  return finish_call(ctx, result, found, best, bs);
}

/* ---- walking ---------------------------------------------------------------------------------------------------- */

GTEXT_CSS_Status gtext_css_selector_match_walk(GTEXT_CSS_Selector_Match_Context * ctx, GTEXT_CSS_Element_Handle root, GTEXT_CSS_Walk_Fn visitor, void * user,
    GTEXT_CSS_Selector_Match_Result * result) {
  if (!ctx || !root || !visitor) {
    return GTEXT_CSS_E_INVALID;
  }
  begin_call(ctx);
  const GTEXT_CSS_Specificity zero = gtext_css_specificity_make(0, 0, 0);
  if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_FIRST_CHILD)) {
    css_match_missing(ctx, GTEXT_CSS_ELEMENT_CB_FIRST_CHILD);
    return finish_call(ctx, result, false, 0, zero);
  }
  if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_NEXT_SIBLING)) {
    css_match_missing(ctx, GTEXT_CSS_ELEMENT_CB_NEXT_SIBLING);
    return finish_call(ctx, result, false, 0, zero);
  }
  if (!HAVE(ctx, GTEXT_CSS_ELEMENT_CB_PARENT)) {
    css_match_missing(ctx, GTEXT_CSS_ELEMENT_CB_PARENT);
    return finish_call(ctx, result, false, 0, zero);
  }
  css_bloom_clear(ctx);
  size_t pushed = 0;
  if (!ctx->opt.disable_bloom) {
    for (El a = e_parent(ctx, root); a && ctx->status == GTEXT_CSS_OK; a = e_parent(ctx, a)) {
      if (!css_match_work(ctx) || !css_bloom_push(ctx, a)) {
        break;
      }
      pushed++;
    }
  }
  El e = root;
  while (ctx->status == GTEXT_CSS_OK) {
    ctx->bloom_for = e;
    ctx->bloom_live = !ctx->opt.disable_bloom;
    if (!visitor(user, e) || ctx->status != GTEXT_CSS_OK) {
      break;
    }
    ctx->bloom_live = false;
    El c = ctx->iface.first_child(ctx->iface.user, e);
    if (c) {
      if (!ctx->opt.disable_bloom && !css_bloom_push(ctx, e)) {
        break;
      }
      e = c;
      continue;
    }
    bool done = false;
    for (;;) {
      if (!css_match_work(ctx)) {
        done = true;
        break;
      }
      if (e == root) {
        done = true;
        break;
      }
      El nx = ctx->iface.next_sibling(ctx->iface.user, e);
      if (nx) {
        e = nx;
        break;
      }
      El p = e_parent(ctx, e);
      if (!p) {
        done = true;
        break;
      }
      if (!ctx->opt.disable_bloom && !css_bloom_pop(ctx, p)) {
        done = true;
        break;
      }
      e = p;
    }
    if (done) {
      break;
    }
  }
  (void)pushed;
  css_bloom_clear(ctx);
  return finish_call(ctx, result, false, 0, zero);
}
