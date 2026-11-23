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
 * @file css_style.h
 * @brief One call from an element to its computed style: its `style` attribute, its presentation attributes and the declarations a caller adds,
 *   cascaded and computed.
 *
 * Reference: CSS Cascade 5 (the cascade, 6.5 presentational hints), SVG 2 (6.6 presentation attributes, 5.6 `<use>`), CSSOM (resolved value) and
 * the parts this assembles: css_presentation.h, css_cascade.h, css_computed.h and css_custom.h.
 *
 * ## The call
 *
 * gtext_css_style_compute() takes the context (css_computed.h: the registry, the environment, the caller's element interface and the limits; it is
 * reentrant, and any number of threads may compute with one), an element, the computed style of the **inheritance parent**, and optionally more
 * declarations. It
 * 1. reads the element's presentation attributes through the element interface (the table of css_presentation.h) and its `style` attribute,
 * 2. adds the declaration lists of the entries the caller gives (the declarations of the style rules that matched, once selectors exist: each with the
 *    sort keys of css_cascade.h),
 * 3. cascades them, and
 * 4. computes the style from the winners, the parent's style and the environment.
 *
 * The parent is the style of the element **inherited from**, which is the tree parent for most elements and the `<use>` element for the clone of an
 * element that the `<use>` instantiates (SVG 2): the caller passes the style it computed for that element, and this call asks the tree nothing about it.
 * A chain of n elements costs O(n): a style shares what it inherits with its parent's (css_computed.h, "Values are shared"), and nothing is copied.
 *
 * ## What the style is
 *
 * The result is a @ref GTEXT_CSS_Computed_Style: **immutable and reference counted** (gtext_css_computed_retain(), gtext_css_computed_free(); the counts
 * are atomic, cutil's), readable from any number of threads. Besides the computed values it keeps the cascade's winners, so that gtext_css_computed_specified()
 * gives the **specified value** of a property with where it came from (origin, importance, the span in its source), and the diagnostics of what was dropped. It
 * reads, in the registry's order or by name, any property of the registry (gtext_css_computed_get(), gtext_css_computed_next()); a property the engine
 * cannot compute is GTEXT_CSS_E_UNSUPPORTED and the result names it.
 *
 * ## Errors in the document
 *
 * A declaration that is not valid is **dropped**, as CSS says, and is a diagnostic (gtext_css_computed_diagnostic()); a lower-priority declaration, the inherited value or the
 * initial value stands. An SVG presentation attribute that is not valid is a diagnostic too and is ignored the same way, as in Chromium and Firefox; SVG 2 says it is the property's
 * initial value, which `presentation.invalid_is_initial` (css_presentation.h) turns on. Neither is a failure: the call returns GTEXT_CSS_OK. A failure is a limit, memory,
 * a callback the environment or the element interface lacks (GTEXT_CSS_E_UNSUPPORTED, naming it), or a declared property the engine cannot compute.
 *
 * ## The dump and the hash
 *
 * gtext_css_computed_dump() and gtext_css_computed_hash() (css_computed.h) are the style's canonical text and its SHA-256, for the document dump of a
 * library that embeds styles.
 */

#ifndef GHOTI_IO_GTEXT_CSS_CSS_STYLE_H
#define GHOTI_IO_GTEXT_CSS_CSS_STYLE_H

#include <ghoti.io/text/css/css_animation.h>
#include <ghoti.io/text/css/css_transition.h>
#include <ghoti.io/text/css/css_atrule_set.h>
#include <ghoti.io/text/css/css_cascade.h>
#include <ghoti.io/text/css/css_computed.h>
#include <ghoti.io/text/css/css_core.h>
#include <ghoti.io/text/css/css_element.h>
#include <ghoti.io/text/css/css_keyframes.h>
#include <ghoti.io/text/css/css_layer.h>
#include <ghoti.io/text/css/css_match.h>
#include <ghoti.io/text/css/css_presentation.h>
#include <ghoti.io/text/css/css_property.h>
#include <ghoti.io/text/css/css_sheet.h>
#include <ghoti.io/text/macros.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @struct GTEXT_CSS_Style_Entry
 * @brief A list of declarations that takes part in the cascade: the body of a style rule that matched, or any other declaration list the caller has.
 */
typedef struct {
  /** The sort keys (css_cascade.h): origin, layer, context, specificity, scope, and the order of appearance (`sheet`, `rule`). `declaration` is
   *  numbered by the call, in the order the entries are given, so that equal `sheet` and `rule` keep the order of the list. `presentational_hint` and
   *  `element_attached` are the call's own and are ignored here; `important` is the declaration's. */
  GTEXT_CSS_Cascade_Entry keys;
  /** The declarations, as a `style` attribute holds them (`color: red; width: 10px !important`). */
  GTEXT_CSS_String text;
  /** Added to the offsets of its diagnostics: where the text begins in the caller's document. */
  size_t base_offset;
} GTEXT_CSS_Style_Entry;

/** @brief Where the call reads declarations from, besides its entries (a bit set). */
#define GTEXT_CSS_STYLE_PRESENTATION_ATTRIBUTES 0x1u ///< The presentation attributes of the table (css_presentation.h), through the element interface.
#define GTEXT_CSS_STYLE_STYLE_ATTRIBUTE 0x2u         ///< The `style` attribute, through the element interface.

/**
 * @struct GTEXT_CSS_Script_Effect
 * @brief One keyframe effect of a script animation, at the moment it is sampled (Web Animations 1, "The effect value of a keyframe effect").
 *
 * The keyframes are the effect's *keyframes* with their computed keyframe offsets (loosely sorted: an offset is not less than the one before it; equal offsets are separate keyframes and the last
 * of them wins "at the point of overlap"); the properties of a keyframe are the animation properties it was given, each with its value as text (a shorthand stays one property and is expanded, and
 * computed, in the element's own context when the effect is sampled: "computed keyframes" are live).
 */
typedef struct {
  const GTEXT_CSS_Keyframe * frames;             ///< The keyframes, with their computed offsets.
  size_t frame_count;
  const GTEXT_CSS_Easing * const * easings;      ///< The keyframe-specific easing function of each keyframe (NULL: `linear`).
  const signed char * composites;                ///< The keyframe-specific composite operation of each keyframe: -1 for `auto`, else a GTEXT_CSS_Anim_Composite.
  GTEXT_CSS_Anim_Composite composite;            ///< The composite operation of the effect.
  bool iteration_accumulate;                     ///< The iteration composite operation is `accumulate` (Web Animations 2, "Effect accumulation").
  double progress;                               ///< The iteration progress ("Yielding the iteration progress": the transformed progress), which the keyframes are indexed by.
  double current_iteration;                      ///< The current iteration index.
  bool before_flag;                              ///< The before flag of the easing functions of the keyframes.
  /** What the effect stands for in the composite order (Web Animations 1, "Animation classes": a CSS Transition has a lower order than a CSS Animation, which has a lower one than an animation of no class):
   *  0 an animation of no class (above the effects of the `animation-name` list), 1 the replaced effect of a CSS Transition (below them), 2 the replaced effect of a CSS Animation. */
  int css_class;
  /** For class 2: the place in the `animation-name` list of the animation it replaces, when that animation is the element's own (the effect of the list at that place is not sampled, and this one is
   *  sampled in its place); SIZE_MAX for an effect of a CSS Animation of another element, which is sampled after the effects of the list. For class 1: the place of the transition in the composite order
   *  of CSS Transitions 2 (owning element, transition generation, expanded property name), by which the replaced effects of transitions are stacked; SIZE_MAX for one that has none, stacked last.
   *  For class 2 with `css_foreign`: how many of the element's own animations of the list are below it. */
  size_t css_index;
  /** For class 2: the effect is of a CSS Animation whose owning element is not the one sampled (another element, a pseudo-element of it, or its originating element): it is stacked by the tree order of
   *  the owning elements (CSS Animations 2, "Animation composite order"), above the first `css_index` effects of the element's list and below the others, and among such effects by `css_order`. */
  bool css_foreign;
  /** For classes 1 and 2: the place of the animation in the composite order of the document's animations (SIZE_MAX for none). */
  size_t css_order;
} GTEXT_CSS_Script_Effect;

/** @brief One property of a computed keyframe: a longhand (or custom property) and its computed value on the keyframe's style, serialized. */
typedef struct {
  char * name;                                   ///< The property's name (owned).
  size_t name_length;
  char * value;                                  ///< The computed value serialized (owned).
  size_t value_length;
} GTEXT_CSS_Computed_Keyframe_Property;

/** @brief One keyframe of the keyframes of a CSS animation as KeyframeEffect.getKeyframes() has them (CSS Animations 2, "Processing Keyframes"). */
typedef struct {
  double offset;                                 ///< The offset, 0 to 1 (a CSS animation's keyframes have an offset, which is their computed offset). For a keyframe attached to a named timeline range (`has_range`) the computed offset the timeline gives it, outside 0 to 1 where it is outside the animation's interval, and NaN where there is none (the effect is on the document timeline, or its timeline is not measured).
  char * easing;                                 ///< The keyframe's timing function serialized (the animation's where it declares none) (owned).
  size_t easing_length;
  bool has_range;                                ///< The keyframe is attached to a point of a named timeline range (`entry 20%`), after the keyframes that have an offset, in the order they are written.
  int range_name;                                ///< With `has_range`: a GTEXT_CSS_Anim_Range_Name other than `NONE`.
  double range_percent;                          ///< With `has_range`: the percentage after the name, 0 to 100.
  int composite;                                 ///< A GTEXT_CSS_Anim_Composite, or -1 for `auto` (the keyframe declares none).
  GTEXT_CSS_Computed_Keyframe_Property * properties;   ///< Its properties, with the computed value on the element (owned; in the order of their names).
  size_t property_count;
} GTEXT_CSS_Computed_Keyframe;

/**
 * @struct GTEXT_CSS_Keyframes_Probe
 * @brief A request, in a style computation, for the keyframes of one effect of the element's `animation-name` list as getKeyframes() has them.
 *
 * The keyframes of the named `@keyframes` rule grouped by offset, timing function and composite operation, in the computed order (the specified percentages stably sorted), with the initial and the final
 * keyframe added from the element's computed values where a property lacks one, each property's value computed in the element's own context with the keyframe's declarations (so a `var()`, an `em` and
 * a shorthand are what they are on the element). The effect's time is not needed.
 */
typedef struct GTEXT_CSS_Keyframes_Probe {
  size_t size;                                   ///< `sizeof` this struct. Required.
  size_t index;                                  ///< In: the place of the effect in the element's `animation-name` list.
  const GTEXT_Allocator * allocator;             ///< In: what the result is made with. NULL: the compute context's.
  bool found;                                    ///< Out: the element has an effect at `index` whose `@keyframes` rule exists.
  GTEXT_CSS_Computed_Keyframe * keyframes;       ///< Out: the keyframes (owned: gtext_css_keyframes_probe_free()).
  size_t keyframe_count;
} GTEXT_CSS_Keyframes_Probe;

/** @brief Release what a probe holds; the probe may be asked again. NULL is ignored. */
GTEXT_API void gtext_css_keyframes_probe_free(GTEXT_CSS_Keyframes_Probe * probe);

/**
 * @struct GTEXT_CSS_Style_Animation
 * @brief The animations of an element, sampled at the times the caller gives (css_animation.h).
 *
 * A style computed with it has, for each property that an animation of the element's `animation-name` list targets, the value of the effect stack of Web Animations 1 at the
 * animation's current time, declared in the animation origin of the cascade: it overrides every normal declaration (and nothing important), and the elements that inherit the property,
 * the `var()` that reads an animated custom property and the units that depend on an animated font size all see it. Without it (the field of the options is NULL) the style is the
 * underlying one. The library reads no clock: the time of an animation is the caller's fact, and an animation the caller gives none for is not sampled.
 */
typedef struct {
  size_t size;                                   ///< `sizeof` this struct. Required.
  const GTEXT_CSS_Atrule_Set * keyframes;        ///< The `@keyframes` rules by name (css_atrule_set.h; the last in the highest layer wins). NULL: none, and nothing is sampled.
  void * user;                                   ///< Passed to `current_time`.
  /** The current time of the animation (Web Animations 1: the local time of the effect, in milliseconds) of one effect of the element, or of its pseudo-element (`pseudo`, or NULL
   *  for the element). `*known` false: the caller has no time for it, and the effect is not sampled (the properties its keyframes set are reported: gtext_css_computed_animation_untimed()).
   *  A paused animation's time is the one it holds. Any status but GTEXT_CSS_OK fails the style. NULL: no effect has a time. */
  GTEXT_CSS_Status (*current_time)(void * user, GTEXT_CSS_Element_Handle element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Anim_Effect * effect, double * time_ms,
      bool * known);
  /** The keyframe effects of script animations that target the element or its pseudo-element (`pseudo`, or NULL for the element), in their composite order (the lowest first): they are
   *  stacked above the effects of the element's `animation-name` list ("Animation classes": CSS Animations have a lower composite order than animations of no class). Each effect the callback
   *  gives is *in effect* (its progress is resolved). `*effects` and what it points to are valid until the next call. NULL: there are none. Any status but GTEXT_CSS_OK fails the style. */
  GTEXT_CSS_Status (*script_effects)(void * user, GTEXT_CSS_Element_Handle element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Script_Effect ** effects, size_t * count);
  /** A request for the keyframes of one effect (see GTEXT_CSS_Keyframes_Probe), answered by the sampling of the element's style. NULL: none. */
  GTEXT_CSS_Keyframes_Probe * probe;
  /** The underlying value of a property of the element or its pseudo-element (`pseudo`, or NULL for the element) that an effect animates, in place of the value of the cascade: a longhand by
   *  `property`, or `property` 0 and a custom property by `name`. For a style that stands for another moment's cascade with the animations of this one: the before-change style of CSS Transitions 1
   *  is the style of the previous style change event "with any styles derived from declarative animations ... updated to the current time". `*text` (valid until the callback is called again or
   *  the computation returns) is the value as the declaration `property: <text>` would say it, or NULL for the value of the cascade. Any status but GTEXT_CSS_OK fails the style. NULL: none. */
  GTEXT_CSS_Status (*underlying)(void * user, GTEXT_CSS_Element_Handle element, const GTEXT_CSS_Selector_List * pseudo, GTEXT_CSS_Property_Id property, const char * name, size_t name_length,
      const char ** text, size_t * length);
  /** The progress of an effect whose timeline is a scroll or view timeline or a named one (GTEXT_CSS_Anim_Progress): the length of its attachment range and its current time, in the timeline's
   *  percent; the effect is played over the range. `out->known` false (the default): not sampled. With `out->has_timeline` the timeline that was measured is given too, and the keyframes of the effect
   *  that are attached to named ranges of it (`entry 20%`) are placed on it. NULL: no effect that is not on the document timeline is sampled. */
  GTEXT_CSS_Status (*progress)(void * user, GTEXT_CSS_Element_Handle element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Anim_Effect * effect, GTEXT_CSS_Anim_Progress * out);
  /** The set of `@keyframes` to look the animation names of an element up in, for the tree scope (GTEXT_CSS_Cascade_Entry::context) of the declaration that names them: "the name of @keyframes is a
   *  tree-scoped name" (CSS Shadow Module 1, "Tree-Scoped Names and References"), found in the tree scope's own rules and then in those of the tree its host is in, which the set it answers is linked to
   *  (gtext_css_atrule_set_set_parent()). The set is valid until the style computation returns. A callback that answers NULL says there are no keyframes for the tree scope. No callback: `keyframes` for every tree scope. Appended after the fields above;
   *  a struct whose `size` ends before it has none. */
  const GTEXT_CSS_Atrule_Set * (*keyframes_in)(void * user, uint32_t context);
} GTEXT_CSS_Style_Animation;

/**
 * @struct GTEXT_CSS_Style_Transitions
 * @brief The running transitions of an element, sampled at a time (css_transition.h).
 *
 * A style computed with it has, for each running transition of the set that is undergoing (the time is before its end time), the transition's *current value* declared at the transition
 * origin of the cascade, which is above every other origin, important declarations and animations included ("Transition declarations; Important user agent declarations; ..."), unless a CSS
 * Animation of the element is applying the same property ("Implementations must add this value to the cascade if and only if that property is not currently undergoing a CSS Animation on
 * the same element"). The elements that inherit the property, the `var()` that reads it and the units that depend on it all see it. The library reads no clock.
 */
typedef struct {
  size_t size;                                   ///< `sizeof` this struct. Required.
  const GTEXT_CSS_Transition_Set * set;          ///< The element's (or pseudo-element's) transitions. NULL: none. Not copied; it must outlive the call.
  double time_ms;                                ///< The time the current values are taken at.
} GTEXT_CSS_Style_Transitions;

/** @brief What a style computation may be told. */
typedef struct {
  /** Which attributes the call reads: GTEXT_CSS_STYLE_* bits. gtext_css_style_options_default() has both; a zeroed struct has neither (the entries only). Reading
   *  needs the context's element interface to have `attribute`, and for the presentation attributes `local_name` and `namespace_uri` (GTEXT_CSS_E_UNSUPPORTED
   *  naming the callback otherwise). */
  unsigned sources;
  /** The attribute-only spellings, the table and the base offset of the presentation attributes (css_presentation.h). A zeroed struct has none of the spellings;
   *  gtext_css_style_options_default() has them all. */
  GTEXT_CSS_Presentation_Options presentation;
  /** Where the `style` attribute begins in the caller's document, for its diagnostics. */
  size_t style_attribute_offset;
  /** HTML quirks (css_property.h) for the declarations. */
  bool quirks;
  /** The frozen layer registry that the layers of the entries belong to (css_layer.h), or NULL if no entry has a layer. It must outlive the call. */
  const GTEXT_CSS_Layer_Registry * layers;
  /** The limits of the candidate set (css_cascade.h); zeroed fields are the defaults. */
  GTEXT_CSS_Candidate_Options candidates;
  /** The limits of parsing a declaration list (css_core.h); zeroed fields are the defaults. */
  GTEXT_CSS_Parse_Options parse;
  /** The style rules that apply (css_sheet.h): a frozen index, and the match context to test them with (the caller's snapshot of the tree; not shared between threads). The call
   *  collects the declarations of the rules that match the element, with the keys the cascade defines, before it adds anything else, so the layers of the index's contexts
   *  are the layers of the entries it makes (`layers` serves the entries of `entries` that belong to a context the index has none of). NULL: no style rules. */
  const GTEXT_CSS_Rule_Index * rules;
  /** The match context for `rules`. Required with `rules`; must be made for the element interface of the compute context. */
  GTEXT_CSS_Selector_Match_Context * match;
  /** The pseudo-element the style is of (gtext_css_rules_collect()), or NULL for the element. */
  const GTEXT_CSS_Selector_List * pseudo;
  /** With `pseudo`: the flow of its originating element, which says which button of a scroll container `::scroll-button(up)` is (gtext_css_selector_match_in_flow(); gtext_css_computed_flow()
   *  of the originating element's style). NULL: `horizontal-tb`, `ltr`. Not copied. */
  const GTEXT_CSS_Flow * pseudo_flow;
  /** Rules under `@starting-style` take part in the cascade (css_sheet.h, GTEXT_CSS_Rules_Collect_Options): compute the style once without and once with, as Transitions 2 defines the starting style. */
  bool starting_style;
  /** The context of the container queries of the call: the cache that keeps a pass over the elements of a tree linear (css_container.h); make a new one when the tree changes. NULL: one for this call. */
  GTEXT_CSS_Condition_Call * container_call;
  /** The animations to sample (GTEXT_CSS_Style_Animation), or NULL: the style is the one without animations. Not copied; it must outlive the call. */
  const GTEXT_CSS_Style_Animation * animation;
  /** The transitions to sample (GTEXT_CSS_Style_Transitions), or NULL: the style is the one without transitions (the *after-change style* of CSS Transitions 1). Not copied. */
  const GTEXT_CSS_Style_Transitions * transitions;
  /** `pseudo` is a highlight pseudo-element (`::selection`, `::target-text`, `::search-text`, `::spelling-error`, `::grammar-error`, `::highlight()`) and the style is made by the rules of
   *  CSS Pseudo-Elements 4, "Cascading and Per-Element Highlight Styles": a property the pseudo-element supports that the cascade gives no value, or `inherit` or `unset`, takes the value of the
   *  same pseudo-element of the parent element (`highlight_parent`) whether or not the property is inherited, and where there is no parent element (`highlight_parent` NULL) its initial
   *  value, `color` the keyword `currentcolor`, which stands for the color of the originating element wherever it is used. A `color` that holds `currentcolor` inside a function (`color-mix(in oklab, teal, currentcolor)`, a
   *  relative color, `light-dark()`) is inherited as it was specified and computed again for each element that inherits it, so that it reads that element's own color ("inherited down the highlight
   *  chain unresolved"); the style that has such a color keeps the specified form for the highlights below it. `parent_style` stays the style of the originating element: the rest of the style is inherited
   *  from it and the units that need a font are resolved against it. */
  bool highlight;
  /** With `highlight`: the style of the same highlight pseudo-element of the parent element, or NULL for the root element. It must come from the same context. */
  const GTEXT_CSS_Computed_Style * highlight_parent;
  /** The text the call reads as the element's `style` attribute in place of the attribute (GTEXT_CSS_STYLE_STYLE_ATTRIBUTE still has to be set), or NULL for the attribute itself. It is
   *  for a caller that holds the declaration the attribute stands for in a form that keeps more than the attribute's text does (CSSOM writes a number into the attribute with at most six
   *  decimals; the declaration object keeps the number): the text is the same declarations, written with every digit. The declarations' offsets, for the diagnostics, are of this text.
   *  Not copied; it must outlive the call. Appended after the fields above. */
  const char * style_attribute_text;
  /** The length of `style_attribute_text`. */
  size_t style_attribute_text_length;
  /** The context (GTEXT_CSS_Cascade_Entry::context) of the tree scope the element is in, when the caller knows it and the style rules (`rules`) do not: a shadow tree that has no sheet of its own
   *  is not in the rule index, and its elements are still in it. 0 (the default) is the document's, and then the index is asked about the element's tree scope. It decides which tree an
   *  element's `style` attribute belongs to, for the names it refers to (`@function`), and what a tree-counting function in a declaration of an outer tree is (1: the outer tree sees no siblings
   *  of an element of the inner one). Appended after the fields above. */
  uint32_t tree_context;
} GTEXT_CSS_Style_Options;

/** @brief The defaults, spelled out: both attribute sources, every attribute-only spelling, no quirks. */
GTEXT_API GTEXT_CSS_Style_Options gtext_css_style_options_default(void);

/**
 * @brief Compute the style of one element.
 * @param context The context (css_computed.h). Not NULL.
 * @param element The element, as the context's element interface knows it (also passed to the environment's callbacks that take one). NULL is allowed only
 *   when the options read no attribute.
 * @param parent_style The computed style of the inheritance parent, or NULL for the root of inheritance. It must come from the same context.
 * @param entries More declaration lists, or NULL with a count of 0.
 * @param count Their number.
 * @param options NULL for gtext_css_style_options_default().
 * @param out Receives the style (one owner; release it with gtext_css_computed_free()); written only on success. Not NULL.
 * @param result NULL, or filled (css_computed.h): on a failure `status`, `message`, `property` and `name` say what and `detail` which rule was broken.
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID (a NULL argument, a parent of another context, an entry the candidate set refuses, the result says which);
 *   GTEXT_CSS_E_UNSUPPORTED (a callback was needed and absent, or a declared property cannot be computed; `name` says which); GTEXT_CSS_E_OOM and the limits
 *   (GTEXT_CSS_E_LIMIT_CANDIDATES, _DECLARATIONS, _LIST, the parse limits, the limits of substitution).
 */
GTEXT_API GTEXT_CSS_Status gtext_css_style_compute(const GTEXT_CSS_Compute_Context * context, GTEXT_CSS_Element_Handle element,
    const GTEXT_CSS_Computed_Style * parent_style, const GTEXT_CSS_Style_Entry * entries, size_t count, const GTEXT_CSS_Style_Options * options,
    GTEXT_CSS_Computed_Style ** out, GTEXT_CSS_Compute_Result * result);

/**
 * @brief The specified value of a property: the cascade's winner for it, with its provenance.
 * "The cascaded value" of Cascade 5 (for a logical property, the winner of its slot). A property no declaration won has none: its computed value is inherited
 * or initial. A style made by gtext_css_compute_style() from a block has no cascade and no specified values.
 * @param style The style. Not NULL.
 * @param property A property of the registry.
 * @param entry Receives the winner (css_cascade.h), valid for the life of the style; NULL if you only want to know.
 * @return true if a declaration won.
 */
GTEXT_API bool gtext_css_computed_specified(const GTEXT_CSS_Computed_Style * style, GTEXT_CSS_Property_Id property, GTEXT_CSS_Cascade_Entry * entry);

/** @brief gtext_css_computed_specified() for a custom property, by name (case-sensitive). */
GTEXT_API bool gtext_css_computed_specified_custom(const GTEXT_CSS_Computed_Style * style, const char * name, size_t length, GTEXT_CSS_Cascade_Entry * entry);

/**
 * @brief Whether an animation of the element targets the property but was not sampled for lack of a time (GTEXT_CSS_Style_Animation::current_time did not give one): its value in this
 *   style is the underlying one.
 */
GTEXT_API bool gtext_css_computed_animation_untimed(const GTEXT_CSS_Computed_Style * style, GTEXT_CSS_Property_Id property);

/** @brief gtext_css_computed_animation_untimed() for a custom property, by name (case-sensitive). */
GTEXT_API bool gtext_css_computed_animation_untimed_custom(const GTEXT_CSS_Computed_Style * style, const char * name, size_t length);

/** @brief The cascade's result for the style (the winners, and with them every declaration the style was made of); NULL for a style made from a block. Valid for the life of the style. */
GTEXT_API const GTEXT_CSS_Cascaded * gtext_css_computed_cascaded(const GTEXT_CSS_Computed_Style * style);

/** @brief What was dropped. */
typedef enum {
  GTEXT_CSS_STYLE_DIAG_UNKNOWN_PROPERTY = 0, ///< A declaration's property is not in the registry (or an attribute's row names one that is not).
  GTEXT_CSS_STYLE_DIAG_INVALID_VALUE,        ///< The value is not one of the property.
  GTEXT_CSS_STYLE_DIAG_UNJUDGEABLE           ///< The library cannot judge the property's value (GTEXT_CSS_E_UNSUPPORTED), so nothing was added.
} GTEXT_CSS_Style_Diagnostic_Kind;

/** @brief Where a dropped declaration was. */
typedef enum {
  GTEXT_CSS_STYLE_SOURCE_STYLE_ATTRIBUTE = 0, ///< The `style` attribute.
  GTEXT_CSS_STYLE_SOURCE_PRESENTATION,        ///< A presentation attribute.
  GTEXT_CSS_STYLE_SOURCE_ENTRY                ///< An entry the caller gave.
} GTEXT_CSS_Style_Source;

/** @brief A declaration or attribute that was dropped. */
typedef struct {
  GTEXT_CSS_Style_Diagnostic_Kind kind; ///< Why.
  GTEXT_CSS_Style_Source source;        ///< Where from.
  size_t entry;                         ///< SOURCE_ENTRY: the index of the entry.
  GTEXT_CSS_String name;                ///< The property (a declaration) or the attribute (a presentation attribute) as written; owned by the style.
  size_t offset;                        ///< The byte where it was, in the attribute or the entry's text, plus the base offset of that source.
  size_t length;                        ///< How many bytes the declaration covers (0 for a place: a presentation attribute's).
  size_t line;                          ///< 1-based line of `offset` in the declaration list; 0 for a presentation attribute.
  size_t column;                        ///< Its column in UTF-16 code units, 1-based; 0 for a presentation attribute.
} GTEXT_CSS_Style_Diagnostic;

/** @brief How many declarations and attributes were dropped (all of them, though the style keeps only the first 1,024, or the first `candidates.max_diagnostics` of the options). NULL is 0. */
GTEXT_API size_t gtext_css_computed_diagnostic_total(const GTEXT_CSS_Computed_Style * style);

/** @brief The `index`th kept diagnostic, in the order of the drops (presentation attributes, the `style` attribute, then the entries); false past the end. */
GTEXT_API bool gtext_css_computed_diagnostic(const GTEXT_CSS_Computed_Style * style, size_t index, GTEXT_CSS_Style_Diagnostic * out);

/**
 * @brief A shorthand written from the computed values of its longhands: what CSSOM's `getComputedStyle(element).getPropertyValue(shorthand)` answers.
 *
 * Every longhand under the shorthand (the properties it resets included, nested shorthands expanded) is read from the style, written as its computed
 * value, and put in a declaration block, which writes the shorthand by the rules of gtext_css_block_shorthand_value(): the shortest text that reads
 * back to the same longhands, a value omitted where it is the initial one, and the empty text where the longhands do not form a value of the
 * shorthand (the layers of a longhand differ in number from the others', or a keyword of one forbids a value of another).
 * Colors are written as the style holds them; a caller that wants `rgb()` for a resolved color converts the text.
 *
 * @param style The style. Not NULL.
 * @param shorthand A shorthand of the style's registry (an alias is followed).
 * @param out Receives the text in a new buffer, NUL-terminated; release it with gtext_css_serialize_buffer_free() with NULL options. The empty string where
 *   no text exists. Written only on success. Not NULL.
 * @param out_length Receives its length. Not NULL.
 * @param result NULL, or filled: for GTEXT_CSS_E_UNSUPPORTED its `name` is the longhand the engine cannot compute.
 * @return GTEXT_CSS_OK; GTEXT_CSS_E_INVALID (a NULL argument, or a property that is not a shorthand); GTEXT_CSS_E_UNSUPPORTED (a longhand the engine cannot compute, or a
 *   shorthand with no rule for writing it); GTEXT_CSS_E_OOM; GTEXT_CSS_E_LIMIT_OUTPUT.
 */
GTEXT_API GTEXT_CSS_Status gtext_css_computed_shorthand_text(const GTEXT_CSS_Computed_Style * style, GTEXT_CSS_Property_Id shorthand, char ** out,
    size_t * out_length, GTEXT_CSS_Compute_Result * result);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GTEXT_CSS_CSS_STYLE_H
