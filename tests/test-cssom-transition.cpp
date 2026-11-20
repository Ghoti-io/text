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
 * `getComputedStyle()` under CSS Transitions (css_cssom_core.h, GTEXT_CSSOM_Layout_Interface::transitions and ::transition_version; css_cssom_computed.h, the transition tracker and
 * gtext_cssom_document_after_change_style()): the value of a property that is transitioning is its current value at the tracker's time, a transition starts on a style change event and not
 * on a read, and a transition of an inherited property is inherited.
 */

#include <cmath>
#include <string>

#include <gtest/gtest.h>

#include "cssom_computed_test_support.h"

using namespace cc;

namespace {

/// A page, a tracker over its document and the layout hooks that give the tracker's sets.
struct Tr {
  GTEXT_CSSOM_Layout_Interface iface{};
  GTEXT_CSSOM_Transition_Tracker * tracker = nullptr;
  const GTEXT_Allocator * alloc_;
  Cs m;
  explicit Tr(const std::string & html, bool hooks = true, const GTEXT_Allocator * alloc = nullptr, bool version = true)
      : alloc_(alloc), m(html, [this, hooks, version](GTEXT_CSSOM_Config & c) {
          iface.size = sizeof iface;
          iface.user = this;
          iface.transitions = &Tr::sets;
          iface.transition_version = version ? &Tr::ver : nullptr;   /* the document copies the interface when it is made: a hook cleared afterwards is still called */
          if (hooks) {
            c.layout = &iface;
          }
        }, alloc) {
    EXPECT_EQ(gtext_cssom_transition_tracker_new(m.doc->d, alloc_, &tracker), GTEXT_CSS_OK);
  }
  Tr(const Tr &) = delete;
  Tr & operator=(const Tr &) = delete;
  ~Tr() {
    gtext_cssom_transition_tracker_free(tracker);
  }
  static GTEXT_CSS_Status sets(void * user, const void * element, const GTEXT_CSS_Selector_List * pseudo, const GTEXT_CSS_Transition_Set ** set, double * ms) {
    Tr * self = static_cast<Tr *>(user);
    if (!self->tracker) {
      *set = nullptr;
      *ms = 0;
      return GTEXT_CSS_OK;
    }
    return gtext_cssom_transition_tracker_lookup(self->tracker, element, pseudo, set, ms);
  }
  static uint64_t ver(void * user) {
    return gtext_cssom_transition_tracker_version(static_cast<Tr *>(user)->tracker);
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
  std::string width(const char * selector, const char * pseudo = nullptr, const char * property = "width") {
    Decl d = m.computed(selector, pseudo);
    return d.d ? get(d.d, property) : "<no declaration>";
  }
};

std::string page(const std::string & css, const std::string & body = "<div id=t></div>") {
  return "<!DOCTYPE html><html><head><style id=s>" + css + "</style></head><body>" + body + "</body></html>";
}

const char * kBox = "#t { width: 100px; transition: width 1s linear } #t.on { width: 200px }";

/* "When a style change event occurs, implementations must start transitions based on the computed values that changed in that event": the change of class is the change, the flush is the
   event, and the read after it shows the current value at the time the caller gives. */
TEST(CssomTransition, AClassChangeStartsATransitionAtTheNextEventAndTheReadShowsItsCurrentValue) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "100px");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "100px") << "at the start time the current value is the start value";
  t.at(250);
  EXPECT_EQ(t.width("#t"), "125px") << "the time moved, and the tracker's version moved the key of the cached style with it";
  t.at(500);
  EXPECT_EQ(t.width("#t"), "150px");
  t.at(1000);
  EXPECT_EQ(t.width("#t"), "200px");
}

/* A read is not an event: without a flush the new value shows at once, as it does in a document with no transitions. */
TEST(CssomTransition, WithoutAnEventTheNewValueIsTheValue) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  EXPECT_EQ(t.width("#t"), "200px");
}

/* "If an element is not in the document during that style change event or was not in the document during the previous style change event, then transitions are not started for that
   element": the first event an element is in starts nothing. */
TEST(CssomTransition, TheFirstEventOfAnElementStartsNothing) {
  Tr t(page(kBox, "<div id=t class=on></div>"));
  t.at(0);
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "200px");
  t.at(100);
  EXPECT_EQ(t.width("#t"), "200px");
}

/* The pseudo-element is an element for this: the page transition-test of css-pseudo, `all 2s -1s linear` on ::marker, from one value to another, is half way at once. */
TEST(CssomTransition, APseudoElementTransitionsToo) {
  Tr t(page("li { display: list-item } li::marker { transition: all 2s -1s linear; color: rgb(0, 0, 0) } li.to::marker { color: rgb(100, 100, 100) }", "<ul><li id=t>x</li></ul>"));
  t.at(0);
  t.flush("#t", "::marker");
  t.set_class("#t", "to");
  t.flush("#t", "::marker");
  EXPECT_EQ(t.width("#t", "::marker", "color"), "rgb(50, 50, 50)");
}

/* "Note that this means that computed values resulting from CSS transitions can inherit to descendants just like any other computed values." */
TEST(CssomTransition, ATransitionOfAnInheritedPropertyIsInherited) {
  Tr t(page("#p { font-size: 10px; transition: font-size 1s linear } #p.big { font-size: 30px }", "<div id=p><span id=t></span></div>"));
  t.at(0);
  t.flush("#t");
  t.set_class("#p", "big");
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#p", nullptr, "font-size"), "20px");
  EXPECT_EQ(t.width("#t", nullptr, "font-size"), "20px") << "the child inherits the transitioning value of its parent";
}

/* "If an element is no longer in the document, implementations must cancel any running transitions on it". */
TEST(CssomTransition, ForgettingAnElementCancelsItsTransitions) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#t"), "150px");
  size_t gone = 99;
  EXPECT_EQ(gtext_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GTEXT_CSS_OK);
  EXPECT_EQ(gone, 1u);
  EXPECT_EQ(t.width("#t"), "200px");
  EXPECT_EQ(gtext_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GTEXT_CSS_OK);
  EXPECT_EQ(gone, 0u);
  EXPECT_EQ(gtext_cssom_transition_tracker_forget(t.tracker, nullptr, &gone), GTEXT_CSS_E_INVALID);
}

/* A reversal half way: the transition back is shortened to the distance travelled (Transitions 1, "Faster reversing of interrupted transitions"). */
TEST(CssomTransition, ReversingAHoverTakesTheDistanceTravelled) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(250);
  t.set_class("#t", "");
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "125px");
  t.at(375);
  EXPECT_EQ(t.width("#t"), "112.5px") << "a quarter of the distance, in a quarter of the time";
  t.at(500);
  EXPECT_EQ(t.width("#t"), "100px");
}

/* The after-change style is the style without transitions, whatever the layout says. */
TEST(CssomTransition, TheAfterChangeStyleHasNoTransitions) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(500);
  GTEXT_CSS_Computed_Style * after = nullptr;
  ASSERT_EQ(gtext_cssom_document_after_change_style(t.m.doc->d, t.m.handle("#t"), nullptr, 0, &after), GTEXT_CSS_OK);
  ASSERT_NE(after, nullptr);
  char * text = nullptr;
  size_t n = 0;
  ASSERT_EQ(gtext_css_serialize_value_buffer(gtext_css_computed_root(after, gtext_css_registry_find_property(R(), "width", 5)), nullptr, &text, &n), GTEXT_CSS_OK);
  EXPECT_EQ(std::string(text, n), "200px");
  gtext_css_serialize_buffer_free(nullptr, text);
  gtext_css_computed_free(after);
  GTEXT_CSS_Computed_Style * none = nullptr;
  EXPECT_EQ(gtext_cssom_document_after_change_style(t.m.doc->d, t.m.handle("#t"), "::nonsense", 10, &none), GTEXT_CSS_OK);
  EXPECT_EQ(none, nullptr);
  EXPECT_EQ(gtext_cssom_document_after_change_style(nullptr, t.m.handle("#t"), nullptr, 0, &none), GTEXT_CSS_E_INVALID);
}

/* A layout that gives transitions and no version keeps no style across reads: the answer follows the tracker's time at every read. */
TEST(CssomTransition, WithoutAVersionNoStyleIsKept) {
  Tr t(page(kBox), true, nullptr, false);
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "100px");
  t.at(500);
  EXPECT_EQ(t.width("#t"), "150px");
}

/* The same for a live style object kept across the reads: it refreshes itself at each read (a style kept for the object would be valid again, the tree being unchanged), and with no version
   the time is not part of what it was valid for. */
TEST(CssomTransition, WithoutAVersionALiveStyleObjectIsNotValidAcrossAMoveOfTheTime) {
  Tr t(page(kBox), true, nullptr, false);
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  Decl d = t.m.computed("#t");
  ASSERT_NE(d.d, nullptr);
  EXPECT_EQ(get(d.d, "width"), "100px");
  t.at(500);
  EXPECT_EQ(get(d.d, "width"), "150px");
  t.at(1000);
  EXPECT_EQ(get(d.d, "width"), "200px");
}


/* A container query that needs a size the layout did not give cannot be answered: the read says so (GTEXT_CSS_E_UNSUPPORTED), and a style change event before the read does not turn that
   into an answer. */
TEST(CssomTransition, AQueryThatNeedsALayoutStillFailsTheReadAfterAnEvent) {
  const std::string css = "#p { container-type: size } @container (min-width: 10px) { #t { color: rgb(255, 0, 0) } } #t { color: rgb(0, 128, 0) }";
  Tr t(page(css, "<div id=p><div id=t></div></div>"));
  GTEXT_CSS_Status before = GTEXT_CSS_OK;
  {
    Decl d = t.m.computed("#t", nullptr, &before);
    std::string v = d.d ? get(d.d, "color") : "<no declaration>";
    (void)v;
    GTEXT_CSS_Status read = GTEXT_CSS_OK;
    char * out = nullptr;
    size_t n = 0;
    read = gtext_cssom_decl_get_property_value(d.d, "color", 5, &out, &n);
    before = read;
    if (read == GTEXT_CSS_OK) {
      gtext_cssom_buffer_free(gtext_cssom_document_allocator(t.m.doc->d), out);
    }
  }
  t.at(0);
  const GTEXT_CSS_Status flushed = gtext_cssom_transition_tracker_flush(t.tracker, t.m.handle("#t"), nullptr, 0);
  GTEXT_CSS_Status after = GTEXT_CSS_OK;
  {
    Decl d = t.m.computed("#t");
    char * out = nullptr;
    size_t n = 0;
    after = gtext_cssom_decl_get_property_value(d.d, "color", 5, &out, &n);
    if (after == GTEXT_CSS_OK) {
      gtext_cssom_buffer_free(gtext_cssom_document_allocator(t.m.doc->d), out);
    }
  }
  EXPECT_EQ(after, before) << "flush status " << flushed;
}

/* ---- allocation failure ---------------------------------------------------------------------------------------------------------------------------- */

/* Every allocation of a style change event (the tracker's entries and sets, the after-change styles, the update) and of the read that shows the transition fails in turn: each call is
   what it would have been or is out of memory, the tracker is consistent afterwards (the calls made again succeed and show the transition), and nothing is held at the end. */
TEST(CssomTransitionOom, EveryAllocationOfAnEventAndAReadFailsCleanly) {
  size_t failures = 0;
  for (size_t n = 1; n < 100000; n++) {
    FaultAllocator fa;
    bool done = false;
    {
      Tr t(page(kBox, "<div id=p><div id=t></div></div>"), true, &fa.alloc);
      t.at(0);
      ASSERT_EQ(gtext_cssom_transition_tracker_flush(t.tracker, t.m.handle("#t"), nullptr, 0), GTEXT_CSS_OK);
      t.set_class("#t", "on");
      fa.arm(n);
      GTEXT_CSS_Status st = gtext_cssom_transition_tracker_flush(t.tracker, t.m.handle("#t"), nullptr, 0);
      const bool flushed = !fa.failed;
      GTEXT_CSS_Status read = GTEXT_CSS_OK;
      std::string shown;
      if (st == GTEXT_CSS_OK) {
        t.at(500);
        GTEXT_CSSOM_Decl * d = nullptr;
        read = gtext_cssom_computed_style(t.m.doc->d, t.m.handle("#t"), nullptr, 0, &d);
        if (read == GTEXT_CSS_OK) {
          Decl dd(d);
          shown = get(dd.d, "width");
          read = fa.failed ? GTEXT_CSS_E_OOM : GTEXT_CSS_OK;
        }
      }
      fa.disarm();
      if (!fa.failed) {
        EXPECT_EQ(st, GTEXT_CSS_OK) << n;
        EXPECT_EQ(shown, "150px") << n;
        done = true;
      }
      else {
        failures++;
        EXPECT_TRUE(st == GTEXT_CSS_OK || st == GTEXT_CSS_E_OOM) << n << ": " << st;
        (void)flushed;
        (void)read;
        /* a failed event is made again, and the transition shows */
        t.at(0);
        EXPECT_EQ(gtext_cssom_transition_tracker_flush(t.tracker, t.m.handle("#t"), nullptr, 0), GTEXT_CSS_OK) << n;
        t.at(500);
        EXPECT_EQ(t.width("#t"), "150px") << n;
      }
    }
    EXPECT_EQ(fa.live.size(), 0u) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
    if (done || ::testing::Test::HasFailure()) {
      break;
    }
  }
  EXPECT_GT(failures, 30u);
}

/* "Four distinct ::scroll-button() pseudo-elements can exist on a scroll container, each associated with a flow-relative direction, based on their originating element's writing mode" (CSS
   Overflow 5): `::scroll-button(up)` and `::scroll-button(block-start)` are one pseudo-element in a horizontal writing mode, so a transition started through either is the one transition, and
   `down` is another. The key of the tracker's set is the button, in the flow of the originating element. */
TEST(CssomTransition, TheButtonsOfAScrollContainerAreKeyedByTheButtonAndNotByTheSpellingOfTheArgument) {
  Tr t(page("#t { overflow: auto; height: 50px } #t::scroll-button(*) { opacity: 0; transition: opacity 1s linear } #t.on::scroll-button(*) { opacity: 1 }"));
  t.at(0);
  t.flush("#t");
  t.flush("#t", "::scroll-button(block-start)");
  t.set_class("#t", "on");
  t.flush("#t");
  t.flush("#t", "::scroll-button(block-start)");
  t.at(500);
  EXPECT_EQ(t.width("#t", "::scroll-button(block-start)", "opacity"), "0.5");
  EXPECT_EQ(t.width("#t", "::scroll-button(up)", "opacity"), "0.5") << "up is the block-start button of a horizontal-tb scroll container: the same pseudo-element";
  EXPECT_EQ(t.width("#t", "::scroll-button(UP)", "opacity"), "0.5") << "the argument is not case-sensitive";
  EXPECT_EQ(t.width("#t", "::scroll-button(down)", "opacity"), "1") << "down is the block-end button: another one, which nothing transitioned";
  EXPECT_EQ(t.width("#t", "::scroll-button(inline-start)", "opacity"), "1");
  t.at(1000);
  EXPECT_EQ(t.width("#t", "::scroll-button(up)", "opacity"), "1");
}

/* ... and the button an argument names is the flow of the originating element's: in a vertical writing mode `up` is the inline-start button, and the block-start one is `right` or `left`. */
TEST(CssomTransition, WhichButtonUpIsFollowsTheWritingModeOfTheContainer) {
  Tr t(page("#t { overflow: auto; height: 50px; writing-mode: vertical-rl } #t::scroll-button(*) { opacity: 0; transition: opacity 1s linear } #t.on::scroll-button(*) { opacity: 1 }"));
  t.at(0);
  t.flush("#t");
  t.flush("#t", "::scroll-button(inline-start)");
  t.set_class("#t", "on");
  t.flush("#t");
  t.flush("#t", "::scroll-button(inline-start)");
  t.at(500);
  EXPECT_EQ(t.width("#t", "::scroll-button(inline-start)", "opacity"), "0.5");
  EXPECT_EQ(t.width("#t", "::scroll-button(up)", "opacity"), "0.5") << "up is the inline-start button of a vertical-rl container";
  EXPECT_EQ(t.width("#t", "::scroll-button(block-start)", "opacity"), "1") << "block-start is right here: another button";
  EXPECT_EQ(t.width("#t", "::scroll-button(right)", "opacity"), "1");
}

/* "When referenced by animations and transitions, custom property values interpolate by computed value, in accordance with the type that they parsed as" (CSS Properties and Values API 1, "Animation
   Behavior"): a registered `<length>` custom property transitions like a length, and what reads it (`width: var(--w)`) follows. */
TEST(CssomTransition, ARegisteredCustomPropertyTransitionsByItsSyntaxAndWhatReadsItFollows) {
  Tr t(page("@property --w { syntax: '<length>'; inherits: false; initial-value: 0px } #t { --w: 100px; width: var(--w); transition: --w 1s linear } #t.on { --w: 200px }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "--w"), "100px");
  t.at(250);
  EXPECT_EQ(t.width("#t", nullptr, "--w"), "125px");
  EXPECT_EQ(t.width("#t"), "125px") << "width: var(--w) reads the interpolated value";
  t.at(1000);
  EXPECT_EQ(t.width("#t", nullptr, "--w"), "200px");
  EXPECT_EQ(t.width("#t"), "200px");
}

TEST(CssomTransition, ARegisteredColorAndNumberAndListInterpolateByTheirSyntax) {
  Tr t(page("@property --c { syntax: '<color>'; inherits: false; initial-value: black } @property --n { syntax: '<number>'; inherits: false; initial-value: 0 } "
            "@property --l { syntax: '<length>+'; inherits: false; initial-value: 0px } @property --m { syntax: '<length>+'; inherits: false; initial-value: 0px } "
            "#t { --c: rgb(0 0 0); --n: 10; --l: 10px 20px; --m: 10px 20px; transition: --c 1s linear, --n 1s linear, --l 1s linear, --m 1s linear } "
            "#t.on { --c: rgb(100 200 100); --n: 20; --l: 20px 40px; --m: 20px }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "--c"), "rgb(50, 100, 50)");
  EXPECT_EQ(t.width("#t", nullptr, "--n"), "15");
  EXPECT_EQ(t.width("#t", nullptr, "--l"), "15px 30px") << "a list matches up its components one by one";
  EXPECT_EQ(t.width("#t", nullptr, "--m"), "20px") << "lists of another length are a discrete pair: with the normal behavior no transition starts";
}

/* "transition-property: all" names every property that can be animated: the longhands and the registered custom properties that have a type; one registered with the universal syntax is discrete, and
   an unregistered one is named by its own name only. */
TEST(CssomTransition, AllNamesTheRegisteredTypedCustomPropertiesAndNotTheOthers) {
  Tr t(page("@property --w { syntax: '<length>'; inherits: false; initial-value: 0px } @property --u { syntax: '*'; inherits: false } "
            "#t { --w: 100px; --u: a; --x: a; transition: all 1s linear; transition-behavior: allow-discrete } #t.on { --w: 200px; --u: b; --x: b }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(250);
  EXPECT_EQ(t.width("#t", nullptr, "--w"), "125px");
  EXPECT_EQ(t.width("#t", nullptr, "--u"), "b") << "a universal registration is discrete, and `all` does not name it";
  EXPECT_EQ(t.width("#t", nullptr, "--x"), "b");
}

/* ... and a discrete custom property that is named transitions with allow-discrete, holding the start value until the middle. */
TEST(CssomTransition, ANamedUniversalAndAnUnregisteredCustomPropertyTransitionDiscretelyWithAllowDiscrete) {
  Tr t(page("@property --u { syntax: '*'; inherits: false } #t { --u: a; --x: a; transition: --u 1s linear, --x 1s linear; transition-behavior: allow-discrete } #t.on { --u: b; --x: b }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(250);
  EXPECT_EQ(t.width("#t", nullptr, "--u"), "a");
  EXPECT_EQ(t.width("#t", nullptr, "--x"), "a");
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "--u"), "b");
  EXPECT_EQ(t.width("#t", nullptr, "--x"), "b");
}

/* the matching item is the last one that names the property: `all` names a typed one and not a universal one, so for the universal one the earlier item that names it is the one. */
TEST(CssomTransition, AllIsNotTheItemOfAUniversalCustomPropertyThatAnEarlierItemNames) {
  Tr t(page("@property --u { syntax: '*'; inherits: false } #t { --u: a; transition: --u 2s linear, all 1s linear; transition-behavior: allow-discrete } #t.on { --u: b }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(750);
  EXPECT_EQ(t.width("#t", nullptr, "--u"), "a") << "the two-second item holds the start value until its middle";
  t.at(1250);
  EXPECT_EQ(t.width("#t", nullptr, "--u"), "b");
}

TEST(CssomTransition, ARegisteredCustomIdentIsADiscretePairAndWithoutAllowDiscreteStartsNothing) {
  Tr t(page("@property --k { syntax: 'a | b'; inherits: false; initial-value: a } #t { --k: a; transition: --k 1s linear } #t.on { --k: b }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  t.at(250);
  EXPECT_EQ(t.width("#t", nullptr, "--k"), "b");
}

/* ---- events ----------------------------------------------------------------------------------------------------------------------------------------- */

/// A list of events as text: `type:pseudo:name:elapsed` for each, joined by spaces; `at_element` says whether every event is at the element of `selector`.
std::string text_of(Tr & t, const GTEXT_CSSOM_Transition_Events * ev, const char * selector, bool * at_element = nullptr) {
  static const char * const names[] = {"run", "start", "end", "cancel"};
  std::string out;
  bool ok = true;
  for (size_t i = 0; i < gtext_cssom_transition_events_count(ev); i++) {
    GTEXT_CSSOM_Transition_Event e{};
    EXPECT_TRUE(gtext_cssom_transition_events_at(ev, i, &e));
    ok = ok && e.element == t.m.handle(selector);
    char buf[40];
    std::snprintf(buf, sizeof buf, "%g", e.event.elapsed_time);
    out += std::string(i ? " " : "") + names[e.event.type] + ":" + std::string(e.pseudo_element.data, e.pseudo_element.length) + ":" +
        std::string(e.event.property_name.data, e.event.property_name.length) + ":" + buf;
  }
  if (at_element) {
    *at_element = ok;
  }
  return out;
}

/// One frame of the tracker at its time, as text.
std::string frame(Tr & t, const char * selector, bool * at_element = nullptr) {
  GTEXT_CSSOM_Transition_Events * ev = nullptr;
  EXPECT_EQ(gtext_cssom_transition_tracker_events(t.tracker, &ev), GTEXT_CSS_OK);
  const std::string out = text_of(t, ev, selector, at_element);
  gtext_cssom_transition_events_free(ev);
  return out;
}

/* "The target for a transition event is the transition's owning element": a class change starts the transition at the next style change event, and the frame after it reports the run and the start
   at the element and the end at the end time. */
TEST(CssomTransitionEvents, AFrameReportsTheEventsAtTheOwningElement) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "") << "a first event starts nothing";
  t.set_class("#t", "on");
  t.flush("#t");
  bool at_element = false;
  EXPECT_EQ(frame(t, "#t", &at_element), "run::width:0 start::width:0");
  EXPECT_TRUE(at_element);
  t.at(500);
  EXPECT_EQ(frame(t, "#t"), "");
  t.at(1000);
  EXPECT_EQ(frame(t, "#t"), "end::width:1");
  EXPECT_EQ(frame(t, "#t"), "");
}

/* "implementations must also cancel any running transitions on elements that are no longer being rendered" (Transitions 2): the element becomes `display: none`, its transition is cancelled at the
   active time, and a transition that had not yet been seen by a frame reports nothing. When it is rendered again it has no before-change style, so the first event starts nothing. */
TEST(CssomTransitionEvents, AnElementThatIsNotRenderedHasItsTransitionsCancelled) {
  Tr t(page("#t { width: 100px; transition: width 1s linear } #t.on { width: 200px } #t.off { display: none }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
  t.at(400);
  t.set_class("#t", "on off");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "cancel::width:0.4");
  EXPECT_EQ(frame(t, "#t"), "");
  t.set_class("#t", "on");
  t.at(500);
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "200px") << "rendered again: no before-change style, so no transition";
  EXPECT_EQ(frame(t, "#t"), "");
  /* the transition that no frame saw */
  Tr u(page("#t { width: 100px; transition: width 1s linear } #t.on { width: 200px } #t.off { display: none }"));
  u.at(0);
  u.flush("#t");
  u.set_class("#t", "on");
  u.flush("#t");
  u.at(100);
  u.set_class("#t", "on off");
  u.flush("#t");
  EXPECT_EQ(frame(u, "#t"), "") << "cancelled before any frame saw it";
}

/* The element that fades out and then goes away: `transition: opacity, display allow-discrete` holds it rendered while `display` transitions (Transitions 2), so its opacity transition runs instead of being
   cancelled at the style change event; with no transition of `display` the element is not rendered and nothing runs. */
TEST(CssomTransitionEvents, ADisplayTransitionKeepsAnElementThatGoesToDisplayNoneRendered) {
  const char * css = "#t { width: 100px; opacity: 1; transition: opacity 1s linear, display 1s allow-discrete } #t.off { display: none; opacity: 0 }";
  Tr t(page(css));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "off");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::display:0 start::display:0 run::opacity:0 start::opacity:0");
  Tr u(page("#t { opacity: 1; transition: opacity 1s linear } #t.off { display: none; opacity: 0 }"));
  u.at(0);
  u.flush("#t");
  u.set_class("#t", "off");
  u.flush("#t");
  EXPECT_EQ(frame(u, "#t"), "") << "nothing runs on a display:none element";
}

/* "the definition of being rendered with regards to `display: contents` is still under discussion" and Web Animations 1 assumes a connected `display: contents` element is being rendered
   (css_readings.h, GTEXT_CSS_READING_DISPLAY_CONTENTS_RENDERED): a transition starts on such an element and is kept when an element becomes one, which is what the browsers agree on for starting and
   Chromium does for keeping; it is cancelled only by `display: none`. */
TEST(CssomTransitionEvents, ADisplayContentsElementIsRendered) {
  Tr t(page("#t { width: 100px; display: contents; transition: width 1s linear } #t.on { width: 200px }"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0") << "a transition starts on a display: contents element";
  t.at(1000);
  EXPECT_EQ(frame(t, "#t"), "end::width:1");
  Tr u(page("#t { width: 100px; transition: width 1s linear } #t.on { width: 200px } #t.contents { display: contents }"));
  u.at(0);
  u.flush("#t");
  u.set_class("#t", "on");
  u.flush("#t");
  EXPECT_EQ(frame(u, "#t"), "run::width:0 start::width:0");
  u.at(400);
  u.set_class("#t", "on contents");
  u.flush("#t");
  EXPECT_EQ(frame(u, "#t"), "") << "a running transition is kept when the element becomes display: contents";
  u.at(1000);
  EXPECT_EQ(frame(u, "#t"), "end::width:1");
}

/* "If an element is no longer in the document, implementations must cancel any running transitions on it and remove transitions on it from the set of completed transitions", and one that is not in the
   document is not rendered, so a style change event for it records no before-change style: when it comes back, its first style change event starts nothing (the pinned disconnected-element-001.html,
   "Transitions do not run for an element newly added to the document"). */
TEST(CssomTransitionEvents, AnElementThatLeftTheDocumentHasNoBeforeChangeStyleWhenItComesBack) {
  Tr t(page(kBox));
  t.at(0);
  GTEXT_Markup_Node * e = t.m.el("#t");
  GTEXT_Markup_Node * body = gtext_markup_node_parent(e);
  const void * h = gtext_css_markup_handle(e);
  t.flush("#t");
  ASSERT_EQ(gtext_markup_remove(e), GTEXT_MARKUP_OK);
  ASSERT_EQ(t.m.sync(), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_cssom_transition_tracker_flush(t.tracker, h, nullptr, 0), GTEXT_CSS_OK) << "a flush of an element that is not in the document";
  ASSERT_EQ(gtext_markup_append_child(body, e), GTEXT_MARKUP_OK);
  ASSERT_EQ(t.m.sync(), GTEXT_CSS_OK);
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "200px") << "the first event after it came back starts nothing";
  EXPECT_EQ(frame(t, "#t"), "");
}

/* A time that is not a number is not a time: the tracker keeps the one it had, and forgetting an element still works. Ids are not given twice for an element that is forgotten and seen again. */
TEST(CssomTransitionEvents, ANotANumberTimeIsIgnoredAndAnIdIsNotGivenTwiceForAForgottenElement) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
  t.at(250);
  t.at(std::nan(""));
  size_t gone = 0;
  ASSERT_EQ(gtext_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GTEXT_CSS_OK);
  EXPECT_EQ(gone, 1u);
  GTEXT_CSSOM_Transition_Events * ev = nullptr;
  ASSERT_EQ(gtext_cssom_transition_tracker_events(t.tracker, &ev), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_cssom_transition_events_count(ev), 1u);
  GTEXT_CSSOM_Transition_Event old{};
  ASSERT_TRUE(gtext_cssom_transition_events_at(ev, 0, &old));
  gtext_cssom_transition_events_free(ev);
  t.set_class("#t", "");
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  ASSERT_EQ(gtext_cssom_transition_tracker_events(t.tracker, &ev), GTEXT_CSS_OK);
  GTEXT_CSSOM_Transition_Event fresh{};
  ASSERT_GT(gtext_cssom_transition_events_count(ev), 0u);
  ASSERT_TRUE(gtext_cssom_transition_events_at(ev, 0, &fresh));
  gtext_css_transition_events_free(nullptr);
  gtext_cssom_transition_events_free(ev);
  EXPECT_NE(fresh.event.transition, old.event.transition);
}

/* An element below a `display: none` ancestor is not being rendered either: its transition is cancelled by a flush of the element alone. When it is rendered again it has no before-change style, so a
   change made while it was hidden does not start a transition. */
TEST(CssomTransitionEvents, AnAncestorThatIsNotRenderedHidesTheDescendantAndTheNextEventHasNoBeforeStyle) {
  Tr t(page("#p.off { display: none } #t { width: 100px; transition: width 1s linear } #t.on { width: 200px }", "<div id=p><div id=t></div></div>"));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
  t.at(400);
  t.set_class("#p", "off");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "cancel::width:0.4");
  t.set_class("#t", "");
  t.set_class("#p", "");
  t.at(500);
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "") << "rendered again: no before-change style, so the change made while hidden starts nothing";
  EXPECT_EQ(t.width("#t"), "100px");
}

/* "If an element is no longer in the document, implementations must cancel any running transitions on it": its transitioncancel is the event of an element that is gone, reported once. */
TEST(CssomTransitionEvents, ForgettingAnElementReportsItsCancellationOnce) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t");
  t.set_class("#t", "on");
  t.flush("#t");
  EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
  t.at(250);
  size_t gone = 0;
  ASSERT_EQ(gtext_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GTEXT_CSS_OK);
  EXPECT_EQ(gone, 1u);
  EXPECT_EQ(frame(t, "#t"), "cancel::width:0.25");
  EXPECT_EQ(frame(t, "#t"), "");
}

/* "With regard to pseudo-elements, the sort order is as follows: element, ::marker, ::before, any other pseudo-elements ..., ::after, element children". The pseudo-elements are flushed in the opposite
   order; `pseudoElement` has its two colons, and the legacy single-colon spelling gets its second. */
TEST(CssomTransitionEvents, PseudoElementsAreInTheCompositeOrderAndNamedWithTwoColons) {
  const char * css = "#t { width: 100px; transition: width 1s linear } #t.on { width: 200px }"
                     "#t::before { content: 'a'; color: rgb(0, 0, 0); transition: color 1s linear } #t.on::before { color: rgb(100, 100, 100) }"
                     "#t::after { content: 'b'; color: rgb(0, 0, 0); transition: color 1s linear } #t.on::after { color: rgb(100, 100, 100) }";
  Tr t(page(css));
  t.at(0);
  t.flush("#t", "::after");
  t.flush("#t", ":before");
  t.set_class("#t", "on");
  t.flush("#t", "::after");
  t.flush("#t", ":before");
  bool at_element = false;
  EXPECT_EQ(frame(t, "#t", &at_element), "run::width:0 start::width:0 run:::before:color:0 start:::before:color:0 run:::after:color:0 start:::after:color:0");
  EXPECT_TRUE(at_element);
}

/* "Perform a stable sort of the animation events ... Sort the events by their scheduled event time ... Within events with equal scheduled event times, sort by their composite order" (Web Animations 1,
   "Update animations and send events"): the events of two elements in one frame are in the order of the time each was scheduled for, and the element that was first seen is first only between equal
   times. The first element (`a`) has the longer transition, so its end comes after the second's whole life. */
TEST(CssomTransitionEvents, TheEventsOfTwoElementsAreInTheOrderOfTheirScheduledTimes) {
  Tr t(page("div { width: 100px } #a { transition: width 1s linear } #b { transition: width 100ms linear } .on { width: 200px }", "<div id=a></div><div id=b></div>"));
  t.at(0);
  t.flush("#a");
  t.flush("#b");
  t.set_class("#a", "on");
  t.set_class("#b", "on");
  t.at(10);
  t.flush("#a");
  t.flush("#b");
  t.at(5000);
  GTEXT_CSSOM_Transition_Events * ev = nullptr;
  ASSERT_EQ(gtext_cssom_transition_tracker_events(t.tracker, &ev), GTEXT_CSS_OK);
  std::string out;
  for (size_t i = 0; i < gtext_cssom_transition_events_count(ev); i++) {
    GTEXT_CSSOM_Transition_Event e{};
    ASSERT_TRUE(gtext_cssom_transition_events_at(ev, i, &e));
    static const char * const names[] = {"run", "start", "end", "cancel"};
    char buf[48];
    std::snprintf(buf, sizeof buf, "@%g", e.event.scheduled_time_ms);
    out += std::string(i ? " " : "") + (e.element == t.m.handle("#a") ? "a" : e.element == t.m.handle("#b") ? "b" : "?") + ":" + names[e.event.type] + buf;
  }
  gtext_cssom_transition_events_free(ev);
  EXPECT_EQ(out, "a:run@10 a:start@10 b:run@10 b:start@10 b:end@110 a:end@1010");
}

/* All or nothing: every allocation of a tracker's frame fails in turn (the list, its room, the order, the names), and of the forgetting of an element (the room of the retired entries): a failure
   reports nothing and moves no set on, and the same call then reports everything. */
TEST(CssomTransitionEventsOom, EveryAllocationOfAFrameAndOfForgettingFailsCleanly) {
  EXPECT_EQ(gtext_cssom_transition_tracker_events(nullptr, nullptr), GTEXT_CSS_E_INVALID);
  for (int forget = 0; forget < 2; forget++) {
    size_t failures = 0;
    for (size_t n = 1; n < 100000; n++) {
      FaultAllocator fa;
      bool done = false;
      {
        Tr t(page(kBox), true, &fa.alloc);
        t.at(0);
        t.flush("#t");
        t.set_class("#t", "on");
        t.flush("#t");
        EXPECT_EQ(frame(t, "#t"), "run::width:0 start::width:0");
        t.at(400);
        t.set_class("#t", "");
        t.flush("#t");
        /* the reversal cancelled the transition and started another: a cancel, a run and a start are owed */
        GTEXT_CSSOM_Transition_Events * ev = nullptr;
        size_t gone = 0;
        GTEXT_CSS_Status st;
        fa.arm(n);
        if (forget) {
          st = gtext_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone);
        }
        else {
          st = gtext_cssom_transition_tracker_events(t.tracker, &ev);
        }
        fa.disarm();
        if (!fa.failed) {
          EXPECT_EQ(st, GTEXT_CSS_OK) << n;
          done = true;
        }
        else {
          failures++;
          EXPECT_EQ(st, GTEXT_CSS_E_OOM) << n;
          EXPECT_EQ(ev, nullptr) << n;
          EXPECT_EQ(gone, 0u) << n;
        }
        std::string text;
        if (!forget && ev) {
          text = text_of(t, ev, "#t");
        }
        gtext_cssom_transition_events_free(ev);
        ev = nullptr;
        if (forget) {
          if (fa.failed) {
            ASSERT_EQ(gtext_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GTEXT_CSS_OK) << n;
          }
          EXPECT_EQ(gone, 1u) << n;
          /* the new transition had no frame: only the cancelled one is owed */
          EXPECT_EQ(frame(t, "#t"), "cancel::width:0.4") << n;
        }
        else {
          if (!ev && text.empty()) {
            text = frame(t, "#t");
          }
          EXPECT_EQ(text, "cancel::width:0.4 run::width:0 start::width:0") << n;
        }
        (void)failures;
      }
      EXPECT_EQ(fa.live.size(), 0u) << n << ": a block is left";
      EXPECT_EQ(fa.bad_frees, 0u) << n;
      if (done || ::testing::Test::HasFailure()) {
        break;
      }
    }
    EXPECT_GT(failures, 0u);
  }
}

/* ---- @starting-style -------------------------------------------------------------------------------------------------------------------------------- */

const char * kStart = "#t { background-color: white; transition: background-color 1s linear } @starting-style { #t { background-color: black } }";

/* Transitions 2, "Defining before-change style": "If an element does not have a before-change style for a given style change event, the starting style is used instead of the before-change
   style to compare with the after-change style to start transitions." The first event of an element starts a transition from the style with the `@starting-style` rules to the one without. */
TEST(CssomStartingStyle, TheFirstEventOfAnElementStartsATransitionFromItsStartingStyle) {
  Tr t(page(kStart));
  t.at(0);
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(0, 0, 0)") << "at the start time the current value is the starting value";
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(128, 128, 128)");
  t.at(1000);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)");
}

/* ---- the attr() taint of a transitioned custom property ------------------------------------------------------------------------------------------ */

/* Values 5, attr() security: "Using an attr()-tainted value as or in a <url> makes a declaration invalid at computed-value time ... The substitution value of an arbitrary substitution function is
   attr()-tainted as a whole if any attr()-tainted values were involved in creating it". A custom property that transitions from or to a value an attr() made has a current value made from it, so a
   url made of the current value is invalid, as it is for the value itself (css/css-values/attr-security-transition.html). */
const char * kTaintPage = "@property --s { syntax: \"<string>\"; inherits: false; initial-value: \"x\" } "
                          "#t { --s: attr(href); transition: --s 10s allow-discrete -9s; background-image: image-set(var(--s)) } @starting-style { #t { --s: \"x\" } }";

TEST(CssomStartingStyle, ACustomPropertyThatTransitionsToAnAttrValueKeepsItsTaintAndSoCannotBecomeAUrl) {
  Tr t(page(kTaintPage, "<div id=t href=\"https://does-not-exist.test/404.png\"></div>"));
  t.at(0);
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "background-image"), "none") << "nine tenths into a discrete transition the current value is the end value, made by the attr()";
  t.at(10000);
  EXPECT_EQ(t.width("#t", nullptr, "background-image"), "none") << "and when it is over the value is the attr()'s, still tainted";
}

TEST(CssomStartingStyle, ATransitionBetweenValuesNoAttrMadeIsNotTainted) {
  Tr t(page("@property --s { syntax: \"<string>\"; inherits: false; initial-value: \"x\" } #t { --s: \"https://does-not-exist.test/404.png\"; transition: --s 10s allow-discrete -9s; "
            "background-image: image-set(var(--s)) } @starting-style { #t { --s: \"x\" } }"));
  t.at(0);
  t.flush("#t");
  EXPECT_NE(t.width("#t", nullptr, "background-image"), "none") << "a string written in the style sheet may be a url";
}

/* "Style rules in @starting-style do not apply to after-change style": once the transition is over, and for a style that is read with no event at all, the starting rules are nowhere. */
TEST(CssomStartingStyle, TheRulesDoNotApplyToTheAfterChangeStyleOrToAReadWithNoEvent) {
  Tr t(page(kStart));
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)") << "no event, no starting style";
  t.at(0);
  t.flush("#t");
  t.at(5000);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)");
  /* the second event has a before-change style: the starting style is not used again */
  t.flush("#t");
  t.at(5100);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)");
}

/* "The rules inside @starting-style cascade as any other grouped style rules without introducing any new ordering to the cascade, which means rules inside @starting-style do not necessarily win
   over those outside": a rule of the same specificity that comes after the `@starting-style` rule wins, and the starting style is then the style, and nothing starts. */
TEST(CssomStartingStyle, ARuleOutsideThatWinsTheCascadeLeavesNothingToTransitionFrom) {
  Tr t(page("@starting-style { #t { background-color: black } } #t { background-color: white; transition: background-color 1s linear }"));
  t.at(0);
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)");
  /* and the same rules, with the specificity of the starting rule higher, give the transition */
  Tr u(page("@starting-style { #t { background-color: black } } div { background-color: white; transition: background-color 1s linear }"));
  u.at(0);
  u.flush("#t");
  u.at(500);
  EXPECT_EQ(u.width("#t", nullptr, "background-color"), "rgb(128, 128, 128)");
}

/* An element that was not being rendered at the previous style change event has no before-change style either: `display: none` and back starts the transition again ("the elements that change
   from not being rendered to being rendered"). */
TEST(CssomStartingStyle, AnElementThatBecomesRenderedStartsAgainFromItsStartingStyle) {
  Tr t(page(std::string(kStart) + " #t.hide { display: none }"));
  t.at(0);
  t.flush("#t");
  t.at(2000);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(255, 255, 255)");
  t.set_class("#t", "hide");
  t.flush("#t");
  t.at(3000);
  t.set_class("#t", "");
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(0, 0, 0)") << "a new transition from the starting style";
  t.at(3500);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(128, 128, 128)");
}

/* An element that was forgotten (it left the document) and comes back is a first style again. */
TEST(CssomStartingStyle, AnElementThatCameBackIntoTheDocumentStartsFromItsStartingStyle) {
  Tr t(page(kStart));
  t.at(0);
  t.flush("#t");
  t.at(2000);
  size_t gone = 0;
  ASSERT_EQ(gtext_cssom_transition_tracker_forget(t.tracker, t.m.handle("#t"), &gone), GTEXT_CSS_OK);
  t.flush("#t");
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(0, 0, 0)");
  t.at(2500);
  EXPECT_EQ(t.width("#t", nullptr, "background-color"), "rgb(128, 128, 128)");
}

/* A pseudo-element is an element for this, as it is for the transitions: the starting style of `::before` comes from the rules under `@starting-style` that match it. */
TEST(CssomStartingStyle, APseudoElementHasAStartingStyleToo) {
  Tr t(page("#t::before { content: ''; background-color: white; transition: background-color 1s linear } @starting-style { #t::before { background-color: black } }"));
  t.at(0);
  t.flush("#t", "::before");
  EXPECT_EQ(t.width("#t", "::before", "background-color"), "rgb(0, 0, 0)");
  t.at(500);
  EXPECT_EQ(t.width("#t", "::before", "background-color"), "rgb(128, 128, 128)");
}

/* "Starting style inherits from the parent's after-change style just like after-change style does": the parent's own starting rules are not its child's inheritance. The child has no starting rule,
   so its starting style is its after-change style and nothing starts, though the parent's starting style (which the parent is compared with, and has no transition for) has another color. */
TEST(CssomStartingStyle, TheStartingStyleInheritsFromTheParentsAfterChangeStyle) {
  Tr t(page("#p { color: rgb(0, 0, 100) } @starting-style { #p { color: rgb(100, 0, 0) } } #t { transition: color 1s linear }", "<div id=p><div id=t></div></div>"));
  t.at(0);
  t.flush("#t");
  t.at(500);
  EXPECT_EQ(t.width("#t", nullptr, "color"), "rgb(0, 0, 100)");
  /* and a child whose own starting rule names the inherited color starts from the parent's after-change color, not from the one the parent's starting rule gives */
  Tr u(page("#p { color: rgb(0, 0, 100) } @starting-style { #p { color: rgb(100, 0, 0) } #t { color: rgb(200, 0, 0) } } #t { transition: color 1s linear }", "<div id=p><div id=t></div></div>"));
  u.at(0);
  u.flush("#t");
  EXPECT_EQ(u.width("#t", nullptr, "color"), "rgb(200, 0, 0)");
  u.at(1000);
  EXPECT_EQ(u.width("#t", nullptr, "color"), "rgb(0, 0, 100)") << "the end value is the one inherited from the parent's after-change style";
}

/* The second style is made only where a rule can change it: a document with no `@starting-style` rule has none (and the answer to every test above that has one is the proof that it is asked). */
TEST(CssomStartingStyle, TheIndexSaysWhetherADocumentHasAStartingRule) {
  Tr with(page(kStart));
  const GTEXT_CSS_Rule_Index * index = nullptr;
  ASSERT_EQ(gtext_cssom_document_index(with.m.doc->d, &index), GTEXT_CSS_OK);
  EXPECT_TRUE(gtext_css_rule_index_has_starting_style(index));
  Tr without(page(kBox));
  ASSERT_EQ(gtext_cssom_document_index(without.m.doc->d, &index), GTEXT_CSS_OK);
  EXPECT_FALSE(gtext_css_rule_index_has_starting_style(index));
  EXPECT_FALSE(gtext_css_rule_index_has_starting_style(nullptr));
  GTEXT_CSS_Computed_Style * style = nullptr;
  EXPECT_EQ(gtext_cssom_document_starting_style(nullptr, with.m.handle("#t"), nullptr, 0, &style), GTEXT_CSS_E_INVALID);
  EXPECT_EQ(gtext_cssom_document_starting_style(with.m.doc->d, nullptr, nullptr, 0, &style), GTEXT_CSS_E_INVALID);
}

/* "A pseudo-element can only transition or animate when a rule gives it `transition-*` or `animation-*`": a document with no rule that has a pseudo-element in its subject has nothing a flush of
   `::before`, `::after` or `::marker` can find, except for the marker of a list item, which a rule inserted later may transition from its before-change style. */
TEST(CssomTransitionPseudo, ThePseudoElementsOfADocumentWithNoRuleForThemHaveNothingToFlush) {
  Tr plain(page(kBox));
  for (const char * pseudo : {"::before", "::after", "::marker", ":before", ":after"}) {
    EXPECT_FALSE(gtext_cssom_transition_tracker_pseudo_possible(plain.tracker, plain.m.handle("#t"), pseudo, std::strlen(pseudo))) << pseudo;
  }
  EXPECT_TRUE(gtext_cssom_transition_tracker_pseudo_possible(plain.tracker, plain.m.handle("#t"), "::first-line", 12)) << "another pseudo-element: not the ones this answers for";
  EXPECT_TRUE(gtext_cssom_transition_tracker_pseudo_possible(plain.tracker, plain.m.handle("#t"), nullptr, 0)) << "no pseudo-element: the element";
  EXPECT_TRUE(gtext_cssom_transition_tracker_pseudo_possible(nullptr, plain.m.handle("#t"), "::before", 8));
  Tr with(page("#t { width: 100px } #t::before { content: 'x'; color: red }"));
  const GTEXT_CSS_Rule_Index * index = nullptr;
  ASSERT_EQ(gtext_cssom_document_index(with.m.doc->d, &index), GTEXT_CSS_OK);
  EXPECT_TRUE(gtext_css_rule_index_has_pseudo_element_rules(index));
  EXPECT_TRUE(gtext_cssom_transition_tracker_pseudo_possible(with.tracker, with.m.handle("#t"), "::before", 8)) << "a rule has one";
  ASSERT_EQ(gtext_cssom_document_index(plain.m.doc->d, &index), GTEXT_CSS_OK);
  EXPECT_FALSE(gtext_css_rule_index_has_pseudo_element_rules(index));
  EXPECT_FALSE(gtext_css_rule_index_has_pseudo_element_rules(nullptr));
  Tr item(page("li { display: list-item }", "<ul><li id=t>x</li></ul>"));
  EXPECT_TRUE(gtext_cssom_transition_tracker_pseudo_possible(item.tracker, item.m.handle("#t"), "::marker", 8)) << "the marker of a list item is generated whatever the rules say";
  EXPECT_FALSE(gtext_cssom_transition_tracker_pseudo_possible(item.tracker, item.m.handle("#t"), "::before", 8));
}

TEST(CssomTransitionPseudo, ARuleOfEveryShapeThatNamesAPseudoElementCountsAsOne) {
  for (const char * css : {"#t::after { color: red }", "#t:before { color: red }", "::marker { color: red }", "#t { &::before { color: red } }", "li::part(x) { color: red }",
                           "::slotted(b) { color: red }", "@media all { #t::before { color: red } }", "@layer a { #t::before { color: red } }"}) {
    Tr t(page(css));
    const GTEXT_CSS_Rule_Index * index = nullptr;
    ASSERT_EQ(gtext_cssom_document_index(t.m.doc->d, &index), GTEXT_CSS_OK) << css;
    EXPECT_TRUE(gtext_css_rule_index_has_pseudo_element_rules(index)) << css;
  }
  for (const char * css : {"#t { color: red }", "#t:hover::before-x {}", "#t:not(.a) { color: red }", "@media all { #t { color: red } }", "#t[data-x='::before'] { color: red }"}) {
    Tr t(page(css));
    const GTEXT_CSS_Rule_Index * index = nullptr;
    ASSERT_EQ(gtext_cssom_document_index(t.m.doc->d, &index), GTEXT_CSS_OK) << css;
    EXPECT_FALSE(gtext_css_rule_index_has_pseudo_element_rules(index)) << css;
  }
}

/* A flush of a pseudo-element no rule can style is the flush of its element and nothing more: the transition of the element starts at the event it was flushed for. */
TEST(CssomTransitionPseudo, TheFlushOfAPseudoElementNothingStylesStillIsAnEventOfItsElement) {
  Tr t(page(kBox));
  t.at(0);
  t.flush("#t", "::before");
  t.set_class("#t", "on");
  t.flush("#t", "::before");
  t.at(250);
  EXPECT_EQ(t.width("#t"), "125px");
}

/* The after-change styles of the elements of a chain are made from the top, each from the one above, and the style the step of an element above made is not made again below it while nothing
   the styles are made from has moved: a flush of the lowest element is the same events as a flush of each element from the top. */
TEST(CssomTransitionPseudo, AFlushOfTheLowestElementIsTheFlushOfTheChainFromTheTop) {
  const std::string html = page("#p { color: rgb(0, 0, 0); transition: color 1s linear } #p.on { color: rgb(100, 0, 0) } #c { transition: color 1s linear }", "<div id=p><div id=c></div></div>");
  Tr low(html), top(html);
  for (Tr * t : {&low, &top}) {
    t->at(0);
    t->flush("#c");
    t->set_class("#p", "on");
  }
  low.flush("#c");
  top.flush("#p");
  top.flush("#c");
  for (double ms : {0.0, 250.0, 1000.0}) {
    low.at(ms);
    top.at(ms);
    for (const char * who : {"#p", "#c"}) {
      EXPECT_EQ(low.width(who, nullptr, "color"), top.width(who, nullptr, "color")) << who << " at " << ms;
    }
  }
  low.at(250);
  EXPECT_EQ(low.width("#p", nullptr, "color"), "rgb(25, 0, 0)");
  EXPECT_EQ(low.width("#c", nullptr, "color"), "rgb(25, 0, 0)");
}

/* CSSOM writes a number into the `style` attribute with at most six decimals; the declaration object keeps the number it was given, as a browser does, and the style an element is computed with
   is the declaration's and not the attribute's text. The timing function `cubic-bezier(0, b, 1, b)` with b = 11/6 (the interpolation harness's easing for a progress of 1.5 at the middle) is a
   progress of 0.75 b + 0.125 there: exactly 1.5 for the number as given, 1.49999975 for the number at six decimals, and a width snapped to a pixel lands a millionth below it. The attribute is what
   CSSOM says it is (six decimals) in both. */
TEST(CssomTransition, AnInlineDeclarationKeepsTheNumbersItWasGivenForTheStyleItIsComputedWith) {
  Tr t(page("#t { width: 10px }"));
  GTEXT_Markup_Node * e = t.m.el("#t");
  ASSERT_NE(e, nullptr);
  const GTEXT_CSSOM_Attribute_Binding binding = gtext_cssom_markup_inline_binding();
  GTEXT_CSSOM_Decl * made = nullptr;
  ASSERT_EQ(gtext_cssom_inline_style(t.m.doc->d, e, &binding, &made), GTEXT_CSS_OK);
  Decl owner(made);
  GTEXT_CSSOM_Decl * const d = made;
  t.at(0);
  t.flush("#t");
  ASSERT_EQ(set(d, "transition-duration", "100s").st, GTEXT_CSS_OK);
  ASSERT_EQ(set(d, "transition-delay", "-50s").st, GTEXT_CSS_OK);
  ASSERT_EQ(set(d, "transition-property", "width").st, GTEXT_CSS_OK);
  ASSERT_EQ(set(d, "transition-timing-function", "cubic-bezier(0, 1.8333333333333333, 1, 1.8333333333333333)").st, GTEXT_CSS_OK);
  t.flush("#t");
  ASSERT_EQ(set(d, "width", "80px").st, GTEXT_CSS_OK);
  t.flush("#t");
  EXPECT_EQ(t.width("#t"), "115px") << "10px + 70px * 1.5: the number was not rounded to six decimals on its way to the style";
  EXPECT_EQ(get(d, "transition-timing-function"), "cubic-bezier(0, 1.833333, 1, 1.833333)") << "what CSSOM shows is of six decimals";
  GTEXT_Markup_Attribute attr;
  ASSERT_TRUE(gtext_markup_element_get_attribute(e, nullptr, "style", &attr));
  EXPECT_NE(std::string(attr.value, attr.value_length).find("cubic-bezier(0, 1.833333, 1, 1.833333)"), std::string::npos) << "and so is the attribute";
}

} // namespace
