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
 * The `CSSAnimation` of an effect whose `animation-timeline` is `scroll()`, `view()`, a name or `none` (animation/css_animations.h, world.h), against Scroll-driven Animations 1 ("Animation Events",
 * "Frame Calculation Details", "Named Timeline Scoping and Lookup") and Web Animations 2 ("Setting the timeline of an animation", "Calculating an auto-aligned start time"), CSS Animations 2 ("The
 * animation-play-state property", "Event dispatch"). The numbers are those of tests/test-anim-timeline.cpp, where Chromium 156 answered them: a scroller of 100 px over 500 px of content, a subject of
 * 50 px at 200 px.
 */

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>

#include <gtest/gtest.h>

#include "cssom_computed_test_support.h"

#include <ghoti.io/text/animation/animation.h>
#include <ghoti.io/text/animation/world.h>

using namespace cc;

namespace {

/// A page, a tracker and a world over its document, and a host that measures timelines: the scroll timeline of `scroll()`, the view timeline of `view()`, and the named ones, each by the key the host knows it by.
struct Pw {
  GTEXT_CSSOM_Layout_Interface iface{};
  GTEXT_CSSOM_Transition_Tracker * tracker = nullptr;
  GTEXT_Anim_World * world = nullptr;
  Cs m;
  std::map<std::string, GTEXT_Anim_Timeline> timelines;   ///< What the host has measured, by key (`scroll`, `view`, or the dashed name).
  size_t measures = 0;                                    ///< How many times the library asked.
  bool fail_measure = false;
  uint64_t progress_version = 0;
  /// `alloc` is what the tracker and the world allocate with, `doc_alloc` the document (and so its styles).
  explicit Pw(const std::string & html, const GTEXT_Allocator * alloc = nullptr, const GTEXT_Allocator * doc_alloc = nullptr)
      : m(html, [this](GTEXT_CSSOM_Config & c) {
          iface.size = sizeof iface;
          iface.user = this;
          iface.transitions = &Pw::sets;
          iface.transition_version = &Pw::ver;
          iface.animation_time = &Pw::time;
          iface.timeline_version = &Pw::ver;
          iface.animation_progress = &Pw::progress;
          c.layout = &iface;
        }, doc_alloc) {
    EXPECT_EQ(gtext_cssom_transition_tracker_new(m.doc->d, alloc, &tracker), GTEXT_CSS_OK);
    EXPECT_EQ(gtext_anim_world_new(m.doc->d, tracker, alloc, &world), GTEXT_ANIM_OK);
  }
  /// A new tracker and a new world over the same document, made with `alloc` (the document and what the host measured are as they were): a sweep over the allocations of the library does not need a new page for each.
  void restart(const GTEXT_Allocator * alloc) {
    gtext_anim_world_free(world);
    gtext_cssom_transition_tracker_free(tracker);
    world = nullptr;
    tracker = nullptr;
    EXPECT_EQ(gtext_cssom_transition_tracker_new(m.doc->d, alloc, &tracker), GTEXT_CSS_OK);
    EXPECT_EQ(gtext_anim_world_new(m.doc->d, tracker, alloc, &world), GTEXT_ANIM_OK);
  }
  Pw(const Pw &) = delete;
  Pw & operator=(const Pw &) = delete;
  ~Pw() {
    gtext_anim_world_free(world);
    gtext_cssom_transition_tracker_free(tracker);
  }
  static GTEXT_CSS_Status sets(void * user, const void * element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Transition_Set ** set, double * ms) {
    return gtext_cssom_transition_tracker_lookup(static_cast<Pw *>(user)->tracker, element, pseudo, set, ms);
  }
  static GTEXT_CSS_Status time(void * user, const void * element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Anim_Effect * effect, double * ms, bool * known) {
    return gtext_cssom_transition_tracker_animation_time(static_cast<Pw *>(user)->tracker, element, pseudo, effect, ms, known);
  }
  static uint64_t ver(void * user) {
    Pw * self = static_cast<Pw *>(user);
    return gtext_cssom_transition_tracker_version(self->tracker) + 0x10000 * self->progress_version;
  }
  static std::string key_of(const GTEXT_CSS_Anim_Effect * e) {
    return e->timeline_kind == GTEXT_CSS_ANIM_TIMELINE_SCROLL ? "scroll" : e->timeline_kind == GTEXT_CSS_ANIM_TIMELINE_VIEW ? "view" : std::string(e->timeline_name.data, e->timeline_name.length);
  }
  static GTEXT_CSS_Status progress(void * user, const void *, const GTEXT_CSS_Selector_List *, const GTEXT_CSS_Anim_Effect * e, GTEXT_Anim_Timeline * timeline, bool * known) {
    Pw * self = static_cast<Pw *>(user);
    self->measures++;
    if (self->fail_measure) {
      return GTEXT_CSS_E_UNSUPPORTED;
    }
    const auto it = self->timelines.find(key_of(e));
    if (it != self->timelines.end()) {
      *timeline = it->second;
      *known = true;
    }
    return GTEXT_CSS_OK;
  }
  /// The scroll timeline of a scroller of 100 px over 500 px of content, at `offset`.
  void scroll_timeline(const std::string & key, double offset) {
    GTEXT_Anim_Timeline t{};
    t.kind = GTEXT_ANIM_TIMELINE_SCROLL;
    t.geometry.scroller = {true, offset, 500, 100};
    timelines[key] = t;
    progress_version++;
  }
  /// The view timeline of a 50 px subject at 200 px of that scroller, at `offset`.
  void view_timeline(const std::string & key, double offset) {
    GTEXT_Anim_Timeline t{};
    t.kind = GTEXT_ANIM_TIMELINE_VIEW;
    t.geometry.scroller = {true, offset, 500, 100};
    t.geometry.has_subject = true;
    t.geometry.subject_start = 200;
    t.geometry.subject_size = 50;
    timelines[key] = t;
    progress_version++;
  }
  void scroll(const std::string & key, double offset) {
    timelines[key].geometry.scroller.scroll_offset = offset;
    progress_version++;
  }
  void flush(const char * selector, const char * pseudo = nullptr) {
    ASSERT_EQ(gtext_cssom_transition_tracker_flush(tracker, m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0), GTEXT_CSS_OK);
  }
  void at(double ms) {
    gtext_cssom_transition_tracker_set_time(tracker, ms);
  }
  void set_class(const char * selector, const std::string & value) {
    GTEXT_Markup_Node * e = m.el(selector);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(gtext_markup_element_set_attribute(e, nullptr, nullptr, "class", value.data(), value.size()), GTEXT_MARKUP_OK);
  }
  std::string list(const char * selector, bool subtree = false) {
    GTEXT_Anim_List * l = nullptr;
    EXPECT_EQ(gtext_anim_world_get_animations(world, selector ? m.handle(selector) : nullptr, nullptr, 0, subtree, &l), GTEXT_ANIM_OK);
    std::string out;
    for (size_t i = 0; i < gtext_anim_list_count(l); i++) {
      GTEXT_Anim_Info a{};
      EXPECT_TRUE(gtext_anim_list_at(l, i, &a));
      out += std::string(i ? " " : "") + (a.kind == GTEXT_ANIM_KIND_CSS_TRANSITION ? "T:" : "A:") + std::string(a.name.data, a.name.length);
    }
    gtext_anim_list_free(l);
    return out;
  }
  /// The first animation of an element, relevant or not (the strings and the timeline are the tracker's: valid until it is updated).
  GTEXT_Anim_Info first(const char * selector) {
    GTEXT_Anim_List * l = nullptr;
    EXPECT_EQ(gtext_anim_world_get_animations(world, m.handle(selector), nullptr, 0, false, &l), GTEXT_ANIM_OK);
    GTEXT_Anim_Info a{};
    EXPECT_TRUE(gtext_anim_list_at(l, 0, &a)) << "the element has no relevant animation";
    gtext_anim_list_free(l);
    return a;
  }
  /// The animation of an element whether or not it is relevant: the world finds it by its id.
  GTEXT_Anim_Info find(GTEXT_Anim_Kind kind, uint64_t id) {
    GTEXT_Anim_Info a{};
    bool found = false;
    EXPECT_EQ(gtext_anim_world_find(world, kind, id, &found, &a), GTEXT_ANIM_OK);
    EXPECT_TRUE(found);
    return a;
  }
  /// The first CSS animation the tracker made, relevant or not: the ids of a fresh tracker count up from one.
  GTEXT_Anim_Info byid(uint64_t id = 1) {
    return find(GTEXT_ANIM_KIND_CSS_ANIMATION, id);
  }
  static std::string events_text(GTEXT_Anim_Events * ev) {
    static const char * const names[] = {"animationstart", "animationiteration", "animationend", "animationcancel", "transitionrun", "transitionstart", "transitionend", "transitioncancel", "finish", "cancel", "remove"};
    std::string out;
    for (size_t i = 0; i < gtext_anim_events_count(ev); i++) {
      GTEXT_Anim_Event e{};
      EXPECT_TRUE(gtext_anim_events_at(ev, i, &e));
      char buf[64];
      std::snprintf(buf, sizeof buf, ":%g", e.elapsed_time);
      out += std::string(i ? " " : "") + names[e.type] + ":" + std::string(e.name.data, e.name.length) + buf;
    }
    return out;
  }
  std::string frame() {
    GTEXT_Anim_Events * ev = nullptr;
    EXPECT_EQ(gtext_anim_world_update(world, &ev), GTEXT_ANIM_OK);
    const std::string out = events_text(ev);
    gtext_anim_events_free(ev);
    return out;
  }
  /// A frame whose status is the caller's to judge: the events when it went through, else nothing.
  GTEXT_Anim_Status try_frame(std::string * events) {
    GTEXT_Anim_Events * ev = nullptr;
    const GTEXT_Anim_Status st = gtext_anim_world_update(world, &ev);
    *events = st == GTEXT_ANIM_OK ? events_text(ev) : "";
    if (st != GTEXT_ANIM_OK) {
      EXPECT_EQ(ev, nullptr);
    }
    gtext_anim_events_free(ev);
    return st;
  }
  std::string v(const char * selector, const char * property = "opacity") {
    return m.value(selector, property);
  }
};

std::string page(const std::string & css, const std::string & body = "<div id=t></div>") {
  return "<!DOCTYPE html><html><head><style id=s>" + css + "</style></head><body>" + body + "</body></html>";
}

const char * kKeys = "@keyframes a { from { opacity: 0 } to { opacity: 1 } } ";

/* Scroll-driven Animations 1, "Frame Calculation Details": a timeline's current time is read when the frame updates the stale timelines; "Note: This section has no effect on forced style and layout calculations triggered
   by getComputedStyle() or similar. In other words, initially stale timelines are visible as such through those APIs". An animation on a scroll timeline is a CSSAnimation that the style change event makes, and it
   has no current time (it is idle: not relevant, not applied) until the frame aligns its start time with the range. */
TEST(AnimProgress, ACssAnimationOnAScrollTimelineHasNoCurrentTimeUntilItsFirstFrame) {
  Pw w(page(std::string(kKeys) + "#t { opacity: 0.25; animation: a linear both; animation-timeline: scroll() }"));
  w.scroll_timeline("scroll", 100);
  w.at(0);
  w.flush("#t");
  EXPECT_GE(w.measures, 1u) << "asked when the animation was made";
  EXPECT_EQ(w.list("#t"), "") << "no current time: idle, and an idle animation is not relevant";
  EXPECT_EQ(w.v("#t"), "0.25") << "a timeline that has not been updated gives the animation no time: the underlying value";
  EXPECT_EQ(w.frame(), "animationstart:a:0");
  EXPECT_EQ(w.list("#t"), "A:a");
  const GTEXT_Anim_Info a = w.first("#t");
  EXPECT_EQ(a.kind, GTEXT_ANIM_KIND_CSS_ANIMATION);
  EXPECT_EQ(a.timeline_kind, GTEXT_ANIM_TIMELINE_PROGRESS);
  ASSERT_NE(a.timeline, nullptr);
  EXPECT_EQ(a.timeline->kind, GTEXT_ANIM_TIMELINE_SCROLL);
  EXPECT_EQ(a.timeline->geometry.scroller.scroll_offset, 100);
  EXPECT_FALSE(a.pending);
  EXPECT_TRUE(a.start_time.resolved);
  EXPECT_EQ(a.start_time.ms, 0) << "the start of the attachment range: the whole timeline";
  EXPECT_DOUBLE_EQ(a.current_time.ms, 25) << "a percentage: 100 of 400 px";
  EXPECT_EQ(a.play_state, GTEXT_ANIM_PLAY_RUNNING);
  EXPECT_DOUBLE_EQ(a.computed.timing.duration, 100) << "getComputedTiming() is in the timeline's percent";
  EXPECT_DOUBLE_EQ(a.computed.progress, 0.25);
  EXPECT_EQ(w.v("#t"), "0.25") << "25% of a ramp from 0 to 1";
  EXPECT_TRUE(a.range_start.normal);
  EXPECT_TRUE(a.range_end.normal);
}

/* "update their current time ... once during step 7.10": a scroll between frames is not seen by a style until the frame, or until the host updates the timelines itself. */
TEST(AnimProgress, AScrollIsSeenAtTheNextFrameOrWhenTheHostUpdatesTheTimelines) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear both; animation-timeline: scroll() }"));
  w.scroll_timeline("scroll", 0);
  w.at(0);
  w.flush("#t");
  w.frame();
  EXPECT_EQ(w.v("#t"), "0");
  w.scroll("scroll", 200);
  EXPECT_EQ(w.v("#t"), "0") << "the timeline is as the last frame left it";
  const size_t before = w.measures;
  ASSERT_EQ(gtext_cssom_transition_tracker_update_timelines(w.tracker), GTEXT_CSS_OK);
  EXPECT_EQ(w.measures, before + 1);
  EXPECT_EQ(w.v("#t"), "0.5") << "the host updated the timelines: 200 of 400 px";
  w.scroll("scroll", 400);
  EXPECT_EQ(w.frame(), "animationend:a:0.1") << "the frame measures again, and a scroll to the end ends the animation (100 percentage points: the elapsed time of an event reads a percent as a millisecond)";
  EXPECT_EQ(w.v("#t"), "1");
  EXPECT_EQ(w.list("#t"), "A:a") << "fill both: still relevant";
}

/* A view timeline is read in the same way: -66.67% before the subject is in view, held after. */
TEST(AnimProgress, AViewTimelineAnimationReadsTheViewProgress) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear both; animation-timeline: view() }"));
  w.view_timeline("view", 200);
  w.at(0);
  w.flush("#t");
  w.frame();
  const GTEXT_Anim_Info a = w.first("#t");
  ASSERT_NE(a.timeline, nullptr);
  EXPECT_EQ(a.timeline->kind, GTEXT_ANIM_TIMELINE_VIEW);
  EXPECT_NEAR(a.current_time.ms, 66.6667, 1e-3) << "view() at a scroll offset of 200 px (Chromium 156: 66.67%)";
  EXPECT_EQ(w.v("#t").substr(0, 6), "0.6666");
  w.scroll("view", 100);
  w.frame();
  EXPECT_NEAR(w.first("#t").current_time.ms, 0, 1e-9);
  EXPECT_EQ(w.v("#t"), "0");
}

/* "animation-range": the effect plays over its attachment range, and its current time is relative to it. */
TEST(AnimProgress, TheAttachmentRangeIsThatOfTheAnimationRangeProperty) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear both; animation-timeline: scroll(); animation-range: 20% 80% }"));
  w.scroll_timeline("scroll", 200);
  w.at(0);
  w.flush("#t");
  w.frame();
  const GTEXT_Anim_Info a = w.first("#t");
  EXPECT_EQ(a.start_time.ms, 20) << "the start of the range";
  EXPECT_DOUBLE_EQ(a.current_time.ms, 30) << "50% of the timeline is 30 percentage points into a range that starts at 20%";
  EXPECT_DOUBLE_EQ(a.computed.timing.duration, 60) << "the duration of the effect is the range";
  EXPECT_EQ(w.v("#t"), "0.5") << "the middle of 20% .. 80%";
  EXPECT_FALSE(a.range_start.normal);
  EXPECT_EQ(a.range_start.percent, 20);
  EXPECT_EQ(a.range_end.percent, 80);
  /* a change of the range is a change of the range of the same animation */
  w.set_class("#t", "r");
  const uint64_t id = a.id;
  GTEXT_Anim_Info b = w.find(GTEXT_ANIM_KIND_CSS_ANIMATION, id);
  EXPECT_EQ(b.range_start.percent, 20);
}

/* "The animation-play-state property": a paused animation holds the time it has. Scrolling does not move it, and running again lets it follow the timeline. */
TEST(AnimProgress, APausedScrollAnimationHoldsItsTimeAndRunningAgainFollowsTheTimeline) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear both; animation-timeline: scroll() } #t.p { animation-play-state: paused }"));
  w.scroll_timeline("scroll", 100);
  w.at(0);
  w.flush("#t");
  w.frame();
  EXPECT_EQ(w.v("#t"), "0.25");
  w.set_class("#t", "p");
  w.flush("#t");
  GTEXT_Anim_Info a = w.first("#t");
  EXPECT_TRUE(a.pending) << "pause-pending (WPT scroll-timeline-paused-animations: 'Pending state after changing animationPlayState')";
  EXPECT_EQ(a.play_state, GTEXT_ANIM_PLAY_PAUSED);
  EXPECT_DOUBLE_EQ(a.current_time.ms, 25) << "the current time is preserved while it is pause-pending";
  w.frame();
  a = w.first("#t");
  EXPECT_FALSE(a.pending);
  EXPECT_EQ(a.play_state, GTEXT_ANIM_PLAY_PAUSED);
  w.scroll("scroll", 300);
  w.frame();
  a = w.first("#t");
  EXPECT_DOUBLE_EQ(a.current_time.ms, 25) << "held";
  EXPECT_EQ(w.v("#t"), "0.25") << "the sampled value is held";
  EXPECT_DOUBLE_EQ(a.timeline->geometry.scroller.scroll_offset, 300) << "while the timeline moved";
  w.set_class("#t", "");
  w.flush("#t");
  w.frame();
  a = w.first("#t");
  EXPECT_EQ(a.play_state, GTEXT_ANIM_PLAY_RUNNING);
  EXPECT_DOUBLE_EQ(a.current_time.ms, 75) << "the start time is auto-aligned again (\"auto align start time\" stays true, and the update of the timeline aligns it with the range): the progress of the timeline, 300 of 400 px";
  w.scroll("scroll", 400);
  w.frame();
  EXPECT_DOUBLE_EQ(w.first("#t").current_time.ms, 100);
}

/* An animation that is paused when it is made holds its current time from the first frame (WPT scroll-timeline-paused-animations: "Test that the scroll animation is paused"). */
TEST(AnimProgress, AnAnimationThatIsPausedWhenItIsMadeIsPausedAtTheTimelineTimeOfTheFirstFrame) {
  Pw w(page(std::string(kKeys) + "#t { opacity: 0.5; animation: a linear paused both; animation-timeline: scroll() }"));
  w.scroll_timeline("scroll", 0);
  w.at(0);
  w.flush("#t");
  GTEXT_Anim_Info a = w.byid();
  EXPECT_EQ(a.play_state, GTEXT_ANIM_PLAY_PAUSED);
  EXPECT_TRUE(a.pending);
  w.frame();
  a = w.byid();
  EXPECT_FALSE(a.pending);
  EXPECT_EQ(a.play_state, GTEXT_ANIM_PLAY_PAUSED);
  EXPECT_DOUBLE_EQ(a.current_time.ms, 0);
  w.scroll("scroll", 400);
  w.frame();
  EXPECT_DOUBLE_EQ(w.byid().current_time.ms, 0);
  EXPECT_EQ(w.v("#t"), "0");
}

/* "Animation Events": the same events as a time-driven animation. Scrolling backwards, `animationstart` fires at the end of the active interval and `animationend` at its start. */
TEST(AnimProgress, TheEventsAreThoseOfTheActiveIntervalInBothDirections) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear; animation-timeline: scroll(); animation-range: 25% 75% }"));
  w.scroll_timeline("scroll", 0);
  w.at(0);
  w.flush("#t");
  EXPECT_EQ(w.frame(), "") << "before the range, and no backwards fill: not started";
  w.scroll("scroll", 200);
  EXPECT_EQ(w.frame(), "animationstart:a:0") << "into the range";
  w.scroll("scroll", 400);
  EXPECT_EQ(w.frame(), "animationend:a:0.05") << "past the range: the interval is 50 percentage points, which the elapsed time reads as 0.05 (a percent is a millisecond of the model)";
  w.scroll("scroll", 200);
  EXPECT_EQ(w.frame(), "animationstart:a:0.05") << "scrolling back into the range: animationstart at the end of the interval";
  w.scroll("scroll", 0);
  EXPECT_EQ(w.frame(), "animationend:a:0") << "and animationend at its start";
}

/* The iterations of an animation over its range: "each iteration duration is the range over the iteration count". */
TEST(AnimProgress, AnIterationOfARangeIsAnIterationEvent) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear 2; animation-timeline: scroll() }"));
  w.scroll_timeline("scroll", 40);
  w.at(0);
  w.flush("#t");
  EXPECT_EQ(w.frame(), "animationstart:a:0");
  w.scroll("scroll", 240);
  EXPECT_EQ(w.frame(), "animationiteration:a:0.05") << "60% of the timeline is in the second of two iterations of 50 percentage points";
}

/* "animation-timeline: none": the animation has no timeline and holds its current time at zero. It is still an animation, with the timeline `null`. */
TEST(AnimProgress, AnAnimationWithNoTimelineHoldsTimeZero) {
  Pw w(page(std::string(kKeys) + "#t { opacity: 0.25; animation: a 1s linear both; animation-timeline: none }"));
  w.at(0);
  w.flush("#t");
  w.frame();
  EXPECT_EQ(w.measures, 0u) << "there is no timeline to measure";
  const uint64_t id = [&] { GTEXT_Anim_List * l = nullptr; gtext_anim_world_get_animations(w.world, nullptr, nullptr, 0, false, &l); GTEXT_Anim_Info a{}; gtext_anim_list_at(l, 0, &a); gtext_anim_list_free(l); return a.id; }();
  const GTEXT_Anim_Info a = w.find(GTEXT_ANIM_KIND_CSS_ANIMATION, id);
  EXPECT_EQ(a.timeline_kind, GTEXT_ANIM_TIMELINE_NONE);
  EXPECT_EQ(a.timeline, nullptr);
  EXPECT_EQ(a.current_time.ms, 0);
  EXPECT_EQ(w.v("#t"), "0") << "the first keyframe applies";
  w.at(5000);
  EXPECT_EQ(w.v("#t"), "0") << "and the document's clock does not move it";
}

/* "Named Timeline Scoping and Lookup": a name the host does not know is an inactive timeline, and the animation is idle (not relevant, not applied) until the timeline exists. */
TEST(AnimProgress, ANamedTimelineThatDoesNotExistIsInactiveUntilTheHostMeasuresIt) {
  Pw w(page(std::string(kKeys) + "#t { opacity: 0.25; animation: a linear both; animation-timeline: --tl }"));
  w.at(0);
  w.flush("#t");
  EXPECT_EQ(w.frame(), "");
  EXPECT_EQ(w.list("#t"), "");
  EXPECT_EQ(w.v("#t"), "0.25");
  w.view_timeline("--tl", 200);
  EXPECT_EQ(w.frame(), "animationstart:a:0");
  EXPECT_EQ(w.list("#t"), "A:a");
  const GTEXT_Anim_Info a = w.first("#t");
  ASSERT_NE(a.timeline, nullptr);
  EXPECT_EQ(a.timeline->kind, GTEXT_ANIM_TIMELINE_VIEW);
  EXPECT_NEAR(a.current_time.ms, 66.6667, 1e-3);
}

/* A timeline that cannot scroll, or has no subject, is a measurement and an inactive timeline: the animation exists and has no current time. */
TEST(AnimProgress, ATimelineThatCannotScrollIsInactive) {
  Pw w(page(std::string(kKeys) + "#t { opacity: 0.25; animation: a linear both; animation-timeline: scroll() }"));
  GTEXT_Anim_Timeline t{};
  t.kind = GTEXT_ANIM_TIMELINE_SCROLL;
  t.geometry.scroller = {false, 0, 500, 100};
  w.timelines["scroll"] = t;
  w.at(0);
  w.flush("#t");
  w.frame();
  EXPECT_EQ(w.list("#t"), "");
  EXPECT_EQ(w.v("#t"), "0.25");
  w.scroll_timeline("scroll", 100);
  w.frame();
  EXPECT_EQ(w.list("#t"), "A:a") << "it scrolls now";
  EXPECT_EQ(w.v("#t"), "0.25");
}

/* A name that leaves the list cancels the animation: `animationcancel`. */
TEST(AnimProgress, TakingTheNameAwayCancelsTheAnimationAndReportsIt) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear both; animation-timeline: scroll() } #t.n { animation-name: none }"));
  w.scroll_timeline("scroll", 100);
  w.at(0);
  w.flush("#t");
  w.frame();
  EXPECT_EQ(w.list("#t"), "A:a");
  w.set_class("#t", "n");
  w.flush("#t");
  EXPECT_EQ(w.list("#t"), "");
  EXPECT_EQ(w.frame(), "animationcancel:a:0.025");
}

/* "Setting the timeline of an animation": a change of `animation-timeline` is a different timeline object and keeps the progress, not the time; a move to the document timeline and back is the same animation. */
TEST(AnimProgress, AChangeOfTheTimelineMovesTheAnimationAndKeepsItsProgress) {
  Pw w(page(std::string(kKeys) + "#t { animation: a 1s linear both; animation-timeline: scroll() } #t.v { animation-timeline: view() } #t.d { animation-timeline: auto } #t.n { animation-timeline: none }"));
  w.scroll_timeline("scroll", 100);
  w.view_timeline("view", 200);
  w.at(0);
  w.flush("#t");
  w.frame();
  GTEXT_Anim_Info a = w.first("#t");
  const uint64_t id = a.id;
  const GTEXT_Anim_Timeline * scroll_object = a.timeline;
  EXPECT_DOUBLE_EQ(a.current_time.ms, 25);
  w.set_class("#t", "v");
  w.flush("#t");
  w.frame();
  a = w.find(GTEXT_ANIM_KIND_CSS_ANIMATION, id);
  EXPECT_EQ(a.timeline_kind, GTEXT_ANIM_TIMELINE_PROGRESS);
  ASSERT_NE(a.timeline, nullptr);
  EXPECT_EQ(a.timeline->kind, GTEXT_ANIM_TIMELINE_VIEW);
  EXPECT_NE(a.timeline, scroll_object) << "another timeline: another object";
  EXPECT_NEAR(a.current_time.ms, 66.6667, 1e-3) << "the view timeline's time at 200 px";
  w.set_class("#t", "d");
  w.flush("#t");
  a = w.find(GTEXT_ANIM_KIND_CSS_ANIMATION, id);
  EXPECT_EQ(a.timeline_kind, GTEXT_ANIM_TIMELINE_DOCUMENT) << "the document timeline: the same animation";
  EXPECT_EQ(a.timeline, nullptr);
  EXPECT_EQ(a.id, id);
  w.set_class("#t", "n");
  w.flush("#t");
  a = w.find(GTEXT_ANIM_KIND_CSS_ANIMATION, id);
  EXPECT_EQ(a.timeline_kind, GTEXT_ANIM_TIMELINE_NONE);
  EXPECT_EQ(a.id, id);
  w.set_class("#t", "");
  w.flush("#t");
  a = w.find(GTEXT_ANIM_KIND_CSS_ANIMATION, id);
  EXPECT_EQ(a.timeline_kind, GTEXT_ANIM_TIMELINE_PROGRESS);
  EXPECT_EQ(a.id, id);
}

/* The Animation of such a CSS animation is given to a binding when it asks (gtext_anim_world_control()), and it is the one the record has: script plays and pauses it, and `animation.timeline` is the timeline. */
TEST(AnimProgress, TheAnimationAScriptHoldsIsTheOneThatTheRecordHas) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear both; animation-timeline: scroll() }"));
  w.scroll_timeline("scroll", 100);
  w.at(0);
  w.flush("#t");
  w.frame();
  GTEXT_Anim_Animation * an = nullptr;
  const uint64_t id = w.first("#t").id;
  ASSERT_EQ(gtext_anim_world_control(w.world, GTEXT_ANIM_KIND_CSS_ANIMATION, id, &an), GTEXT_ANIM_OK);
  ASSERT_NE(an, nullptr);
  GTEXT_Anim_Animation * again = nullptr;
  ASSERT_EQ(gtext_anim_world_control(w.world, GTEXT_ANIM_KIND_CSS_ANIMATION, id, &again), GTEXT_ANIM_OK);
  EXPECT_EQ(again, an) << "the same pointer";
  EXPECT_EQ(gtext_anim_animation_progress_timeline(an), w.first("#t").timeline) << "`animation.timeline` is the object the record measures";
  GTEXT_Anim_Animation_State s;
  ASSERT_EQ(gtext_anim_animation_state(an, {true, 0}, &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.timeline, GTEXT_ANIM_TIMELINE_PROGRESS);
  EXPECT_DOUBLE_EQ(s.current_time.ms, 25);
  ASSERT_EQ(gtext_anim_animation_pause(an, {true, 0}), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_world_touch(w.world), GTEXT_ANIM_OK);
  w.frame();
  w.scroll("scroll", 300);
  w.frame();
  EXPECT_EQ(w.first("#t").play_state, GTEXT_ANIM_PLAY_PAUSED);
  EXPECT_DOUBLE_EQ(w.first("#t").current_time.ms, 25) << "script paused it";
  EXPECT_EQ(w.v("#t"), "0.25");
  /* a cancel by script is the animation's cancel; the record is still the style's */
  ASSERT_EQ(gtext_anim_animation_cancel(an, {true, 0}), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_world_touch(w.world), GTEXT_ANIM_OK);
  w.frame();
  EXPECT_EQ(w.list("#t"), "") << "idle";
}

/* `finish` is about entering the finished play state, so it fires only when scrolling forwards. */
TEST(AnimProgress, FinishFiresOnlyWhenScrollingForwards) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear both; animation-timeline: scroll() }"));
  w.scroll_timeline("scroll", 0);
  w.at(0);
  w.flush("#t");
  w.frame();
  GTEXT_Anim_Animation * an = nullptr;
  ASSERT_EQ(gtext_anim_world_control(w.world, GTEXT_ANIM_KIND_CSS_ANIMATION, w.first("#t").id, &an), GTEXT_ANIM_OK);
  auto frame = [&] {
    std::string f = w.frame();
    EXPECT_EQ(gtext_anim_world_checkpoint(w.world), GTEXT_ANIM_OK);   /* "finish notification steps" run in a microtask: the event is dispatched with the next frame's */
    return f + " | " + w.frame();
  };
  w.scroll("scroll", 400);
  std::string f = frame();
  EXPECT_NE(f.find("animationend:a:"), std::string::npos) << f;
  EXPECT_NE(f.find("finish:"), std::string::npos) << f;
  w.scroll("scroll", 100);
  f = frame();
  EXPECT_EQ(f.find("finish"), std::string::npos) << "scrolling back: " << f;
  EXPECT_NE(f.find("animationstart:a:"), std::string::npos) << f;
  w.scroll("scroll", 400);
  f = frame();
  EXPECT_NE(f.find("finish:"), std::string::npos) << "forwards again: " << f;
}

/* The world may be freed while the tracker lives on: the Animation script held goes, and the record makes another that starts again; nothing dangles. */
TEST(AnimProgress, TheTrackerOutlivesAWorldThatHeldItsAnimation) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear both; animation-timeline: scroll() }"));
  w.scroll_timeline("scroll", 100);
  w.at(0);
  w.flush("#t");
  w.frame();
  GTEXT_Anim_Animation * an = nullptr;
  ASSERT_EQ(gtext_anim_world_control(w.world, GTEXT_ANIM_KIND_CSS_ANIMATION, w.first("#t").id, &an), GTEXT_ANIM_OK);
  gtext_anim_world_free(w.world);
  w.world = nullptr;
  ASSERT_EQ(gtext_cssom_transition_tracker_update_timelines(w.tracker), GTEXT_CSS_OK);
  w.scroll("scroll", 200);
  ASSERT_EQ(gtext_cssom_transition_tracker_update_timelines(w.tracker), GTEXT_CSS_OK);
  GTEXT_Anim_Events * ev = nullptr;
  ASSERT_EQ(gtext_cssom_transition_tracker_events(w.tracker, nullptr), GTEXT_CSS_E_INVALID) << "(the animations' frame belongs to the world)";
  (void)ev;
  EXPECT_EQ(w.v("#t").substr(0, 1), "0") << "the replacement is a new animation that has not had its first frame";
}

/* "getKeyframes()": the keyframes that have an offset first, the ones attached to a named range after them in the order written, with the computed offset the timeline gives them; on the document timeline they are
   reported and have no computed offset ("Keyframes with timeline-offsets reported but not reachable when using a document timeline"). */
TEST(AnimProgress, GetKeyframesReportsTheKeyframesAttachedToNamedRanges) {
  const std::string css = "@keyframes k { cover 100% { opacity: 1 } 50% { opacity: 0.5 } cover 0% { opacity: 0 } } #v { animation: k auto linear both; animation-timeline: view(); animation-range: contain 0% contain 100% } #t { animation: k 1s linear both; animation-timeline: view() } #u { animation: k 1s linear both }";
  Pw w(page(css, "<div id=t></div><div id=u></div><div id=v></div>"));
  w.view_timeline("view", 100);
  w.at(0);
  w.flush("#t");
  w.flush("#u");
  w.flush("#v");
  w.frame();
  auto keyframes = [&](const char * sel) {
    GTEXT_Anim_Animation * an = nullptr;
    EXPECT_EQ(gtext_anim_world_control(w.world, GTEXT_ANIM_KIND_CSS_ANIMATION, w.first(sel).id, &an), GTEXT_ANIM_OK);
    GTEXT_Anim_Effect * e = nullptr;
    EXPECT_EQ(gtext_anim_world_effect_of(w.world, an, &e), GTEXT_ANIM_OK);
    GTEXT_Anim_Keyframes * k = nullptr;
    EXPECT_EQ(gtext_anim_effect_get_keyframes(e, &k), GTEXT_ANIM_OK);
    std::string out;
    for (size_t i = 0; i < gtext_anim_keyframes_count(k); i++) {
      GTEXT_Anim_Keyframe_Info f{};
      EXPECT_TRUE(gtext_anim_keyframes_at(k, i, &f));
      char buf[96];
      if (f.has_offset_range) {
        std::snprintf(buf, sizeof buf, "%srange%d/%g=%s", i ? " " : "", static_cast<int>(f.offset_range_name), f.offset_range_percent, std::isnan(f.computed_offset) ? "null" : std::to_string(f.computed_offset).substr(0, 5).c_str());
      }
      else {
        std::snprintf(buf, sizeof buf, "%s%g", i ? " " : "", f.computed_offset);
      }
      out += buf;
    }
    gtext_anim_keyframes_free(k);
    return out;
  };
  EXPECT_EQ(keyframes("#t"), "0.5 range1/100=1.000 range1/0=0.000") << "the percentage keyframe, then the ranged ones as written; the ranged ones are at the ends, so nothing is generated";
  EXPECT_EQ(keyframes("#v"), "0.5 range1/100=2.000 range1/0=-1.00") << "outside the interval (-1 and 2): the property has a keyframe at or before 0 and at or after 1, so none is generated";
  EXPECT_EQ(keyframes("#u"), "0 0.5 range1/100=null range1/0=null 1") << "the generated final keyframe stays last (Animations 2: ranged ones follow the percentage keyframes other than a generated final keyframe)";
}

/* Several effects of one element: each on its own timeline, in the order of the list. */
TEST(AnimProgress, EffectsOfOneElementEachHaveTheirOwnTimeline) {
  Pw w(page("@keyframes a { from { opacity: 0 } to { opacity: 1 } } @keyframes b { from { width: 0px } to { width: 100px } } @keyframes c { from { height: 0px } to { height: 40px } } "
            "#t { animation: a linear both, b linear both, c 1s linear both; animation-timeline: scroll(), view(), auto }"));
  w.scroll_timeline("scroll", 100);
  w.view_timeline("view", 200);
  w.at(0);
  w.flush("#t");
  w.frame();
  w.at(500);
  w.frame();
  EXPECT_EQ(w.list("#t"), "A:a A:b A:c");
  EXPECT_EQ(w.v("#t", "opacity"), "0.25");
  EXPECT_EQ(w.v("#t", "width").substr(0, 6), "66.666");
  EXPECT_EQ(w.v("#t", "height"), "20px") << "the document timeline: 500 ms of 1 s";
}

/* A host that cannot say what a timeline is fails the call that asked: the style change event is not applied (all or nothing), and the same event again goes through. */
TEST(AnimProgress, AMeasureThatFailsFailsTheEventWholeAndTheSameEventAgainGoesThrough) {
  Pw w(page(std::string(kKeys) + "#t { animation: a linear both; animation-timeline: scroll() }"));
  w.scroll_timeline("scroll", 100);
  w.at(0);
  w.fail_measure = true;
  EXPECT_EQ(gtext_cssom_transition_tracker_flush(w.tracker, w.m.handle("#t"), nullptr, 0), GTEXT_CSS_E_UNSUPPORTED);
  EXPECT_EQ(w.list("#t"), "");
  w.fail_measure = false;
  ASSERT_EQ(gtext_cssom_transition_tracker_flush(w.tracker, w.m.handle("#t"), nullptr, 0), GTEXT_CSS_OK);
  w.frame();
  EXPECT_EQ(w.list("#t"), "A:a");
  /* and a failing measure at the frame is the frame's failure, with nothing moved */
  w.scroll("scroll", 200);
  w.fail_measure = true;
  GTEXT_Anim_Events * ev = nullptr;
  EXPECT_EQ(gtext_anim_world_update(w.world, &ev), GTEXT_ANIM_INVALID);
  EXPECT_EQ(ev, nullptr);
  w.fail_measure = false;
  w.frame();
  EXPECT_DOUBLE_EQ(w.first("#t").current_time.ms, 50);
}

/* ---- allocation failure: the records of the progress timelines ------------------------------------------------------------------------------------- */

/* Every allocation of the tracker, the world and the document fails in turn, on each step of the path of a `CSSAnimation` on a progress timeline: making its record at the style change event, measuring the timeline
   at the frame and applying it, the events, `getAnimations()`, the style that places the keyframes attached to named ranges, and `getKeyframes()`. A step that fails is whole or not at all (the set, the list and
   the events are as they were, the same call then does it), and nothing is left behind. The page has two records: `#t` on a view timeline, with keyframes at the named ranges `cover`, `entry` and `exit`
   (one of them a calculation); `#u` on a scroll timeline, two iterations. */
const char * kOomKeys = "@keyframes k { cover 0% { opacity: 0 } entry 50% { opacity: 0.5 } exit 0% { opacity: 0.25 } cover calc(100% * 1) { opacity: 1 } } "
                        "#t { animation: k linear both; animation-timeline: view() } #u { animation: a linear 2; animation-timeline: scroll() }";

std::string oom_page() {
  return page(std::string(kKeys) + kOomKeys, "<div id=t></div><div id=u></div>");
}

/// The page as a host has it before the step that is swept: both records made, the timelines measured, `#t` a third of the way through its view, `#u` at 10% of its scroll (the first of its iterations).
void oom_start(Pw & w) {
  w.view_timeline("view", 150);
  w.scroll_timeline("scroll", 40);
  w.at(0);
  w.flush("#t");
  w.flush("#u");
  EXPECT_EQ(w.frame(), "animationstart:k:0 animationstart:a:0");
}

/// The next allocation a sweep gives up on: every one up to 400, then every 7th (`scale` times that for a step of tens of thousands), so that a step is swept in the time of a test. `GHOTI_OOM_STRIDE=1` in the environment sweeps every
/// allocation of every step (the run that is made once, after the last change).
size_t oom_next(size_t n, size_t scale = 1) {
  static const long set = [] {
    const char * e = std::getenv("GHOTI_OOM_STRIDE");
    return e ? std::strtol(e, nullptr, 10) : 0;
  }();
  return n < 400 ? n + 1 : n + (set > 0 ? static_cast<size_t>(set) : 7 * scale);
}

/// The mark of a sweep that went through the whole step: no allocation failed.
struct OomEnd {
  FaultAllocator & fa;
  ~OomEnd() {
    EXPECT_EQ(fa.live.size(), 0u) << "a block is left";
    EXPECT_EQ(fa.bad_frees, 0u);
  }
};

/// The event that makes the records, with the allocator failing in the tracker and the world (each step over a new tracker and world of the same page) or in the document too.
void records_sweep(bool in_document) {
  size_t failures = 0;
  bool done = false;
  FaultAllocator doc_fa;
  std::unique_ptr<Pw> shared;
  if (!in_document) {
    shared = std::make_unique<Pw>(oom_page());
  }
  for (size_t n = 1; n < 400000 && !done; n = oom_next(n, in_document ? 25 : 3)) {
    FaultAllocator fa;
    std::unique_ptr<Pw> own;
    if (in_document) {
      own = std::make_unique<Pw>(oom_page(), &fa.alloc, &fa.alloc);
    }
    Pw & w = in_document ? *own : *shared;
    if (!in_document) {
      w.restart(&fa.alloc);
    }
    w.view_timeline("view", 150);
    w.scroll_timeline("scroll", 40);
    w.at(0);
    fa.arm(n);
    const GTEXT_CSS_Status st = gtext_cssom_transition_tracker_flush(w.tracker, w.m.handle("#t"), nullptr, 0);
    const bool failed = fa.failed;
    fa.disarm();
    if (!failed) {
      EXPECT_EQ(st, GTEXT_CSS_OK) << n;
      EXPECT_EQ(w.list(nullptr, true), "") << "idle until the first frame";
      done = true;
    }
    else {
      failures++;
      /* the call either fails whole, or the document absorbed the failure (a cache entry it could not keep) and the call is whole: what the events and the styles say below is the same either way */
      EXPECT_TRUE(st == GTEXT_CSS_E_OOM || st == GTEXT_CSS_OK) << n;
      EXPECT_EQ(w.list(nullptr, true), "") << n << ": a failed event makes no record, and a record is idle until its first frame";
      EXPECT_EQ(gtext_cssom_transition_tracker_flush(w.tracker, w.m.handle("#t"), nullptr, 0), GTEXT_CSS_OK) << n << ": the same event again goes through";
    }
    w.flush("#u");
    EXPECT_EQ(w.frame(), "animationstart:k:0 animationstart:a:0") << n;
    EXPECT_EQ(w.list(nullptr, true), "A:k A:a") << n;
    EXPECT_EQ(w.v("#t").substr(0, 6), "0.4166") << n;
    EXPECT_EQ(w.v("#u"), "0.2") << n;
    if (!in_document) {
      w.restart(nullptr);   /* the tracker and the world of this sweep go, and everything they allocated with them */
    }
    else {
      own.reset();
    }
    EXPECT_EQ(fa.live.size(), 0u) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
  }
  EXPECT_TRUE(done) << "the sweep reached the end of the event";
  EXPECT_GT(failures, in_document ? 20u : 10u) << "the sweep reached the allocations of the records";
}

TEST(AnimProgressOom, EveryAllocationOfTheTrackerAndTheWorldInTheEventThatMakesTheRecordsFailsCleanly) {
  records_sweep(false);
}

TEST(AnimProgressOom, EveryAllocationOfTheDocumentInTheEventThatMakesTheRecordsFailsCleanly) {
  records_sweep(true);
}

/* The first frame of new records: the room their Animations have for notes and events is made, the timelines are measured for the first time (the room for the measures), and the animations start. Every allocation of
   the tracker and the world fails in turn in that frame, over the same page: the frame fails whole (the records are as they were, idle) and the next one does it. */
TEST(AnimProgressOom, EveryAllocationOfTheFirstFrameOfNewRecordsFailsCleanly) {
  size_t failures = 0, absorbed = 0, idle_still = 0, applied_late = 0;
  bool done = false;
  Pw w(oom_page());
  for (size_t n = 1; n < 400000 && !done; n = oom_next(n)) {
    FaultAllocator fa;
    w.restart(&fa.alloc);
    w.view_timeline("view", 150);
    w.scroll_timeline("scroll", 40);
    w.at(0);
    w.flush("#t");
    w.flush("#u");
    EXPECT_EQ(w.list(nullptr, true), "") << "idle until the first frame";
    fa.arm(n);
    std::string events;
    const GTEXT_Anim_Status st = w.try_frame(&events);
    const bool failed = fa.failed;
    fa.disarm();
    if (!failed) {
      EXPECT_EQ(st, GTEXT_ANIM_OK) << n;
      EXPECT_EQ(events, "animationstart:k:0 animationstart:a:0") << n;
      done = true;
    }
    else {
      failures++;
      if (st == GTEXT_ANIM_OK) {
        /* the allocation was one the call could do without: it is whole */
        EXPECT_EQ(events, "animationstart:k:0 animationstart:a:0") << n;
        absorbed++;
      }
      else {
        /* a frame that fails while it measures leaves the records idle; one that fails later has applied the timelines, and the events wait in the world; the next frame reports them, once */
        EXPECT_EQ(st, GTEXT_ANIM_OOM) << n;
        const std::string now = w.list(nullptr, true);
        EXPECT_TRUE(now == "" || now == "A:k A:a") << n << ": " << now;
        (now.empty() ? idle_still : applied_late)++;
        EXPECT_EQ(w.frame(), "animationstart:k:0 animationstart:a:0") << n << ": the next frame is the first, whole";
      }
    }
    EXPECT_EQ(w.list(nullptr, true), "A:k A:a") << n;
    EXPECT_NEAR(w.first("#t").current_time.ms, 33.3333, 1e-3) << n;
    EXPECT_DOUBLE_EQ(w.first("#u").current_time.ms, 10.0) << n;
    EXPECT_EQ(w.frame(), "") << n;
    w.restart(nullptr);
    EXPECT_EQ(fa.live.size(), 0u) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
  }
  EXPECT_TRUE(done);
  EXPECT_GT(failures, 5u);
  EXPECT_GT(idle_still, 0u) << "a frame that fails while it measures leaves the records idle";
  (void)absorbed;
  (void)applied_late;
}

TEST(AnimProgressOom, EveryAllocationOfAFrameThatMeasuresAgainFailsCleanly) {
  size_t failures = 0, applied_late = 0, unmoved_early = 0;
  bool done = false;
  for (size_t n = 1; n < 40000 && !done; n = oom_next(n)) {
    FaultAllocator fa;
    {
      OomEnd end{fa};
      Pw w(oom_page(), &fa.alloc, &fa.alloc);
      oom_start(w);
      const double t_before = w.first("#t").current_time.ms, u_before = w.first("#u").current_time.ms;
      EXPECT_NEAR(t_before, 33.3333, 1e-3);
      EXPECT_DOUBLE_EQ(u_before, 10.0);
      w.view_timeline("view", 200);
      w.scroll("scroll", 240);
      fa.arm(n);
      std::string events;
      const GTEXT_Anim_Status st = w.try_frame(&events);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(st, GTEXT_ANIM_OK) << n;
        EXPECT_EQ(events, "animationiteration:a:0.05") << n;
        done = true;
      }
      else {
        failures++;
        EXPECT_EQ(st, GTEXT_ANIM_OOM) << n;
        /* "the frame measures timelines first (it can fail) and applies them before the pending tasks": a frame that failed while it measured moved nothing; one that failed later (making its events) has applied
           the timelines, and the events wait in the world; either way the next frame reports the event, once */
        const double t_now = w.first("#t").current_time.ms, u_now = w.first("#u").current_time.ms;
        const bool unmoved = std::fabs(t_now - t_before) < 1e-9 && u_now == u_before;
        const bool applied = std::fabs(t_now - 66.6667) < 1e-3 && u_now == 60.0;
        EXPECT_TRUE(unmoved || applied) << n << ": " << t_now << " " << u_now;
        (applied ? applied_late : unmoved_early)++;
        EXPECT_EQ(w.frame(), "animationiteration:a:0.05") << n << ": the next frame does it whole, and the event is not lost";
      }
      EXPECT_NEAR(w.first("#t").current_time.ms, 66.6667, 1e-3) << n;
      EXPECT_DOUBLE_EQ(w.first("#u").current_time.ms, 60.0) << n;
      EXPECT_EQ(w.frame(), "") << n << ": nothing is reported twice";
    }
  }
  EXPECT_TRUE(done);
  EXPECT_GT(failures, 5u);
  EXPECT_GT(unmoved_early, 0u) << "a frame that fails while it measures moves nothing";
  EXPECT_GT(applied_late, 0u) << "and one that fails later has applied the timelines";
}

TEST(AnimProgressOom, EveryAllocationOfTheFramesThatEndAnAnimationFailsCleanly) {
  size_t failures = 0;
  bool done = false;
  for (size_t n = 1; n < 40000 && !done; n = oom_next(n)) {
    FaultAllocator fa;
    {
      OomEnd end{fa};
      Pw w(oom_page(), &fa.alloc, &fa.alloc);
      oom_start(w);
      w.scroll("scroll", 400);
      fa.arm(n);
      std::string events;
      const GTEXT_Anim_Status st = w.try_frame(&events);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(st, GTEXT_ANIM_OK) << n;
        EXPECT_EQ(events, "animationend:a:0.1") << n;
        done = true;
      }
      else {
        failures++;
        EXPECT_EQ(st, GTEXT_ANIM_OOM) << n;
        EXPECT_EQ(w.frame(), "animationend:a:0.1") << n << ": the next frame reports the end whole";
      }
      w.scroll("scroll", 0);
      EXPECT_EQ(w.frame(), "animationstart:a:0.1") << n << ": and back: the animation starts again at the end of its interval";
    }
  }
  EXPECT_TRUE(done);
  EXPECT_GT(failures, 5u);
}

TEST(AnimProgressOom, EveryAllocationOfGetAnimationsFailsCleanly) {
  FaultAllocator fa;
  {
    OomEnd end{fa};
    Pw w(oom_page(), &fa.alloc, &fa.alloc);
    oom_start(w);
    size_t failures = 0;
    for (size_t n = 1; n < 2000; n++) {
      GTEXT_Anim_List * l = nullptr;
      fa.arm(n);
      const GTEXT_Anim_Status st = gtext_anim_world_get_animations(w.world, nullptr, nullptr, 0, true, &l);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(st, GTEXT_ANIM_OK);
        ASSERT_NE(l, nullptr);
        EXPECT_EQ(gtext_anim_list_count(l), 2u);
        gtext_anim_list_free(l);
        break;
      }
      failures++;
      EXPECT_EQ(st, GTEXT_ANIM_OOM) << n;
      EXPECT_EQ(l, nullptr) << n;
      EXPECT_EQ(w.list(nullptr, true), "A:k A:a") << n << ": the same call again goes through";
    }
    EXPECT_GT(failures, 0u);
    /* and the lookup of one by its id, which makes the same copy of an animation */
    for (size_t n = 1; n < 2000; n++) {
      GTEXT_Anim_Info a{};
      bool found = false;
      fa.arm(n);
      const GTEXT_Anim_Status st = gtext_anim_world_find(w.world, GTEXT_ANIM_KIND_CSS_ANIMATION, 1, &found, &a);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(st, GTEXT_ANIM_OK);
        EXPECT_TRUE(found);
        break;
      }
      EXPECT_EQ(st, GTEXT_ANIM_OOM) << n;
    }
  }
}

/* `getKeyframes()` of an animation with keyframes attached to named ranges: the probe asks the document's style, and the list is made with the world's allocator. (The sampler that places the same keyframes in a style
   is swept in tests/test-css-animation-ranges.cpp and tests/test-anim-effect.cpp, where the allocator of the style is the test's.) */
TEST(AnimProgressOom, EveryAllocationOfGetKeyframesOfAnAnimationWithNamedRangeKeyframesFailsCleanly) {
  FaultAllocator fa;
  {
    OomEnd end{fa};
    Pw w(oom_page(), &fa.alloc, &fa.alloc);
    oom_start(w);
    GTEXT_Anim_Animation * an = nullptr;
    ASSERT_EQ(gtext_anim_world_control(w.world, GTEXT_ANIM_KIND_CSS_ANIMATION, w.first("#t").id, &an), GTEXT_ANIM_OK);
    GTEXT_Anim_Effect * effect = nullptr;
    ASSERT_EQ(gtext_anim_world_effect_of(w.world, an, &effect), GTEXT_ANIM_OK);
    auto text = [&](GTEXT_Anim_Keyframes * k) {
      std::string out;
      for (size_t i = 0; i < gtext_anim_keyframes_count(k); i++) {
        GTEXT_Anim_Keyframe_Info f{};
        EXPECT_TRUE(gtext_anim_keyframes_at(k, i, &f));
        char buf[96];
        std::snprintf(buf, sizeof buf, "%s%d/%g=%s", i ? " " : "", f.has_offset_range ? static_cast<int>(f.offset_range_name) : 0, f.has_offset_range ? f.offset_range_percent : f.computed_offset,
            std::isnan(f.computed_offset) ? "null" : std::to_string(f.computed_offset).substr(0, 5).c_str());
        out += buf;
      }
      return out;
    };
    const char * expected = "0/0=0.000 1/50=0.166 1/100=1.000 3/80=0.666";
    (void)expected;
    std::string whole;
    {
      GTEXT_Anim_Keyframes * k = nullptr;
      ASSERT_EQ(gtext_anim_effect_get_keyframes(effect, &k), GTEXT_ANIM_OK);
      whole = text(k);
      gtext_anim_keyframes_free(k);
    }
    EXPECT_NE(whole.find("/50="), std::string::npos) << whole;
    size_t failures = 0;
    bool done = false;
    for (size_t n = 1; n < 400000 && !done; n = oom_next(n)) {
      GTEXT_Anim_Keyframes * k = nullptr;
      fa.arm(n);
      const GTEXT_Anim_Status st = gtext_anim_effect_get_keyframes(effect, &k);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(st, GTEXT_ANIM_OK);
        EXPECT_EQ(text(k), whole);
        gtext_anim_keyframes_free(k);
        done = true;
        break;
      }
      failures++;
      EXPECT_NE(st, GTEXT_ANIM_OK) << n;
      EXPECT_EQ(k, nullptr) << n;
    }
    EXPECT_TRUE(done);
    EXPECT_GT(failures, 20u);
  }
}

}  // namespace
