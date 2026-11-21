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
 * @file timeline.h
 * @brief Scroll progress timelines and view progress timelines as values over geometry the host supplies, the named timeline ranges, the attachment range of an animation, and the lookup of a named timeline.
 *
 * Normative text: Scroll-driven Animations 1 ("Scroll Progress Timelines", "Calculating Progress for a Scroll Progress Timeline", "View Progress Timelines", "View Progress Timeline Ranges", "Calculating
 * Progress for a View Progress Timeline", "Named Timeline Scoping and Lookup", "Frame Calculation Details", Appendix A "Timeline Ranges" and Appendix B "Timeline Name Scope"), and Web Animations 2 ("Timelines": the
 * duration of a timeline, "progress-based timeline"), as pinned in tools/css/DRAFTS_SHA256.
 *
 * **The model has no layout.** A scroll container's scroll offset, its scrollable overflow size and its size, and the border box of a subject along the axis, are numbers of CSS pixels the host measures and
 * gives (GTEXT_Anim_Scroll_Geometry, GTEXT_Anim_View_Geometry); the writing mode, the scroll origin, the direction of the axis, the nearest ancestor that is a scroll container in the axis and what `auto`
 * resolves to for a `view-timeline-inset` (the `scroll-padding` of the container) are the host's: every distance here is measured **along the axis from the scroll origin** in the direction in which the scroll
 * offset grows, so that `right-to-left` and `vertical-rl` need nothing of this header. A timeline is a plain value (no allocation): the host updates its geometry once for each frame, which is "stale
 * timelines ... update their current time" of "Frame Calculation Details" (an animation sees the new time at the host's next call of the animation procedures, which pass this time as `now`).
 *
 * **Times.** The current time of a progress-based timeline is a percentage (a number from 0 to 100 for a scroll position within the range; a view timeline's value goes outside that range before and after the
 * subject is in view: "ISSUE: Add a note about whether currentTime can be negative or > 100%" in the draft; both browsers write it unclamped) and its duration is 100 (percent). The model writes these as
 * GTEXT_Anim_Time whose `ms` is the percentage: the unit is the timeline's, and every procedure of the Animation is a procedure over numbers.
 */

#ifndef GHOTI_IO_GTEXT_ANIMATION_TIMELINE_H
#define GHOTI_IO_GTEXT_ANIMATION_TIMELINE_H

#include <ghoti.io/text/animation/timing.h>
#include <ghoti.io/text/macros.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief `ScrollAxis`: the axis a scroll or view timeline measures (`<axis>` of `scroll()`, `scroll-timeline-axis`, `view-timeline-axis`). */
typedef enum {
  GTEXT_ANIM_AXIS_BLOCK = 0,
  GTEXT_ANIM_AXIS_INLINE,
  GTEXT_ANIM_AXIS_X,
  GTEXT_ANIM_AXIS_Y
} GTEXT_Anim_Axis;

/** @brief `<scroller>` of `scroll()`: which scroll container a timeline made by `animation-timeline: scroll()` measures. The host finds the container; this is what it is asked to find. */
typedef enum {
  GTEXT_ANIM_SCROLLER_NEAREST = 0,
  GTEXT_ANIM_SCROLLER_ROOT,
  GTEXT_ANIM_SCROLLER_SELF
} GTEXT_Anim_Scroller;

/** @brief The kind of a progress-based timeline. */
typedef enum {
  GTEXT_ANIM_TIMELINE_SCROLL = 1,   ///< A scroll progress timeline.
  GTEXT_ANIM_TIMELINE_VIEW          ///< A view progress timeline.
} GTEXT_Anim_Progress_Kind;

/** @brief `<timeline-range-name>` and, as `ENTIRE`, "no name": the whole timeline. A scroll timeline has `ENTIRE` only; a view timeline has all of them ("View Progress Timeline Ranges"). */
typedef enum {
  GTEXT_ANIM_RANGE_ENTIRE = 0,
  GTEXT_ANIM_RANGE_COVER,
  GTEXT_ANIM_RANGE_CONTAIN,
  GTEXT_ANIM_RANGE_ENTRY,
  GTEXT_ANIM_RANGE_EXIT,
  GTEXT_ANIM_RANGE_ENTRY_CROSSING,
  GTEXT_ANIM_RANGE_EXIT_CROSSING
} GTEXT_Anim_Range_Name;

/**
 * @struct GTEXT_Anim_Scroll_Geometry
 * @brief What a scroll progress timeline reads of its scroll container along its axis, in CSS pixels, measured from the scroll origin.
 */
typedef struct {
  bool scrollable;          ///< The source has a principal box that is a scroll container in the timeline's axis ("If the source ... does not exist or is not a scroll container in the timeline's axis ... inactive").
  double scroll_offset;     ///< The scroll offset: the distance of the scrollport's start edge from the start of the scrollable overflow area (0 at the scroll origin).
  double scrollable_size;   ///< The size of the scrollable overflow area along the axis.
  double container_size;    ///< The size of the scroll container's scrollport along the axis ("scroll container size").
} GTEXT_Anim_Scroll_Geometry;

/**
 * @struct GTEXT_Anim_View_Geometry
 * @brief What a view progress timeline reads: the geometry of the nearest scroll container along the axis, and the subject's border box along it.
 */
typedef struct {
  GTEXT_Anim_Scroll_Geometry scroller;
  bool has_subject;         ///< The subject has a principal box ("an element whose principal box does not exist ... inactive").
  double subject_start;     ///< The distance of the start border edge of the subject's principal box from the start of the scrollable overflow area, so that the box shows at `subject_start - scroll_offset` in the scrollport. Transforms are ignored; relative and absolute positioning are accounted for.
  double subject_size;      ///< The size of the box along the axis.
  double inset_start;       ///< The start inset of the view progress visibility range, resolved (px; negative is an outset): a `view-timeline-inset` length-percentage against the scrollport, `auto` as the container's `scroll-padding`.
  double inset_end;         ///< The end inset.
} GTEXT_Anim_View_Geometry;

/**
 * @struct GTEXT_Anim_Timeline
 * @brief A scroll or view progress timeline as a value. Copy it freely; there is nothing to release.
 *
 * For a scroll timeline only `geometry.scroller` is read.
 */
typedef struct {
  GTEXT_Anim_Progress_Kind kind;
  GTEXT_Anim_Axis axis;
  GTEXT_Anim_View_Geometry geometry;
} GTEXT_Anim_Timeline;

/**
 * @struct GTEXT_Anim_Range_Offset
 * @brief One end of an attachment range: a value of `animation-range-start` or `animation-range-end`, or a named range keyframe selector.
 *
 * `normal` is the start (or the end) of the timeline. Otherwise the position is `name` (`ENTIRE` for none: the whole timeline) plus `percent` of that range plus `length` pixels. A `<length-percentage>` of
 * the property is `percent` and `length` (a `calc()` of both is both), and "If the <length-percentage> is omitted, it defaults to 0%" (the start) or "100%" (the end) is the caller's: it writes the default
 * it means.
 */
typedef struct {
  bool normal;
  GTEXT_Anim_Range_Name name;
  double percent;
  double length;
} GTEXT_Anim_Range_Offset;

/** @brief "Calculating Progress for a Scroll Progress Timeline": `scroll offset / (scrollable overflow size - scroll container size)` as a percentage, unresolved when the timeline is inactive (not scrollable, or the 0% and 100% positions coincide). */
GTEXT_API GTEXT_Anim_Time gtext_anim_scroll_timeline_time(const GTEXT_Anim_Scroll_Geometry * geometry);

/**
 * @brief The scroll offsets of a named range of a view timeline: where "0% progress" and "100% progress" of the range are, in px from the scroll origin ("View Progress Timeline Ranges").
 *
 * `cover`: from the latest position at which the start border edge of the box meets the end edge of the visibility range to the earliest position at which the end border edge meets its start edge. `contain`:
 * from the earliest position at which either the two start edges or the two end edges coincide to the latest. `entry`: cover 0% to contain 0%. `exit`: contain 100% to cover 100%. `entry-crossing`: cover 0% to the
 * earliest position at which the end border edge meets the end edge. `exit-crossing`: the latest position at which the start edges coincide to cover 100%. `ENTIRE` is the range of the timeline itself (`cover`).
 * @param out_start Receives the offset of 0%. @param out_end Receives the offset of 100%. Either may be NULL.
 * @return false when the timeline is inactive (no subject, or the container does not scroll) or a name is not one a view timeline has.
 */
GTEXT_API bool gtext_anim_view_range(const GTEXT_Anim_View_Geometry * geometry, GTEXT_Anim_Range_Name name, double * out_start, double * out_end);

/** @brief "Calculating Progress for a View Progress Timeline": `(scroll offset - cover start) / (cover end - cover start)` as a percentage; unresolved when inactive or when the 0% and 100% positions coincide. */
GTEXT_API GTEXT_Anim_Time gtext_anim_view_timeline_time(const GTEXT_Anim_View_Geometry * geometry);

/** @brief The current time of a scroll or view timeline: `timeline->kind` says which of the two functions above. Unresolved for an inactive timeline; NULL is unresolved. */
GTEXT_API GTEXT_Anim_Time gtext_anim_timeline_time(const GTEXT_Anim_Timeline * timeline);

/**
 * @brief The range `name` of a timeline as scroll offsets in px: for a scroll timeline `ENTIRE` is `0` to `scrollable overflow size - scroll container size`; for a view timeline see gtext_anim_view_range().
 * @return false for an inactive timeline, or a name the timeline does not have (any name but `ENTIRE` on a scroll timeline).
 */
GTEXT_API bool gtext_anim_timeline_range(const GTEXT_Anim_Timeline * timeline, GTEXT_Anim_Range_Name name, double * out_start, double * out_end);

/**
 * @brief Where an attachment range offset is on the timeline, as the percentage of the timeline's own range (the unit of the timeline's current time): for a scroll timeline the scroll offset `p` is `p / (scrollable
 * size - container size)`, for a view timeline `(p - cover start) / (cover end - cover start)`.
 *
 * `normal` is `0` for a start and `100` for an end. A named range that the timeline does not have is read as `normal` (Scroll-driven Animations 1: "If the timeline does not have a corresponding named timeline
 * range, then any keyframes attached to points on that named timeline range are ignored" says it for keyframes; for the attachment range both browsers do the same).
 * @param is_end Whether it is the end of the range (`normal` is the end of the timeline). @param out Receives the percentage. Written only on success.
 * @return false when the timeline is inactive.
 */
GTEXT_API bool gtext_anim_timeline_range_percent(const GTEXT_Anim_Timeline * timeline, const GTEXT_Anim_Range_Offset * offset, bool is_end, double * out);

/**
 * @brief "Calculating an auto-aligned start time": where the start and the end of an attachment range are on the timeline, in percent, for `animation-range-start` and `animation-range-end` (NULL is `normal`).
 *
 * An inactive timeline gives false. A range whose end is not after its start (`animation-range: 80% 20%`) is a range of zero length at its start.
 */
GTEXT_API bool gtext_anim_timeline_attachment_range(const GTEXT_Anim_Timeline * timeline, const GTEXT_Anim_Range_Offset * start, const GTEXT_Anim_Range_Offset * end, double * out_start, double * out_end);

/**
 * @brief "Named Timeline Range Keyframe Selectors": where a keyframe attached to a point of a named range is, as an offset of the animation, that is, in its attachment range (the range is the animation's 0% and
 * 100%; a point before it has an offset below 0 and one after it above 1).
 *
 * @param attach_start,attach_end The attachment range in the percent of the timeline (gtext_anim_timeline_attachment_range()). @param name A named range other than the whole timeline. @param percent The percentage of it, 0 to 100.
 * @param offset Receives the offset. Written only on success.
 * @return false when the timeline has no such range (a scroll timeline has the whole timeline only, and an inactive timeline none: "any keyframes attached to points on that named timeline range are ignored"), or the
 * attachment range has no length.
 */
GTEXT_API bool gtext_anim_timeline_place_keyframe(const GTEXT_Anim_Timeline * timeline, double attach_start, double attach_end, GTEXT_Anim_Range_Name name, double percent, double * offset);

/**
 * @brief The host a named timeline is looked up in: the flat tree and the timelines its elements define ("Named Timeline Scoping and Lookup", "Declaring a Named Timeline's Scope: the timeline-scope property").
 *
 * Elements are the host's handles. The callbacks answer for one element and one name (a dashed ident, as bytes).
 */
typedef struct {
  void * host;
  /** The element's parent in the flat tree, or NULL for the document element (and for an element that has none). */
  const void * (*parent)(void * host, const void * element);
  /** Whether the element defines a timeline matching the name (`scroll-timeline-name` or `view-timeline-name`; the later name of a list wins and a scroll timeline wins over a view timeline: the host's). */
  bool (*defines)(void * host, const void * element, const char * name, size_t length);
  /** Whether the element scopes the name (`timeline-scope` is `all` or lists it). */
  bool (*scopes)(void * host, const void * element, const char * name, size_t length);
  /** The last element that defines a timeline matching the name among the element's flat tree descendants in flat tree order, or NULL. */
  const void * (*last_defined_below)(void * host, const void * element, const char * name, size_t length);
} GTEXT_Anim_Scope_Host;

/**
 * @brief The *target timeline* of an element referencing a name: the timeline it defines itself, else, if it scopes the name or is the document element, the last one defined among its descendants, else
 * the target timeline of its parent.
 * @return The element that defines the timeline, or NULL for an inactive timeline (none is defined where the lookup ends). A NULL `host` or `element` is NULL.
 */
GTEXT_API const void * gtext_anim_timeline_lookup(const GTEXT_Anim_Scope_Host * host, const void * element, const char * name, size_t length);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GTEXT_ANIMATION_TIMELINE_H
