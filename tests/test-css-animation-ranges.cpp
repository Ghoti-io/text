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
 * The keyframes attached to named timeline ranges (`entry 20%` in `@keyframes`; css_keyframes.h, css_style.h), against Scroll-driven Animations 1, "Named Timeline Range Keyframe Selectors" and "Finite
 * Timeline Calculations", and CSS Animations 2, "Processing Keyframes" ("computed keyframe order", "used keyframe order"). The geometry is that of tests/test-anim-timeline.cpp, where the numbers were
 * recorded in Chromium 156: a scroll container of 100 px over 500 px of content and a subject of 50 px at 200 px. Its `cover` range is the scroll offsets 100 to 250 (150 px: `entry` is the first third,
 * `contain` the second and `exit` the third, in the percent of `cover`).
 */

#include <cmath>
#include <map>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "css_compute_test_support.h"
#include "css_test_support.h"
#include "markup_test_support.h"

using namespace cmp;

namespace {

struct Frames {
  css_test::Parsed parsed;
  GTEXT_CSS_Atrule_Set * set = nullptr;
  explicit Frames(const std::string & css) {
    GTEXT_CSS_Atrule_Set_Options o = gtext_css_atrule_set_options_default();
    EXPECT_EQ(gtext_css_atrule_set_new(R(), &o, &set), GTEXT_CSS_OK);
    css_test::parse_into(parsed, gtext_css_parse_stylesheet, css.c_str());
    EXPECT_EQ(gtext_css_atrule_set_add_tree(set, parsed.tree), GTEXT_CSS_OK);
    EXPECT_EQ(gtext_css_atrule_set_freeze(set), GTEXT_CSS_OK);
  }
  Frames(const Frames &) = delete;
  Frames & operator=(const Frames &) = delete;
  ~Frames() {
    gtext_css_atrule_set_free(set);
  }
};

Context & shared_context() {
  static Context ctx(R());
  return ctx;
}

/// What the host measures: a view timeline, the scroll timeline, or none; and the progress of the animation in it, as a fraction of its attachment range (the host's `time` is that, in percent, over the range).
struct Host {
  enum Kind { VIEW, SCROLL, NONE } kind = VIEW;
  double progress = 0.0;                 ///< The animation's time in its range, as a fraction of the range.
  double range_length = 100.0;
  double doc_ms = 0.0;                   ///< The time of an effect on the document timeline.
  size_t asked = 0;
  static GTEXT_CSS_Status clock(void * user, GTEXT_CSS_Element_Handle, const GTEXT_CSS_Selector_List *, const GTEXT_CSS_Anim_Effect *, double * ms, bool * known) {
    *ms = static_cast<Host *>(user)->doc_ms;
    *known = true;
    return GTEXT_CSS_OK;
  }
  static GTEXT_Anim_Timeline view_timeline() {
    GTEXT_Anim_Timeline t{};
    t.kind = GTEXT_ANIM_TIMELINE_VIEW;
    t.geometry.scroller = {true, 0, 500, 100};
    t.geometry.has_subject = true;
    t.geometry.subject_start = 200;
    t.geometry.subject_size = 50;
    return t;
  }
  static GTEXT_CSS_Status call(void * user, GTEXT_CSS_Element_Handle, const GTEXT_CSS_Selector_List *, const GTEXT_CSS_Anim_Effect *, GTEXT_CSS_Anim_Progress * out) {
    Host * self = static_cast<Host *>(user);
    self->asked++;
    if (self->kind == NONE) {
      return GTEXT_CSS_OK;
    }
    out->known = true;
    out->range_length = self->range_length;
    out->time = self->progress * self->range_length;
    out->has_timeline = true;
    out->timeline = view_timeline();
    if (self->kind == SCROLL) {
      out->timeline.kind = GTEXT_ANIM_TIMELINE_SCROLL;
    }
    return GTEXT_CSS_OK;
  }
};

struct Sampled {
  Context & ctx = shared_context();
  Frames frames;
  Host host;
  GTEXT_CSS_Style_Animation animation{};
  GTEXT_CSS_Computed_Style * style = nullptr;
  GTEXT_CSS_Status status = GTEXT_CSS_E_INTERNAL;
  GTEXT_CSS_Compute_Result result{};
  /// `decls` are the element's declarations; `progress` the time of its animation in its range, as a fraction of it.
  Sampled(const std::string & keyframes, const std::string & decls, double progress, Host::Kind kind = Host::VIEW, double doc_ms = 0.0) : frames(keyframes) {
    host.progress = progress;
    host.kind = kind;
    host.doc_ms = doc_ms;
    animation.size = sizeof animation;
    animation.keyframes = frames.set;
    animation.user = &host;
    animation.progress = &Host::call;
    animation.current_time = &Host::clock;
    GTEXT_CSS_Style_Options o{};
    o.animation = &animation;
    GTEXT_CSS_Style_Entry entry;
    std::memset(&entry, 0, sizeof entry);
    entry.keys.origin = GTEXT_CSS_ORIGIN_AUTHOR;
    entry.text = {decls.data(), decls.size()};
    status = gtext_css_style_compute(ctx.c, nullptr, nullptr, &entry, 1, &o, &style, &result);
  }
  Sampled(const Sampled &) = delete;
  Sampled & operator=(const Sampled &) = delete;
  ~Sampled() {
    gtext_css_computed_free(style);
  }
  std::string value(const std::string & property) const {
    if (!style) {
      return "<no style>";
    }
    const GTEXT_CSS_Value * root = gtext_css_computed_root(style, find(R(), property));
    if (!root) {
      return "<none>";
    }
    char * out = nullptr;
    size_t n = 0;
    if (gtext_css_serialize_value_buffer(root, nullptr, &out, &n) != GTEXT_CSS_OK) {
      return "<error>";
    }
    std::string text(out, n);
    gtext_css_serialize_buffer_free(nullptr, out);
    return text;
  }
  double number(const std::string & property) const {
    return std::strtod(value(property).c_str(), nullptr);
  }
};

const char * kInOut = "@keyframes k { entry 0% { opacity: 0 } entry 100% { opacity: 1 } exit 0% { opacity: 1 } exit 100% { opacity: 0 } }";
const char * kFill = "animation: k 1s linear both; animation-timeline: view(); ";

/* "In this example the range information is included directly in the @keyframes rule": the whole of the view timeline is the animation's, `entry` is its first third and `exit` its last. */
TEST(CssAnimationRanges, KeyframesAttachedToEntryAndExitAreAtTheThirdsOfTheCoverRange) {
  struct Row { double progress; double opacity; };
  for (const Row & r : std::vector<Row>{{0.0, 0.0}, {1.0 / 6.0, 0.5}, {1.0 / 3.0, 1.0}, {0.5, 1.0}, {2.0 / 3.0, 1.0}, {5.0 / 6.0, 0.5}, {1.0, 0.0}}) {
    Sampled s(kInOut, kFill, r.progress);
    ASSERT_EQ(s.status, GTEXT_CSS_OK);
    EXPECT_NEAR(s.number("opacity"), r.opacity, 1e-9) << r.progress;
  }
}

/* "If the timeline does not have a corresponding named timeline range, then any keyframes attached to points on that named timeline range are ignored": a scroll timeline has the whole timeline and no more, and
   the document timeline has none. What the other keyframes say stands, and a property only the ignored keyframes set has no effect (no `from` and `to` are made for it). */
TEST(CssAnimationRanges, ATimelineWithoutTheRangeIgnoresTheKeyframesAttachedToIt) {
  const std::string keyframes = "@keyframes k { from { opacity: 0 } entry 50% { opacity: 0.9; width: 99px } to { opacity: 1 } }";
  Sampled view(keyframes, kFill, 0.25);
  EXPECT_NEAR(view.number("opacity"), 0.91, 1e-9) << "the view timeline has `entry`: `entry 50%` is at 1/6 of the animation, and 0.25 is a tenth of the way from there (0.9) to the `to` keyframe (1)";
  Sampled scroll(keyframes, "animation: k 1s linear both; animation-timeline: scroll(); ", 0.25, Host::SCROLL);
  ASSERT_EQ(scroll.status, GTEXT_CSS_OK);
  EXPECT_NEAR(scroll.number("opacity"), 0.25, 1e-9) << "`from` to `to` only";
  EXPECT_EQ(scroll.value("width"), "auto") << "only the ignored keyframe sets it: not animated";
  Sampled document(keyframes, "animation: k 1s linear both", 0.0, Host::NONE, 250.0);
  ASSERT_EQ(document.status, GTEXT_CSS_OK);
  EXPECT_NEAR(document.number("opacity"), 0.25, 1e-9) << "the document timeline: `from` to `to`, the keyframe attached to a range is not reachable";
  EXPECT_EQ(document.value("width"), "auto") << "and the property only it sets is not animated";
}

/* Where the keyframes are, in the animation's attachment range: "contain 0%" to "contain 100%" is the animation, `cover` is outside it at -100% and 200% ("view-timeline-keyframe-boundary-interpolation.html":
   an opacity of 1/3 at the start, 0.5 in the middle and 2/3 at the end). A property that has no keyframe at or before 0% gets the underlying value there. */
TEST(CssAnimationRanges, KeyframesOutsideTheAnimationsIntervalContinueTheLine) {
  const std::string keyframes = "@keyframes k { cover 0% { opacity: 0; margin-left: 0px } cover 100% { opacity: 1; margin-right: 0px } }";
  const std::string decls = "margin: 10px; animation: k auto linear both; animation-timeline: view(); animation-range: contain 0% contain 100%";
  struct Row { double progress; double opacity; double left; double right; };
  for (const Row & r : std::vector<Row>{{0.0, 1.0 / 3.0, 5.0, 10.0}, {0.5, 0.5, 7.5, 7.5}, {1.0, 2.0 / 3.0, 10.0, 5.0}}) {
    Sampled s(keyframes, decls, r.progress);
    ASSERT_EQ(s.status, GTEXT_CSS_OK);
    EXPECT_NEAR(s.number("opacity"), r.opacity, 1e-6) << r.progress;
    EXPECT_NEAR(s.number("margin-left"), r.left, 1e-6) << r.progress;
    EXPECT_NEAR(s.number("margin-right"), r.right, 1e-6) << r.progress;
  }
}

/* "breaking ties by using the computed keyframe order": the keyframes that have a percentage come first, so at a place where a ranged keyframe and a percentage keyframe meet the ranged one is the later of the two. */
TEST(CssAnimationRanges, KeyframesAtOnePlaceAreInTheComputedOrderPercentagesFirst) {
  const std::string keyframes = "@keyframes k { contain 50% { opacity: 0.9 } 50% { opacity: 0.2 } }";   /* `contain 50%` is at 50% of the cover range: 100 + 150 * 0.5 = 175 px */
  Sampled before(keyframes, kFill, 0.25);
  Sampled after(keyframes, kFill, 0.75);
  ASSERT_EQ(before.status, GTEXT_CSS_OK);
  EXPECT_EQ(before.value("opacity"), "0.6") << "between the first keyframe (the underlying 1) and the first of the two (0.2)";
  EXPECT_EQ(after.value("opacity"), "0.95") << "between the last of the two (0.9) and the last keyframe (the underlying 1)";
}

/* "Group together all keyframe-block declarations that share the same specified keyframe-selector": two blocks for `entry 100%` are one keyframe, the later declaration of a property winning. */
TEST(CssAnimationRanges, BlocksForTheSamePointAreOneKeyframe) {
  const std::string keyframes = "@keyframes k { entry 0% { opacity: 0; width: 0px } entry 100% { opacity: 1 } entry 100% { opacity: 0.5; width: 20px } }";
  Sampled s(keyframes, kFill, 0.2);
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  EXPECT_NEAR(s.number("opacity"), 0.3, 1e-9) << "0.6 of the way from 0 to the merged keyframe's 0.5";
  EXPECT_NEAR(s.number("width"), 12.0, 1e-9) << "and from 0px to its 20px";
}

/* A keyframe with its own timing function is another keyframe from one with the animation's, though it is at the same point. */
TEST(CssAnimationRanges, KeyframesWithDifferentTimingFunctionsAtOnePointAreTwo) {
  const std::string keyframes = "@keyframes k { entry 0% { opacity: 0 } entry 100% { opacity: 0.5 } entry 100% { opacity: 1; animation-timing-function: steps(1, end) } }";
  Sampled s(keyframes, kFill, 1.0 / 6.0);
  EXPECT_EQ(s.value("opacity"), "0.25") << "to the first of the two at 1/3";
  Sampled after(keyframes, kFill, 0.5);
  EXPECT_EQ(after.value("opacity"), "1") << "the second is the last at its place; the generated `to` is the underlying 1";
}

/* A zero-length attachment range has no place to put the keyframes in. */
TEST(CssAnimationRanges, ARangeOfNoLengthPlacesNothing) {
  const std::string keyframes = "@keyframes k { cover 0% { opacity: 0 } cover 100% { opacity: 0.5 } }";
  Sampled s(keyframes, "opacity: 0.75; animation: k auto linear both; animation-timeline: view(); animation-range: contain 50% contain 50%", 0.0);
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  EXPECT_EQ(s.value("opacity"), "0.75") << "no keyframe has a place: the animation sets nothing";
}

/* An effect that cannot be sampled for lack of a timeline still reports the properties its ranged keyframes set. */
TEST(CssAnimationRanges, AnUnsampledEffectReportsThePropertiesOfItsRangedKeyframes) {
  Sampled s("@keyframes k { entry 0% { margin-left: 0px } }", kFill, 0.0, Host::NONE);
  ASSERT_EQ(s.status, GTEXT_CSS_OK);
  EXPECT_TRUE(gtext_css_computed_animation_untimed(s.style, find(R(), "margin-left")));
  EXPECT_FALSE(gtext_css_computed_animation_untimed(s.style, find(R(), "margin-right")));
}

}  // namespace
