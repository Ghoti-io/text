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
 * The typed model of an at-rule (css_atrule.h): the prelude of each kind, the descriptors and declarations of its block validated through the registry, the required
 * descriptors and the allowed places from the generated tables, and CSSOM's serialization. One iterative pass over the rule's block; the nested rules (keyframe blocks, margin
 * rules, feature blocks) are rules of their own, parsed by the same function one level down (their depth is the depth of the grammar, at most two).
 */

#include <string.h>

#include <ghoti.io/text/css/css_condition.h>
#include <ghoti.io/text/css/css_animation.h>
#include <ghoti.io/text/css/css_container.h>
#include <ghoti.io/text/css/css_font_rules.h>
#include <ghoti.io/text/css/css_math.h>

#include "css_atrule_internal.h"
#include "css_atrule_tables.h"
#include "css_fndef.h"
#include "css_registry_internal.h"
#include "css_readings.h"

#define DEF_DESCRIPTORS ((size_t)4096)
#define DEF_CHILDREN ((size_t)65536)
#define DEF_DIAGS ((size_t)1024)
#define DEF_LIST ((size_t)65536)

GTEXT_CSS_Atrule_Options gtext_css_atrule_options_default(void) {
  GTEXT_CSS_Atrule_Options o;
  memset(&o, 0, sizeof o);
  o.max_descriptors = DEF_DESCRIPTORS;
  o.max_children = DEF_CHILDREN;
  o.max_diagnostics = DEF_DIAGS;
  o.max_list = DEF_LIST;
  return o;
}

static const char * const kind_names[GTEXT_CSS_ATRULE_KIND_COUNT] = {
  [GTEXT_CSS_ATRULE_UNKNOWN] = "unknown",
  [GTEXT_CSS_ATRULE_CHARSET] = "charset",
  [GTEXT_CSS_ATRULE_IMPORT] = "import",
  [GTEXT_CSS_ATRULE_NAMESPACE] = "namespace",
  [GTEXT_CSS_ATRULE_LAYER] = "layer",
  [GTEXT_CSS_ATRULE_SCOPE] = "scope",
  [GTEXT_CSS_ATRULE_PROPERTY] = "property",
  [GTEXT_CSS_ATRULE_MEDIA] = "media",
  [GTEXT_CSS_ATRULE_SUPPORTS] = "supports",
  [GTEXT_CSS_ATRULE_CONTAINER] = "container",
  [GTEXT_CSS_ATRULE_STARTING_STYLE] = "starting-style",
  [GTEXT_CSS_ATRULE_WHEN] = "when",
  [GTEXT_CSS_ATRULE_ELSE] = "else",
  [GTEXT_CSS_ATRULE_CUSTOM_MEDIA] = "custom-media",
  [GTEXT_CSS_ATRULE_FONT_FACE] = "font-face",
  [GTEXT_CSS_ATRULE_FONT_FEATURE_VALUES] = "font-feature-values",
  [GTEXT_CSS_ATRULE_FEATURE_BLOCK] = "feature-block",
  [GTEXT_CSS_ATRULE_FONT_PALETTE_VALUES] = "font-palette-values",
  [GTEXT_CSS_ATRULE_COLOR_PROFILE] = "color-profile",
  [GTEXT_CSS_ATRULE_COUNTER_STYLE] = "counter-style",
  [GTEXT_CSS_ATRULE_PAGE] = "page",
  [GTEXT_CSS_ATRULE_PAGE_MARGIN] = "page-margin",
  [GTEXT_CSS_ATRULE_KEYFRAMES] = "keyframes",
  [GTEXT_CSS_ATRULE_KEYFRAME] = "keyframe",
  [GTEXT_CSS_ATRULE_VIEW_TRANSITION] = "view-transition",
  [GTEXT_CSS_ATRULE_POSITION_TRY] = "position-try",
  [GTEXT_CSS_ATRULE_MIXIN] = "mixin",
  [GTEXT_CSS_ATRULE_APPLY] = "apply",
  [GTEXT_CSS_ATRULE_CONTENTS] = "contents",
  [GTEXT_CSS_ATRULE_PRESERVED] = "preserved",
};

const char * gtext_css_atrule_kind_name(GTEXT_CSS_Atrule_Kind kind) {
  return (unsigned)kind < (unsigned)GTEXT_CSS_ATRULE_KIND_COUNT ? kind_names[kind] : "unknown";
}

/* ---- the ledger and the rows ------------------------------------------------------------------------------------- */

static int ci_cmp(const char * a, size_t an, const char * b) {
  const size_t bn = strlen(b);
  const size_t n = an < bn ? an : bn;
  for (size_t i = 0; i < n; i++) {
    unsigned char x = (unsigned char)a[i], y = (unsigned char)b[i];
    if (x >= 'A' && x <= 'Z') {
      x = (unsigned char)(x + 32);
    }
    if (x != y) {
      return x < y ? -1 : 1;
    }
  }
  return an == bn ? 0 : (an < bn ? -1 : 1);
}

const void * css_atrule_row_find(const char * name, size_t length) {
  size_t lo = 0, hi = CSS_ATRULE_ROW_COUNT;
  while (lo < hi) {
    const size_t mid = (lo + hi) / 2;
    const int c = ci_cmp(name, length, css_atrule_rows[mid].name);
    if (c == 0) {
      return &css_atrule_rows[mid];
    }
    if (c < 0) {
      hi = mid;
    }
    else {
      lo = mid + 1;
    }
  }
  return NULL;
}

GTEXT_CSS_Atrule_Kind css_atrule_row_kind(const void * row) {
  return (GTEXT_CSS_Atrule_Kind)((const css_atrule_row *)row)->kind;
}

size_t gtext_css_atrule_ledger_count(void) {
  return CSS_ATRULE_ROW_COUNT;
}

bool gtext_css_atrule_ledger_row(size_t index, const char ** name, bool * parses, bool * validates, bool * serializes, bool * applies, bool * typed, bool * preserved) {
  if (index >= CSS_ATRULE_ROW_COUNT) {
    return false;
  }
  const css_atrule_row * r = &css_atrule_rows[index];
  if (name) {
    *name = r->name;
  }
  if (parses) {
    *parses = (r->flags & CSS_AR_F_PARSES) != 0;
  }
  if (validates) {
    *validates = (r->flags & CSS_AR_F_VALIDATES) != 0;
  }
  if (serializes) {
    *serializes = (r->flags & CSS_AR_F_SERIALIZES) != 0;
  }
  if (applies) {
    *applies = (r->flags & CSS_AR_F_APPLIES) != 0;
  }
  if (typed) {
    *typed = (r->flags & CSS_AR_F_TYPED) != 0;
  }
  if (preserved) {
    *preserved = (r->flags & CSS_AR_F_PRESERVED) != 0;
  }
  return true;
}

/* ---- the object ---------------------------------------------------------------------------------------------------- */

static void atrule_destroy(GTEXT_CSS_Atrule * a) {
  for (size_t i = 0; i < a->nds; i++) {
    gtext_css_property_value_free(&a->ds[i].pv);
  }
  for (size_t i = 0; i < a->nkids; i++) {
    gtext_css_atrule_free(a->kids[i]);
  }
  const GTEXT_Allocator al = a->alloc;
  gtext_allocator_free(&al, a->ds);
  gtext_allocator_free(&al, a->kids);
  gtext_allocator_free(&al, a->diags);
  gtext_allocator_free(&al, a->names);
  gtext_allocator_free(&al, a->quoted);
  gtext_allocator_free(&al, a->offsets);
  gtext_allocator_free(&al, a->seltext);
  gtext_allocator_free(&al, a->selrange);
  gtext_allocator_free(&al, a->selpct);
  gtext_allocator_free(&al, a->sels);
  css_arena_free(&a->arena);
  gtext_allocator_free(&al, a);
}

GTEXT_CSS_Atrule * gtext_css_atrule_retain(const GTEXT_CSS_Atrule * rule) {
  if (rule) {
    (void)gcu_atomic_int_fetch_add((GCU_Atomic_Int *)&rule->refs, 1);
  }
  return (GTEXT_CSS_Atrule *)rule;
}

void gtext_css_atrule_free(const GTEXT_CSS_Atrule * rule) {
  if (!rule) {
    return;
  }
  GTEXT_CSS_Atrule * a = (GTEXT_CSS_Atrule *)rule;
  if (gcu_atomic_int_fetch_sub(&a->refs, 1) == 1) {
    atrule_destroy(a);
  }
}

GTEXT_CSS_Atrule_Kind gtext_css_atrule_kind(const GTEXT_CSS_Atrule * rule) {
  return rule ? rule->kind : GTEXT_CSS_ATRULE_UNKNOWN;
}

const char * gtext_css_atrule_name(const GTEXT_CSS_Atrule * rule, size_t * length) {
  if (length) {
    *length = rule ? rule->name_len : 0;
  }
  return rule ? rule->name : "";
}

GTEXT_CSS_Span gtext_css_atrule_span(const GTEXT_CSS_Atrule * rule) {
  GTEXT_CSS_Span s;
  memset(&s, 0, sizeof s);
  return rule ? rule->span : s;
}

const char * gtext_css_atrule_prelude_text(const GTEXT_CSS_Atrule * rule, size_t * length) {
  if (length) {
    *length = rule ? rule->prelude_len : 0;
  }
  return rule && rule->prelude ? rule->prelude : "";
}

size_t gtext_css_atrule_prelude_read_count(const GTEXT_CSS_Atrule * rule) {
  return rule ? rule->nread : 0;
}

const char * gtext_css_atrule_prelude_read(const GTEXT_CSS_Atrule * rule, size_t index, size_t * length) {
  const char * s = rule && index < rule->nread ? rule->read[index] : NULL;
  if (length) {
    *length = s ? strlen(s) : 0;
  }
  return s;
}

size_t gtext_css_atrule_name_count(const GTEXT_CSS_Atrule * rule) {
  return rule ? rule->nnames : 0;
}

bool gtext_css_atrule_name_at(const GTEXT_CSS_Atrule * rule, size_t index, GTEXT_CSS_String * out, bool * quoted) {
  if (!rule || index >= rule->nnames) {
    return false;
  }
  if (out) {
    *out = rule->names[index];
  }
  if (quoted) {
    *quoted = rule->quoted[index];
  }
  return true;
}

size_t gtext_css_atrule_descriptor_count(const GTEXT_CSS_Atrule * rule) {
  return rule ? rule->nds : 0;
}

static void fill_desc(const atrule_desc * d, GTEXT_CSS_Atrule_Descriptor * out) {
  memset(out, 0, sizeof *out);
  out->name = d->name;
  out->name_length = d->name_len;
  out->descriptor = d->desc;
  out->property = d->property;
  out->property_id = d->prop;
  out->important = d->important;
  out->set = d->pv.set;
  out->text.data = d->text;
  out->text.length = d->text_len;
  out->declaration = d->decl;
  out->span = d->span;
}

bool gtext_css_atrule_descriptor_at(const GTEXT_CSS_Atrule * rule, size_t index, GTEXT_CSS_Atrule_Descriptor * out) {
  if (!rule || !out || index >= rule->nds) {
    return false;
  }
  fill_desc(&rule->ds[index], out);
  return true;
}

int css_atrule_find_index(const GTEXT_CSS_Atrule * a, const char * name, size_t length) {
  for (size_t i = 0; i < a->nds; i++) {
    const atrule_desc * d = &a->ds[i];
    if (d->name_len != length) {
      continue;
    }
    const bool custom = length > 2 && d->name[0] == '-' && d->name[1] == '-';
    if (custom ? memcmp(d->name, name, length) == 0 : ci_cmp(name, length, d->name) == 0) {
      return (int)i;
    }
  }
  return -1;
}

GTEXT_CSS_Status css_atrule_tokens(const GTEXT_CSS_Atrule * a, const char * name, GTEXT_CSS_Tree ** tree) {
  *tree = NULL;
  const int i = css_atrule_find_index(a, name, strlen(name));
  if (i < 0) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Parse_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &a->alloc;
  GTEXT_CSS_Result pr;
  memset(&pr, 0, sizeof pr);
  const GTEXT_CSS_Status st = gtext_css_parse_component_values(a->ds[i].text, a->ds[i].text_len, &po, tree, &pr);
  gtext_css_result_free(&pr);
  return st;
}

const atrule_desc * css_atrule_desc_at(const GTEXT_CSS_Atrule * a, size_t i) {
  return i < a->nds ? &a->ds[i] : NULL;
}

bool gtext_css_atrule_descriptor_find(const GTEXT_CSS_Atrule * rule, const char * name, size_t length, GTEXT_CSS_Atrule_Descriptor * out) {
  if (!rule || !name || !out) {
    return false;
  }
  const int i = css_atrule_find_index(rule, name, length);
  if (i < 0) {
    return false;
  }
  fill_desc(&rule->ds[i], out);
  return true;
}

size_t gtext_css_atrule_child_count(const GTEXT_CSS_Atrule * rule) {
  return rule ? rule->nkids : 0;
}

const GTEXT_CSS_Atrule * gtext_css_atrule_child_at(const GTEXT_CSS_Atrule * rule, size_t index) {
  return rule && index < rule->nkids ? rule->kids[index] : NULL;
}

bool gtext_css_atrule_defines_nothing(const GTEXT_CSS_Atrule * rule) {
  return rule && rule->defines_nothing;
}

size_t gtext_css_atrule_diagnostic_total(const GTEXT_CSS_Atrule * rule) {
  return rule ? rule->diag_total : 0;
}

bool gtext_css_atrule_diagnostic(const GTEXT_CSS_Atrule * rule, size_t index, GTEXT_CSS_Atrule_Diagnostic * out) {
  if (!rule || !out || index >= rule->ndiags) {
    return false;
  }
  *out = rule->diags[index];
  return true;
}

/* ---- the parse context ------------------------------------------------------------------------------------------------ */

typedef struct {
  const GTEXT_CSS_Registry * registry;
  GTEXT_CSS_Atrule_Options opt;
  GTEXT_CSS_Atrule * a;
  const GTEXT_CSS_Rule * rule;
  GTEXT_CSS_Atrule_Result * res;
  GTEXT_CSS_Status st;
  bool valid;
  size_t max_diag;
} ctx;

static bool grow(const GTEXT_Allocator * al, void ** p, size_t * cap, size_t need, size_t elem) {
  if (need <= *cap) {
    return true;
  }
  size_t n = *cap ? *cap * 2 : 8;
  while (n < need) {
    n *= 2;
  }
  if (n > ((size_t)-1) / elem) {
    return false;
  }
  void * q = gtext_allocator_realloc(al, *p, n * elem);
  if (!q) {
    return false;
  }
  *p = q;
  *cap = n;
  return true;
}

static GTEXT_CSS_Status fail(ctx * c, GTEXT_CSS_Status st, const GTEXT_CSS_Span * span, const char * name) {
  if (c->st == GTEXT_CSS_OK) {
    c->st = st;
  }
  if (c->res) {
    c->res->status = st;
    c->res->message = gtext_css_status_string(st);
    if (span) {
      c->res->span = *span;
    }
    if (name) {
      css_copy_name(c->res->name, sizeof c->res->name, name);
    }
  }
  return st;
}

static bool diag(ctx * c, GTEXT_CSS_Atrule_Diag_Kind kind, GTEXT_CSS_Span span, const char * reference) {
  GTEXT_CSS_Atrule * a = c->a;
  a->diag_total++;
  if (a->ndiags >= c->max_diag) {
    return true;
  }
  if (!grow(&a->alloc, (void **)&a->diags, &a->capdiags, a->ndiags + 1, sizeof *a->diags)) {
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    return false;
  }
  a->diags[a->ndiags].kind = kind;
  a->diags[a->ndiags].span = span;
  a->diags[a->ndiags].reference = reference;
  a->ndiags++;
  return true;
}

static bool is_ws(const GTEXT_CSS_Component_Value * v) {
  return v->kind == GTEXT_CSS_VALUE_TOKEN && v->type == GTEXT_CSS_TOKEN_WHITESPACE;
}

static bool only_ws(const GTEXT_CSS_Component_Value * v, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (!is_ws(&v[i])) {
      return false;
    }
  }
  return true;
}

static bool lower_eq(const GTEXT_CSS_String * s, const char * lit) {
  return css_ascii_ieq(s, lit);
}

static bool wide_keyword_name(const GTEXT_CSS_String * s) {
  return lower_eq(s, "initial") || lower_eq(s, "inherit") || lower_eq(s, "unset") || lower_eq(s, "revert") || lower_eq(s, "revert-layer") || lower_eq(s, "default");
}

static char * text_in_arena(ctx * c, const GTEXT_CSS_Component_Value * v, size_t n, size_t * len);

/// The offset of the `t` of a `to` that follows a `)` with nothing between them at the top level of an `@scope` prelude, or (size_t)-1.
static size_t scope_to_after_paren(const char * t, size_t n) {
  size_t depth = 0;
  for (size_t i = 0; i < n; i++) {
    if (t[i] == '"' || t[i] == '\'') {
      /* a string (an attribute value): its parentheses are not the prelude's */
      const char q = t[i];
      for (i++; i < n && t[i] != q; i++) {
        if (t[i] == '\\' && i + 1 < n) {
          i++;
        }
      }
    }
    else if (t[i] == '\\') {
      i++;   /* an escaped parenthesis */
    }
    else if (t[i] == '(') {
      depth++;
    }
    else if (t[i] == ')') {
      if (depth) {
        depth--;
      }
      if (depth == 0 && i + 2 < n && t[i + 1] == 't' && t[i + 2] == 'o') {
        return i + 1;
      }
    }
  }
  return (size_t)-1;
}



/// A growing text for the canonical prelude of an `@import` or `@namespace`.
typedef struct {
  const GTEXT_Allocator * alloc;
  char * data;
  size_t len, cap;
  bool failed;
} pbuf;

static GTEXT_Markup_Status pbuf_write(void * user, const char * bytes, size_t n) {
  pbuf * b = user;
  if (b->failed) {
    return GTEXT_MARKUP_E_OOM;
  }
  if (b->len + n + 1 > b->cap) {
    size_t nc = b->cap ? b->cap : 64;
    while (nc < b->len + n + 1) {
      nc *= 2;
    }
    char * nd = gtext_allocator_realloc(b->alloc, b->data, nc);
    if (!nd) {
      b->failed = true;
      return GTEXT_MARKUP_E_OOM;
    }
    b->data = nd;
    b->cap = nc;
  }
  memcpy(b->data + b->len, bytes, n);
  b->len += n;
  b->data[b->len] = 0;
  return GTEXT_MARKUP_OK;
}

static void pbuf_puts(pbuf * b, const char * s) {
  (void)pbuf_write(b, s, strlen(s));
}

static bool prelude_ws(const GTEXT_CSS_Component_Value * v) {
  return v->kind == GTEXT_CSS_VALUE_TOKEN && v->type == GTEXT_CSS_TOKEN_WHITESPACE;
}

/// CSSOM's "serialize a URL": `url("` and the string with its quotes and backslashes escaped, `")`.
static void pbuf_url(pbuf * b, const GTEXT_CSS_String * uri) {
  GTEXT_Markup_Sink sink = {pbuf_write, b};
  pbuf_puts(b, "url(");
  (void)gtext_css_serialize_string(uri->data ? uri->data : "", uri->length, &sink);
  pbuf_puts(b, ")");
}

/// The queries of `list` that keep their text as it was read (a `<general-enclosed>` written `( a )`, or closed by the end of the input), kept beside the canonical prelude: the
/// browsers write those as they were read. Nothing is kept unless the parse was given its source (GTEXT_CSS_Atrule_Options::source).
static void keep_reads(ctx * c, const GTEXT_CSS_Media_List * list) {
  GTEXT_CSS_Atrule * a = c->a;
  if (!list || !gtext_css_media_list_as_read_differs(list)) {
    return;
  }
  const size_t count = gtext_css_media_list_query_count(list);
  const char ** read = css_arena_alloc(&a->arena, (count ? count : 1) * sizeof *read);
  if (!read) {
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    return;
  }
  memset(read, 0, (count ? count : 1) * sizeof *read);
  bool any = false;
  for (size_t i = 0; i < count; i++) {
    char * closed = NULL;
    char * asread = NULL;
    size_t cn = 0, an = 0;
    GTEXT_CSS_Status st = gtext_css_media_list_serialize_query_buffer(list, i, false, &a->alloc, &closed, &cn);
    if (st == GTEXT_CSS_OK) {
      st = gtext_css_media_list_serialize_query_buffer(list, i, true, &a->alloc, &asread, &an);
    }
    if (st == GTEXT_CSS_OK && (cn != an || memcmp(closed, asread, cn) != 0)) {
      read[i] = css_arena_strdup(&a->arena, asread, an);
      if (!read[i]) {
        st = GTEXT_CSS_E_OOM;
      }
      any = true;
    }
    gtext_css_media_buffer_free(&a->alloc, closed);
    gtext_css_media_buffer_free(&a->alloc, asread);
    if (st != GTEXT_CSS_OK) {
      fail(c, st, NULL, NULL);
      return;
    }
  }
  if (any) {
    a->read = read;
    a->nread = count;
  }
}

/// The options of a media query list parse that is given the source of the prelude.
static GTEXT_CSS_Media_Options media_options(const ctx * c) {
  GTEXT_CSS_Media_Options mo = gtext_css_media_options_default();
  mo.source = c->opt.source;
  mo.source_length = c->opt.source_length;
  return mo;
}

/// The prelude of `@custom-media`: "<extension-name> [ <media-query-list> | true | false ]" (Media Queries 5): a name that is an identifier of two dashes or more, then `true`, `false`
/// or a media query list in which no query is invalid (an invalid query is `not all` in an `@media` rule, where the list is forgiving; here the grammar is not). A function token is
/// not a name (`--query(...)`), and `true` or `false` stands alone.
static bool custom_media_prelude_valid(ctx * c, const GTEXT_CSS_Component_Value * p, size_t pn) {
  size_t a = 0, b = pn;
  while (a < b && p[a].kind == GTEXT_CSS_VALUE_TOKEN && p[a].type == GTEXT_CSS_TOKEN_WHITESPACE) {
    a++;
  }
  while (b > a && p[b - 1].kind == GTEXT_CSS_VALUE_TOKEN && p[b - 1].type == GTEXT_CSS_TOKEN_WHITESPACE) {
    b--;
  }
  if (a == b || p[a].kind != GTEXT_CSS_VALUE_TOKEN || p[a].type != GTEXT_CSS_TOKEN_IDENT || p[a].value.length < 2 || p[a].value.data[0] != '-' || p[a].value.data[1] != '-') {
    return false;
  }
  a++;
  while (a < b && p[a].kind == GTEXT_CSS_VALUE_TOKEN && p[a].type == GTEXT_CSS_TOKEN_WHITESPACE) {
    a++;
  }
  if (a == b) {
    return false;
  }
  if (p[a].kind == GTEXT_CSS_VALUE_TOKEN && p[a].type == GTEXT_CSS_TOKEN_IDENT && (lower_eq(&p[a].value, "true") || lower_eq(&p[a].value, "false"))) {
    return a + 1 == b;
  }
  GTEXT_CSS_Media_List * list = NULL;
  GTEXT_CSS_Media_Result mr;
  memset(&mr, 0, sizeof mr);
  const GTEXT_CSS_Media_Options mo = media_options(c);
  const GTEXT_CSS_Status ms = gtext_css_media_list_parse_values(p + a, b - a, &mo, &list, &mr);
  const bool ok = ms == GTEXT_CSS_OK && mr.replaced == 0 && list && gtext_css_media_list_query_count(list) > 0;
  gtext_css_media_result_free(&mr);
  gtext_css_media_list_free(list);
  if (ms == GTEXT_CSS_E_OOM) {
    c->st = ms;
  }
  return ok;
}


/// The canonical text of the prelude of an `@import` (`url("a.css") layer(x) supports(...) screen`) or an `@namespace` (`x url("u")`), as CSSOM writes them: the URL is always
/// `url("...")`, and the words after it keep their order, with the media query list as `mediaText` writes it. Left as written when the prelude does not have that shape (the rule is then
/// invalid and the text is not used).
static bool canonical_url_prelude(ctx * c, const GTEXT_CSS_Component_Value * p, size_t n, bool is_import) {
  GTEXT_CSS_Atrule * a = c->a;
  pbuf b = {&a->alloc, NULL, 0, 0, false};
  size_t i = 0;
  while (i < n && prelude_ws(&p[i])) {
    i++;
  }
  if (!is_import && i < n && p[i].kind == GTEXT_CSS_VALUE_TOKEN && p[i].type == GTEXT_CSS_TOKEN_IDENT) {
    GTEXT_Markup_Sink sink = {pbuf_write, &b};
    (void)gtext_css_serialize_identifier(p[i].value.data, p[i].value.length, &sink);
    pbuf_puts(&b, " ");
    i++;
    while (i < n && prelude_ws(&p[i])) {
      i++;
    }
  }
  const GTEXT_CSS_String * uri = NULL;
  if (i < n && p[i].kind == GTEXT_CSS_VALUE_TOKEN && (p[i].type == GTEXT_CSS_TOKEN_URL || p[i].type == GTEXT_CSS_TOKEN_STRING)) {
    uri = &p[i].value;
  }
  else if (i < n && p[i].kind == GTEXT_CSS_VALUE_FUNCTION && css_ascii_ieq(&p[i].value, "url")) {
    for (size_t k = 0; k < p[i].child_count && !uri; k++) {
      if (!prelude_ws(&p[i].children[k])) {
        uri = &p[i].children[k].value;
      }
    }
  }
  if (!uri) {
    gtext_allocator_free(&a->alloc, b.data);
    return false;
  }
  i++;
  pbuf_url(&b, uri);
  if (is_import) {
    for (; i < n; i++) {
      if (prelude_ws(&p[i])) {
        continue;
      }
      const bool kw = p[i].kind == GTEXT_CSS_VALUE_TOKEN && p[i].type == GTEXT_CSS_TOKEN_IDENT;
      const bool fn = p[i].kind == GTEXT_CSS_VALUE_FUNCTION;
      const char * word = NULL;
      if ((kw || fn) && css_ascii_ieq(&p[i].value, "layer")) {
        word = "layer";
      }
      else if ((kw || fn) && css_ascii_ieq(&p[i].value, "scope")) {
        word = "scope";
      }
      else if (fn && css_ascii_ieq(&p[i].value, "supports")) {
        word = "supports";
      }
      if (!word) {
        break;
      }
      pbuf_puts(&b, " ");
      pbuf_puts(&b, word);
      if (fn) {
        size_t tl = 0;
        char * t = text_in_arena(c, p[i].children, p[i].child_count, &tl);
        pbuf_puts(&b, "(");
        if (t) {
          (void)pbuf_write(&b, t, tl);
        }
        pbuf_puts(&b, ")");
      }
    }
    while (i < n && prelude_ws(&p[i])) {
      i++;
    }
    if (i < n) {
      /* the media query list, as `mediaText` writes it */
      GTEXT_CSS_Media_List * list = NULL;
      GTEXT_CSS_Media_Result mr;
      memset(&mr, 0, sizeof mr);
      const GTEXT_CSS_Media_Options mo = media_options(c);
      const GTEXT_CSS_Status ms = gtext_css_media_list_parse_values(p + i, n - i, &mo, &list, &mr);
      gtext_css_media_result_free(&mr);
      if (ms == GTEXT_CSS_OK) {
        keep_reads(c, list);
      }
      char * mt = NULL;
      size_t ml = 0;
      if (ms == GTEXT_CSS_OK && list && gtext_css_media_list_serialize_buffer(list, NULL, &mt, &ml) == GTEXT_CSS_OK && mt) {
        if (ml) {
          pbuf_puts(&b, " ");
          (void)pbuf_write(&b, mt, ml);
        }
        gtext_css_media_buffer_free(NULL, mt);
      }
      else {
        size_t tl = 0;
        char * t = text_in_arena(c, p + i, n - i, &tl);
        if (t && tl) {
          pbuf_puts(&b, " ");
          (void)pbuf_write(&b, t, tl);
        }
      }
      gtext_css_media_list_free(list);
    }
  }
  if (!b.failed && b.data) {
    char * copy = css_arena_strdup(&a->arena, b.data, b.len);
    if (copy) {
      a->prelude = copy;
      a->prelude_len = b.len;
    }
    else {
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    }
  }
  else if (b.failed) {
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
  }
  gtext_allocator_free(&a->alloc, b.data);
  if (!is_import) {
    while (i < n && prelude_ws(&p[i])) {
      i++;
    }
    return i >= n;   /* an @namespace is a prefix and a URL, and nothing else */
  }
  return true;
}

/// Whether the prelude of an `@layer` is a layer name list (a statement: names separated by commas) or at most one name (a block). A name is identifiers joined by `.` with no white
/// space around the dots (CSS Cascade 5, `<layer-name>`).
static bool layer_prelude_valid(const GTEXT_CSS_Component_Value * p, size_t n, bool has_block) {
  size_t i = 0, names = 0;
  for (;;) {
    while (i < n && prelude_ws(&p[i])) {
      i++;
    }
    if (i >= n) {
      break;
    }
    /* one name */
    if (p[i].kind != GTEXT_CSS_VALUE_TOKEN || p[i].type != GTEXT_CSS_TOKEN_IDENT) {
      return false;
    }
    i++;
    while (i + 1 < n && p[i].kind == GTEXT_CSS_VALUE_TOKEN && p[i].type == GTEXT_CSS_TOKEN_DELIM && p[i].value.length == 1 && p[i].value.data[0] == '.' &&
        p[i + 1].kind == GTEXT_CSS_VALUE_TOKEN && p[i + 1].type == GTEXT_CSS_TOKEN_IDENT) {
      i += 2;
    }
    names++;
    while (i < n && prelude_ws(&p[i])) {
      i++;
    }
    if (i >= n) {
      break;
    }
    if (p[i].kind != GTEXT_CSS_VALUE_TOKEN || p[i].type != GTEXT_CSS_TOKEN_COMMA) {
      return false;
    }
    i++;
    /* a comma needs a name after it */
    size_t k = i;
    while (k < n && prelude_ws(&p[k])) {
      k++;
    }
    if (k >= n) {
      return false;
    }
  }
  if (has_block) {
    return names <= 1;
  }
  return names >= 1;
}

/// The canonical text of component values, in the arena.
static char * text_in_arena(ctx * c, const GTEXT_CSS_Component_Value * v, size_t n, size_t * len) {
  GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
  so.allocator = &c->a->alloc;
  char * buf = NULL;
  size_t bl = 0;
  const GTEXT_CSS_Status st = gtext_css_serialize_values_buffer(v, n, &so, &buf, &bl);
  if (st != GTEXT_CSS_OK) {
    fail(c, st, NULL, NULL);
    return NULL;
  }
  size_t s = 0;
  while (s < bl && (buf[s] == ' ' || buf[s] == '\t' || buf[s] == '\n')) {
    s++;
  }
  size_t e = bl;
  while (e > s && (buf[e - 1] == ' ' || buf[e - 1] == '\t' || buf[e - 1] == '\n')) {
    /* a white space character an odd run of backslashes escapes is part of the text (an identifier ending in an escaped space), not the space after it */
    size_t slashes = 0;
    while (e - 1 - slashes > s && buf[e - 2 - slashes] == '\\') {
      slashes++;
    }
    if (slashes % 2 == 1) {
      break;
    }
    e--;
  }
  char * out = css_arena_strdup(&c->a->arena, buf + s, e - s);
  gtext_css_serialize_buffer_free(&so, buf);
  if (!out) {
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    return NULL;
  }
  *len = e - s;
  return out;
}

/* ---- names -------------------------------------------------------------------------------------------------------- */

static bool add_name(ctx * c, const GTEXT_CSS_String * s, bool quoted) {
  GTEXT_CSS_Atrule * a = c->a;
  /* the two arrays are as long as each other, and grow by doubling: a prelude of many names (`@property --a, --b, ...`, `@layer a, b, ...`) is read in time linear in its length */
  size_t cap = a->capnames;
  if (!grow(&a->alloc, (void **)&a->names, &cap, a->nnames + 1, sizeof *a->names)) {
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    return false;
  }
  a->capnames = cap;
  size_t cap2 = a->capquoted;
  if (!grow(&a->alloc, (void **)&a->quoted, &cap2, a->nnames + 1, sizeof *a->quoted)) {
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    return false;
  }
  a->capquoted = cap2;
  char * copy = css_arena_strdup(&a->arena, s->data ? s->data : "", s->length);
  if (!copy) {
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    return false;
  }
  a->names[a->nnames].data = copy;
  a->names[a->nnames].length = s->length;
  a->quoted[a->nnames] = quoted;
  a->nnames++;
  return true;
}

/// One `<ident>` (or `<dashed-ident>`) prelude: the name. Returns false when the prelude is not that.
static bool single_ident(const GTEXT_CSS_Component_Value * p, size_t n, const GTEXT_CSS_Component_Value ** out) {
  const GTEXT_CSS_Component_Value * only = NULL;
  for (size_t i = 0; i < n; i++) {
    if (is_ws(&p[i])) {
      continue;
    }
    if (only || p[i].kind != GTEXT_CSS_VALUE_TOKEN || p[i].type != GTEXT_CSS_TOKEN_IDENT) {
      return false;
    }
    only = &p[i];
  }
  *out = only;
  return only != NULL;
}

/// `<font-family-name># = [ <string> | <custom-ident>+ ]#`: each entry's name (the idents joined by one space) in the names.
static bool family_names(ctx * c, const GTEXT_CSS_Component_Value * p, size_t n, bool *valid) {
  size_t start = 0;
  *valid = true;
  for (;;) {
    size_t end = start;
    while (end < n && !is_comma(&p[end])) {
      end++;
    }
    const GTEXT_CSS_Component_Value * toks[64];
    size_t nt = 0;
    for (size_t i = start; i < end; i++) {
      if (is_ws(&p[i])) {
        continue;
      }
      if (nt == 64) {
        *valid = false;
        return true;
      }
      toks[nt++] = &p[i];
    }
    if (nt == 0) {
      *valid = false;
      return true;
    }
    bool spaced = false; /* one identifier that holds a space (an escaped one): written as a string, since the idents of a longer name are joined by spaces */
    if (nt == 1 && toks[0]->kind == GTEXT_CSS_VALUE_TOKEN && toks[0]->type == GTEXT_CSS_TOKEN_IDENT && !wide_keyword_name(&toks[0]->value)) {
      spaced = memchr(toks[0]->value.data, ' ', toks[0]->value.length) != NULL;
    }
    if (nt == 1 && toks[0]->kind == GTEXT_CSS_VALUE_TOKEN && (toks[0]->type == GTEXT_CSS_TOKEN_STRING || spaced)) {
      if (!add_name(c, &toks[0]->value, true)) {
        return false;
      }
    }
    else {
      size_t total = 0;
      for (size_t i = 0; i < nt; i++) {
        if (toks[i]->kind != GTEXT_CSS_VALUE_TOKEN || toks[i]->type != GTEXT_CSS_TOKEN_IDENT || ((i == 0 || !GTEXT_CSS_READING_FAMILY_KEYWORD_ONLY_FIRST) ? css_is_reserved_family_word(&toks[i]->value) : wide_keyword_name(&toks[i]->value))) {
          *valid = false;
          return true;
        }
        total += toks[i]->value.length + 1;
      }
      char * joined = gtext_allocator_malloc(&c->a->alloc, total);
      if (!joined) {
        fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
        return false;
      }
      size_t k = 0;
      for (size_t i = 0; i < nt; i++) {
        if (i) {
          joined[k++] = ' ';
        }
        memcpy(joined + k, toks[i]->value.data, toks[i]->value.length);
        k += toks[i]->value.length;
      }
      GTEXT_CSS_String js = {joined, k};
      /* the idents of a name are joined by spaces, so one that holds a space itself (an escaped one) would be read back as two: such a name is kept as a string */
      bool spaced_ident = false;
      for (size_t i = 0; i < nt; i++) {
        spaced_ident = spaced_ident || memchr(toks[i]->value.data, ' ', toks[i]->value.length) != NULL;
      }
      const bool ok = add_name(c, &js, spaced_ident);
      gtext_allocator_free(&c->a->alloc, joined);
      if (!ok) {
        return false;
      }
    }
    if (end >= n) {
      break;
    }
    start = end + 1;
  }
  return true;
}

/// Counter Styles 3, 3 (the @counter-style name): "none", the CSS-wide keywords and the names `decimal`, `disc`, `circle`, `square`, `disclosure-open` and
/// `disclosure-closed` cannot be defined by an author: the rule is invalid (web-platform-tests css-counter-styles/cssom/cssom-name-setter-invalid).
static bool counter_style_name_ok(const GTEXT_CSS_String * s) {
  static const char * const reserved[] = {"none", "decimal", "disc", "circle", "square", "disclosure-open", "disclosure-closed"};
  for (size_t i = 0; i < sizeof reserved / sizeof *reserved; i++) {
    if (lower_eq(s, reserved[i])) {
      return false;
    }
  }
  return !wide_keyword_name(s);
}

/// The predefined counter style names are lowercased on parse.
static bool predefined_counter_style(const GTEXT_CSS_String * s) {
  size_t lo = 0, hi = CSS_COUNTER_STYLE_NAME_COUNT;
  while (lo < hi) {
    const size_t mid = (lo + hi) / 2;
    const int cmp = ci_cmp(s->data, s->length, css_counter_style_names[mid]);
    if (cmp == 0) {
      return true;
    }
    if (cmp < 0) {
      hi = mid;
    }
    else {
      lo = mid + 1;
    }
  }
  return false;
}

/* ---- descriptors ------------------------------------------------------------------------------------------------------ */

static void free_desc(atrule_desc * d) {
  gtext_css_property_value_free(&d->pv);
  memset(d, 0, sizeof *d);
}

/// Keep a valid descriptor or declaration: a later one of a name replaces the earlier and takes its place at the end (CSSOM's declaration block).
static bool add_desc(ctx * c, atrule_desc * d) {
  GTEXT_CSS_Atrule * a = c->a;
  if (a->kind == GTEXT_CSS_ATRULE_FEATURE_BLOCK) {
    /* a feature value block is the entries of a map: its names are <custom-ident>s, which are case-sensitive, and "a repeated name takes its last value without moving its first position"
       (css/css-fonts/font-feature-values-serialization-order.html, the Map's set()) */
    for (size_t i = 0; i < a->nds; i++) {
      if (a->ds[i].name_len == d->name_len && memcmp(a->ds[i].name, d->name, d->name_len) == 0) {
        free_desc(&a->ds[i]);
        a->ds[i] = *d;
        return true;
      }
    }
  }
  int old = a->kind == GTEXT_CSS_ATRULE_FEATURE_BLOCK ? -1 : css_atrule_find_index(a, d->name, d->name_len);
  if (old >= 0) {
    free_desc(&a->ds[old]);
    memmove(&a->ds[old], &a->ds[old + 1], (a->nds - (size_t)old - 1) * sizeof *a->ds);
    a->nds--;
  }
  if (a->nds >= c->opt.max_descriptors) {
    gtext_css_property_value_free(&d->pv);
    fail(c, GTEXT_CSS_E_LIMIT_DESCRIPTORS, &d->span, "max_descriptors");
    return false;
  }
  if (!grow(&a->alloc, (void **)&a->ds, &a->capds, a->nds + 1, sizeof *a->ds)) {
    gtext_css_property_value_free(&d->pv);
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    return false;
  }
  a->ds[a->nds++] = *d;
  return true;
}

/* ---- the @property rule's own descriptors ----------------------------------------------------------------------------------------------- */

/// A collector for a sink: the text written, in the arena of the rule.
typedef struct {
  char * data;
  size_t len, cap;
  const GTEXT_Allocator * alloc;
  bool failed;
} qbuf;

static GTEXT_Markup_Status qbuf_write(void * user, const char * bytes, size_t n) {
  qbuf * b = user;
  if (b->failed) {
    return GTEXT_MARKUP_E_OOM;
  }
  if (b->len + n + 1 > b->cap) {
    size_t nc = b->cap ? b->cap : 32;
    while (nc < b->len + n + 1) {
      nc *= 2;
    }
    char * nd = gtext_allocator_realloc(b->alloc, b->data, nc);
    if (!nd) {
      b->failed = true;
      return GTEXT_MARKUP_E_OOM;
    }
    b->data = nd;
    b->cap = nc;
  }
  memcpy(b->data + b->len, bytes, n);
  b->len += n;
  b->data[b->len] = 0;
  return GTEXT_MARKUP_OK;
}

/// Drop the descriptor of a name, if the rule has it.
static void remove_desc(GTEXT_CSS_Atrule * a, const char * name) {
  const int old = css_atrule_find_index(a, name, strlen(name));
  if (old >= 0) {
    free_desc(&a->ds[old]);
    memmove(&a->ds[old], &a->ds[old + 1], (a->nds - (size_t)old - 1) * sizeof *a->ds);
    a->nds--;
  }
}

/// Give the rule a descriptor it does not have as a declaration of its block (a statement's, or the one that is in effect where the block's was not): its text is the canonical text of the
/// value, `quote` writing it as a string.
static bool put_synth_desc(ctx * c, const char * name, const char * text, size_t length, bool quote) {
  GTEXT_CSS_Atrule * a = c->a;
  qbuf q = {NULL, 0, 0, &a->alloc, false};
  if (quote) {
    const GTEXT_Markup_Sink sink = {qbuf_write, &q};
    if (gtext_css_serialize_string(text, length, &sink) != GTEXT_CSS_OK || q.failed) {
      gtext_allocator_free(&a->alloc, q.data);
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
      return false;
    }
  }
  atrule_desc ad;
  memset(&ad, 0, sizeof ad);
  const size_t nl = strlen(name);
  ad.name = css_arena_strdup(&a->arena, name, nl);
  ad.name_len = nl;
  ad.text = css_arena_strdup(&a->arena, quote ? q.data : text, quote ? q.len : length);
  ad.text_len = quote ? q.len : length;
  gtext_allocator_free(&a->alloc, q.data);
  if (!ad.name || !ad.text) {
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    return false;
  }
  const GTEXT_CSS_At_Rule_Id aid = gtext_css_registry_find_at_rule("@property", 9);
  ad.desc = aid ? gtext_css_registry_find_descriptor(aid, name, nl) : 0;
  ad.span = c->rule->span;
  return add_desc(c, &ad);
}

/// What a `@property` rule's descriptors are, as CSSOM reads them: the descriptors in effect (css_at_property_rule_read(), the code that registers the rule) and no others. A descriptor that was
/// ignored (a `syntax` that is no syntax string, an `inherits` that is not `true` or `false`, an `initial-value` that is not of the syntax) is not there; one the block says twice is the one
/// that is in effect; a statement has the `syntax` and the `initial-value` it was written with. The three are always put in the order the draft's "serialize a CSSPropertyRule" writes them.
static bool reconcile_property_descriptors(ctx * c, const css_property_def * def) {
  remove_desc(c->a, "syntax");
  remove_desc(c->a, "inherits");
  remove_desc(c->a, "initial-value");
  /* `syntax` and `inherits` are always there, with the initial values of the descriptors ("*" and true) when the rule omits them, as the draft's CSSPropertyRule has both always and its
     "serialize a CSSPropertyRule" writes both: the model is then what the text of the rule says, and a rule read back from its text is the same model */
  const bool inherits = def->has_inherits ? def->inherits : true;
  if (!put_synth_desc(c, "syntax", def->has_syntax ? def->syntax : "*", def->has_syntax ? def->syntax_len : 1, true) ||
      !put_synth_desc(c, "inherits", inherits ? "true" : "false", inherits ? 4 : 5, false)) {
    return false;
  }
  return !def->has_initial || put_synth_desc(c, "initial-value", def->initial, def->initial_len, false);
}

static bool pattern_matches(const char * pat, const char * name, size_t len) {
  const size_t pn = strlen(pat);
  if (pn && pat[pn - 1] == '*') {
    if (len < pn - 1) {
      return false;
    }
    char prefix[64];
    if (pn - 1 >= sizeof prefix) {
      return false;
    }
    memcpy(prefix, pat, pn - 1);
    prefix[pn - 1] = 0;
    return ci_cmp(name, pn - 1, prefix) == 0;
  }
  return ci_cmp(name, len, pat) == 0;
}

/// Whether a block of the at-rule takes a declaration of the property (the generated allow / ignore / keep rows).
bool css_atrule_property_taken(const char * atrule, const char * name, size_t len) {
  bool has_allow = false, allowed = false, ignored = false, kept = false;
  for (size_t i = 0; i < CSS_ATRULE_PROPERTY_RULE_COUNT; i++) {
    const css_atrule_property_rule * r = &css_atrule_property_rules[i];
    if (strcmp(r->atrule, atrule) != 0) {
      continue;
    }
    const bool m = pattern_matches(r->pattern, name, len);
    if (r->mode == 0) {
      has_allow = true;
      allowed = allowed || m;
    }
    else if (r->mode == 1) {
      ignored = ignored || m;
    }
    else {
      kept = kept || m;
    }
  }
  if (has_allow) {
    return allowed;
  }
  return !ignored || kept;
}

/// A descriptor of the at-rule, parsed by the registry's grammar. The declaration is dropped with a diagnostic when it is unknown or invalid.
static bool holds_bad_token(const GTEXT_Allocator * alloc, const GTEXT_CSS_Component_Value * v, size_t n, bool * oom);

/// Whether an identifier token spells `lower` (ASCII case-insensitive).
static bool ident_is(const GTEXT_CSS_Component_Value * v, const char * lower) {
  return v->kind == GTEXT_CSS_VALUE_TOKEN && v->type == GTEXT_CSS_TOKEN_IDENT && lower_eq(&v->value, lower);
}

/// Whether the values hold `currentcolor` anywhere (an own stack: the nesting costs memory, not the C stack).
static bool holds_current_color(const GTEXT_Allocator * alloc, const GTEXT_CSS_Component_Value * v, size_t n, bool * oom) {
  size_t cap = 16, top = 0;
  struct sp {
    const GTEXT_CSS_Component_Value * v;
    size_t n;
  } * st = gtext_allocator_malloc(alloc, cap * sizeof *st);
  if (!st) {
    *oom = true;
    return false;
  }
  st[top++] = (struct sp){v, n};
  bool found = false;
  while (top > 0 && !found) {
    const struct sp f = st[--top];
    for (size_t i = 0; i < f.n && !found; i++) {
      if (ident_is(&f.v[i], "currentcolor")) {
        found = true;
      }
      else if (f.v[i].child_count > 0) {
        if (top == cap) {
          struct sp * g = gtext_allocator_realloc(alloc, st, cap * 2 * sizeof *st);
          if (!g) {
            *oom = true;
            gtext_allocator_free(alloc, st);
            return false;
          }
          st = g;
          cap *= 2;
        }
        st[top++] = (struct sp){f.v[i].children, f.v[i].child_count};
      }
    }
  }
  gtext_allocator_free(alloc, st);
  return found;
}

/// The rules about a descriptor's value that its grammar cannot say, from the served drafts (read 2026-10-29). Returns NULL when the value stands, else the sentence
/// that makes the descriptor invalid (it is dropped, the rule stands, as for any invalid descriptor). *oom is set when a scan could not allocate.
static const char * descriptor_semantics(const GTEXT_Allocator * alloc, const char * at_name, const GTEXT_CSS_Declaration * d, bool * oom) {
  const GTEXT_CSS_Component_Value * v = d->value;
  const size_t n = d->value_count;
  if (strcmp(at_name, "counter-style") == 0) {
    if (css_ascii_ieq(&d->name, "additive-symbols")) {
      /* Counter Styles 3, 3.1.7 (additive-symbols): "the <integer> weights must be in strictly descending order; otherwise the descriptor is invalid" */
      double prev = 0;
      bool have = false;
      for (size_t i = 0; i < n; i++) {
        if (v[i].kind == GTEXT_CSS_VALUE_TOKEN && v[i].type == GTEXT_CSS_TOKEN_NUMBER) {
          if (have && !(v[i].number < prev)) {
            return "Counter Styles 3, additive-symbols: the weights must be in strictly descending order, otherwise the descriptor is invalid";
          }
          prev = v[i].number;
          have = true;
        }
      }
    }
    else if (css_ascii_ieq(&d->name, "range")) {
      /* Counter Styles 3, range: "If the lower bound of any range is higher than the upper bound, the entire descriptor is invalid" */
      size_t k = 0;
      double bound[2] = {0, 0};
      bool plain = true; /* every token of the pair is an integer or infinite */
      for (size_t i = 0; i <= n; i++) {
        if (i == n || is_comma(&v[i])) {
          if (plain && k == 2 && bound[0] > bound[1]) {
            return "Counter Styles 3, range: a range whose lower bound is higher than its upper bound makes the descriptor invalid";
          }
          k = 0;
          plain = true;
          continue;
        }
        if (is_ws(&v[i])) {
          continue;
        }
        if (k < 2 && v[i].kind == GTEXT_CSS_VALUE_TOKEN && v[i].type == GTEXT_CSS_TOKEN_NUMBER) {
          bound[k] = v[i].number;
        }
        else if (k < 2 && ident_is(&v[i], "infinite")) {
          bound[k] = k == 0 ? -1e300 : 1e300;
        }
        else {
          plain = false; /* `auto`, or something the grammar has already judged */
        }
        k++;
      }
    }
  }
  else if (strcmp(at_name, "font-face") == 0) {
    if (css_ascii_ieq(&d->name, "font-variation-settings")) {
      /* Fonts 4, 6.12: "axis names contain four ASCII characters. Axis name strings longer or shorter than four characters, or containing characters outside the U+20-7E
         codepoint range are invalid"; the descriptor's grammar in the pin writes <string> where the property's writes <opentype-tag> (font-feature-settings has the type in both) */
      for (size_t i = 0; i < n; i++) {
        if (v[i].kind == GTEXT_CSS_VALUE_TOKEN && v[i].type == GTEXT_CSS_TOKEN_STRING) {
          bool ok = v[i].value.length == 4;
          for (size_t k = 0; ok && k < 4; k++) {
            const unsigned char ch = (unsigned char)v[i].value.data[k];
            ok = ch >= 0x20 && ch <= 0x7e;
          }
          if (!ok) {
            return "Fonts 4, font-variation-settings: an axis tag is a string of four ASCII characters, otherwise the declaration is invalid";
          }
        }
      }
    }
  }
  else if (strcmp(at_name, "font-palette-values") == 0 && css_ascii_ieq(&d->name, "override-colors")) {
    /* Fonts 4, 9.2 (override-colors): "the <color> must not be currentcolor, a system color or depend on the context of the element" */
    if (holds_current_color(alloc, v, n, oom)) {
      return "Fonts 4, override-colors: a color that is currentcolor is invalid, since the palette has no element to take it from";
    }
  }
  return NULL;
}

static bool read_descriptor(ctx * c, const char * at_name, const GTEXT_CSS_Declaration * d, bool also_property) {
  if (d->name.length > 2 && d->name.data[0] == '-' && d->name.data[1] == '-') {
    /* Variables 1: a custom property's value is a <declaration-value>, which holds no bad-string and no bad-url; one that does is invalid (and could not be written back) */
    bool oom_scan = false;
    const bool bad = holds_bad_token(&c->a->alloc, d->value, d->value_count, &oom_scan);
    if (oom_scan) {
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
      return false;
    }
    if (bad) {
      return diag(c, GTEXT_CSS_ATRULE_DIAG_INVALID_VALUE, d->span, "Variables 1: a custom property's value holds no bad-string or bad-url token");
    }
  }
  GTEXT_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = &c->a->alloc;
  po.quirks = c->opt.quirks;
  char at[64];
  const size_t atn = strlen(at_name);
  if (atn + 2 > sizeof at) {
    return true;
  }
  at[0] = '@';
  memcpy(at + 1, at_name, atn + 1);
  GTEXT_CSS_Property_Value pv;
  memset(&pv, 0, sizeof pv);
  const GTEXT_CSS_At_Rule_Id aid = atn ? gtext_css_registry_find_at_rule(at, atn + 1) : 0;
  const bool custom = d->name.length > 2 && d->name.data[0] == '-' && d->name.data[1] == '-';
  GTEXT_CSS_Descriptor_Id did = aid && !custom ? gtext_css_registry_find_descriptor(aid, d->name.data, d->name.length) : 0;
  po.at_rule = did ? at : NULL;
  GTEXT_CSS_Status st = gtext_css_parse_property_declaration(c->registry, d, &po, &pv);
  if (st == GTEXT_CSS_OK && did && pv.outcome == GTEXT_CSS_PROP_RESULT_INVALID && css_ascii_ieq(&d->name, "src") && strcmp(at_name, "font-face") == 0) {
    /* Fonts 4, 4.3.1 (font-face-src-parsing): "A parse error in one component of the source list does not invalidate the entire descriptor": each comma separated
       component is judged alone, the valid ones are kept, and the descriptor is invalid only if none is. */
    GTEXT_CSS_Declaration d2 = *d;
    GTEXT_CSS_Component_Value * kept = gtext_allocator_malloc(&c->a->alloc, (d->value_count ? d->value_count : 1) * sizeof *kept);
    if (!kept) {
      gtext_css_property_value_free(&pv);
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
      return false;
    }
    size_t nk = 0, i = 0;
    while (i <= d->value_count) {
      size_t j = i;
      while (j < d->value_count && !is_comma(&d->value[j])) {
        j++;
      }
      GTEXT_CSS_Declaration g = *d;
      g.value = d->value ? d->value + i : NULL;
      g.value_count = j - i;
      GTEXT_CSS_Property_Value one;
      memset(&one, 0, sizeof one);
      const GTEXT_CSS_Status sg = gtext_css_parse_property_declaration(c->registry, &g, &po, &one);
      const bool good = sg == GTEXT_CSS_OK && one.outcome == GTEXT_CSS_PROP_RESULT_VALID;
      gtext_css_property_value_free(&one);
      if (good) {
        if (nk) {
          kept[nk++] = d->value[i - 1]; /* the comma before this component */
        }
        for (size_t k = i; k < j; k++) {
          kept[nk++] = d->value[k];
        }
      }
      i = j + 1;
    }
    if (nk) {
      gtext_css_property_value_free(&pv);
      memset(&pv, 0, sizeof pv);
      d2.value = kept;
      d2.value_count = nk;
      st = gtext_css_parse_property_declaration(c->registry, &d2, &po, &pv);
    }
    gtext_allocator_free(&c->a->alloc, kept);
  }
  if (st == GTEXT_CSS_E_UNSUPPORTED) {
    gtext_css_property_value_free(&pv);
    return diag(c, GTEXT_CSS_ATRULE_DIAG_INVALID_VALUE, d->span, "the library cannot judge this declaration: it is dropped");
  }
  if (st != GTEXT_CSS_OK) {
    gtext_css_property_value_free(&pv);
    fail(c, st, &d->span, NULL);
    return false;
  }
  const bool unknown = pv.outcome == GTEXT_CSS_PROP_RESULT_UNKNOWN;
  if (!did && !also_property) {
    gtext_css_property_value_free(&pv);
    return diag(c, GTEXT_CSS_ATRULE_DIAG_UNKNOWN_DESCRIPTOR, d->span, "Fonts 4, 4.3: \"declarations of any descriptors that are not supported by the user agent must be ignored\"");
  }
  if (unknown) {
    gtext_css_property_value_free(&pv);
    return diag(c, did ? GTEXT_CSS_ATRULE_DIAG_UNKNOWN_DESCRIPTOR : GTEXT_CSS_ATRULE_DIAG_UNKNOWN_PROPERTY, d->span, "CSS Syntax 5.5.6: an unknown name is dropped");
  }
  const bool wide_ok = !did; /* a descriptor takes no CSS-wide keyword and no substitution */
  if (pv.outcome == GTEXT_CSS_PROP_RESULT_INVALID || (!wide_ok && (pv.outcome == GTEXT_CSS_PROP_RESULT_WIDE || pv.outcome == GTEXT_CSS_PROP_RESULT_PENDING)) ||
      (did && d->important && c->a->kind != GTEXT_CSS_ATRULE_PAGE)) {
    gtext_css_property_value_free(&pv);
    return diag(c, did ? GTEXT_CSS_ATRULE_DIAG_INVALID_DESCRIPTOR : GTEXT_CSS_ATRULE_DIAG_INVALID_VALUE, d->span,
        did ? "Fonts 4, 4.3 (and the other descriptor rules): a descriptor whose value is not valid for it is ignored, and a descriptor takes no !important" : "CSS Cascading 4: an invalid declaration is dropped");
  }
  if (did) {
    bool oom_sem = false;
    const char * why = descriptor_semantics(&c->a->alloc, at_name, d, &oom_sem);
    if (oom_sem) {
      gtext_css_property_value_free(&pv);
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
      return false;
    }
    if (why) {
      gtext_css_property_value_free(&pv);
      return diag(c, GTEXT_CSS_ATRULE_DIAG_INVALID_DESCRIPTOR, d->span, why);
    }
  }
  atrule_desc ad;
  memset(&ad, 0, sizeof ad);
  ad.pv = pv;
  ad.desc = did;
  ad.property = !did;
  ad.prop = did ? 0 : pv.property;
  ad.important = d->important;
  ad.decl = d->id;
  ad.span = d->span;
  if (custom) {
    ad.name = css_arena_strdup(&c->a->arena, d->name.data, d->name.length);
    ad.name_len = d->name.length;
  }
  else {
    ad.name = css_arena_strdup(&c->a->arena, d->name.data, d->name.length);
    ad.name_len = d->name.length;
    if (ad.name) {
      for (size_t i = 0; i < ad.name_len; i++) {
        if (ad.name[i] >= 'A' && ad.name[i] <= 'Z') {
          ad.name[i] = (char)(ad.name[i] + 32);
        }
      }
    }
  }
  if (!ad.name) {
    gtext_css_property_value_free(&ad.pv);
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    return false;
  }
  /* the value as canonical text: a typed value as the registry writes it, a custom property's tokens as written */
  GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
  so.allocator = &c->a->alloc;
  char * buf = NULL;
  size_t bl = 0;
  GTEXT_CSS_Status ss;
  if (ad.pv.set || ad.pv.outcome == GTEXT_CSS_PROP_RESULT_WIDE) {
    ss = gtext_css_property_value_serialize_buffer(&ad.pv, &so, &buf, &bl);
    if (ss != GTEXT_CSS_OK) {
      gtext_css_property_value_free(&ad.pv);
      fail(c, ss, &d->span, NULL);
      return false;
    }
    ad.text = css_arena_strdup(&c->a->arena, buf, bl);
    gtext_css_serialize_buffer_free(&so, buf);
    ad.text_len = bl;
  }
  else {
    ad.text = text_in_arena(c, d->value, d->value_count, &ad.text_len);
  }
  if (!ad.text) {
    gtext_css_property_value_free(&ad.pv);
    if (c->st == GTEXT_CSS_OK) {
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    }
    return false;
  }
  return add_desc(c, &ad);
}

/* ---- the block ---------------------------------------------------------------------------------------------------------- */

typedef enum { BLOCK_DESCRIPTORS, BLOCK_PAGE, BLOCK_PROPERTIES, BLOCK_KEYFRAME, BLOCK_FEATURE, BLOCK_NONE } block_mode;

static bool add_kid(ctx * c, GTEXT_CSS_Atrule * kid) {
  GTEXT_CSS_Atrule * a = c->a;
  if (a->nkids >= c->opt.max_children) {
    gtext_css_atrule_free(kid);
    fail(c, GTEXT_CSS_E_LIMIT_DESCRIPTORS, &a->span, "max_children");
    return false;
  }
  if (!grow(&a->alloc, (void **)&a->kids, &a->capkids, a->nkids + 1, sizeof *a->kids)) {
    gtext_css_atrule_free(kid);
    fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    return false;
  }
  a->kids[a->nkids++] = kid;
  return true;
}

/// A feature block's declaration: `<custom-ident>: <integer [0,∞]>+` (the counts by block).
static bool read_feature_declaration(ctx * c, const GTEXT_CSS_Declaration * d) {
  const char * nm = c->a->name;
  size_t lo = 1, hi = 1;
  if (strcmp(nm, "styleset") == 0) {
    hi = 1 << 20;
  }
  else if (strcmp(nm, "character-variant") == 0) {
    hi = 2;
  }
  size_t count = 0;
  bool ok = d->name.length > 0 && !(d->name.length > 2 && d->name.data[0] == '-' && d->name.data[1] == '-' && false);
  for (size_t i = 0; i < d->value_count && ok; i++) {
    const GTEXT_CSS_Component_Value * v = &d->value[i];
    if (is_ws(v)) {
      continue;
    }
    if (v->kind != GTEXT_CSS_VALUE_TOKEN || v->type != GTEXT_CSS_TOKEN_NUMBER || !(v->flags & GTEXT_CSS_FLAG_INTEGER) || v->number < 0 || v->number > 2147483647.0) {
      ok = false;
    }
    count++;
  }
  if (!ok || count < lo || count > hi || d->important) {
    return diag(c, GTEXT_CSS_ATRULE_DIAG_INVALID_DESCRIPTOR, d->span, "Fonts 4, 6.4 (font-feature-values): a feature value declaration is <custom-ident>: <integer [0,∞]>+, with the number of values the feature takes");
  }
  atrule_desc ad;
  memset(&ad, 0, sizeof ad);
  ad.name = css_arena_strdup(&c->a->arena, d->name.data, d->name.length);
  ad.name_len = d->name.length;
  ad.decl = d->id;
  ad.span = d->span;
  ad.text = text_in_arena(c, d->value, d->value_count, &ad.text_len);
  if (!ad.name || !ad.text) {
    if (c->st == GTEXT_CSS_OK) {
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
    }
    return false;
  }
  return add_desc(c, &ad);
}

static GTEXT_CSS_Status parse_into(const GTEXT_CSS_Registry * registry, const GTEXT_CSS_Rule * rule, const GTEXT_CSS_Atrule_Options * options, bool keyframe_block,
    GTEXT_CSS_Atrule_Parent parent, GTEXT_CSS_Atrule ** out, GTEXT_CSS_Atrule_Result * result);

/// The nested rules and declarations of the rule's block.
static bool read_block(ctx * c, const GTEXT_CSS_Rule * rule, block_mode mode, const char * at_name) {
  GTEXT_CSS_Atrule * a = c->a;
  /* a qualified rule (a keyframe block) has its declarations and nested rules in their own fields; an at-rule has `contents` */
  const bool qualified = rule->kind == GTEXT_CSS_RULE_QUALIFIED;
  const size_t nitems = qualified ? 1 + rule->rule_count : rule->content_count;
  for (size_t it = 0; it < nitems; it++) {
    const GTEXT_CSS_Declaration * decls = NULL;
    size_t ndecl = 0;
    const GTEXT_CSS_Rule * sub = NULL;
    if (qualified) {
      if (it == 0) {
        decls = rule->declarations;
        ndecl = rule->declaration_count;
      }
      else {
        sub = &rule->rules[it - 1];
        if (sub->kind == GTEXT_CSS_RULE_NESTED_DECLARATIONS) {
          decls = sub->declarations;
          ndecl = sub->declaration_count;
          sub = NULL;
        }
      }
    }
    else {
      const GTEXT_CSS_Block_Item * bi = &rule->contents[it];
      if (bi->kind == GTEXT_CSS_ITEM_DECLARATIONS) {
        decls = bi->declarations;
        ndecl = bi->declaration_count;
      }
      else {
        sub = bi->rule;
      }
    }
    for (size_t i = 0; i < ndecl; i++) {
      const GTEXT_CSS_Declaration * d = &decls[i];
      bool ok = true;
      switch (mode) {
      case BLOCK_DESCRIPTORS:
        ok = read_descriptor(c, at_name, d, false);
        break;
      case BLOCK_PAGE: {
        /* "The @page rule can only contain page properties and margin at-rules": a descriptor of @page, or a property of the page context (Appendix A) */
        const GTEXT_CSS_At_Rule_Id page_id = gtext_css_registry_find_at_rule("@page", 5);
        char lower[64];
        const size_t ln = d->name.length < sizeof lower ? d->name.length : 0;
        for (size_t k = 0; k < ln; k++) {
          const char ch = d->name.data[k];
          lower[k] = (char)(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch);
        }
        if (ln && !gtext_css_registry_find_descriptor(page_id, lower, ln) && !css_atrule_property_taken("page", d->name.data, d->name.length)) {
          ok = diag(c, GTEXT_CSS_ATRULE_DIAG_NOT_ALLOWED, d->span, "Paged Media 3, 4.3: the @page rule can only contain page properties (Appendix A) and margin at-rules");
        }
        else {
          ok = read_descriptor(c, at_name, d, true);
        }
        break;
      }
      case BLOCK_FEATURE:
        ok = read_feature_declaration(c, d);
        break;
      case BLOCK_PROPERTIES:
      case BLOCK_KEYFRAME: {
        if (!css_atrule_property_taken(mode == BLOCK_KEYFRAME ? "keyframes" : (c->a->kind == GTEXT_CSS_ATRULE_PAGE_MARGIN ? "page-margin" : at_name), d->name.data, d->name.length)) {
          ok = diag(c, GTEXT_CSS_ATRULE_DIAG_NOT_ALLOWED, d->span, mode == BLOCK_KEYFRAME ? "Animations 1, 3.1: the animation properties are ignored in a keyframe" :
                                                                   c->a->kind == GTEXT_CSS_ATRULE_PAGE_MARGIN ? "Paged Media 3, 4.3: the margin at-rules can only contain page-margin properties (Appendix A)" :
                                                                   "Anchor Positioning 1, 6.4: @position-try only accepts the accepted @position-try properties");
        }
        else if (d->important && (mode == BLOCK_KEYFRAME || c->a->kind == GTEXT_CSS_ATRULE_POSITION_TRY)) {
          /* only a keyframe and @position-try refuse !important; a margin box takes it like a style rule does */
          ok = diag(c, mode == BLOCK_KEYFRAME ? GTEXT_CSS_ATRULE_DIAG_IMPORTANT_IGNORED : GTEXT_CSS_ATRULE_DIAG_NOT_ALLOWED, d->span,
              mode == BLOCK_KEYFRAME ? "Animations 1, 3.1: \"properties qualified with !important are invalid and ignored\" in a keyframe" :
                                       "Anchor Positioning 1, 6.4: \"It is invalid to use !important on the properties in the <declaration-list>\"");
        }
        else {
          ok = read_descriptor(c, "", d, true);
        }
        break;
      }
      case BLOCK_NONE:
        ok = diag(c, GTEXT_CSS_ATRULE_DIAG_NESTED_RULE, d->span, "this at-rule takes no declarations");
        break;
      }
      if (!ok) {
        return false;
      }
    }
    if (sub) {
      if (mode == BLOCK_PAGE || mode == BLOCK_FEATURE || (mode == BLOCK_DESCRIPTORS && a->kind == GTEXT_CSS_ATRULE_FONT_FEATURE_VALUES)) {
        if (sub->kind != GTEXT_CSS_RULE_AT) {
          if (!diag(c, GTEXT_CSS_ATRULE_DIAG_NESTED_RULE, sub->span, "this at-rule takes only the at-rules of its grammar")) {
            return false;
          }
          continue;
        }
        GTEXT_CSS_Atrule * kid = NULL;
        GTEXT_CSS_Atrule_Result kr;
        memset(&kr, 0, sizeof kr);
        GTEXT_CSS_Atrule_Options ko = c->opt;
        const GTEXT_CSS_Status st = parse_into(c->registry, sub, &ko, false, a->kind == GTEXT_CSS_ATRULE_PAGE ? GTEXT_CSS_ATRULE_PARENT_PAGE : GTEXT_CSS_ATRULE_PARENT_FEATURE_VALUES, &kid, &kr);
        if (st != GTEXT_CSS_OK) {
          fail(c, st, &kr.span, kr.name);
          return false;
        }
        a->diag_total += kid ? kid->diag_total : 0;
        /* The at-rules a block takes are the ones of its grammar: the margin rules of @page (Paged Media 3, 5: `@page { <margin-rule>* }`) and the feature blocks
           of @font-feature-values. Any other at-rule, an unknown one included, is not part of the block and is dropped with its contents (both browsers do). */
        if (kid && !((a->kind == GTEXT_CSS_ATRULE_PAGE && kid->kind == GTEXT_CSS_ATRULE_PAGE_MARGIN) ||
                     (a->kind == GTEXT_CSS_ATRULE_FONT_FEATURE_VALUES && kid->kind == GTEXT_CSS_ATRULE_FEATURE_BLOCK))) {
          gtext_css_atrule_free(kid);
          kid = NULL;
        }
        if (kid && kid->kind == GTEXT_CSS_ATRULE_FEATURE_BLOCK && kid->nds == 0) {
          /* a feature block with no valid declaration holds nothing (the browsers expose the feature maps, and an empty one is no map) */
          gtext_css_atrule_free(kid);
          kid = NULL;
        }
        if (!kid) {
          if (!diag(c, GTEXT_CSS_ATRULE_DIAG_NESTED_RULE, sub->span, "an at-rule that is not valid here is ignored")) {
            return false;
          }
          continue;
        }
        if (!add_kid(c, kid)) {
          return false;
        }
      }
      else if (mode == BLOCK_KEYFRAME || mode == BLOCK_NONE || mode == BLOCK_DESCRIPTORS || mode == BLOCK_PROPERTIES) {
        if (!diag(c, GTEXT_CSS_ATRULE_DIAG_NESTED_RULE, sub->span, "this at-rule takes no nested rules")) {
          return false;
        }
      }
    }
  }
  return true;
}

/* ---- required descriptors ------------------------------------------------------------------------------------------------------ */

static size_t symbol_count(const GTEXT_CSS_Atrule * a, const char * name) {
  const int i = css_atrule_find_index(a, name, strlen(name));
  if (i < 0) {
    return 0;
  }
  const GTEXT_CSS_Value * root = gtext_css_value_set_root(a->ds[i].pv.set);
  if (!root) {
    return 0;
  }
  return root->kind == GTEXT_CSS_VAL_LIST ? root->child_count : 1;
}

/// The value of `system` of a counter style (its first keyword), lower case; "symbolic" (the initial value) when it was not written.
static void counter_system(const GTEXT_CSS_Atrule * a, char * out, size_t cap) {
  css_copy_name(out, cap, "symbolic");
  const int i = css_atrule_find_index(a, "system", 6);
  if (i < 0) {
    return;
  }
  const GTEXT_CSS_Value * root = gtext_css_value_set_root(a->ds[i].pv.set);
  if (root && root->kind == GTEXT_CSS_VAL_KEYWORD) {
    css_copy_name(out, cap, root->text.data);
  }
  else if (root && root->kind == GTEXT_CSS_VAL_LIST && root->child_count && root->children[0].kind == GTEXT_CSS_VAL_KEYWORD) {
    css_copy_name(out, cap, root->children[0].text.data);
  }
  for (char * p = out; *p; p++) {
    if (*p >= 'A' && *p <= 'Z') {
      *p = (char)(*p + 32);
    }
  }
}

static bool check_required(ctx * c) {
  GTEXT_CSS_Atrule * a = c->a;
  char system[32];
  system[0] = 0;
  if (a->kind == GTEXT_CSS_ATRULE_COUNTER_STYLE) {
    counter_system(a, system, sizeof system);
  }
  for (size_t i = 0; i < CSS_ATRULE_REQUIRED_COUNT; i++) {
    const css_atrule_required * r = &css_atrule_required_rows[i];
    if (strcmp(r->atrule, a->name) != 0) {
      continue;
    }
    if (r->system[0] && strcmp(r->system, system) != 0) {
      continue;
    }
    bool missing = false;
    for (size_t k = 0; k < 3 && r->descriptors[k]; k++) {
      const char * dn = r->descriptors[k];
      if (css_atrule_find_index(a, dn, strlen(dn)) < 0) {
        missing = true;
      }
      else if (r->minimum > 1 && k == 0 && symbol_count(a, dn) < r->minimum) {
        missing = true;
      }
    }
    if (!missing) {
      continue;
    }
    if (r->ignore_rule) {
      c->valid = false;
      return diag(c, GTEXT_CSS_ATRULE_DIAG_MISSING_REQUIRED, a->span, "the rule requires a descriptor that is missing: it is invalid and ignored");
    }
    a->defines_nothing = true;
    if (!diag(c, GTEXT_CSS_ATRULE_DIAG_NOT_DEFINED, a->span, "the rule is valid and defines nothing: a descriptor it requires is missing or too short")) {
      return false;
    }
  }
  return true;
}

/* ---- keyframe selectors -------------------------------------------------------------------------------------------------------- */

/// `<keyframe-selector># = [ from | to | <percentage [0,100]> ]#`.
/// Whether component values hold a bad-string or bad-url token at any depth (an explicit stack: nesting is not bounded by the C stack). Such a token is serialized unterminated,
/// which swallows what follows it, so a prelude that holds one cannot be kept as text and the rule is invalid.
static bool holds_bad_token(const GTEXT_Allocator * alloc, const GTEXT_CSS_Component_Value * v, size_t n, bool * oom) {
  typedef struct {
    const GTEXT_CSS_Component_Value * v;
    size_t n, i;
  } fr;
  size_t cap = 16, sp = 0;
  fr * st = gtext_allocator_malloc(alloc, cap * sizeof *st);
  if (!st) {
    *oom = true;
    return false;
  }
  st[sp++] = (fr){v, n, 0};
  bool bad = false;
  while (sp && !bad) {
    fr * t = &st[sp - 1];
    if (t->i >= t->n) {
      sp--;
      continue;
    }
    const GTEXT_CSS_Component_Value * c = &t->v[t->i++];
    if (c->kind == GTEXT_CSS_VALUE_TOKEN) {
      bad = c->type == GTEXT_CSS_TOKEN_BAD_STRING || c->type == GTEXT_CSS_TOKEN_BAD_URL;
    }
    else if (c->child_count) {
      if (sp == cap) {
        fr * g = gtext_allocator_realloc(alloc, st, cap * 2 * sizeof *g);
        if (!g) {
          *oom = true;
          break;
        }
        st = g;
        cap *= 2;
      }
      st[sp++] = (fr){c->children, c->child_count, 0};
    }
  }
  gtext_allocator_free(alloc, st);
  return bad;
}

/// The named timeline range a value names, as its GTEXT_CSS_Anim_Range_Name (css_animation.h), or 0 for anything else.
static int range_name(const GTEXT_CSS_Component_Value * v) {
  static const struct { const char * name; int range; } names[] = {
    {"entry", GTEXT_CSS_ANIM_RANGE_ENTRY}, {"exit", GTEXT_CSS_ANIM_RANGE_EXIT}, {"entry-crossing", GTEXT_CSS_ANIM_RANGE_ENTRY_CROSSING},
    {"exit-crossing", GTEXT_CSS_ANIM_RANGE_EXIT_CROSSING}, {"contain", GTEXT_CSS_ANIM_RANGE_CONTAIN}, {"cover", GTEXT_CSS_ANIM_RANGE_COVER},
  };
  if (v->kind != GTEXT_CSS_VALUE_TOKEN || v->type != GTEXT_CSS_TOKEN_IDENT) {
    return 0;
  }
  for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
    if (lower_eq(&v->value, names[i].name)) {
      return names[i].range;
    }
  }
  return 0;
}

static bool is_math(const GTEXT_CSS_Component_Value * v) {
  return v->kind == GTEXT_CSS_VALUE_FUNCTION && gtext_css_math_is_function(v->value.data, v->value.length);
}

static bool plain_percentage(const GTEXT_CSS_Component_Value * v) {
  return v->kind == GTEXT_CSS_VALUE_TOKEN && v->type == GTEXT_CSS_TOKEN_PERCENTAGE && v->number >= 0 && v->number <= 100;
}

/// What the `<percentage [0,100]>` of a keyframe selector came to.
typedef enum {
  KS_INVALID = 0,   ///< Not a percentage: the selector is not valid.
  KS_VALUE,         ///< A percentage, 0 to 100, in `*percent`.
  KS_DEFERRED       ///< A calculation that needs the element it is applied to (`sibling-index()`): valid, and not read (a rule is shared by every element that names it).
} ks_kind;

/// The `<percentage [0,100]>` of a keyframe selector (CSS Animations 2, `<keyframe-selector>`), which is a percentage or a math function that is one (Values 4, 10.9: a calculation is valid where its type is
/// the property's, and "never causes a declaration to become invalid" for its value: it "is clamped to the range allowed in the context it is used", here 0 to 100, with NaN as 0).
static GTEXT_CSS_Status read_percentage(const GTEXT_Allocator * al, const GTEXT_CSS_Component_Value * v, ks_kind * kind, double * percent) {
  *kind = KS_INVALID;
  if (plain_percentage(v)) {
    *kind = KS_VALUE;
    *percent = v->number;
    return GTEXT_CSS_OK;
  }
  if (!is_math(v)) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Math_Options mo = gtext_css_math_options_default();
  mo.allocator = al;
  bool valid = false;
  GTEXT_CSS_Math * m = NULL;
  const GTEXT_CSS_Status st = gtext_css_math_parse(v, NULL, &mo, &valid, &m, NULL);
  if (st != GTEXT_CSS_OK || !valid) {
    return st;
  }
  double n = 0.0;
  bool is_percent = false;
  if (m->category == GTEXT_CSS_MATH_CAT_PERCENTAGE) {
    if (gtext_css_math_numeric(m, &n, NULL, &is_percent) && is_percent) {
      *kind = KS_VALUE;
      *percent = gtext_css_math_clamp(n, 0.0, 100.0);
    }
    else if (m->has_symbols) {
      *kind = KS_DEFERRED;
    }
    else {
      /* `min(20%, 50%)` does not simplify to a percentage (the parse cannot compare percentages), but it is one, and nothing in it needs the element: resolved against 100 it is the number of percent */
      GTEXT_CSS_Math_Env env;
      memset(&env, 0, sizeof env);
      env.has_percent_basis = true;
      env.percent_basis = 100.0;
      bool resolved = false;
      const GTEXT_CSS_Status rs = gtext_css_math_resolve(m, &env, al, &n, &resolved);
      if (rs != GTEXT_CSS_OK) {
        gtext_css_math_free(m);
        return rs;
      }
      /* what needs the element for its value (`1em`) is valid and not read, like `sibling-index()` */
      *kind = resolved ? KS_VALUE : KS_DEFERRED;
      if (resolved) {
        *percent = gtext_css_math_clamp(n, 0.0, 100.0);
      }
    }
  }
  gtext_css_math_free(m);
  return GTEXT_CSS_OK;
}

/// One <keyframe-selector> as read.
typedef struct {
  bool valid;
  bool deferred;       ///< A calculation that needs the element: no offset and no range.
  bool keep_text;      ///< It is a calculation or names a range: the serialization keeps it as written.
  double offset;       ///< 0 to 1 when it has one, else -1.
  int range;           ///< The GTEXT_CSS_Anim_Range_Name it is attached to, or 0.
  double percent;      ///< With `range`: the percentage after the name, 0 to 100.
} ks_read;

/// The one selector that `sig` (`ns` component values other than white space) is: from | to | <percentage [0,100]> | <timeline-range-name> <percentage> (Animations 2, Scroll-driven Animations 1). A `calc()` or another
/// math function stands for a percentage.
static GTEXT_CSS_Status read_selector(const GTEXT_Allocator * al, const GTEXT_CSS_Component_Value * const * sig, size_t ns, ks_read * r) {
  memset(r, 0, sizeof *r);
  r->offset = -1;
  ks_kind kind = KS_INVALID;
  double pct = 0.0;
  if (ns == 1 && sig[0]->kind == GTEXT_CSS_VALUE_TOKEN && sig[0]->type == GTEXT_CSS_TOKEN_IDENT && (lower_eq(&sig[0]->value, "from") || lower_eq(&sig[0]->value, "to"))) {
    r->valid = true;
    r->offset = lower_eq(&sig[0]->value, "from") ? 0.0 : 1.0;
  }
  else if (ns == 1) {
    const GTEXT_CSS_Status st = read_percentage(al, sig[0], &kind, &pct);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    r->valid = kind != KS_INVALID;
    r->deferred = kind == KS_DEFERRED;
    r->keep_text = is_math(sig[0]);
    r->offset = kind == KS_VALUE ? pct / 100.0 : -1;
  }
  else if (ns == 2 && range_name(sig[0])) {
    const GTEXT_CSS_Status st = read_percentage(al, sig[1], &kind, &pct);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    r->valid = kind != KS_INVALID;
    r->deferred = kind == KS_DEFERRED;
    r->keep_text = true;
    if (kind == KS_VALUE) {
      r->range = range_name(sig[0]);
      r->percent = pct;
    }
  }
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_css_keyframe_selector_parse(const char * text, size_t length, const GTEXT_Allocator * allocator, bool * valid, GTEXT_CSS_Keyframe_Selector * out) {
  if ((!text && length) || !valid || !out) {
    return GTEXT_CSS_E_INVALID;
  }
  *valid = false;
  memset(out, 0, sizeof *out);
  GTEXT_CSS_Parse_Options po = gtext_css_parse_options_default();
  po.allocator = allocator;
  GTEXT_CSS_Tree * tree = NULL;
  GTEXT_CSS_Status st = gtext_css_parse_component_values(text ? text : "", length, &po, &tree, NULL);
  if (st != GTEXT_CSS_OK) {
    return st == GTEXT_CSS_E_OOM ? st : GTEXT_CSS_E_INVALID;
  }
  const GTEXT_CSS_Component_Value * sig[3];
  size_t ns = 0;
  bool shape = true;
  for (size_t i = 0; i < tree->value_count; i++) {
    if (tree->values[i].type == GTEXT_CSS_TOKEN_WHITESPACE) {
      continue;
    }
    if (ns == 3) {
      shape = false;
      break;
    }
    sig[ns++] = &tree->values[i];
  }
  ks_read r;
  memset(&r, 0, sizeof r);
  if (shape && ns > 0) {
    st = read_selector(allocator, sig, ns, &r);
  }
  gtext_css_tree_free(tree);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (r.valid && !r.deferred) {
    *valid = true;
    out->has_range = r.range != 0;
    out->offset = out->has_range ? 0.0 : r.offset;
    out->range_name = r.range;
    out->range_percent = r.percent;
  }
  return GTEXT_CSS_OK;
}

/// <keyframe-selector># of a keyframe block's prelude. A selector that is a calculation or has a range name is kept as written (`seltext`, for the serialization). One that names a range has no offset (-1), and its
/// range and percentage are `selrange` and `selpct`; a calculation that needs the element has neither an offset nor a range (-1, 0): it is valid, and no animation reads it.
static bool keyframe_selectors(ctx * c, const GTEXT_CSS_Component_Value * p, size_t n, bool * valid) {
  GTEXT_CSS_Atrule * a = c->a;
  size_t start = 0;
  *valid = true;
  for (;;) {
    size_t end = start;
    while (end < n && !is_comma(&p[end])) {
      end++;
    }
    const GTEXT_CSS_Component_Value * sig[3];
    size_t ns = 0;
    for (size_t i = start; i < end; i++) {
      if (is_ws(&p[i])) {
        continue;
      }
      if (ns == 3) {
        *valid = false;
        return true;
      }
      sig[ns++] = &p[i];
    }
    ks_read r;
    const GTEXT_CSS_Status rs = read_selector(&a->alloc, sig, ns, &r);
    if (rs != GTEXT_CSS_OK) {
      fail(c, rs, &a->span, NULL);
      return false;
    }
    if (!r.valid) {
      *valid = false;
      return true;
    }
    const double off = r.offset;
    const int range = r.range;
    const double pct = r.percent;
    const bool keep_text = r.keep_text;
    if (a->noffsets >= c->opt.max_list) {
      fail(c, GTEXT_CSS_E_LIMIT_DESCRIPTORS, &a->span, "max_list");
      return false;
    }
    size_t cap = a->noffsets;
    if (!grow(&a->alloc, (void **)&a->offsets, &cap, a->noffsets + 1, sizeof *a->offsets)) {
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
      return false;
    }
    size_t cap2 = a->noffsets;
    if (!grow(&a->alloc, (void **)&a->seltext, &cap2, a->noffsets + 1, sizeof *a->seltext)) {
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
      return false;
    }
    size_t cap3 = a->noffsets;
    if (!grow(&a->alloc, (void **)&a->selrange, &cap3, a->noffsets + 1, sizeof *a->selrange)) {
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
      return false;
    }
    size_t cap4 = a->noffsets;
    if (!grow(&a->alloc, (void **)&a->selpct, &cap4, a->noffsets + 1, sizeof *a->selpct)) {
      fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
      return false;
    }
    a->seltext[a->noffsets] = NULL;
    a->selrange[a->noffsets] = range;
    a->selpct[a->noffsets] = range ? pct : 0.0;
    if (keep_text) {
      GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
      so.allocator = &a->alloc;
      char * buf = NULL;
      size_t bl = 0;
      const GTEXT_CSS_Status st = gtext_css_serialize_values_buffer(p + start, end - start, &so, &buf, &bl);
      if (st != GTEXT_CSS_OK) {
        fail(c, st, &a->span, NULL);
        return false;
      }
      size_t s0 = 0;
      while (s0 < bl && buf[s0] == ' ') {
        s0++;
      }
      while (bl > s0 && buf[bl - 1] == ' ') {
        bl--;
      }
      a->seltext[a->noffsets] = css_arena_strdup(&a->arena, buf + s0, bl - s0);
      gtext_css_serialize_buffer_free(&so, buf);
      if (!a->seltext[a->noffsets]) {
        fail(c, GTEXT_CSS_E_OOM, NULL, NULL);
        return false;
      }
    }
    a->offsets[a->noffsets++] = off;
    if (end >= n) {
      break;
    }
    start = end + 1;
  }
  return true;
}

/* ---- the entry --------------------------------------------------------------------------------------------------------------- */

static void lower_in_place(char * s, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (s[i] >= 'A' && s[i] <= 'Z') {
      s[i] = (char)(s[i] + 32);
    }
  }
}

static GTEXT_CSS_Status parse_into(const GTEXT_CSS_Registry * registry, const GTEXT_CSS_Rule * rule, const GTEXT_CSS_Atrule_Options * options, bool keyframe_block,
    GTEXT_CSS_Atrule_Parent parent, GTEXT_CSS_Atrule ** out, GTEXT_CSS_Atrule_Result * result) {
  *out = NULL;
  GTEXT_CSS_Atrule_Options o = options ? *options : gtext_css_atrule_options_default();
  if (!o.max_descriptors) {
    o.max_descriptors = DEF_DESCRIPTORS;
  }
  if (!o.max_children) {
    o.max_children = DEF_CHILDREN;
  }
  if (!o.max_diagnostics) {
    o.max_diagnostics = DEF_DIAGS;
  }
  if (!o.max_list) {
    o.max_list = DEF_LIST;
  }
  const GTEXT_Allocator alloc = o.allocator ? *o.allocator : *css_registry_allocator(registry);
  ctx cx;
  memset(&cx, 0, sizeof cx);
  cx.registry = registry;
  cx.opt = o;
  cx.opt.allocator = NULL;
  cx.rule = rule;
  cx.res = result;
  cx.valid = true;
  cx.max_diag = o.max_diagnostics;
  GTEXT_CSS_Atrule * a = gtext_allocator_calloc(&alloc, 1, sizeof *a);
  if (!a) {
    return fail(&cx, GTEXT_CSS_E_OOM, NULL, NULL);
  }
  gcu_atomic_int_init(&a->refs, 1);
  a->alloc = alloc;
  css_arena_init(&a->arena, &a->alloc);
  a->registry = registry;
  a->span = rule->span;
  a->id = rule->id;
  a->statement = rule->kind == GTEXT_CSS_RULE_AT && !rule->has_block;
  cx.a = a;
  const GTEXT_CSS_Component_Value * p = rule->prelude;
  const size_t pn = rule->prelude_count;
  GTEXT_CSS_Atrule_Kind kind;
  const css_atrule_row * row = NULL;
  if (keyframe_block) {
    kind = GTEXT_CSS_ATRULE_KEYFRAME;
    a->name = "keyframe";
    a->name_len = 8;
  }
  else {
    char nm[64];
    size_t nl = rule->name.length < sizeof nm - 1 ? rule->name.length : sizeof nm - 1;
    memcpy(nm, rule->name.data, nl);
    nm[nl] = 0;
    lower_in_place(nm, nl);
    row = css_atrule_row_find(nm, rule->name.length);
    kind = row ? css_atrule_row_kind(row) : GTEXT_CSS_ATRULE_UNKNOWN;
    if (!row && parent == GTEXT_CSS_ATRULE_PARENT_FEATURE_VALUES) {
      /* the seven feature blocks of @font-feature-values are descriptors of it in the pin (`at-rule syntax`), not at-rules of their own */
      static const char * const features[] = {"stylistic", "historical-forms", "styleset", "character-variant", "swash", "ornaments", "annotation"};
      for (size_t i = 0; i < sizeof features / sizeof *features; i++) {
        if (strlen(features[i]) == nl && memcmp(features[i], nm, nl) == 0) {
          kind = GTEXT_CSS_ATRULE_FEATURE_BLOCK;
        }
      }
    }
    /* the compatibility alias of @keyframes is the same rule; the name the model keeps is the registry's */
    const char * canon = row ? row->name : NULL;
    if (row && strcmp(row->name, "-webkit-keyframes") == 0) {
      canon = "keyframes";
    }
    if (row && kind == GTEXT_CSS_ATRULE_PAGE_MARGIN) {
      canon = row->name;
    }
    a->name = css_arena_strdup(&a->arena, canon ? canon : nm, canon ? strlen(canon) : nl);
    a->name_len = canon ? strlen(canon) : nl;
    if (kind == GTEXT_CSS_ATRULE_PRESERVED || kind == GTEXT_CSS_ATRULE_UNKNOWN) {
      /* kept as written */
    }
  }
  if (!a->name) {
    atrule_destroy(a);
    return fail(&cx, GTEXT_CSS_E_OOM, NULL, NULL);
  }
  a->kind = kind;
  if (kind == GTEXT_CSS_ATRULE_PROPERTY) {
    a->statement = false;   /* "Both are represented by CSSPropertyRule, and will thus serialize in the block form." */
  }
  a->max_children = o.max_children;
  a->max_descriptors = o.max_descriptors;
  /* the place */
  if (row) {
    static const uint8_t bit[] = {CSS_AR_P_TOP, CSS_AR_P_GROUP, CSS_AR_P_STYLE, CSS_AR_P_PAGE, CSS_AR_P_FEATURE_VALUES, CSS_AR_P_MIXIN, CSS_AR_P_PRIVATE};
    /* "Outside of a mixin body, the @contents rule is invalid and ignored": the rows that list the mixin place are valid anywhere inside one, at any depth */
    if (!((row->parents & bit[(int)parent]) || (o.in_mixin && (row->parents & CSS_AR_P_MIXIN)))) {
      cx.valid = false;
      diag(&cx, GTEXT_CSS_ATRULE_DIAG_INVALID_RULE, rule->span, "the at-rule is not valid in this place");
    }
    else if (kind == GTEXT_CSS_ATRULE_LAYER && o.in_mixin) {
      cx.valid = false;
      diag(&cx, GTEXT_CSS_ATRULE_DIAG_INVALID_RULE, rule->span, "CSS Functions and Mixins 1, The Mixin Body: \"@layer is not valid within a mixin body\"");
    }
    else if (kind == GTEXT_CSS_ATRULE_LAYER && !rule->has_block && parent == GTEXT_CSS_ATRULE_PARENT_STYLE) {
      /* CSS Cascade 5: an `@layer` statement is not a rule of a style rule's block (both browsers drop it there); a block is */
      cx.valid = false;
      diag(&cx, GTEXT_CSS_ATRULE_DIAG_INVALID_RULE, rule->span, "an @layer statement is not valid inside a style rule");
    }
  }
  /* the prelude */
  bool prelude_ok = true;
  bool bad_prelude = false;
  const char * prelude_why = NULL; /* the sentence that made the rule invalid, when a kind has one of its own */
  {
    bool oom_scan = false;
    bad_prelude = holds_bad_token(&a->alloc, p, pn, &oom_scan);
    if (oom_scan) {
      atrule_destroy(a);
      return fail(&cx, GTEXT_CSS_E_OOM, NULL, NULL);
    }
  }
  block_mode mode = BLOCK_NONE;
  const GTEXT_CSS_Component_Value * one = NULL;
  css_property_def prop;   /* an `@property` rule's definition as the code that registers it reads it; its strings are in the arena of the rule */
  memset(&prop, 0, sizeof prop);
  switch (kind) {
  case GTEXT_CSS_ATRULE_FONT_FACE:
  case GTEXT_CSS_ATRULE_VIEW_TRANSITION:
  case GTEXT_CSS_ATRULE_PAGE_MARGIN:
  case GTEXT_CSS_ATRULE_FEATURE_BLOCK:
  case GTEXT_CSS_ATRULE_STARTING_STYLE:
    prelude_ok = only_ws(p, pn);
    mode = kind == GTEXT_CSS_ATRULE_PAGE_MARGIN ? BLOCK_PROPERTIES : (kind == GTEXT_CSS_ATRULE_FEATURE_BLOCK ? BLOCK_FEATURE : BLOCK_DESCRIPTORS);
    break;
  case GTEXT_CSS_ATRULE_FONT_FEATURE_VALUES: {
    bool v = true;
    prelude_ok = family_names(&cx, p, pn, &v) && v && cx.st == GTEXT_CSS_OK && pn > 0 && !only_ws(p, pn);
    mode = BLOCK_DESCRIPTORS;
    break;
  }
  case GTEXT_CSS_ATRULE_FONT_PALETTE_VALUES:
  case GTEXT_CSS_ATRULE_POSITION_TRY:
    /* <dashed-ident>: "a <custom-ident> ... that must start with two dashes", so `--` alone is one (both browsers accept `@font-palette-values --`) */
    prelude_ok = single_ident(p, pn, &one) && one->value.length >= 2 && one->value.data[0] == '-' && one->value.data[1] == '-';
    if (prelude_ok && !add_name(&cx, &one->value, false)) {
      prelude_ok = false;
    }
    mode = kind == GTEXT_CSS_ATRULE_POSITION_TRY ? BLOCK_PROPERTIES : BLOCK_DESCRIPTORS;
    break;
  case GTEXT_CSS_ATRULE_COLOR_PROFILE:
    prelude_ok = single_ident(p, pn, &one) && ((one->value.length >= 2 && one->value.data[0] == '-' && one->value.data[1] == '-') || lower_eq(&one->value, "device-cmyk"));
    if (prelude_ok && !add_name(&cx, &one->value, false)) {
      prelude_ok = false;
    }
    mode = BLOCK_DESCRIPTORS;
    break;
  case GTEXT_CSS_ATRULE_CHARSET: {
    /* Syntax 3, 3.2: `@charset "<name>";` -- exactly one string token; anything else is not an @charset and is ignored (a bad string is not a string) */
    size_t sig = 0;
    const GTEXT_CSS_Component_Value * str = NULL;
    for (size_t i = 0; i < pn; i++) {
      if (!is_ws(&p[i])) {
        sig++;
        str = &p[i];
      }
    }
    prelude_ok = sig == 1 && str->kind == GTEXT_CSS_VALUE_TOKEN && str->type == GTEXT_CSS_TOKEN_STRING;
    mode = BLOCK_NONE;
    break;
  }
  case GTEXT_CSS_ATRULE_COUNTER_STYLE:
    prelude_ok = single_ident(p, pn, &one) && counter_style_name_ok(&one->value);
    if (prelude_ok) {
      GTEXT_CSS_String nm = one->value;
      char * lc = NULL;
      if (predefined_counter_style(&nm)) {
        lc = css_arena_strdup(&a->arena, nm.data, nm.length);
        if (lc) {
          lower_in_place(lc, nm.length);
          nm.data = lc;
        }
      }
      prelude_ok = add_name(&cx, &nm, false);
    }
    mode = BLOCK_DESCRIPTORS;
    break;
  case GTEXT_CSS_ATRULE_KEYFRAMES: {
    const GTEXT_CSS_Component_Value * only = NULL;
    size_t sig = 0;
    for (size_t i = 0; i < pn; i++) {
      if (!is_ws(&p[i])) {
        only = &p[i];
        sig++;
      }
    }
    prelude_ok = sig == 1 && only->kind == GTEXT_CSS_VALUE_TOKEN &&
        ((only->type == GTEXT_CSS_TOKEN_IDENT && !lower_eq(&only->value, "none") && !wide_keyword_name(&only->value)) || (only->type == GTEXT_CSS_TOKEN_STRING && only->value.length > 0)); /* the empty string names nothing: web-platform-tests keyframes-name-invalid */
    if (prelude_ok && !add_name(&cx, &only->value, only->type == GTEXT_CSS_TOKEN_STRING)) {
      prelude_ok = false;
    }
    mode = BLOCK_NONE;
    break;
  }
  case GTEXT_CSS_ATRULE_KEYFRAME: {
    bool v = true;
    prelude_ok = keyframe_selectors(&cx, p, pn, &v) && v && cx.st == GTEXT_CSS_OK;
    mode = BLOCK_KEYFRAME;
    break;
  }
  case GTEXT_CSS_ATRULE_PAGE: {
    bool v = true;
    GTEXT_CSS_Page_Selector * sels = NULL;
    size_t ns = 0;
    const GTEXT_CSS_Status st = css_page_selectors_parse(&a->alloc, &a->arena, p, pn, o.max_list, &sels, &ns, &v);
    if (st != GTEXT_CSS_OK) {
      fail(&cx, st, &rule->prelude_span, NULL);
      prelude_ok = false;
    }
    else {
      prelude_ok = v;
      a->sels = sels;
      a->nsels = ns;
    }
    mode = BLOCK_PAGE;
    break;
  }
  case GTEXT_CSS_ATRULE_PROPERTY:
    mode = BLOCK_DESCRIPTORS;
    prelude_ok = !only_ws(p, pn);
    if (prelude_ok && !bad_prelude) {
      /* Properties and Values 1: "@property <custom-property-name># { <declaration-list> }", or the statement "@property <custom-property-name> <css-type>? [: <declaration-value>? ]? ;", with
         every descriptor optional: the rule is judged, and its names and the descriptors in effect are read, by the same code that registers it */
      css_property_def def;
      bool valid = false;
      const GTEXT_CSS_Status ps = css_at_property_rule_read(registry, &a->alloc, rule, &def, &valid, &prelude_why);
      if (ps != GTEXT_CSS_OK) {
        atrule_destroy(a);
        return fail(&cx, ps, &rule->span, NULL);
      }
      prelude_ok = valid;
      if (valid) {
        prop = def;
        prop.names = NULL;
        prop.syntax = def.has_syntax ? css_arena_strdup(&a->arena, def.syntax, def.syntax_len) : NULL;
        prop.initial = def.has_initial ? css_arena_strdup(&a->arena, def.initial, def.initial_len) : NULL;
        const bool copied = (!def.has_syntax || prop.syntax) && (!def.has_initial || prop.initial);
        for (size_t i = 0; copied && i < def.nnames; i++) {
          if (!add_name(&cx, &def.names[i], false)) {
            break;
          }
        }
        if (!copied && cx.st == GTEXT_CSS_OK) {
          fail(&cx, GTEXT_CSS_E_OOM, NULL, NULL);
        }
        css_property_def_free(&a->alloc, &def);
      }
    }
    break;
  case GTEXT_CSS_ATRULE_SUPPORTS:
  case GTEXT_CSS_ATRULE_CONTAINER: {
    /* Conditional 3, 3.1 / Conditional 5, 5.4: a prelude that is not a <supports-condition> / <container-condition> makes the rule invalid, and `insertRule()`
       throws a SyntaxError (both browsers). The conditions parsers answer "invalid" as a replaced query; a failure of theirs is a failure of this parse. */
    GTEXT_CSS_Media_Result mr;
    memset(&mr, 0, sizeof mr);
    GTEXT_CSS_Status ms;
    if (kind == GTEXT_CSS_ATRULE_SUPPORTS) {
      GTEXT_CSS_Supports_Condition * sc = NULL;
      ms = gtext_css_supports_parse_values(p, pn, false, NULL, &sc, &mr);
      gtext_css_media_list_free(sc);
    }
    else {
      GTEXT_CSS_Container_Query * cq = NULL;
      ms = gtext_css_container_parse_values(p, pn, NULL, &cq, &mr);
      gtext_css_media_list_free(cq);
    }
    prelude_ok = ms == GTEXT_CSS_OK && mr.replaced == 0 && !only_ws(p, pn);
    gtext_css_media_result_free(&mr);
    if (ms != GTEXT_CSS_OK && ms != GTEXT_CSS_E_LIMIT_CONDITIONS && ms != GTEXT_CSS_E_LIMIT_CONDITION_DEPTH && ms != GTEXT_CSS_E_LIMIT_TOKENS && ms != GTEXT_CSS_E_LIMIT_DEPTH) {
      atrule_destroy(a);
      return fail(&cx, ms, &rule->prelude_span, NULL);
    }
    mode = BLOCK_NONE;
    break;
  }
  case GTEXT_CSS_ATRULE_NAMESPACE:
  case GTEXT_CSS_ATRULE_IMPORT:
  case GTEXT_CSS_ATRULE_LAYER:
  case GTEXT_CSS_ATRULE_SCOPE:
  case GTEXT_CSS_ATRULE_MEDIA:
  case GTEXT_CSS_ATRULE_WHEN:
  case GTEXT_CSS_ATRULE_ELSE:
  case GTEXT_CSS_ATRULE_CUSTOM_MEDIA:
  case GTEXT_CSS_ATRULE_MIXIN:
  case GTEXT_CSS_ATRULE_APPLY:
  case GTEXT_CSS_ATRULE_CONTENTS:
  case GTEXT_CSS_ATRULE_PRESERVED:
  case GTEXT_CSS_ATRULE_UNKNOWN:
  default:
    mode = BLOCK_NONE;
    break;
  }
  if (cx.st != GTEXT_CSS_OK) {
    atrule_destroy(a);
    return cx.st;
  }
  /* the canonical text of the prelude */
  if (pn) {
    a->prelude = text_in_arena(&cx, p, pn, &a->prelude_len);
    if (!a->prelude) {
      atrule_destroy(a);
      return cx.st != GTEXT_CSS_OK ? cx.st : fail(&cx, GTEXT_CSS_E_OOM, NULL, NULL);
    }
    if (kind == GTEXT_CSS_ATRULE_SCOPE && !bad_prelude) {
      /* `@scope (.a)to (.b)`: the tokens need no white space between `)` and `to`, and CSSOM writes the prelude as `(.a) to (.b)`. At the top of a scope prelude there are only the two
         parenthesized selector lists and the word `to`, so a `to` that follows a `)` at once gets its space. */
      const size_t at = scope_to_after_paren(a->prelude, a->prelude_len);
      if (at != (size_t)-1) {
        char * spaced = css_arena_alloc(&a->arena, a->prelude_len + 2);
        if (!spaced) {
          atrule_destroy(a);
          return fail(&cx, GTEXT_CSS_E_OOM, NULL, NULL);
        }
        memcpy(spaced, a->prelude, at);
        spaced[at] = ' ';
        memcpy(spaced + at + 1, a->prelude + at, a->prelude_len - at);
        spaced[a->prelude_len + 1] = '\0';
        a->prelude = spaced;
        a->prelude_len++;
      }
    }
    if (kind == GTEXT_CSS_ATRULE_PAGE) {
      /* a pseudo-page (`:first`, `:left`, `:right`, `:blank`) is a keyword and ASCII case-insensitive, and is written in lower case (the pinned css/cssom/cssom-pagerule.html: `named:First`
         is `named:first`); the page name before it keeps its case */
      for (size_t i = 0; i < a->prelude_len; i++) {
        if (a->prelude[i] == ':') {
          for (size_t k = i + 1; k < a->prelude_len && ((a->prelude[k] >= 'A' && a->prelude[k] <= 'Z') || (a->prelude[k] >= 'a' && a->prelude[k] <= 'z')); k++) {
            if (a->prelude[k] >= 'A' && a->prelude[k] <= 'Z') {
              ((char *)(uintptr_t)a->prelude)[k] = (char)(a->prelude[k] + 32);
            }
          }
        }
      }
    }
  }
  if (pn && !bad_prelude && (kind == GTEXT_CSS_ATRULE_MEDIA || kind == GTEXT_CSS_ATRULE_CONTAINER)) {
    /* the prelude of a media or container rule is written as CSSOM writes its condition (`mediaText`, `conditionText`): an invalid media query list is `not all`, a ratio has both
       of its numbers, an unknown feature is kept as it was. A `@supports` condition is not: `conditionText` of it is the text as it was written (both browsers, and the pinned
       css-conditional/js/supports-conditionText.html: `(color : red) or ( color:blue )`) */
    GTEXT_CSS_Media_List * list = NULL;
    GTEXT_CSS_Media_Result mr;
    memset(&mr, 0, sizeof mr);
    GTEXT_CSS_Status ms;
    const GTEXT_CSS_Media_Options mo = media_options(&cx);
    if (kind == GTEXT_CSS_ATRULE_MEDIA) {
      ms = gtext_css_media_list_parse_values(p, pn, &mo, &list, &mr);
    }
    else {
      ms = gtext_css_container_parse_values(p, pn, &mo, &list, &mr);
    }
    gtext_css_media_result_free(&mr);
    if (ms == GTEXT_CSS_OK) {
      keep_reads(&cx, list);
    }
    if (ms == GTEXT_CSS_OK && list) {
      char * buf = NULL;
      size_t bl = 0;
      if (gtext_css_media_list_serialize_buffer(list, NULL, &buf, &bl) == GTEXT_CSS_OK && buf) {
        char * copy = css_arena_strdup(&a->arena, buf, bl);
        if (copy) {
          a->prelude = copy;
          a->prelude_len = bl;
        }
        gtext_css_media_buffer_free(NULL, buf);
      }
    }
    gtext_css_media_list_free(list);
  }
  if (!bad_prelude && (kind == GTEXT_CSS_ATRULE_IMPORT || kind == GTEXT_CSS_ATRULE_NAMESPACE)) {
    /* `@import` and `@namespace` are statements with a URL (CSS Cascade 5, CSS Namespaces 3); a block makes them invalid */
    if (rule->has_block || !pn || !canonical_url_prelude(&cx, p, pn, kind == GTEXT_CSS_ATRULE_IMPORT)) {
      bad_prelude = true;
      prelude_why = "CSS Cascade 5 and CSS Namespaces 3: @import and @namespace are statements that name a URL (an @namespace may have a prefix before it)";
    }
  }
  if (!bad_prelude && kind == GTEXT_CSS_ATRULE_CUSTOM_MEDIA && (rule->has_block || !custom_media_prelude_valid(&cx, p, pn))) {
    bad_prelude = true;
    prelude_why = "Media Queries 5, Custom Media Queries: @custom-media <extension-name> [ <media-query-list> | true | false ] ; is a statement, and the name begins with two dashes";
  }
  if (!bad_prelude && kind == GTEXT_CSS_ATRULE_PRESERVED && a->name_len == 8 && memcmp(a->name, "function", 8) == 0) {
    /* `@function` is kept as written (the definitions are read from the tree: css_custom_function.h), but a rule whose prelude is not one is not a rule */
    bool valid = false;
    cx.st = css_function_prelude_valid(cx.registry, &a->alloc, rule, &valid);
    if (cx.st == GTEXT_CSS_OK && !valid) {
      bad_prelude = true;
      prelude_why = "CSS Functions and Mixins 1, @function: the name is a function token that begins with two dashes, each parameter is --name with an optional type and default, and nothing follows but returns <type>; the rule has a block";
    }
  }
  if (!bad_prelude && kind == GTEXT_CSS_ATRULE_MIXIN) {
    /* `@mixin` is kept as written too (the definitions are read from the tree), but a rule whose prelude is not one is not a rule */
    bool valid = false;
    cx.st = css_mixin_prelude_read(cx.registry, &a->alloc, rule, NULL, &valid);
    if (cx.st == GTEXT_CSS_OK && !valid) {
      bad_prelude = true;
      prelude_why = "CSS Functions and Mixins 1, @mixin: the name is a function token or an identifier that begins with two dashes, each parameter is --name with an optional type and default (a default must parse as the type, no name twice), and the rule has a block";
    }
  }
  if (!bad_prelude && kind == GTEXT_CSS_ATRULE_APPLY) {
    bool valid = false;
    css_apply_prelude ap;
    cx.st = css_apply_prelude_read(&a->alloc, rule, &ap, &valid);
    css_apply_prelude_free(&a->alloc, &ap);
    if (cx.st == GTEXT_CSS_OK && !valid) {
      bad_prelude = true;
      prelude_why = "CSS Functions and Mixins 1, @apply: the prelude is a <dashed-ident> or a <dashed-function> (--*( <declaration-value>#? )), and nothing else";
    }
  }
  if (!bad_prelude && kind == GTEXT_CSS_ATRULE_CONTENTS && !only_ws(p, pn)) {
    bad_prelude = true;
    prelude_why = "CSS Functions and Mixins 1, @contents: \"@contents [ { <declaration-list> } ]?\" has no prelude";
  }
  if (cx.st != GTEXT_CSS_OK) {
    atrule_destroy(a);
    return cx.st;
  }
  if (!bad_prelude && kind == GTEXT_CSS_ATRULE_LAYER && !layer_prelude_valid(p, pn, rule->has_block)) {
    bad_prelude = true;
    prelude_why = "CSS Cascade 5, 6.4: the prelude of @layer is a list of layer names (a statement) or one optional layer name (a block)";
  }
  if (bad_prelude) {
    prelude_ok = false;
  }
  /* a conditional group rule has a block: `@media screen;` is not a rule */
  if ((kind == GTEXT_CSS_ATRULE_MEDIA || kind == GTEXT_CSS_ATRULE_SUPPORTS || kind == GTEXT_CSS_ATRULE_CONTAINER || kind == GTEXT_CSS_ATRULE_SCOPE || kind == GTEXT_CSS_ATRULE_WHEN ||
          kind == GTEXT_CSS_ATRULE_ELSE) && !rule->has_block) {
    prelude_ok = false;
  }
  if (!prelude_ok) {
    cx.valid = false;
    diag(&cx, GTEXT_CSS_ATRULE_DIAG_INVALID_RULE, rule->span, prelude_why ? prelude_why : "the prelude does not match the at-rule's grammar: the rule is invalid and ignored");
  }
  if (cx.valid && cx.st == GTEXT_CSS_OK) {
    /* the block */
    const bool has_decls = kind == GTEXT_CSS_ATRULE_FONT_FACE || kind == GTEXT_CSS_ATRULE_FONT_FEATURE_VALUES || kind == GTEXT_CSS_ATRULE_FONT_PALETTE_VALUES ||
        kind == GTEXT_CSS_ATRULE_COLOR_PROFILE || kind == GTEXT_CSS_ATRULE_COUNTER_STYLE || kind == GTEXT_CSS_ATRULE_PAGE || kind == GTEXT_CSS_ATRULE_PAGE_MARGIN ||
        kind == GTEXT_CSS_ATRULE_FEATURE_BLOCK || kind == GTEXT_CSS_ATRULE_VIEW_TRANSITION || kind == GTEXT_CSS_ATRULE_POSITION_TRY || kind == GTEXT_CSS_ATRULE_KEYFRAME ||
        kind == GTEXT_CSS_ATRULE_PROPERTY;
    if (has_decls && (rule->has_block || rule->kind == GTEXT_CSS_RULE_QUALIFIED)) {
      read_block(&cx, rule, mode, keyframe_block ? "keyframe" : a->name);
    }
    else if (kind == GTEXT_CSS_ATRULE_KEYFRAMES && rule->has_block) {
      /* the blocks: qualified rules, each a keyframe */
      for (size_t it = 0; it < rule->content_count && cx.st == GTEXT_CSS_OK; it++) {
        const GTEXT_CSS_Block_Item * bi = &rule->contents[it];
        if (bi->kind != GTEXT_CSS_ITEM_RULE) {
          if (bi->declaration_count) {
            diag(&cx, GTEXT_CSS_ATRULE_DIAG_NESTED_RULE, bi->declarations[0].span, "a declaration directly in @keyframes is not a keyframe block: it is dropped");
          }
          continue;
        }
        if (bi->rule->kind != GTEXT_CSS_RULE_QUALIFIED) {
          diag(&cx, GTEXT_CSS_ATRULE_DIAG_NESTED_RULE, bi->rule->span, "an at-rule in @keyframes is not a keyframe block: it is dropped");
          continue;
        }
        GTEXT_CSS_Atrule * kid = NULL;
        GTEXT_CSS_Atrule_Result kr;
        memset(&kr, 0, sizeof kr);
        GTEXT_CSS_Atrule_Options ko = cx.opt;
        const GTEXT_CSS_Status st = parse_into(registry, bi->rule, &ko, true, GTEXT_CSS_ATRULE_PARENT_TOP, &kid, &kr);
        if (st != GTEXT_CSS_OK) {
          fail(&cx, st, &kr.span, kr.name);
          break;
        }
        if (!kid) {
          diag(&cx, GTEXT_CSS_ATRULE_DIAG_NESTED_RULE, bi->rule->span, "Animations 1, 3.1: a keyframe block whose selector is not valid is ignored");
          continue;
        }
        a->diag_total += kid->diag_total;
        if (!add_kid(&cx, kid)) {
          break;
        }
      }
    }
    if (kind == GTEXT_CSS_ATRULE_PROPERTY && cx.st == GTEXT_CSS_OK) {
      reconcile_property_descriptors(&cx, &prop);
    }
    if (cx.st == GTEXT_CSS_OK) {
      check_required(&cx);
    }
  }
  if (cx.st != GTEXT_CSS_OK) {
    atrule_destroy(a);
    return cx.st;
  }
  if (result) {
    result->valid = cx.valid;
    result->diagnostic_total = a->diag_total;
    result->diagnostic_count = a->ndiags;
  }
  if (!cx.valid) {
    /* an invalid rule is ignored whole: its diagnostics go with it (the result counts them) */
    atrule_destroy(a);
    return GTEXT_CSS_OK;
  }
  *out = a;
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_css_atrule_parse(const GTEXT_CSS_Registry * registry, const GTEXT_CSS_Rule * rule, const GTEXT_CSS_Atrule_Options * options, GTEXT_CSS_Atrule ** out,
    GTEXT_CSS_Atrule_Result * result) {
  if (result) {
    memset(result, 0, sizeof *result);
    result->message = gtext_css_status_string(GTEXT_CSS_OK);
  }
  if (!registry || !rule || !out || (rule->kind != GTEXT_CSS_RULE_AT)) {
    if (result) {
      result->status = GTEXT_CSS_E_INVALID;
      result->message = gtext_css_status_string(GTEXT_CSS_E_INVALID);
    }
    return GTEXT_CSS_E_INVALID;
  }
  const GTEXT_CSS_Atrule_Parent parent = options ? options->parent : GTEXT_CSS_ATRULE_PARENT_TOP;
  const GTEXT_CSS_Status st = parse_into(registry, rule, options, false, parent, out, result);
  if (result && st != GTEXT_CSS_OK) {
    result->status = st;
    result->message = gtext_css_status_string(st);
  }
  return st;
}

GTEXT_CSS_Status css_atrule_keyframe_block_valid(const GTEXT_CSS_Registry * registry, const GTEXT_CSS_Rule * rule, bool * valid) {
  GTEXT_CSS_Atrule * a = NULL;
  GTEXT_CSS_Atrule_Result res;
  memset(&res, 0, sizeof res);
  const GTEXT_CSS_Status st = parse_into(registry, rule, NULL, true, GTEXT_CSS_ATRULE_PARENT_GROUP, &a, &res);
  gtext_css_atrule_free(a);
  *valid = st == GTEXT_CSS_OK && res.valid;
  return st;
}

GTEXT_CSS_Status css_atrule_parse_keyframe(const GTEXT_CSS_Registry * registry, const GTEXT_CSS_Rule * rule, const GTEXT_Allocator * allocator, GTEXT_CSS_Atrule ** out) {
  GTEXT_CSS_Atrule_Options o = gtext_css_atrule_options_default();
  o.allocator = allocator;
  GTEXT_CSS_Atrule_Result res;
  memset(&res, 0, sizeof res);
  GTEXT_CSS_Atrule * a = NULL;
  const GTEXT_CSS_Status st = parse_into(registry, rule, &o, true, GTEXT_CSS_ATRULE_PARENT_GROUP, &a, &res);
  if (st != GTEXT_CSS_OK || !res.valid) {
    gtext_css_atrule_free(a);
    *out = NULL;
    return st;
  }
  *out = a;
  return GTEXT_CSS_OK;
}

/* ---- parsing one descriptor on its own ---------------------------------------------------------------------------------------------- */

GTEXT_CSS_Status gtext_css_descriptor_parse(const GTEXT_CSS_Registry * registry, GTEXT_CSS_Descriptor_Id descriptor, const GTEXT_CSS_Component_Value * values, size_t count,
    const GTEXT_Allocator * allocator, GTEXT_CSS_Value_Set ** set) {
  if (!registry || !set || (count && !values)) {
    return GTEXT_CSS_E_INVALID;
  }
  *set = NULL;
  GTEXT_CSS_Descriptor_Info info;
  if (!gtext_css_registry_descriptor_info(descriptor, &info) || info.kind != GTEXT_CSS_DESC_DECLARATION) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_CSS_At_Rule_Info ai;
  if (!gtext_css_registry_at_rule_info(info.at_rule, &ai)) {
    return GTEXT_CSS_E_INVALID;
  }
  char at[96];
  if (ai.name_length + 1 > sizeof at) {
    return GTEXT_CSS_E_INVALID;
  }
  memcpy(at, ai.name, ai.name_length);
  at[ai.name_length] = 0;
  GTEXT_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  po.allocator = allocator;
  po.at_rule = at;
  GTEXT_CSS_Property_Value pv;
  memset(&pv, 0, sizeof pv);
  const GTEXT_CSS_Status st = gtext_css_parse_property(registry, info.name, info.name_length, values, count, &po, &pv);
  if (st != GTEXT_CSS_OK) {
    gtext_css_property_value_free(&pv);
    return st;
  }
  if (pv.outcome == GTEXT_CSS_PROP_RESULT_VALID) {
    *set = pv.set;
    pv.set = NULL;
  }
  gtext_css_property_value_free(&pv);
  return GTEXT_CSS_OK;
}

/* ---- serialization (CSSOM: serialize a CSS rule) --------------------------------------------------------------------------------------- */

typedef struct {
  const GTEXT_Markup_Sink * sink;
  GTEXT_CSS_Status st;
} outp;

static void put(outp * o, const char * s, size_t n) {
  if (o->st == GTEXT_CSS_OK && n && o->sink->write(o->sink->user, s, n) != GTEXT_MARKUP_OK) {
    o->st = GTEXT_CSS_E_WRITE;
  }
}

static void putz(outp * o, const char * s) {
  put(o, s, strlen(s));
}

static void put_ident(outp * o, const char * s, size_t n) {
  if (o->st == GTEXT_CSS_OK) {
    const GTEXT_CSS_Status st = gtext_css_serialize_identifier(s, n, o->sink);
    if (st != GTEXT_CSS_OK) {
      o->st = st;
    }
  }
}

static void put_string(outp * o, const char * s, size_t n) {
  if (o->st == GTEXT_CSS_OK) {
    const GTEXT_CSS_Status st = gtext_css_serialize_string(s, n, o->sink);
    if (st != GTEXT_CSS_OK) {
      o->st = st;
    }
  }
}

/// `name: value;` joined by a single space, in order ("serialize a CSS declaration block").
static void put_declarations(outp * o, const GTEXT_CSS_Atrule * a) {
  for (size_t i = 0; i < a->nds; i++) {
    if (i) {
      putz(o, " ");
    }
    if (a->kind == GTEXT_CSS_ATRULE_FEATURE_BLOCK || (a->ds[i].name_len > 2 && a->ds[i].name[0] == '-' && a->ds[i].name[1] == '-')) {
      put_ident(o, a->ds[i].name, a->ds[i].name_len); /* a name the author chose may need escapes */
    }
    else {
      put(o, a->ds[i].name, a->ds[i].name_len);
    }
    putz(o, ": ");
    put(o, a->ds[i].text, a->ds[i].text_len);
    putz(o, a->ds[i].important ? " !important;" : ";");
  }
}

static void put_rule(outp * o, const GTEXT_CSS_Atrule * a, size_t indent);

static void put_header(outp * o, const GTEXT_CSS_Atrule * a);

/// "serialize a font feature values rule" (Fonts 4, "Serializing font-related at-rules"): `@font-feature-values`, the family, ` {`, the `font-display` declaration when the rule has one (the last of them: a
/// later declaration of a name replaces an earlier one), then for each of swash, stylistic, ornaments, annotation, character-variant, styleset and historical-forms, in that order and not in source order,
/// the blocks of that type read as one map (in the order its names were first written, the later value of a name replacing the earlier one; a type with no entry is left out) as ` @type {` and
/// ` name: values;` for each entry and ` }`, then ` }`: all on one line, so an empty rule is `@font-feature-values Example { }`.
static void put_feature_values_rule(outp * o, const GTEXT_CSS_Atrule * a) {
  static const GTEXT_CSS_Feature_Type order[GTEXT_CSS_FEATURE_TYPE_COUNT] = {GTEXT_CSS_FEATURE_SWASH, GTEXT_CSS_FEATURE_STYLISTIC, GTEXT_CSS_FEATURE_ORNAMENTS, GTEXT_CSS_FEATURE_ANNOTATION,
      GTEXT_CSS_FEATURE_CHARACTER_VARIANT, GTEXT_CSS_FEATURE_STYLESET, GTEXT_CSS_FEATURE_HISTORICAL_FORMS};
  static const char * const names[GTEXT_CSS_FEATURE_TYPE_COUNT] = {"stylistic", "historical-forms", "styleset", "character-variant", "swash", "ornaments", "annotation"};
  put_header(o, a);
  putz(o, " {");
  const int di = css_atrule_find_index(a, "font-display", 12);
  if (di >= 0) {
    putz(o, " font-display: ");
    put(o, a->ds[di].text, a->ds[di].text_len);
    putz(o, ";");
  }
  GTEXT_CSS_Feature_Values * model = NULL;
  const GTEXT_CSS_Status st = gtext_css_feature_values_from_atrule(a, &model);
  if (st != GTEXT_CSS_OK) {
    if (o->st == GTEXT_CSS_OK) {
      o->st = st;
    }
    return;
  }
  for (size_t k = 0; k < GTEXT_CSS_FEATURE_TYPE_COUNT; k++) {
    const size_t t = (size_t)order[k];
    const size_t n = model->value_count[t];
    const GTEXT_CSS_Feature_Value * vals = model->values[t];
    /* the entries of the map: a name once, at the place it first had, with its last value */
    bool any = false;
    for (size_t i = 0; i < n; i++) {
      bool first = true;
      size_t last = i;
      for (size_t j = 0; j < n; j++) {
        if (vals[j].name.length == vals[i].name.length && memcmp(vals[j].name.data, vals[i].name.data, vals[i].name.length) == 0) {
          if (j < i) {
            first = false;
          }
          last = j;
        }
      }
      if (!first) {
        continue;
      }
      if (!any) {
        putz(o, " @");
        putz(o, names[t]);
        putz(o, " {");
        any = true;
      }
      putz(o, " ");
      put_ident(o, vals[i].name.data, vals[i].name.length);
      putz(o, ": ");
      for (size_t v = 0; v < vals[last].value_count; v++) {
        /* the digits of an unsigned integer, written by hand: src/css converts and writes numbers through the math library only */
        char buf[24];
        size_t len = sizeof buf;
        unsigned long long n = (unsigned long long)vals[last].values[v];
        do {
          buf[--len] = (char)('0' + (int)(n % 10u));
          n /= 10u;
        } while (n);
        if (v) {
          putz(o, " ");
        }
        put(o, buf + len, sizeof buf - len);
      }
      putz(o, ";");
    }
    if (any) {
      putz(o, " }");
    }
  }
  gtext_css_feature_values_free(model);
  putz(o, " }");
}

static void put_names_prelude(outp * o, const GTEXT_CSS_Atrule * a) {
  for (size_t i = 0; i < a->nnames; i++) {
    if (i) {
      putz(o, ", ");
    }
    if (a->quoted[i]) {
      put_string(o, a->names[i].data, a->names[i].length);
    }
    else if (a->kind != GTEXT_CSS_ATRULE_FONT_FEATURE_VALUES || (a->names[i].length > 2 && a->names[i].data[0] == '-' && a->names[i].data[1] == '-')) {
      /* one identifier (only a font family is several, joined by spaces) */
      put_ident(o, a->names[i].data, a->names[i].length);
    }
    else {
      /* a family name of several idents is written as the idents */
      size_t s = 0;
      for (size_t k = 0; k <= a->names[i].length; k++) {
        if (k == a->names[i].length || a->names[i].data[k] == ' ') {
          if (k > s) {
            if (s) {
              putz(o, " ");
            }
            put_ident(o, a->names[i].data + s, k - s);
          }
          s = k + 1;
        }
      }
    }
  }
}

/// A keyframe block's selectors, the offsets written as percentages (`from` and `to` as `0%` and `100%`, as `keyText` is).
static void put_keyframe_selectors(outp * o, const GTEXT_CSS_Atrule * a) {
  for (size_t i = 0; i < a->noffsets; i++) {
    if (i) {
      putz(o, ", ");
    }
    if (a->seltext && a->seltext[i]) {
      putz(o, a->seltext[i]);
      continue;
    }
    char buf[40];
    const double pc = a->offsets[i] * 100.0;
    size_t len = 0;
    const long long whole = (long long)pc;
    if ((double)whole == pc) {
      len = css_cssom_number(pc, true, buf);
    }
    else {
      len = css_cssom_number(pc, false, buf);
    }
    put(o, buf, len);
    putz(o, "%");
  }
}

/// The part of a rule before its block: `@keyframes name`, `@page :first`, `@font-face`, and for a keyframe block its selectors.
static void put_header(outp * o, const GTEXT_CSS_Atrule * a) {
  if (a->kind == GTEXT_CSS_ATRULE_KEYFRAMES) {
    putz(o, "@keyframes ");
    if (a->nnames) {
      const GTEXT_CSS_String * n = &a->names[0];
      if (a->quoted[0]) {
        put_string(o, n->data, n->length);
      }
      else {
        put_ident(o, n->data, n->length);
      }
    }
    return;
  }
  if (a->kind == GTEXT_CSS_ATRULE_KEYFRAME) {
    put_keyframe_selectors(o, a);
    return;
  }
  if (a->kind == GTEXT_CSS_ATRULE_PROPERTY) {
    /* the names of the prelude, each as an identifier (a statement's prelude has more in it than the names) */
    putz(o, "@property ");
    for (size_t i = 0; i < a->nnames; i++) {
      if (i) {
        putz(o, ", ");
      }
      put_ident(o, a->names[i].data, a->names[i].length);
    }
    return;
  }
  putz(o, "@");
  put_ident(o, a->name, a->name_len);
  if (a->prelude_len || a->nnames || a->nsels) {
    putz(o, " ");
    if (a->kind == GTEXT_CSS_ATRULE_FONT_FEATURE_VALUES || a->kind == GTEXT_CSS_ATRULE_FONT_PALETTE_VALUES || a->kind == GTEXT_CSS_ATRULE_COLOR_PROFILE ||
        a->kind == GTEXT_CSS_ATRULE_COUNTER_STYLE || a->kind == GTEXT_CSS_ATRULE_POSITION_TRY) {
      put_names_prelude(o, a);
    }
    else {
      put(o, a->prelude, a->prelude_len);
    }
  }
}

static void put_rule(outp * o, const GTEXT_CSS_Atrule * a, size_t indent) {
  if (a->kind == GTEXT_CSS_ATRULE_KEYFRAMES) {
    put_header(o, a);
    putz(o, " {");
    for (size_t i = 0; i < a->nkids; i++) {
      putz(o, "\n  ");
      put_rule(o, a->kids[i], indent + 2);
    }
    putz(o, a->nkids ? "\n}" : " }");
    return;
  }
  if (a->kind == GTEXT_CSS_ATRULE_KEYFRAME) {
    put_header(o, a);
    putz(o, " { ");
    put_declarations(o, a);
    putz(o, a->nds ? " }" : "}");
    return;
  }
  if (a->kind == GTEXT_CSS_ATRULE_PROPERTY) {
    /* Properties and Values 1, "serialize a CSSPropertyRule": `syntax: ` and the syntax as a string, `inherits: ` and `true` or `false` (both always, the descriptors being optional and having
       the initial values `*` and `true`), then `initial-value: ` and the value when the rule has one, each followed by `; `, and `}` */
    const int si = css_atrule_find_index(a, "syntax", 6);
    const int ii = css_atrule_find_index(a, "inherits", 8);
    const int vi = css_atrule_find_index(a, "initial-value", 13);
    put_header(o, a);
    putz(o, " { syntax: ");
    put(o, si >= 0 ? a->ds[si].text : "\"*\"", si >= 0 ? a->ds[si].text_len : 3);   /* always there: reconcile_property_descriptors() */
    putz(o, "; inherits: ");
    put(o, ii >= 0 ? a->ds[ii].text : "true", ii >= 0 ? a->ds[ii].text_len : 4);
    putz(o, "; ");
    if (vi >= 0) {
      putz(o, "initial-value: ");
      put(o, a->ds[vi].text, a->ds[vi].text_len);
      putz(o, "; ");
    }
    putz(o, "}");
    return;
  }
  if (a->kind == GTEXT_CSS_ATRULE_FONT_FEATURE_VALUES && !a->statement) {
    put_feature_values_rule(o, a);
    return;
  }
  put_header(o, a);
  if (a->statement || a->kind == GTEXT_CSS_ATRULE_NAMESPACE || a->kind == GTEXT_CSS_ATRULE_IMPORT || a->kind == GTEXT_CSS_ATRULE_CHARSET || a->kind == GTEXT_CSS_ATRULE_CUSTOM_MEDIA) {
    putz(o, ";");
    return;
  }
  putz(o, " {");
  if (!a->nds && !a->nkids) {
    putz(o, " }");
    return;
  }
  if (!a->nkids) {
    putz(o, " ");
    put_declarations(o, a);
    putz(o, " }");
    return;
  }
  /* declarations and nested rules, each on a line of its own (CSSOM, a style rule that has rules) */
  if (a->nds) {
    putz(o, "\n  ");
    put_declarations(o, a);
  }
  for (size_t i = 0; i < a->nkids; i++) {
    putz(o, "\n  ");
    put_rule(o, a->kids[i], indent + 2);
  }
  putz(o, "\n}");
}

GTEXT_CSS_Status css_atrule_serialize_part(const GTEXT_CSS_Atrule * rule, bool declarations, const GTEXT_Markup_Sink * sink) {
  if (!rule || !sink || !sink->write) {
    return GTEXT_CSS_E_INVALID;
  }
  outp o = {sink, GTEXT_CSS_OK};
  if (declarations) {
    put_declarations(&o, rule);
  }
  else {
    put_header(&o, rule);
  }
  return o.st;
}

GTEXT_CSS_Status css_atrule_serialize_keys(const GTEXT_CSS_Atrule * keyframe, const GTEXT_Markup_Sink * sink) {
  if (!keyframe || keyframe->kind != GTEXT_CSS_ATRULE_KEYFRAME || !sink || !sink->write) {
    return GTEXT_CSS_E_INVALID;
  }
  outp o = {sink, GTEXT_CSS_OK};
  put_keyframe_selectors(&o, keyframe);
  return o.st;
}

GTEXT_CSS_Status gtext_css_atrule_serialize(const GTEXT_CSS_Atrule * rule, const GTEXT_Markup_Sink * sink) {
  if (!rule || !sink || !sink->write) {
    return GTEXT_CSS_E_INVALID;
  }
  outp o = {sink, GTEXT_CSS_OK};
  put_rule(&o, rule, 0);
  return o.st;
}

typedef struct {
  const GTEXT_Allocator * alloc;
  char * data;
  size_t len, cap;
  bool failed;
} sbuf;

static GTEXT_Markup_Status sbuf_write(void * user, const char * bytes, size_t n) {
  sbuf * b = user;
  if (b->failed) {
    return GTEXT_MARKUP_E_OOM;
  }
  if (b->len + n + 1 > b->cap) {
    size_t nc = b->cap ? b->cap : 64;
    while (nc < b->len + n + 1) {
      nc *= 2;
    }
    char * nd = gtext_allocator_realloc(b->alloc, b->data, nc);
    if (!nd) {
      b->failed = true;
      return GTEXT_MARKUP_E_OOM;
    }
    b->data = nd;
    b->cap = nc;
  }
  memcpy(b->data + b->len, bytes, n);
  b->len += n;
  b->data[b->len] = 0;
  return GTEXT_MARKUP_OK;
}

GTEXT_CSS_Status gtext_css_atrule_serialize_buffer(const GTEXT_CSS_Atrule * rule, const GTEXT_Allocator * allocator, char ** out, size_t * length) {
  if (!rule || !out || !length) {
    return GTEXT_CSS_E_INVALID;
  }
  sbuf b = {allocator ? allocator : gtext_allocator_default(), NULL, 0, 0, false};
  GTEXT_Markup_Sink sink = {sbuf_write, &b};
  GTEXT_CSS_Status st = gtext_css_atrule_serialize(rule, &sink);
  if (st == GTEXT_CSS_OK && !b.data) {
    b.data = gtext_allocator_malloc(b.alloc, 1);
    if (b.data) {
      b.data[0] = 0;
    }
    else {
      b.failed = true;
    }
  }
  if (b.failed) {
    st = GTEXT_CSS_E_OOM;
  }
  if (st != GTEXT_CSS_OK) {
    gtext_allocator_free(b.alloc, b.data);
    return st;
  }
  *out = b.data;
  *length = b.len;
  return GTEXT_CSS_OK;
}

void gtext_css_atrule_buffer_free(const GTEXT_Allocator * allocator, char * buffer) {
  gtext_allocator_free(allocator ? allocator : gtext_allocator_default(), buffer);
}

/* ---- the validity seam ---------------------------------------------------------------------------------------------------------------- */

static bool atrule_validity_rule(void * user, const GTEXT_CSS_Parent * parent, const GTEXT_CSS_Rule * rule) {
  GTEXT_CSS_Atrule_Validity * v = user;
  if (rule->kind != GTEXT_CSS_RULE_AT) {
    return true;
  }
  char nm[64];
  if (rule->name.length >= sizeof nm) {
    return true;
  }
  memcpy(nm, rule->name.data, rule->name.length);
  nm[rule->name.length] = 0;
  lower_in_place(nm, rule->name.length);
  const void * row = css_atrule_row_find(nm, rule->name.length);
  GTEXT_CSS_Atrule_Parent where = GTEXT_CSS_ATRULE_PARENT_TOP;
  if (!parent->top_level) {
    if (parent->kind == GTEXT_CSS_RULE_AT && css_ascii_ieq(&parent->name, "private") && css_ascii_ieq(&rule->name, "property")) {
      where = GTEXT_CSS_ATRULE_PARENT_PRIVATE;   /* an `@property` rule is valid directly inside an @private rule; the group rules in it are valid as in a style rule */
    }
    else if (parent->kind == GTEXT_CSS_RULE_QUALIFIED || parent->in_style_rule) {
      where = GTEXT_CSS_ATRULE_PARENT_STYLE;
    }
    else if (css_ascii_ieq(&parent->name, "page")) {
      where = GTEXT_CSS_ATRULE_PARENT_PAGE;
    }
    else if (css_ascii_ieq(&parent->name, "font-feature-values")) {
      where = GTEXT_CSS_ATRULE_PARENT_FEATURE_VALUES;
    }
    else {
      where = GTEXT_CSS_ATRULE_PARENT_GROUP;
    }
  }
  if (!row && where != GTEXT_CSS_ATRULE_PARENT_FEATURE_VALUES) {
    return true;
  }
  GTEXT_CSS_Atrule_Options o = gtext_css_atrule_options_default();
  o.parent = where;
  o.in_mixin = !parent->top_level && parent->in_mixin;
  GTEXT_CSS_Atrule * a = NULL;
  GTEXT_CSS_Atrule_Result res;
  const GTEXT_CSS_Status st = gtext_css_atrule_parse(v->registry, rule, &o, &a, &res);
  gtext_css_atrule_free(a);
  v->checked++;
  /* a resource failure is not a verdict on the rule: keep it */
  if (st != GTEXT_CSS_OK || res.valid) {
    return true;
  }
  v->refused++;
  return false;
}

void gtext_css_atrule_validity_init(GTEXT_CSS_Atrule_Validity * v, const GTEXT_CSS_Registry * registry) {
  if (!v) {
    return;
  }
  memset(v, 0, sizeof *v);
  v->registry = registry;
  v->validity.user = v;
  v->validity.rule = atrule_validity_rule;
}
