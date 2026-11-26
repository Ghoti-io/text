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
 * @brief `CSSRule` and `CSSRuleList`: the rule object of every kind, and the ordered list that holds a sheet's or a rule's rules (CSS Object Model).
 *
 * ## One rule object, twenty-nine kinds
 *
 * CSSOM has a class for each kind of rule. A C library has one object, @ref GTEXT_CSSOM_Rule, with a **kind** (@ref GTEXT_CSSOM_Rule_Kind: the at-rule kinds of
 * css_atrule.h, `UNKNOWN` included, plus the style rule and the nested-declarations rule) and the attributes of the kinds that have them. `CSSLayerBlockRule` and
 * `CSSLayerStatementRule` are one kind, told apart by gtext_cssom_rule_has_block(). A sheet's parse never makes a rule of the kinds that are not rules (`UNKNOWN`,
 * `CHARSET`, `FEATURE_BLOCK`): they are dropped with a diagnostic (css_cssom_sheet.h).
 *
 * ## Identity, ownership and lifetime
 *
 * **Identity is stable**: asking twice for the same rule (a list's `at(i)`, a parent's child, a declaration's rule) returns the same pointer for as long as the object
 * lives, because a binding must give `sheet.cssRules[0] === sheet.cssRules[0]`. Every call that returns an object **returns it retained**: the caller releases it with
 * gtext_cssom_rule_release(). Nothing a call returns is a borrowed pointer that a later mutation can invalidate. A list (@ref GTEXT_CSSOM_Rule_List) is a **view** of its
 * owner, allocates nothing and is valid for as long as its owner is held.
 *
 * A rule is owned by the list that holds it, which is owned by a sheet or by a rule; a child's pointer to its parent is **weak**, and a held child keeps its parent
 * (and so its sheet) alive through a hold, not an owning edge, so the graph has no strong cycle (css_cssom_core.h, "Lifetime and keep-alive"). `parent_rule` is stored;
 * **`parent_sheet` is derived** by walking the parent chain, so detaching a rule is one pointer and every descendant of a detached rule reads `parent_sheet` NULL at once.
 * A detached rule is still a valid object: readable, its declaration block mutable (with no effect on any sheet), its id unchanged.
 *
 * ## Ids, sources and spans
 *
 * Every rule has an **id** from the document's counter, monotonic and never reused (so a dump is deterministic whatever the addresses are). A parsed rule also has the
 * **source span** of its text (line, column in UTF-16 code units, byte offsets) and the id of the source buffer, and says whether the position can be trusted
 * (@ref GTEXT_CSSOM_Source_Kind): a rule that was parsed from a sheet's text is `PARSED`; one that was inserted or whose text was rewritten says so.
 *
 * ## The declarations of a rule
 *
 * A style rule's `style` holds the declarations before its first nested rule; the declarations after a nested rule are nested-declarations rules with blocks of their
 * own. The block is built the first time it is asked for (a parse that holds a million style rules builds none), and mutating it is a mutation of the rule and of its sheet
 * (the rule's version, the sheet's version, a notification), unless the rule is detached, in which case it changes the rule and nothing else.
 */

#ifndef GHOTI_IO_GTEXT_CSS_CSS_CSSOM_RULE_H
#define GHOTI_IO_GTEXT_CSS_CSS_CSSOM_RULE_H

#include <ghoti.io/text/allocator.h>
#include <ghoti.io/text/css/css_atrule.h>
#include <ghoti.io/text/css/css_core.h>
#include <ghoti.io/text/css/css_cssom_core.h>
#include <ghoti.io/text/css/css_cssom_decl.h>
#include <ghoti.io/text/css/css_font_rules.h>
#include <ghoti.io/text/macros.h>
#include <ghoti.io/text/markup/markup_escape.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief A rule (the struct is private). Reference counted with a plain, non-atomic count: the document's writer thread only. */
typedef struct GTEXT_CSSOM_Rule GTEXT_CSSOM_Rule;

/** @brief The ordered list of a sheet's or a rule's rules (`CSSRuleList`; the struct is private). A view: valid while its owner is held. */
typedef struct GTEXT_CSSOM_Rule_List GTEXT_CSSOM_Rule_List;

/** @brief A style sheet (css_cssom_sheet.h). */
typedef struct GTEXT_CSSOM_Sheet GTEXT_CSSOM_Sheet;

/**
 * @brief What a rule is. The first values are the at-rule kinds of css_atrule.h (equal to them), then the four that are not at-rules (the style rule, the nested-declarations rule and the two of `@function`: its at-rule kind is PRESERVED).
 *
 * | kind | CSSOM interface |
 * |---|---|
 * | STYLE | `CSSStyleRule` |
 * | NESTED_DECLARATIONS | `CSSNestedDeclarations` |
 * | FUNCTION, FUNCTION_DECLARATIONS | `CSSFunctionRule`, `CSSFunctionDeclarations` |
 * | IMPORT, NAMESPACE, MEDIA, SUPPORTS, CONTAINER, STARTING_STYLE, SCOPE | `CSSImportRule` ... `CSSScopeRule` |
 * | LAYER | `CSSLayerBlockRule` (with a block) or `CSSLayerStatementRule` |
 * | PROPERTY, FONT_FACE, FONT_FEATURE_VALUES, FONT_PALETTE_VALUES, COLOR_PROFILE, COUNTER_STYLE, VIEW_TRANSITION, POSITION_TRY | the interface of the same name |
 * | PAGE, PAGE_MARGIN | `CSSPageRule`, `CSSMarginRule` |
 * | KEYFRAMES, KEYFRAME | `CSSKeyframesRule`, `CSSKeyframeRule` |
 * | WHEN, ELSE, CUSTOM_MEDIA, PRESERVED | no browser exposes them; the rule is generic: in `cssRules`, inactive |
 * | UNKNOWN, CHARSET, FEATURE_BLOCK | not rules: a sheet's parse never makes one |
 */
typedef enum {
  GTEXT_CSSOM_RULE_UNKNOWN = GTEXT_CSS_ATRULE_UNKNOWN,
  GTEXT_CSSOM_RULE_CHARSET = GTEXT_CSS_ATRULE_CHARSET,
  GTEXT_CSSOM_RULE_IMPORT = GTEXT_CSS_ATRULE_IMPORT,
  GTEXT_CSSOM_RULE_NAMESPACE = GTEXT_CSS_ATRULE_NAMESPACE,
  GTEXT_CSSOM_RULE_LAYER = GTEXT_CSS_ATRULE_LAYER,
  GTEXT_CSSOM_RULE_SCOPE = GTEXT_CSS_ATRULE_SCOPE,
  GTEXT_CSSOM_RULE_PROPERTY = GTEXT_CSS_ATRULE_PROPERTY,
  GTEXT_CSSOM_RULE_MEDIA = GTEXT_CSS_ATRULE_MEDIA,
  GTEXT_CSSOM_RULE_SUPPORTS = GTEXT_CSS_ATRULE_SUPPORTS,
  GTEXT_CSSOM_RULE_CONTAINER = GTEXT_CSS_ATRULE_CONTAINER,
  GTEXT_CSSOM_RULE_STARTING_STYLE = GTEXT_CSS_ATRULE_STARTING_STYLE,
  GTEXT_CSSOM_RULE_WHEN = GTEXT_CSS_ATRULE_WHEN,
  GTEXT_CSSOM_RULE_ELSE = GTEXT_CSS_ATRULE_ELSE,
  GTEXT_CSSOM_RULE_CUSTOM_MEDIA = GTEXT_CSS_ATRULE_CUSTOM_MEDIA,
  GTEXT_CSSOM_RULE_FONT_FACE = GTEXT_CSS_ATRULE_FONT_FACE,
  GTEXT_CSSOM_RULE_FONT_FEATURE_VALUES = GTEXT_CSS_ATRULE_FONT_FEATURE_VALUES,
  GTEXT_CSSOM_RULE_FEATURE_BLOCK = GTEXT_CSS_ATRULE_FEATURE_BLOCK,
  GTEXT_CSSOM_RULE_FONT_PALETTE_VALUES = GTEXT_CSS_ATRULE_FONT_PALETTE_VALUES,
  GTEXT_CSSOM_RULE_COLOR_PROFILE = GTEXT_CSS_ATRULE_COLOR_PROFILE,
  GTEXT_CSSOM_RULE_COUNTER_STYLE = GTEXT_CSS_ATRULE_COUNTER_STYLE,
  GTEXT_CSSOM_RULE_PAGE = GTEXT_CSS_ATRULE_PAGE,
  GTEXT_CSSOM_RULE_PAGE_MARGIN = GTEXT_CSS_ATRULE_PAGE_MARGIN,
  GTEXT_CSSOM_RULE_KEYFRAMES = GTEXT_CSS_ATRULE_KEYFRAMES,
  GTEXT_CSSOM_RULE_KEYFRAME = GTEXT_CSS_ATRULE_KEYFRAME,
  GTEXT_CSSOM_RULE_VIEW_TRANSITION = GTEXT_CSS_ATRULE_VIEW_TRANSITION,
  GTEXT_CSSOM_RULE_POSITION_TRY = GTEXT_CSS_ATRULE_POSITION_TRY,
  GTEXT_CSSOM_RULE_MIXIN = GTEXT_CSS_ATRULE_MIXIN,
  GTEXT_CSSOM_RULE_APPLY = GTEXT_CSS_ATRULE_APPLY,
  GTEXT_CSSOM_RULE_CONTENTS = GTEXT_CSS_ATRULE_CONTENTS,
  GTEXT_CSSOM_RULE_PRESERVED = GTEXT_CSS_ATRULE_PRESERVED,
  GTEXT_CSSOM_RULE_STYLE = GTEXT_CSS_ATRULE_KIND_COUNT,   ///< A style rule: a selector list, declarations, and rules nested in it.
  GTEXT_CSSOM_RULE_NESTED_DECLARATIONS,                   ///< The declarations that follow a nested rule (CSS Nesting).
  GTEXT_CSSOM_RULE_FUNCTION,                              ///< `@function` (`CSSFunctionRule`: name, getParameters(), returnType and the rules inside it). The at-rule kind of css_atrule.h is PRESERVED.
  GTEXT_CSSOM_RULE_FUNCTION_DECLARATIONS,                 ///< A run of declarations in an `@function` (`CSSFunctionDeclarations`: `style`, a CSSFunctionDescriptors with `result` and the local variables).
  GTEXT_CSSOM_RULE_KIND_COUNT                             ///< The number of kinds; not a kind.
} GTEXT_CSSOM_Rule_Kind;

/** @brief The name of a kind: the at-rule kinds' names of css_atrule.h (`font-face`, `page-margin`), `style`, `nested-declarations`; "unknown" for anything else. Static. */
GTEXT_API const char * gtext_cssom_rule_kind_name(GTEXT_CSSOM_Rule_Kind kind);

/** @brief Where the text of a rule comes from, and so whether its span is a position an editor can trust. */
typedef enum {
  GTEXT_CSSOM_SOURCE_PARSED = 0,   ///< Read from the text of a sheet: the span is a position in that text.
  GTEXT_CSSOM_SOURCE_INSERTED,     ///< Inserted by `insertRule`: the span is a position in the text of that call.
  GTEXT_CSSOM_SOURCE_MODIFIED      ///< Rewritten (a setter, a compaction): the span is where the rule was, and no longer says where it is.
} GTEXT_CSSOM_Source_Kind;

/** @brief The source of a rule. */
typedef struct {
  GTEXT_CSSOM_Source_Kind kind;    ///< Whether the span can be trusted.
  uint64_t source_id;              ///< The id of the source buffer, from the document's counter; rules parsed together share it.
  GTEXT_CSS_Span span;             ///< The rule's text in that buffer: byte offsets, and the line and the column (in UTF-16 code units) of the first.
} GTEXT_CSSOM_Source_Info;

/** @brief Take another external reference. Writer thread only. @return The rule. */
GTEXT_API GTEXT_CSSOM_Rule * gtext_cssom_rule_retain(GTEXT_CSSOM_Rule * rule);

/** @brief Give one back. A held rule keeps its parents alive; the object is freed when its last reference, internal or external, goes. NULL is ignored. */
GTEXT_API void gtext_cssom_rule_release(GTEXT_CSSOM_Rule * rule);

/** @brief The kind of the rule. GTEXT_CSSOM_RULE_UNKNOWN for NULL. */
GTEXT_API GTEXT_CSSOM_Rule_Kind gtext_cssom_rule_kind(const GTEXT_CSSOM_Rule * rule);

/**
 * @brief The legacy `type` attribute: the constant CSSOM lists for the rules it lists (`STYLE_RULE` 1, `IMPORT_RULE` 3, `MEDIA_RULE` 4, `FONT_FACE_RULE` 5, `PAGE_RULE` 6,
 *   `KEYFRAMES_RULE` 7, `KEYFRAME_RULE` 8, `MARGIN_RULE` 9, `NAMESPACE_RULE` 10, `COUNTER_STYLE_RULE` 11, `SUPPORTS_RULE` 12, `FONT_FEATURE_VALUES_RULE` 14), 0 for every newer one.
 */
GTEXT_API unsigned gtext_cssom_rule_type(const GTEXT_CSSOM_Rule * rule);

/** @brief The CSSOM interface name of the rule (`CSSStyleRule`, `CSSLayerBlockRule`, ...); "CSSRule" for a kind no browser exposes. Static. */
GTEXT_API const char * gtext_cssom_rule_interface_name(const GTEXT_CSSOM_Rule * rule);

/** @brief The rule's id: from the document's counter, monotonic, never reused and never an address. 0 for NULL. */
GTEXT_API uint64_t gtext_cssom_rule_id(const GTEXT_CSSOM_Rule * rule);

/** @brief The rule's version: it increases by one with each mutation of the rule (its own declarations included). 0 for NULL. */
GTEXT_API uint64_t gtext_cssom_rule_version(const GTEXT_CSSOM_Rule * rule);

/** @brief For `@layer`: whether the rule has a block (`CSSLayerBlockRule`) or is a statement (`CSSLayerStatementRule`). False for every other kind. */
GTEXT_API bool gtext_cssom_rule_has_block(const GTEXT_CSSOM_Rule * rule);

/** @brief `parentRule`: the rule whose list holds this one, or NULL (a top-level rule, a detached one). Returned retained. */
GTEXT_API GTEXT_CSSOM_Rule * gtext_cssom_rule_parent_rule(const GTEXT_CSSOM_Rule * rule);

/** @brief `parentStyleSheet`: the sheet at the top of the chain of parents, or NULL when the chain does not end in one (the rule or an ancestor was removed). Returned retained. */
GTEXT_API GTEXT_CSSOM_Sheet * gtext_cssom_rule_parent_sheet(const GTEXT_CSSOM_Rule * rule);

/** @brief Whether the chain of parents no longer ends in a sheet. */
GTEXT_API bool gtext_cssom_rule_detached(const GTEXT_CSSOM_Rule * rule);

/**
 * @brief `cssRules`: the list of the rules inside this one.
 *
 * @return The list, valid while the rule is held; NULL for a kind that has none (it is not a grouping rule, a style rule, `@keyframes` or `@page`), and for a `@layer`
 *   statement.
 */
GTEXT_API const GTEXT_CSSOM_Rule_List * gtext_cssom_rule_css_rules(const GTEXT_CSSOM_Rule * rule);

/**
 * @brief `style`: the rule's declaration block (CSSStyleDeclaration), built the first time it is asked for. The same object every time, returned retained.
 *
 * Available for a style rule, a nested-declarations rule and the rules whose block the typed model reads: a keyframe, `@page` and its margin rules, `@font-face`, `@position-try`,
 * `@view-transition`, `@counter-style`, `@font-palette-values`, `@color-profile`. The block of those is a view of the rule (cssom_typed.c): the declarations that are properties
 * (`margin: auto` is four) first, then the descriptors that are not (`src`, `size`); every edit is made on a copy and **kept only if the rule reads again with what was set**, so a
 * property the rule does not take (`animation-name` in a keyframe) or a descriptor value that is not valid is ignored with nothing changed.
 *
 * @param rule The rule. Not NULL.
 * @param out Receives the declaration with an external reference of the caller's; written only on success. Not NULL.
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID (a NULL argument); GTEXT_CSS_E_UNSUPPORTED (a kind with no declaration block here); GTEXT_CSS_E_OOM; GTEXT_CSS_E_LIMIT_CSSOM;
 *   the limits of a block (GTEXT_CSS_E_LIMIT_DECLARATIONS, GTEXT_CSS_E_LIMIT_WORK).
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_style(GTEXT_CSSOM_Rule * rule, GTEXT_CSSOM_Decl ** out);

/** @brief Where the rule's text is. @return GTEXT_CSS_OK or GTEXT_CSS_E_INVALID. */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_source(const GTEXT_CSSOM_Rule * rule, GTEXT_CSSOM_Source_Info * out);

/**
 * @brief The text the span of a parsed rule covers in the source it was read from, in a new buffer (release it with gtext_cssom_buffer_free()).
 *
 * @param rule The rule. Not NULL.
 * @param out Receives the bytes, NUL-terminated; written only on success. Not NULL.
 * @param length Receives their number (NULL if not wanted).
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID (a NULL argument); GTEXT_CSS_E_INVALID_STATE (the rule's source text is not kept: it was inserted, rewritten or compacted);
 *   GTEXT_CSS_E_OOM.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_source_text(const GTEXT_CSSOM_Rule * rule, char ** out, size_t * length);

/** @brief `length`: how many rules the list holds. O(1). 0 for NULL. */
GTEXT_API size_t gtext_cssom_rule_list_length(const GTEXT_CSSOM_Rule_List * list);

/** @brief `item(index)` and `list[index]`: the rule at the index, or NULL past the end. O(log n). Returned retained: the same object every time. */
GTEXT_API GTEXT_CSSOM_Rule * gtext_cssom_rule_list_at(const GTEXT_CSSOM_Rule_List * list, size_t index);

/** @brief The first rule, or NULL for an empty list. Returned retained. */
GTEXT_API GTEXT_CSSOM_Rule * gtext_cssom_rule_list_first(const GTEXT_CSSOM_Rule_List * list);

/**
 * @brief The rule after `rule` in the list, or NULL for the last (or for a rule that is not in this list). O(1) amortized over a walk. Returned retained.
 */
GTEXT_API GTEXT_CSSOM_Rule * gtext_cssom_rule_list_next(const GTEXT_CSSOM_Rule_List * list, const GTEXT_CSSOM_Rule * rule);

/** @brief The index of `rule` in the list. O(log n). @return false when the rule is not in this list. */
GTEXT_API bool gtext_cssom_rule_list_index_of(const GTEXT_CSSOM_Rule_List * list, const GTEXT_CSSOM_Rule * rule, size_t * index);

/* ---- the attributes of a rule and their setters ------------------------------------------------------------------------------------------ */

/**
 * @brief `selectorText` of a style rule (the selector list as CSSOM serializes it) and of a page rule (its page selector list, empty for none), in a new buffer (gtext_cssom_buffer_free()).
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID (NULL); GTEXT_CSS_E_UNSUPPORTED (another kind); GTEXT_CSS_E_OOM.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_selector_text(GTEXT_CSSOM_Rule * rule, char ** out, size_t * length);

/**
 * @brief The `selectorText` setter: "parse a group of selectors" in the place the rule stands in (a nested rule's are relative); a text that does not parse is **ignored**, as CSSOM says
 *   (GTEXT_CSS_OK, `*outcome` says GTEXT_CSSOM_IGNORED_INVALID_SELECTOR, nothing changes). The rule is replaced as a whole: its identity, place, declarations and the rules inside it stay; its
 *   source becomes `MODIFIED`; the version of the rule and of its sheet moves once and one `RULE_REPLACED` event is sent. A text that makes no change still counts as one (the rule is
 *   re-read), as the standard has no no-op elision here. Atomic, including on out of memory.
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID; GTEXT_CSS_E_UNSUPPORTED (a kind that has no `selectorText`); GTEXT_CSS_E_REENTRANT; the limits; GTEXT_CSS_E_OOM.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_set_selector_text(GTEXT_CSSOM_Rule * rule, const char * text, size_t length, GTEXT_CSSOM_Outcome * outcome);

/** @brief `keyText` of a keyframe: `0%, 100%` for `from, to`. A percentage is written as `cssText` writes it (`.5%` is `0.5%`), a calculation or a named range as the author did. Same returns as
 * gtext_cssom_rule_selector_text(). */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_key_text(GTEXT_CSSOM_Rule * rule, char ** out, size_t * length);

/**
 * @brief The `keyText` setter. A key list that does not parse is **GTEXT_CSS_E_SYNTAX** (CSS Animations 1: "throw a SyntaxError"; the pinned web-platform-tests page and both browsers
 *   agree), with nothing changed; a text that is not ignored, because the standard does not say to ignore it. Otherwise as gtext_cssom_rule_set_selector_text().
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_set_key_text(GTEXT_CSSOM_Rule * rule, const char * text, size_t length, GTEXT_CSSOM_Outcome * outcome);

/**
 * @brief `conditionText` of `@media`, `@supports`, `@container`, `@when` and `@else`. **Read-only**: CSS Conditional 3 declares the attribute `readonly` and the pinned
 *   `css/cssom/CSSConditionRule-conditionText.html` asserts that assigning to it changes nothing; the plan's "readers and setters" is overturned by both.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_condition_text(GTEXT_CSSOM_Rule * rule, char ** out, size_t * length);

/**
 * @brief Any other attribute of a rule that CSSOM names, by its IDL name (a table, `gtext_cssom_rule_has_attribute()` answers membership):
 *
 * | kind | attributes (writable ones marked w) |
 * |---|---|
 * | `@import` | `href`, `layerName`, `supportsText` |
 * | `@namespace` | `namespaceURI`, `prefix` |
 * | `@layer` | `name` (block), `nameList` (statement; the comma list as written canonically) |
 * | `@scope` | `start`, `end` (null when absent) |
 * | `@container` | `containerName`, `containerQuery`, `conditionText` |
 * | `@media`, `@supports`, `@when`, `@else` | `conditionText` |
 * | `@property` | `name` (empty when the prelude lists more than one name; the names are gtext_cssom_property_get_names()), `syntax` (unquoted; `*` when omitted), `inherits` (`true` when omitted), `initialValue` (null when absent) |
 * | `@counter-style` | `name` w, `system` w, `symbols` w, `additiveSymbols` w, `negative` w, `prefix` w, `suffix` w, `range` w, `pad` w, `speakAs` w, `fallback` w |
 * | `@font-palette-values` | `name`, `fontFamily`, `basePalette`, `overrideColors` |
 * | `@font-feature-values` | `fontFamily` w |
 * | `@view-transition` | `navigation`, `types` |
 * | `@keyframes` | `name` w |
 * | `@position-try` | `name` |
 * | `@color-profile` | `name`, `src`, `renderingIntent`, `components` | |
 * | margin rules | `name` (`top-left`) |
 * | `@mixin` | `name` (serialized as an identifier), `contents` (`true` or `false`: whether a `@contents` is inside); `getParameters()` is gtext_cssom_mixin_get_parameters() |
 * | `@apply` | `name`; `getArguments()` is gtext_cssom_apply_get_arguments() |
 * | `@function` | `name`, `returnType` (the syntax string, `*` for none); `getParameters()` is gtext_cssom_function_get_parameters() |
 *
 * An attribute that a rule does not have holds the empty string, or null (`*is_null`) where the IDL says nullable. @return GTEXT_CSS_E_UNSUPPORTED for a name the kind does not have.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_get_attribute(GTEXT_CSSOM_Rule * rule, const char * name, size_t name_length, char ** out, size_t * length, bool * is_null);

/** @brief Whether the kind has the attribute, and whether it can be set. */
GTEXT_API bool gtext_cssom_rule_has_attribute(const GTEXT_CSSOM_Rule * rule, const char * name, size_t name_length, bool * writable);

/**
 * @brief Set an attribute. A readonly attribute is **ignored** (WebIDL: nothing happens; `*outcome` says GTEXT_CSSOM_IGNORED_NOT_ALLOWED_HERE). The writable ones replace the rule as a
 *   whole (see gtext_cssom_rule_set_selector_text()): a value the rule's grammar refuses is ignored (GTEXT_CSSOM_IGNORED_INVALID_VALUE), the empty string included (CSS Counter Styles 3, 9.2: "If the result is invalid ... do nothing").
 *   A `@keyframes` or `@counter-style` name is written as an identifier (escaped as needed).
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_set_attribute(GTEXT_CSSOM_Rule * rule, const char * name, size_t name_length, const char * value, size_t value_length,
    GTEXT_CSSOM_Outcome * outcome);

/* ---- CSS Functions and Mixins 1: getParameters() and getArguments() --------------------------------------------------------------------------- */

/** @brief One parameter of a `@mixin` (the dictionary `FunctionParameter` of the IDL). The strings are in the block of the list they are in, NUL-terminated and not shared. */
typedef struct {
  const char * name;            ///< `--name`, as it is (the decoded name: `--a\9 b` is `--a<tab>b`).
  size_t name_length;
  const char * type;            ///< The syntax string of the type (`<length>+`, `<length> | <color>`), `*` when there is none.
  size_t type_length;
  bool has_default;             ///< A default was written (the dictionary's `defaultValue` is null when it was not).
  const char * default_value;   ///< The default as it was written, trimmed; empty when there is none.
  size_t default_length;
} GTEXT_CSSOM_Function_Parameter;

/** @brief The parameters of a mixin, in order. `block` is what to release, with gtext_cssom_buffer_free(): the items and every string they point to are in it. */
typedef struct {
  const GTEXT_CSSOM_Function_Parameter * items;   ///< NULL when there are none.
  size_t count;
  void * block;
} GTEXT_CSSOM_Function_Parameters;

/** @brief One string of a list. */
typedef struct {
  const char * text;
  size_t length;
} GTEXT_CSSOM_String_Item;

/** @brief A list of strings in one block (as GTEXT_CSSOM_Function_Parameters). */
typedef struct {
  const GTEXT_CSSOM_String_Item * items;   ///< NULL when there are none.
  size_t count;
  void * block;
} GTEXT_CSSOM_String_List;

/**
 * @brief `CSSMixinRule.getParameters()`: "Returns function parameters associated with the mixin, excluding any '@contents' parameter."
 *
 * @param rule A `@mixin` rule. Not NULL.
 * @param out Receives the parameters; written only on success. Release `out->block` with gtext_cssom_buffer_free(). Not NULL.
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID; GTEXT_CSS_E_UNSUPPORTED (a rule that is not a `@mixin`); GTEXT_CSS_E_OOM.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_mixin_get_parameters(GTEXT_CSSOM_Rule * rule, GTEXT_CSSOM_Function_Parameters * out);

/**
 * @brief `CSSFunctionRule.getParameters()`: the `FunctionParameter` of each parameter of the function (the name as an identifier, the type as a syntax string or `*`, the default or none).
 *
 * @param rule An `@function` rule. Not NULL.
 * @param out Receives the parameters; written only on success. Release `out->block` with gtext_cssom_buffer_free(). Not NULL.
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID; GTEXT_CSS_E_UNSUPPORTED (a rule that is not an `@function`); GTEXT_CSS_E_OOM.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_function_get_parameters(GTEXT_CSSOM_Rule * rule, GTEXT_CSSOM_Function_Parameters * out);

/**
 * @brief `CSSApplyBlockRule.getArguments()` and `CSSApplyStatementRule.getArguments()`: "Returns a sequence of arguments as strings, each item serialized as if it had been the specified value
 *   of a custom property" (an argument written as a `{}` block is its contents).
 * @return As gtext_cssom_mixin_get_parameters(), for an `@apply` rule.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_apply_get_arguments(GTEXT_CSSOM_Rule * rule, GTEXT_CSSOM_String_List * out);

/**
 * @brief `CSSPropertyRule.names`: the names of the rule, in the order they were written, each as the serialization of the `<custom-property-name>` (a rule of one name has one).
 *
 * The CSSWG resolved (2026-08-06, w3c/csswg-drafts#14227): "if single @property has multiple names, it will be represented in CSSOM as a single object with a `names` array and not expand
 * into multiple objects and return empty string for the `name` in that case". So the rule `@property --a, --b { ... }` is one rule whose `name` (gtext_cssom_rule_get_attribute()) is the
 * empty string and whose names are `--a` and `--b`. The pinned Properties and Values draft still says the question "has not been resolved on by the CSSWG" and its IDL has `name` only: this
 * follows the resolution. `cssText` lists every name, so reading it back keeps them.
 *
 * @param rule A `@property` rule. Not NULL.
 * @param out Receives the names; written only on success. Release `out->block` with gtext_cssom_buffer_free(). Not NULL.
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID; GTEXT_CSS_E_UNSUPPORTED (a rule that is not a `@property` rule); GTEXT_CSS_E_OOM.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_property_get_names(GTEXT_CSSOM_Rule * rule, GTEXT_CSSOM_String_List * out);

/* ---- CSSFontFeatureValuesMap ----------------------------------------------------------------------------------------------------------------- */

/**
 * @brief An entry of a `CSSFontFeatureValuesMap`: a feature value name and its integers, in one block the caller releases with `gtext_cssom_buffer_free(allocator, block)`.
 *   The pointers are valid until then, and are a copy: a later edit of the rule does not change them.
 */
typedef struct {
  const char * name;           ///< The feature value name (not terminated by the length; also followed by a NUL byte).
  size_t name_length;
  const uint32_t * values;     ///< `value_count` integers, at least one.
  size_t value_count;
  void * block;                ///< What to release.
} GTEXT_CSSOM_Feature_Entry;

/**
 * @brief Whether `name` is the IDL attribute of a value map of `CSSFontFeatureValuesRule` (`annotation`, `ornaments`, `stylistic`, `swash`, `characterVariant`, `styleset`,
 *   `historicalForms`) and which map it is. `type` may be NULL.
 */
GTEXT_API bool gtext_cssom_feature_map_type(const char * name, size_t length, GTEXT_CSS_Feature_Type * type);

/**
 * @brief The maps of an `@font-feature-values` rule (CSS Fonts 4, 12.2). A map is a view of the rule: it **reflects the values defined via the feature value block** of its type, so two
 *   retrievals are the same data, a map of another rule (or of an identical sheet) is not touched, and an edit is an edit of the rule (the rule keeps its identity, its version and its
 *   sheet's version move once, and one GTEXT_CSSOM_EVENT_RULE_REPLACED is sent). Blocks of one type are one map, a later definition of a name replacing the earlier; the rule is
 *   written back with one block per type holding only the last-defined value of each name (CSS Fonts 4, 13.2), and a name that is set again keeps its place.
 *
 * `size` and `at` are the map's `size` and its entries in order (`keys()`, `values()`, `entries()`, iteration); `get` is `get()` and `has()` (`*found`); `set` is `set()` (a single
 * `unsigned long` is a sequence of one); `delete` is `delete()` (`*deleted`); `clear` is `clear()`. A name is the identifier's text (not escaped).
 *
 * **Errors:** GTEXT_CSS_E_INVALID_ACCESS (`InvalidAccessError`) from `set` when the sequence is empty or longer than the block takes: one value for `stylistic`, `historical-forms`,
 * `swash`, `ornaments` and `annotation`, up to two for `character-variant`, any number for `styleset` ("multi-valued feature value definitions"). The empty sequence is "an invalid
 * number of values" in the draft's words. A name that the rule's syntax cannot carry (the empty name) is ignored: GTEXT_CSSOM_IGNORED_INVALID_VALUE, nothing changed. GTEXT_CSS_E_UNSUPPORTED
 * for a rule that is not an `@font-feature-values`; GTEXT_CSS_E_INVALID for a NULL rule or a `type` out of range; GTEXT_CSS_E_INDEX_SIZE from `at`; GTEXT_CSS_E_REENTRANT and
 * GTEXT_CSS_E_LIMIT_CSSOM as for any mutator. A write that says what the map already says is GTEXT_CSSOM_UNCHANGED. Atomic.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_feature_map_size(GTEXT_CSSOM_Rule * rule, GTEXT_CSS_Feature_Type type, size_t * size);
GTEXT_API GTEXT_CSS_Status gtext_cssom_feature_map_at(GTEXT_CSSOM_Rule * rule, GTEXT_CSS_Feature_Type type, size_t index, GTEXT_CSSOM_Feature_Entry * entry);
GTEXT_API GTEXT_CSS_Status gtext_cssom_feature_map_get(GTEXT_CSSOM_Rule * rule, GTEXT_CSS_Feature_Type type, const char * name, size_t name_length, GTEXT_CSSOM_Feature_Entry * entry,
    bool * found);
GTEXT_API GTEXT_CSS_Status gtext_cssom_feature_map_set(GTEXT_CSSOM_Rule * rule, GTEXT_CSS_Feature_Type type, const char * name, size_t name_length, const uint32_t * values,
    size_t value_count, GTEXT_CSSOM_Outcome * outcome);
GTEXT_API GTEXT_CSS_Status gtext_cssom_feature_map_delete(GTEXT_CSSOM_Rule * rule, GTEXT_CSS_Feature_Type type, const char * name, size_t name_length, bool * deleted,
    GTEXT_CSSOM_Outcome * outcome);
GTEXT_API GTEXT_CSS_Status gtext_cssom_feature_map_clear(GTEXT_CSSOM_Rule * rule, GTEXT_CSS_Feature_Type type, GTEXT_CSSOM_Outcome * outcome);

/**
 * @brief Give an `@import` rule the sheet it loaded (the library never fetches), or take it away with NULL.
 *
 * **Imports are single-owner.** The rule holds the sheet with an owning edge (the caller's own reference is not consumed: release it as usual), so the object graph has no strong
 * cycle and no sheet has two owners. A sheet that an import already holds, that is a document's (it has an owner node), that is constructed, or that is not of this document is refused
 * (GTEXT_CSS_E_INVALID_STATE; GTEXT_CSS_E_INVALID for another document); a sheet that is, or reaches through its imports, the sheet this rule is in is refused as well
 * (GTEXT_CSS_E_HIERARCHY: CSS Cascade 5's cycle, applied to the live graph); a caller that wants the same text in two places makes two sheets. Nothing changes on a refusal. Giving the
 * sheet the rule already holds, or NULL to a rule that holds none, is GTEXT_CSSOM_UNCHANGED.
 *
 * A change gives the sheet the rule is in a new version and stamp (the composite version of everything that imports it moves with it) and sends one GTEXT_CSSOM_EVENT_IMPORT_COMPLETED; a
 * rule that no sheet holds changes nothing a document can see (no event). The rule itself is not modified: its `cssText` is the same, and its snapshot is the compile's import callback's
 * answer. A sheet taken away stays a valid object that no import holds.
 *
 * @param rule An `@import` rule. Not NULL.
 * @param sheet The sheet, or NULL.
 * @param outcome NULL, or receives what the call did.
 * @return GTEXT_CSS_OK or a status above; GTEXT_CSS_E_UNSUPPORTED (a rule that is not an `@import`); GTEXT_CSS_E_REENTRANT; GTEXT_CSS_E_LIMIT_CSSOM (the generation counter is spent).
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_import_rule_complete(GTEXT_CSSOM_Rule * rule, GTEXT_CSSOM_Sheet * sheet, GTEXT_CSSOM_Outcome * outcome);

/** @brief `styleSheet` of an `@import` rule: the sheet it holds with an external reference of the caller's, or NULL in `*out`. GTEXT_CSS_E_UNSUPPORTED for another kind. */
GTEXT_API GTEXT_CSS_Status gtext_cssom_import_rule_sheet(const GTEXT_CSSOM_Rule * rule, GTEXT_CSSOM_Sheet ** out);

/* ---- insertRule, deleteRule, cssText ------------------------------------------------------------------------------------------------------ */

/**
 * @brief `CSSGroupingRule.insertRule(rule, index)` (and a style rule's): insert a rule, or declarations, into the rules inside this one.
 *
 * Available for a style rule, a grouping rule (`@media`, `@supports`, `@container`, `@starting-style`, `@scope`, `@when`, `@else`, a `@layer` with a block) and `@page`.
 * The text is read with the **nested flag** set when this rule is inside a style rule (or is one), at any depth.
 *
 * **The order of checks:** REENTRANT/_LIMIT_CSSOM; GTEXT_CSS_E_INDEX_SIZE, **before the text is looked at**; the text is parsed as one rule; with the nested flag, a text that is not a rule
 * is read as a list of declarations and a **non-empty** result becomes a nested-declarations rule (an empty one is GTEXT_CSS_E_SYNTAX); without it a text that is not a rule is
 * GTEXT_CSS_E_SYNTAX (a bare declaration block into a top-level `@media`, or into a sheet, is a SyntaxError: the pinned web-platform-tests page and both browsers, against the
 * prose of the draft); then GTEXT_CSS_E_HIERARCHY when CSS does not allow the rule here (an `@import` or `@font-face` inside a style rule, an `@namespace` in a group); then it is
 * inserted. A relative selector (`> a`, `&`) is valid only inside a style rule.
 *
 * Atomic. A detached rule may be inserted into: nothing changes in any sheet and no notification is sent.
 *
 * @param rule The rule. Not NULL.
 * @param text The rule or declarations, UTF-8.
 * @param length Its length in bytes.
 * @param index 0 to the number of rules inside.
 * @param rule_out NULL, or receives the new rule with an external reference of the caller's; written only on success.
 * @param outcome NULL, or receives what the call did.
 * @return GTEXT_CSS_OK or one of the statuses above; GTEXT_CSS_E_INVALID (a NULL argument); GTEXT_CSS_E_UNSUPPORTED (a kind that has no such list); the limits; GTEXT_CSS_E_OOM.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_insert_rule(GTEXT_CSSOM_Rule * rule, const char * text, size_t length, size_t index, GTEXT_CSSOM_Rule ** rule_out,
    GTEXT_CSSOM_Outcome * outcome);

/** @brief `CSSGroupingRule.deleteRule(index)`: GTEXT_CSS_E_INDEX_SIZE if the index is not less than the number of rules inside, else the rule is removed and detached. Atomic. */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_delete_rule(GTEXT_CSSOM_Rule * rule, size_t index, GTEXT_CSSOM_Outcome * outcome);

/**
 * @brief `CSSKeyframesRule.appendRule(rule)`: append a keyframe. Text that is not one valid keyframe is **ignored** (CSS Animations 1: no exception): the call returns
 *   GTEXT_CSS_OK, `*outcome` says `GTEXT_CSSOM_IGNORED_INVALID_SELECTOR` and nothing changes. A keyframe whose selector another has is appended all the same.
 * @param rule_out NULL, or receives the new keyframe (NULL when ignored).
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_keyframes_append_rule(GTEXT_CSSOM_Rule * rule, const char * text, size_t length, GTEXT_CSSOM_Rule ** rule_out, GTEXT_CSSOM_Outcome * outcome);

/** @brief `CSSKeyframesRule.deleteRule(select)`: remove the **last** keyframe whose selector list is `select` (white space does not matter; `from` and `to` are `0%` and `100%`). No match: nothing happens. */
GTEXT_API GTEXT_CSS_Status gtext_cssom_keyframes_delete_rule(GTEXT_CSSOM_Rule * rule, const char * select, size_t select_length, GTEXT_CSSOM_Outcome * outcome);

/** @brief `CSSKeyframesRule.findRule(select)`: the last keyframe whose selector list is `select`, with an external reference of the caller's, or NULL in `*out` for none. */
GTEXT_API GTEXT_CSS_Status gtext_cssom_keyframes_find_rule(GTEXT_CSSOM_Rule * rule, const char * select, size_t select_length, GTEXT_CSSOM_Rule ** out);

/**
 * @brief `cssText`: CSSOM's "serialize a CSS rule", in a new buffer (release it with gtext_cssom_buffer_free()).
 *
 * A style rule is its selector list, ` {`, its declarations and the rules inside it, each rule on a line of its own after a newline and two spaces (the lines of a rule inside are
 * not indented again, as the draft and both browsers have it), and a newline and `}`; with nothing inside it is `a { }`, and with declarations only `a { color: red; }`. A grouping
 * rule is `@media print {`, the rules inside, a newline and `}`. The other rules are the typed model's serialization (css_atrule.h).
 *
 * A rule with no rules inside keeps its text for as long as its version stays (an unchanged leaf is O(1) to reach and O(length) to copy); a rule with rules inside keeps nothing.
 *
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID; GTEXT_CSS_E_LIMIT_OUTPUT; GTEXT_CSS_E_OOM; the limits of a declaration block.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_css_text(GTEXT_CSSOM_Rule * rule, char ** out, size_t * length);

/** @brief `cssText` written to a sink, with no buffer of the whole text and no cache filled (it reads the cache). A nest of any depth is written with no recursion. */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_serialize(const GTEXT_CSSOM_Rule * rule, const GTEXT_Markup_Sink * sink);

/**
 * @brief The canonical dump of a rule and everything under it (`cssom-rule 1`): ids, kinds, versions, sources and the shape of the tree, one line each; identical on every host.
 *
 * It reads and builds nothing: a declaration block that has not been built yet is written as `lazy`.
 */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_dump(const GTEXT_CSSOM_Rule * rule, const GTEXT_Markup_Sink * sink);

/** @brief The SHA-256 of the text gtext_cssom_rule_dump() writes. @param hash Receives GTEXT_CSSOM_HASH_LENGTH bytes. Not NULL. */
GTEXT_API GTEXT_CSS_Status gtext_cssom_rule_hash(const GTEXT_CSSOM_Rule * rule, unsigned char hash[GTEXT_CSSOM_HASH_LENGTH]);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GTEXT_CSS_CSS_CSSOM_RULE_H
