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
 * Scroll and view progress timelines over host-supplied geometry (Scroll-driven Animations 1). Each function names the section it follows.
 */

#include <ghoti.io/text/animation/timeline.h>

#include <stdint.h>

static const GTEXT_Anim_Time UNRESOLVED = {false, 0.0};

/* A number that is neither an infinity nor a NaN: geometry the host measured is finite, and a value that is not is no geometry at all. */
static bool finite(double x) {
  return x == x && x > -1.7976931348623157e308 && x < 1.7976931348623157e308;
}

static bool scroll_active(const GTEXT_Anim_Scroll_Geometry * g) {
  return g && g->scrollable && finite(g->scroll_offset) && finite(g->scrollable_size) && finite(g->container_size);
}

/* The distance the scroll container can scroll along the axis: "scrollable overflow size - scroll container size". */
static double scroll_range(const GTEXT_Anim_Scroll_Geometry * g) {
  return g->scrollable_size - g->container_size;
}

/* "Calculating Progress for a Scroll Progress Timeline". */
GTEXT_Anim_Time gtext_anim_scroll_timeline_time(const GTEXT_Anim_Scroll_Geometry * g) {
  if (!scroll_active(g)) {
    return UNRESOLVED;
  }
  const double range = scroll_range(g);
  if (!(range > 0.0)) {
    /* "If the 0% position and 100% position coincide (i.e. the denominator ... is zero), the timeline is inactive"; a container whose content is smaller than it has no scrollable overflow */
    return UNRESOLVED;
  }
  GTEXT_Anim_Time t = {true, g->scroll_offset / range * 100.0};
  return t;
}

static bool view_active(const GTEXT_Anim_View_Geometry * g) {
  return g && g->has_subject && scroll_active(&g->scroller) && finite(g->subject_start) && finite(g->subject_size) && finite(g->inset_start) && finite(g->inset_end) &&
         scroll_range(&g->scroller) > 0.0;
}

/* "View Progress Timeline Ranges". The distances are the offsets of the scrollport's start edge. The box is at `s - p` in the scrollport, the visibility range is `[a, c - b]` of it (c the scroller's size, a and b the
 * insets): a start edge coincides with the end of the range at `s - p = c - b`, with its start at `s - p = a`, and the end border edge at `s + z - p` the same way. */
bool gtext_anim_view_range(const GTEXT_Anim_View_Geometry * g, GTEXT_Anim_Range_Name name, double * out_start, double * out_end) {
  if (!view_active(g)) {
    return false;
  }
  const double s = g->subject_start, z = g->subject_size, c = g->scroller.container_size, a = g->inset_start, b = g->inset_end;
  const double cover_start = s - c + b;   /* the latest position at which the start border edge meets the end edge of the range */
  const double cover_end = s + z - a;     /* the earliest position at which the end border edge meets its start edge */
  const double start_at_start = s - a;    /* the start edges coincide */
  const double end_at_end = s + z - c + b;/* the end edges coincide */
  const double contain_start = start_at_start < end_at_end ? start_at_start : end_at_end;
  const double contain_end = start_at_start < end_at_end ? end_at_end : start_at_start;
  double lo, hi;
  switch (name) {
  case GTEXT_ANIM_RANGE_ENTIRE:
  case GTEXT_ANIM_RANGE_COVER: lo = cover_start; hi = cover_end; break;
  case GTEXT_ANIM_RANGE_CONTAIN: lo = contain_start; hi = contain_end; break;
  case GTEXT_ANIM_RANGE_ENTRY: lo = cover_start; hi = contain_start; break;
  case GTEXT_ANIM_RANGE_EXIT: lo = contain_end; hi = cover_end; break;
  case GTEXT_ANIM_RANGE_ENTRY_CROSSING: lo = cover_start; hi = end_at_end; break;
  case GTEXT_ANIM_RANGE_EXIT_CROSSING: lo = start_at_start; hi = cover_end; break;
  default: return false;
  }
  if (out_start) {
    *out_start = lo;
  }
  if (out_end) {
    *out_end = hi;
  }
  return true;
}

/* "Calculating Progress for a View Progress Timeline". */
GTEXT_Anim_Time gtext_anim_view_timeline_time(const GTEXT_Anim_View_Geometry * g) {
  double lo, hi;
  if (!gtext_anim_view_range(g, GTEXT_ANIM_RANGE_COVER, &lo, &hi) || !(hi != lo)) {
    return UNRESOLVED;
  }
  GTEXT_Anim_Time t = {true, (g->scroller.scroll_offset - lo) / (hi - lo) * 100.0};
  return t;
}

GTEXT_Anim_Time gtext_anim_timeline_time(const GTEXT_Anim_Timeline * tl) {
  if (!tl) {
    return UNRESOLVED;
  }
  return tl->kind == GTEXT_ANIM_TIMELINE_VIEW ? gtext_anim_view_timeline_time(&tl->geometry) : gtext_anim_scroll_timeline_time(&tl->geometry.scroller);
}

bool gtext_anim_timeline_range(const GTEXT_Anim_Timeline * tl, GTEXT_Anim_Range_Name name, double * out_start, double * out_end) {
  if (!tl) {
    return false;
  }
  if (tl->kind == GTEXT_ANIM_TIMELINE_VIEW) {
    return gtext_anim_view_range(&tl->geometry, name, out_start, out_end);
  }
  if (name != GTEXT_ANIM_RANGE_ENTIRE || !scroll_active(&tl->geometry.scroller) || !(scroll_range(&tl->geometry.scroller) > 0.0)) {
    return false;
  }
  if (out_start) {
    *out_start = 0.0;
  }
  if (out_end) {
    *out_end = scroll_range(&tl->geometry.scroller);
  }
  return true;
}

bool gtext_anim_timeline_range_percent(const GTEXT_Anim_Timeline * tl, const GTEXT_Anim_Range_Offset * offset, bool is_end, double * out) {
  double t0, t1;
  if (!out || !gtext_anim_timeline_range(tl, GTEXT_ANIM_RANGE_ENTIRE, &t0, &t1) || !(t1 != t0)) {
    return false;
  }
  double pct;
  if (!offset || offset->normal) {
    pct = is_end ? 100.0 : 0.0;
  }
  else {
    double lo = t0, hi = t1;
    if (offset->name != GTEXT_ANIM_RANGE_ENTIRE && !gtext_anim_timeline_range(tl, offset->name, &lo, &hi)) {
      pct = is_end ? 100.0 : 0.0;   /* a range the timeline does not have */
      *out = pct;
      return true;
    }
    /* the position is `percent` of the named range from its start, and `length` px further; the timeline's own percentage of it */
    const double position = lo + (hi - lo) * offset->percent / 100.0 + offset->length;
    pct = (position - t0) / (t1 - t0) * 100.0;
  }
  *out = pct;
  return true;
}

bool gtext_anim_timeline_attachment_range(const GTEXT_Anim_Timeline * tl, const GTEXT_Anim_Range_Offset * start, const GTEXT_Anim_Range_Offset * end, double * out_start, double * out_end) {
  double s, e;
  if (!gtext_anim_timeline_range_percent(tl, start, false, &s) || !gtext_anim_timeline_range_percent(tl, end, true, &e)) {
    return false;
  }
  if (e < s) {
    e = s;
  }
  if (out_start) {
    *out_start = s;
  }
  if (out_end) {
    *out_end = e;
  }
  return true;
}

bool gtext_anim_timeline_place_keyframe(const GTEXT_Anim_Timeline * tl, double attach_start, double attach_end, GTEXT_Anim_Range_Name name, double percent, double * offset) {
  if (!tl || !offset || !(attach_end > attach_start)) {
    return false;
  }
  double a, b, p;
  const GTEXT_Anim_Range_Offset o = {false, name, percent, 0.0};
  if (!gtext_anim_timeline_range(tl, o.name, &a, &b) || !gtext_anim_timeline_range_percent(tl, &o, false, &p)) {
    return false;
  }
  const double v = (p - attach_start) / (attach_end - attach_start);
  if (!(v - v == 0.0)) {
    return false;
  }
  *offset = v;
  return true;
}

/* "Named Timeline Scoping and Lookup": the target timeline. */
const void * gtext_anim_timeline_lookup(const GTEXT_Anim_Scope_Host * h, const void * element, const char * name, size_t length) {
  if (!h || !h->parent || !h->defines || !h->scopes || !h->last_defined_below || !element || !name) {
    return NULL;
  }
  const void * e = element;
  /* the specification's recursion on the parent is a loop: an element that defines the name is the answer; one that scopes it, or the document element, ends the lookup among its descendants; any
   * other asks its parent. The depth of a flat tree is the host's; a tree that is its own ancestor is a defect of the host, not looped on forever. */
  for (size_t guard = 0; e && guard < ((size_t)1 << 24); guard++) {
    if (h->defines(h->host, e, name, length)) {
      return e;
    }
    const void * parent = h->parent(h->host, e);
    if (!parent || h->scopes(h->host, e, name, length)) {
      return h->last_defined_below(h->host, e, name, length);
    }
    e = parent;
  }
  return NULL;
}
