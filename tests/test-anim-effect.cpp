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
 * Keyframe effects (animation/effect.h) and the animations script makes (animation/world.h), against Web Animations 1 ("Processing a keyframes argument", "Calculating computed keyframes", "The effect
 * value of a keyframe effect", "Effect composition", "The effect stack", "Removing replaced animations", "The KeyframeEffect interface", `Element.animate()`) and Web Animations 2 ("Effect
 * accumulation").
 */

#include <cmath>
#include <cstdio>
#include <deque>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "cssom_computed_test_support.h"

#include <ghoti.io/text/animation/animation.h>
#include <ghoti.io/text/animation/effect.h>
#include <ghoti.io/text/animation/world.h>

using namespace cc;

namespace {

struct Arg;

/// A page, a tracker over its document, the layout hooks, and a world over both (as test-anim-world.cpp has them).
struct Ew {
  GTEXT_CSSOM_Layout_Interface iface{};
  GTEXT_CSSOM_Transition_Tracker * tracker = nullptr;
  GTEXT_Anim_World * world = nullptr;
  Cs m;
  /// The scroll timeline the host measured for the page's animations, or none (the host's fact, like a time): `animation-timeline: scroll()` of any element is this one.
  GTEXT_Anim_Timeline progress_timeline{};
  bool has_progress_timeline = false;
  explicit Ew(const std::string & html, const GTEXT_Allocator * world_alloc = nullptr)
      : m(html, [this](GTEXT_CSSOM_Config & c) {
          iface.size = sizeof iface;
          iface.user = this;
          iface.transitions = &Ew::sets;
          iface.transition_version = &Ew::ver;
          iface.animation_time = &Ew::time;
          iface.timeline_version = &Ew::ver;
          iface.animation_progress = &Ew::progress;
          c.layout = &iface;
        }) {
    EXPECT_EQ(gtext_cssom_transition_tracker_new(m.doc->d, nullptr, &tracker), GTEXT_CSS_OK);
    EXPECT_EQ(gtext_anim_world_new(m.doc->d, tracker, world_alloc, &world), GTEXT_ANIM_OK);
  }
  Ew(const Ew &) = delete;
  Ew & operator=(const Ew &) = delete;
  ~Ew() {
    gtext_anim_world_free(world);
    gtext_cssom_transition_tracker_free(tracker);
  }
  static GTEXT_CSS_Status sets(void * user, const void * element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Transition_Set ** set, double * ms) {
    Ew * self = static_cast<Ew *>(user);
    return gtext_cssom_transition_tracker_lookup(self->tracker, element, pseudo, set, ms);
  }
  static GTEXT_CSS_Status time(void * user, const void * element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Anim_Effect * effect, double * ms, bool * known) {
    Ew * self = static_cast<Ew *>(user);
    return gtext_cssom_transition_tracker_animation_time(self->tracker, element, pseudo, effect, ms, known);
  }
  static uint64_t ver(void * user) {
    /* a style computed before the timeline moved is not served after it: the version moves with the tracker's and with every call that changes the timeline */
    Ew * self = static_cast<Ew *>(user);
    return gtext_cssom_transition_tracker_version(self->tracker) + 0x10000 * self->progress_version;
  }
  uint64_t progress_version = 0;
  /// `animation_progress`: what a host does with an effect that is on a progress-based timeline: it measures the timeline (here the page's one scroll timeline), and the library does the rest.
  static GTEXT_CSS_Status progress(void * user, const void *, const GTEXT_CSS_Selector_List *, const GTEXT_CSS_Anim_Effect * e, GTEXT_Anim_Timeline * timeline, bool * known) {
    Ew * self = static_cast<Ew *>(user);
    if (!self->has_progress_timeline || e->timeline_kind != GTEXT_CSS_ANIM_TIMELINE_SCROLL) {
      return GTEXT_CSS_OK;
    }
    *timeline = self->progress_timeline;
    *known = true;
    return GTEXT_CSS_OK;
  }
  void scroll_to(double offset) {
    progress_timeline.geometry.scroller.scroll_offset = offset;
    progress_version++;
  }
  void at(double ms) {
    gtext_cssom_transition_tracker_set_time(tracker, ms);
  }
  /// One frame: the pending tasks of the animations script made run, at the tracker's time.
  void frame() {
    GTEXT_Anim_Events * ev = nullptr;
    ASSERT_EQ(gtext_anim_world_update(world, &ev), GTEXT_ANIM_OK);
    gtext_anim_events_free(ev);
  }
  void flush(const char * selector, const char * pseudo = nullptr) {
    ASSERT_EQ(gtext_cssom_transition_tracker_flush(tracker, m.handle(selector), pseudo, pseudo ? std::strlen(pseudo) : 0), GTEXT_CSS_OK);
  }
  /// `getAnimations()` as text: `S` a script animation, `A` a CSS animation, `T` a transition, with its id for scripts.
  std::string list(const char * selector, bool subtree = false, const char * pseudo = nullptr) {
    GTEXT_Anim_List * l = nullptr;
    EXPECT_EQ(gtext_anim_world_get_animations(world, selector ? m.handle(selector) : nullptr, pseudo, pseudo ? std::strlen(pseudo) : 0, subtree, &l), GTEXT_ANIM_OK);
    std::string out;
    for (size_t i = 0; i < gtext_anim_list_count(l); i++) {
      GTEXT_Anim_Info a{};
      EXPECT_TRUE(gtext_anim_list_at(l, i, &a));
      out += std::string(i ? " " : "") + (a.kind == GTEXT_ANIM_KIND_CSS_TRANSITION ? "T:" : a.kind == GTEXT_ANIM_KIND_CSS_ANIMATION ? "A:" : "S:");
      out += a.kind == GTEXT_ANIM_KIND_SCRIPT ? std::to_string(a.id - ((uint64_t)1 << 40)) : std::string(a.name.data, a.name.length);
      if (a.pseudo_element.length) {
        out += "(" + std::string(a.pseudo_element.data, a.pseudo_element.length) + ")";
      }
    }
    gtext_anim_list_free(l);
    return out;
  }
  /// A script animation on `selector` with the keyframes and options given.
  GTEXT_Anim_Animation * animate(const char * selector, Arg & a, double ms, uint64_t * id = nullptr, const GTEXT_Anim_Effect_Options * options = nullptr);
  const void * h(const char * selector) const {
    return m.handle(selector);
  }
  std::string v(const char * selector, const char * property) {
    return m.value(selector, property);
  }
};

/// The text the `keyframes` argument is built from, kept alive with the structs that point at it.
struct Arg {
  std::deque<std::string> text;
  std::vector<GTEXT_Anim_Keyframe_Like> frames;
  std::vector<std::vector<GTEXT_Anim_Keyframe_Property_Input>> props;
  GTEXT_Anim_Keyframes_Argument arg{};
  GTEXT_Anim_Property_Indexed idx{};
  std::vector<GTEXT_Anim_Property_List_Input> lists;
  std::vector<std::vector<GTEXT_Anim_Text>> values;
  std::vector<GTEXT_Anim_Offset> offsets;
  std::vector<GTEXT_Anim_Text> easings;
  std::vector<GTEXT_Anim_Keyframe_Composite> composites;

  GTEXT_Anim_Text t(const std::string & s) {
    text.push_back(s);
    return GTEXT_Anim_Text{text.back().data(), text.back().size()};
  }
  /// The array form: one keyframe-like object, as `{ name: value, ... }`, with an offset (NAN for null), an easing ("" for none) and a composite.
  Arg & frame(std::vector<std::pair<std::string, std::string>> pairs, double offset = NAN, const std::string & easing = "", GTEXT_Anim_Keyframe_Composite composite = GTEXT_ANIM_KF_COMPOSITE_AUTO) {
    GTEXT_Anim_Keyframe_Like f{};
    f.offset.is_null = offset != offset;
    f.offset.value = f.offset.is_null ? 0 : offset;
    if (!easing.empty()) {
      f.easing = t(easing);
    }
    f.composite = composite;
    props.emplace_back();
    for (auto & p : pairs) {
      props.back().push_back({t(p.first), t(p.second)});
    }
    frames.push_back(f);
    arg.kind = GTEXT_ANIM_KEYFRAMES_ARRAY;
    return *this;
  }
  /// The offset of the last array-form keyframe is a point of a named range: `{ rangeName: name, offset: percent }`.
  Arg & at_range(GTEXT_Anim_Range_Name name, double percent) {
    frames.back().offset.is_null = false;
    frames.back().offset.has_range = true;
    frames.back().offset.range_name = name;
    frames.back().offset.range_percent = percent;
    return *this;
  }
  /// The object form: `{ name: [values] }`.
  Arg & list(const std::string & name, std::vector<std::string> v) {
    values.emplace_back();
    for (auto & s : v) {
      values.back().push_back(t(s));
    }
    lists.push_back({t(name), nullptr, v.size()});
    arg.kind = GTEXT_ANIM_KEYFRAMES_INDEXED;
    return *this;
  }
  Arg & offset(std::vector<double> o) {
    for (double d : o) {
      offsets.push_back({d != d, d != d ? 0 : d, false, GTEXT_ANIM_RANGE_ENTIRE, 0.0});
    }
    arg.kind = GTEXT_ANIM_KEYFRAMES_INDEXED;
    return *this;
  }
  Arg & easing(std::vector<std::string> e) {
    for (auto & s : e) {
      easings.push_back(t(s));
    }
    arg.kind = GTEXT_ANIM_KEYFRAMES_INDEXED;
    return *this;
  }
  Arg & composite(std::vector<GTEXT_Anim_Keyframe_Composite> c) {
    composites = c;
    arg.kind = GTEXT_ANIM_KEYFRAMES_INDEXED;
    return *this;
  }
  const GTEXT_Anim_Keyframes_Argument * get() {
    if (arg.kind == GTEXT_ANIM_KEYFRAMES_ARRAY) {
      for (size_t i = 0; i < frames.size(); i++) {
        frames[i].properties = props[i].data();
        frames[i].property_count = props[i].size();
      }
      arg.array = frames.data();
      arg.array_count = frames.size();
    }
    else if (arg.kind == GTEXT_ANIM_KEYFRAMES_INDEXED) {
      for (size_t i = 0; i < lists.size(); i++) {
        lists[i].values = values[i].data();
      }
      idx.offsets = offsets.data();
      idx.offset_count = offsets.size();
      idx.easings = easings.data();
      idx.easing_count = easings.size();
      idx.composites = composites.data();
      idx.composite_count = composites.size();
      idx.properties = lists.data();
      idx.property_count = lists.size();
      arg.indexed = &idx;
    }
    return &arg;
  }
};

GTEXT_Anim_Effect_Options duration(double ms);

GTEXT_Anim_Animation * Ew::animate(const char * selector, Arg & a, double ms, uint64_t * id, const GTEXT_Anim_Effect_Options * options) {
  GTEXT_Anim_Effect_Options o = options ? *options : duration(ms);
  GTEXT_Anim_Animation * an = nullptr;
  uint64_t local = 0;
  EXPECT_EQ(gtext_anim_world_animate(world, h(selector), a.get(), &o, nullptr, id ? id : &local, &an), GTEXT_ANIM_OK);
  return an;
}

std::string frames_text(GTEXT_Anim_Keyframes * k) {
  std::string out;
  for (size_t i = 0; i < gtext_anim_keyframes_count(k); i++) {
    GTEXT_Anim_Keyframe_Info f{};
    EXPECT_TRUE(gtext_anim_keyframes_at(k, i, &f));
    char buf[96];
    std::snprintf(buf, sizeof buf, "%s%s/%g %.*s", i ? " | " : "", f.offset_null ? "null" : std::to_string(f.offset).c_str(), f.computed_offset, (int)f.easing.length, f.easing.data);
    out += buf;
    if (f.composite != GTEXT_ANIM_KF_COMPOSITE_AUTO) {
      out += std::string(" c") + std::to_string((int)f.composite);
    }
    for (size_t j = 0; j < f.property_count; j++) {
      GTEXT_CSS_String n, idl, val;
      EXPECT_TRUE(gtext_anim_keyframes_property_at(k, i, j, &n, &idl, &val));
      out += " " + std::string(idl.data, idl.length) + "=" + std::string(val.data, val.length);
    }
  }
  return out;
}

std::string processed(Ew & w, Arg & a, GTEXT_Anim_Status * status = nullptr) {
  GTEXT_Anim_Keyframes * k = nullptr;
  const GTEXT_Anim_Status st = gtext_anim_keyframes_process(w.world, a.get(), &k);
  if (status) {
    *status = st;
  }
  else {
    EXPECT_EQ(st, GTEXT_ANIM_OK);
  }
  const std::string out = k ? frames_text(k) : "";
  gtext_anim_keyframes_free(k);
  return out;
}

GTEXT_Anim_Effect_Options duration(double ms) {
  GTEXT_Anim_Effect_Options o{};
  o.timing.present = GTEXT_ANIM_TIMING_DURATION;
  o.timing.values = gtext_anim_timing_default();
  o.timing.values.duration = ms;
  o.timing.values.duration_auto = false;
  return o;
}

const char * PAGE = "<style>#a { opacity: 0.25 } #b { opacity: 1 }</style><div id=a></div><div id=b></div>";

}  // namespace

/* "The first array-form is the canonical form, and is the form returned by getKeyframes()": the offsets nobody gave are computed (the first 0, the last 1, the others evenly), the easing defaults to linear. */
TEST(AnimEffectKeyframes, TheArrayFormKeepsItsOffsetsAndComputesTheMissingOnes) {
  Ew w(PAGE);
  Arg a;
  a.frame({{"opacity", "0"}}).frame({{"opacity", "0.5"}}).frame({{"opacity", "1"}}, 0.9);
  EXPECT_EQ(processed(w, a), "null/0 linear opacity=0 | null/0.45 linear opacity=0.5 | 0.900000/0.9 linear opacity=1");
}

/* "The following three expressions are all equivalent": one keyframe of one value has offset 1 (the last keyframe, with nothing before it). */
TEST(AnimEffectKeyframes, OneKeyframeIsAtOne) {
  Ew w(PAGE);
  Arg a;
  a.frame({{"opacity", "0.5"}});
  EXPECT_EQ(processed(w, a), "null/1 linear opacity=0.5");
  Arg b;
  b.list("opacity", {"0.5"});
  EXPECT_EQ(processed(w, b), "null/1 linear opacity=0.5");
}

/* The object form: each value is a keyframe, "the list of values will be repeated as needed" for the easing and composite, the offsets are assigned in order until either list ends. */
TEST(AnimEffectKeyframes, TheObjectFormMakesOneKeyframePerValueAndSpreadsTheOtherMembers) {
  Ew w(PAGE);
  Arg a;
  a.list("opacity", {"0", "0.5", "1", "0.2", "0.9"}).offset({NAN, 0.5}).easing({"ease-in", "ease-out"}).composite({GTEXT_ANIM_KF_COMPOSITE_ADD});
  EXPECT_EQ(processed(w, a),
      "null/0 ease-in c2 opacity=0 | 0.500000/0.5 ease-out c2 opacity=0.5 | null/0.666667 ease-in c2 opacity=1 | null/0.833333 ease-out c2 opacity=0.2 | null/1 ease-in c2 opacity=0.9");
}

/* "Merge adjacent keyframes ... when they have equal computed keyframe offsets": a property with two values and one with three: the keyframes at 0 and at 1 carry both, the middle one only the longer's. */
TEST(AnimEffectKeyframes, TheValuesOfTwoPropertiesAtOneOffsetAreOneKeyframe) {
  Ew w(PAGE);
  Arg a;
  a.list("opacity", {"0", "0.5", "1"}).list("left", {"0px", "100px"});
  EXPECT_EQ(processed(w, a), "null/0 linear left=0px opacity=0 | null/0.5 linear opacity=0.5 | null/1 linear left=100px opacity=1")
      << "the properties of a keyframe are sorted by the code points of the names they were given under";
}

/* "Sort animation properties in ascending order by the Unicode codepoints", and the properties that are not animatable are not properties of the keyframe: `animationName` is not animatable; `foo` is no property. */
TEST(AnimEffectKeyframes, OnlyAnimatablePropertiesAreKept) {
  Ew w(PAGE);
  Arg a;
  a.frame({{"zIndex", "3"}, {"animationName", "x"}, {"foo", "1"}, {"marginLeft", "4px"}, {"--custom", "v"}, {"cssFloat", "left"}});
  EXPECT_EQ(processed(w, a), "null/1 linear --custom=v cssFloat=left marginLeft=4px zIndex=3");
}

/* "If the property value is invalid according to the syntax for the property, discard the property-value pair", and a value is serialized as CSSOM serializes it. */
TEST(AnimEffectKeyframes, AnInvalidValueIsDiscardedAndAValueIsSerialized) {
  Ew w(PAGE);
  Arg a;
  a.frame({{"opacity", "not a number"}, {"left", "10PX"}, {"color", "rgb(255,0,0)"}, {"top", ""}}, 0);
  EXPECT_EQ(processed(w, a), "0.000000/0 linear color=rgb(255, 0, 0) left=10px");
}

/* "If processed keyframes is not loosely sorted by offset, throw a TypeError", an offset out of 0..1, an easing that does not parse: after the other members were read. */
TEST(AnimEffectKeyframes, TheTypeErrorsOfTheArgument) {
  Ew w(PAGE);
  GTEXT_Anim_Status st;
  Arg unsorted;
  unsorted.frame({{"opacity", "0"}}, 0.6).frame({{"opacity", "1"}}, 0.4);
  processed(w, unsorted, &st);
  EXPECT_EQ(st, GTEXT_ANIM_TYPE_ERROR);
  Arg out_of_range;
  out_of_range.frame({{"opacity", "0"}}, -0.1);
  processed(w, out_of_range, &st);
  EXPECT_EQ(st, GTEXT_ANIM_TYPE_ERROR);
  Arg over;
  over.frame({{"opacity", "0"}}, 1.5);
  processed(w, over, &st);
  EXPECT_EQ(st, GTEXT_ANIM_TYPE_ERROR);
  Arg infinite;
  infinite.frame({{"opacity", "0"}}, INFINITY);
  processed(w, infinite, &st);
  EXPECT_EQ(st, GTEXT_ANIM_TYPE_ERROR);
  Arg easing;
  easing.frame({{"opacity", "0"}}, NAN, "ease-sideways");
  processed(w, easing, &st);
  EXPECT_EQ(st, GTEXT_ANIM_TYPE_ERROR);
  Arg unused;
  unused.list("opacity", {"0", "1"}).easing({"linear", "ease", "not-an-easing"});
  processed(w, unused, &st);
  EXPECT_EQ(st, GTEXT_ANIM_TYPE_ERROR) << "an unused easing is parsed too";
  Arg equal;
  equal.frame({{"opacity", "0"}}, 0.5).frame({{"opacity", "1"}}, 0.5);
  EXPECT_EQ(processed(w, equal), "0.500000/0.5 linear opacity=0 | 0.500000/0.5 linear opacity=1") << "equal offsets are permitted";
}

/* "null: an empty sequence of keyframes", and a null element of the sequence is an empty keyframe. */
TEST(AnimEffectKeyframes, NullAndNullElements) {
  Ew w(PAGE);
  Arg none;
  EXPECT_EQ(processed(w, none), "");
  Arg a;
  a.frame({{"opacity", "0"}});
  a.frames.push_back(GTEXT_Anim_Keyframe_Like{});
  a.frames.back().null_entry = true;
  a.props.emplace_back();
  EXPECT_EQ(processed(w, a), "null/0 linear opacity=0 | null/1 linear");
}

/* animate(): "Construct a new KeyframeEffect ... a new Animation ... play an animation": the effect value is the interpolation at the animation's current time, the underlying value outside the active phase. */
TEST(AnimEffectAnimate, AnimateInterpolatesAtTheCurrentTime) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  GTEXT_Anim_Animation * an = nullptr;
  uint64_t id = 0;
  ASSERT_EQ(gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &o, nullptr, &id, &an), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "opacity"), "0") << "pending, its current time is 0";
  w.frame();
  w.at(250);
  EXPECT_EQ(w.v("#a", "opacity"), "0.25");
  w.at(750);
  EXPECT_EQ(w.v("#a", "opacity"), "0.75");
  w.at(1000);
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "0.25") << "after the end, with no fill: the underlying value";
  EXPECT_EQ(w.v("#b", "opacity"), "1");
}

/* "The animation effects of an animation whose replace state is removed are not included in the effect stacks", and `fill: forwards` keeps the effect after the end. */
TEST(AnimEffectAnimate, FillForwardsKeepsTheLastValue) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "0.5"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.timing.present |= GTEXT_ANIM_TIMING_FILL;
  o.timing.values.fill = GTEXT_ANIM_FILL_FORWARDS;
  GTEXT_Anim_Animation * an = nullptr;
  uint64_t id = 0;
  ASSERT_EQ(gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &o, nullptr, &id, &an), GTEXT_ANIM_OK);
  w.frame();
  w.at(5000);
  EXPECT_EQ(w.v("#a", "opacity"), "0.5");
}

/* "Effect composition": replace gives the effect value; add adds it to the underlying value, so the second of two animations on one property is over the first (the effect stack, in composite order). */
TEST(AnimEffectStack, TheLaterAnimationIsOverTheEarlierAndAddAddsToTheUnderlyingValue) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0.5", "0.5"});
  Arg b;
  b.list("opacity", {"0.25", "0.25"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.has_composite = true;
  o.composite = GTEXT_ANIM_COMPOSITE_ADD;
  w.animate("#a", a, 1000);
  w.frame();
  w.at(10);
  EXPECT_EQ(w.v("#a", "opacity"), "0.5");
  w.animate("#a", b, 1000, nullptr, &o);
  w.frame();
  w.at(20);
  EXPECT_EQ(w.v("#a", "opacity"), "0.75") << "0.25 added to what the first animation gives (0.5)";
  EXPECT_EQ(w.list("#a"), "S:0 S:1") << "in the order the animations were made";
}

/* "accumulate": the same for numbers; and a keyframe's own composite operation is over the effect's. */
TEST(AnimEffectStack, AKeyframesCompositeOperationIsOverTheEffects) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.frame({{"opacity", "0.5"}}, 0, "", GTEXT_ANIM_KF_COMPOSITE_ADD).frame({{"opacity", "0.5"}}, 1, "", GTEXT_ANIM_KF_COMPOSITE_REPLACE);
  w.animate("#a", a, 1000);
  w.frame();
  w.at(0);
  EXPECT_EQ(w.v("#a", "opacity"), "0.75") << "the first keyframe adds 0.5 to the underlying 0.25";
  w.at(500);
  EXPECT_EQ(w.v("#a", "opacity"), "0.625") << "halfway between 0.75 and 0.5";
  w.at(900);
  EXPECT_EQ(w.v("#a", "opacity"), "0.525");
}

/* Web Animations 2, "Effect accumulation": with an iteration composite operation of accumulate each iteration is accumulated onto the final value of the one before. */
TEST(AnimEffectStack, IterationCompositeAccumulateAddsTheFinalValueOfEachPreviousIteration) {
  Ew w("<div id=a style='opacity:0'></div><div id=b style='margin-left: 0px; z-index: 0'></div>");
  w.at(0);
  Arg a;
  a.list("zIndex", {"0", "10"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.timing.present |= GTEXT_ANIM_TIMING_ITERATIONS;
  o.timing.values.iterations = 4;
  o.has_iteration_composite = true;
  o.iteration_composite = GTEXT_ANIM_ITERATION_ACCUMULATE;
  w.animate("#b", a, 1000, nullptr, &o);
  w.frame();
  w.at(500);
  EXPECT_EQ(w.v("#b", "z-index"), "5");
  w.at(1500);
  EXPECT_EQ(w.v("#b", "z-index"), "15") << "10 from the first iteration, 5 of the second";
  w.at(3500);
  EXPECT_EQ(w.v("#b", "z-index"), "35");
}

/* "The effect value ... If iteration progress is less than zero and there is more than one keyframe with a computed offset of 0, add the first keyframe": a negative easing overshoot picks the first of the keyframes at 0. */
TEST(AnimEffectStack, OverlappingKeyframesTakeTheLastAtThePointOfOverlap) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.frame({{"opacity", "0"}}, 0).frame({{"opacity", "1"}}, 0.5).frame({{"opacity", "0.25"}}, 0.5).frame({{"opacity", "0.75"}}, 1);
  w.animate("#a", a, 1000);
  w.frame();
  w.at(499);
  EXPECT_EQ(w.v("#a", "opacity").substr(0, 4), "0.99");
  w.at(500);
  EXPECT_EQ(w.v("#a", "opacity"), "0.25") << "at the point of overlap the value jumps to the last keyframe";
  w.at(750);
  EXPECT_EQ(w.v("#a", "opacity"), "0.5");
}

/* "If iteration progress < 0 and there is more than one keyframe ... with a computed keyframe offset of 0, add the first keyframe"; "If iteration progress >= 1 and there is more than one with an offset of 1, add the last
   keyframe": an easing that overshoots (`linear()` here, from -0.5 to 1.5) takes the progress out of 0..1, and the value is that of the first or the last of the overlapping keyframes, not an extrapolation. */
TEST(AnimEffectStack, AnOvershootingProgressTakesTheFirstOrTheLastOfTheKeyframesAtTheEnd) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.frame({{"opacity", "0.2"}}, 0).frame({{"opacity", "0.4"}}, 0).frame({{"opacity", "0.6"}}, 1).frame({{"opacity", "0.8"}}, 1);
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.timing.present |= GTEXT_ANIM_TIMING_EASING | GTEXT_ANIM_TIMING_FILL;
  o.timing.values.fill = GTEXT_ANIM_FILL_BOTH;
  o.easing = a.t("linear(-0.5, 1.5)");
  w.animate("#a", a, 1000, nullptr, &o);
  w.frame();
  w.at(0);
  EXPECT_EQ(w.v("#a", "opacity"), "0.2") << "progress -0.5: the first of the keyframes at 0";
  w.at(1000);
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "0.8") << "progress 1.5: the last of the keyframes at 1";
}

/* "Keyframe-specific easing function ... applied to the period between the keyframe and the next", and the effect's easing is over the whole iteration. */
TEST(AnimEffectStack, TheKeyframeEasingAppliesBetweenKeyframesAndTheEffectEasingOverTheIteration) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.frame({{"opacity", "0"}}, 0, "steps(2, end)").frame({{"opacity", "1"}}, 1);
  w.animate("#a", a, 1000);
  w.frame();
  w.at(400);
  EXPECT_EQ(w.v("#a", "opacity"), "0");
  w.at(600);
  EXPECT_EQ(w.v("#a", "opacity"), "0.5");
  Ew x(PAGE);
  x.at(0);
  Arg b;
  b.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.timing.present |= GTEXT_ANIM_TIMING_EASING;
  o.easing = b.t("steps(2, end)");
  x.animate("#a", b, 1000, nullptr, &o);
  x.frame();
  x.at(400);
  EXPECT_EQ(x.v("#a", "opacity"), "0");
  x.at(600);
  EXPECT_EQ(x.v("#a", "opacity"), "0.5");
}

/* "Animation classes": a script animation is above CSS animations in composite order, in getAnimations() and in the value. */
TEST(AnimEffectStack, AScriptAnimationIsOverACssAnimation) {
  Ew w("<style>@keyframes k { from { opacity: 0 } to { opacity: 0 } } #a { animation: k 1s linear }</style><div id=a></div>");
  w.at(0);
  w.flush("#a");
  Arg a;
  a.list("opacity", {"1", "1"});
  w.animate("#a", a, 1000);
  w.frame();
  w.at(100);
  EXPECT_EQ(w.list("#a"), "A:k S:0");
  EXPECT_EQ(w.v("#a", "opacity"), "1");
  EXPECT_EQ(w.list(nullptr), "A:k S:0");
}

/* "The relevant animations for a subtree", pseudo-element targets, and an animation with no target. */
TEST(AnimEffectTarget, GetAnimationsFindsScriptAnimationsByTarget) {
  Ew w("<style>#a::before { content: 'x' }</style><div id=a><p id=p></p></div><div id=b></div>");
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  w.animate("#a", a, 1000);
  w.animate("#p", a, 1000);
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.has_pseudo = true;
  o.pseudo = a.t(":before");
  w.animate("#a", a, 1000, nullptr, &o);
  EXPECT_EQ(w.list("#a"), "S:0");
  EXPECT_EQ(w.list("#a", true), "S:0 S:1 S:2(::before)") << "the subtree: the element, its descendants and the pseudo-elements";
  EXPECT_EQ(w.list("#a", false, "::before"), "S:2(::before)");
  EXPECT_EQ(w.list("#b"), "");
  EXPECT_EQ(w.list(nullptr), "S:0 S:1 S:2(::before)");
}

/* "pseudo-element parsing": the legacy single-colon forms are the two-colon ones, and an invalid selector is a SyntaxError that leaves the effect as it was. */
TEST(AnimEffectTarget, ThePseudoElementOfAnEffect) {
  Ew w(PAGE);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#a"), a.get(), nullptr, &e), GTEXT_ANIM_OK);
  const void * el = nullptr;
  GTEXT_CSS_String ps;
  ASSERT_EQ(gtext_anim_effect_get_target(e, &el, &ps), GTEXT_ANIM_OK);
  EXPECT_EQ(el, w.h("#a"));
  EXPECT_EQ(ps.length, 0u);
  ASSERT_EQ(gtext_anim_effect_set_pseudo(e, ":after", 6), GTEXT_ANIM_OK);
  gtext_anim_effect_get_target(e, &el, &ps);
  EXPECT_EQ(std::string(ps.data, ps.length), "::after");
  EXPECT_EQ(gtext_anim_effect_set_pseudo(e, "::nonsense(", 11), GTEXT_ANIM_SYNTAX_ERROR);
  EXPECT_EQ(gtext_anim_effect_set_pseudo(e, "after", 5), GTEXT_ANIM_SYNTAX_ERROR);
  EXPECT_EQ(gtext_anim_effect_set_pseudo(e, "::before ", 9), GTEXT_ANIM_SYNTAX_ERROR);
  gtext_anim_effect_get_target(e, &el, &ps);
  EXPECT_EQ(std::string(ps.data, ps.length), "::after") << "a refused value leaves it as it was";
  ASSERT_EQ(gtext_anim_effect_set_pseudo(e, nullptr, 0), GTEXT_ANIM_OK);
  gtext_anim_effect_get_target(e, &el, &ps);
  EXPECT_EQ(ps.length, 0u);
  GTEXT_Anim_Effect_Options o{};
  o.has_pseudo = true;
  o.pseudo = a.t("::??");
  GTEXT_Anim_Effect * bad = nullptr;
  EXPECT_EQ(gtext_anim_world_effect_new(w.world, w.h("#a"), a.get(), &o, &bad), GTEXT_ANIM_SYNTAX_ERROR);
}

/* "Removing replaced animations": a finished animation whose every property is overridden by a finished one above it is removed, with a remove event, and is no longer in getAnimations() or the stack; persist() keeps it. */
TEST(AnimEffectReplace, AFinishedAnimationThatIsFullyOverriddenIsRemoved) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0.5", "0.5"});
  Arg b;
  b.list("opacity", {"0.75", "0.75"});
  GTEXT_Anim_Effect_Options o = duration(100);
  o.timing.present |= GTEXT_ANIM_TIMING_FILL;
  o.timing.values.fill = GTEXT_ANIM_FILL_FORWARDS;
  GTEXT_Anim_Animation * first = w.animate("#a", a, 100, nullptr, &o);
  GTEXT_Anim_Animation * second = w.animate("#a", b, 100, nullptr, &o);
  GTEXT_Anim_Animation * third = w.animate("#a", b, 100, nullptr, &o);
  ASSERT_EQ(gtext_anim_animation_persist(third), GTEXT_ANIM_OK);
  w.frame();
  w.at(200);
  GTEXT_Anim_Events * ev = nullptr;
  ASSERT_EQ(gtext_anim_world_update(w.world, &ev), GTEXT_ANIM_OK);
  std::string types;
  for (size_t i = 0; i < gtext_anim_events_count(ev); i++) {
    GTEXT_Anim_Event e{};
    gtext_anim_events_at(ev, i, &e);
    types += e.type == GTEXT_ANIM_EVENT_REMOVE ? "remove " : e.type == GTEXT_ANIM_EVENT_FINISH ? "finish " : "? ";
  }
  gtext_anim_events_free(ev);
  EXPECT_EQ(types, "remove remove ") << "the finish notification steps run at a microtask checkpoint";
  ASSERT_EQ(gtext_anim_world_checkpoint(w.world), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_world_update(w.world, &ev), GTEXT_ANIM_OK);
  types.clear();
  for (size_t i = 0; i < gtext_anim_events_count(ev); i++) {
    GTEXT_Anim_Event e{};
    gtext_anim_events_at(ev, i, &e);
    types += e.type == GTEXT_ANIM_EVENT_FINISH ? "finish " : "? ";
  }
  gtext_anim_events_free(ev);
  EXPECT_EQ(types, "finish finish finish ");
  GTEXT_Anim_Animation_State s;
  ASSERT_EQ(gtext_anim_animation_state(first, {true, 200}, &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.replace_state, GTEXT_ANIM_REPLACE_REMOVED);
  ASSERT_EQ(gtext_anim_animation_state(second, {true, 200}, &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.replace_state, GTEXT_ANIM_REPLACE_REMOVED);
  ASSERT_EQ(gtext_anim_animation_state(third, {true, 200}, &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.replace_state, GTEXT_ANIM_REPLACE_PERSISTED);
  EXPECT_EQ(w.list("#a"), "S:2");
  EXPECT_EQ(w.v("#a", "opacity"), "0.75");
}

/* "The animation effects of an animation whose replace state is removed are not included in the effect stacks": the animation above it adds to the value underneath, so the removed one is seen not to contribute: the page's own
   0.25, and 0.25 added, not 0.5 (the removed animation's) and 0.25 added. */
TEST(AnimEffectReplace, ARemovedAnimationIsNotInTheStack) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0.5", "0.5"});
  Arg b;
  b.list("opacity", {"0.25", "0.25"});
  GTEXT_Anim_Effect_Options o = duration(100);
  o.timing.present |= GTEXT_ANIM_TIMING_FILL;
  o.timing.values.fill = GTEXT_ANIM_FILL_FORWARDS;
  GTEXT_Anim_Effect_Options added = o;
  added.has_composite = true;
  added.composite = GTEXT_ANIM_COMPOSITE_ADD;
  w.animate("#a", a, 100, nullptr, &o);
  w.animate("#a", b, 100, nullptr, &added);
  w.frame();
  w.at(10);
  EXPECT_EQ(w.v("#a", "opacity"), "0.75") << "both are running: 0.5, and 0.25 added";
  w.at(200);
  w.frame();
  EXPECT_EQ(w.list("#a"), "S:1") << "the first is replaced: the second covers its property, and is finished";
  EXPECT_EQ(w.v("#a", "opacity"), "0.5") << "0.25 of the page, and the 0.25 of the second added; the removed one is not underneath";
}

/* "persist()" and a property no later animation covers keep the animation. */
TEST(AnimEffectReplace, AnAnimationOfAnotherPropertyIsNotReplaced) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0.5", "0.5"}).list("zIndex", {"1", "1"});
  Arg b;
  b.list("opacity", {"0.75", "0.75"});
  GTEXT_Anim_Effect_Options o = duration(100);
  o.timing.present |= GTEXT_ANIM_TIMING_FILL;
  o.timing.values.fill = GTEXT_ANIM_FILL_FORWARDS;
  w.animate("#a", a, 100, nullptr, &o);
  w.animate("#a", b, 100, nullptr, &o);
  w.frame();
  w.at(200);
  w.frame();
  EXPECT_EQ(w.list("#a"), "S:0 S:1");
}

/* The members of KeyframeEffect: target, composite, iterationComposite, the timing and its easing, getComputedTiming() at the animation's time, and the effect that leaves an animation. */
TEST(AnimEffectObject, TheMembersOfAKeyframeEffect) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.has_composite = true;
  o.composite = GTEXT_ANIM_COMPOSITE_ACCUMULATE;
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#a"), a.get(), &o, &e), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_effect_get_composite(e), GTEXT_ANIM_COMPOSITE_ACCUMULATE);
  EXPECT_EQ(gtext_anim_effect_get_iteration_composite(e), GTEXT_ANIM_ITERATION_REPLACE);
  EXPECT_EQ(gtext_anim_effect_animation(e), nullptr);
  GTEXT_Anim_Effect_Timing t;
  GTEXT_CSS_String easing;
  ASSERT_EQ(gtext_anim_effect_get_timing(e, &t, &easing), GTEXT_ANIM_OK);
  EXPECT_EQ(t.duration, 1000);
  EXPECT_EQ(std::string(easing.data, easing.length), "linear");
  GTEXT_Anim_Computed_Timing c;
  ASSERT_EQ(gtext_anim_effect_get_computed_timing(e, {true, 0}, &c), GTEXT_ANIM_OK);
  EXPECT_FALSE(c.local_time.resolved) << "no animation: no local time";
  EXPECT_EQ(c.phase, GTEXT_ANIM_PHASE_IDLE);
  /* an animation holds it */
  uint64_t id = 0;
  GTEXT_Anim_Animation * an = nullptr;
  ASSERT_EQ(gtext_anim_world_animation_new(w.world, e, GTEXT_ANIM_TIMELINE_DOCUMENT, &id, &an), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_effect_animation(e), an);
  EXPECT_EQ(gtext_anim_animation_effect(an), e);
  ASSERT_EQ(gtext_anim_animation_play(an, {true, 0}), GTEXT_ANIM_OK);
  w.frame();
  ASSERT_EQ(gtext_anim_effect_get_computed_timing(e, {true, 250}, &c), GTEXT_ANIM_OK);
  EXPECT_EQ(c.local_time.ms, 250);
  EXPECT_DOUBLE_EQ(c.progress, 0.25);
  /* updateTiming goes through the animation */
  GTEXT_Anim_Optional_Timing in{};
  in.present = GTEXT_ANIM_TIMING_DURATION | GTEXT_ANIM_TIMING_EASING;
  in.values = gtext_anim_timing_default();
  in.values.duration = 500;
  in.values.duration_auto = false;
  GTEXT_Anim_Text ease = a.t("ease-in");
  ASSERT_EQ(gtext_anim_effect_update_timing(e, &in, &ease, {true, 250}), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_effect_get_timing(e, &t, &easing), GTEXT_ANIM_OK);
  EXPECT_EQ(t.duration, 500);
  EXPECT_EQ(std::string(easing.data, easing.length), "ease-in");
  GTEXT_Anim_Animation_State s;
  ASSERT_EQ(gtext_anim_animation_state(an, {true, 250}, &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.effect_end, 500);
  GTEXT_Anim_Text bad = a.t("nonsense");
  EXPECT_EQ(gtext_anim_effect_update_timing(e, &in, &bad, {true, 250}), GTEXT_ANIM_TYPE_ERROR);
  ASSERT_EQ(gtext_anim_effect_get_timing(e, &t, &easing), GTEXT_ANIM_OK);
  EXPECT_EQ(std::string(easing.data, easing.length), "ease-in") << "all or nothing";
  /* "If new effect is ... the associated effect of another previous animation, set the associated effect of previous animation to null" */
  GTEXT_Anim_Animation * other = nullptr;
  ASSERT_EQ(gtext_anim_world_animation_new(w.world, nullptr, GTEXT_ANIM_TIMELINE_DOCUMENT, &id, &other), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(other, e, {true, 250}), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_animation_effect(an), nullptr);
  EXPECT_EQ(gtext_anim_effect_animation(e), other);
  ASSERT_EQ(gtext_anim_animation_state(an, {true, 250}, &s), GTEXT_ANIM_OK);
  EXPECT_FALSE(s.has_effect);
  /* copy */
  GTEXT_Anim_Effect * copy = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_copy(w.world, e, &copy), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_effect_get_composite(copy), GTEXT_ANIM_COMPOSITE_ACCUMULATE);
  ASSERT_EQ(gtext_anim_effect_get_timing(copy, &t, &easing), GTEXT_ANIM_OK);
  EXPECT_EQ(t.duration, 500);
  EXPECT_EQ(std::string(easing.data, easing.length), "ease-in");
  GTEXT_Anim_Keyframes * k = nullptr;
  ASSERT_EQ(gtext_anim_effect_get_keyframes(copy, &k), GTEXT_ANIM_OK);
  EXPECT_EQ(frames_text(k), "null/0 linear opacity=0 | null/1 linear opacity=1");
  gtext_anim_keyframes_free(k);
}

/* setKeyframes(): "If that procedure throws an exception, this effect's keyframes are not modified", and the effect value follows the new keyframes at once. */
TEST(AnimEffectObject, SetKeyframesReplacesTheKeyframesOrLeavesThem) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect * e = nullptr;
  GTEXT_Anim_Animation * an = w.animate("#a", a, 1000);
  e = gtext_anim_animation_effect(an);
  ASSERT_NE(e, nullptr);
  w.frame();
  w.at(500);
  EXPECT_EQ(w.v("#a", "opacity"), "0.5");
  Arg b;
  b.list("opacity", {"1", "0"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, b.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "opacity"), "0.5");
  w.at(250);
  EXPECT_EQ(w.v("#a", "opacity"), "0.75");
  Arg bad;
  bad.frame({{"opacity", "1"}}, 2);
  EXPECT_EQ(gtext_anim_effect_set_keyframes(e, bad.get()), GTEXT_ANIM_TYPE_ERROR);
  EXPECT_EQ(w.v("#a", "opacity"), "0.75");
  /* target = null: the effect applies to nothing */
  ASSERT_EQ(gtext_anim_effect_set_target(e, nullptr), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "opacity"), "0.25");
  ASSERT_EQ(gtext_anim_effect_set_target(e, w.h("#b")), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#b", "opacity"), "0.75");
  EXPECT_EQ(w.v("#a", "opacity"), "0.25");
}

/* An animation with a null effect, finished tasks and events: pausing, seeking and cancel move the value. */
TEST(AnimEffectAnimate, PausingSeekingAndCancelling) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Animation * an = w.animate("#a", a, 1000);
  w.frame();
  w.at(500);
  ASSERT_EQ(gtext_anim_animation_pause(an, {true, 500}), GTEXT_ANIM_OK);
  gtext_anim_world_touch(w.world);
  w.frame();
  w.at(900);
  EXPECT_EQ(w.v("#a", "opacity"), "0.5") << "paused at 500";
  ASSERT_EQ(gtext_anim_animation_set_current_time(an, {true, 750}, {true, 900}), GTEXT_ANIM_OK);
  gtext_anim_world_touch(w.world);
  EXPECT_EQ(w.v("#a", "opacity"), "0.75");
  ASSERT_EQ(gtext_anim_animation_cancel(an, {true, 900}), GTEXT_ANIM_OK);
  gtext_anim_world_touch(w.world);
  EXPECT_EQ(w.v("#a", "opacity"), "0.25") << "idle: no effect";
  EXPECT_EQ(w.list("#a"), "");
}

/* An allocation that fails is an OOM, not a crash and not a leak: for each allocation of an operation in turn, make that one fail; the call reports GTEXT_ANIM_OOM (or the style read GTEXT_CSS_E_OOM), what it made is released (the
   world's allocator holds nothing after the world is freed), and the same call again goes through. */
namespace {

template <typename Setup, typename Fn>
size_t oom_sweep_with(Setup setup, Fn fn, size_t limit = 600) {
  size_t failures = 0;
  for (size_t n = 1; n < limit; n++) {
    FaultAllocator fa;
    {
      Ew w(PAGE, &fa.alloc);
      w.at(0);
      setup(w);
      fa.arm(n);
      const int st = fn(w, true);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(st, 0) << n << ": no allocation failed, the call went through";
        break;
      }
      failures++;
      EXPECT_TRUE(st == (int)GTEXT_ANIM_OOM || st == (int)GTEXT_CSS_E_OOM) << n << ": " << st;
      EXPECT_EQ(fn(w, false), 0) << n << ": the same call again goes through";
    }
    EXPECT_TRUE(fa.live.empty()) << n << ": " << fa.live.size() << " left";
    EXPECT_EQ(fa.bad_frees, 0u);
  }
  return failures;
}

template <typename Fn>
size_t oom_sweep(Fn fn, size_t limit = 600) {
  return oom_sweep_with([](Ew &) {}, fn, limit);
}

}  // namespace

TEST(AnimEffectOom, ProcessingAKeyframesArgument) {
  Arg a;
  a.frame({{"marginLeft", "1px"}, {"opacity", "0"}}, 0, "ease-in", GTEXT_ANIM_KF_COMPOSITE_ADD).frame({{"opacity", "1"}}, NAN, "steps(3)").frame({{"opacity", "0.5"}}, 1);
  a.frame({{"opacity", "bad"}, {"left", "1px"}, {"top", "2px"}, {"zIndex", "nope"}, {"color", "red"}}, 1);
  Arg b;
  b.list("opacity", {"0", "0.5", "1"}).list("left", {"0px", "100px"}).offset({NAN, 0.25}).easing({"ease-in", "ease-out"}).composite({GTEXT_ANIM_KF_COMPOSITE_ACCUMULATE});
  EXPECT_GT(oom_sweep([&](Ew & w, bool) {
    GTEXT_Anim_Keyframes * k = nullptr;
    const GTEXT_Anim_Status st = gtext_anim_keyframes_process(w.world, a.get(), &k);
    EXPECT_EQ(k != nullptr, st == GTEXT_ANIM_OK);
    gtext_anim_keyframes_free(k);
    return (int)st;
  }), 20u);
  EXPECT_GT(oom_sweep([&](Ew & w, bool) {
    GTEXT_Anim_Keyframes * k = nullptr;
    const GTEXT_Anim_Status st = gtext_anim_keyframes_process(w.world, b.get(), &k);
    EXPECT_EQ(k != nullptr, st == GTEXT_ANIM_OK);
    gtext_anim_keyframes_free(k);
    return (int)st;
  }), 20u);
}

TEST(AnimEffectOom, MakingAnEffectAndAnimatingAndReadingTheStyle) {
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.has_pseudo = true;
  o.pseudo = a.t(":before");
  o.timing.present |= GTEXT_ANIM_TIMING_EASING;
  o.easing = a.t("ease-in-out");
  EXPECT_GT(oom_sweep([&](Ew & w, bool) {
    GTEXT_Anim_Effect * e = nullptr;
    return (int)gtext_anim_world_effect_new(w.world, w.h("#a"), a.get(), &o, &e);
  }), 20u);
  EXPECT_GT(oom_sweep([&](Ew & w, bool) {
    GTEXT_Anim_Effect_Options p = duration(1000);
    GTEXT_Anim_Animation * an = nullptr;
    uint64_t id = 0;
    const GTEXT_Anim_Status st = gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &p, nullptr, &id, &an);
    EXPECT_EQ(an != nullptr, st == GTEXT_ANIM_OK);
    return (int)st;
  }), 15u);
  /* the style read of an animated element, with the world's allocator failing in the sampler's hook */
  EXPECT_GT(oom_sweep_with([&](Ew & w) {
    GTEXT_Anim_Effect_Options p = duration(1000);
    GTEXT_Anim_Animation * an = nullptr;
    uint64_t id = 0;
    ASSERT_EQ(gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &p, nullptr, &id, &an), GTEXT_ANIM_OK);
    w.frame();
    w.at(500);
  }, [&](Ew & w, bool) {
    GTEXT_CSSOM_Decl * d = nullptr;
    GTEXT_CSS_Status st = gtext_cssom_computed_style(w.m.doc->d, w.h("#a"), nullptr, 0, &d);
    if (st == GTEXT_CSS_OK) {
      char * text = nullptr;
      size_t n = 0;
      st = gtext_cssom_decl_get_property_value(d, "opacity", 7, &text, &n);   /* the style is made at the first read */
      if (st == GTEXT_CSS_OK) {
        EXPECT_EQ(std::string(text, n), "0.5");
        gtext_css_serialize_buffer_free(nullptr, text);
      }
    }
    gtext_cssom_decl_release(d);
    return (int)st;
  }, 200), 0u);
}

TEST(AnimEffectOom, TheEffectMethods) {
  Arg a;
  a.list("opacity", {"0", "1"});
  Arg b;
  b.list("opacity", {"1", "0.5"}).list("left", {"1px", "2px"});
  GTEXT_Anim_Effect * e = nullptr;
  EXPECT_GT(oom_sweep_with([&](Ew & w) {
    GTEXT_Anim_Effect_Options p = duration(1000);
    ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#a"), a.get(), &p, &e), GTEXT_ANIM_OK);
  }, [&](Ew & w, bool armed) {
    GTEXT_Anim_Status st = gtext_anim_effect_set_keyframes(e, b.get());
    if (st != GTEXT_ANIM_OK) {
      GTEXT_Anim_Keyframes * k = nullptr;
      EXPECT_EQ(gtext_anim_effect_get_keyframes(e, &k), armed ? GTEXT_ANIM_OK : GTEXT_ANIM_OK);
      EXPECT_EQ(frames_text(k), "null/0 linear opacity=0 | null/1 linear opacity=1") << "the keyframes are as they were";
      gtext_anim_keyframes_free(k);
      return (int)st;
    }
    GTEXT_Anim_Effect * copy = nullptr;
    return (int)gtext_anim_world_effect_copy(w.world, e, &copy);
  }), 10u);
}

namespace {

std::string committed(GTEXT_Anim_World * world, const GTEXT_Anim_Animation * a, GTEXT_Anim_Status * status = nullptr) {
  GTEXT_Anim_Style_Values * v = nullptr;
  const GTEXT_Anim_Status st = gtext_anim_world_commit_styles(world, a, &v);
  if (status) {
    *status = st;
  }
  else {
    EXPECT_EQ(st, GTEXT_ANIM_OK);
  }
  std::string out;
  for (size_t i = 0; i < gtext_anim_style_values_count(v); i++) {
    GTEXT_CSS_String n, val;
    EXPECT_TRUE(gtext_anim_style_values_at(v, i, &n, &val));
    out += std::string(i ? "; " : "") + std::string(n.data, n.length) + ": " + std::string(val.data, val.length);
  }
  gtext_anim_style_values_free(v);
  return out;
}

}  // namespace

/* "commit computed styles ... the endpoint-inclusive active interval flag": an animation that has just finished, with no fill, commits its last value; the declarations are the physical longhands. */
TEST(AnimEffectCommit, TheEndpointIsInclusiveAndShorthandsAreLonghands) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"}).list("margin", {"0px", "10px"});
  GTEXT_Anim_Animation * an = w.animate("#a", a, 1000);
  w.frame();
  w.at(500);
  EXPECT_EQ(committed(w.world, an), "margin-bottom: 5px; margin-left: 5px; margin-right: 5px; margin-top: 5px; opacity: 0.5");
  w.at(1000);
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "0.25") << "after the end, with no fill, nothing applies";
  EXPECT_EQ(committed(w.world, an), "margin-bottom: 10px; margin-left: 10px; margin-right: 10px; margin-top: 10px; opacity: 1");
  EXPECT_EQ(gtext_anim_style_values_element(nullptr), nullptr);
}

/* "Remove from partialEffectStack any animation effects whose animation has a higher composite order than animation": the committed value of the lower animation leaves the higher out; of the higher it includes both. */
TEST(AnimEffectCommit, TheEffectsAboveTheAnimationAreLeftOut) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0.2", "0.2"});
  Arg b;
  b.list("opacity", {"0.8", "0.8"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  GTEXT_Anim_Animation * lower = w.animate("#a", a, 1000, nullptr, &o);
  GTEXT_Anim_Animation * higher = w.animate("#a", b, 1000, nullptr, &o);
  w.frame();
  w.at(10);
  EXPECT_EQ(w.v("#a", "opacity"), "0.8");
  EXPECT_EQ(committed(w.world, lower), "opacity: 0.2");
  EXPECT_EQ(committed(w.world, higher), "opacity: 0.8");
  EXPECT_EQ(w.v("#a", "opacity"), "0.8") << "a commit leaves the document as it was";
}

/* The two exceptions: a pseudo-element is no element with a style attribute; an element that is not rendered has no style to commit. And an animation with no effect has no targets. */
TEST(AnimEffectCommit, TheExceptions) {
  Ew w("<style>#n { display: none } #a::before { content: 'x' }</style><div id=a></div><div id=n></div>");
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.has_pseudo = true;
  o.pseudo = a.t("::before");
  GTEXT_Anim_Status st;
  GTEXT_Anim_Animation * pseudo = w.animate("#a", a, 1000, nullptr, &o);
  committed(w.world, pseudo, &st);
  EXPECT_EQ(st, GTEXT_ANIM_NO_MODIFICATION_ALLOWED);
  GTEXT_Anim_Animation * hidden = w.animate("#n", a, 1000);
  committed(w.world, hidden, &st);
  EXPECT_EQ(st, GTEXT_ANIM_INVALID_STATE);
  GTEXT_Anim_Animation * none = nullptr;
  uint64_t id = 0;
  ASSERT_EQ(gtext_anim_world_animation_new(w.world, nullptr, GTEXT_ANIM_TIMELINE_DOCUMENT, &id, &none), GTEXT_ANIM_OK);
  EXPECT_EQ(committed(w.world, none), "");
}

/* "Since the procedure to commit computed styles includes the effect values for the animation even if it is removed": the animation that was replaced still commits. */
TEST(AnimEffectCommit, AReplacedAnimationStillCommits) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0.5", "0.5"});
  Arg b;
  b.list("opacity", {"0.75", "0.75"});
  GTEXT_Anim_Effect_Options o = duration(100);
  o.timing.present |= GTEXT_ANIM_TIMING_FILL;
  o.timing.values.fill = GTEXT_ANIM_FILL_FORWARDS;
  GTEXT_Anim_Animation * first = w.animate("#a", a, 100, nullptr, &o);
  w.animate("#a", b, 100, nullptr, &o);
  w.frame();
  w.at(200);
  w.frame();
  GTEXT_Anim_Animation_State s;
  ASSERT_EQ(gtext_anim_animation_state(first, {true, 200}, &s), GTEXT_ANIM_OK);
  ASSERT_EQ(s.replace_state, GTEXT_ANIM_REPLACE_REMOVED);
  EXPECT_EQ(committed(w.world, first), "opacity: 0.5");
}

/* "An animation effect is current if ... in the after phase and is associated with an animation with a playback rate < 0": a finished animation with no fill is not relevant, and the same animation played backwards from its end is,
   though it applies nothing yet (the same of a CSS animation: gtext_anim_effect_is_relevant()). */
TEST(AnimEffectRelevance, AnEffectInItsAfterPhaseOfAnAnimationThatPlaysBackwardsIsCurrent) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Animation * an = w.animate("#a", a, 100);
  w.frame();
  w.at(200);
  w.frame();
  EXPECT_EQ(w.list("#a"), "") << "finished, no fill: not current, not in effect";
  ASSERT_EQ(gtext_anim_animation_set_playback_rate(an, -1.0, {true, 200}), GTEXT_ANIM_OK);
  gtext_anim_world_touch(w.world);
  GTEXT_Anim_Animation_State s;
  ASSERT_EQ(gtext_anim_animation_state(an, {true, 200}, &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.play_state, GTEXT_ANIM_PLAY_RUNNING) << "it runs back from its end";
  EXPECT_EQ(w.list("#a"), "S:0") << "after phase, rate below zero: current";
  GTEXT_Anim_Computed_Timing c{};
  c.phase = GTEXT_ANIM_PHASE_BEFORE;
  EXPECT_FALSE(gtext_anim_effect_is_relevant(&c, GTEXT_ANIM_PLAY_RUNNING, -1.0)) << "before phase and a negative rate: not";
  EXPECT_TRUE(gtext_anim_effect_is_relevant(&c, GTEXT_ANIM_PLAY_RUNNING, 1.0));
  EXPECT_FALSE(gtext_anim_effect_is_relevant(nullptr, GTEXT_ANIM_PLAY_RUNNING, 1.0));
}

/* The effect of a CSS transition has two keyframes, at 0 and at 1, of the property it transitions, with the values it goes from and to (computed: a `var()` is its value); its easing is linear. A transition that is not in the
   document has none; the effect of a CSS animation reads its target and composite from the style, and its keyframes are not built. */
TEST(AnimEffectCssView, TheKeyframesOfATransitionAndTheMembersOfTheEffectOfAnAnimation) {
  Ew w("<style>:root { --end: 100px } #t { left: 0px; position: relative; transition: left 100s steps(2) } #t.go { left: var(--end) } @keyframes k { to { opacity: 0 } } #k { animation: k 100s; animation-composition: add }</style><div id=t></div><div id=k></div>");
  w.at(0);
  w.flush("#t");
  w.flush("#k");
  GTEXT_CSSOM_Decl * unused = nullptr;
  (void)unused;
  GTEXT_Markup_Node * t = w.m.el("#t");
  ASSERT_EQ(gtext_markup_element_set_attribute(t, nullptr, nullptr, "class", "go", 2), GTEXT_MARKUP_OK);
  w.flush("#t");
  GTEXT_Anim_List * l = nullptr;
  ASSERT_EQ(gtext_anim_world_get_animations(w.world, w.h("#t"), nullptr, 0, false, &l), GTEXT_ANIM_OK);
  GTEXT_Anim_Info info{};
  ASSERT_TRUE(gtext_anim_list_at(l, 0, &info));
  GTEXT_Anim_Animation * an = nullptr;
  ASSERT_EQ(gtext_anim_world_control(w.world, info.kind, info.id, &an), GTEXT_ANIM_OK);
  gtext_anim_list_free(l);
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, an, &e), GTEXT_ANIM_OK);
  ASSERT_NE(e, nullptr);
  GTEXT_Anim_Keyframes * k = nullptr;
  ASSERT_EQ(gtext_anim_effect_get_keyframes(e, &k), GTEXT_ANIM_OK);
  EXPECT_EQ(frames_text(k), "0.000000/0 linear left=0px | 1.000000/1 linear left=100px");
  gtext_anim_keyframes_free(k);
  const void * el = nullptr;
  GTEXT_CSS_String ps;
  ASSERT_EQ(gtext_anim_effect_get_target(e, &el, &ps), GTEXT_ANIM_OK);
  EXPECT_EQ(el, w.h("#t"));
  EXPECT_EQ(gtext_anim_effect_get_composite(e), GTEXT_ANIM_COMPOSITE_REPLACE);
  EXPECT_EQ(gtext_anim_effect_set_composite(e, GTEXT_ANIM_COMPOSITE_ADD), GTEXT_ANIM_NOT_SUPPORTED) << "what the style owns is not changed by script yet";
  EXPECT_EQ(gtext_anim_effect_set_target(e, nullptr), GTEXT_ANIM_NOT_SUPPORTED) << "the target of what the style owns is not changed by script yet";
  EXPECT_EQ(gtext_anim_effect_get_target(e, &el, &ps), GTEXT_ANIM_OK);
  /* the effect of the CSS animation */
  GTEXT_Anim_Animation * ka = nullptr;
  ASSERT_EQ(gtext_anim_world_get_animations(w.world, w.h("#k"), nullptr, 0, false, &l), GTEXT_ANIM_OK);
  ASSERT_TRUE(gtext_anim_list_at(l, 0, &info));
  ASSERT_EQ(gtext_anim_world_control(w.world, info.kind, info.id, &ka), GTEXT_ANIM_OK);
  gtext_anim_list_free(l);
  GTEXT_Anim_Effect * ke = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, ka, &ke), GTEXT_ANIM_OK);
  ASSERT_NE(ke, nullptr);
  EXPECT_EQ(gtext_anim_effect_get_composite(ke), GTEXT_ANIM_COMPOSITE_ADD) << "animation-composition of its place in the list";
  ASSERT_EQ(gtext_anim_effect_get_keyframes(ke, &k), GTEXT_ANIM_OK);
  EXPECT_EQ(frames_text(k), "0.000000/0 ease c2 opacity=1 | 1.000000/1 ease opacity=0") << "the generated initial keyframe has the animation's composite operation, add here";
  gtext_anim_keyframes_free(k);
  GTEXT_Anim_Effect * again = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, ka, &again), GTEXT_ANIM_OK);
  EXPECT_EQ(again, ke) << "one effect object for an animation";
  GTEXT_Anim_Effect_Timing timing;
  GTEXT_CSS_String easing;
  ASSERT_EQ(gtext_anim_effect_get_timing(ke, &timing, &easing), GTEXT_ANIM_OK);
  EXPECT_EQ(timing.duration, 100000);
  EXPECT_EQ(std::string(easing.data, easing.length), "ease");
}

/* A transition of a custom property to or from the guaranteed-invalid value (`unset` on it): the keyframe of that end has the empty value, as the pinned custom-property-and-allow-discrete pages expect, and not
   the `initial` the transition writes the value as, which no computed value is. */
TEST(AnimEffectCssView, TheKeyframeOfATransitionToTheGuaranteedInvalidValueIsEmpty) {
  Ew w("<style>#t { transition: --x 100s step-start; transition-behavior: allow-discrete; --x: a } #t.go { --x: unset }</style><div id=t></div>");
  w.at(0);
  w.flush("#t");
  GTEXT_Markup_Node * t = w.m.el("#t");
  ASSERT_EQ(gtext_markup_element_set_attribute(t, nullptr, nullptr, "class", "go", 2), GTEXT_MARKUP_OK);
  w.flush("#t");
  GTEXT_Anim_List * l = nullptr;
  ASSERT_EQ(gtext_anim_world_get_animations(w.world, w.h("#t"), nullptr, 0, false, &l), GTEXT_ANIM_OK);
  GTEXT_Anim_Info info{};
  ASSERT_TRUE(gtext_anim_list_at(l, 0, &info));
  GTEXT_Anim_Animation * an = nullptr;
  ASSERT_EQ(gtext_anim_world_control(w.world, info.kind, info.id, &an), GTEXT_ANIM_OK);
  gtext_anim_list_free(l);
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, an, &e), GTEXT_ANIM_OK);
  GTEXT_Anim_Keyframes * k = nullptr;
  ASSERT_EQ(gtext_anim_effect_get_keyframes(e, &k), GTEXT_ANIM_OK);
  EXPECT_EQ(frames_text(k), "0.000000/0 linear --x=a | 1.000000/1 linear --x=");
  gtext_anim_keyframes_free(k);
}

/* Web Animations 2, "Effect accumulation": "the property value on the final keyframe in property-specific keyframes" is the value the composite operation made of it when that keyframe is the endpoint being processed. With a
   composite operation of add, underlying 10px, keyframes of 1px and 2px and the second iteration at its middle: the first endpoint accumulates the raw final keyframe (2px, then 11px) to 13px, the final endpoint (12px)
   accumulates itself to 24px, and the middle is 18.5px (not 13.5px, which a raw final keyframe gives). */
TEST(AnimEffectStack, IterationAccumulationOfTheFinalEndpointUsesTheCompositedValue) {
  Ew w("<div id=a style='letter-spacing: 10px'></div>");
  w.at(0);
  Arg a;
  a.list("letterSpacing", {"1px", "2px"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.has_composite = true;
  o.composite = GTEXT_ANIM_COMPOSITE_ADD;
  o.timing.present |= GTEXT_ANIM_TIMING_ITERATIONS;
  o.timing.values.iterations = 3;
  o.has_iteration_composite = true;
  o.iteration_composite = GTEXT_ANIM_ITERATION_ACCUMULATE;
  w.animate("#a", a, 1000, nullptr, &o);
  w.frame();
  w.at(500);
  EXPECT_EQ(w.v("#a", "letter-spacing"), "11.5px") << "the first iteration: 10 + 1.5";
  w.at(1500);
  EXPECT_EQ(w.v("#a", "letter-spacing"), "18.5px");
}

/* An effect the style owns stays with its animation: the effect of a CSS animation is not given to a script animation and a script animation does not take it ("not built": NotSupported, nothing changes). */
TEST(AnimEffectObject, TheEffectOfACssAnimationIsNotMovedAndANewAnimationRefusesIt) {
  Ew w("<style>@keyframes k { to { opacity: 0 } } #a { animation: k 100s }</style><div id=a></div>");
  w.at(0);
  w.flush("#a");
  GTEXT_Anim_List * l = nullptr;
  ASSERT_EQ(gtext_anim_world_get_animations(w.world, w.h("#a"), nullptr, 0, false, &l), GTEXT_ANIM_OK);
  GTEXT_Anim_Info info{};
  ASSERT_TRUE(gtext_anim_list_at(l, 0, &info));
  GTEXT_Anim_Animation * css = nullptr;
  ASSERT_EQ(gtext_anim_world_control(w.world, info.kind, info.id, &css), GTEXT_ANIM_OK);
  gtext_anim_list_free(l);
  GTEXT_Anim_Effect * view = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, css, &view), GTEXT_ANIM_OK);
  ASSERT_NE(view, nullptr);
  uint64_t id = 0;
  GTEXT_Anim_Animation * mine = nullptr;
  EXPECT_EQ(gtext_anim_world_animation_new(w.world, view, GTEXT_ANIM_TIMELINE_DOCUMENT, &id, &mine), GTEXT_ANIM_NOT_SUPPORTED);
  EXPECT_EQ(mine, nullptr);
  EXPECT_EQ(gtext_anim_animation_effect(css), view);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Animation * script = w.animate("#a", a, 100);
  EXPECT_EQ(gtext_anim_animation_set_effect_object(script, view, {true, 0}), GTEXT_ANIM_NOT_SUPPORTED) << "the view has nothing of its own to move";
  EXPECT_NE(gtext_anim_animation_effect(script), nullptr);
  EXPECT_EQ(gtext_anim_animation_effect(css), view);
}

namespace {

/// The CSS animation (or transition) `index` of `selector` as an Animation script holds.
GTEXT_Anim_Animation * css_animation(Ew & w, const char * selector, size_t index = 0) {
  GTEXT_Anim_List * l = nullptr;
  EXPECT_EQ(gtext_anim_world_get_animations(w.world, w.h(selector), nullptr, 0, false, &l), GTEXT_ANIM_OK);
  GTEXT_Anim_Info info{};
  EXPECT_TRUE(gtext_anim_list_at(l, index, &info));
  GTEXT_Anim_Animation * an = nullptr;
  EXPECT_EQ(gtext_anim_world_control(w.world, info.kind, info.id, &an), GTEXT_ANIM_OK);
  gtext_anim_list_free(l);
  return an;
}

/// `transitionProperty` of the transition an Animation holds (the CSSTransition object), whether or not getAnimations() has it ("" for none).
std::string transition_property(Ew & w, GTEXT_Anim_Animation * an) {
  for (size_t c = 0; c < gtext_anim_world_control_count(w.world); c++) {
    GTEXT_Anim_Kind kind;
    uint64_t id = 0;
    GTEXT_Anim_Animation * a = nullptr;
    if (gtext_anim_world_control_at(w.world, c, &kind, &id, &a) && a == an) {
      bool found = false;
      GTEXT_Anim_Info info{};
      EXPECT_EQ(gtext_anim_world_find(w.world, kind, id, &found, &info), GTEXT_ANIM_OK);
      return found ? std::string(info.name.data, info.name.length) : "";
    }
  }
  return "";
}

void set_style(Ew & w, const char * selector, const std::string & text) {
  ASSERT_EQ(gtext_markup_element_set_attribute(w.m.el(selector), nullptr, nullptr, "style", text.data(), text.size()), GTEXT_MARKUP_OK);
}

}  // namespace

/* CSS Animations 2, "Animations": "After a successful call to setKeyframes() on the KeyframeEffect associated with a CSSAnimation, any subsequent change to matching @keyframes rules or the resolved value of the
   animation-timing-function property for the target element will not be reflected in that animation"; the timing properties still are. The keyframes are script's, in the place of the animation in the list. */
TEST(AnimEffectReplaced, SetKeyframesOnTheEffectOfACssAnimationReplacesWhatTheRuleGives) {
  Ew w("<style>@keyframes k { from { left: 0px } to { left: 100px } } #a { position: relative; animation: k 100s linear }</style><div id=a></div>");
  w.at(0);
  w.flush("#a");
  GTEXT_Anim_Animation * css = css_animation(w, "#a");
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, css, &e), GTEXT_ANIM_OK);
  w.frame();   /* the play task of the Animation script holds is ready at the frame */
  w.at(50000);
  EXPECT_EQ(w.v("#a", "left"), "50px");
  Arg a;
  a.list("left", {"200px", "400px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, a.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "left"), "300px") << "the new keyframes at the time the animation has";
  GTEXT_Anim_Keyframes * k = nullptr;
  ASSERT_EQ(gtext_anim_effect_get_keyframes(e, &k), GTEXT_ANIM_OK);
  EXPECT_EQ(frames_text(k), "null/0 linear left=200px | null/1 linear left=400px");
  gtext_anim_keyframes_free(k);
  /* the animation's timing is the style's: a longer duration is reflected, and the keyframes are not */
  set_style(w, "#a", "animation-duration: 200s");
  w.flush("#a");
  EXPECT_EQ(w.v("#a", "left"), "250px") << "a quarter of the way through 200 seconds, in the script's keyframes";
  /* the rule is not reflected: another set of keyframes under the same name changes nothing */
  GTEXT_Anim_Info info{};
  EXPECT_EQ(w.list("#a"), "A:k");
  (void)info;
}

/* "After successfully setting the effect of a CSSAnimation to null or some AnimationEffect other than the original KeyframeEffect, all subsequent changes to animation properties other than animation-name,
   animation-play-state, or animation-timeline will not be reflected in that animation": the timing is the new effect's. */
TEST(AnimEffectReplaced, ReplacingTheEffectOfACssAnimationWithAScriptEffectLocksItsTiming) {
  Ew w("<style>@keyframes k { from { left: 0px } to { left: 100px } } #a { position: relative; animation: k 100s linear }</style><div id=a></div>");
  w.at(0);
  w.flush("#a");
  GTEXT_Anim_Animation * css = css_animation(w, "#a");
  w.frame();
  w.at(50000);
  GTEXT_Anim_Effect_Options o = duration(200000);
  Arg a;
  a.list("top", {"0px", "100px"});
  GTEXT_Anim_Effect * mine = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#a"), a.get(), &o, &mine), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(css, mine, {true, 50000}), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_animation_effect(css), mine);
  EXPECT_EQ(w.v("#a", "left"), "auto") << "the effect of the rule is not sampled any more: the underlying value";
  EXPECT_EQ(w.v("#a", "top"), "25px") << "the new effect, at the time the animation has (50 s of 200 s)";
  {
    GTEXT_Anim_List * l = nullptr;
    ASSERT_EQ(gtext_anim_world_get_animations(w.world, w.h("#a"), nullptr, 0, false, &l), GTEXT_ANIM_OK);
    GTEXT_Anim_Info info{};
    ASSERT_TRUE(gtext_anim_list_at(l, 0, &info));
    EXPECT_EQ(info.computed.end_time, 200000.0) << "the record of the style reads the timing of the Animation, which is the new effect's";
    gtext_anim_list_free(l);
  }
  set_style(w, "#a", "animation-duration: 10s");
  w.flush("#a");
  EXPECT_EQ(w.v("#a", "top"), "25px") << "the duration of the style is not reflected";
  GTEXT_Anim_Effect_Timing t;
  GTEXT_CSS_String easing;
  ASSERT_EQ(gtext_anim_effect_get_timing(mine, &t, &easing), GTEXT_ANIM_OK);
  EXPECT_EQ(t.duration, 200000.0);
  /* a null effect: the style's value stands, and the animation is finished */
  ASSERT_EQ(gtext_anim_animation_set_effect_object(css, nullptr, {true, 50000}), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "top"), "auto");
  GTEXT_Anim_Animation_State st;
  ASSERT_EQ(gtext_anim_animation_state(css, {true, 50000}, &st), GTEXT_ANIM_OK);
  EXPECT_EQ(st.play_state, GTEXT_ANIM_PLAY_FINISHED);
  GTEXT_Anim_Effect * none = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, css, &none), GTEXT_ANIM_OK);
  EXPECT_EQ(none, nullptr);
}

/* "Animation classes" and the composite order of CSS Animations 2: a replaced effect is stacked at the place of its animation in the `animation-name` list, not above the effects of the list. */
TEST(AnimEffectReplaced, AReplacedEffectKeepsThePlaceOfItsAnimationInTheList) {
  Ew w("<style>@keyframes a1 { from { left: 0px } to { left: 100px } } @keyframes a2 { from { left: 10px } to { left: 10px } }"
       " #a { position: relative; animation: a1 100s linear, a2 100s linear; animation-composition: replace, add }</style><div id=a></div>");
  w.at(0);
  w.flush("#a");
  GTEXT_Anim_Animation * first = css_animation(w, "#a", 0);
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, first, &e), GTEXT_ANIM_OK);
  w.frame();
  w.at(50000);
  EXPECT_EQ(w.v("#a", "left"), "60px");
  Arg a;
  a.list("left", {"500px", "500px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, a.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "left"), "510px") << "the replaced effect is below the add of the second animation: 500 + 10";
}

/* Transitions 2: the effect of a transition is a keyframe effect whose keyframes script may replace; the transition stays what it is for the style (its property, a reversal), and applies no value of its own. */
TEST(AnimEffectReplaced, TheEffectOfATransitionCanBeReplacedAndTheTransitionStaysRunning) {
  Ew w("<style>#t { left: 0px; position: relative; transition: left 100s linear } #t.go { left: 100px }</style><div id=t></div>");
  w.at(0);
  w.flush("#t");
  ASSERT_EQ(gtext_markup_element_set_attribute(w.m.el("#t"), nullptr, nullptr, "class", "go", 2), GTEXT_MARKUP_OK);
  w.flush("#t");
  GTEXT_Anim_Animation * tr = css_animation(w, "#t");
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, tr, &e), GTEXT_ANIM_OK);
  Arg a;
  a.list("left", {"200px", "300px", "100px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, a.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#t", "left"), "200px") << "Keyframes set using setKeyframes() are reflected in computed style for a running transition";
  w.frame();
  w.at(50000);
  EXPECT_EQ(w.v("#t", "left"), "300px");
  EXPECT_EQ(w.list("#t"), "T:left") << "it is still a transition of left";
  /* a null effect: no value of its own, and the transition is finished */
  ASSERT_EQ(gtext_anim_animation_set_effect_object(tr, nullptr, {true, 50000}), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#t", "left"), "100px") << "style is updated: the end value";
  EXPECT_EQ(w.list("#t"), "") << "\"An animation is relevant if its associated effect is relevant\": with none, getAnimations() does not have it";
  EXPECT_EQ(transition_property(w, tr), "left") << "it still reports the original transition property";
}

/* "On an error no animation was made": animate() that fails for lack of memory leaves no animation of the world behind, whichever allocation it was. */
TEST(AnimEffectOom, AFailedAnimateLeavesNoAnimation) {
  Arg a;
  a.list("opacity", {"0", "1"});
  for (size_t n = 1; n < 200; n++) {
    FaultAllocator fa;
    {
      Ew w(PAGE, &fa.alloc);
      w.at(0);
      GTEXT_Anim_Effect_Options o = duration(100);
      GTEXT_Anim_Animation * an = nullptr;
      uint64_t id = 7;
      fa.arm(n);
      const GTEXT_Anim_Status st = gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &o, nullptr, &id, &an);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        break;
      }
      EXPECT_EQ(st, GTEXT_ANIM_OOM) << n;
      EXPECT_EQ(an, nullptr) << n;
      EXPECT_EQ(id, 0u) << n;
      EXPECT_EQ(gtext_anim_world_control_count(w.world), 0u) << n << ": no animation was made";
      EXPECT_EQ(w.list(nullptr), "") << n;
      GTEXT_Anim_Animation * again = nullptr;
      ASSERT_EQ(gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &o, nullptr, &id, &again), GTEXT_ANIM_OK) << n;
      EXPECT_EQ(w.list(nullptr), "S:0") << n << ": and the next one is the first";
    }
    EXPECT_TRUE(fa.live.empty()) << n;
  }
}

/* "Animation classes" gives a CSS Transition the lowest composite order, so the effects above it are composited over its current value: an `add` animation over a transition at 50 pixels adds to 50, not to the
   end value the style change made (the transition sampler used to be applied only to a property no animation applied, and the animation composited over the after-change value). */
TEST(AnimEffectStack, ARunningTransitionIsTheUnderlyingValueOfTheEffectsAboveIt) {
  Ew w("<style>#t { left: 0px; position: relative; transition: left 100s linear } #t.go { left: 100px }</style><div id=t></div>");
  w.at(0);
  w.flush("#t");
  ASSERT_EQ(gtext_markup_element_set_attribute(w.m.el("#t"), nullptr, nullptr, "class", "go", 2), GTEXT_MARKUP_OK);
  w.flush("#t");
  w.at(50000);
  EXPECT_EQ(w.v("#t", "left"), "50px");
  GTEXT_Anim_Effect_Options o = duration(1000000);
  o.has_composite = true;
  o.composite = GTEXT_ANIM_COMPOSITE_ADD;
  Arg a;
  a.list("left", {"10px", "10px"});
  GTEXT_Anim_Animation * an = w.animate("#t", a, 1000000, nullptr, &o);
  w.frame();
  EXPECT_EQ(w.v("#t", "left"), "60px") << "the animation adds to the transition's value";
  EXPECT_EQ(committed(w.world, an), "left: 60px") << "and so does commitStyles(), which is made with the transitions";
  GTEXT_Anim_Effect_Options r = duration(1000000);
  Arg b;
  b.list("top", {"5px", "5px"});
  (void)w.animate("#t", b, 1000000, nullptr, &r);
  w.frame();
  EXPECT_EQ(w.v("#t", "left"), "60px") << "an animation of another property leaves the transition alone";
  EXPECT_EQ(w.v("#t", "top"), "5px");
}

/* The implicit keyframes of an effect are made from the underlying value (Web Animations 1, "The effect value of a keyframe effect": "a new keyframe ... with the underlying value"), which is the transition's value. */
TEST(AnimEffectStack, TheImplicitKeyframeOfAnEffectIsTheValueOfTheTransitionBelow) {
  Ew w("<style>#t { left: 0px; position: relative; transition: left 100s linear } #t.go { left: 100px }</style><div id=t></div>");
  w.at(0);
  w.flush("#t");
  ASSERT_EQ(gtext_markup_element_set_attribute(w.m.el("#t"), nullptr, nullptr, "class", "go", 2), GTEXT_MARKUP_OK);
  w.flush("#t");
  w.at(50000);
  Arg a;
  a.frame({{"left", "200px"}}, 0.0);
  GTEXT_Anim_Animation * an = w.animate("#t", a, 100000);
  w.frame();
  w.at(75000);
  /* from 200px at 0 to the underlying value at 1: the transition has moved on to 75px, and the effect is a quarter of the way from 200 to 75 */
  EXPECT_EQ(w.v("#t", "left"), "168.75px");
  (void)an;
}

/// The effect of the first animation of `selector`.
GTEXT_Anim_Effect * css_effect(Ew & w, const char * selector) {
  GTEXT_Anim_List * l = nullptr;
  EXPECT_EQ(gtext_anim_world_get_animations(w.world, w.h(selector), nullptr, 0, false, &l), GTEXT_ANIM_OK);
  GTEXT_Anim_Info info{};
  EXPECT_TRUE(gtext_anim_list_at(l, 0, &info));
  GTEXT_Anim_Animation * an = nullptr;
  EXPECT_EQ(gtext_anim_world_control(w.world, info.kind, info.id, &an), GTEXT_ANIM_OK);
  gtext_anim_list_free(l);
  GTEXT_Anim_Effect * e = nullptr;
  EXPECT_EQ(gtext_anim_world_effect_of(w.world, an, &e), GTEXT_ANIM_OK);
  return e;
}

/// The keyframes of the effect of the first animation of `selector`, as text (the format of frames_text()).
std::string css_keyframes(Ew & w, const char * selector, GTEXT_Anim_Status * status = nullptr, GTEXT_Anim_Effect * effect = nullptr) {
  GTEXT_Anim_Effect * e = effect ? effect : css_effect(w, selector);
  GTEXT_Anim_Keyframes * k = nullptr;
  const GTEXT_Anim_Status st = gtext_anim_effect_get_keyframes(e, &k);
  if (status) {
    *status = st;
  }
  else {
    EXPECT_EQ(st, GTEXT_ANIM_OK);
  }
  const std::string out = k ? frames_text(k) : "";
  gtext_anim_keyframes_free(k);
  return out;
}

/* CSS Animations 2, "Processing Keyframes" (the pinned page css/css-animations/KeyframeEffect-getKeyframes.tentative.html): the keyframes of a CSS animation are computed ones, in the computed order, with the
   initial and the final keyframe made from the element's computed values where a property lacks one, and blocks of one offset grouped by their timing function and composite operation. */
TEST(AnimEffectCssKeyframes, TheKeyframesAreTheComputedOnesOfTheRule) {
  Ew w(R"(<style>
    :root { --var-100px: 100px }
    @keyframes empty { }
    @keyframes emptyframes { from { } to { } }
    @keyframes onlytiming { from { animation-timing-function: linear } to { } }
    @keyframes simple { from { color: rgb(0, 0, 0) } to { color: rgb(255, 255, 255) } }
    @keyframes timing { from { color: rgb(0, 0, 0); animation-timing-function: linear } 50% { color: rgb(0, 0, 255); animation-timing-function: ease-in-out } to { color: rgb(255, 255, 255); animation-timing-function: step-end } }
    @keyframes omit-to { from { color: rgb(0, 0, 255) } }
    @keyframes omit-from-to { 50% { color: rgb(0, 0, 255) } }
    @keyframes shorthand { from { margin: 8px } to { margin: 16px } }
    @keyframes partial { from { margin-top: 50px; margin-bottom: 100px } to { margin-top: 150px !important; margin-bottom: 200px } }
    @keyframes merge { from { color: rgb(0, 0, 0); animation-timing-function: step-end } to { color: rgb(255, 255, 255) } from { margin-top: 8px; animation-timing-function: linear } to { margin-top: 16px } }
    @keyframes equiv { from { margin-top: 0px; animation-timing-function: steps(1, end) } from { margin-right: 0px; animation-timing-function: step-end } 50% { margin-top: 10px } to { margin-top: 20px } }
    @keyframes composite { from { color: rgb(0, 0, 0); animation-composition: add } 50% { color: rgb(0, 0, 255) } to { color: rgb(255, 255, 255) } }
    @keyframes vars { to { transform: translate(var(--var-100px), 0) } }
    @keyframes nonanimatable { from { animation-duration: 3s } to { animation-duration: 5s } }
    @keyframes overriding { from { padding-top: 50px } 50%, from { padding-top: 30px } 75%, 85%, 50% { padding-top: 20px } 100%, 85% { padding-top: 70px } 85.1% { padding-top: 60px } 85% { padding-top: 30px } }
    #empty { animation: empty 100s } #emptyframes { animation: emptyframes 100s } #onlytiming { animation: onlytiming 100s } #simple { animation: simple 100s } #timing { animation: timing 100s } #omit-to { animation: omit-to 100s; color: rgb(1, 2, 3) }
    #omit-from-to { animation: omit-from-to 100s; color: rgb(9, 9, 9) } #shorthand { animation: shorthand 100s } #partial { animation: partial 100s; margin-top: 250px }
    #merge { animation: merge 100s } #equiv { animation: equiv 100s } #composite { animation: composite 100s; animation-composition: accumulate } #vars { animation: vars 100s }
    #nonanimatable { animation: nonanimatable 100s } #overriding { animation: overriding 100s }
  </style><div id=empty></div><div id=emptyframes></div><div id=onlytiming></div><div id=simple></div><div id=timing></div><div id=omit-to></div><div id=omit-from-to></div><div id=shorthand></div><div id=partial></div><div id=merge></div><div id=equiv></div>
  <div id=composite></div><div id=vars></div><div id=nonanimatable></div><div id=overriding></div>)");
  w.at(0);
  for (const char * id : {"#empty", "#emptyframes", "#onlytiming", "#nonanimatable", "#simple", "#timing", "#omit-to", "#omit-from-to", "#shorthand", "#partial", "#merge", "#equiv", "#composite", "#vars", "#overriding"}) {
    w.flush(id);
  }
  EXPECT_EQ(css_keyframes(w, "#empty"), "");
  EXPECT_EQ(css_keyframes(w, "#emptyframes"), "") << "blocks with no declarations are no keyframes";
  EXPECT_EQ(css_keyframes(w, "#onlytiming"), "") << "nor are blocks that only have a timing function";
  EXPECT_EQ(css_keyframes(w, "#nonanimatable"), "") << "nor blocks of properties that are not animatable";
  EXPECT_EQ(css_keyframes(w, "#simple"), "0.000000/0 ease color=rgb(0, 0, 0) | 1.000000/1 ease color=rgb(255, 255, 255)");
  EXPECT_EQ(css_keyframes(w, "#timing"),
      "0.000000/0 linear color=rgb(0, 0, 0) | 0.500000/0.5 ease-in-out color=rgb(0, 0, 255) | 1.000000/1 steps(1) color=rgb(255, 255, 255)");
  EXPECT_EQ(css_keyframes(w, "#omit-to"), "0.000000/0 ease color=rgb(0, 0, 255) | 1.000000/1 ease c1 color=rgb(1, 2, 3)") << "the final keyframe is made from the element's computed value, with the animation's composite operation (replace)";
  EXPECT_EQ(css_keyframes(w, "#omit-from-to"),
      "0.000000/0 ease c1 color=rgb(9, 9, 9) | 0.500000/0.5 ease color=rgb(0, 0, 255) | 1.000000/1 ease c1 color=rgb(9, 9, 9)");
  EXPECT_EQ(css_keyframes(w, "#shorthand"),
      "0.000000/0 ease marginBottom=8px marginLeft=8px marginRight=8px marginTop=8px | 1.000000/1 ease marginBottom=16px marginLeft=16px marginRight=16px marginTop=16px");
  EXPECT_EQ(css_keyframes(w, "#partial"), "0.000000/0 ease marginBottom=100px marginTop=50px | 1.000000/1 ease marginBottom=200px marginTop=250px") << "the !important declaration is ignored, and the final keyframe takes the element's value";
  EXPECT_EQ(css_keyframes(w, "#merge"),
      "0.000000/0 steps(1) color=rgb(0, 0, 0) | 0.000000/0 linear marginTop=8px | 1.000000/1 ease color=rgb(255, 255, 255) marginTop=16px");
  EXPECT_EQ(css_keyframes(w, "#equiv"),
      "0.000000/0 steps(1) marginRight=0px marginTop=0px | 0.500000/0.5 ease marginTop=10px | 1.000000/1 ease marginRight=0px marginTop=20px") << "step-end and steps(1, end) are one timing function, and the final keyframe takes the element's value of margin-right";
  EXPECT_EQ(css_keyframes(w, "#composite"),
      "0.000000/0 ease c2 color=rgb(0, 0, 0) | 0.500000/0.5 ease color=rgb(0, 0, 255) | 1.000000/1 ease color=rgb(255, 255, 255)") << "a keyframe that declares no composite operation is auto";
  EXPECT_EQ(css_keyframes(w, "#overriding"),
      "0.000000/0 ease paddingTop=30px | 0.500000/0.5 ease paddingTop=20px | 0.750000/0.75 ease paddingTop=20px | 0.850000/0.85 ease paddingTop=30px | 0.851000/0.851 ease paddingTop=60px | 1.000000/1 ease paddingTop=70px");
  const std::string v = css_keyframes(w, "#vars");
  EXPECT_NE(v.find("transform=translate(100px, 0px)"), std::string::npos) << v;
  EXPECT_NE(v.find("transform=none"), std::string::npos) << "the initial keyframe is the computed value, none";
}

/* The keyframes of a CSS animation, made with the world's allocator failing at each allocation in turn: the call reports out of memory, nothing is left, and the same call goes through. */
TEST(AnimEffectOom, TheComputedKeyframesOfACssAnimation) {
  const std::string page = "<style>@keyframes k { from { margin: 8px; animation-timing-function: linear } 50% { color: rgb(0, 0, 255) } to { margin-top: 20px } } #a { animation: k 100s; color: rgb(1, 2, 3) }</style><div id=a></div>";
  size_t failures = 0;
  for (size_t n = 1; n < 400; n++) {
    FaultAllocator fa;
    {
      Ew w(page, &fa.alloc);
      w.at(0);
      w.flush("#a");
      GTEXT_Anim_Effect * e = css_effect(w, "#a");
      fa.arm(n);
      GTEXT_Anim_Status st = GTEXT_ANIM_OK;
      const std::string got = css_keyframes(w, "#a", &st, e);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(st, GTEXT_ANIM_OK);
        EXPECT_NE(got.find("marginLeft=8px"), std::string::npos);
        break;
      }
      failures++;
      EXPECT_TRUE(st == GTEXT_ANIM_OOM || st == GTEXT_ANIM_INVALID) << n << ": " << st;
      EXPECT_EQ(got, "") << n;
    }
    EXPECT_TRUE(fa.live.empty()) << n << ": " << fa.live.size() << " left";
    EXPECT_EQ(fa.bad_frees, 0u);
  }
  EXPECT_GT(failures, 20u);
}

/* "Hand control of the left property over to top's transition": a transition whose keyframes are replaced by ones that animate nothing on its property applies no value of its own, and the property has the value of the style. */
TEST(AnimEffectReplaced, ATransitionWhoseNewKeyframesLeaveItsPropertyAloneAppliesNoValue) {
  Ew w("<style>#t { left: 0px; position: relative; transition: left 100s linear } #t.go { left: 100px }</style><div id=t></div>");
  w.at(0);
  w.flush("#t");
  ASSERT_EQ(gtext_markup_element_set_attribute(w.m.el("#t"), nullptr, nullptr, "class", "go", 2), GTEXT_MARKUP_OK);
  w.flush("#t");
  GTEXT_Anim_Animation * tr = css_animation(w, "#t");
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, tr, &e), GTEXT_ANIM_OK);
  w.frame();
  w.at(50000);
  EXPECT_EQ(w.v("#t", "left"), "50px");
  Arg a;
  a.list("top", {"10px", "20px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, a.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#t", "left"), "100px") << "the transition does not apply a value of its own: the value the style change made";
  EXPECT_EQ(w.v("#t", "top"), "15px");
}

/* A world that never lets go of what script made pays for every animation at every read (the pattern "Replacing animations" exists for is thousands of animate() calls): the binding says what nothing refers to
   any more, and the world drops it when it can no longer be seen. */
TEST(AnimEffectRelease, AnAnimationTheBindingLetsGoOfIsDroppedWhenItCanNoLongerBeSeen) {
  FaultAllocator fa;
  Ew w(PAGE, &fa.alloc);
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  uint64_t id = 0;
  GTEXT_Anim_Effect_Options o = duration(1000);
  GTEXT_Anim_Effect * effect = nullptr;
  GTEXT_Anim_Animation * an = nullptr;
  ASSERT_EQ(gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &o, &effect, &id, &an), GTEXT_ANIM_OK);
  w.frame();
  EXPECT_EQ(gtext_anim_world_control_count(w.world), 1u);
  while (gtext_anim_animation_note_count(an)) {
    gtext_anim_animation_notes_clear(an);   /* the host has taken what it owed */
  }
  const size_t held = fa.live.size();
  ASSERT_EQ(gtext_anim_world_release_effect(w.world, effect), GTEXT_ANIM_OK);
  EXPECT_EQ(fa.live.size(), held) << "an effect an Animation holds is not freed under it";
  ASSERT_EQ(gtext_anim_world_release(w.world, an), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_world_control_count(w.world), 1u) << "it runs: it holds a value on the page, whatever the binding does";
  GTEXT_Anim_Animation * again = nullptr;
  EXPECT_EQ(gtext_anim_world_control(w.world, GTEXT_ANIM_KIND_SCRIPT, id, &again), GTEXT_ANIM_OK);
  EXPECT_EQ(again, an) << "the binding can make its wrapper again by the id";
  ASSERT_EQ(gtext_anim_world_release(w.world, an), GTEXT_ANIM_OK) << "and let go of it again: a wrapper that is made again is not a released one";
  w.at(500);
  w.frame();
  EXPECT_EQ(gtext_anim_world_control_count(w.world), 1u);
  w.at(1000);
  GTEXT_Anim_Animation_State s;
  ASSERT_EQ(gtext_anim_animation_state(an, {true, 1000}, &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.play_state, GTEXT_ANIM_PLAY_FINISHED);
  /* finished, with no fill: its effect applies nothing, and nothing of it waits: the frame drops it */
  w.frame();
  EXPECT_EQ(gtext_anim_world_control_count(w.world), 0u) << "it is dropped at the frame it ended in";
  EXPECT_EQ(gtext_anim_world_control(w.world, GTEXT_ANIM_KIND_SCRIPT, id, &again), GTEXT_ANIM_INVALID);
  EXPECT_EQ(w.list("#a"), "");
  EXPECT_LT(fa.live.size(), held) << "the animation and the effect the binding had let go of are freed together";
}

TEST(AnimEffectRelease, AnIdleAnimationAndAReleasedEffectAreDroppedAtOnce) {
  Ew w(PAGE);
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  /* an animation the script cancelled is idle: it has no effect on anything */
  uint64_t id = 0;
  GTEXT_Anim_Animation * an = nullptr;
  ASSERT_EQ(gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &o, nullptr, &id, &an), GTEXT_ANIM_OK);
  w.frame();
  ASSERT_EQ(gtext_anim_animation_cancel(an, {true, 0}), GTEXT_ANIM_OK);
  ASSERT_GT(gtext_anim_animation_note_count(an) + gtext_anim_animation_event_count(an), 0u) << "a cancel owes the host a rejection and an event";
  ASSERT_EQ(gtext_anim_world_release(w.world, an), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_world_control_count(w.world), 1u) << "what it owes the host is still to be taken";
  GTEXT_Anim_Events * ev = nullptr;
  ASSERT_EQ(gtext_anim_world_update(w.world, &ev), GTEXT_ANIM_OK);
  gtext_anim_events_free(ev);
  while (gtext_anim_animation_note_count(an)) {
    gtext_anim_animation_notes_clear(an);
  }
  ASSERT_EQ(gtext_anim_world_update(w.world, &ev), GTEXT_ANIM_OK);
  gtext_anim_events_free(ev);
  EXPECT_EQ(gtext_anim_world_control_count(w.world), 0u) << "idle, and nothing is owed: dropped at the next frame";
  /* an effect nothing holds is dropped when the binding lets go of it */
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#a"), a.get(), &o, &e), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_world_release_effect(w.world, e), GTEXT_ANIM_OK);
  EXPECT_EQ(gtext_anim_world_release_effect(w.world, nullptr), GTEXT_ANIM_INVALID);
  /* thousands of animations that are replaced and released do not accumulate */
  for (int i = 0; i < 200; i++) {
    Arg b;
    b.list("opacity", {"0", "1"});
    GTEXT_Anim_Effect_Options p = duration(10);
    p.timing.present |= GTEXT_ANIM_TIMING_FILL;
    p.timing.values.fill = GTEXT_ANIM_FILL_FORWARDS;
    GTEXT_Anim_Animation * x = nullptr;
    uint64_t xid = 0;
    ASSERT_EQ(gtext_anim_world_animate(w.world, w.h("#a"), b.get(), &p, nullptr, &xid, &x), GTEXT_ANIM_OK);
    ASSERT_EQ(gtext_anim_world_release(w.world, x), GTEXT_ANIM_OK);
    w.at(10 * (i + 1));
    GTEXT_Anim_Events * ev2 = nullptr;
    ASSERT_EQ(gtext_anim_world_update(w.world, &ev2), GTEXT_ANIM_OK);
    gtext_anim_events_free(ev2);
    for (size_t c = 0; c < gtext_anim_world_control_count(w.world); c++) {
      GTEXT_Anim_Kind kind;
      uint64_t cid;
      GTEXT_Anim_Animation * ca = nullptr;
      ASSERT_TRUE(gtext_anim_world_control_at(w.world, c, &kind, &cid, &ca));
      gtext_anim_animation_notes_clear(ca);   /* the host drains the notes of each Animation */
    }
    w.frame();
  }
  EXPECT_LT(gtext_anim_world_control_count(w.world), 4u) << "the animations that a later one replaced are dropped as they are removed";
}

/* `animation.effect = null` on a CSS animation or transition that nothing has read the effect of yet (the common case: `getAnimations()[0].effect = null`) replaces the effect the style would make. */
TEST(AnimEffectReplaced, ANullEffectOnAFreshCssAnimationOrTransitionIsNotANoOp) {
  Ew w("<style>@keyframes k { from { left: 0px } to { left: 100px } } #a { position: relative; animation: k 100s linear }"
       " #t { left: 0px; position: relative; transition: left 100s linear } #t.go { left: 100px }</style><div id=a></div><div id=t></div>");
  w.at(0);
  w.flush("#a");
  w.flush("#t");
  ASSERT_EQ(gtext_markup_element_set_attribute(w.m.el("#t"), nullptr, nullptr, "class", "go", 2), GTEXT_MARKUP_OK);
  w.flush("#t");
  GTEXT_Anim_Animation * css = css_animation(w, "#a");
  GTEXT_Anim_Animation * tr = css_animation(w, "#t");
  w.frame();
  w.at(50000);
  EXPECT_EQ(w.v("#a", "left"), "50px");
  EXPECT_EQ(w.v("#t", "left"), "50px");
  ASSERT_EQ(gtext_anim_animation_set_effect_object(css, nullptr, {true, 50000}), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(tr, nullptr, {true, 50000}), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "left"), "auto") << "no effect: the underlying value";
  EXPECT_EQ(w.v("#t", "left"), "100px") << "style is updated: the end value of the transition";
  GTEXT_Anim_Animation_State st;
  ASSERT_EQ(gtext_anim_animation_state(css, {true, 50000}, &st), GTEXT_ANIM_OK);
  EXPECT_EQ(st.play_state, GTEXT_ANIM_PLAY_FINISHED);
  ASSERT_EQ(gtext_anim_animation_state(tr, {true, 50000}, &st), GTEXT_ANIM_OK);
  EXPECT_EQ(st.play_state, GTEXT_ANIM_PLAY_FINISHED);
  EXPECT_EQ(transition_property(w, tr), "left") << "a transition with no effect still returns the original transitionProperty";
  EXPECT_EQ(w.list("#t"), "") << "and is not relevant: it has no effect";
  EXPECT_EQ(w.list("#a"), "") << "nor is the CSS animation";
}

/* "The after-change style ... excluding any styles from CSS Transitions": the effect of a transition is the transition's, whoever made it, so a style change event does not see the replaced effect in the style it
   measures a running transition against, and does not cancel the transition because the effect animates its property. */
TEST(AnimEffectReplaced, AStyleChangeEventDoesNotCancelATransitionWhoseKeyframesAreReplaced) {
  Ew w("<div id=t></div>");
  w.at(0);
  set_style(w, "#t", "left: 0px");
  w.flush("#t");
  set_style(w, "#t", "left: 0px; transition: left 100s");
  set_style(w, "#t", "left: 100px; transition: left 100s");
  w.flush("#t");
  GTEXT_Anim_Animation * tr = css_animation(w, "#t");
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, tr, &e), GTEXT_ANIM_OK);
  Arg a;
  a.list("left", {"200px", "300px", "100px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, a.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#t", "left"), "200px");
  w.at(16);
  w.frame();
  GTEXT_Anim_Animation_State st;
  ASSERT_EQ(gtext_anim_animation_state(tr, {true, 16}, &st), GTEXT_ANIM_OK);
  EXPECT_EQ(st.play_state, GTEXT_ANIM_PLAY_RUNNING);
  w.flush("#t");
  ASSERT_EQ(gtext_anim_animation_state(tr, {true, 16}, &st), GTEXT_ANIM_OK);
  EXPECT_EQ(st.play_state, GTEXT_ANIM_PLAY_RUNNING) << "after the style change event";
  EXPECT_NEAR(std::stod(w.v("#t", "left")), 200.0, 0.1) << "the replaced effect, a frame in";
}

/* CSS Animations 2, "Processing Keyframes": the composite operation of a keyframe is the one declared, defaulting to the animation's, and blocks that have the same offset, timing function and composite operation are one
   keyframe: a block that declares the operation the animation has is one with a block that declares none. The initial keyframe is the one at 0% that has the animation's timing function and composite operation. */
TEST(AnimEffectCssKeyframes, TheCompositeOperationOfABlockDefaultsToTheAnimationsForGroupingAndForTheInitialKeyframe) {
  Ew w(R"(<style>
    @keyframes same { 50% { color: rgb(0, 0, 255) } 50% { animation-composition: replace; width: 20px } }
    @keyframes other { from { color: rgb(0, 0, 0); animation-composition: add } to { color: rgb(9, 9, 9); width: 20px } }
    #same { animation: same 100s; animation-composition: replace } #other { animation: other 100s; width: 7px }
  </style><div id=same></div><div id=other></div>)");
  w.at(0);
  w.flush("#same");
  w.flush("#other");
  const std::string same = css_keyframes(w, "#same");
  EXPECT_NE(same.find("0.500000/0.5 ease c1 color=rgb(0, 0, 255) width=20px"), std::string::npos) << same;
  const std::string other = css_keyframes(w, "#other");
  EXPECT_EQ(other, "0.000000/0 ease c1 width=7px | 0.000000/0 ease c2 color=rgb(0, 0, 0) | 1.000000/1 ease color=rgb(9, 9, 9) width=20px") << "the keyframe that declares add is not the initial keyframe: a new one takes the missing width";
}

/* An effect that script made for another element replaces the effect of the CSS animation at its place: the rule's effect does not apply to the owning element any more, and the new one applies where it is. */
TEST(AnimEffectReplaced, AnEffectThatTargetsAnotherElementReplacesTheRulesEffectAtTheOwner) {
  Ew w("<style>@keyframes k { from { left: 0px } to { left: 100px } } #a { position: relative; animation: k 100s linear } #b { position: relative }</style><div id=a></div><div id=b></div>");
  w.at(0);
  w.flush("#a");
  GTEXT_Anim_Animation * css = css_animation(w, "#a");
  w.frame();
  w.at(50000);
  EXPECT_EQ(w.v("#a", "left"), "50px");
  GTEXT_Anim_Effect_Options o = duration(200000);
  Arg a;
  a.list("left", {"0px", "400px"});
  GTEXT_Anim_Effect * mine = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#b"), a.get(), &o, &mine), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(css, mine, {true, 50000}), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "left"), "auto") << "the effect of the rule is not the owner's any more";
  EXPECT_EQ(w.v("#b", "left"), "100px") << "the new effect applies to its own target: a quarter of 400px";
}

/* An effect a released wrapper held is freed when the animation lets go of it, and not kept for the life of the world. */
TEST(AnimEffectRelease, AReleasedEffectIsFreedWhenItsAnimationLetsGoOfIt) {
  FaultAllocator fa;
  Ew w(PAGE, &fa.alloc);
  w.at(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  GTEXT_Anim_Effect * e = nullptr;
  GTEXT_Anim_Animation * an = nullptr;
  uint64_t id = 0;
  ASSERT_EQ(gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &o, &e, &id, &an), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_world_release_effect(w.world, e), GTEXT_ANIM_OK);
  const size_t held = fa.live.size();
  ASSERT_EQ(gtext_anim_animation_set_effect_object(an, nullptr, {true, 0}), GTEXT_ANIM_OK);
  EXPECT_LT(fa.live.size(), held) << "the effect the binding let go of is freed when the animation lets go of it";
  /* a wrapper made again by effect_of() is not a released one */
  GTEXT_Anim_Effect * e2 = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#a"), a.get(), &o, &e2), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(an, e2, {true, 0}), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_world_release_effect(w.world, e2), GTEXT_ANIM_OK);
  GTEXT_Anim_Effect * again = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, an, &again), GTEXT_ANIM_OK);
  EXPECT_EQ(again, e2);
  const size_t before = fa.live.size();
  ASSERT_EQ(gtext_anim_animation_set_effect_object(an, nullptr, {true, 0}), GTEXT_ANIM_OK);
  EXPECT_EQ(fa.live.size(), before) << "the binding holds it again: it is not freed under its new wrapper";
}

namespace {

/// The start value of the running transition of `property` of an element, as its record has it ("" for none).
std::string running_start(Ew & w, const char * selector, const char * property) {
  const GTEXT_CSS_Transition_Set * set = nullptr;
  double ms = 0;
  EXPECT_EQ(gtext_cssom_transition_tracker_lookup(w.tracker, w.h(selector), nullptr, &set, &ms), GTEXT_CSS_OK);
  GTEXT_CSS_Transition_Info info{};
  for (size_t i = 0; set && gtext_css_transition_set_running_at(set, i, &info); i++) {
    if (std::string(info.property_name.data, info.property_name.length) == property) {
      return std::string(info.start_value.data, info.start_value.length);
    }
  }
  return "";
}

/// The running transitions of an element as `property:start->end/duration`, in the order they were started.
std::string running(Ew & w, const char * selector) {
  const GTEXT_CSS_Transition_Set * set = nullptr;
  double ms = 0;
  EXPECT_EQ(gtext_cssom_transition_tracker_lookup(w.tracker, w.h(selector), nullptr, &set, &ms), GTEXT_CSS_OK);
  GTEXT_CSS_Transition_Info info{};
  std::string out;
  for (size_t i = 0; set && gtext_css_transition_set_running_at(set, i, &info); i++) {
    char d[32];
    std::snprintf(d, sizeof d, "%.0f", info.end_time_ms - info.start_time_ms);
    out += std::string(i ? " " : "") + std::string(info.property_name.data, info.property_name.length) + ":" + std::string(info.start_value.data, info.start_value.length) + "->" +
           std::string(info.end_value.data, info.end_value.length) + "/" + d;
  }
  return out;
}

}  // namespace

/* Transitions 1, "before-change style": "the computed values of all properties on the element as of the previous style change event, except with any styles derived from declarative animations such as CSS
   Transitions, CSS Animations, and SMIL Animations updated to the current time". A transition whose keyframes script replaced reverses from the value its new keyframes have at the time of the event
   (css-transitions/KeyframeEffect-setKeyframes.tentative.html, "replaced keyframes animating the same property"), not from the value of the previous event's style. */
TEST(AnimEffectReplaced, AReversedTransitionWithReplacedKeyframesStartsFromTheirValueAtTheEvent) {
  Ew w("<div id=t></div>");
  w.at(0);
  set_style(w, "#t", "left: 0px");
  w.flush("#t");
  set_style(w, "#t", "left: 100px; transition: left 100s linear");
  w.flush("#t");
  GTEXT_Anim_Animation * tr = css_animation(w, "#t");
  ASSERT_EQ(gtext_anim_animation_set_current_time(tr, {true, 50000}, {true, 0}), GTEXT_ANIM_OK);
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, tr, &e), GTEXT_ANIM_OK);
  Arg a;
  a.list("left", {"200px", "300px", "100px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, a.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#t", "left"), "300px");
  set_style(w, "#t", "left: 0px; transition: left 100s linear");
  w.flush("#t");
  EXPECT_EQ(running(w, "#t"), "left:300px->0px/50000") << "reversed, a half of the duration, from the value of the replaced keyframes at the event";
}

/* The same page, "replaced keyframes animating nothing on a property being controlled by another modified transition": the reversal of `left` starts from the value the effect script gave the `top`
   transition has for `left` at the time of the event (two currentTime changes and a style change are one event: the times are those of the event, not of the previous one). */
TEST(AnimEffectReplaced, AReversedTransitionStartsFromTheValueAnotherTransitionsEffectGivesItsProperty) {
  Ew w("<div id=t></div>");
  w.at(0);
  set_style(w, "#t", "left: 100px; top: 100px; transition: left 100s linear, top 100s linear");
  w.flush("#t");
  set_style(w, "#t", "left: 200px; top: 200px; transition: left 100s linear, top 100s linear");
  w.flush("#t");
  ASSERT_EQ(w.list("#t"), "T:left T:top");
  GTEXT_Anim_Animation * left = css_animation(w, "#t", 0);
  GTEXT_Anim_Animation * top = css_animation(w, "#t", 1);
  GTEXT_Anim_Effect * el = nullptr;
  GTEXT_Anim_Effect * et = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, left, &el), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, top, &et), GTEXT_ANIM_OK);
  Arg none;
  none.arg.kind = GTEXT_ANIM_KEYFRAMES_ARRAY;
  ASSERT_EQ(gtext_anim_effect_set_keyframes(el, none.get()), GTEXT_ANIM_OK);
  Arg both;
  both.frame({{"left", "100px"}, {"top", "100px"}}).frame({{"left", "400px"}, {"top", "200px"}});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(et, both.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#t", "left"), "100px");
  ASSERT_EQ(gtext_anim_animation_set_current_time(left, {true, 50000}, {true, 0}), GTEXT_ANIM_OK);
  set_style(w, "#t", "left: 100px; top: 200px; transition: left 100s linear, top 100s linear");
  ASSERT_EQ(gtext_anim_animation_set_current_time(top, {true, 60000}, {true, 0}), GTEXT_ANIM_OK);
  w.flush("#t");
  EXPECT_EQ(running(w, "#t"), "top:100px->200px/100000 left:280px->100px/50000") << "reversed with the duration of the left transition, from the value top's effect gives left at the event";
  EXPECT_EQ(w.list("#t"), "T:top T:left") << "the reversal is of a later transition generation";
}

/* The same page, "replaced keyframes and composite 'add'": the effect is composited over the underlying value of the before-change style, once: the value of the computed style before the change. */
TEST(AnimEffectReplaced, AReversedTransitionWithAddedKeyframesDoesNotCountTheEffectTwice) {
  Ew w("<div id=t></div>");
  w.at(0);
  set_style(w, "#t", "left: 100px; transition: left 100s linear");
  w.flush("#t");
  set_style(w, "#t", "left: 200px; transition: left 100s linear");
  w.flush("#t");
  GTEXT_Anim_Animation * tr = css_animation(w, "#t");
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, tr, &e), GTEXT_ANIM_OK);
  Arg a;
  a.frame({{"left", "-50px"}}, 0, "linear", GTEXT_ANIM_KF_COMPOSITE_ADD);
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, a.get()), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_current_time(tr, {true, 50000}, {true, 0}), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#t", "left"), "175px");
  set_style(w, "#t", "left: 100px; transition: left 100s linear");
  w.flush("#t");
  EXPECT_EQ(running_start(w, "#t", "left"), "175px") << "the before-change value, with the effect once over the 200px of the style";
}

/* The underlying value of the before-change style is the previous event's value without its animations: an animation of the element that added to the property then is composited at the event over that
   value, and not over the value it made then (the after-change style has the animations of the element, so the previous event's style has the 10px the animation adds). */
namespace {

/// TheBeforeChangeStyleOfAReplacedTransitionIsMadeOverTheValueWithoutTheAnimations for one property: a longhand, or a registered custom property (whose record keeps a text).
void before_change_without_animations(const char * property) {
  const std::string p = property;
  Ew w("<style>@property --x { syntax: '<length>'; inherits: false; initial-value: 0px }</style><div id=t></div>");
  w.at(0);
  set_style(w, "#t", p + ": 100px; transition: " + p + " 100s linear");
  w.flush("#t");
  set_style(w, "#t", p + ": 200px; transition: " + p + " 100s linear");
  w.flush("#t");
  ASSERT_EQ(running(w, "#t"), p + ":100px->200px/100000");
  /* a script animation that adds 10px to the property: the next event retargets the transition to the after-change value, which has it */
  Arg add;
  add.frame({{p, "10px"}}, NAN, "", GTEXT_ANIM_KF_COMPOSITE_ADD).frame({{p, "10px"}}, NAN, "", GTEXT_ANIM_KF_COMPOSITE_ADD);
  GTEXT_Anim_Effect_Options o = duration(1000000);
  ASSERT_NE(w.animate("#t", add, 0, nullptr, &o), nullptr);
  w.frame();
  w.flush("#t");
  ASSERT_EQ(running(w, "#t"), p + ":100px->210px/100000");
  GTEXT_Anim_Animation * tr = css_animation(w, "#t");
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, tr, &e), GTEXT_ANIM_OK);
  Arg a;
  a.list("top", {"0px", "10px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, a.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#t", property), "210px");
  set_style(w, "#t", p + ": 100px; transition: " + p + " 100s linear");
  w.flush("#t");
  EXPECT_EQ(running(w, "#t"), p + ":210px->110px/100000") << "200px under the animation, and its 10px once";
}

}  // namespace

TEST(AnimEffectReplaced, TheBeforeChangeStyleOfAReplacedTransitionIsMadeOverTheValueWithoutTheAnimations) {
  before_change_without_animations("left");
  before_change_without_animations("--x");
}

/* gtext_anim_world_control() made with the world's allocator failing at each allocation in turn: a call that fails says so and gives out nothing, and the next call gives the Animation with the effect of the
   style, which `animation.effect = null` must find (an Animation given out without it would make that assignment a no-op). */
TEST(AnimEffectOom, TheAnimationOfACssAnimationOrTransitionIsGivenOutWithItsEffect) {
  const std::string page = "<style>@keyframes k { from { left: 0px } to { left: 100px } } #a { position: relative; animation: k 100s linear }"
                           " #t { left: 0px; position: relative; transition: left 100s linear } #t.go { left: 100px }</style><div id=a></div><div id=t></div>";
  size_t failures = 0;
  for (const char * selector : {"#a", "#t"}) {
    for (size_t n = 1; n < 200; n++) {
      FaultAllocator fa;
      Ew w(page, &fa.alloc);
      w.at(0);
      w.flush("#a");
      w.flush("#t");
      ASSERT_EQ(gtext_markup_element_set_attribute(w.m.el("#t"), nullptr, nullptr, "class", "go", 2), GTEXT_MARKUP_OK);
      w.flush("#t");
      GTEXT_Anim_List * l = nullptr;
      ASSERT_EQ(gtext_anim_world_get_animations(w.world, w.h(selector), nullptr, 0, false, &l), GTEXT_ANIM_OK);
      GTEXT_Anim_Info info{};
      ASSERT_TRUE(gtext_anim_list_at(l, 0, &info));
      gtext_anim_list_free(l);
      fa.arm(n);
      GTEXT_Anim_Animation * an = nullptr;
      const GTEXT_Anim_Status st = gtext_anim_world_control(w.world, info.kind, info.id, &an);
      const bool failed = fa.failed;
      fa.disarm();
      if (st == GTEXT_ANIM_OK) {
        EXPECT_NE(gtext_anim_animation_effect(an), nullptr) << selector << " " << n << ": given out without its effect";
      }
      else {
        EXPECT_EQ(st, GTEXT_ANIM_OOM) << selector << " " << n;
        EXPECT_EQ(an, nullptr);
        GTEXT_Anim_Animation * again = nullptr;
        ASSERT_EQ(gtext_anim_world_control(w.world, info.kind, info.id, &again), GTEXT_ANIM_OK) << selector << " " << n;
        EXPECT_NE(gtext_anim_animation_effect(again), nullptr) << selector << " " << n << ": the next call makes the effect";
        ASSERT_EQ(gtext_anim_animation_set_effect_object(again, nullptr, {true, 0}), GTEXT_ANIM_OK);
        EXPECT_EQ(gtext_anim_animation_effect(again), nullptr);
        failures++;
      }
      if (!failed) {
        break;
      }
    }
  }
  EXPECT_GT(failures, 4u);
}

/* Transitions 2, "Animation composite order": among CSS transitions, by owning element, then transition generation, then the expanded property name. The effects script gives transitions are stacked in the
   order of their transitions, not in the order script first held the Animations. */
TEST(AnimEffectReplaced, ReplacedEffectsOfTransitionsAreStackedInTheCompositeOrderOfTheTransitions) {
  Ew w("<div id=t></div><div id=u></div>");
  w.at(0);
  set_style(w, "#t", "left: 0px; top: 0px; transition: left 100s linear, top 100s linear");
  w.flush("#t");
  set_style(w, "#t", "left: 100px; top: 100px; transition: left 100s linear, top 100s linear");
  w.flush("#t");
  ASSERT_EQ(w.list("#t"), "T:left T:top") << "one generation: left before top";
  GTEXT_Anim_Animation * top = css_animation(w, "#t", 1);   /* held first */
  GTEXT_Anim_Animation * left = css_animation(w, "#t", 0);
  GTEXT_Anim_Effect * et = nullptr;
  GTEXT_Anim_Effect * el = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, top, &et), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, left, &el), GTEXT_ANIM_OK);
  Arg a;
  a.list("margin-left", {"10px", "10px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(et, a.get()), GTEXT_ANIM_OK);
  Arg b;
  b.list("margin-left", {"20px", "20px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(el, b.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#t", "margin-left"), "10px") << "top's effect is above left's";
  /* two generations: a transition of a later generation is above one of an earlier generation, whatever the names */
  set_style(w, "#u", "left: 0px; top: 0px; transition: left 100s linear, top 100s linear");
  w.flush("#u");
  set_style(w, "#u", "left: 0px; top: 100px; transition: left 100s linear, top 100s linear");
  w.flush("#u");
  set_style(w, "#u", "left: 100px; top: 100px; transition: left 100s linear, top 100s linear");
  w.flush("#u");
  ASSERT_EQ(w.list("#u"), "T:top T:left");
  GTEXT_Anim_Animation * later = css_animation(w, "#u", 1);   /* left, held first */
  GTEXT_Anim_Animation * earlier = css_animation(w, "#u", 0);
  GTEXT_Anim_Effect * e1 = nullptr;
  GTEXT_Anim_Effect * e2 = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, later, &e1), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, earlier, &e2), GTEXT_ANIM_OK);
  Arg c;
  c.list("margin-left", {"30px", "30px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e1, c.get()), GTEXT_ANIM_OK);
  Arg d;
  d.list("margin-left", {"40px", "40px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e2, d.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#u", "margin-left"), "30px") << "the later generation's effect (left's) is above top's";
}

namespace {

/// One frame of the world as text: `type:name:elapsed` for each transition event.
std::string transition_events(Ew & w) {
  static const char * const names[] = {"animationstart", "animationiteration", "animationend", "animationcancel", "transitionrun", "transitionstart", "transitionend", "transitioncancel", "finish", "cancel", "remove"};
  GTEXT_Anim_Events * ev = nullptr;
  EXPECT_EQ(gtext_anim_world_update(w.world, &ev), GTEXT_ANIM_OK);
  std::string out;
  for (size_t i = 0; i < gtext_anim_events_count(ev); i++) {
    GTEXT_Anim_Event e{};
    EXPECT_TRUE(gtext_anim_events_at(ev, i, &e));
    if (e.type < GTEXT_ANIM_EVENT_TRANSITIONRUN || e.type > GTEXT_ANIM_EVENT_TRANSITIONCANCEL) {
      continue;
    }
    char buf[32];
    std::snprintf(buf, sizeof buf, ":%g", e.elapsed_time);
    out += std::string(out.empty() ? "" : " ") + names[e.type] + buf;
  }
  gtext_anim_events_free(ev);
  return out;
}

}  // namespace

/* Transitions 2, "Event dispatch": "references to the start delay, active duration, current iteration, iteration start, and iteration duration of a transition should be understood to refer to the corresponding
   properties of the transition's associated effect" (css-transitions/event-dispatch.tentative.html, "negative end delay"): an effect script gives a transition decides its phases and the interval end. */
TEST(AnimEffectReplaced, TheEventsOfATransitionFollowTheTimingOfTheEffectScriptGaveIt) {
  Ew w("<div id=t></div>");
  w.at(0);
  set_style(w, "#t", "margin-left: 0px; transition: margin-left 100s 100s");
  w.flush("#t");
  set_style(w, "#t", "margin-left: 100px; transition: margin-left 100s 100s");
  w.flush("#t");
  GTEXT_Anim_Animation * tr = css_animation(w, "#t");
  EXPECT_EQ(transition_events(w), "transitionrun:0");
  Arg a;
  a.list("margin-left", {"0px", "100px"});
  GTEXT_Anim_Effect_Options o = duration(100000);
  o.timing.present |= GTEXT_ANIM_TIMING_END_DELAY;
  o.timing.values.end_delay = -50000;
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#t"), a.get(), &o, &e), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(tr, e, {true, 0}), GTEXT_ANIM_OK);
  w.at(16);
  EXPECT_EQ(transition_events(w), "transitionstart:0") << "the effect has no delay: it is active where the transition's 100s delay had it before its start";
  ASSERT_EQ(gtext_anim_animation_finish(tr, {true, 16}), GTEXT_ANIM_OK);
  w.at(32);
  EXPECT_EQ(transition_events(w), "transitionend:50") << "the interval end: the effect ends 50s in, before its active duration does";
}

/* The same page, "Cancel the transition after clearing the target effect" and "Set null target effect after canceling the transition": a transition with no associated effect is in the phase after once it has a
   current time (a transitionend), and owes nothing when it is cancelled from there; one that was cancelled first owes nothing when its effect goes. */
TEST(AnimEffectReplaced, ATransitionWithoutAnEffectIsAfterAndOwesNoCancel) {
  for (bool cancel_first : {false, true}) {
    Ew w("<div id=t></div>");
    w.at(0);
    set_style(w, "#t", "margin-left: 0px; transition: margin-left 100s");
    w.flush("#t");
    set_style(w, "#t", "margin-left: 100px; transition: margin-left 100s");
    w.flush("#t");
    GTEXT_Anim_Animation * tr = css_animation(w, "#t");
    EXPECT_EQ(transition_events(w), "transitionrun:0 transitionstart:0");
    w.at(16);
    if (cancel_first) {
      ASSERT_EQ(gtext_anim_animation_cancel(tr, {true, 16}), GTEXT_ANIM_OK);
      EXPECT_EQ(transition_events(w), "transitioncancel:0.016") << "the active time at the moment script cancelled it (16 ms), not the 0 of the last frame";
      ASSERT_EQ(gtext_anim_animation_set_effect_object(tr, nullptr, {true, 16}), GTEXT_ANIM_OK);
      w.at(32);
      EXPECT_EQ(transition_events(w), "") << "idle, with no effect: nothing";
      w.at(48);
      EXPECT_EQ(transition_events(w), "");
      continue;
    }
    ASSERT_EQ(gtext_anim_animation_set_effect_object(tr, nullptr, {true, 16}), GTEXT_ANIM_OK);
    EXPECT_EQ(transition_events(w), "transitionend:0") << "no effect: the phase after, with an interval end of 0";
    ASSERT_EQ(gtext_anim_animation_cancel(tr, {true, 16}), GTEXT_ANIM_OK);
    w.at(32);
    EXPECT_EQ(transition_events(w), "") << "after -> idle owes nothing";
    w.at(48);
    EXPECT_EQ(transition_events(w), "");
  }
}

/* A transition whose effect script made longer (two iterations of the transition's duration) runs until that effect ends: it does not complete at the end time of the transition (the next style change event
   leaves it running, and getAnimations() has it, as the effect's whole timing says it is relevant). */
TEST(AnimEffectReplaced, ATransitionRunsUntilTheEffectScriptGaveItEnds) {
  Ew w("<div id=t></div>");
  w.at(0);
  set_style(w, "#t", "margin-left: 0px; transition: margin-left 10s linear");
  w.flush("#t");
  set_style(w, "#t", "margin-left: 100px; transition: margin-left 10s linear");
  w.flush("#t");
  GTEXT_Anim_Animation * tr = css_animation(w, "#t");
  EXPECT_EQ(transition_events(w), "transitionrun:0 transitionstart:0");
  Arg a;
  a.list("margin-left", {"0px", "200px"});
  GTEXT_Anim_Effect_Options o = duration(10000);
  o.timing.present |= GTEXT_ANIM_TIMING_ITERATIONS;
  o.timing.values.iterations = 2;
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#t"), a.get(), &o, &e), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(tr, e, {true, 0}), GTEXT_ANIM_OK);
  w.at(15000);
  w.flush("#t");
  EXPECT_EQ(transition_events(w), "") << "still active: no transitionend at the 10s the transition had";
  EXPECT_EQ(w.list("#t"), "T:margin-left");
  EXPECT_EQ(w.v("#t", "margin-left"), "100px") << "half of the second iteration";
  w.at(20000);
  w.flush("#t");
  EXPECT_EQ(transition_events(w), "transitionend:20");
  EXPECT_EQ(w.list("#t"), "") << "completed with its effect";
}

/* "If the transition has no associated effect" comes before "If the transition has a pending play task": a transition made pending by the style change event whose effect script sets to null before the first
   frame is in the phase after at that frame (its current time is held at 0), not pending. */
TEST(AnimEffectReplaced, APendingTransitionWithoutAnEffectIsAfterAtTheFirstFrame) {
  Ew w("<div id=t></div>");
  w.at(0);
  set_style(w, "#t", "margin-left: 0px; transition: margin-left 100s");
  w.flush("#t");
  set_style(w, "#t", "margin-left: 100px; transition: margin-left 100s");
  w.flush("#t");
  GTEXT_Anim_Animation * tr = css_animation(w, "#t");
  GTEXT_Anim_Animation_State st;
  ASSERT_EQ(gtext_anim_animation_state(tr, {true, 0}, &st), GTEXT_ANIM_OK);
  ASSERT_TRUE(st.pending);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(tr, nullptr, {true, 0}), GTEXT_ANIM_OK);
  EXPECT_EQ(transition_events(w), "transitionrun:0 transitionstart:0 transitionend:0");
}

/* CSS Animations 2, "Animation composite order": CSS animations are sorted by the tree order of their owning elements (the element before its pseudo-elements), and only then by `animation-name`. An effect script
   gives a CSS animation of another owner is stacked by that order among the target's own animations: below them when its owner comes first, above them when it comes after. */
TEST(AnimEffectReplaced, AnEffectOfAnotherOwnersCssAnimationIsStackedByTheOwnersTreeOrder) {
  Ew w(R"(<style>@keyframes own { from { left: 10px } to { left: 10px } } @keyframes other { from { top: 0px } to { top: 0px } }
    #a { position: relative; animation: own 100s } #z, #b { animation: other 100s } #a::before { content: ''; position: relative; animation: own 100s }</style>
    <div id=z></div><div id=a></div><div id=b></div>)");
  w.at(0);
  w.flush("#z");
  w.flush("#a");
  w.flush("#a", "::before");
  w.flush("#b");
  w.frame();
  ASSERT_EQ(w.v("#a", "left"), "10px");
  GTEXT_Anim_Effect_Options o = duration(100000);
  /* #z comes before #a: its animation is below #a's own */
  Arg z;
  z.list("left", {"20px", "20px"});
  GTEXT_Anim_Effect * ez = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#a"), z.get(), &o, &ez), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(css_animation(w, "#z"), ez, {true, 0}), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "left"), "10px") << "#a's own animation is above the one #z owns";
  /* #b comes after #a: its animation is above */
  Arg b;
  b.list("left", {"30px", "30px"});
  GTEXT_Anim_Effect * eb = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#a"), b.get(), &o, &eb), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(css_animation(w, "#b"), eb, {true, 0}), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "left"), "30px") << "the animation #b owns is above #a's own";
  /* #a's own animation given an effect on its ::before: #a comes before #a::before, so it is below the pseudo-element's own animation, and #a's own place is left empty */
  Arg p;
  p.list("left", {"40px", "40px"});
  GTEXT_Anim_Effect_Options op = o;
  op.has_pseudo = true;
  op.pseudo = {"::before", 8};
  GTEXT_Anim_Effect * ep = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#a"), p.get(), &op, &ep), GTEXT_ANIM_OK);
  ASSERT_EQ(gtext_anim_animation_set_effect_object(css_animation(w, "#a"), ep, {true, 0}), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#a", "left"), "30px") << "#b's is still above; #a's own effect is not at #a any more";
  EXPECT_EQ(get(w.m.computed("#a", "::before").d, "left"), "10px") << "the pseudo-element's own animation is above the one its originating element owns";
}

/* Web Animations 1, "commitStyles()": "Remove from partialEffectStack any animation effects whose associated animation has a higher composite order than animation". The CSS animations the style owns are in the
   stack too: committing the first of two leaves the second out, by the place in `animation-name` and not by the order the animations were made in; committing a transition leaves every CSS animation out. */
TEST(AnimEffectCommit, CommittingACssAnimationOrATransitionLeavesTheHigherCssAnimationsOut) {
  Ew w(R"(<style>@keyframes a { from { left: 10px } to { left: 10px } } @keyframes b { from { left: 20px } to { left: 20px } }
    #t { position: relative }</style><div id=t></div>)");
  w.at(0);
  set_style(w, "#t", "animation: b 100s");
  w.flush("#t");
  set_style(w, "#t", "animation: a 100s, b 100s");   /* a is made after b, and is below it */
  w.flush("#t");
  w.frame();
  ASSERT_EQ(w.list("#t"), "A:a A:b");
  EXPECT_EQ(w.v("#t", "left"), "20px");
  GTEXT_Anim_Animation * a = css_animation(w, "#t", 0);
  EXPECT_EQ(committed(w.world, a), "left: 10px") << "b is above a: it is not in the partial effect stack of a";
  GTEXT_Anim_Animation * b = css_animation(w, "#t", 1);
  EXPECT_EQ(committed(w.world, b), "left: 20px");
  EXPECT_EQ(committed(w.world, a), "left: 10px") << "and the same once script holds b";
  GTEXT_Anim_Effect * eb = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, b, &eb), GTEXT_ANIM_OK);
  Arg kb;
  kb.list("left", {"25px", "25px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(eb, kb.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(w.v("#t", "left"), "25px");
  EXPECT_EQ(committed(w.world, a), "left: 10px") << "b's keyframes are script's now, and b is still above a (made before it, later in the list)";
  EXPECT_EQ(committed(w.world, b), "left: 25px");
  /* a transition is below every CSS animation */
  Ew v(R"(<style>@keyframes a { from { top: 10px } to { top: 10px } } #t { position: relative; left: 0px; transition: left 100s linear }
    #t.go { left: 100px; animation: a 100s } #t.go.more { left: 100px; animation: a 100s; animation-composition: add }</style><div id=t></div>)");
  v.at(0);
  v.flush("#t");
  ASSERT_EQ(gtext_markup_element_set_attribute(v.m.el("#t"), nullptr, nullptr, "class", "go", 2), GTEXT_MARKUP_OK);
  v.flush("#t");
  v.frame();
  v.at(50000);
  ASSERT_EQ(v.list("#t"), "T:left A:a");
  GTEXT_Anim_Animation * tr = css_animation(v, "#t", 0);
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(v.world, tr, &e), GTEXT_ANIM_OK);
  Arg k;
  k.list("top", {"50px", "50px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, k.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(v.v("#t", "top"), "10px") << "the animation is above the transition's effect";
  EXPECT_EQ(committed(v.world, tr), "top: 50px") << "and is not in the partial effect stack of the transition";
}

/* The target of an effect, the pseudo-element a style is made for and the owner of a CSS animation are one key: a pseudo-element with arguments is that pseudo-element with those arguments. setKeyframes() on the
   effect of a CSS animation of `::scroll-button(up)` reaches that button, and an effect script made for it does not reach `::scroll-button(down)`. */
TEST(AnimEffectReplaced, APseudoElementWithArgumentsIsItsOwnTarget) {
  Ew w(R"(<style>@keyframes k { from { left: 10px } to { left: 10px } }
    #s { overflow: scroll; width: 50px; height: 50px } #s::scroll-button(*) { content: ''; position: relative } #s::scroll-button(up) { animation: k 100s }</style><div id=s></div>)");
  w.at(0);
  w.flush("#s");
  w.flush("#s", "::scroll-button(up)");
  w.flush("#s", "::scroll-button(down)");
  w.frame();
  ASSERT_EQ(get(w.m.computed("#s", "::scroll-button(up)").d, "left"), "10px");
  GTEXT_Anim_List * l = nullptr;
  ASSERT_EQ(gtext_anim_world_get_animations(w.world, w.h("#s"), "::scroll-button(up)", 19, false, &l), GTEXT_ANIM_OK);
  GTEXT_Anim_Info info{};
  ASSERT_TRUE(gtext_anim_list_at(l, 0, &info));
  gtext_anim_list_free(l);
  GTEXT_Anim_Animation * an = nullptr;
  ASSERT_EQ(gtext_anim_world_control(w.world, info.kind, info.id, &an), GTEXT_ANIM_OK);
  GTEXT_Anim_Effect * e = nullptr;
  ASSERT_EQ(gtext_anim_world_effect_of(w.world, an, &e), GTEXT_ANIM_OK);
  Arg a;
  a.list("left", {"50px", "50px"});
  ASSERT_EQ(gtext_anim_effect_set_keyframes(e, a.get()), GTEXT_ANIM_OK);
  EXPECT_EQ(get(w.m.computed("#s", "::scroll-button(up)").d, "left"), "50px") << "the keyframes script gave the button's animation";
  EXPECT_EQ(get(w.m.computed("#s", "::scroll-button(down)").d, "left"), "auto") << "another button is another target";
  Arg b;
  b.list("top", {"7px", "7px"});
  GTEXT_Anim_Effect_Options o = duration(100000);
  o.has_pseudo = true;
  o.pseudo = {"::scroll-button(down)", 21};
  GTEXT_Anim_Animation * s = nullptr;
  uint64_t id = 0;
  ASSERT_EQ(gtext_anim_world_animate(w.world, w.h("#s"), b.get(), &o, nullptr, &id, &s), GTEXT_ANIM_OK);
  w.frame();
  EXPECT_EQ(get(w.m.computed("#s", "::scroll-button(down)").d, "top"), "7px");
  EXPECT_EQ(get(w.m.computed("#s", "::scroll-button(up)").d, "top"), "auto");
}

/* ---- script animations on scroll and view timelines (Web Animations 2, `timeline` of KeyframeAnimationOptions; Scroll-driven Animations 1) ---- */

namespace {

GTEXT_Anim_Timeline scroll_timeline(double offset) {
  GTEXT_Anim_Timeline t{};
  t.kind = GTEXT_ANIM_TIMELINE_SCROLL;
  t.geometry.scroller.scrollable = true;
  t.geometry.scroller.scroll_offset = offset;
  t.geometry.scroller.scrollable_size = 500;
  t.geometry.scroller.container_size = 100;
  return t;
}

}  // namespace

TEST(AnimEffectScroll, AnAnimationOnAScrollTimelineFollowsTheScrollOffsetNotTheClock) {
  Ew w(PAGE);
  w.at(0);
  GTEXT_Anim_Timeline tl = scroll_timeline(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.timing.present |= GTEXT_ANIM_TIMING_FILL;
  o.timing.values.fill = GTEXT_ANIM_FILL_BOTH;
  o.timeline = &tl;
  GTEXT_Anim_Animation * an = w.animate("#a", a, 0, nullptr, &o);
  ASSERT_NE(an, nullptr);
  GTEXT_Anim_Animation_State s;
  ASSERT_EQ(gtext_anim_animation_state(an, {true, 0}, &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.timeline, GTEXT_ANIM_TIMELINE_PROGRESS);
  EXPECT_TRUE(s.pending) << "play() is pending until the start time is aligned";
  EXPECT_FALSE(s.start_time.resolved);
  w.frame();
  ASSERT_EQ(gtext_anim_animation_state(an, {true, 0}, &s), GTEXT_ANIM_OK);
  EXPECT_FALSE(s.pending);
  EXPECT_EQ(s.start_time.ms, 0.0);
  EXPECT_EQ(w.v("#a", "opacity"), "0");
  /* the host scrolls: 100 px of 400 is 25%, and the clock moves on without changing a thing */
  tl.geometry.scroller.scroll_offset = 100;
  w.at(5000);
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "0.25");
  tl.geometry.scroller.scroll_offset = 300;
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "0.75");
  tl.geometry.scroller.scroll_offset = 400;
  w.frame();
  ASSERT_EQ(gtext_anim_animation_state(an, {true, 5000}, &s), GTEXT_ANIM_OK);
  EXPECT_EQ(s.play_state, GTEXT_ANIM_PLAY_FINISHED);
  EXPECT_EQ(w.v("#a", "opacity"), "1");
  EXPECT_EQ(w.list("#a"), "S:0") << "getAnimations() lists it";
}

TEST(AnimEffectScroll, TheAttachmentRangeOfAnAnimationNarrowsItsEffect) {
  Ew w(PAGE);
  w.at(0);
  GTEXT_Anim_Timeline tl = scroll_timeline(0);
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.timing.present |= GTEXT_ANIM_TIMING_FILL;
  o.timing.values.fill = GTEXT_ANIM_FILL_BOTH;
  o.timeline = &tl;
  o.has_range_start = true;
  o.range_start.name = GTEXT_ANIM_RANGE_ENTIRE;
  o.range_start.percent = 20;
  o.has_range_end = true;
  o.range_end.name = GTEXT_ANIM_RANGE_ENTIRE;
  o.range_end.percent = 80;
  GTEXT_Anim_Animation * an = w.animate("#a", a, 0, nullptr, &o);
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "0");
  tl.geometry.scroller.scroll_offset = 200;   /* 50%: the middle of the range */
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "0.5");
  tl.geometry.scroller.scroll_offset = 400;
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "1") << "the end of the range, with a fill";
  GTEXT_Anim_Range_Offset rs, re;
  ASSERT_TRUE(gtext_anim_animation_range_offsets(an, &rs, &re));
  EXPECT_EQ(rs.percent, 20);
  EXPECT_EQ(re.percent, 80);
}

TEST(AnimEffectScroll, AnInactiveTimelineLeavesTheEffectUnresolvedUntilItHasRange) {
  Ew w(PAGE);
  w.at(0);
  GTEXT_Anim_Timeline tl = scroll_timeline(0);
  tl.geometry.scroller.scrollable_size = 100;   /* nothing to scroll: inactive */
  Arg a;
  a.list("opacity", {"0", "1"});
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.timeline = &tl;
  GTEXT_Anim_Animation * an = w.animate("#a", a, 0, nullptr, &o);
  w.frame();
  GTEXT_Anim_Animation_State s;
  ASSERT_EQ(gtext_anim_animation_state(an, {true, 0}, &s), GTEXT_ANIM_OK);
  EXPECT_TRUE(s.pending) << "the animation is not ready while the timeline is inactive";
  EXPECT_FALSE(s.current_time.resolved);
  EXPECT_EQ(w.v("#a", "opacity"), "0.25") << "no effect applies";
  tl.geometry.scroller.scrollable_size = 500;
  tl.geometry.scroller.scroll_offset = 200;
  w.frame();
  ASSERT_EQ(gtext_anim_animation_state(an, {true, 0}, &s), GTEXT_ANIM_OK);
  EXPECT_FALSE(s.pending);
  EXPECT_EQ(s.current_time.ms, 50.0);
  GTEXT_Anim_Effect * effect = gtext_anim_animation_effect(an);
  GTEXT_Anim_Computed_Timing c;
  ASSERT_EQ(gtext_anim_effect_get_computed_timing(effect, {true, 0}, &c), GTEXT_ANIM_OK);
  EXPECT_DOUBLE_EQ(c.timing.duration, 100) << "getComputedTiming() is in the timeline's percent";
  EXPECT_DOUBLE_EQ(c.progress, 0.5);
  EXPECT_EQ(w.v("#a", "opacity"), "0.5");
}

TEST(AnimEffectScroll, AnEffectOnAScrollTimelineIsSampledOverItsAttachmentRange) {
  Ew w("<style>@keyframes kf { from { opacity: 0 } to { opacity: 1 } }"
       "#a { opacity: 0.25; animation: kf linear both; animation-timeline: scroll() }"
       "#b { opacity: 0.25; animation: kf linear both; animation-timeline: scroll(); animation-range: 20% 80% }"
       "#c { opacity: 0.25; animation: kf 1s linear both; animation-timeline: none }"
       "#d { opacity: 0.25; animation: kf 1s linear 200ms both; animation-timeline: scroll() }"
       "</style><div id=a></div><div id=b></div><div id=c></div><div id=d></div>");
  w.at(0);
  w.progress_timeline.kind = GTEXT_ANIM_TIMELINE_SCROLL;
  w.progress_timeline.geometry.scroller = {true, 0, 500, 100};
  w.has_progress_timeline = true;
  w.scroll_to(0);
  EXPECT_EQ(w.v("#a", "opacity"), "0");
  EXPECT_EQ(w.v("#b", "opacity"), "0") << "before the range, with a backwards fill";
  w.scroll_to(100);   /* 25% */
  EXPECT_EQ(w.v("#a", "opacity"), "0.25");
  EXPECT_EQ(w.v("#d", "opacity"), "0.1") << "the probe of Chromium: 1s with a delay of 200ms at 25% of the scroll is (25 - 16.6667) / 83.3333";
  w.scroll_to(200);   /* 50% */
  EXPECT_EQ(w.v("#a", "opacity"), "0.5");
  EXPECT_EQ(w.v("#b", "opacity"), "0.5") << "the middle of 20% .. 80%";
  EXPECT_EQ(w.v("#d", "opacity"), "0.4");
  w.scroll_to(400);   /* 100% */
  EXPECT_EQ(w.v("#a", "opacity"), "1");
  EXPECT_EQ(w.v("#b", "opacity"), "1");
  EXPECT_EQ(w.v("#c", "opacity"), "0") << "`animation-timeline: none` holds the current time at zero: the first keyframe (css/scroll-animations/animation-timeline-none.html)";
  w.has_progress_timeline = false;
  w.progress_version++;
  EXPECT_EQ(w.v("#a", "opacity"), "0.25") << "a timeline the host does not know: the underlying value";
}

/* ---- keyframes attached to named timeline ranges, made by script ------------------------------------------------------------------------------------ */

namespace {

GTEXT_Anim_Timeline view_timeline(double offset) {
  GTEXT_Anim_Timeline t{};
  t.kind = GTEXT_ANIM_TIMELINE_VIEW;
  t.geometry.scroller.scrollable = true;
  t.geometry.scroller.scroll_offset = offset;
  t.geometry.scroller.scrollable_size = 500;
  t.geometry.scroller.container_size = 100;
  t.geometry.has_subject = true;
  t.geometry.subject_start = 200;
  t.geometry.subject_size = 50;
  return t;
}

/// The keyframes of an effect as text: the offset the keyframe has (`range3/20` for a point of a range), its computed offset, and `opacity`.
std::string ranged_text(GTEXT_Anim_Keyframes * k) {
  std::string out;
  for (size_t i = 0; i < gtext_anim_keyframes_count(k); i++) {
    GTEXT_Anim_Keyframe_Info f{};
    EXPECT_TRUE(gtext_anim_keyframes_at(k, i, &f));
    char buf[96];
    if (f.has_offset_range) {
      std::snprintf(buf, sizeof buf, "%srange%d/%g=%s", i ? " " : "", static_cast<int>(f.offset_range_name), f.offset_range_percent, std::isnan(f.computed_offset) ? "null" : std::to_string(f.computed_offset).substr(0, 6).c_str());
    }
    else {
      std::snprintf(buf, sizeof buf, "%s%s=%g", i ? " " : "", f.offset_null ? "null" : std::to_string(f.offset).substr(0, 4).c_str(), f.computed_offset);
    }
    out += buf;
  }
  return out;
}

std::string keyframes_of(GTEXT_Anim_Animation * an, Ew & w) {
  GTEXT_Anim_Effect * e = gtext_anim_animation_effect(an);
  EXPECT_NE(e, nullptr);
  GTEXT_Anim_Keyframes * k = nullptr;
  EXPECT_EQ(gtext_anim_effect_get_keyframes(e, &k), GTEXT_ANIM_OK);
  const std::string out = ranged_text(k);
  gtext_anim_keyframes_free(k);
  (void)w;
  return out;
}

GTEXT_Anim_Effect_Options on_timeline(const GTEXT_Anim_Timeline * tl) {
  GTEXT_Anim_Effect_Options o = duration(1000);
  o.timing.present |= GTEXT_ANIM_TIMING_FILL;
  o.timing.values.fill = GTEXT_ANIM_FILL_BOTH;
  o.timeline = tl;
  return o;
}

}  // namespace

/* "Named Timeline Range Keyframe Selectors" and Web Animations 2, "Modification to the *Keyframe dictionaries": the `offset` of a keyframe may be a TimelineRangeOffset, "interpreted as defined for @keyframes". The
   example of the specification, as keyframes of script: the view timeline's `entry` is the first third of the animation and `exit` the last (the numbers are those of tests/test-css-animation-ranges.cpp). */
TEST(AnimEffectRanges, ScriptKeyframesAttachedToEntryAndExitAreAtTheThirdsOfTheCoverRange) {
  struct Row { double scroll; const char * opacity; };
  for (const Row & r : std::vector<Row>{{100, "0"}, {125, "0.5"}, {150, "1"}, {175, "1"}, {200, "1"}, {225, "0.5"}, {250, "0"}}) {
    Ew w(PAGE);
    w.at(0);
    GTEXT_Anim_Timeline tl = view_timeline(r.scroll);
    Arg a;
    a.frame({{"opacity", "0"}}).at_range(GTEXT_ANIM_RANGE_ENTRY, 0);
    a.frame({{"opacity", "1"}}).at_range(GTEXT_ANIM_RANGE_ENTRY, 100);
    a.frame({{"opacity", "1"}}).at_range(GTEXT_ANIM_RANGE_EXIT, 0);
    a.frame({{"opacity", "0"}}).at_range(GTEXT_ANIM_RANGE_EXIT, 100);
    const GTEXT_Anim_Effect_Options o = on_timeline(&tl);
    GTEXT_Anim_Animation * an = w.animate("#a", a, 0, nullptr, &o);
    ASSERT_NE(an, nullptr);
    w.frame();
    EXPECT_EQ(w.v("#a", "opacity"), r.opacity) << r.scroll;
  }
}

/* The timeline moves and the keyframes follow it: the used order is found again at every sample, from the geometry of the moment ("attaching the keyframes onto the animation effect's timeline"). The animation is
   in the `contain` range of a subject of 50 px (the scroll offsets 150 to 200), and its keyframes are at `cover` 0% and 100% (100 and 250: outside it, at -1 and 2); a subject of 70 px has a `contain` of 30 px and a
   `cover` of 170: the keyframes are at -7/3 and 10/3. */
TEST(AnimEffectRanges, TheKeyframesAreSetOnTheTimelineAgainWhenTheGeometryChanges) {
  Ew w(PAGE);
  w.at(0);
  GTEXT_Anim_Timeline tl = view_timeline(150);
  Arg a;
  a.frame({{"opacity", "0"}}).at_range(GTEXT_ANIM_RANGE_COVER, 0);
  a.frame({{"opacity", "1"}}).at_range(GTEXT_ANIM_RANGE_COVER, 100);
  GTEXT_Anim_Effect_Options o = on_timeline(&tl);
  o.has_range_start = o.has_range_end = true;
  o.range_start = {false, GTEXT_ANIM_RANGE_CONTAIN, 0, 0};
  o.range_end = {false, GTEXT_ANIM_RANGE_CONTAIN, 100, 0};
  GTEXT_Anim_Animation * an = w.animate("#a", a, 0, nullptr, &o);
  w.frame();
  EXPECT_NEAR(std::strtod(w.v("#a", "opacity").c_str(), nullptr), 1.0 / 3.0, 1e-6);
  EXPECT_EQ(keyframes_of(an, w), "range1/0=-1.000 range1/100=2.0000");
  tl.geometry.subject_size = 70;
  tl.geometry.scroller.scroll_offset = 170;   /* the start of `contain` again */
  w.progress_version++;
  w.frame();
  EXPECT_NEAR(std::strtod(w.v("#a", "opacity").c_str(), nullptr), (7.0 / 3.0) / (17.0 / 3.0), 1e-6);
  EXPECT_EQ(keyframes_of(an, w), "range1/0=-2.333 range1/100=3.3333");
}

/* "If the timeline does not have a corresponding named timeline range, then any keyframes attached to points on that named timeline range are ignored": a scroll timeline has the whole timeline only. */
TEST(AnimEffectRanges, AScrollTimelineHasNoNamedRangeAndIgnoresTheKeyframesAttachedToOne) {
  Ew w(PAGE);
  w.at(0);
  GTEXT_Anim_Timeline tl = scroll_timeline(200);
  Arg a;
  a.frame({{"opacity", "0"}}, 0);
  a.frame({{"opacity", "0.9"}}).at_range(GTEXT_ANIM_RANGE_ENTRY, 50);
  a.frame({{"opacity", "1"}}, 1);
  const GTEXT_Anim_Effect_Options o = on_timeline(&tl);
  GTEXT_Anim_Animation * an = w.animate("#a", a, 0, nullptr, &o);
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "0.5") << "from 0 to 1: the keyframe attached to `entry` is not used";
  EXPECT_EQ(keyframes_of(an, w), "0.00=0 1.00=1 range3/50=null");
}

/* The computed keyframe order: "the ones attached to a named range ... after any <percentage> keyframes", whatever order they were given in; the missing offsets are computed among the others. */
TEST(AnimEffectRanges, TheKeyframesAttachedToARangeFollowTheOthersAndAreNotAmongTheMissingOffsets) {
  Ew w(PAGE);
  Arg a;
  a.frame({{"opacity", "0.1"}}).at_range(GTEXT_ANIM_RANGE_COVER, 20);
  a.frame({{"opacity", "0.2"}});
  a.frame({{"opacity", "0.3"}}, 0.25);
  a.frame({{"opacity", "0.4"}});
  a.frame({{"opacity", "0.5"}}).at_range(GTEXT_ANIM_RANGE_EXIT, 80);
  GTEXT_Anim_Keyframes * k = nullptr;
  ASSERT_EQ(gtext_anim_keyframes_process(w.world, a.get(), &k), GTEXT_ANIM_OK);
  EXPECT_EQ(ranged_text(k), "null=0 0.25=0.25 null=1 range1/20=null range4/80=null");
  gtext_anim_keyframes_free(k);
}

TEST(AnimEffectRanges, AnOffsetThatIsNotAPointOfARangeIsATypeError) {
  Ew w(PAGE);
  struct Row { GTEXT_Anim_Range_Name name; double percent; };
  for (const Row & r : std::vector<Row>{{GTEXT_ANIM_RANGE_ENTIRE, 10}, {GTEXT_ANIM_RANGE_ENTRY, -1}, {GTEXT_ANIM_RANGE_ENTRY, 100.5}, {GTEXT_ANIM_RANGE_ENTRY, NAN}, {GTEXT_ANIM_RANGE_EXIT, INFINITY}, {(GTEXT_Anim_Range_Name)9, 10}}) {
    Arg a;
    a.frame({{"opacity", "0"}}).at_range(r.name, r.percent);
    GTEXT_Anim_Status st = GTEXT_ANIM_OK;
    EXPECT_EQ(processed(w, a, &st), "") << r.percent;
    EXPECT_EQ(st, GTEXT_ANIM_TYPE_ERROR) << static_cast<int>(r.name) << "/" << r.percent;
  }
  Arg indexed;
  indexed.list("opacity", {"0", "1"});
  GTEXT_Anim_Offset bad{};
  bad.has_range = true;
  bad.range_name = GTEXT_ANIM_RANGE_COVER;
  bad.range_percent = 101;
  indexed.offsets.push_back(bad);
  indexed.arg.kind = GTEXT_ANIM_KEYFRAMES_INDEXED;
  GTEXT_Anim_Status st = GTEXT_ANIM_OK;
  processed(w, indexed, &st);
  EXPECT_EQ(st, GTEXT_ANIM_TYPE_ERROR);
}

/* The object form: `offset` is a list, and an item of it may be a TimelineRangeOffset. */
TEST(AnimEffectRanges, TheObjectFormTakesAPointOfARangeAsAnOffset) {
  Ew w(PAGE);
  Arg a;
  a.list("opacity", {"0", "0.5", "1"});
  a.offset({0.0});
  GTEXT_Anim_Offset in{};
  in.has_range = true;
  in.range_name = GTEXT_ANIM_RANGE_CONTAIN;
  in.range_percent = 30;
  a.offsets.push_back(in);
  GTEXT_Anim_Keyframes * k = nullptr;
  ASSERT_EQ(gtext_anim_keyframes_process(w.world, a.get(), &k), GTEXT_ANIM_OK);
  EXPECT_EQ(ranged_text(k), "0.00=0 null=1 range2/30=null") << "the ranged one follows the others, and the keyframe with no offset is the last of those that have one";
  gtext_anim_keyframes_free(k);
}

/* "a DOMString is parsed into a TimelineRangeOffset according to the syntax of <keyframe-selector>"; one that does not parse "is invalid, and will throw a TypeError when processed". */
TEST(AnimEffectRanges, AStringOffsetIsAKeyframeSelector) {
  Ew w(PAGE);
  struct Row { const char * text; int kind; double value; };   // kind: 0 a number, else the range
  for (const Row & r : std::vector<Row>{{"from", 0, 0}, {"to", 0, 1}, {"50%", 0, 0.5}, {" 12.5% ", 0, 0.125}, {"entry 20%", 3, 20}, {"COVER 0%", 1, 0}, {"exit-crossing 100%", 6, 100},
         {"cover calc(10% + 5%)", 1, 15}, {"calc(10% + 30%)", 0, 0.4}, {"calc(150%)", 0, 1.0}, {"entry calc(-30%)", 3, 0}, {"min(20%, 50%)", 0, 0.2}}) {
    GTEXT_Anim_Offset o;
    ASSERT_EQ(gtext_anim_offset_parse(w.world, r.text, std::strlen(r.text), &o), GTEXT_ANIM_OK) << r.text;
    EXPECT_EQ(o.has_range, r.kind != 0) << r.text;
    if (r.kind) {
      EXPECT_EQ(static_cast<int>(o.range_name), r.kind) << r.text;
      EXPECT_DOUBLE_EQ(o.range_percent, r.value) << r.text;
    }
    else {
      EXPECT_DOUBLE_EQ(o.value, r.value) << r.text;
      EXPECT_FALSE(o.is_null) << r.text;
    }
  }
  for (const char * bad : {"", "entry", "20", "entry 120%", "101%", "-1%", "entry 1% 2%", "calc(10px)", "calc(10)", "entry calc(1px)", "sibling-index()", "calc(10% * sibling-index())", "middle 10%", "from, to", "50% foo"}) {
    GTEXT_Anim_Offset o;
    EXPECT_EQ(gtext_anim_offset_parse(w.world, bad, std::strlen(bad), &o), GTEXT_ANIM_TYPE_ERROR) << bad;
  }
  GTEXT_Anim_Offset o;
  EXPECT_EQ(gtext_anim_offset_parse(nullptr, "50%", 3, &o), GTEXT_ANIM_INVALID);
  EXPECT_EQ(gtext_anim_offset_parse(w.world, "50%", 3, nullptr), GTEXT_ANIM_INVALID);
}

/* The animation holds the keyframes it was given: `setKeyframes()` puts others in, and the effect follows. A keyframe effect with no animation has no timeline to place a keyframe on. */
TEST(AnimEffectRanges, SetKeyframesReplacesThePlacedKeyframesAndAnEffectWithNoTimelineHasNone) {
  Ew w(PAGE);
  w.at(0);
  GTEXT_Anim_Timeline tl = view_timeline(125);
  Arg a;
  a.frame({{"opacity", "0"}}).at_range(GTEXT_ANIM_RANGE_ENTRY, 0);
  a.frame({{"opacity", "1"}}).at_range(GTEXT_ANIM_RANGE_ENTRY, 100);
  const GTEXT_Anim_Effect_Options o = on_timeline(&tl);
  GTEXT_Anim_Animation * an = w.animate("#a", a, 0, nullptr, &o);
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "0.5");
  Arg b;
  b.frame({{"opacity", "0.8"}}).at_range(GTEXT_ANIM_RANGE_EXIT, 0);
  b.frame({{"opacity", "0.2"}}).at_range(GTEXT_ANIM_RANGE_EXIT, 100);
  ASSERT_EQ(gtext_anim_effect_set_keyframes(gtext_anim_animation_effect(an), b.get()), GTEXT_ANIM_OK);
  w.frame();
  EXPECT_EQ(w.v("#a", "opacity"), "0.3875") << "before the first keyframe of `exit` (at 2/3): from the underlying value, 0.25, at 0 to 0.8, and the animation is at 1/6";
  GTEXT_Anim_Effect * lone = nullptr;
  Arg c;
  c.frame({{"opacity", "0"}}).at_range(GTEXT_ANIM_RANGE_ENTRY, 40);
  ASSERT_EQ(gtext_anim_world_effect_new(w.world, w.h("#b"), c.get(), nullptr, &lone), GTEXT_ANIM_OK);
  GTEXT_Anim_Keyframes * k = nullptr;
  ASSERT_EQ(gtext_anim_effect_get_keyframes(lone, &k), GTEXT_ANIM_OK);
  EXPECT_EQ(ranged_text(k), "range3/40=null");
  gtext_anim_keyframes_free(k);
}

/* ---- allocation failure: keyframes attached to named ranges --------------------------------------------------------------------------------------------- */

/* "Process a keyframes argument" whose offsets are points of named ranges (the keyframes are put after the others, which takes room of its own), `animate()` with them on a timeline and the keyframes `getKeyframes()` has,
   at every allocation of the world: a call that fails makes nothing (and leaves nothing behind), the same call then does it. */
TEST(AnimEffectRangesOom, ProcessingKeyframesAttachedToRangesIsWholeOrNothing) {
  size_t failures = 0;
  for (size_t n = 1; n < 2000; n++) {
    FaultAllocator fa;
    bool done = false;
    {
      Ew w(PAGE, &fa.alloc);
      Arg a;
      a.frame({{"opacity", "0"}}).at_range(GTEXT_ANIM_RANGE_COVER, 0);
      a.frame({{"opacity", "0.5"}});
      a.frame({{"opacity", "1"}}, 0.75).at_range(GTEXT_ANIM_RANGE_EXIT, 50);
      a.frame({{"opacity", "0.2"}});
      GTEXT_Anim_Keyframes * k = nullptr;
      fa.arm(n);
      const GTEXT_Anim_Status st = gtext_anim_keyframes_process(w.world, a.get(), &k);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(st, GTEXT_ANIM_OK);
        EXPECT_EQ(ranged_text(k), "null=0 null=1 range1/0=null range4/50=null");
        done = true;
      }
      else {
        failures++;
        EXPECT_EQ(st, GTEXT_ANIM_OOM) << n;
        EXPECT_EQ(k, nullptr) << n;
      }
      gtext_anim_keyframes_free(k);
    }
    EXPECT_TRUE(fa.live.empty()) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
    if (done) {
      break;
    }
  }
  EXPECT_GT(failures, 20u);
}

TEST(AnimEffectRangesOom, AnimateWithKeyframesAttachedToRangesIsWholeOrNothing) {
  size_t failures = 0;
  for (size_t n = 1; n < 2000; n++) {
    FaultAllocator fa;
    bool done = false;
    {
      Ew w(PAGE, &fa.alloc);
      w.at(0);
      GTEXT_Anim_Timeline tl = view_timeline(125);
      Arg a;
      a.frame({{"opacity", "0"}}).at_range(GTEXT_ANIM_RANGE_ENTRY, 0);
      a.frame({{"opacity", "1"}}).at_range(GTEXT_ANIM_RANGE_ENTRY, 100);
      const GTEXT_Anim_Effect_Options o = on_timeline(&tl);
      GTEXT_Anim_Animation * an = nullptr;
      uint64_t id = 7;
      fa.arm(n);
      const GTEXT_Anim_Status st = gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &o, nullptr, &id, &an);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(st, GTEXT_ANIM_OK);
        EXPECT_EQ(keyframes_of(an, w), "range3/0=0.0000 range3/100=0.3333");
        done = true;
      }
      else {
        failures++;
        EXPECT_EQ(st, GTEXT_ANIM_OOM) << n;
        EXPECT_EQ(an, nullptr) << n;
        EXPECT_EQ(gtext_anim_world_control_count(w.world), 0u) << n;
        GTEXT_Anim_Animation * again = nullptr;
        ASSERT_EQ(gtext_anim_world_animate(w.world, w.h("#a"), a.get(), &o, nullptr, &id, &again), GTEXT_ANIM_OK) << n;
      }
    }
    EXPECT_TRUE(fa.live.empty()) << n << ": a block is left";
    if (done) {
      break;
    }
  }
  EXPECT_GT(failures, 20u);
}

/* The sampler of the effect (the keyframes placed on the timeline, in the used order) at every allocation: the style fails as OOM, and the same style then is the style. `getKeyframes()` with the placed offsets too. */
TEST(AnimEffectRangesOom, SamplingKeyframesAttachedToRangesIsWholeOrNothing) {
  FaultAllocator fa;
  {
    Ew w(PAGE, &fa.alloc);
    w.at(0);
    GTEXT_Anim_Timeline tl = view_timeline(125);
    Arg a;
    a.frame({{"opacity", "0"}}).at_range(GTEXT_ANIM_RANGE_ENTRY, 0);
    a.frame({{"opacity", "0.9"}}, 0.5);
    a.frame({{"opacity", "1"}}).at_range(GTEXT_ANIM_RANGE_ENTRY, 100);
    a.frame({{"opacity", "0.7"}}).at_range(GTEXT_ANIM_RANGE_CONTAIN, 100);
    const GTEXT_Anim_Effect_Options o = on_timeline(&tl);
    GTEXT_Anim_Animation * an = w.animate("#a", a, 0, nullptr, &o);
    ASSERT_NE(an, nullptr);
    w.frame();
    /* 125: the first sixth of the animation; `entry 0%` at 0 (opacity 0) and `entry 100%` at 1/3 (opacity 1), the keyframe at 0.5 (0.9) after them, and `contain 100%` (the scroll offset 200: 2/3) at 2/3 (0.7) */
    size_t failures = 0;
    for (size_t n = 1; n < 2000; n++) {
      GTEXT_CSS_Status st = GTEXT_CSS_OK;
      w.progress_version++;
      w.at(static_cast<double>(n));   /* a style computed for another time is not served */
      auto d = w.m.computed("#a", nullptr, &st);
      ASSERT_EQ(st, GTEXT_CSS_OK);
      fa.arm(n);
      const std::string got = get(d.d, "opacity");   /* the style is computed when it is read */
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(got, "0.5") << "half way from 0 to 1";
        break;
      }
      failures++;
      EXPECT_EQ(got, std::string("<") + gtext_css_status_string(GTEXT_CSS_E_OOM) + ">") << n;
      EXPECT_EQ(w.v("#a", "opacity"), "0.5") << n << ": the same style again";
    }
    EXPECT_GT(failures, 0u) << "the sweep reached the allocations of the sampler";
    for (size_t n = 1; n < 2000; n++) {
      GTEXT_Anim_Keyframes * k = nullptr;
      fa.arm(n);
      const GTEXT_Anim_Status st = gtext_anim_effect_get_keyframes(gtext_anim_animation_effect(an), &k);
      const bool failed = fa.failed;
      fa.disarm();
      if (!failed) {
        EXPECT_EQ(st, GTEXT_ANIM_OK);
        EXPECT_EQ(ranged_text(k), "0.50=0.5 range3/0=0.0000 range3/100=0.3333 range2/100=0.6666") << "the keyframe with an offset first; `entry 100%` is at 1/3, and `contain 100%` at 2/3 (the offset 200 of 100 to 250)";
        gtext_anim_keyframes_free(k);
        break;
      }
      EXPECT_EQ(st, GTEXT_ANIM_OOM) << n;
      EXPECT_EQ(k, nullptr) << n;
    }
  }
  EXPECT_TRUE(fa.live.empty()) << "a block is left";
  EXPECT_EQ(fa.bad_frees, 0u);
}
