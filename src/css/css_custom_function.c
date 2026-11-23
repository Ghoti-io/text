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
 * `@function` rules (css_custom_function.h): the prelude read into a definition, the body looked through for what it may hold, and the order of definitions of one name.
 */

#include <ghoti.io/text/css.h>
#include <ghoti.io/text/css/css_custom_function.h>
#include <ghoti.io/text/css/css_layer.h>

#include <string.h>

#include "css_creg.h"
#include "css_fndef.h"
#include "css_internal.h"
#include "css_registry_internal.h"
#include "css_syntax_string.h"

#define DEFAULT_MAX_FUNCTIONS ((size_t)4096)
#define LIMIT_MAX_FUNCTIONS ((size_t)1 << 24)
#define DEFAULT_MAX_PARAMETERS ((size_t)1024)
#define LIMIT_MAX_PARAMETERS ((size_t)1 << 20)
#define DEFAULT_MAX_DIAGNOSTICS ((size_t)1024)
#define LIMIT_MAX_DIAGNOSTICS ((size_t)1 << 20)
#define DEFAULT_RULE_DEPTH ((size_t)4096)
#define LIMIT_RULE_DEPTH ((size_t)1 << 20)

typedef struct {
  GTEXT_CSS_Function_Reason reason;
  char * name;
  size_t name_len;
  GTEXT_CSS_Id rule;
  GTEXT_CSS_Span span;
  size_t sheet;
  const char * message;
} diag_rec;

/// The layers of the rules of one context: the registry and how much of its work was already counted.
typedef struct {
  uint32_t context;
  GTEXT_CSS_Layer_Registry * layers;
  size_t layer_work;
} lreg;

/// A tree scope that is nested in another: the tree of a shadow root, and the tree its host is in.
typedef struct {
  uint32_t context, parent;
} scope_link;

struct GTEXT_CSS_Function_Set {
  GTEXT_Allocator alloc;
  const GTEXT_CSS_Registry * registry;
  GTEXT_CSS_Function_Options opt;
  css_fn_def ** defs;          ///< Sorted by the bytes of the name.
  size_t ndefs, defcap;
  css_fn_def ** mdefs;         ///< The `@mixin` rules, likewise (GTEXT_CSS_Function_Options::mixins).
  size_t nmdefs, mdefcap;
  diag_rec * diags;
  size_t ndiags, diagcap;
  size_t total;
  size_t sheets;
  size_t work;
  uint32_t context;            ///< The tree-scope context of the rules collected next (gtext_css_function_set_context()).
  uint32_t home;               ///< The tree scope an `@apply` that is given this set is in (gtext_css_function_set_home()).
  lreg * lregs;                ///< The layer registries, one for each context that had a sheet read: "Cascade layers are scoped to their origin and context".
  size_t nlregs, caplregs;
  scope_link * links;          ///< The nesting of the contexts that have a host in another one, by context.
  size_t nlinks, caplinks;
};

GTEXT_CSS_Function_Options gtext_css_function_options_default(void) {
  GTEXT_CSS_Function_Options o;
  memset(&o, 0, sizeof o);
  o.max_functions = DEFAULT_MAX_FUNCTIONS;
  o.max_parameters = DEFAULT_MAX_PARAMETERS;
  o.max_diagnostics = DEFAULT_MAX_DIAGNOSTICS;
  o.max_rule_depth = DEFAULT_RULE_DEPTH;
  return o;
}

static size_t clamp(size_t v, size_t dflt, size_t max) {
  return v == 0 ? dflt : (v > max ? max : v);
}

GTEXT_CSS_Status gtext_css_function_set_new(const GTEXT_CSS_Registry * registry, const GTEXT_CSS_Function_Options * options, GTEXT_CSS_Function_Set ** out) {
  if (!registry || !out) {
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_Allocator * ap = options && options->allocator ? options->allocator : css_registry_allocator(registry);
  GTEXT_Allocator a = *ap;
  GTEXT_CSS_Function_Set * s = gtext_allocator_calloc(&a, 1, sizeof *s);
  if (!s) {
    return GTEXT_CSS_E_OOM;
  }
  s->alloc = a;
  s->registry = registry;
  if (options) {
    s->opt = *options;
  }
  s->opt.allocator = NULL;
  s->opt.max_functions = clamp(s->opt.max_functions, DEFAULT_MAX_FUNCTIONS, LIMIT_MAX_FUNCTIONS);
  s->opt.max_parameters = clamp(s->opt.max_parameters, DEFAULT_MAX_PARAMETERS, LIMIT_MAX_PARAMETERS);
  s->opt.max_diagnostics = clamp(s->opt.max_diagnostics, DEFAULT_MAX_DIAGNOSTICS, LIMIT_MAX_DIAGNOSTICS);
  s->opt.max_rule_depth = clamp(s->opt.max_rule_depth, DEFAULT_RULE_DEPTH, LIMIT_RULE_DEPTH);
  *out = s;
  return GTEXT_CSS_OK;
}

void css_fn_def_free(css_fn_def * d) {
  if (!d) {
    return;
  }
  GTEXT_Allocator a = d->alloc;
  for (size_t i = 0; i < d->nparams; i++) {
    gtext_allocator_free(&a, d->params[i].name);
    css_compiled_syntax_free(d->params[i].type);
    gtext_allocator_free(&a, d->params[i].default_text);
  }
  gtext_allocator_free(&a, d->params);
  css_compiled_syntax_free(d->returns);
  gtext_allocator_free(&a, d->name);
  gtext_css_tree_free(d->own_tree);
  gtext_allocator_free(&a, d->own_text);
  gtext_allocator_free(&a, d);
}

void gtext_css_function_set_free(GTEXT_CSS_Function_Set * s) {
  if (!s) {
    return;
  }
  GTEXT_Allocator a = s->alloc;
  for (size_t i = 0; i < s->ndefs; i++) {
    css_fn_def_free(s->defs[i]);
  }
  gtext_allocator_free(&a, s->defs);
  for (size_t i = 0; i < s->nmdefs; i++) {
    css_fn_def_free(s->mdefs[i]);
  }
  gtext_allocator_free(&a, s->mdefs);
  for (size_t i = 0; i < s->ndiags; i++) {
    gtext_allocator_free(&a, s->diags[i].name);
  }
  gtext_allocator_free(&a, s->diags);
  for (size_t i = 0; i < s->nlregs; i++) {
    gtext_css_layer_registry_free(s->lregs[i].layers);
  }
  gtext_allocator_free(&a, s->lregs);
  gtext_allocator_free(&a, s->links);
  gtext_allocator_free(&a, s);
}

const char * gtext_css_function_reason_name(GTEXT_CSS_Function_Reason reason) {
  switch (reason) {
  case GTEXT_CSS_FN_BAD_PRELUDE: return "bad-prelude";
  case GTEXT_CSS_FN_BAD_NAME: return "bad-name";
  case GTEXT_CSS_FN_BAD_PARAMETER: return "bad-parameter";
  case GTEXT_CSS_FN_DUPLICATE_PARAMETER: return "duplicate-parameter";
  case GTEXT_CSS_FN_BAD_TYPE: return "bad-type";
  case GTEXT_CSS_FN_BAD_DEFAULT: return "bad-default";
  case GTEXT_CSS_FN_BAD_RETURNS: return "bad-returns";
  case GTEXT_CSS_FN_UNKNOWN_DESCRIPTOR: return "unknown-descriptor";
  case GTEXT_CSS_FN_SUPERSEDED: return "superseded";
  default: return "unknown";
  }
}

static GTEXT_CSS_Status diagnose_id(GTEXT_CSS_Function_Set * s, GTEXT_CSS_Function_Reason reason, const char * name, size_t name_len, GTEXT_CSS_Id rule,
    const GTEXT_CSS_Span * span, const char * message) {
  s->total++;
  if (s->ndiags >= s->opt.max_diagnostics) {
    return GTEXT_CSS_OK;
  }
  if (s->ndiags == s->diagcap) {
    const size_t cap = s->diagcap ? s->diagcap * 2 : 8;
    diag_rec * g = gtext_allocator_realloc(&s->alloc, s->diags, cap * sizeof *g);
    if (!g) {
      return GTEXT_CSS_E_OOM;
    }
    s->diags = g;
    s->diagcap = cap;
  }
  char * copy = gtext_allocator_malloc(&s->alloc, name_len + 1);
  if (!copy) {
    return GTEXT_CSS_E_OOM;
  }
  if (name_len) {
    memcpy(copy, name, name_len);
  }
  copy[name_len] = '\0';
  diag_rec * d = &s->diags[s->ndiags++];
  d->reason = reason;
  d->name = copy;
  d->name_len = name_len;
  d->rule = rule;
  d->span = *span;
  d->sheet = s->sheets ? s->sheets - 1 : 0;
  d->message = message;
  return GTEXT_CSS_OK;
}

static GTEXT_CSS_Status diagnose(GTEXT_CSS_Function_Set * s, GTEXT_CSS_Function_Reason reason, const char * name, size_t name_len, const GTEXT_CSS_Rule * rule,
    const GTEXT_CSS_Span * span, const char * message) {
  return diagnose_id(s, reason, name, name_len, rule->id, span, message);
}

size_t gtext_css_function_diagnostic_total(const GTEXT_CSS_Function_Set * s) {
  return s ? s->total : 0;
}

bool gtext_css_function_diagnostic(const GTEXT_CSS_Function_Set * s, size_t index, GTEXT_CSS_Function_Diagnostic * out) {
  if (!s || !out || index >= s->ndiags) {
    return false;
  }
  const diag_rec * d = &s->diags[index];
  out->reason = d->reason;
  out->name.data = d->name;
  out->name.length = d->name_len;
  out->rule = d->rule;
  out->span = d->span;
  out->sheet = d->sheet;
  out->message = d->message;
  return true;
}

/* ---- the set ------------------------------------------------------------------------------------------ */

size_t gtext_css_function_count(const GTEXT_CSS_Function_Set * s) {
  return s ? s->ndefs : 0;
}

static int name_cmp(const char * a, size_t al, const char * b, size_t bl) {
  const size_t n = al < bl ? al : bl;
  const int c = n ? memcmp(a, b, n) : 0;
  if (c) {
    return c;
  }
  return al < bl ? -1 : al > bl ? 1 : 0;
}

/// The place of a name in a sorted array of definitions (`v`, `n` of them, ordered by name and then by context): its index when the tree scope `context` defines it, else where it goes.
/// `*found` says which.
static size_t search_in(css_fn_def * const * v, size_t n, const char * name, size_t length, uint32_t context, bool * found, size_t * work) {
  size_t lo = 0, hi = n;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    const css_fn_def * d = v[mid];
    if (work) {
      (*work)++;
    }
    int c = name_cmp(name, length, d->name, d->name_len);
    if (c == 0) {
      c = context < d->context ? -1 : context > d->context ? 1 : 0;
    }
    if (c == 0) {
      *found = true;
      return mid;
    }
    if (c < 0) {
      hi = mid;
    }
    else {
      lo = mid + 1;
    }
  }
  *found = false;
  return lo;
}

/// The context a tree scope is nested in: the one gtext_css_function_set_link() said, else the document's (0) for any other tree: a scope nobody described is a shadow tree whose host is
/// in the document, and the document has none.
static uint32_t parent_context(const GTEXT_CSS_Function_Set * s, uint32_t context) {
  size_t lo = 0, hi = s->nlinks;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    if (s->links[mid].context == context) {
      return s->links[mid].parent;
    }
    if (context < s->links[mid].context) {
      hi = mid;
    }
    else {
      lo = mid + 1;
    }
  }
  return 0;
}

/// "first search only the tree-scoped names associated with the same root as the tree-scoped reference. If no relevant tree-scoped name is found, and the root is a shadow root, then
/// repeat this search in the root's host's node tree (recursively)" (CSS Shadow Module 1, "Tree-Scoped Names and References", for a name that is global): the definition of the name the
/// tree `context` has, else the nearest enclosing tree's.
static const css_fn_def * find_scoped(const GTEXT_CSS_Function_Set * s, css_fn_def * const * v, size_t n, const char * name, size_t length, uint32_t context, size_t * work) {
  for (size_t guard = 0; guard <= s->nlinks + 1; guard++) {
    bool found = false;
    const size_t at = search_in(v, n, name, length, context, &found, work);
    if (found) {
      return v[at];
    }
    if (context == 0) {
      return NULL;
    }
    context = parent_context(s, context);   /* a link's parent is below the context (gtext_css_function_set_link()): this ends */
  }
  return NULL;
}

const css_fn_def * css_mixin_set_find(const GTEXT_CSS_Function_Set * s, const char * name, size_t length, uint32_t context, size_t * work) {
  if (!s || !name) {
    return NULL;
  }
  return find_scoped(s, s->mdefs, s->nmdefs, name, length, context, work);
}

const css_fn_def * css_function_set_find(const GTEXT_CSS_Function_Set * s, const char * name, size_t length, uint32_t context, size_t * work) {
  if (!s || !name) {
    return NULL;
  }
  return find_scoped(s, s->defs, s->ndefs, name, length, context, work);
}

static void fill_info(const css_fn_def * d, GTEXT_CSS_Function_Info * info) {
  memset(info, 0, sizeof *info);
  info->name.data = d->name;
  info->name.length = d->name_len;
  info->parameter_count = d->nparams;
  info->has_returns = d->returns != NULL;
  if (d->returns) {
    info->returns.data = d->returns->text;
    info->returns.length = d->returns->len;
  }
  info->has_result = d->has_result;
  info->rule = d->rule;
  info->layer = d->layer;
  info->sheet = d->sheet;
  info->context = d->context;
}

static void fill_parameter(const css_fn_def * d, size_t index, GTEXT_CSS_Function_Parameter * out) {
  const css_fn_param * p = &d->params[index];
  memset(out, 0, sizeof *out);
  out->name.data = p->name;
  out->name.length = p->name_len;
  out->has_type = p->type != NULL;
  if (p->type) {
    out->type.data = p->type->text;
    out->type.length = p->type->len;
  }
  out->has_default = p->has_default;
  if (p->has_default) {
    out->default_value.data = p->default_text;
    out->default_value.length = p->default_len;
  }
}

bool gtext_css_function_at(const GTEXT_CSS_Function_Set * s, size_t index, GTEXT_CSS_Function_Info * info) {
  if (!s || !info || index >= s->ndefs) {
    return false;
  }
  fill_info(s->defs[index], info);
  return true;
}

bool gtext_css_function_find(const GTEXT_CSS_Function_Set * s, const char * name, size_t length, GTEXT_CSS_Function_Info * info) {
  return gtext_css_function_find_in(s, name, length, 0, info);
}

bool gtext_css_function_find_in(const GTEXT_CSS_Function_Set * s, const char * name, size_t length, uint32_t context, GTEXT_CSS_Function_Info * info) {
  const css_fn_def * d = css_function_set_find(s, name, length, context, NULL);
  if (!d || !info) {
    return false;
  }
  fill_info(d, info);
  return true;
}

bool gtext_css_function_parameter(const GTEXT_CSS_Function_Set * s, const char * name, size_t length, size_t index, GTEXT_CSS_Function_Parameter * out) {
  return gtext_css_function_parameter_in(s, name, length, 0, index, out);
}

bool gtext_css_function_parameter_in(const GTEXT_CSS_Function_Set * s, const char * name, size_t length, uint32_t context, size_t index, GTEXT_CSS_Function_Parameter * out) {
  const css_fn_def * d = css_function_set_find(s, name, length, context, NULL);
  if (!d || !out || index >= d->nparams) {
    return false;
  }
  fill_parameter(d, index, out);
  return true;
}

size_t gtext_css_mixin_count(const GTEXT_CSS_Function_Set * s) {
  return s ? s->nmdefs : 0;
}

bool gtext_css_mixin_find(const GTEXT_CSS_Function_Set * s, const char * name, size_t length, GTEXT_CSS_Function_Info * info) {
  return gtext_css_mixin_find_in(s, name, length, 0, info);
}

bool gtext_css_mixin_find_in(const GTEXT_CSS_Function_Set * s, const char * name, size_t length, uint32_t context, GTEXT_CSS_Function_Info * info) {
  const css_fn_def * d = css_mixin_set_find(s, name, length, context, NULL);
  if (!d || !info) {
    return false;
  }
  fill_info(d, info);
  return true;
}

bool gtext_css_mixin_parameter(const GTEXT_CSS_Function_Set * s, const char * name, size_t length, size_t index, GTEXT_CSS_Function_Parameter * out) {
  const css_fn_def * d = css_mixin_set_find(s, name, length, 0, NULL);
  if (!d || !out || index >= d->nparams) {
    return false;
  }
  fill_parameter(d, index, out);
  return true;
}

GTEXT_CSS_Status gtext_css_function_set_context(GTEXT_CSS_Function_Set * s, uint32_t context) {
  if (!s) {
    return GTEXT_CSS_E_INVALID;
  }
  s->context = context;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_css_function_set_home(GTEXT_CSS_Function_Set * s, uint32_t context) {
  if (!s) {
    return GTEXT_CSS_E_INVALID;
  }
  s->home = context;
  return GTEXT_CSS_OK;
}

uint32_t css_function_set_home(const GTEXT_CSS_Function_Set * s) {
  return s ? s->home : 0;
}

GTEXT_CSS_Status gtext_css_function_set_link(GTEXT_CSS_Function_Set * s, uint32_t context, uint32_t parent) {
  if (!s || context == 0 || parent >= context) {
    return GTEXT_CSS_E_INVALID;   /* the document has no host; a tree is nested in one that comes before it ("in shadow-including tree order"), which is what ends a search up the trees */
  }
  size_t lo = 0, hi = s->nlinks;
  while (lo < hi) {
    const size_t mid = lo + (hi - lo) / 2;
    if (s->links[mid].context == context) {
      return s->links[mid].parent == parent ? GTEXT_CSS_OK : GTEXT_CSS_E_INVALID;
    }
    if (context < s->links[mid].context) {
      hi = mid;
    }
    else {
      lo = mid + 1;
    }
  }
  if (s->nlinks == s->caplinks) {
    const size_t cap = s->caplinks ? s->caplinks * 2 : 8;
    scope_link * bigger = gtext_allocator_realloc(&s->alloc, s->links, cap * sizeof *bigger);
    if (!bigger) {
      return GTEXT_CSS_E_OOM;
    }
    s->links = bigger;
    s->caplinks = cap;
  }
  memmove(&s->links[lo + 1], &s->links[lo], (s->nlinks - lo) * sizeof *s->links);
  s->links[lo].context = context;
  s->links[lo].parent = parent;
  s->nlinks++;
  return GTEXT_CSS_OK;
}

/* ---- the prelude -------------------------------------------------------------------------------------- */

static bool is_ws(const GTEXT_CSS_Component_Value * v) {
  return v->kind == GTEXT_CSS_VALUE_TOKEN && v->type == GTEXT_CSS_TOKEN_WHITESPACE;
}

static bool ieq(const GTEXT_CSS_String * s, const char * lower) {
  return css_ascii_ieq(s, lower);
}

void css_values_trim(const GTEXT_CSS_Component_Value * v, size_t * a, size_t * b) {
  while (*a < *b && is_ws(&v[*a])) {
    (*a)++;
  }
  while (*b > *a && is_ws(&v[*b - 1])) {
    (*b)--;
  }
}

/// What reading a piece of the prelude found.
typedef enum {
  PRE_OK = -1,
  PRE_BAD_PRELUDE = GTEXT_CSS_FN_BAD_PRELUDE,
  PRE_BAD_NAME = GTEXT_CSS_FN_BAD_NAME,
  PRE_BAD_PARAMETER = GTEXT_CSS_FN_BAD_PARAMETER,
  PRE_DUPLICATE = GTEXT_CSS_FN_DUPLICATE_PARAMETER,
  PRE_BAD_TYPE = GTEXT_CSS_FN_BAD_TYPE,
  PRE_BAD_DEFAULT = GTEXT_CSS_FN_BAD_DEFAULT,
  PRE_BAD_RETURNS = GTEXT_CSS_FN_BAD_RETURNS
} pre_verdict;

static char * copy_n(const GTEXT_Allocator * a, const char * s, size_t n) {
  char * c = gtext_allocator_malloc((GTEXT_Allocator *)a, n + 1);
  if (!c) {
    return NULL;
  }
  if (n) {
    memcpy(c, s, n);
  }
  c[n] = '\0';
  return c;
}

GTEXT_CSS_Status css_read_type(const GTEXT_CSS_Registry * registry, const GTEXT_Allocator * alloc, const GTEXT_CSS_Component_Value * v, size_t a, size_t b, css_compiled_syntax ** type,
    bool * ok) {
  *type = NULL;
  *ok = false;
  css_values_trim(v, &a, &b);
  if (a == b) {
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Component_Value * inner = v + a;
  size_t n = b - a;
  bool wrapped = false;
  if (n == 1 && v[a].kind == GTEXT_CSS_VALUE_FUNCTION && ieq(&v[a].value, "type")) {
    size_t ia = 0, ib = v[a].child_count;
    css_values_trim(v[a].children, &ia, &ib);   /* `type( <length> )`: the white space inside the parentheses is not part of the syntax */
    inner = v[a].children + ia;
    n = ib - ia;
    wrapped = true;
  }
  GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
  so.allocator = alloc;
  char * text = NULL;
  size_t length = 0;
  GTEXT_CSS_Status st = n ? gtext_css_serialize_values_buffer(inner, n, &so, &text, &length) : GTEXT_CSS_E_GRAMMAR;
  if (st == GTEXT_CSS_E_OOM) {
    return st;
  }
  if (st != GTEXT_CSS_OK) {
    return GTEXT_CSS_OK;
  }
  css_compiled_syntax * c = NULL;
  st = css_registry_compile_syntax(registry, text, length, &c);
  gtext_allocator_free((GTEXT_Allocator *)alloc, text);
  if (st == GTEXT_CSS_E_OOM) {
    return st;
  }
  if (st != GTEXT_CSS_OK) {
    return GTEXT_CSS_OK;   /* not a syntax string, or a component that is no type: the rule is invalid, not the library */
  }
  if (!wrapped && (c->syntax->universal || c->syntax->ncomps != 1)) {
    css_compiled_syntax_free(c);
    return GTEXT_CSS_OK;
  }
  *type = c;
  *ok = true;
  return GTEXT_CSS_OK;
}

/// Read a <css-type> of a parameter or a return type; `*verdict` is PRE_OK when the values are one.
static GTEXT_CSS_Status read_type(GTEXT_CSS_Function_Set * s, const GTEXT_CSS_Component_Value * v, size_t a, size_t b, css_compiled_syntax ** type, pre_verdict * verdict) {
  bool ok = false;
  const GTEXT_CSS_Status st = css_read_type(s->registry, &s->alloc, v, a, b, type, &ok);
  *verdict = ok ? PRE_OK : PRE_BAD_TYPE;
  return st;
}

/// Whether the values are a <declaration-value> at the top level: none of the tokens is a `;`, a `!`, a bad string or url or a closing bracket that opens nothing. Nothing at
/// all is accepted, because both places that ask allow an empty one: "<default-value> = <declaration-value>?" ("an empty default value (like `@function --x(--arg:){}`) is
/// perfectly valid") and the arguments of a <dashed-function>, "[ <declaration-value>? ]#? ,?" ("a comma-separated list of anything (including an empty value)").
bool css_declaration_value_ok(const GTEXT_CSS_Component_Value * v, size_t a, size_t b) {
  css_values_trim(v, &a, &b);
  for (size_t i = a; i < b; i++) {
    if (v[i].kind != GTEXT_CSS_VALUE_TOKEN) {
      continue;
    }
    switch (v[i].type) {
    case GTEXT_CSS_TOKEN_SEMICOLON:
    case GTEXT_CSS_TOKEN_BAD_STRING:
    case GTEXT_CSS_TOKEN_BAD_URL:
    case GTEXT_CSS_TOKEN_CLOSE_PAREN:
    case GTEXT_CSS_TOKEN_CLOSE_SQUARE:
    case GTEXT_CSS_TOKEN_CLOSE_CURLY:
      return false;
    case GTEXT_CSS_TOKEN_DELIM:
      if (v[i].delim == '!') {
        return false;
      }
      break;
    default:
      break;
    }
  }
  return true;
}

/// One parameter: `--name [<type>] [: <default>]`. On a PRE_OK verdict `*p` is filled (owned by the caller).
static GTEXT_CSS_Status read_param(GTEXT_CSS_Function_Set * s, const GTEXT_CSS_Component_Value * v, size_t a, size_t b, css_fn_param * p, pre_verdict * verdict) {
  memset(p, 0, sizeof *p);
  *verdict = PRE_BAD_PARAMETER;
  css_values_trim(v, &a, &b);
  if (a == b) {
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Component_Value * nm = &v[a];
  if (nm->kind != GTEXT_CSS_VALUE_TOKEN || nm->type != GTEXT_CSS_TOKEN_IDENT || !css_creg_name_ok(nm->value.data, nm->value.length)) {
    return GTEXT_CSS_OK;
  }
  size_t colon = b;
  for (size_t k = a + 1; k < b; k++) {
    if (v[k].kind == GTEXT_CSS_VALUE_TOKEN && v[k].type == GTEXT_CSS_TOKEN_COLON) {
      colon = k;
      break;
    }
  }
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  pre_verdict tv = PRE_OK;
  size_t ta = a + 1, tb = colon;
  css_values_trim(v, &ta, &tb);
  if (ta < tb) {
    st = read_type(s, v, ta, tb, &p->type, &tv);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    if (tv != PRE_OK) {
      *verdict = PRE_BAD_TYPE;
      return GTEXT_CSS_OK;
    }
  }
  if (colon < b) {
    size_t da = colon + 1, db = b;
    css_values_trim(v, &da, &db);
    if (!css_declaration_value_ok(v, da, db)) {
      css_compiled_syntax_free(p->type);
      p->type = NULL;
      *verdict = PRE_BAD_DEFAULT;
      return GTEXT_CSS_OK;
    }
    if (p->type && !p->type->syntax->universal) {
      /* "If a default value and a parameter type are both provided, then the default value must parse successfully according to that parameter type's syntax." A default
         that holds a substitution function is only a value when it is substituted: it is checked then. */
      bool sub = false;
      st = gtext_css_has_arbitrary_substitution(v + da, db - da, &s->alloc, &sub);
      if (st != GTEXT_CSS_OK) {
        css_compiled_syntax_free(p->type);
        p->type = NULL;
        return st;
      }
      if (!sub) {
        bool matched = false;
        css_syn_match m;
        memset(&m, 0, sizeof m);
        st = css_syntax_match(p->type->syntax, p->type->compiled, v + da, db - da, css_registry_match_options(s->registry), &matched, &m);
        gtext_css_value_set_free(m.set);
        if (st != GTEXT_CSS_OK) {
          css_compiled_syntax_free(p->type);
          p->type = NULL;
          return st;
        }
        if (!matched) {
          css_compiled_syntax_free(p->type);
          p->type = NULL;
          *verdict = PRE_BAD_DEFAULT;
          return GTEXT_CSS_OK;
        }
      }
    }
    GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
    so.allocator = &s->alloc;
    char * text = NULL;
    size_t length = 0;
    st = gtext_css_serialize_values_buffer(v + da, db - da, &so, &text, &length);
    if (st != GTEXT_CSS_OK) {
      css_compiled_syntax_free(p->type);
      p->type = NULL;
      return st;
    }
    p->default_text = text;
    p->default_len = length;
    p->has_default = true;
  }
  p->name = copy_n(&s->alloc, nm->value.data, nm->value.length);
  if (!p->name) {
    css_compiled_syntax_free(p->type);
    p->type = NULL;
    gtext_allocator_free(&s->alloc, p->default_text);
    p->default_text = NULL;
    return GTEXT_CSS_E_OOM;
  }
  p->name_len = nm->value.length;
  *verdict = PRE_OK;
  return GTEXT_CSS_OK;
}

static void param_free(const GTEXT_Allocator * a, css_fn_param * p) {
  gtext_allocator_free((GTEXT_Allocator *)a, p->name);
  css_compiled_syntax_free(p->type);
  gtext_allocator_free((GTEXT_Allocator *)a, p->default_text);
  memset(p, 0, sizeof *p);
}

/// The prelude of a rule: `--name(<parameters>) [returns <type>]`. On PRE_OK, `*def` is the definition (owned) without its body facts.
static GTEXT_CSS_Status read_prelude(GTEXT_CSS_Function_Set * s, const GTEXT_CSS_Rule * rule, css_fn_def ** def, pre_verdict * verdict) {
  *def = NULL;
  *verdict = PRE_BAD_PRELUDE;
  const GTEXT_CSS_Component_Value * p = rule->prelude;
  size_t a = 0, b = rule->prelude_count;
  css_values_trim(p, &a, &b);
  if (a == b) {
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Component_Value * fn = &p[a];
  if (fn->kind != GTEXT_CSS_VALUE_FUNCTION) {
    return GTEXT_CSS_OK;   /* `--foo (--x)` is an identifier and a block */
  }
  if (!css_creg_name_ok(fn->value.data, fn->value.length)) {
    *verdict = PRE_BAD_NAME;
    return GTEXT_CSS_OK;
  }
  css_fn_def * d = gtext_allocator_calloc(&s->alloc, 1, sizeof *d);
  if (!d) {
    return GTEXT_CSS_E_OOM;
  }
  d->alloc = s->alloc;
  d->name = copy_n(&s->alloc, fn->value.data, fn->value.length);
  if (!d->name) {
    gtext_allocator_free(&s->alloc, d);
    return GTEXT_CSS_E_OOM;
  }
  d->name_len = fn->value.length;
  d->rule = rule;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  /* the parameters, split at the commas of the function's own level */
  const GTEXT_CSS_Component_Value * args = fn->children;
  const size_t na = fn->child_count;
  size_t pa = 0, pb = na;
  css_values_trim(args, &pa, &pb);
  /* "<@function> = @function <function-token> <function-parameter>#? ,? )" and "A final trailing comma is allowed after the arguments, to make formatting arguments across
     multiple lines easier": one comma at the end is not a separator. `(,)` is not "after the arguments" (there are none) and stays invalid, as the page at-function-parsing.html
     has it. */
  if (pa < pb && pb - pa > 1 && args[pb - 1].kind == GTEXT_CSS_VALUE_TOKEN && args[pb - 1].type == GTEXT_CSS_TOKEN_COMMA) {
    pb--;
    css_values_trim(args, &pa, &pb);
  }
  pre_verdict v = PRE_OK;
  if (pa < pb) {
    size_t count = 1;
    for (size_t i = pa; i < pb; i++) {
      count += args[i].kind == GTEXT_CSS_VALUE_TOKEN && args[i].type == GTEXT_CSS_TOKEN_COMMA;
    }
    if (count > s->opt.max_parameters) {
      v = PRE_BAD_PARAMETER;
    }
    else {
      d->params = gtext_allocator_calloc(&s->alloc, count, sizeof *d->params);
      if (!d->params) {
        st = GTEXT_CSS_E_OOM;
      }
      size_t from = pa;
      for (size_t i = pa; st == GTEXT_CSS_OK && v == PRE_OK && i <= pb; i++) {
        if (i < pb && !(args[i].kind == GTEXT_CSS_VALUE_TOKEN && args[i].type == GTEXT_CSS_TOKEN_COMMA)) {
          continue;
        }
        s->work++;
        css_fn_param prm;
        st = read_param(s, args, from, i, &prm, &v);
        if (st != GTEXT_CSS_OK) {
          break;
        }
        if (v == PRE_OK) {
          for (size_t k = 0; k < d->nparams; k++) {
            if (d->params[k].name_len == prm.name_len && memcmp(d->params[k].name, prm.name, prm.name_len) == 0) {
              v = PRE_DUPLICATE;
              break;
            }
          }
          if (v != PRE_OK) {
            param_free(&s->alloc, &prm);
          }
          else {
            d->params[d->nparams++] = prm;
          }
        }
        from = i + 1;
      }
    }
  }
  /* what follows: nothing, or `returns <type>` */
  if (st == GTEXT_CSS_OK && v == PRE_OK) {
    size_t ra = a + 1, rb = b;
    css_values_trim(p, &ra, &rb);
    if (ra < rb) {
      if (p[ra].kind != GTEXT_CSS_VALUE_TOKEN || p[ra].type != GTEXT_CSS_TOKEN_IDENT || !ieq(&p[ra].value, "returns")) {
        v = PRE_BAD_RETURNS;
      }
      else {
        pre_verdict tv = PRE_OK;
        st = read_type(s, p, ra + 1, rb, &d->returns, &tv);
        if (st == GTEXT_CSS_OK && tv != PRE_OK) {
          v = PRE_BAD_RETURNS;
        }
      }
    }
  }
  if (st != GTEXT_CSS_OK || v != PRE_OK) {
    css_fn_def_free(d);
    *verdict = v == PRE_OK ? PRE_BAD_PRELUDE : v;
    return st;
  }
  *def = d;
  *verdict = PRE_OK;
  return GTEXT_CSS_OK;
}

/* ---- the body ----------------------------------------------------------------------------------------- */

typedef struct {
  const GTEXT_CSS_Rule * rule;
  size_t item;
} body_frame;

static bool is_conditional(const GTEXT_CSS_Rule * r) {
  return r->kind == GTEXT_CSS_RULE_AT && (ieq(&r->name, "media") || ieq(&r->name, "supports") || ieq(&r->name, "container"));
}

/// Look through the body: whether it has a `result`, and which declarations are neither that nor a custom property (reported). Conditional group rules are entered with a stack of
/// their own, not the C stack.
static GTEXT_CSS_Status read_body(GTEXT_CSS_Function_Set * s, const GTEXT_CSS_Rule * rule, css_fn_def * d) {
  size_t cap = 16, top = 0;
  body_frame * stack = gtext_allocator_malloc(&s->alloc, cap * sizeof *stack);
  if (!stack) {
    return GTEXT_CSS_E_OOM;
  }
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  stack[top++] = (body_frame){rule, 0};
  while (top && st == GTEXT_CSS_OK) {
    body_frame * f = &stack[top - 1];
    if (f->item >= f->rule->content_count) {
      top--;
      continue;
    }
    const GTEXT_CSS_Block_Item * item = &f->rule->contents[f->item++];
    s->work++;
    if (item->kind == GTEXT_CSS_ITEM_RULE) {
      if (item->rule && is_conditional(item->rule)) {
        if (top >= s->opt.max_rule_depth) {
          st = GTEXT_CSS_E_LIMIT_DEPTH;
          break;
        }
        if (top == cap) {
          if (cap > SIZE_MAX / 2 / sizeof *stack) {
            st = GTEXT_CSS_E_OOM;
            break;
          }
          body_frame * bigger = gtext_allocator_realloc(&s->alloc, stack, cap * 2 * sizeof *stack);
          if (!bigger) {
            st = GTEXT_CSS_E_OOM;
            break;
          }
          stack = bigger;
          cap *= 2;
        }
        stack[top++] = (body_frame){item->rule, 0};
      }
      continue;
    }
    for (size_t k = 0; k < item->declaration_count && st == GTEXT_CSS_OK; k++) {
      const GTEXT_CSS_Declaration * decl = &item->declarations[k];
      s->work++;
      if (ieq(&decl->name, "result") && !decl->important) {
        /* a value that is not a <declaration-value> (a stray `)`) is an invalid declaration, ignored as in any rule: the function has no result by it */
        d->has_result = d->has_result || css_declaration_value_ok(decl->value, 0, decl->value_count);
      }
      else if (decl->name.length > 2 && decl->name.data[0] == '-' && decl->name.data[1] == '-') {
        continue;   /* a local variable */
      }
      else {
        st = diagnose(s, GTEXT_CSS_FN_UNKNOWN_DESCRIPTOR, decl->name.data, decl->name.length, rule, &decl->span,
            "Unknown descriptors are invalid and ignored, but do not make the @function rule itself invalid (a result descriptor takes no !important).");
      }
    }
  }
  gtext_allocator_free(&s->alloc, stack);
  return st;
}

/* ---- one rule ----------------------------------------------------------------------------------------- */

/// The layer registry of the rules of a context (NULL before a sheet of it was read).
static const GTEXT_CSS_Layer_Registry * layers_of(const GTEXT_CSS_Function_Set * s, uint32_t context) {
  for (size_t i = 0; i < s->nlregs; i++) {
    if (s->lregs[i].context == context) {
      return s->lregs[i].layers;
    }
  }
  return NULL;
}

/// Which of two layers the cascade sorts later: -1, 0 or 1 (as css_at_property.c: the order of two layers that exist does not change when another is declared).
static int layer_compare(const GTEXT_CSS_Layer_Registry * layers, GTEXT_CSS_Layer_Id a, GTEXT_CSS_Layer_Id b) {
  if (a == b) {
    return 0;
  }
  if (a == GTEXT_CSS_LAYER_NONE) {
    return 1;
  }
  if (b == GTEXT_CSS_LAYER_NONE) {
    return -1;
  }
  enum { MAX = 257 };
  GTEXT_CSS_Layer_Id ca[MAX], cb[MAX];
  size_t na = 0, nb = 0;
  for (int side = 0; side < 2; side++) {
    GTEXT_CSS_Layer_Id * chain = side ? cb : ca;
    size_t n = 0;
    for (GTEXT_CSS_Layer_Id id = side ? b : a; id != GTEXT_CSS_LAYER_NONE && n < MAX;) {
      GTEXT_CSS_Layer_Info info;
      if (!gtext_css_layer_info(layers, id, &info)) {
        break;
      }
      chain[n++] = id;
      id = info.parent;
    }
    if (side) {
      nb = n;
    }
    else {
      na = n;
    }
  }
  size_t i = 0;
  while (i < na && i < nb && ca[na - 1 - i] == cb[nb - 1 - i]) {
    i++;
  }
  if (i == na) {
    return 1;
  }
  if (i == nb) {
    return -1;
  }
  return ca[na - 1 - i] < cb[nb - 1 - i] ? -1 : 1;
}

static const char * const kMessages[] = {
  [GTEXT_CSS_FN_BAD_PRELUDE] = "@function <function-token> <function-parameter>#? ) [ returns <css-type> ]? { ... }: the prelude is not that, so the rule is invalid.",
  [GTEXT_CSS_FN_BAD_NAME] = "\"The <function-token> production must start with two dashes (U+002D HYPHEN-MINUS), similar to <dashed-ident>, or else the definition is invalid.\"",
  [GTEXT_CSS_FN_BAD_PARAMETER] = "<function-parameter> = <custom-property-name> <css-type>? [ : <default-value> ]?: the parameter is not that, so the rule is invalid.",
  [GTEXT_CSS_FN_DUPLICATE_PARAMETER] = "\"If the function parameters contain the same <custom-property-name> more than once, then the @function rule is invalid.\"",
  [GTEXT_CSS_FN_BAD_TYPE] = "<css-type> = <syntax-component> | <type()>: a syntax that is not one component has to be wrapped in type(), so the rule is invalid.",
  [GTEXT_CSS_FN_BAD_DEFAULT] = "\"If a default value and a parameter type are both provided, then the default value must parse successfully according to that parameter type's syntax. Otherwise, the @function rule is invalid.\"",
  [GTEXT_CSS_FN_BAD_RETURNS] = "Only [ returns <css-type> ]? may follow the parameters: the rule is invalid.",
};

/// A growing text for the copy of a rule.
typedef struct {
  const GTEXT_Allocator * alloc;
  char * data;
  size_t len, cap;
} cbuf;

static GTEXT_Markup_Status cbuf_write(void * user, const char * bytes, size_t n) {
  cbuf * b = user;
  if (b->len + n + 1 > b->cap) {
    size_t cap = b->cap ? b->cap : 256;
    while (cap < b->len + n + 1) {
      cap *= 2;
    }
    GTEXT_Allocator a = *b->alloc;
    char * g = gtext_allocator_realloc(&a, b->data, cap);
    if (!g) {
      return GTEXT_MARKUP_E_OOM;
    }
    b->data = g;
    b->cap = cap;
  }
  memcpy(b->data + b->len, bytes, n);
  b->len += n;
  b->data[b->len] = '\0';
  return GTEXT_MARKUP_OK;
}

/// Replace the borrowed rule of a definition with a copy the definition owns: the rule written and read again.
static GTEXT_CSS_Status own_rule(GTEXT_CSS_Function_Set * s, css_fn_def * d) {
  cbuf b = {&s->alloc, NULL, 0, 0};
  GTEXT_Markup_Sink sink = {cbuf_write, &b};
  GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
  so.allocator = &s->alloc;
  GTEXT_CSS_Status st = gtext_css_serialize_rule(d->rule, false, &so, &sink);
  if (st == GTEXT_CSS_E_WRITE) {
    st = GTEXT_CSS_E_OOM;
  }
  if (st == GTEXT_CSS_OK) {
    GTEXT_CSS_Parse_Options po = gtext_css_parse_options_default();
    po.allocator = &s->alloc;
    po.count_errors_only = true;
    GTEXT_CSS_Tree * tree = NULL;
    st = gtext_css_parse_rule(b.data ? b.data : "", b.len, &po, &tree, NULL);
    if (st == GTEXT_CSS_OK && (tree->syntax_error != GTEXT_CSS_SYNTAX_NONE || tree->rule_count != 1)) {
      gtext_css_tree_free(tree);
      st = GTEXT_CSS_E_INTERNAL;
    }
    if (st == GTEXT_CSS_OK) {
      d->own_tree = tree;
      d->rule = &tree->rules[0];
      d->own_text = b.data;
      d->own_len = b.len;
      return GTEXT_CSS_OK;
    }
  }
  GTEXT_Allocator a = s->alloc;
  gtext_allocator_free(&a, b.data);
  return st;
}

bool css_function_sets_equal(const GTEXT_CSS_Function_Set * x, const GTEXT_CSS_Function_Set * y) {
  if (x == y) {
    return true;
  }
  const size_t nx = x ? x->ndefs : 0, ny = y ? y->ndefs : 0;
  if (nx != ny || (x ? x->total : 0) != (y ? y->total : 0) || (x ? x->nmdefs : 0) != (y ? y->nmdefs : 0)) {
    return false;
  }
  /* which tree scope is nested in which decides what a call finds (gtext_css_function_set_link()), so it is part of what the sets define */
  const size_t lx = x ? x->nlinks : 0, ly = y ? y->nlinks : 0;
  if (lx != ly) {
    return false;
  }
  for (size_t i = 0; i < lx; i++) {
    if (x->links[i].context != y->links[i].context || x->links[i].parent != y->links[i].parent) {
      return false;
    }
  }
  for (size_t i = 0; i < nx + (x ? x->nmdefs : 0); i++) {
    const css_fn_def * a = i < nx ? x->defs[i] : x->mdefs[i - nx], * b = i < nx ? y->defs[i] : y->mdefs[i - nx];
    if (a->name_len != b->name_len || memcmp(a->name, b->name, a->name_len) != 0 || a->layer != b->layer || a->context != b->context) {
      return false;
    }
    if (a->own_text || b->own_text) {
      if (a->own_len != b->own_len || !a->own_text || !b->own_text || memcmp(a->own_text, b->own_text, a->own_len) != 0) {
        return false;
      }
    }
    else if (a->rule != b->rule) {
      return false;
    }
  }
  return true;
}

static GTEXT_CSS_Status handle_function(GTEXT_CSS_Function_Set * s, const GTEXT_CSS_Rule * rule, GTEXT_CSS_Layer_Id layer, bool * defined) {
  s->work++;
  if (defined) {
    *defined = false;
  }
  css_fn_def * d = NULL;
  pre_verdict verdict = PRE_BAD_PRELUDE;
  GTEXT_CSS_Status st = GTEXT_CSS_OK;
  if (rule->has_block) {
    st = read_prelude(s, rule, &d, &verdict);
  }
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (verdict != PRE_OK || !d) {
    const GTEXT_CSS_Function_Reason reason = (GTEXT_CSS_Function_Reason)(verdict == PRE_OK ? PRE_BAD_PRELUDE : verdict);
    return diagnose(s, reason, "", 0, rule, &rule->span, kMessages[reason]);
  }
  st = read_body(s, rule, d);
  if (st != GTEXT_CSS_OK) {
    css_fn_def_free(d);
    return st;
  }
  d->layer = layer;
  d->context = s->context;
  d->sheet = s->sheets ? s->sheets - 1 : 0;
  d->rule_id = rule->id;
  d->rule_span = rule->span;
  if (s->opt.own_rules) {
    st = own_rule(s, d);
    if (st != GTEXT_CSS_OK) {
      css_fn_def_free(d);
      return st;
    }
  }
  /* "If more than one @function exists for a given name": in one tree scope; a name another tree scope defines is that tree's own */
  bool found = false;
  const size_t at = search_in(s->defs, s->ndefs, d->name, d->name_len, d->context, &found, &s->work);
  if (!found && s->ndefs >= s->opt.max_functions) {
    css_fn_def_free(d);
    return GTEXT_CSS_E_LIMIT_REGISTRY;
  }
  if (found) {
    css_fn_def * held = s->defs[at];
    if (layer_compare(layers_of(s, d->context), layer, held->layer) < 0) {
      /* "the rule in the stronger cascade layer wins": a later rule in a weaker layer does not replace it */
      st = diagnose(s, GTEXT_CSS_FN_SUPERSEDED, d->name, d->name_len, rule, &rule->span,
          "\"If more than one @function exists for a given name, then the rule in the stronger cascade layer wins, and rules defined later win within the same layer.\"");
      css_fn_def_free(d);
      return st;
    }
    s->defs[at] = d;
    st = diagnose_id(s, GTEXT_CSS_FN_SUPERSEDED, held->name, held->name_len, held->rule_id, &held->rule_span,
        "\"If more than one @function exists for a given name, then the rule in the stronger cascade layer wins, and rules defined later win within the same layer.\"");
    css_fn_def_free(held);
    if (defined) {
      *defined = true;
    }
    return st;
  }
  if (s->ndefs == s->defcap) {
    const size_t cap = s->defcap ? s->defcap * 2 : 8;
    css_fn_def ** bigger = gtext_allocator_realloc(&s->alloc, s->defs, cap * sizeof *bigger);
    if (!bigger) {
      css_fn_def_free(d);
      return GTEXT_CSS_E_OOM;
    }
    s->defs = bigger;
    s->defcap = cap;
  }
  memmove(&s->defs[at + 1], &s->defs[at], (s->ndefs - at) * sizeof *s->defs);
  s->defs[at] = d;
  s->ndefs++;
  if (defined) {
    *defined = true;
  }
  return GTEXT_CSS_OK;
}

/// One `@mixin` rule: its prelude is read, a rule that is not valid is not a mixin (the at-rule reader drops it too), and of two of one name "the rule in the stronger cascade layer wins,
/// and rules defined later win within the same layer". The body is read when the mixin is applied (css_sheet.c), since what is in it is the compile's to place.
static GTEXT_CSS_Status handle_mixin(GTEXT_CSS_Function_Set * s, const GTEXT_CSS_Rule * rule, GTEXT_CSS_Layer_Id layer) {
  s->work++;
  if (!rule->has_block) {
    return GTEXT_CSS_OK;
  }
  css_fn_def * d = NULL;
  bool valid = false;
  GTEXT_CSS_Status st = css_mixin_prelude_read(s->registry, &s->alloc, rule, &d, &valid);
  if (st != GTEXT_CSS_OK || !valid || !d) {
    css_fn_def_free(d);
    return st;
  }
  if (d->nparams > s->opt.max_parameters) {
    css_fn_def_free(d);
    return GTEXT_CSS_OK;   /* too many parameters: not a mixin (as a function with that many is not valid) */
  }
  d->layer = layer;
  d->context = s->context;
  d->sheet = s->sheets ? s->sheets - 1 : 0;
  d->rule_id = rule->id;
  d->rule_span = rule->span;
  d->rule = rule;
  bool found = false;
  const size_t at = search_in(s->mdefs, s->nmdefs, d->name, d->name_len, d->context, &found, &s->work);
  if (found) {
    if (layer_compare(layers_of(s, d->context), layer, s->mdefs[at]->layer) < 0) {
      css_fn_def_free(d);   /* a later rule in a weaker layer does not replace it */
      return GTEXT_CSS_OK;
    }
    css_fn_def_free(s->mdefs[at]);
    s->mdefs[at] = d;
    return GTEXT_CSS_OK;
  }
  if (s->nmdefs >= s->opt.max_functions) {
    css_fn_def_free(d);
    return GTEXT_CSS_E_LIMIT_REGISTRY;
  }
  if (s->nmdefs == s->mdefcap) {
    const size_t cap = s->mdefcap ? s->mdefcap * 2 : 8;
    css_fn_def ** bigger = gtext_allocator_realloc(&s->alloc, s->mdefs, cap * sizeof *bigger);
    if (!bigger) {
      css_fn_def_free(d);
      return GTEXT_CSS_E_OOM;
    }
    s->mdefs = bigger;
    s->mdefcap = cap;
  }
  memmove(&s->mdefs[at + 1], &s->mdefs[at], (s->nmdefs - at) * sizeof *s->mdefs);
  s->mdefs[at] = d;
  s->nmdefs++;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status css_function_prelude_valid(const GTEXT_CSS_Registry * registry, const GTEXT_Allocator * alloc, const GTEXT_CSS_Rule * rule, bool * valid) {
  *valid = false;
  if (!rule || !rule->has_block) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Function_Options opt = gtext_css_function_options_default();
  opt.allocator = alloc;
  GTEXT_CSS_Function_Set * s = NULL;
  GTEXT_CSS_Status st = gtext_css_function_set_new(registry, &opt, &s);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  css_fn_def * d = NULL;
  pre_verdict verdict = PRE_BAD_PRELUDE;
  st = read_prelude(s, rule, &d, &verdict);
  *valid = st == GTEXT_CSS_OK && d && verdict == PRE_OK;
  css_fn_def_free(d);
  gtext_css_function_set_free(s);
  return st;
}

GTEXT_CSS_Status css_function_prelude_read(const GTEXT_CSS_Registry * registry, const GTEXT_Allocator * alloc, const GTEXT_CSS_Rule * rule, css_fn_def ** def, bool * valid) {
  *valid = false;
  *def = NULL;
  if (!rule || !rule->has_block) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Function_Options opt = gtext_css_function_options_default();
  opt.allocator = alloc;
  GTEXT_CSS_Function_Set * s = NULL;
  GTEXT_CSS_Status st = gtext_css_function_set_new(registry, &opt, &s);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  css_fn_def * d = NULL;
  pre_verdict verdict = PRE_BAD_PRELUDE;
  st = read_prelude(s, rule, &d, &verdict);
  *valid = st == GTEXT_CSS_OK && d && verdict == PRE_OK;
  if (*valid) {
    *def = d;
  }
  else {
    css_fn_def_free(d);
  }
  gtext_css_function_set_free(s);
  return st;
}

bool css_fn_param_css_type(const css_fn_param * p, const char ** text, size_t * length, bool * wrapped, bool * universal) {
  if (!p->type) {
    return false;
  }
  *text = p->type->text;
  *length = p->type->len;
  *universal = p->type->syntax->universal;
  *wrapped = p->type->syntax->universal || p->type->syntax->ncomps != 1;
  return true;
}

GTEXT_CSS_Status css_mixin_prelude_read(const GTEXT_CSS_Registry * registry, const GTEXT_Allocator * alloc, const GTEXT_CSS_Rule * rule, css_fn_def ** def, bool * valid) {
  *valid = false;
  if (def) {
    *def = NULL;
  }
  if (!rule || !rule->has_block) {
    return GTEXT_CSS_OK;
  }
  size_t a = 0, b = rule->prelude_count;
  css_values_trim(rule->prelude, &a, &b);
  if (a == b) {
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Component_Value * first = &rule->prelude[a];
  css_fn_def * d = NULL;
  if (first->kind == GTEXT_CSS_VALUE_TOKEN && first->type == GTEXT_CSS_TOKEN_IDENT) {
    /* the identifier form: "equivalent to a function token followed by an empty parameter list" */
    if (b - a != 1 || !css_creg_name_ok(first->value.data, first->value.length)) {
      return GTEXT_CSS_OK;
    }
    d = gtext_allocator_calloc((GTEXT_Allocator *)alloc, 1, sizeof *d);
    if (!d) {
      return GTEXT_CSS_E_OOM;
    }
    d->alloc = *alloc;
    d->name = copy_n(alloc, first->value.data, first->value.length);
    if (!d->name) {
      gtext_allocator_free((GTEXT_Allocator *)alloc, d);
      return GTEXT_CSS_E_OOM;
    }
    d->name_len = first->value.length;
    d->rule = rule;
  }
  else {
    GTEXT_CSS_Function_Options opt = gtext_css_function_options_default();
    opt.allocator = alloc;
    GTEXT_CSS_Function_Set * s = NULL;
    GTEXT_CSS_Status st = gtext_css_function_set_new(registry, &opt, &s);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    pre_verdict verdict = PRE_BAD_PRELUDE;
    st = read_prelude(s, rule, &d, &verdict);
    gtext_css_function_set_free(s);
    if (st != GTEXT_CSS_OK) {
      css_fn_def_free(d);
      return st;
    }
    /* there is no `returns` in a mixin: "save that it lacks a return type" */
    if (!d || verdict != PRE_OK || d->returns) {
      css_fn_def_free(d);
      return GTEXT_CSS_OK;
    }
  }
  *valid = true;
  if (def) {
    *def = d;
  }
  else {
    css_fn_def_free(d);
  }
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status css_apply_prelude_read(const GTEXT_Allocator * alloc, const GTEXT_CSS_Rule * rule, css_apply_prelude * out, bool * valid) {
  *valid = false;
  memset(out, 0, sizeof *out);
  if (!rule) {
    return GTEXT_CSS_OK;
  }
  size_t a = 0, b = rule->prelude_count;
  css_values_trim(rule->prelude, &a, &b);
  if (a == b) {
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Component_Value * first = &rule->prelude[a];
  if (b - a != 1 || !css_creg_name_ok(first->value.data, first->value.length)) {
    return GTEXT_CSS_OK;
  }
  if (first->kind == GTEXT_CSS_VALUE_TOKEN && first->type == GTEXT_CSS_TOKEN_IDENT) {
    /* "A <dashed-ident> passes no arguments. (That is, @apply --foo; is identical to @apply --foo();)" */
    out->name = first->value;
    *valid = true;
    return GTEXT_CSS_OK;
  }
  if (first->kind != GTEXT_CSS_VALUE_FUNCTION) {
    return GTEXT_CSS_OK;
  }
  const GTEXT_CSS_Component_Value * args = first->children;
  size_t pa = 0, pb = first->child_count;
  css_values_trim(args, &pa, &pb);
  /* "The comma-separated values provide the arguments to the function ... Each <declaration-value> has leading/trailing whitespace trimmed from it. If the final argument is
     empty, it's dropped." `--f()` is no argument, `--f(a,)` is one, `--f(a,,)` is two (the second empty) and `--solo(,)` is one empty argument. */
  size_t items = 1;
  for (size_t i = pa; i < pb; i++) {
    items += args[i].kind == GTEXT_CSS_VALUE_TOKEN && args[i].type == GTEXT_CSS_TOKEN_COMMA;
  }
  size_t last_from = pb;
  while (last_from > pa && !(args[last_from - 1].kind == GTEXT_CSS_VALUE_TOKEN && args[last_from - 1].type == GTEXT_CSS_TOKEN_COMMA)) {
    last_from--;
  }
  size_t lf = last_from, lt = pb;
  css_values_trim(args, &lf, &lt);
  size_t count = items;
  if (lf == lt) {            /* the final item is empty (the only item of `--f()` among them): it is dropped */
    count = items - 1;
    if (items > 1) {
      pb = last_from - 1;    /* the list ends before the final comma */
    }
  }
  css_apply_arg * list = NULL;
  if (count) {
    list = gtext_allocator_calloc((GTEXT_Allocator *)alloc, count, sizeof *list);
    if (!list) {
      return GTEXT_CSS_E_OOM;
    }
    size_t from = pa, n = 0;
    for (size_t i = pa; i <= pb; i++) {
      if (i < pb && !(args[i].kind == GTEXT_CSS_VALUE_TOKEN && args[i].type == GTEXT_CSS_TOKEN_COMMA)) {
        continue;
      }
      size_t x = from, y = i;
      css_values_trim(args, &x, &y);
      if (!css_declaration_value_ok(args, x, y)) {
        gtext_allocator_free((GTEXT_Allocator *)alloc, list);
        return GTEXT_CSS_OK;
      }
      list[n].values = args + x;
      list[n].count = y - x;
      if (y - x == 1 && args[x].kind == GTEXT_CSS_VALUE_BLOCK && args[x].type == GTEXT_CSS_TOKEN_OPEN_CURLY) {
        list[n].values = args[x].children;
        list[n].count = args[x].child_count;
        list[n].braced = true;
        size_t p = 0, q = list[n].count;
        css_values_trim(list[n].values, &p, &q);
        /* the contents of a `{}` argument are a declaration value as well ("!important invalidates mixin argument `{red !important}`", the pinned page important.html); they may be empty */
        if (q > p && !css_declaration_value_ok(list[n].values, p, q)) {
          gtext_allocator_free((GTEXT_Allocator *)alloc, list);
          return GTEXT_CSS_OK;
        }
        if (q > p) {
          list[n].values += p;   /* never an offset of zero from the NULL an empty block has */
        }
        list[n].count = q - p;
      }
      n++;
      from = i + 1;
    }
  }
  out->name = first->value;
  out->args = list;
  out->nargs = count;
  *valid = true;
  return GTEXT_CSS_OK;
}

void css_apply_prelude_free(const GTEXT_Allocator * alloc, css_apply_prelude * p) {
  gtext_allocator_free((GTEXT_Allocator *)alloc, p->args);
  memset(p, 0, sizeof *p);
}

/* ---- the walk ----------------------------------------------------------------------------------------- */

typedef struct {
  GTEXT_CSS_Function_Set * set;
  const GTEXT_CSS_Rule * failing;
  const char * detail;
  GTEXT_CSS_Status active_failure;
} walk_state;

static bool walk_active(void * user, const GTEXT_CSS_Rule * rule) {
  walk_state * w = user;
  if (w->set->opt.active_status) {
    bool applies = false;
    const GTEXT_CSS_Status st = w->set->opt.active_status(w->set->opt.user, rule, &applies);
    if (st != GTEXT_CSS_OK) {
      if (w->active_failure == GTEXT_CSS_OK) {
        w->active_failure = st;
        w->failing = rule;
      }
      return false;
    }
    return applies;
  }
  return w->set->opt.active(w->set->opt.user, rule);
}

static GTEXT_CSS_Status walk_rule(void * user, const GTEXT_CSS_Rule * rule, const GTEXT_CSS_Layer_Rule_Context * ctx) {
  walk_state * w = user;
  if (w->set->opt.mixins && ieq(&rule->name, "mixin")) {
    w->set->work++;
    /* "A @mixin rule cannot be a nested group rule; it is invalid within the body of a style rule", and a mixin in a conditional group rule is not read: what a mixin is, where it is applied,
       is decided when a sheet is compiled, before any condition is evaluated (css_sheet.h) */
    if (ctx->in_style || ctx->unresolved) {
      return GTEXT_CSS_OK;
    }
    const GTEXT_CSS_Status st = handle_mixin(w->set, rule, ctx->layer);
    if (st != GTEXT_CSS_OK) {
      w->failing = rule;
    }
    return st;
  }
  if (w->set->opt.no_functions || !ieq(&rule->name, "function")) {
    return GTEXT_CSS_OK;
  }
  w->set->work++;
  if (ctx->in_style) {
    return GTEXT_CSS_OK;   /* not valid inside a style rule */
  }
  if (ctx->unresolved) {
    w->failing = rule;
    w->detail = "an @function is inside a conditional rule and no active callback was given";
    return GTEXT_CSS_E_UNSUPPORTED;
  }
  const GTEXT_CSS_Status st = handle_function(w->set, rule, ctx->layer, NULL);
  if (st != GTEXT_CSS_OK) {
    w->failing = rule;
  }
  return st;
}

static GTEXT_CSS_Status walk_tree(GTEXT_CSS_Function_Set * s, const GTEXT_CSS_Tree * tree, GTEXT_CSS_Function_Result * result) {
  GTEXT_CSS_Status status = GTEXT_CSS_OK;
  /* the layers of a tree scope are its own: "Cascade layers are scoped to their origin and context" */
  lreg * lr_entry = NULL;
  for (size_t i = 0; i < s->nlregs; i++) {
    if (s->lregs[i].context == s->context) {
      lr_entry = &s->lregs[i];
    }
  }
  if (!lr_entry) {
    if (s->nlregs == s->caplregs) {
      const size_t cap = s->caplregs ? s->caplregs * 2 : 4;
      lreg * bigger = gtext_allocator_realloc(&s->alloc, s->lregs, cap * sizeof *bigger);
      if (!bigger) {
        status = GTEXT_CSS_E_OOM;
      }
      else {
        s->lregs = bigger;
        s->caplregs = cap;
      }
    }
    if (status == GTEXT_CSS_OK) {
      GTEXT_CSS_Layer_Options lo = gtext_css_layer_options_default();
      lo.allocator = &s->alloc;
      GTEXT_CSS_Layer_Registry * made = NULL;
      status = gtext_css_layer_registry_new(&lo, &made);
      if (status == GTEXT_CSS_OK) {
        lr_entry = &s->lregs[s->nlregs++];
        memset(lr_entry, 0, sizeof *lr_entry);
        lr_entry->context = s->context;
        lr_entry->layers = made;
      }
    }
  }
  walk_state w;
  memset(&w, 0, sizeof w);
  w.set = s;
  GTEXT_CSS_Layer_Result lr;
  memset(&lr, 0, sizeof lr);
  if (status == GTEXT_CSS_OK) {
    GTEXT_CSS_Layer_Collect_Options o;
    memset(&o, 0, sizeof o);
    o.user = &w;
    o.active = s->opt.active || s->opt.active_status ? walk_active : NULL;
    o.max_rule_depth = s->opt.max_rule_depth;
    o.on_rule = walk_rule;
    status = gtext_css_cascade_collect_layers(lr_entry->layers, GTEXT_CSS_ORIGIN_AUTHOR, GTEXT_CSS_LAYER_NONE, tree, &o, &lr);
    if (status == GTEXT_CSS_OK && w.active_failure != GTEXT_CSS_OK) {
      status = w.active_failure;
    }
  }
  if (result) {
    result->status = status;
    result->message = gtext_css_status_string(status);
    result->detail = w.detail ? w.detail : lr.detail;
    if (w.failing) {
      result->span = w.failing->span;
    }
    else if (status != GTEXT_CSS_OK) {
      result->span = lr.span;
    }
    result->work = lr_entry && lr.work >= lr_entry->layer_work ? lr.work - lr_entry->layer_work : 0;
  }
  if (lr_entry && status != GTEXT_CSS_E_OOM) {
    lr_entry->layer_work = lr.work ? lr.work : lr_entry->layer_work;
  }
  return status;
}

static void fill_result(GTEXT_CSS_Function_Result * result, GTEXT_CSS_Status status) {
  if (result) {
    memset(result, 0, sizeof *result);
    result->status = status;
    result->message = gtext_css_status_string(status);
  }
}

GTEXT_CSS_Status gtext_css_function_collect(GTEXT_CSS_Function_Set * s, const GTEXT_CSS_Tree * tree, GTEXT_CSS_Function_Result * result) {
  fill_result(result, GTEXT_CSS_OK);
  if (!s || !tree) {
    fill_result(result, GTEXT_CSS_E_INVALID);
    return GTEXT_CSS_E_INVALID;
  }
  s->sheets++;
  return walk_tree(s, tree, result);
}

GTEXT_CSS_Status gtext_css_function_collect_rules(GTEXT_CSS_Function_Set * s, const GTEXT_CSS_Rule * const * rules, size_t count, GTEXT_CSS_Function_Result * result) {
  fill_result(result, GTEXT_CSS_OK);
  if (!s || (count && !rules)) {
    fill_result(result, GTEXT_CSS_E_INVALID);
    return GTEXT_CSS_E_INVALID;
  }
  for (size_t i = 0; i < count; i++) {
    if (!rules[i]) {
      fill_result(result, GTEXT_CSS_E_INVALID);
      return GTEXT_CSS_E_INVALID;
    }
  }
  s->sheets++;
  size_t work = 0;
  for (size_t i = 0; i < count; i++) {
    GTEXT_CSS_Tree one;
    memset(&one, 0, sizeof one);
    one.kind = GTEXT_CSS_TREE_STYLESHEET;
    one.rules = rules[i];
    one.rule_count = 1;
    GTEXT_CSS_Function_Result r;
    const GTEXT_CSS_Status st = walk_tree(s, &one, &r);
    work += r.work;
    if (st != GTEXT_CSS_OK) {
      if (result) {
        *result = r;
        result->work = work;
      }
      return st;
    }
  }
  if (result) {
    result->work = work;
  }
  return GTEXT_CSS_OK;
}
