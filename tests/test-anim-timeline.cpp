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
 * Scroll and view progress timelines (animation/timeline.h) against Scroll-driven Animations 1, the normalization of an effect's timing for a progress-based timeline (Web Animations 2, "Animations"), and
 * the Animation on such a timeline (the attachment range, the auto-aligned start time, the time a scroll offset gives). The geometry of the numbers is that of a pinned probe of Chromium 156 (a 100px
 * scroller with 500px of content, a subject of 50px at 200px): the expected values are what it answered for `animation-timeline: scroll()` and `view()` with the same ranges.
 */

#include <cmath>
#include <limits>
#include <string>

#include <gtest/gtest.h>

#include "markup_test_support.h"

#include <ghoti.io/text/animation.h>

namespace {

GTEXT_Anim_Time T(double v) {
  return GTEXT_Anim_Time{true, v};
}

const GTEXT_Anim_Time kNone{false, 0};

/* the probe's scroller: 100 px of scrollport over 500 px of content (400 px of scroll), at an offset */
GTEXT_Anim_Scroll_Geometry scroller(double offset) {
  GTEXT_Anim_Scroll_Geometry g{};
  g.scrollable = true;
  g.scroll_offset = offset;
  g.scrollable_size = 500;
  g.container_size = 100;
  return g;
}

GTEXT_Anim_Timeline scroll_tl(double offset) {
  GTEXT_Anim_Timeline t{};
  t.kind = GTEXT_ANIM_TIMELINE_SCROLL;
  t.geometry.scroller = scroller(offset);
  return t;
}

/* the probe's subject: 50 px at 200 px from the start of the content, no insets */
GTEXT_Anim_Timeline view_tl(double offset, double inset_start = 0, double inset_end = 0) {
  GTEXT_Anim_Timeline t{};
  t.kind = GTEXT_ANIM_TIMELINE_VIEW;
  t.geometry.scroller = scroller(offset);
  t.geometry.has_subject = true;
  t.geometry.subject_start = 200;
  t.geometry.subject_size = 50;
  t.geometry.inset_start = inset_start;
  t.geometry.inset_end = inset_end;
  return t;
}

/* the geometry of a view timeline, kept alive for the call (a temporary's address is no argument) */
const GTEXT_Anim_View_Geometry * vg(double offset, double inset_start = 0, double inset_end = 0) {
  static thread_local GTEXT_Anim_Timeline keep[4];
  static thread_local int n = 0;
  keep[n % 4] = view_tl(offset, inset_start, inset_end);
  return &keep[n++ % 4].geometry;
}

const GTEXT_Anim_Timeline * tl(const GTEXT_Anim_Timeline & t) {
  static thread_local GTEXT_Anim_Timeline keep[4];
  static thread_local int n = 0;
  keep[n % 4] = t;
  return &keep[n++ % 4];
}

double pct(const GTEXT_Anim_Timeline & t) {
  const GTEXT_Anim_Time c = gtext_anim_timeline_time(&t);
  return c.resolved ? c.ms : std::nan("");
}

GTEXT_Anim_Range_Offset off(GTEXT_Anim_Range_Name name, double percent, double length = 0) {
  GTEXT_Anim_Range_Offset o{};
  o.name = name;
  o.percent = percent;
  o.length = length;
  return o;
}

const GTEXT_Anim_Range_Offset kNormal = [] {
  GTEXT_Anim_Range_Offset o{};
  o.normal = true;
  return o;
}();

}  // namespace

/* ---- scroll progress timelines ---- */

TEST(AnimTimeline, AScrollTimelineIsTheScrollOffsetOverTheScrollableDistance) {
  EXPECT_DOUBLE_EQ(pct(scroll_tl(0)), 0.0);
  EXPECT_DOUBLE_EQ(pct(scroll_tl(100)), 25.0);
  EXPECT_DOUBLE_EQ(pct(scroll_tl(200)), 50.0);
  EXPECT_DOUBLE_EQ(pct(scroll_tl(400)), 100.0);
  EXPECT_DOUBLE_EQ(pct(scroll_tl(500)), 125.0) << "the model does not clamp what the host measured (an overscroll)";
}

TEST(AnimTimeline, AScrollTimelineIsInactiveWithoutAScrollContainerOrWithoutOverflow) {
  GTEXT_Anim_Timeline t = scroll_tl(10);
  t.geometry.scroller.scrollable = false;
  EXPECT_FALSE(gtext_anim_timeline_time(&t).resolved) << "not a scroll container in the axis";
  t = scroll_tl(0);
  t.geometry.scroller.scrollable_size = 100;
  EXPECT_FALSE(gtext_anim_timeline_time(&t).resolved) << "the 0% and 100% positions coincide";
  t.geometry.scroller.scrollable_size = 50;
  EXPECT_FALSE(gtext_anim_timeline_time(&t).resolved) << "content smaller than the container: nothing to scroll";
  t = scroll_tl(0);
  t.geometry.scroller.scroll_offset = std::numeric_limits<double>::infinity();
  EXPECT_FALSE(gtext_anim_timeline_time(&t).resolved) << "an offset that is not a number is no geometry";
  EXPECT_FALSE(gtext_anim_timeline_time(nullptr).resolved);
}

/* ---- view progress timelines ---- */

TEST(AnimTimeline, AViewTimelineIsTheCoverRangeOfTheSubject) {
  /* cover: 100 .. 250 px (the box's start edge meets the end of the scrollport; its end edge meets the start): the probe's F lines */
  double lo, hi;
  ASSERT_TRUE(gtext_anim_view_range(vg(0), GTEXT_ANIM_RANGE_COVER, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 100);
  EXPECT_DOUBLE_EQ(hi, 250);
  EXPECT_NEAR(pct(view_tl(0)), -66.6667, 1e-3);
  EXPECT_NEAR(pct(view_tl(50)), -33.3333, 1e-3);
  EXPECT_DOUBLE_EQ(pct(view_tl(100)), 0.0);
  EXPECT_NEAR(pct(view_tl(150)), 33.3333, 1e-3);
  EXPECT_NEAR(pct(view_tl(200)), 66.6667, 1e-3);
  EXPECT_DOUBLE_EQ(pct(view_tl(250)), 100.0);
  EXPECT_NEAR(pct(view_tl(400)), 200.0, 1e-9) << "a view timeline goes past 100% when the subject has left";
}

TEST(AnimTimeline, TheNamedRangesOfAViewTimelineAreWhereTheSpecificationPutsTheirEdges) {
  /* the scrollport is [0,100], the box [200,250] - p: its start meets the end of the scrollport at p = 100, the end edge meets its end at 150, the start edges meet at 200, the box's end meets the start at 250 */
  struct { GTEXT_Anim_Range_Name name; double lo, hi; } expect[] = {
    {GTEXT_ANIM_RANGE_ENTIRE, 100, 250},
    {GTEXT_ANIM_RANGE_COVER, 100, 250},
    {GTEXT_ANIM_RANGE_CONTAIN, 150, 200},
    {GTEXT_ANIM_RANGE_ENTRY, 100, 150},
    {GTEXT_ANIM_RANGE_EXIT, 200, 250},
    {GTEXT_ANIM_RANGE_ENTRY_CROSSING, 100, 150},
    {GTEXT_ANIM_RANGE_EXIT_CROSSING, 200, 250},
  };
  for (const auto & e : expect) {
    double lo = -1, hi = -1;
    ASSERT_TRUE(gtext_anim_view_range(vg(0), e.name, &lo, &hi)) << e.name;
    EXPECT_DOUBLE_EQ(lo, e.lo) << e.name;
    EXPECT_DOUBLE_EQ(hi, e.hi) << e.name;
  }
}

TEST(AnimTimeline, ContainIsTheEarliestToTheLatestOfTheTwoPositionsWhereASubjectLargerThanTheScrollportCoversIt) {
  /* a 300 px subject at 200 in a 100 px scrollport: the end edges meet at 400, the start edges at 200: contain runs from the earliest (200) to the latest (400), and entry and entry-crossing differ */
  GTEXT_Anim_Timeline t = view_tl(0);
  t.geometry.subject_size = 300;
  double lo, hi;
  ASSERT_TRUE(gtext_anim_view_range(&t.geometry, GTEXT_ANIM_RANGE_CONTAIN, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 200);
  EXPECT_DOUBLE_EQ(hi, 400);
  ASSERT_TRUE(gtext_anim_view_range(&t.geometry, GTEXT_ANIM_RANGE_ENTRY, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 100);
  EXPECT_DOUBLE_EQ(hi, 200);
  ASSERT_TRUE(gtext_anim_view_range(&t.geometry, GTEXT_ANIM_RANGE_ENTRY_CROSSING, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 100);
  EXPECT_DOUBLE_EQ(hi, 400) << "the end edge of the box crosses the end of the scrollport last";
  ASSERT_TRUE(gtext_anim_view_range(&t.geometry, GTEXT_ANIM_RANGE_EXIT_CROSSING, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 200);
  EXPECT_DOUBLE_EQ(hi, 500);
}

TEST(AnimTimeline, TheInsetsMoveTheVisibilityRange) {
  double lo, hi;
  ASSERT_TRUE(gtext_anim_view_range(vg(0, 10, 20), GTEXT_ANIM_RANGE_COVER, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 120) << "an end inset of 20 makes the box meet the end of the range 20 px sooner: s - c + b";
  EXPECT_DOUBLE_EQ(hi, 240) << "a start inset of 10: s + z - a";
  EXPECT_TRUE(gtext_anim_view_range(vg(0, -50, -50), GTEXT_ANIM_RANGE_COVER, &lo, &hi)) << "an outset";
  EXPECT_DOUBLE_EQ(lo, 50);
  EXPECT_DOUBLE_EQ(hi, 300);
}

TEST(AnimTimeline, AViewTimelineIsInactiveWithoutASubjectAScrollContainerOrAnExtent) {
  GTEXT_Anim_Timeline t = view_tl(0);
  t.geometry.has_subject = false;
  EXPECT_FALSE(gtext_anim_timeline_time(&t).resolved);
  t = view_tl(0);
  t.geometry.scroller.scrollable = false;
  EXPECT_FALSE(gtext_anim_timeline_time(&t).resolved);
  t = view_tl(0);
  t.geometry.scroller.scrollable_size = 100;
  EXPECT_FALSE(gtext_anim_timeline_time(&t).resolved);
  t = view_tl(0);
  t.geometry.subject_size = -150 + 0;
  t.geometry.inset_start = 0;
  t.geometry.subject_size = 0;
  t.geometry.inset_end = 0;
  t.geometry.subject_start = 100;
  /* a box of no size at 100 with the scrollport of 100: cover is [0, 100]... the range itself is not empty */
  EXPECT_TRUE(gtext_anim_timeline_time(&t).resolved);
  t.geometry.inset_start = 0;
  t.geometry.inset_end = 100;
  t.geometry.subject_start = 100;
  t.geometry.subject_size = 0;
  /* cover start = s - c + b = 100, cover end = s + z - a = 100: the two positions coincide */
  EXPECT_FALSE(gtext_anim_timeline_time(&t).resolved);
  double lo, hi;
  EXPECT_FALSE(gtext_anim_view_range(vg(0), (GTEXT_Anim_Range_Name)99, &lo, &hi));
}

TEST(AnimTimeline, AScrollTimelineHasTheWholeTimelineAsItsOnlyRange) {
  double lo, hi;
  ASSERT_TRUE(gtext_anim_timeline_range(tl(scroll_tl(0)), GTEXT_ANIM_RANGE_ENTIRE, &lo, &hi));
  EXPECT_DOUBLE_EQ(lo, 0);
  EXPECT_DOUBLE_EQ(hi, 400);
  EXPECT_FALSE(gtext_anim_timeline_range(tl(scroll_tl(0)), GTEXT_ANIM_RANGE_COVER, &lo, &hi));
}

/* ---- the attachment range ---- */

TEST(AnimTimeline, AnAttachmentRangeOfPercentagesOfAScrollTimelineIsThosePercentages) {
  double s, e;
  ASSERT_TRUE(gtext_anim_timeline_attachment_range(tl(scroll_tl(0)), nullptr, nullptr, &s, &e));
  EXPECT_DOUBLE_EQ(s, 0);
  EXPECT_DOUBLE_EQ(e, 100);
  const GTEXT_Anim_Range_Offset a = off(GTEXT_ANIM_RANGE_ENTIRE, 20), b = off(GTEXT_ANIM_RANGE_ENTIRE, 80);
  ASSERT_TRUE(gtext_anim_timeline_attachment_range(tl(scroll_tl(0)), &a, &b, &s, &e));
  EXPECT_DOUBLE_EQ(s, 20) << "the probe's E: animation-range: 20% 80%";
  EXPECT_DOUBLE_EQ(e, 80);
  const GTEXT_Anim_Range_Offset px = off(GTEXT_ANIM_RANGE_ENTIRE, 0, 100);
  ASSERT_TRUE(gtext_anim_timeline_attachment_range(tl(scroll_tl(0)), &px, &kNormal, &s, &e));
  EXPECT_DOUBLE_EQ(s, 25) << "a length is a distance of scrolling: 100 px of 400";
  const GTEXT_Anim_Range_Offset back_a = off(GTEXT_ANIM_RANGE_ENTIRE, 80), back_b = off(GTEXT_ANIM_RANGE_ENTIRE, 20);
  ASSERT_TRUE(gtext_anim_timeline_attachment_range(tl(scroll_tl(0)), &back_a, &back_b, &s, &e));
  EXPECT_DOUBLE_EQ(s, 80);
  EXPECT_DOUBLE_EQ(e, 80) << "an end before the start is a range of no length at the start";
}

TEST(AnimTimeline, AnAttachmentRangeOfNamedRangesIsMeasuredInThePercentOfTheWholeTimeline) {
  double s, e;
  /* the probe's G: animation-range: entry, which is `entry 0% entry 100%`: 0% .. 33.3333% of the cover range */
  const GTEXT_Anim_Range_Offset a = off(GTEXT_ANIM_RANGE_ENTRY, 0), b = off(GTEXT_ANIM_RANGE_ENTRY, 100);
  ASSERT_TRUE(gtext_anim_timeline_attachment_range(tl(view_tl(0)), &a, &b, &s, &e));
  EXPECT_DOUBLE_EQ(s, 0);
  EXPECT_NEAR(e, 33.3333, 1e-3);
  /* the probe's H: animation-range: contain 10px exit 50%: 40% .. 83.3333% */
  const GTEXT_Anim_Range_Offset h1 = off(GTEXT_ANIM_RANGE_CONTAIN, 0, 10), h2 = off(GTEXT_ANIM_RANGE_EXIT, 50);
  ASSERT_TRUE(gtext_anim_timeline_attachment_range(tl(view_tl(0)), &h1, &h2, &s, &e));
  EXPECT_DOUBLE_EQ(s, 40);
  EXPECT_NEAR(e, 83.3333, 1e-3);
  /* a named range a scroll timeline does not have is `normal` */
  ASSERT_TRUE(gtext_anim_timeline_attachment_range(tl(scroll_tl(0)), &a, &b, &s, &e));
  EXPECT_DOUBLE_EQ(s, 0);
  EXPECT_DOUBLE_EQ(e, 100);
  GTEXT_Anim_Timeline off_tl = view_tl(0);
  off_tl.geometry.has_subject = false;
  EXPECT_FALSE(gtext_anim_timeline_attachment_range(&off_tl, &a, &b, &s, &e)) << "an inactive timeline has no range";
}

/* ---- normalizing the timing ---- */

TEST(AnimTimeline, TheTimingOfAnEffectOnAProgressBasedTimelineFillsTheTimeline) {
  GTEXT_Anim_Effect_Timing t = gtext_anim_timing_default(), n;
  t.duration_auto = false;
  t.duration = 1000;
  t.delay = 200;
  ASSERT_EQ(gtext_anim_timing_normalize(&t, 100, &n), GTEXT_ANIM_OK);
  EXPECT_NEAR(n.duration, 83.3333, 1e-3) << "the probe's B: 1s with a delay of 200ms is 83.3333% after 16.6667%";
  EXPECT_NEAR(n.delay, 16.6667, 1e-3);
  EXPECT_DOUBLE_EQ(n.end_delay, 0);
  EXPECT_FALSE(n.duration_auto);
  t = gtext_anim_timing_default();
  t.duration_auto = false;
  t.duration = 3000;
  t.delay = 1000;
  ASSERT_EQ(gtext_anim_timing_normalize(&t, 100, &n), GTEXT_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 75) << "the probe's J";
  EXPECT_DOUBLE_EQ(n.delay, 25);
  t = gtext_anim_timing_default();
  t.duration_auto = false;
  t.duration = 1000;
  t.delay = 200;
  t.end_delay = 300;
  t.iterations = 2;
  ASSERT_EQ(gtext_anim_timing_normalize(&t, 100, &n), GTEXT_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.delay, 200.0 / 2500 * 100);
  EXPECT_DOUBLE_EQ(n.duration, 1000.0 / 2500 * 100);
  EXPECT_DOUBLE_EQ(n.end_delay, 300.0 / 2500 * 100);
  EXPECT_DOUBLE_EQ(n.iterations, 2);
}

TEST(AnimTimeline, AnAutoDurationIsTheRangeDividedByTheIterationCountAndTheDelaysAreDropped) {
  GTEXT_Anim_Effect_Timing t = gtext_anim_timing_default(), n;
  t.delay = 200;
  t.end_delay = 50;
  t.iterations = 2;
  ASSERT_EQ(gtext_anim_timing_normalize(&t, 60, &n), GTEXT_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 30) << "the probe's C (two iterations) in a range of 60%";
  EXPECT_DOUBLE_EQ(n.delay, 0) << "\"it is not possible to mix time and proportions\"";
  EXPECT_DOUBLE_EQ(n.end_delay, 0);
  t.iterations = std::numeric_limits<double>::infinity();
  ASSERT_EQ(gtext_anim_timing_normalize(&t, 100, &n), GTEXT_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 0) << "the probe's D: an infinite count makes each iteration and the active duration zero";
  t.iterations = 0;
  ASSERT_EQ(gtext_anim_timing_normalize(&t, 100, &n), GTEXT_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 0);
}

TEST(AnimTimeline, ATimingWithNoProportionIsZeroAndABadDurationIsInvalid) {
  GTEXT_Anim_Effect_Timing t = gtext_anim_timing_default(), n;
  t.duration_auto = false;
  t.duration = 1000;
  t.iterations = std::numeric_limits<double>::infinity();
  t.delay = 10;
  ASSERT_EQ(gtext_anim_timing_normalize(&t, 100, &n), GTEXT_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 0) << "an infinite end time has no proportion";
  EXPECT_DOUBLE_EQ(n.delay, 0);
  t.iterations = 1;
  t.duration = 0;
  t.delay = 0;
  ASSERT_EQ(gtext_anim_timing_normalize(&t, 100, &n), GTEXT_ANIM_OK);
  EXPECT_DOUBLE_EQ(n.duration, 0) << "zero over zero";
  EXPECT_EQ(gtext_anim_timing_normalize(&t, -1, &n), GTEXT_ANIM_INVALID);
  EXPECT_EQ(gtext_anim_timing_normalize(&t, std::nan(""), &n), GTEXT_ANIM_INVALID);
  EXPECT_EQ(gtext_anim_timing_normalize(nullptr, 100, &n), GTEXT_ANIM_INVALID);
}

/* ---- an Animation on a progress-based timeline ---- */

namespace {

struct P {
  GTEXT_Anim_Animation * a = nullptr;
  explicit P(double duration = 1000, double iterations = 1) {
    EXPECT_EQ(gtext_anim_animation_new(nullptr, GTEXT_ANIM_TIMELINE_PROGRESS, &a), GTEXT_ANIM_OK);
    GTEXT_Anim_Effect_Timing t = gtext_anim_timing_default();
    if (duration >= 0) {
      t.duration_auto = false;
      t.duration = duration;
    }
    t.fill = GTEXT_ANIM_FILL_BOTH;
    t.iterations = iterations;
    EXPECT_EQ(gtext_anim_animation_set_effect(a, &t, kNone), GTEXT_ANIM_OK);
  }
  ~P() {
    gtext_anim_animation_free(a);
  }
  P(const P &) = delete;
  P & operator=(const P &) = delete;
  GTEXT_Anim_Animation_State st(GTEXT_Anim_Time now) const {
    GTEXT_Anim_Animation_State s;
    EXPECT_EQ(gtext_anim_animation_state(a, now, &s), GTEXT_ANIM_OK);
    return s;
  }
  /* the host's frame for this animation: the timeline's time is `now`; the animation aligns its start time and then runs its pending task */
  void frame(double now) {
    ASSERT_EQ(gtext_anim_animation_auto_align(a, T(now)), GTEXT_ANIM_OK);
    ASSERT_EQ(gtext_anim_animation_run_pending(a, T(now)), GTEXT_ANIM_OK);
  }
  void play(double now) {
    ASSERT_EQ(gtext_anim_animation_play(a, T(now)), GTEXT_ANIM_OK);
    frame(now);
  }
};

std::string g(const GTEXT_Anim_Time & t) {
  if (!t.resolved) {
    return "null";
  }
  char b[48];
  snprintf(b, sizeof b, "%g", std::round(t.ms * 1000) / 1000 + 0.0);
  return b;
}

std::string state(const P & p, double now) {
  const auto s = p.st(T(now));
  const char * names[] = {"idle", "running", "paused", "finished"};
  return std::string(names[s.play_state]) + " cur=" + g(s.current_time) + " start=" + g(s.start_time);
}

}  // namespace

TEST(AnimTimeline, ARunningScrollAnimationFollowsTheTimelineAndFinishesAtItsEnd) {
  /* the probe's A: duration auto fills the timeline: 0%, 25%, 50% and a finished animation at 100% */
  P p(-1);
  p.play(0);
  EXPECT_EQ(state(p, 0), "running cur=0 start=0");
  EXPECT_EQ(state(p, 25), "running cur=25 start=0");
  EXPECT_EQ(state(p, 50), "running cur=50 start=0");
  EXPECT_EQ(p.st(T(50)).effect_end, 100.0);
  EXPECT_EQ(state(p, 100), "finished cur=100 start=0");
  EXPECT_DOUBLE_EQ(p.st(T(50)).overall_progress, 0.5);
}

TEST(AnimTimeline, AFinishedScrollAnimationHoldsItsEndWhenTheTimelineGoesOnPastIt) {
  /* a view timeline reaches 200%: the probe's F at scrollTop 400 answers a current time of 100% */
  P p(-1);
  p.play(0);
  ASSERT_EQ(gtext_anim_animation_update_finished(p.a, T(66.667)), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_update_finished(p.a, T(200)), GTEXT_ANIM_OK);
  EXPECT_EQ(state(p, 200), "finished cur=100 start=0");
  ASSERT_EQ(gtext_anim_animation_update_finished(p.a, T(300)), GTEXT_ANIM_OK);
  p.frame(300);
  EXPECT_EQ(state(p, 300), "finished cur=100 start=0") << "aligning again does not lose the held end";
}

TEST(AnimTimeline, PlayingAFinishedScrollAnimationDoesNotRewindItOnAProgressBasedTimeline) {
  /* the previous current time is the hold time ("Set the animation's hold time to previous current time"), and no seek: the animation stays at the end the timeline is still at */
  P p(-1);
  p.play(0);
  EXPECT_EQ(state(p, 100), "finished cur=100 start=0");
  ASSERT_EQ(gtext_anim_animation_play(p.a, T(100)), GTEXT_ANIM_OK);
  EXPECT_TRUE(p.st(T(100)).pending);
  EXPECT_EQ(state(p, 100), "finished cur=100 start=null") << "the hold time of the end, and no rewind";
  p.frame(100);
  EXPECT_EQ(state(p, 100), "finished cur=100 start=0");
  EXPECT_FALSE(p.st(T(100)).pending);
  /* and when the timeline has gone back, it is at the timeline's own place again */
  ASSERT_EQ(gtext_anim_animation_play(p.a, T(30)), GTEXT_ANIM_OK);
  p.frame(30);
  EXPECT_EQ(state(p, 30), "running cur=30 start=0");
}

TEST(AnimTimeline, AnAttachmentRangeShiftsTheStartTimeAndNarrowsTheEffect) {
  /* the probe's E: animation-range: 20% 80% gives a start time of 20%, a current time of -20% at the top and a finished animation at 60% */
  P p(-1);
  ASSERT_EQ(gtext_anim_animation_set_attachment_range(p.a, 20, 80, T(0)), GTEXT_ANIM_OK);
  p.play(0);
  EXPECT_EQ(state(p, 0), "running cur=-20 start=20");
  EXPECT_EQ(p.st(T(0)).effect_end, 60.0);
  EXPECT_EQ(state(p, 5 + 20), "running cur=5 start=20");
  EXPECT_EQ(state(p, 50), "running cur=30 start=20");
  EXPECT_EQ(state(p, 80), "finished cur=60 start=20");
  GTEXT_Anim_Effect_Timing u;
  ASSERT_EQ(gtext_anim_animation_used_timing(p.a, &u), GTEXT_ANIM_OK);
  EXPECT_DOUBLE_EQ(u.duration, 60) << "the effect plays over the range";
  GTEXT_Anim_Effect_Timing specified;
  ASSERT_EQ(gtext_anim_animation_get_timing(p.a, &specified), GTEXT_ANIM_OK);
  EXPECT_TRUE(specified.duration_auto) << "getTiming() is what the author gave";
}

TEST(AnimTimeline, ANegativePlaybackRateAlignsTheStartTimeWithTheEndOfTheRange) {
  P p(-1);
  ASSERT_EQ(gtext_anim_animation_set_attachment_range(p.a, 20, 80, T(0)), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_playback_rate(p.a, -1, T(0)), GTEXT_ANIM_OK);
  p.play(0);
  EXPECT_EQ(p.st(T(0)).start_time.ms, 80.0) << "scroll-timelines/play-animation.html: a negative playback rate aligns with the end";
}

TEST(AnimTimeline, TheDelaysOfAScriptEffectAreProportionsOfTheRange) {
  /* the probe's B at a scroll position of 50%: (50 - 16.6667) / 83.3333 = 0.4 of the way through the effect */
  P p(1000);
  GTEXT_Anim_Effect_Timing t = gtext_anim_timing_default();
  t.duration_auto = false;
  t.duration = 1000;
  t.delay = 200;
  t.fill = GTEXT_ANIM_FILL_BOTH;
  ASSERT_EQ(gtext_anim_animation_set_effect(p.a, &t, kNone), GTEXT_ANIM_OK);
  p.play(0);
  GTEXT_Anim_Effect_Timing u;
  ASSERT_EQ(gtext_anim_animation_used_timing(p.a, &u), GTEXT_ANIM_OK);
  GTEXT_Anim_Computed_Timing c;
  ASSERT_EQ(gtext_anim_computed_timing(&u, p.st(T(50)).current_time, 1, false, &c), GTEXT_ANIM_OK);
  EXPECT_NEAR(c.progress, 0.4, 1e-9);
  EXPECT_NEAR(p.st(T(50)).effect_end, 100.0, 1e-9);
}

TEST(AnimTimeline, APausedScrollAnimationKeepsItsTimeAndAnAnimationThatPlaysAgainAlignsAgain) {
  /* the probe's p1 lines: a pause at 50% holds 50%; play() again is pending and, once the timeline updates, the start time is the start of the range again */
  P p(-1);
  p.play(0);
  ASSERT_EQ(gtext_anim_animation_pause(p.a, T(50)), GTEXT_ANIM_OK);
  EXPECT_EQ(state(p, 50), "paused cur=50 start=0") << "a pause-pending animation still has its start time";
  p.frame(50);
  EXPECT_EQ(state(p, 50), "paused cur=50 start=null");
  ASSERT_EQ(gtext_anim_animation_play(p.a, T(50)), GTEXT_ANIM_OK);
  EXPECT_EQ(state(p, 50), "running cur=50 start=null");
  EXPECT_TRUE(p.st(T(50)).pending);
  p.frame(50);
  EXPECT_EQ(state(p, 50), "running cur=50 start=0");
  EXPECT_FALSE(p.st(T(50)).pending);
}

TEST(AnimTimeline, TheTimelineMovingWhileAPausedAnimationPlaysAgainIsAlignedToTheRangeNotToTheHeldTime) {
  /* paused at 50%, the timeline goes to 10%, play(): the pending task makes a start time of 10 - 50 (WA1), the alignment makes it 0: the current time becomes the timeline's own, 10% */
  P p(-1);
  p.play(0);
  ASSERT_EQ(gtext_anim_animation_pause(p.a, T(50)), GTEXT_ANIM_OK);
  p.frame(50);
  ASSERT_EQ(gtext_anim_animation_play(p.a, T(10)), GTEXT_ANIM_OK);
  p.frame(10);
  EXPECT_EQ(state(p, 10), "running cur=10 start=0");
}

TEST(AnimTimeline, FinishAndReverseOnAProgressBasedTimelineAreTheProbesNumbers) {
  /* from the probe: reverse at 50% is pending, then the start time is 100% (the ready time minus the held time over the negative rate), and finish() ends the effect at 0% with a start time of 50% */
  P p(-1);
  p.play(0);
  ASSERT_EQ(gtext_anim_animation_pause(p.a, T(50)), GTEXT_ANIM_OK);
  p.frame(50);
  ASSERT_EQ(gtext_anim_animation_play(p.a, T(50)), GTEXT_ANIM_OK);
  p.frame(50);
  ASSERT_EQ(gtext_anim_animation_reverse(p.a, T(50)), GTEXT_ANIM_OK);
  EXPECT_TRUE(p.st(T(50)).pending);
  ASSERT_EQ(gtext_anim_animation_run_pending(p.a, T(50)), GTEXT_ANIM_OK);
  EXPECT_EQ(state(p, 50), "running cur=50 start=100");
  ASSERT_EQ(gtext_anim_animation_finish(p.a, T(50)), GTEXT_ANIM_OK);
  EXPECT_EQ(state(p, 50), "finished cur=0 start=50");
  ASSERT_EQ(gtext_anim_animation_cancel(p.a, T(50)), GTEXT_ANIM_OK);
  EXPECT_EQ(state(p, 50), "idle cur=null start=null");
  EXPECT_FALSE(p.st(T(50)).auto_align);
}

TEST(AnimTimeline, SettingTheStartTimeOrTheCurrentTimeEndsTheAutoAlignment) {
  P p(-1);
  ASSERT_EQ(gtext_anim_animation_play(p.a, T(0)), GTEXT_ANIM_OK);
  ASSERT_TRUE(p.st(T(0)).auto_align);
  ASSERT_EQ(gtext_anim_animation_set_start_time(p.a, T(10), T(0)), GTEXT_ANIM_OK) << "scroll-timelines/play-animation.html: a start time set while play is pending is kept";
  EXPECT_FALSE(p.st(T(0)).auto_align);
  p.frame(0);
  EXPECT_EQ(state(p, 0), "running cur=-10 start=10");
  P q(-1);
  ASSERT_EQ(gtext_anim_animation_play(q.a, T(0)), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_current_time(q.a, T(10), T(0)), GTEXT_ANIM_OK);
  EXPECT_FALSE(q.st(T(0)).auto_align);
  q.frame(0);
  EXPECT_EQ(state(q, 0), "running cur=10 start=-10") << "a current time set while play is pending is kept";
}

TEST(AnimTimeline, AnInactiveTimelineKeepsTheAnimationPendingAndAlignsNothing) {
  P p(-1);
  ASSERT_EQ(gtext_anim_animation_play(p.a, kNone), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_auto_align(p.a, kNone), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_run_pending(p.a, kNone), GTEXT_ANIM_OK);
  EXPECT_TRUE(p.st(kNone).pending);
  EXPECT_FALSE(p.st(kNone).start_time.resolved);
  EXPECT_EQ(p.st(kNone).play_state, GTEXT_ANIM_PLAY_RUNNING);
  p.frame(0);
  EXPECT_FALSE(p.st(T(0)).pending) << "the timeline became active";
}

TEST(AnimTimeline, MovingAnAnimationToAProgressBasedTimelineAlignsItAndKeepsItsProgress) {
  /* a running animation on the document timeline moves to a scroll timeline: it has a pending play task and no start time until the update; a finished one the same */
  GTEXT_Anim_Animation * a = nullptr;
  ASSERT_EQ(gtext_anim_animation_new(nullptr, GTEXT_ANIM_TIMELINE_DOCUMENT, &a), GTEXT_ANIM_OK);
  GTEXT_Anim_Effect_Timing t = gtext_anim_timing_default();
  t.duration_auto = false;
  t.duration = 1000;
  ASSERT_EQ(gtext_anim_animation_set_effect(a, &t, kNone), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_play(a, T(0)), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_run_pending(a, T(0)), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_timeline_at(a, GTEXT_ANIM_TIMELINE_PROGRESS, false, T(300), T(40)), GTEXT_ANIM_OK);
  GTEXT_Anim_Animation_State s;
  ASSERT_EQ(gtext_anim_animation_state(a, T(40), &s), GTEXT_ANIM_OK);
  EXPECT_TRUE(s.pending);
  EXPECT_TRUE(s.auto_align);
  EXPECT_FALSE(s.start_time.resolved);
  EXPECT_EQ(s.timeline, GTEXT_ANIM_TIMELINE_PROGRESS);
  EXPECT_EQ(s.effect_end, 100.0);
  ASSERT_EQ(gtext_anim_animation_auto_align(a, T(40)), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_run_pending(a, T(40)), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_state(a, T(40), &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.current_time.ms, 40.0);
  EXPECT_EQ(s.start_time.ms, 0.0);
  /* the same timeline again is no change (same object); another timeline of the kind is one */
  ASSERT_EQ(gtext_anim_animation_set_timeline_at(a, GTEXT_ANIM_TIMELINE_PROGRESS, true, T(40), T(70)), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_state(a, T(70), &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.start_time.ms, 0.0);
  ASSERT_EQ(gtext_anim_animation_set_timeline_at(a, GTEXT_ANIM_TIMELINE_PROGRESS, false, T(40), T(70)), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_state(a, T(70), &s), GTEXT_ANIM_OK);
  EXPECT_FALSE(s.start_time.resolved) << "another scroll timeline: aligned again";
  EXPECT_TRUE(s.pending);
  gtext_anim_animation_free(a);
}

TEST(AnimTimeline, AnAnimationKeepsTheAddressOfItsTimelineAndFollowsItsGeometryWithoutBeingTold) {
  GTEXT_Anim_Timeline tl = scroll_tl(0);
  GTEXT_Anim_Animation * a = nullptr;
  ASSERT_EQ(gtext_anim_animation_new(nullptr, GTEXT_ANIM_TIMELINE_NONE, &a), GTEXT_ANIM_OK);
  GTEXT_Anim_Effect_Timing t = gtext_anim_timing_default();
  t.duration_auto = false;
  t.duration = 1000;
  ASSERT_EQ(gtext_anim_animation_set_effect(a, &t, kNone), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_animation_progress_timeline(a), nullptr);
  ASSERT_EQ(gtext_anim_animation_attach_timeline(a, &tl, nullptr, nullptr, kNone), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_animation_progress_timeline(a), &tl) << "`animation.timeline` is the object that was given";
  ASSERT_EQ(gtext_anim_animation_play(a, kNone), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_timeline_updated(a), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_run_pending(a, kNone), GTEXT_ANIM_OK);
  tl.geometry.scroller.scroll_offset = 100;
  GTEXT_Anim_Animation_State s;
  ASSERT_EQ(gtext_anim_animation_state(a, kNone, &s), GTEXT_ANIM_OK) << "the `now` of the caller is not read";
  EXPECT_EQ(s.current_time.ms, 25.0);
  EXPECT_EQ(s.play_state, GTEXT_ANIM_PLAY_RUNNING);
  tl.geometry.scroller.scrollable = false;
  ASSERT_EQ(gtext_anim_animation_state(a, T(7), &s), GTEXT_ANIM_OK);
  EXPECT_FALSE(s.current_time.resolved) << "an inactive timeline has no current time";
  ASSERT_EQ(gtext_anim_animation_detach_timeline(a, GTEXT_ANIM_TIMELINE_NONE, kNone), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_animation_progress_timeline(a), nullptr);
  EXPECT_EQ(gtext_anim_animation_attach_timeline(a, nullptr, nullptr, nullptr, kNone), GTEXT_ANIM_INVALID);
  gtext_anim_animation_free(a);
}

TEST(AnimTimeline, ATimeThatIsNotThePercentageOfAProgressBasedTimelineIsATypeError) {
  P p;
  EXPECT_EQ(gtext_anim_animation_validate_time(p.a, true), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_animation_validate_time(p.a, false), GTEXT_ANIM_TYPE_ERROR);
  GTEXT_Anim_Animation * d = nullptr;
  ASSERT_EQ(gtext_anim_animation_new(nullptr, GTEXT_ANIM_TIMELINE_DOCUMENT, &d), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_animation_validate_time(d, false), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_animation_validate_time(d, true), GTEXT_ANIM_TYPE_ERROR);
  EXPECT_EQ(gtext_anim_animation_validate_time(nullptr, true), GTEXT_ANIM_INVALID);
  gtext_anim_animation_free(d);
}

TEST(AnimTimeline, TheOverallProgressIsTheCurrentTimeOverTheEffectEndClamped) {
  P p(-1);
  GTEXT_Anim_Animation_State s = p.st(T(0));
  EXPECT_FALSE(s.has_overall_progress) << "no current time: null";
  p.play(0);
  EXPECT_DOUBLE_EQ(p.st(T(25)).overall_progress, 0.25);
  P z(0);
  z.play(0);
  EXPECT_EQ(p.st(T(0)).has_overall_progress, true);
  EXPECT_DOUBLE_EQ(z.st(T(0)).overall_progress, 1.0) << "an effect end of zero is 1 for a time that is not negative";
  P q(-1, 2);
  ASSERT_EQ(gtext_anim_animation_set_attachment_range(q.a, 0, 100, T(0)), GTEXT_ANIM_OK);
  q.play(0);
  EXPECT_DOUBLE_EQ(q.st(T(100)).overall_progress, 1.0);
}

/* ---- the lookup of a named timeline ---- */

namespace {

/* a tree: 0 is the root; 1 and 2 are its children; 3 and 4 are the children of 1; the timelines are what each node defines, the scope what each scopes */
struct Tree {
  int parent[6] = {-1, 0, 0, 1, 1, 2};
  std::string defines[6];
  std::string scopes[6];
};

const void * node(intptr_t i) {
  return reinterpret_cast<const void *>(i + 1);
}
intptr_t index_of(const void * p) {
  return reinterpret_cast<intptr_t>(p) - 1;
}

GTEXT_Anim_Scope_Host host_of(Tree & t) {
  GTEXT_Anim_Scope_Host h{};
  h.host = &t;
  h.parent = [](void * ctx, const void * e) -> const void * {
    const int p = static_cast<Tree *>(ctx)->parent[index_of(e)];
    return p < 0 ? nullptr : node(p);
  };
  h.defines = [](void * ctx, const void * e, const char * n, size_t l) { return static_cast<Tree *>(ctx)->defines[index_of(e)] == std::string(n, l); };
  h.scopes = [](void * ctx, const void * e, const char * n, size_t l) { return static_cast<Tree *>(ctx)->scopes[index_of(e)] == std::string(n, l); };
  h.last_defined_below = [](void * ctx, const void * e, const char * n, size_t l) -> const void * {
    Tree * t = static_cast<Tree *>(ctx);
    const void * found = nullptr;
    for (int i = 0; i < 6; i++) {
      for (int p = t->parent[i]; p >= 0; p = t->parent[p]) {
        if (p == index_of(e) && t->defines[i] == std::string(n, l)) {
          found = node(i);   /* the nodes are numbered in flat tree order here */
        }
      }
    }
    return found;
  };
  return h;
}

}  // namespace

TEST(AnimTimeline, ANamedTimelineIsFoundOnTheElementItselfFirst) {
  Tree t;
  t.defines[3] = "--a";
  t.defines[4] = "--a";
  const GTEXT_Anim_Scope_Host h = host_of(t);
  EXPECT_EQ(index_of(gtext_anim_timeline_lookup(&h, node(3), "--a", 3)), 3);
  EXPECT_EQ(index_of(gtext_anim_timeline_lookup(&h, node(4), "--a", 3)), 4);
}

TEST(AnimTimeline, ANamedTimelineIsGlobalByDefaultAndTheLastOneInTreeOrderWins) {
  Tree t;
  t.defines[3] = "--a";
  t.defines[5] = "--a";
  const GTEXT_Anim_Scope_Host h = host_of(t);
  /* element 4 defines nothing: it asks its parent (1), then the root, the document element, which takes the last defined in flat tree order among all its descendants */
  EXPECT_EQ(index_of(gtext_anim_timeline_lookup(&h, node(4), "--a", 3)), 5);
  EXPECT_EQ(index_of(gtext_anim_timeline_lookup(&h, node(2), "--a", 3)), 5);
  EXPECT_EQ(gtext_anim_timeline_lookup(&h, node(4), "--b", 3), nullptr) << "no timeline of that name: an inactive timeline";
}

TEST(AnimTimeline, TimelineScopeLimitsAnElementsNameToItsOwnSubtree) {
  Tree t;
  t.defines[3] = "--a";
  t.defines[5] = "--a";
  t.scopes[1] = "--a";
  const GTEXT_Anim_Scope_Host h = host_of(t);
  EXPECT_EQ(index_of(gtext_anim_timeline_lookup(&h, node(4), "--a", 3)), 3) << "the lookup of node 4 ends at node 1, which scopes the name";
  EXPECT_EQ(index_of(gtext_anim_timeline_lookup(&h, node(2), "--a", 3)), 5) << "the other branch still finds the last one of the document";
  Tree u;
  u.defines[5] = "--a";
  u.scopes[1] = "--a";
  const GTEXT_Anim_Scope_Host g = host_of(u);
  EXPECT_EQ(gtext_anim_timeline_lookup(&g, node(4), "--a", 3), nullptr) << "a scoped name is not looked for outside the scope";
}

TEST(AnimTimeline, TheLookupRefusesWhatItCannotAnswer) {
  Tree t;
  const GTEXT_Anim_Scope_Host h = host_of(t);
  EXPECT_EQ(gtext_anim_timeline_lookup(nullptr, node(1), "--a", 3), nullptr);
  EXPECT_EQ(gtext_anim_timeline_lookup(&h, nullptr, "--a", 3), nullptr);
  EXPECT_EQ(gtext_anim_timeline_lookup(&h, node(1), nullptr, 0), nullptr);
  GTEXT_Anim_Scope_Host broken = h;
  broken.parent = nullptr;
  EXPECT_EQ(gtext_anim_timeline_lookup(&broken, node(1), "--a", 3), nullptr);
}
