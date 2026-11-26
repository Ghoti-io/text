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
 * StylePropertyMap of CSS Typed OM (the draft's "The StylePropertyMap"): the map of a declaration (css_cssom_decl.h), `get`, `getAll`, `has`, `size`, the iteration, `set`, `append`, `delete`
 * and `clear`. The map has no state of its own: the declaration is "the CSS declaration block" it reflects, so every call reads or writes it, and its events fire as for `setProperty()`.
 */

#include "css_internal.h"
#include "css_registry_internal.h"
#include "css_value_internal.h"
#include "cssom_computed_internal.h"
#include "cssom_internal.h"
#include "typed_internal.h"

#include <stdlib.h>
#include <string.h>

typedef struct {
  const GTEXT_Allocator * a;
  const GTEXT_CSS_Registry * registry;
  char * name;          ///< The property, lower-cased unless it is a custom property name.
  size_t length;
  bool custom;
  bool shorthand;
  bool list_valued;
} prop;

static void prop_free(prop * p) {
  gtext_allocator_free(p->a, p->name);
}

/// Whether a grammar has a `#` outside the brackets, angle brackets and parentheses: a list of comma-separated iterations ("list-valued"; the draft leaves the exact set to the grammar, "generally ... a top-level `<foo>#` term").
static bool grammar_is_comma_list(const char * g) {
  int depth = 0;
  for (; g && *g; g++) {
    switch (*g) {
    case '[': case '(': case '<': depth++; break;
    case ']': case ')': case '>': depth--; break;
    case '#':
      if (depth <= 0) {
        return true;
      }
      break;
    default: break;
    }
  }
  return false;
}

/// "If property is not a custom property name string, set it to its ASCII lowercase. If it is not a valid CSS property, throw a TypeError."
static GTEXT_CSS_Status prop_open(GTEXT_CSSOM_Decl * decl, const char * property, size_t length, prop * p) {
  memset(p, 0, sizeof *p);
  if (!decl || (!property && length)) {
    return GTEXT_CSS_E_INVALID;
  }
  css_core * core = decl->obj.core;
  p->a = &core->alloc;
  p->registry = core->registry;
  if (length == 0) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  p->custom = length >= 2 && property[0] == '-' && property[1] == '-';
  if (p->custom && !css_custom_name_ok(property, length)) {
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  p->name = gtext_allocator_malloc(p->a, length + 1);
  if (!p->name) {
    return GTEXT_CSS_E_OOM;
  }
  for (size_t i = 0; i < length; i++) {
    const char c = property[i];
    p->name[i] = !p->custom && c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
  }
  p->name[length] = '\0';
  p->length = length;
  if (memchr(property, '\0', length)) {
    prop_free(p);
    p->name = NULL;
    return GTEXT_CSS_E_TYPE_ERROR;
  }
  if (!p->custom) {
    GTEXT_CSS_Property_Id id = gtext_css_registry_find_property(p->registry, p->name, length);
    id = id ? gtext_css_registry_resolve_alias(p->registry, id) : 0;
    GTEXT_CSS_Property_Info info;
    if (!id || !gtext_css_registry_property_info(p->registry, id, &info) || (info.flags & GTEXT_CSS_PROP_CUSTOM)) {
      prop_free(p);
      p->name = NULL;
      return GTEXT_CSS_E_TYPE_ERROR;
    }
    p->shorthand = (info.flags & GTEXT_CSS_PROP_SHORTHAND) != 0 && info.longhand_count != 1;   /* (a logical property maps to one physical one: a longhand to Typed OM) */
    p->list_valued = !p->shorthand && grammar_is_comma_list(info.grammar);
  }
  return GTEXT_CSS_OK;
}

/// The text of the property in the declaration (the empty string when it is not there), and whether it is.
static GTEXT_CSS_Status declared(GTEXT_CSSOM_Decl * decl, const prop * p, char ** text, size_t * length, bool * present) {
  *text = NULL;
  *length = 0;
  *present = false;
  GTEXT_CSS_Status st = gtext_cssom_decl_get_property_value(decl, p->name, p->length, text, length);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (*length) {
    *present = true;
    return GTEXT_CSS_OK;
  }
  if (!p->shorthand) {
    /* a longhand or a custom property written with an empty value */
    GTEXT_CSS_Value_Set * set = NULL;
    GTEXT_CSS_Wide_Keyword wide = GTEXT_CSS_WIDE_NONE;
    bool important = false, found = false;
    st = gtext_cssom_decl_value_set(decl, p->name, p->length, &set, &wide, &important, &found);
    if (st == GTEXT_CSS_OK) {
      *present = found;
      gtext_css_value_set_free(set);
    }
  }
  return st;
}

/* ---- the properties whose values no class holds ------------------------------------------------------------------------------------------------------ */

/// What a value of a property is when it was not set as a Typed OM object. The draft gives these properties no rule, and "not all internal representations are simple enough"; Chromium 156 keeps
/// them as values of more than one part (a list or a pair), so a value that a string or a style sheet wrote is a CSSStyleValue even when it is one keyword or one number, and a value that was set
/// as an object is that object again (the pinned properties/ pages; Firefox 158 has no Typed OM).
typedef enum {
  AS_USUAL,             ///< The rules of the value (typed_reify.c).
  AS_STYLE,             ///< A CSSStyleValue of the whole value; so is the computed value.
  AS_STYLE_SPECIFIED,   ///< A CSSStyleValue of the whole value as declared; the computed value by the rules.
  AS_STYLE_UNLESS_IDENT ///< An identifier alone is a CSSKeywordValue; anything else (a number, `span 2`) is a CSSStyleValue, computed too.
} value_class;

static value_class value_class_of(const char * name) {
  static const struct {
    const char * name;
    value_class is;
  } table[] = {
    {"border-image-repeat", AS_STYLE},
    {"column-rule-color", AS_STYLE},
    {"column-rule-style", AS_STYLE},
    {"column-rule-width", AS_STYLE},
    {"grid-column-end", AS_STYLE_UNLESS_IDENT},
    {"grid-column-start", AS_STYLE_UNLESS_IDENT},
    {"grid-row-end", AS_STYLE_UNLESS_IDENT},
    {"grid-row-start", AS_STYLE_UNLESS_IDENT},
    {"paint-order", AS_STYLE_SPECIFIED},
    {"row-rule-color", AS_STYLE},
    {"row-rule-style", AS_STYLE},
    {"row-rule-width", AS_STYLE},
  };
  for (size_t i = 0; i < sizeof table / sizeof *table; i++) {
    if (strcmp(name, table[i].name) == 0) {
      return table[i].is;
    }
  }
  return AS_USUAL;
}

/// Whether the value reified is one that stays whatever the property is: a CSS-wide keyword, or a value with a var().
static bool is_whole_value(const GTEXT_Typed_Value * v) {
  return v->kind == GTEXT_TYPED_UNPARSED || (v->kind == GTEXT_TYPED_KEYWORD && gtext_css_wide_keyword_lookup(v->text, v->text_length) != GTEXT_CSS_WIDE_NONE);
}

/// Replace the list by one CSSStyleValue of `text`.
static GTEXT_CSS_Status as_style_value(const GTEXT_Allocator * allocator, const prop * p, const char * text, size_t length, GTEXT_Typed_Value *** out, size_t * count) {
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  GTEXT_Typed_Value * whole = NULL;
  GTEXT_CSS_Status st = gtext_typed_style_new(allocator, p->name, p->length, text, length, &whole);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  GTEXT_Typed_Value ** one = gtext_allocator_calloc(a, 1, sizeof *one);
  if (!one) {
    gtext_typed_release(whole);
    return GTEXT_CSS_E_OOM;
  }
  one[0] = whole;
  gtext_typed_list_free(allocator, *out, *count);
  *out = one;
  *count = 1;
  return GTEXT_CSS_OK;
}

/// Whether the declaration of the property was set as a Typed OM object (css_decl_set_property_as()).
static GTEXT_CSS_Status declared_as_object(GTEXT_CSSOM_Decl * decl, const prop * p, bool * authored) {
  *authored = false;
  if (p->shorthand) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Value_Set * set = NULL;
  GTEXT_CSS_Wide_Keyword wide = GTEXT_CSS_WIDE_NONE;
  bool important = false, found = false;
  const GTEXT_CSS_Status st = gtext_cssom_decl_value_set(decl, p->name, p->length, &set, &wide, &important, &found);
  if (st == GTEXT_CSS_OK && set) {
    *authored = set->authored;
  }
  gtext_css_value_set_free(set);
  return st;
}

static GTEXT_CSS_Status reify_text(const prop * p, const GTEXT_Allocator * allocator, const char * text, size_t length, bool multiple, GTEXT_Typed_Value *** out, size_t * count) {
  if (p->custom && length == 0) {
    GTEXT_Typed_Value * empty = NULL;
    GTEXT_CSS_Status st = gtext_typed_unparsed_new(allocator, NULL, 0, &empty);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    GTEXT_Typed_Value ** list = gtext_allocator_calloc(allocator ? allocator : gtext_allocator_default(), 1, sizeof *list);
    if (!list) {
      gtext_typed_release(empty);
      return GTEXT_CSS_E_OOM;
    }
    list[0] = empty;
    *out = list;
    *count = 1;
    return GTEXT_CSS_OK;
  }
  return gtext_typed_parse(allocator, p->registry, p->name, p->length, text, length, multiple, out, count);
}

GTEXT_CSS_Status gtext_typed_map_get_all(const GTEXT_Allocator * allocator, GTEXT_CSSOM_Decl * decl, const char * property, size_t property_length, GTEXT_Typed_Value *** out, size_t * count) {
  if (!out || !count) {
    return GTEXT_CSS_E_INVALID;
  }
  prop p;
  GTEXT_CSS_Status st = prop_open(decl, property, property_length, &p);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  char * text = NULL;
  size_t length = 0;
  bool present = false;
  st = declared(decl, &p, &text, &length, &present);
  *out = NULL;
  *count = 0;
  if (st == GTEXT_CSS_OK && present) {
    st = reify_text(&p, allocator, text, length, true, out, count);
    bool authored = false;
    if (st == GTEXT_CSS_OK && *count) {
      st = declared_as_object(decl, &p, &authored);
    }
    if (st == GTEXT_CSS_OK && *count && !authored && !is_whole_value((*out)[0])) {
      const value_class is = value_class_of(p.name);
      const GTEXT_Typed_Value * first = (*out)[0];
      /* a list whose items no class holds is one CSSStyleValue of the whole list: setting what get() gave on another element then keeps every item, which the pinned properties/ pages ask of
         text-shadow, will-change and anchor-scope (whose items are names); the first item alone would lose the rest */
      const bool whole_list = p.list_valued && *count > 1 && (first->kind == GTEXT_TYPED_STYLE || strcmp(p.name, "anchor-scope") == 0);
      if (whole_list || is == AS_STYLE || is == AS_STYLE_SPECIFIED || (is == AS_STYLE_UNLESS_IDENT && (*count > 1 || first->kind != GTEXT_TYPED_KEYWORD))) {
        st = as_style_value(allocator, &p, text, length, out, count);
      }
    }
    if (st != GTEXT_CSS_OK) {
      gtext_typed_list_free(allocator, *out, *count);
      *out = NULL;
      *count = 0;
    }
  }
  gtext_cssom_buffer_free(p.a, text);
  prop_free(&p);
  return st;
}

GTEXT_CSS_Status gtext_typed_map_get(const GTEXT_Allocator * allocator, GTEXT_CSSOM_Decl * decl, const char * property, size_t property_length, GTEXT_Typed_Value ** out) {
  if (!out) {
    return GTEXT_CSS_E_INVALID;
  }
  *out = NULL;
  GTEXT_Typed_Value ** list = NULL;
  size_t n = 0;
  const GTEXT_CSS_Status st = gtext_typed_map_get_all(allocator, decl, property, property_length, &list, &n);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (n) {
    *out = gtext_typed_retain(list[0]);
  }
  gtext_typed_list_free(allocator, list, n);
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_map_has(GTEXT_CSSOM_Decl * decl, const char * property, size_t property_length, bool * out) {
  if (!out) {
    return GTEXT_CSS_E_INVALID;
  }
  prop p;
  GTEXT_CSS_Status st = prop_open(decl, property, property_length, &p);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  char * text = NULL;
  size_t length = 0;
  st = declared(decl, &p, &text, &length, out);
  gtext_cssom_buffer_free(p.a, text);
  prop_free(&p);
  return st;
}

GTEXT_CSS_Status gtext_typed_map_size(GTEXT_CSSOM_Decl * decl, size_t * out) {
  return gtext_cssom_decl_length(decl, out);
}

GTEXT_CSS_Status gtext_typed_map_key_at(GTEXT_CSSOM_Decl * decl, size_t index, char ** out, size_t * out_length) {
  return gtext_cssom_decl_item(decl, index, out, out_length);
}

/* ---- set, append, delete, clear ------------------------------------------------------------------------------------------------------------------- */

typedef struct {
  const GTEXT_Allocator * a;
  char * data;
  size_t len, cap;
  bool oom;
} text_buf;

static void put(text_buf * t, const char * s, size_t n) {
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

/// Whether the text is a value of the property: it parses by the grammar.
static GTEXT_CSS_Status valid_text(const prop * p, const char * text, size_t length) {
  GTEXT_Typed_Value ** list = NULL;
  size_t n = 0;
  const GTEXT_CSS_Status st = reify_text(p, p->a, text, length, true, &list, &n);
  gtext_typed_list_free(p->a, list, n);
  return st;
}

/// What append() refuses beside what set() does: a value with a var() (everything but the substitution is a token, no value), and a CSS-wide keyword (it is the whole value or nothing).
static GTEXT_CSS_Status append_check(const prop * p, const GTEXT_Typed_Map_Arg * arg) {
  if (arg->value) {
    const GTEXT_Typed_Value * v = arg->value;
    if (v->kind == GTEXT_TYPED_KEYWORD && gtext_css_wide_keyword_lookup(v->text, v->text_length) != GTEXT_CSS_WIDE_NONE) {
      return GTEXT_CSS_E_TYPE_ERROR;
    }
    return GTEXT_CSS_OK;
  }
  GTEXT_Typed_Value ** list = NULL;
  size_t n = 0;
  GTEXT_CSS_Status st = reify_text(p, p->a, arg->text ? arg->text : "", arg->length, false, &list, &n);
  if (st == GTEXT_CSS_OK && n && (list[0]->kind == GTEXT_TYPED_UNPARSED || (list[0]->kind == GTEXT_TYPED_KEYWORD && gtext_css_wide_keyword_lookup(list[0]->text, list[0]->text_length) != GTEXT_CSS_WIDE_NONE))) {
    st = GTEXT_CSS_E_TYPE_ERROR;
  }
  gtext_typed_list_free(p->a, list, n);
  return st;
}

/// "create an internal representation" for one value: its text. GTEXT_CSS_E_TYPE_ERROR for what the draft throws.
static GTEXT_CSS_Status internal_text(const prop * p, const GTEXT_Typed_Map_Arg * arg, text_buf * out) {
  if (!arg->value) {
    if (!arg->text && arg->length) {
      return GTEXT_CSS_E_INVALID;
    }
    /* a string: "parse a CSSStyleValue" with it, which throws a TypeError when it is not a value of the property */
    const GTEXT_CSS_Status st = p->custom && arg->length == 0 ? GTEXT_CSS_OK : valid_text(p, arg->text ? arg->text : "", arg->length);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
    put(out, arg->text, arg->length);
    return GTEXT_CSS_OK;
  }
  const GTEXT_Typed_Value * v = arg->value;
  char * s = NULL;
  size_t n = 0;
  GTEXT_CSS_Status st = v->kind >= GTEXT_TYPED_TRANSFORM && v->kind <= GTEXT_TYPED_MATRIX ? typed_transform_serialize_decl(v, true, &s, &n) : gtext_typed_to_string(v, &s, &n);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (v->kind == GTEXT_TYPED_STYLE) {
    /* "If value is a direct CSSStyleValue, return value's associated value": valid for its own property only (checked by the caller) */
    put(out, s, n);
  }
  else if (v->kind == GTEXT_TYPED_UNPARSED || v->kind == GTEXT_TYPED_STRING || v->kind == GTEXT_TYPED_VARREF) {
    put(out, s, n);   /* "A CSSUnparsedValue matches any grammar" */
  }
  else if (p->custom) {
    put(out, s, n);
  }
  else if (p->shorthand && gtext_typed_is_numeric(v) && typed_shorthand_is_style_value(p->name, p->length)) {
    /* a shorthand is made of the values of its longhands: a number, a length or a calculation is not a value of it (the pinned margin.html and background.html: set() throws a TypeError) */
    st = GTEXT_CSS_E_TYPE_ERROR;
  }
  else {
    bool number_type = false;
    if (gtext_typed_is_numeric(v) && gtext_typed_numeric_matches(v, GTEXT_TYPED_BASE_COUNT, false, &number_type) != GTEXT_CSS_OK) {
      number_type = false;
    }
    if (number_type) {
      /* "A CSSNumericValue matches what its type matches": a number is not a length, though the text `0` is one (the literal zero of a <length>); the value matches when the calculation of it
         does (a number is what a calculation of numbers is) */
      text_buf probe = {p->a, NULL, 0, 0, false};
      put(&probe, "calc(", 5);
      put(&probe, s, n);
      put(&probe, ")", 1);
      st = probe.oom ? GTEXT_CSS_E_OOM : valid_text(p, probe.data, probe.len);
      if (st == GTEXT_CSS_OK) {
        /* the number itself, or, where the grammar limits the range and the number is outside it, the calculation of it ("wrapping it in a fresh CSSMathSum") */
        if (valid_text(p, s, n) == GTEXT_CSS_OK) {
          put(out, s, n);
        }
        else {
          put(out, probe.data, probe.len);
        }
      }
      gtext_allocator_free(p->a, probe.data);
      gtext_typed_string_free(&v->alloc, s);
      return st;
    }
    st = valid_text(p, s, n);
    if (st == GTEXT_CSS_E_TYPE_ERROR && v->kind == GTEXT_TYPED_UNIT) {
      /* "If any component of property's CSS grammar has a limited numeric range, and the corresponding part of value is a CSSUnitValue that is outside of that range, replace that value with the
       * result of wrapping it in a fresh CSSMathSum": a calculation of the value, which is valid for the range and is limited when the style is computed */
      text_buf wrapped = {p->a, NULL, 0, 0, false};
      put(&wrapped, "calc(", 5);
      put(&wrapped, s, n);
      put(&wrapped, ")", 1);
      if (wrapped.oom) {
        st = GTEXT_CSS_E_OOM;
      }
      else {
        st = valid_text(p, wrapped.data, wrapped.len);
        if (st == GTEXT_CSS_OK) {
          put(out, wrapped.data, wrapped.len);
        }
      }
      gtext_allocator_free(p->a, wrapped.data);
    }
    else if (st == GTEXT_CSS_OK) {
      put(out, s, n);
    }
  }
  gtext_typed_string_free(&v->alloc, s);
  return st;
}

static bool is_unparsed_kind(const GTEXT_Typed_Value * v) {
  return v && (v->kind == GTEXT_TYPED_UNPARSED || v->kind == GTEXT_TYPED_VARREF);
}

/// Steps 4 of set() and append(): a plain CSSStyleValue is valid for the property it was made for only.
static GTEXT_CSS_Status check_association(const prop * p, const GTEXT_Typed_Map_Arg * values, size_t count) {
  for (size_t i = 0; i < count; i++) {
    const GTEXT_Typed_Value * v = values[i].value;
    if (v && v->kind == GTEXT_TYPED_STYLE && v->property && v->property[0] && strcmp(v->property, p->name) != 0) {
      return GTEXT_CSS_E_TYPE_ERROR;
    }
  }
  return GTEXT_CSS_OK;
}

static GTEXT_CSS_Status write(GTEXT_CSSOM_Decl * decl, const prop * p, const char * text, size_t length, bool authored) {
  GTEXT_CSSOM_Outcome outcome;
  memset(&outcome, 0, sizeof outcome);
  const GTEXT_CSS_Status st = css_decl_set_property_as(decl, p->name, p->length, text, length, "", 0, authored, &outcome);
  if (st != GTEXT_CSS_OK) {
    return st == GTEXT_CSS_E_UNSUPPORTED ? GTEXT_CSS_E_TYPE_ERROR : st;
  }
  switch (outcome.kind) {
  case GTEXT_CSSOM_IGNORED_UNKNOWN_PROPERTY:
  case GTEXT_CSSOM_IGNORED_INVALID_VALUE:
  case GTEXT_CSSOM_IGNORED_BAD_PRIORITY:
    return GTEXT_CSS_E_TYPE_ERROR;
  default:
    return GTEXT_CSS_OK;
  }
}

/// Whether every value is a Typed OM object of a class of its own (not a string, not a plain CSSStyleValue): the declaration then holds the objects, which are not rewritten into a canonical
/// form and are reified as they were set.
static bool all_objects(const GTEXT_Typed_Map_Arg * values, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (!values[i].value || values[i].value->kind == GTEXT_TYPED_STYLE) {
      return false;
    }
  }
  return count > 0;
}

/// The values joined with ", " into `out` (appended).
static GTEXT_CSS_Status join(const prop * p, const GTEXT_Typed_Map_Arg * values, size_t count, text_buf * out) {
  for (size_t i = 0; i < count; i++) {
    if (i) {
      put(out, ", ", 2);
    }
    const GTEXT_CSS_Status st = internal_text(p, &values[i], out);
    if (st != GTEXT_CSS_OK) {
      return st;
    }
  }
  return out->oom ? GTEXT_CSS_E_OOM : GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_map_set(GTEXT_CSSOM_Decl * decl, const char * property, size_t property_length, const GTEXT_Typed_Map_Arg * values, size_t count) {
  if (!values && count) {
    return GTEXT_CSS_E_INVALID;
  }
  prop p;
  GTEXT_CSS_Status st = prop_open(decl, property, property_length, &p);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (count > 1 && !p.list_valued) {
    st = GTEXT_CSS_E_TYPE_ERROR;   /* "If property is a single-valued property and values has more than one item" */
  }
  if (st == GTEXT_CSS_OK) {
    st = check_association(&p, values, count);
  }
  for (size_t i = 0; i < count && st == GTEXT_CSS_OK && count >= 2; i++) {
    if (is_unparsed_kind(values[i].value)) {
      st = GTEXT_CSS_E_TYPE_ERROR;   /* two or more values and an unparsed one: the var() disables splitting */
    }
  }
  for (size_t i = 0; i < count && st == GTEXT_CSS_OK && count >= 2; i++) {
    /* "the presence of var() in the string-based OM disables all syntax parsing, including splitting into individual iterations ... This step's restriction preserves the same semantics": a string
       that holds a var() is refused as an unparsed value is (the pinned set.tentative.html, and Chromium) */
    if (!values[i].value) {
      st = append_check(&p, &values[i]);
    }
  }
  if (st == GTEXT_CSS_OK && count == 0) {
    st = gtext_cssom_decl_remove_property(decl, p.name, p.length, NULL, NULL, NULL);
  }
  else if (st == GTEXT_CSS_OK) {
    text_buf t = {p.a, NULL, 0, 0, false};
    st = join(&p, values, count, &t);
    if (st == GTEXT_CSS_OK) {
      st = write(decl, &p, t.data ? t.data : "", t.len, all_objects(values, count));
    }
    gtext_allocator_free(p.a, t.data);
  }
  prop_free(&p);
  return st;
}

GTEXT_CSS_Status gtext_typed_map_append(GTEXT_CSSOM_Decl * decl, const char * property, size_t property_length, const GTEXT_Typed_Map_Arg * values, size_t count) {
  if (!values && count) {
    return GTEXT_CSS_E_INVALID;
  }
  prop p;
  GTEXT_CSS_Status st = prop_open(decl, property, property_length, &p);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (!p.list_valued) {
    st = GTEXT_CSS_E_TYPE_ERROR;   /* "If property is not a list-valued property" */
  }
  if (st == GTEXT_CSS_OK) {
    st = check_association(&p, values, count);
  }
  for (size_t i = 0; i < count && st == GTEXT_CSS_OK; i++) {
    if (is_unparsed_kind(values[i].value)) {
      st = GTEXT_CSS_E_TYPE_ERROR;
    }
    else {
      st = append_check(&p, &values[i]);
    }
  }
  char * current = NULL;
  size_t current_length = 0;
  bool present = false;
  if (st == GTEXT_CSS_OK) {
    st = declared(decl, &p, &current, &current_length, &present);
  }
  if (st == GTEXT_CSS_OK && present) {
    /* "If props[property] contains a var() reference, throw a TypeError" */
    GTEXT_Typed_Value * first = NULL;
    st = gtext_typed_map_get(p.a, decl, p.name, p.length, &first);
    if (st == GTEXT_CSS_OK && first && first->kind == GTEXT_TYPED_UNPARSED) {
      st = GTEXT_CSS_E_TYPE_ERROR;
    }
    gtext_typed_release(first);
  }
  if (st == GTEXT_CSS_OK && count) {
    text_buf t = {p.a, NULL, 0, 0, false};
    if (present && current_length) {
      put(&t, current, current_length);
      put(&t, ", ", 2);
    }
    st = join(&p, values, count, &t);
    if (st == GTEXT_CSS_OK) {
      st = write(decl, &p, t.data ? t.data : "", t.len, !present && all_objects(values, count));
    }
    gtext_allocator_free(p.a, t.data);
  }
  gtext_cssom_buffer_free(p.a, current);
  prop_free(&p);
  return st;
}

GTEXT_CSS_Status gtext_typed_map_delete(GTEXT_CSSOM_Decl * decl, const char * property, size_t property_length) {
  prop p;
  GTEXT_CSS_Status st = prop_open(decl, property, property_length, &p);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  st = gtext_cssom_decl_remove_property(decl, p.name, p.length, NULL, NULL, NULL);
  prop_free(&p);
  return st;
}

GTEXT_CSS_Status gtext_typed_map_clear(GTEXT_CSSOM_Decl * decl) {
  if (!decl) {
    return GTEXT_CSS_E_INVALID;
  }
  return gtext_cssom_decl_set_css_text(decl, "", 0, NULL);
}

/* ---- computedStyleMap() --------------------------------------------------------------------------------------------------------------------------- */

/// The computed style of the element of a computed declaration (`getComputedStyle()`'s, gtext_cssom_computed_style()), made now; `*style` is NULL when the element has none ("empty": disconnected, not
/// rendered). The caller frees it with gtext_css_computed_free().
static GTEXT_CSS_Status computed_style(GTEXT_CSSOM_Decl * decl, GTEXT_CSS_Computed_Style ** style) {
  if (!decl || !style || gtext_cssom_decl_owner(decl) != GTEXT_CSSOM_DECL_COMPUTED) {
    return GTEXT_CSS_E_INVALID;
  }
  return css_computed_style_for(decl, style);
}

static const char * computed_name(const prop * p, GTEXT_CSS_Property_Id * id) {
  *id = gtext_css_registry_resolve_alias(p->registry, gtext_css_registry_find_property(p->registry, p->name, p->length));
  GTEXT_CSS_Property_Info info;
  return gtext_css_registry_property_info(p->registry, *id, &info) ? info.name : NULL;
}

/// The computed value of a custom property as text; GTEXT_CSS_E_NOT_FOUND-like `*present` false when the style has none.
static GTEXT_CSS_Status computed_custom(const GTEXT_CSS_Computed_Style * style, const GTEXT_Allocator * a, const prop * p, GTEXT_Typed_Value ** out, bool * present) {
  const GTEXT_CSS_Custom_Value * cv = NULL;
  *present = gtext_css_computed_custom_find(style, p->name, p->length, &cv);
  if (!*present) {
    return GTEXT_CSS_OK;
  }
  GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
  so.allocator = a;
  char * text = NULL;
  size_t length = 0;
  GTEXT_CSS_Status st = gtext_css_custom_value_text(cv, &so, &text, &length);
  if (st == GTEXT_CSS_OK) {
    st = gtext_typed_unparsed_from_text(a, text, length, out);
    gtext_css_serialize_buffer_free(&so, text);
  }
  return st;
}

GTEXT_CSS_Status gtext_typed_computed_get_all(const GTEXT_Allocator * allocator, GTEXT_CSSOM_Decl * decl, const char * property, size_t property_length, GTEXT_Typed_Value *** out, size_t * count) {
  if (!out || !count) {
    return GTEXT_CSS_E_INVALID;
  }
  *out = NULL;
  *count = 0;
  prop p;
  GTEXT_CSS_Status st = prop_open(decl, property, property_length, &p);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  GTEXT_CSS_Computed_Style * style = NULL;
  st = computed_style(decl, &style);
  if (st == GTEXT_CSS_OK && style) {
    const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
    if (p.custom) {
      GTEXT_Typed_Value * v = NULL;
      bool present = false;
      st = computed_custom(style, a, &p, &v, &present);
      if (st == GTEXT_CSS_OK && present) {
        GTEXT_Typed_Value ** list = gtext_allocator_calloc(a, 1, sizeof *list);
        if (!list) {
          gtext_typed_release(v);
          st = GTEXT_CSS_E_OOM;
        }
        else {
          list[0] = v;
          *out = list;
          *count = 1;
        }
      }
    }
    else if (p.shorthand) {
      /* "every longhand" is in the map: a shorthand is a base CSSStyleValue of the text the declaration reads from the computed longhands */
      char * text = NULL;
      size_t length = 0;
      st = gtext_cssom_decl_get_property_value(decl, p.name, p.length, &text, &length);
      if (st == GTEXT_CSS_OK && length) {
        st = gtext_typed_parse(a, p.registry, p.name, p.length, text, length, true, out, count);
      }
      gtext_cssom_buffer_free(p.a, text);
    }
    else {
      GTEXT_CSS_Property_Id id = 0;
      const char * name = computed_name(&p, &id);
      const GTEXT_CSS_Value_Set * set = NULL;
      if (name && gtext_css_computed_value(style, id, &set) == GTEXT_CSS_OK && set) {
        GTEXT_CSS_Property_Value pv;
        memset(&pv, 0, sizeof pv);
        pv.outcome = GTEXT_CSS_PROP_RESULT_VALID;
        pv.property = id;
        pv.named = id;
        pv.set = (GTEXT_CSS_Value_Set *)set;   /* borrowed from the style for this call; never freed here */
        st = typed_reify_iterations(a, name, strlen(name), &pv, true, true, out, count);
        const value_class is = value_class_of(p.name);
        if (st == GTEXT_CSS_OK && *count && !is_whole_value((*out)[0]) && (is == AS_STYLE || (is == AS_STYLE_UNLESS_IDENT && (*out)[0]->kind != GTEXT_TYPED_KEYWORD))) {
          /* the text of the computed value, not of getComputedStyle()'s resolved value: `currentcolor` computes to itself (Color 4), where the resolved value is the used color */
          GTEXT_CSS_Serialize_Options so = gtext_css_serialize_options_default();
          so.allocator = a;
          char * text = NULL;
          size_t length = 0;
          st = gtext_css_serialize_value_buffer(gtext_css_value_set_root(set), &so, &text, &length);
          if (st == GTEXT_CSS_OK) {
            st = as_style_value(a, &p, text, length, out, count);
            gtext_css_serialize_buffer_free(&so, text);
          }
          if (st != GTEXT_CSS_OK) {
            gtext_typed_list_free(a, *out, *count);
            *out = NULL;
            *count = 0;
          }
        }
      }
    }
  }
  gtext_css_computed_free(style);
  prop_free(&p);
  return st;
}

GTEXT_CSS_Status gtext_typed_computed_get(const GTEXT_Allocator * allocator, GTEXT_CSSOM_Decl * decl, const char * property, size_t property_length, GTEXT_Typed_Value ** out) {
  if (!out) {
    return GTEXT_CSS_E_INVALID;
  }
  *out = NULL;
  GTEXT_Typed_Value ** list = NULL;
  size_t n = 0;
  const GTEXT_CSS_Status st = gtext_typed_computed_get_all(allocator, decl, property, property_length, &list, &n);
  if (st != GTEXT_CSS_OK) {
    return st;
  }
  if (n) {
    *out = gtext_typed_retain(list[0]);
  }
  gtext_typed_list_free(allocator, list, n);
  return GTEXT_CSS_OK;
}

GTEXT_CSS_Status gtext_typed_computed_has(GTEXT_CSSOM_Decl * decl, const char * property, size_t property_length, bool * out) {
  if (!out) {
    return GTEXT_CSS_E_INVALID;
  }
  GTEXT_Typed_Value ** list = NULL;
  size_t n = 0;
  const GTEXT_CSS_Status st = gtext_typed_computed_get_all(NULL, decl, property, property_length, &list, &n);
  if (st == GTEXT_CSS_OK) {
    *out = n > 0;
  }
  gtext_typed_list_free(NULL, list, n);
  return st;
}

static int key_order(const void * x, const void * y) {
  const char * a = *(const char * const *)x;
  const char * b = *(const char * const *)y;
  const bool pa = a[0] == '-', pb = b[0] == '-';
  if (pa != pb) {
    return pa ? 1 : -1;   /* the vendor-prefixed names after the standard ones */
  }
  return strcmp(a, b);
}

GTEXT_CSS_Status gtext_typed_computed_keys(const GTEXT_Allocator * allocator, GTEXT_CSSOM_Decl * decl, char *** out, size_t * count) {
  if (!out || !count) {
    return GTEXT_CSS_E_INVALID;
  }
  *out = NULL;
  *count = 0;
  GTEXT_CSS_Computed_Style * style = NULL;
  GTEXT_CSS_Status st = computed_style(decl, &style);
  if (st != GTEXT_CSS_OK || !style) {
    gtext_css_computed_free(style);
    return st;
  }
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  const GTEXT_CSS_Registry * registry = decl->obj.core->registry;
  const size_t customs = gtext_css_computed_custom_count(style);
  size_t cap = gtext_css_registry_property_count(registry) + customs + 1;
  char ** keys = gtext_allocator_calloc(a, cap, sizeof *keys);
  if (!keys) {
    gtext_css_computed_free(style);
    return GTEXT_CSS_E_OOM;
  }
  size_t n = 0;
  size_t cursor = 0;
  GTEXT_CSS_Property_Id id;
  const GTEXT_CSS_Value_Set * set;
  while (st == GTEXT_CSS_OK && n < cap && gtext_css_computed_next(style, &cursor, &id, &set)) {
    GTEXT_CSS_Property_Info info;
    if (!gtext_css_registry_property_info(registry, id, &info) || (info.flags & (GTEXT_CSS_PROP_ALIAS | GTEXT_CSS_PROP_SHORTHAND | GTEXT_CSS_PROP_CUSTOM))) {
      continue;
    }
    keys[n] = gtext_allocator_malloc(a, info.name_length + 1);
    if (!keys[n]) {
      st = GTEXT_CSS_E_OOM;
      break;
    }
    memcpy(keys[n], info.name, info.name_length);
    keys[n][info.name_length] = '\0';
    n++;
  }
  if (st == GTEXT_CSS_OK) {
    qsort(keys, n, sizeof *keys, key_order);
    /* then the custom properties, "sorted in increasing code-point order" */
    const size_t first_custom = n;
    for (size_t i = 0; st == GTEXT_CSS_OK && n < cap; i++) {
      GTEXT_CSS_String name;
      if (!gtext_css_computed_custom_at(style, i, &name, NULL)) {
        break;
      }
      keys[n] = gtext_allocator_malloc(a, name.length + 1);
      if (!keys[n]) {
        st = GTEXT_CSS_E_OOM;
        break;
      }
      memcpy(keys[n], name.data, name.length);
      keys[n][name.length] = '\0';
      n++;
    }
    if (st == GTEXT_CSS_OK) {
      qsort(keys + first_custom, n - first_custom, sizeof *keys, key_order);
    }
  }
  gtext_css_computed_free(style);
  if (st != GTEXT_CSS_OK) {
    gtext_typed_keys_free(a, keys, n);
    return st;
  }
  *out = keys;
  *count = n;
  return GTEXT_CSS_OK;
}

void gtext_typed_keys_free(const GTEXT_Allocator * allocator, char ** keys, size_t count) {
  const GTEXT_Allocator * a = allocator ? allocator : gtext_allocator_default();
  for (size_t i = 0; keys && i < count; i++) {
    gtext_allocator_free(a, keys[i]);
  }
  gtext_allocator_free(a, keys);
}
