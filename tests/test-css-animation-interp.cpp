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
 * The combination of two computed values by their type (src/css/css_anim_interp.c), against Web Animations 1 ("Combining effects") and CSS Values 4 ("Combining values:
 * interpolation, addition, and accumulation").
 */

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "../src/css/css_anim_internal.h"
#include "css_compute_test_support.h"
#include "markup_test_support.h"

using namespace cmp;

namespace {

/// The computed value of a property declared `value`, kept with its style.
struct Computed {
  Context ctx{R()};
  Block block;
  Style style;
  const GTEXT_CSS_Value * root = nullptr;
  Computed(const std::string & property, const std::string & value) : block(R(), property + ": " + value) {
    style.compute(ctx, &block);
    root = gtext_css_computed_root(style.s, find(R(), property));
  }
  Computed(const Computed &) = delete;
  Computed & operator=(const Computed &) = delete;
};

std::string mix(const std::string & property, const std::string & a, const std::string & b, double p, css_blend_op op = CSS_BLEND_LERP, bool * discrete = nullptr) {
  Computed x(property, a), y(property, b);
  EXPECT_NE(x.root, nullptr) << a;
  EXPECT_NE(y.root, nullptr) << b;
  char * text = nullptr;
  size_t n = 0;
  const GTEXT_CSS_Status st = css_interp_text(nullptr, op, x.root, y.root, p, nullptr, &text, &n, discrete);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + gtext_css_status_string(st) + ">";
  }
  std::string out(text, n);
  gtext_css_serialize_buffer_free(nullptr, text);
  return out;
}

/* Web Animations 1: interpolation "returns V_start at p = 0 and V_end at p = 1" for every type; between, a length is a number of its unit. */
TEST(CssAnimationInterp, ALengthIsInterpolatedAsANumber) {
  EXPECT_EQ(mix("width", "0px", "100px", 0.0), "0px");
  EXPECT_EQ(mix("width", "0px", "100px", 0.25), "25px");
  EXPECT_EQ(mix("width", "10px", "20px", 1.0), "20px");
  EXPECT_EQ(mix("width", "10px", "30px", 1.5), "40px") << "an easing may overshoot";
  EXPECT_EQ(mix("width", "10px", "30px", -0.5), "0px");
}

/* Values 4: an integer is interpolated as a real number and "rounded to the closest integer, ties toward positive infinity". */
TEST(CssAnimationInterp, AnIntegerIsRounded) {
  EXPECT_EQ(mix("z-index", "1", "4", 0.5), "3");
  EXPECT_EQ(mix("z-index", "1", "4", 0.4), "2");
  EXPECT_EQ(mix("z-index", "-3", "-2", 0.5), "-2");
  EXPECT_EQ(mix("opacity", "0", "1", 0.25), "0.25");
}

TEST(CssAnimationInterp, APercentageAndAnAngleAreNumbers) {
  EXPECT_EQ(mix("font-stretch", "50%", "200%", 0.5), "125%");
  EXPECT_EQ(mix("font-style", "oblique 10deg", "oblique 30deg", 0.5), "oblique 20deg");
}

/* Values 4: "calc() ... a length and a percentage": the interpolation of two values of different kinds is a calculation. */
TEST(CssAnimationInterp, ALengthAndAPercentageMakeACalculation) {
  EXPECT_EQ(mix("margin-left", "10px", "50%", 0.5), "calc((10px) * 0.5 + (50%) * 0.5)");
  EXPECT_EQ(mix("margin-left", "calc(10% + 4px)", "20px", 0.5), "calc((calc(10% + 4px)) * 0.5 + (20px) * 0.5)");
}

/* A length and a percentage are a calculation at the ends too, the percentage staying where its share is nothing and the length going where its share is (the pinned border-radius and calc
   interpolation pages, which both engines pass: `calc(10px + 0%)` at the start of `10px` to `100%`, `100%` at its end, `calc(0% + 100px)` at the end of `0%` to `100px`, `0%` at its start); two
   lengths, and two percentages, are the value itself at the ends. */
TEST(CssAnimationInterp, ALengthAndAPercentageAreACalculationAtTheEndsToo) {
  EXPECT_EQ(mix("margin-left", "10px", "100%", 0.0), "calc((10px) * 1 + (100%) * 0)");
  EXPECT_EQ(mix("margin-left", "10px", "100%", 1.0), "calc((100%) * 1)") << "the length that is nothing is not in it";
  EXPECT_EQ(mix("margin-left", "0%", "100px", 0.0), "calc((0%) * 1)");
  EXPECT_EQ(mix("margin-left", "0%", "100px", 1.0), "calc((0%) * 0 + (100px) * 1)");
  EXPECT_EQ(mix("margin-left", "10px", "20px", 0.0), "10px");
  EXPECT_EQ(mix("margin-left", "10%", "20%", 1.0), "20%");
  EXPECT_EQ(mix("margin-left", "0px", "50%", 0.5), "calc((50%) * 0.5)") << "a length of nothing at any progress is not in the calculation";
}

std::string mix_pair(const std::string & property, const std::string & a, const std::string & b, double p) {
  Computed x(property, a), y(property, b);
  EXPECT_NE(x.root, nullptr) << a;
  EXPECT_NE(y.root, nullptr) << b;
  char * text = nullptr;
  size_t n = 0;
  const GTEXT_CSS_Status st = css_interp_pair(nullptr, CSS_BLEND_LERP, x.root, y.root, p, nullptr, &text, &n, nullptr);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + gtext_css_status_string(st) + ">";
  }
  std::string out(text, n);
  gtext_css_serialize_buffer_free(nullptr, text);
  return out;
}

/* Backgrounds 3, `border-top-left-radius`: "computed value: a pair of computed <length-percentage> values". A value written with one member is the pair of it twice, so `20px` and `10px 30px`
   are combined member by member (both engines, and the pinned border-radius-interpolation page), in either order; two single values and two pairs are what they were. */
TEST(CssAnimationInterp, ASingleMemberAndAPairAreCombinedAsPairs) {
  EXPECT_EQ(mix_pair("border-top-left-radius", "20px", "10px 30px", 0.3), "17px 23px");
  EXPECT_EQ(mix_pair("border-top-left-radius", "10px 30px", "20px", 0.3), "13px 27px");
  EXPECT_EQ(mix_pair("border-top-left-radius", "20px", "10px 30px", -2.0), "40px 0px");
  EXPECT_EQ(mix_pair("border-top-left-radius", "20px", "10px 30px", 0.0), "20px 20px") << "the first value as it is, as the pair it is (the computed layer writes a pair of one value as that value)";
  EXPECT_EQ(mix_pair("border-top-left-radius", "20px", "40px", 0.5), "30px");
  EXPECT_EQ(mix_pair("border-top-left-radius", "20px 10px", "40px 30px", 0.5), "30px 20px");
  EXPECT_EQ(mix_pair("border-top-left-radius", "20px", "10px 30%", 0.5), "15px calc((20px) * 0.5 + (30%) * 0.5)") << "the member that is a percentage";
}

/* Color 4, "Interpolating colors": legacy sRGB colors are interpolated premultiplied. */
TEST(CssAnimationInterp, ALegacyColorIsInterpolatedInSrgbPremultiplied) {
  EXPECT_EQ(mix("color", "rgb(0, 100, 200)", "rgb(100, 200, 0)", 0.5), "rgb(50 150 100)");
  EXPECT_EQ(mix("color", "rgba(0, 0, 0, 0)", "rgb(100, 200, 0)", 0.5), "rgb(100 200 0 / 0.5)");
  EXPECT_EQ(mix("color", "red", "blue", 0.0), "rgb(255, 0, 0)") << "p = 0 is the first value as it is";
}

/* A pair of lists of one shape is combined item by item; a pair that differs in a keyword is discrete. */
/* Color 4: the precision of an sRGB component "must at least be sufficient to round-trip eight bit values" and a component that is rounded is "rounded towards +infinity, not truncated". Both
   browsers (and css/css-transitions/all-interpolates-same-as-explicit-property.html) write the middle of black and white as 128 and not 127.5 (GTEXT_CSS_READING_ANIMATED_SRGB_ROUNDED). */
TEST(CssAnimationInterp, AnInterpolatedLegacyColorIsRoundedToEightBitChannels) {
  EXPECT_EQ(mix("color", "black", "white", 0.5), "rgb(128 128 128)") << "127.5 goes up";
  EXPECT_EQ(mix("color", "rgb(0, 0, 0)", "rgb(255, 255, 255)", 0.25), "rgb(64 64 64)") << "63.75";
  EXPECT_EQ(mix("color", "rgb(0, 0, 0)", "rgb(255, 255, 255)", 0.2), "rgb(51 51 51)") << "51 exactly";
  EXPECT_EQ(mix("color", "rgb(10, 20, 30)", "rgb(11, 22, 31)", 0.4), "rgb(10 21 30)") << "10.4 down, 20.8 up, 30.4 down";
  /* the endpoints and a premultiplied pair keep their meaning: only the channel is rounded, and never past the 8-bit range */
  EXPECT_EQ(mix("color", "rgba(0, 0, 0, 0)", "rgb(101, 201, 1)", 0.5), "rgb(101 201 1 / 0.5)");
  EXPECT_EQ(mix("color", "rgb(250, 250, 250)", "rgb(255, 255, 255)", 1.5), "rgb(255 255 255)");
}

TEST(CssAnimationInterp, AListIsCombinedByItem) {
  EXPECT_EQ(mix("text-shadow", "rgb(0, 200, 0) 1px 2px 3px", "rgb(100, 0, 200) 3px 2px 1px", 0.5), "rgb(50 100 100) 2px 2px 2px 0px") << "(the computed value of a shadow has the four lengths of the pin's prose)";
  bool discrete = false;
  EXPECT_EQ(mix("font-variation-settings", "\"wght\" 100", "\"wdth\" 200", 0.7, CSS_BLEND_LERP, &discrete), "\"wdth\" 200");
  EXPECT_TRUE(discrete);
  discrete = true;
  EXPECT_EQ(mix("font-variation-settings", "\"wght\" 100", "\"wght\" 300", 0.5, CSS_BLEND_LERP, &discrete), "\"wght\" 200");
  EXPECT_FALSE(discrete);
}

/* Web Animations 1: "discrete ... V_start for p < 0.5, V_end for p >= 0.5". */
TEST(CssAnimationInterp, ADiscreteTypeFlipsAtTheMiddle) {
  bool discrete = false;
  EXPECT_EQ(mix("float", "left", "right", 0.499, CSS_BLEND_LERP, &discrete), "left");
  EXPECT_TRUE(discrete);
  EXPECT_EQ(mix("float", "left", "right", 0.5), "right");
  EXPECT_EQ(mix("width", "10px", "auto", 0.2), "10px") << "a length and a keyword are not of one type";
  EXPECT_EQ(mix("width", "10px", "auto", 0.8), "auto");
}

/* Web Animations 1: addition and accumulation of lengths are the sum, the operands in the order underlying value then effect value. */
TEST(CssAnimationInterp, AdditionAndAccumulationAreTheSumAndAnIncompatibleTypeIsReplaced) {
  EXPECT_EQ(mix("width", "10px", "30px", 0.0, CSS_BLEND_ADD), "40px");
  EXPECT_EQ(mix("width", "10px", "30px", 0.0, CSS_BLEND_ACCUMULATE), "40px");
  EXPECT_EQ(mix("float", "left", "right", 0.0, CSS_BLEND_ADD), "right");
  EXPECT_EQ(mix("margin-left", "10px", "30%", 0.0, CSS_BLEND_ADD), "calc((10px) * 1 + (30%) * 1)");
}

/* Values 4, "Combination of <ratio>": over the logarithm of the ratio, back as the result over 1; a degenerate ratio (a term of zero) cannot be interpolated, and ratios cannot be added. */
TEST(CssAnimationInterp, ARatioIsInterpolatedOverItsLogarithm) {
  EXPECT_EQ(mix("aspect-ratio", "auto 1 / 2", "auto 2 / 1", 0.5), "auto 1 / 1");
  EXPECT_EQ(mix("aspect-ratio", "1 / 4", "4 / 1", 0.5), "1 / 1");
  const std::string r = mix("aspect-ratio", "5 / 1", "3 / 2", 0.5);
  EXPECT_NEAR(std::stod(r), 2.7386127875258306, 1e-6) << "Values 4's own example: about 2.73 / 1";
  EXPECT_EQ(r.substr(r.size() - 4), " / 1");
  EXPECT_EQ(mix("aspect-ratio", "5 / 1", "300 / 200", 0.5), r) << "scale independent";
  bool discrete = false;
  EXPECT_EQ(mix("aspect-ratio", "0 / 1", "2 / 1", 0.25, CSS_BLEND_LERP, &discrete), "0 / 1");
  EXPECT_TRUE(discrete);
  discrete = false;
  EXPECT_EQ(mix("aspect-ratio", "2 / 1", "1 / 0", 0.75, CSS_BLEND_LERP, &discrete), "1 / 0");
  EXPECT_TRUE(discrete);
  discrete = false;
  EXPECT_EQ(mix("aspect-ratio", "auto 0 / 0", "auto 2 / 1", 0.25, CSS_BLEND_LERP, &discrete), "auto 0 / 0");
  EXPECT_TRUE(discrete);
  EXPECT_EQ(mix("aspect-ratio", "1 / 2", "3 / 1", 0.0, CSS_BLEND_ADD), "3 / 1") << "ratios are not added: the effect value replaces";
  EXPECT_EQ(mix("aspect-ratio", "auto 1 / 2", "auto 2 / 1", 0.0, CSS_BLEND_ACCUMULATE), "auto 2 / 1");
}

/* ---- transform lists (CSS Transforms 1 and 2, "Interpolation of Transforms"; the expected texts are what both browsers answer through commitStyles() for the pinned pages) ---- */

std::string tf(const std::string & a, const std::string & b, double p, css_blend_op op = CSS_BLEND_LERP, bool * discrete = nullptr) {
  return mix("transform", a, b, p, op, discrete);
}

/// The numbers of a text, for a result that is a recomposed matrix and carries the noise of the floating point.
std::vector<double> numbers(const std::string & text) {
  std::vector<double> out;
  size_t i = text.find('(');
  while (i != std::string::npos && i < text.size()) {
    if ((text[i] >= '0' && text[i] <= '9') || ((text[i] == '-' || text[i] == '.') && i + 1 < text.size() && ((text[i + 1] >= '0' && text[i + 1] <= '9') || text[i + 1] == '.'))) {
      size_t used = 0;
      out.push_back(std::stod(text.substr(i), &used));
      i += used;
    }
    else {
      i++;
    }
  }
  return out;
}

void nearly(const std::string & text, const std::string & name, std::initializer_list<double> want) {
  EXPECT_EQ(text.compare(0, name.size() + 1, name + "("), 0) << text;
  const std::vector<double> got = numbers(text);
  ASSERT_EQ(got.size(), want.size()) << text;
  size_t i = 0;
  for (double w : want) {
    EXPECT_NEAR(got[i], w, 1e-5 * std::max(1.0, std::fabs(w))) << text << " component " << i;
    i++;
  }
}

/* Transforms 1: functions of one name are combined number by number and keep the name. */
TEST(CssAnimationInterpTransform, FunctionsOfOneNameKeepTheirName) {
  EXPECT_EQ(tf("translateX(0px)", "translateX(50px)", 0.5), "translateX(25px)");
  EXPECT_EQ(tf("translateX(0%)", "translateX(50%)", 0.5), "translateX(25%)");
  EXPECT_EQ(tf("translateZ(-50px)", "translateZ(50px)", 0.5), "translateZ(0px)");
  EXPECT_EQ(tf("rotate(30deg)", "rotate(90deg)", 0.5), "rotate(60deg)");
  EXPECT_EQ(tf("rotateX(0deg)", "rotateX(90deg)", 0.5), "rotateX(45deg)");
  EXPECT_EQ(tf("scaleY(1)", "scaleY(2)", 0.5), "scaleY(1.5)");
  EXPECT_EQ(tf("skewX(0deg)", "skewX(60deg)", 0.5), "skewX(30deg)");
  EXPECT_EQ(tf("scale3d(1, 2, 3)", "scale3d(4, 5, 6)", 0.5), "scale3d(2.5, 3.5, 4.5)");
  EXPECT_EQ(tf("translate3d(0, 0, -50px)", "translate3d(10px, 0, 50px)", 0.5), "translate3d(5px, 0px, 0px)");
  EXPECT_EQ(tf("translate(10px, 5%)", "translate(30%, 5px)", 0.5), "translate(calc((10px) * 0.5 + (30%) * 0.5), calc((5%) * 0.5 + (5px) * 0.5))") << "a length and a percentage become a calculation (which the computed layer simplifies)";
}

/* Transforms 1: "omitting components when possible without changing the meaning" (translate(75px) for a y of zero, scale(1.5) for equal factors). */
TEST(CssAnimationInterpTransform, ComponentsThatCanBeOmittedAre) {
  EXPECT_EQ(tf("translate(50px, 0px)", "translate(100px, 0px)", 0.5), "translate(75px)");
  EXPECT_EQ(tf("translate(50px, -50px)", "translate(100px, 50px)", 0.5), "translate(75px)");
  EXPECT_EQ(tf("translate(0%, 50%)", "translate(50%, 100%)", 0.5), "translate(25%, 75%)");
  EXPECT_EQ(tf("scale(1, 1)", "scale(1, 1)", 0.5), "scale(1)");
  EXPECT_EQ(tf("scale(1, 3)", "scale(2)", 0.5), "scale(1.5, 2.5)");
  EXPECT_EQ(tf("skew(30deg, 0deg)", "skew(60deg, 0deg)", 0.5), "skew(45deg)");
  EXPECT_EQ(tf("skew(45deg, 0deg)", "skew(0deg, 45deg)", 0.5), "skew(22.5deg, 22.5deg)");
}

/* Transforms 1: "Two different types of transform functions that share the same primitive ... get converted to the common primitive first": in the plane translate() and scale(). */
TEST(CssAnimationInterpTransform, FunctionsOfOnePlanePrimitiveAreCombinedAsThePrimitive) {
  EXPECT_EQ(tf("translateY(0%)", "translateX(50%)", 0.5), "translate(25%)");
  EXPECT_EQ(tf("translateX(50px)", "translateY(50px)", 0.5), "translate(25px, 25px)");
  EXPECT_EQ(tf("translate(50%)", "translate(100%, 50%)", 0.5), "translate(75%, 25%)") << "one argument against two";
  EXPECT_EQ(tf("translateY(10px)", "translate(10px, 10px)", 0.5), "translate(5px, 10px)");
  EXPECT_EQ(tf("scaleX(2)", "scaleY(2)", 0.5), "scale(1.5)");
  EXPECT_EQ(tf("scaleX(2)", "scaleY(3)", 0.5), "scale(1.5, 2)");
  EXPECT_EQ(tf("scaleX(2)", "scale(1, 3)", 0.5), "scale(1.5, 2)");
}

/* Transforms 2: "If one or both transform functions are three-dimensional transform functions, the common three-dimensional primitive is used." */
TEST(CssAnimationInterpTransform, FunctionsOfAThreeDimensionalPrimitiveAreCombinedAsThePrimitive) {
  EXPECT_EQ(tf("translateX(50px)", "translateZ(50px)", 0.5), "translate3d(25px, 0px, 25px)");
  EXPECT_EQ(tf("translateZ(50px)", "translateX(50px)", 0.5), "translate3d(25px, 0px, 25px)");
  EXPECT_EQ(tf("translate3d(0, 0, -50px)", "translateZ(50px)", 0.5), "translate3d(0px, 0px, 0px)");
  EXPECT_EQ(tf("translate3d(0, 0, 0)", "translate(10px, 0px)", 0.5), "translate3d(5px, 0px, 0px)");
  EXPECT_EQ(tf("scaleZ(1)", "scale(2)", 0.5), "scale3d(1.5, 1.5, 1)");
  EXPECT_EQ(tf("scale3d(1, 2, 3)", "scale(4, 5)", 0.5), "scale3d(2.5, 3.5, 2)");
  EXPECT_EQ(tf("scale(1, 2)", "scale3d(3, 4, 5)", 0.5), "scale3d(2, 3, 3)");
  EXPECT_EQ(tf("rotate(0deg)", "rotateZ(90deg)", 0.5), "rotate3d(0, 0, 1, 45deg)");
  EXPECT_EQ(tf("rotate(0deg)", "rotateX(90deg)", 0.5), "rotate3d(1, 0, 0, 45deg)");
  EXPECT_EQ(tf("rotateX(0deg)", "rotateY(90deg)", 0.5), "rotate3d(0, 1, 0, 45deg)");
}

/* Transforms 2: rotate3d(), "the direction vectors get normalized first. If the normalized vectors are not equal and both rotation angles are non-zero" matrices are combined (Slerp); "otherwise the
   rotation angle gets interpolated numerically and the rotation vector of the non-zero angle is used or (0, 0, 1) if both angles are zero". A vector that cannot be normalized does not rotate. */
TEST(CssAnimationInterpTransform, RotationsAboutOneAxisInterpolateTheAngle) {
  EXPECT_EQ(tf("rotate3d(1, 0, 0, 30deg)", "rotate3d(2, 0, 0, 90deg)", 0.5), "rotate3d(1, 0, 0, 60deg)");
  EXPECT_EQ(tf("rotate3d(0, 0, 0, 30deg)", "rotate3d(0, 1, 0, 90deg)", 0.5), "rotate3d(0, 1, 0, 45deg)");
  EXPECT_EQ(tf("rotate3d(1, 0, 0, 0deg)", "rotate3d(0, 1, 0, 90deg)", 0.5), "rotate3d(0, 1, 0, 45deg)");
  EXPECT_EQ(tf("rotate3d(0, 0, 1, 0deg)", "rotate3d(0, 0, 1, 0deg)", 0.5), "rotate3d(0, 0, 1, 0deg)");
}

TEST(CssAnimationInterpTransform, RotationsAboutDifferentAxesAreSlerped) {
  /* both browsers write rotate3d(0.343724, 0.939071, 0, 48.4624deg): six digits, where the text here has the digits of the double */
  const std::string r = tf("rotate3d(1, 0, 0, 30deg)", "rotate3d(0, 1, 0, 90deg)", 0.5);
  nearly(r, "rotate3d", {0.343724, 0.939071, 0.0, 48.4624});
  nearly(tf("rotate3d(1, 0, 0, 30deg)", "rotate3d(0, 1, 0, 90deg)", 0.25), "rotate3d", {0.72002, 0.693953, 0.0, 32.9524});
}

/* Transforms 2: perspective() is converted to a matrix; the matrix of a perspective has only its perspective component, which is what is interpolated. */
TEST(CssAnimationInterpTransform, PerspectiveIsInterpolatedAsItsMatrix) {
  EXPECT_EQ(tf("perspective(10px)", "perspective(2.5px)", 0.5), "perspective(4px)");
  EXPECT_EQ(tf("perspective(10px)", "perspective(none)", 0.5), "perspective(20px)");
  EXPECT_EQ(tf("perspective(none)", "perspective(10px)", 0.25), "perspective(40px)");
  EXPECT_EQ(tf("perspective(none)", "perspective(none)", 0.5), "perspective(none)");
}

/* Transforms 1: a pair of matrix() is decomposed in the plane and written as matrix(); matrix3d() as matrix3d(). */
TEST(CssAnimationInterpTransform, MatricesAreDecomposedAndRecomposed) {
  nearly(tf("matrix(2, 0, 0, 2, 10, 30)", "matrix(4, 0, 0, 6, 14, 10)", 0.5), "matrix", {3, 0, 0, 4, 12, 20});
  nearly(tf("matrix(1, 0, 0, 1, 0, 0)", "matrix(0, 1, -1, 0, 0, 0)", 0.5), "matrix", {0.70710678118, 0.70710678118, -0.70710678118, 0.70710678118, 0, 0});
  nearly(tf("matrix3d(1, 0, 0, 0, 0, 4, 0, 0, 0, 0, 1, 0, 5, 10, 4, 1)", "matrix3d(3, 0, 0, 0, 0, 2, 0, 0, 0, 0, 3, 0, -11, 2, 2, 1)", 0.5), "matrix3d",
      {2, 0, 0, 0, 0, 3, 0, 0, 0, 0, 2, 0, -3, 6, 3, 1});
  nearly(tf("matrix3d(1, 0, 0, 3, 0, 1, 0, 2, 0, 0, 1, 8, 0, 0, 0, 1)", "matrix3d(1, 0, 0, 5, 0, 1, 0, 8, 0, 0, 1, 14, 0, 0, 0, 1)", 0.5), "matrix3d",
      {1, 0, 0, 4, 0, 1, 0, 5, 0, 0, 1, 11, 0, 0, 0, 1});
}

/* Transforms 1: a pair that shares neither a name nor a primitive ends the pairing: what is left of each list becomes one matrix. Both browsers write the result as matrix3d(). */
/* Transforms 1, "Interpolation of 2D matrices": two matrices that are not rotated both get the angle 360 ("don't rotate the long way around"), and the recomposition of 360 degrees is the identity rotation:
   the numbers are exactly 0 and not the 1e-16 that cos and sin of 2*pi leave (the pinned transform-interpolation-computed-value.html expects `matrix(3, 0, 0, 4, 12, 20)`). */
TEST(CssAnimationInterpTransform, TwoUnrotatedMatricesGiveExactZeros) {
  EXPECT_EQ(tf("matrix(2, 0, 0, 2, 10, 30)", "matrix(4, 0, 0, 6, 14, 10)", 0.5), "matrix(3, 0, 0, 4, 12, 20)");
  EXPECT_EQ(tf("matrix(1, 0, 0, 1, 0, 0)", "matrix(1, 0, 0, 1, 0, 0)", 0.25), "matrix(1, 0, 0, 1, 0, 0)");
}

TEST(CssAnimationInterpTransform, FunctionsThatShareNothingGoThroughMatrices) {
  nearly(tf("translateX(10px)", "rotate(90deg)", 0.5), "matrix3d", {0.70710678118, 0.70710678118, 0, 0, -0.70710678118, 0.70710678118, 0, 0, 0, 0, 1, 0, 5, 0, 0, 1});
  nearly(tf("rotate(45deg)", "translate(100px, 100px) rotate(1125deg)", 0.5), "matrix3d",
      {0.70710678118, 0.70710678118, 0, 0, -0.70710678118, 0.70710678118, 0, 0, 0, 0, 1, 0, 50, 50, 0, 1});
  nearly(tf("perspective(10px)", "translateX(10px)", 0.5), "matrix3d", {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, -0.05, 5, 0, 0, 1});
  nearly(tf("skewY(30deg)", "skewX(60deg)", 0.5), "matrix3d", {1.04064, 0.278839, 0, 0, 0.799159, 1.18006, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});
  /* the prefix that matches is combined as functions: Transforms 1's own example */
  const std::string r = tf("translate(0px) rotate(0deg) scale(1) translate(20px)", "translate(10px) rotate(270deg) translate(10px) scale(2)", 0.5);
  EXPECT_EQ(r.compare(0, 36, "translate(5px) rotate(135deg) matrix"), 0) << r;
  nearly(r.substr(r.find("matrix3d")), "matrix3d", {1.5, 0, 0, 0, 0, 1.5, 0, 0, 0, 0, 1, 0, 15, 0, 0, 1});
}

/* The decomposition of a 2D matrix and its recomposition are inverses: a matrix with a rotation and a skew interpolated with itself is itself (the recomposition post-multiplies the rotation, as the decomposition
   removed it). */
TEST(CssAnimationInterpTransform, ADecomposedMatrixIsRecomposedIntoItself) {
  nearly(tf("matrix(0, 1, -1, 1, 0, 0)", "matrix(0, 1, -1, 1, 0, 0)", 0.5), "matrix", {0, 1, -1, 1, 0, 0});
  nearly(tf("matrix(1, 1, -1, 1, 5, 6)", "matrix(1, 1, -1, 1, 5, 6)", 0.3), "matrix", {1, 1, -1, 1, 5, 6});
  nearly(tf("matrix(2, 1, 0.5, 3, -7, 4)", "matrix(2, 1, 0.5, 3, -7, 4)", 0.7), "matrix", {2, 1, 0.5, 3, -7, 4});
}

/* Transforms 2: the quaternion of a decomposed rotation has a non-negative w, so 270 degrees about x is a quarter turn the other way, and the pair takes the short path. If both rotation angles are zero the
   axis is (0, 0, 1). */
TEST(CssAnimationInterpTransform, RotationsOfMoreThanHalfATurnTakeTheShortPathAndZeroAnglesHaveTheZAxis) {
  const std::string r = tf("rotate3d(1, 0, 0, 270deg)", "rotate3d(0, 1, 0, 10deg)", 0.5);
  const std::vector<double> n = numbers(r);
  ASSERT_EQ(n.size(), 4u) << r;
  EXPECT_LT(n[0], 0.0) << "the axis is about the negative x axis: the rotation of -90 degrees, and not the long way round: " << r;
  EXPECT_LT(n[3], 120.0) << r;
  EXPECT_EQ(tf("rotate3d(1, 0, 0, 0deg)", "rotate3d(0, 1, 0, 0deg)", 0.5), "rotate3d(0, 0, 1, 0deg)");
}

/* A matrix whose entries are not finite is discrete, and not written as 0. */
TEST(CssAnimationInterpTransform, ANonFiniteMatrixIsDiscrete) {
  bool discrete = false;
  EXPECT_EQ(tf("scale(1e200) scale(1e200) translateX(1px)", "rotate(10deg)", 0.75, CSS_BLEND_LERP, &discrete), "rotate(10deg)");
  EXPECT_TRUE(discrete);
}

/* Transforms 1: a list that is shorter is extended with identity functions, and `none` is the empty list. */
TEST(CssAnimationInterpTransform, ShorterListsAreExtendedWithIdentities) {
  EXPECT_EQ(tf("scale(1)", "scale(2) rotate(50deg)", 0.5), "scale(1.5) rotate(25deg)");
  EXPECT_EQ(tf("none", "scale(2)", 0.5), "scale(1.5)");
  EXPECT_EQ(tf("scale(2)", "none", 0.25), "scale(1.75)");
  EXPECT_EQ(tf("none", "translateX(20px) rotate(40deg)", 0.5), "translateX(10px) rotate(20deg)");
  EXPECT_EQ(tf("rotateX(10deg)", "rotateX(10deg) translateX(10px)", 0.5), "rotateX(10deg) translateX(5px)");
  bool discrete = true;
  EXPECT_EQ(tf("none", "none", 0.5, CSS_BLEND_LERP, &discrete), "none");
  EXPECT_FALSE(discrete);
}

/* Transforms 1: "If one of the matrices for interpolation is non-invertible, the used animation function must fall-back to a discrete animation". A percentage that has to become a matrix has no
   used size here and is discrete as well. */
TEST(CssAnimationInterpTransform, WhatCannotBeAMatrixIsDiscrete) {
  bool discrete = false;
  EXPECT_EQ(tf("translateX(10px)", "scale(0) rotate(5deg)", 0.25, CSS_BLEND_LERP, &discrete), "translateX(10px)");
  EXPECT_TRUE(discrete);
  discrete = false;
  EXPECT_EQ(tf("translateX(10px)", "scale(0) rotate(5deg)", 0.75, CSS_BLEND_LERP, &discrete), "scale(0) rotate(5deg)");
  EXPECT_TRUE(discrete);
  discrete = false;
  EXPECT_EQ(tf("translate(10%)", "rotate(90deg)", 0.75, CSS_BLEND_LERP, &discrete), "rotate(90deg)");
  EXPECT_TRUE(discrete);
}

/* Transforms 2: "Addition of two transform lists is defined as list concatenation". */
TEST(CssAnimationInterpTransform, AdditionIsConcatenation) {
  EXPECT_EQ(tf("scale(2)", "rotate(10deg) translateX(5px)", 0.0, CSS_BLEND_ADD), "scale(2) rotate(10deg) translateX(5px)");
  EXPECT_EQ(tf("none", "rotate(10deg)", 0.0, CSS_BLEND_ADD), "rotate(10deg)");
  EXPECT_EQ(tf("rotate(10deg)", "none", 0.0, CSS_BLEND_ADD), "rotate(10deg)");
}

/* Transforms 2: accumulation "follows the same steps as interpolation ... However, instead of interpolating the individual parameters, they are combined using arithmetic addition--except in the case of
   parameters whose value is one in the identity transform function (e.g. scale parameters), which combine as V_a + V_b - 1". */
TEST(CssAnimationInterpTransform, AccumulationAddsAndAScaleAddsLessOne) {
  EXPECT_EQ(tf("scale(2)", "scale(3)", 0.0, CSS_BLEND_ACCUMULATE), "scale(4)");
  EXPECT_EQ(tf("scale(2, 3)", "scale(4)", 0.0, CSS_BLEND_ACCUMULATE), "scale(5, 6)");
  EXPECT_EQ(tf("rotate(10deg)", "rotate(30deg)", 0.0, CSS_BLEND_ACCUMULATE), "rotate(40deg)");
  EXPECT_EQ(tf("translateX(10px)", "translateY(5px)", 0.0, CSS_BLEND_ACCUMULATE), "translate(10px, 5px)");
  EXPECT_EQ(tf("scale(2)", "none", 0.0, CSS_BLEND_ACCUMULATE), "scale(2)") << "none is the identity, which adds nothing";
  EXPECT_EQ(tf("none", "rotate(30deg) scale(2)", 0.0, CSS_BLEND_ACCUMULATE), "rotate(30deg) scale(2)");
  EXPECT_EQ(tf("rotate3d(1, 0, 0, 10deg)", "rotate3d(2, 0, 0, 30deg)", 0.0, CSS_BLEND_ACCUMULATE), "rotate3d(1, 0, 0, 40deg)");
}

TEST(CssAnimationInterpTransform, TheEndsAreTheValuesThemselves) {
  EXPECT_EQ(tf("translateX(10px)", "rotate(90deg)", 0.0), "translateX(10px)");
  EXPECT_EQ(tf("translateX(10px)", "rotate(90deg)", 1.0), "rotate(90deg)");
}

TEST(CssAnimationInterpTransform, AnOvershootExtrapolates) {
  EXPECT_EQ(tf("translateX(0px)", "translateY(10px)", 1.5), "translate(0px, 15px)");
  EXPECT_EQ(tf("rotate(0deg)", "rotateZ(90deg)", -0.5), "rotate3d(0, 0, 1, -45deg)");
}

/* ---- repeatable lists (CSS Values 4; CSS Gaps 1, "Interpolation of list values") ---- */

std::string rep(const std::string & property, const std::string & a, const std::string & b, double p, css_blend_op op = CSS_BLEND_LERP, bool * discrete = nullptr) {
  Computed x(property, a), y(property, b);
  EXPECT_NE(x.root, nullptr) << a;
  EXPECT_NE(y.root, nullptr) << b;
  char * text = nullptr;
  size_t n = 0;
  bool d = false;
  const GTEXT_CSS_Status st = css_interp_repeatable(nullptr, op, x.root, y.root, p, nullptr, &text, &n, &d);
  if (discrete) {
    *discrete = d;
  }
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + gtext_css_status_string(st) + ">";
  }
  std::string out(text, n);
  gtext_css_serialize_buffer_free(nullptr, text);
  return out;
}

/* Gaps 1, the examples of "Interpolation of list values": the lists are expanded to equal lengths and each item is interpolated against its counterpart. */
TEST(CssAnimationInterpRepeatable, ListsAreRepeatedToTheirLeastCommonMultiple) {
  EXPECT_EQ(rep("column-rule-width", "10px", "20px, 40px", 0.5), "15px, 25px");
  EXPECT_EQ(rep("column-rule-width", "repeat(2, 5px, 10px)", "repeat(2, 15px, 20px)", 0.5), "10px, 15px, 10px, 15px");
  EXPECT_EQ(rep("column-rule-width", "repeat(2, 10px, 20px)", "20px", 0.5), "15px, 20px, 15px, 20px");
  EXPECT_EQ(rep("column-rule-width", "repeat(2, 10px, 20px)", "20px, 30px", 0.5), "15px, 25px, 15px, 25px");
  EXPECT_EQ(rep("column-rule-width", "10px, 20px, 30px", "40px, 50px", 0.5), "25px, 35px, 35px, 30px, 30px, 40px") << "three and two: six items";
  bool d = true;
  EXPECT_EQ(rep("background-size", "10px, 20px", "30px", 0.5, CSS_BLEND_LERP, &d), "20px auto, 25px auto");
  EXPECT_FALSE(d);
}

/* Gaps 1, "interpolate with auto repeaters": the leading and the trailing values item by item, the values of the auto repeater as repeatable lists. */
TEST(CssAnimationInterpRepeatable, AnAutoRepeaterCombinesItsValuesAsARepeatableList) {
  EXPECT_EQ(rep("column-rule-width", "10px, repeat(auto, 20px), 30px", "20px, repeat(auto, 40px), 40px", 0.5), "15px, repeat(auto, 30px), 35px");
  EXPECT_EQ(rep("column-rule-width", "repeat(auto, 10px)", "repeat(auto, 20px, 40px)", 0.5), "repeat(auto, 15px, 25px)");
  EXPECT_EQ(rep("column-rule-color", "repeat(auto, rgb(100, 0, 0), rgb(0, 100, 0))", "repeat(auto, rgb(50, 50, 50))", 0.5), "repeat(auto, rgb(75 25 25), rgb(25 75 25))");
}

/* Gaps 1: "If only one of from or to contains an auto-repeater", or "the length of leading values ... don't match", "we fall back to discrete interpolation". */
TEST(CssAnimationInterpRepeatable, WhatDoesNotMatchIsDiscrete) {
  bool d = false;
  EXPECT_EQ(rep("column-rule-width", "10px, 20px", "repeat(auto, 30px)", 0.25, CSS_BLEND_LERP, &d), "10px, 20px");
  EXPECT_TRUE(d);
  d = false;
  EXPECT_EQ(rep("column-rule-width", "10px, repeat(auto, 20px)", "repeat(auto, 30px)", 0.75, CSS_BLEND_LERP, &d), "repeat(auto, 30px)");
  EXPECT_TRUE(d);
  d = false;
  { const std::string t3 = rep("column-rule-width", "repeat(auto, 20px), 5px", "repeat(auto, 30px), 5px, 6px", 0.75, CSS_BLEND_LERP, &d); EXPECT_EQ(t3, "repeat(auto, 30px), 5px, 6px"); }
  EXPECT_TRUE(d);
}

/* Gaps 1 (the pinned page rule-color-accumulation-auto-repeaters.html): addition and accumulation of lists with an auto repeater, "underlying: 2, animation: 1" and "underlying: 1, animation: 2". */
TEST(CssAnimationInterpRepeatable, AccumulationAndAdditionExpandTheShorterList) {
  EXPECT_EQ(rep("column-rule-color", "repeat(auto, rgb(100, 0, 0), rgb(0, 100, 0))", "repeat(auto, rgb(50, 50, 50))", 0.0, CSS_BLEND_ACCUMULATE),
      "repeat(auto, rgb(150 50 50), rgb(50 150 50))");
  EXPECT_EQ(rep("column-rule-color", "repeat(auto, rgb(50, 50, 50))", "repeat(auto, rgb(100, 0, 0), rgb(0, 100, 0))", 0.0, CSS_BLEND_ADD),
      "repeat(auto, rgb(150 50 50), rgb(50 150 50))");
  EXPECT_EQ(rep("column-rule-width", "repeat(auto, 11px, 22px, 13px)", "repeat(auto, 21px, 12px)", 0.0, CSS_BLEND_ACCUMULATE), "repeat(auto, 32px, 34px, 34px, 23px, 43px, 25px)");
}

TEST(CssAnimationInterpOom, EveryAllocationOfACombinationIsSwept) {
  Computed x("text-shadow", "rgb(0, 200, 0) 1px 2px 3px, red 1px 1px"), y("text-shadow", "rgb(100, 0, 200) 3px 2px 1px, blue 2px 2px");
  size_t failures = 0;
  for (size_t n = 1; n < 400; n++) {
    FaultAllocator fa;
    char * text = nullptr;
    size_t len = 0;
    fa.arm(n);
    const GTEXT_CSS_Status st = css_interp_text(&fa.alloc, CSS_BLEND_LERP, x.root, y.root, 0.5, nullptr, &text, &len, nullptr);
    fa.disarm();
    if (!fa.failed) {
      EXPECT_EQ(st, GTEXT_CSS_OK);
      GTEXT_CSS_Serialize_Options so{};
      so.allocator = &fa.alloc;
      gtext_css_serialize_buffer_free(&so, text);
      EXPECT_TRUE(fa.live.empty());
      break;
    }
    failures++;
    EXPECT_EQ(st, GTEXT_CSS_E_OOM) << n;
    EXPECT_EQ(text, nullptr) << n;
    EXPECT_TRUE(fa.live.empty()) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
  }
  EXPECT_GE(failures, 4u);
}


/// Fail each allocation of a combination in turn: each either succeeds with a text, or fails as out of memory with nothing live and nothing freed twice.
template <class F>
size_t sweep_oom(F call) {
  size_t failures = 0;
  for (size_t n = 1; n < 2000; n++) {
    FaultAllocator fa;
    char * text = nullptr;
    size_t len = 0;
    fa.arm(n);
    const GTEXT_CSS_Status st = call(&fa.alloc, &text, &len);
    fa.disarm();
    if (!fa.failed) {
      EXPECT_EQ(st, GTEXT_CSS_OK);
      GTEXT_CSS_Serialize_Options so{};
      so.allocator = &fa.alloc;
      gtext_css_serialize_buffer_free(&so, text);
      EXPECT_TRUE(fa.live.empty());
      break;
    }
    failures++;
    EXPECT_EQ(st, GTEXT_CSS_E_OOM) << n;
    EXPECT_EQ(text, nullptr) << n;
    EXPECT_TRUE(fa.live.empty()) << n << ": a block is left";
    EXPECT_EQ(fa.bad_frees, 0u) << n;
  }
  return failures;
}

TEST(CssAnimationInterpOom, EveryAllocationOfATransformListIsSwept) {
  for (const auto & pair : {std::pair<std::string, std::string>{"translateX(10px) scale(2)", "translateY(20px) scale(4) rotate(30deg)"},
           {"translateX(10px)", "rotate(90deg) scale(2)"}, {"rotate3d(1, 0, 0, 30deg)", "rotate3d(0, 1, 0, 90deg)"}, {"matrix(1, 0, 0, 1, 0, 0)", "matrix(0, 1, -1, 0, 5, 5)"}}) {
    Computed x("transform", pair.first), y("transform", pair.second);
    for (css_blend_op op : {CSS_BLEND_LERP, CSS_BLEND_ADD, CSS_BLEND_ACCUMULATE}) {
      SCOPED_TRACE(pair.first + " -> " + pair.second + " op " + std::to_string((int)op));
      const size_t failures = sweep_oom([&](const GTEXT_Allocator * a, char ** text, size_t * len) { return css_interp_text(a, op, x.root, y.root, 0.5, nullptr, text, len, nullptr); });
      EXPECT_GE(failures, 1u) << pair.first;
    }
  }
}

TEST(CssAnimationInterpOom, EveryAllocationOfARepeatableListIsSwept) {
  Computed x("column-rule-width", "10px, repeat(auto, 20px, 30px), 40px"), y("column-rule-width", "20px, repeat(auto, 40px), 50px");
  EXPECT_GE(sweep_oom([&](const GTEXT_Allocator * a, char ** text, size_t * len) {
    bool d = false;
    return css_interp_repeatable(a, CSS_BLEND_LERP, x.root, y.root, 0.5, nullptr, text, len, &d);
  }), 4u);
}

std::string trk(const std::string & property, const std::string & a, const std::string & b, double p, css_blend_op op = CSS_BLEND_LERP, bool * discrete = nullptr) {
  Computed x(property, a), y(property, b);
  EXPECT_NE(x.root, nullptr) << a;
  EXPECT_NE(y.root, nullptr) << b;
  char * text = nullptr;
  size_t n = 0;
  bool d = false;
  const GTEXT_CSS_Status st = css_interp_tracks(nullptr, op, x.root, y.root, p, nullptr, &text, &n, discrete ? discrete : &d);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + gtext_css_status_string(st) + ">";
  }
  std::string out(text, n);
  gtext_css_serialize_buffer_free(nullptr, text);
  return out;
}

/* Grid 2, `grid-template-columns`: "if the list lengths match, by computed value type per item in the computed track list; discrete otherwise". The pinned neutral-keyframe pages: a pair of tracks
   of one type is combined by its type, a pair that is not (a flexible track and a length) is discrete by itself, and the rest of the list is not taken along. */
TEST(CssAnimationInterpTracks, EachTrackIsCombinedByItsOwnTypeAndAPairThatIsNotIsDiscreteByItself) {
  bool d = true;
  EXPECT_EQ(trk("grid-template-columns", "1fr 200px", "30px 300px", 0.5, CSS_BLEND_LERP, &d), "30px 250px");
  EXPECT_FALSE(d);
  EXPECT_EQ(trk("grid-template-columns", "1fr 200px", "30px 300px", 0.25), "1fr 225px") << "the first pair flips at one half";
  EXPECT_EQ(trk("grid-template-columns", "10px minmax(10px, 1fr)", "30px minmax(30px, 3fr)", 0.5), "20px minmax(20px, 2fr)");
  EXPECT_EQ(trk("grid-template-columns", "10px fit-content(10px)", "30px minmax(30px, 3fr)", 0.5), "20px minmax(30px, 3fr)");
  EXPECT_EQ(trk("grid-template-columns", "10px fit-content(10px)", "30px minmax(30px, 3fr)", 0.25), "15px fit-content(10px)");
  EXPECT_EQ(trk("grid-template-rows", "1fr 2fr", "3fr 4fr", 0.5), "2fr 3fr");
  EXPECT_EQ(trk("grid-template-columns", "auto 10px", "auto 30px", 0.5), "auto 20px") << "equal keywords are the keyword";
  EXPECT_EQ(trk("grid-template-columns", "auto 10px", "min-content 30px", 0.75), "min-content 25px");
}

/* The line names are not items: they are the end that a discrete value gives, and lists of the same number of tracks with other names are combined. */
TEST(CssAnimationInterpTracks, TheLineNamesAreTheEndADiscreteValueGivesAndAreNotCounted) {
  EXPECT_EQ(trk("grid-template-columns", "10px [a] 20px [b]", "30px 40px [c]", 0.25), "15px [a] 25px [b]");
  EXPECT_EQ(trk("grid-template-columns", "10px [a] 20px [b]", "30px 40px [c]", 0.75), "25px 35px [c]");
  EXPECT_EQ(trk("grid-template-columns", "[x y] 10px 20px", "[z] 30px 40px", 0.25), "[x y] 15px 25px");
  EXPECT_EQ(trk("grid-template-columns", "10px 20px [d]", "30px 40px [c]", 0.25), "15px 25px [d]");
}

TEST(CssAnimationInterpTracks, ListsOfOtherLengthsAreDiscreteAndTheEndsAreTheValues) {
  bool d = false;
  EXPECT_EQ(trk("grid-template-columns", "200px", "30px 300px", 0.25, CSS_BLEND_LERP, &d), "200px");
  EXPECT_TRUE(d);
  EXPECT_EQ(trk("grid-template-columns", "200px", "30px 300px", 0.5), "30px 300px");
  EXPECT_EQ(trk("grid-template-columns", "10px 20px 30px", "30px 40px", 0.25), "10px 20px 30px");
  EXPECT_EQ(trk("grid-template-columns", "none", "30px 40px", 0.25), "none");
  EXPECT_EQ(trk("grid-template-columns", "10px 20px", "none", 0.75), "none");
  EXPECT_EQ(trk("grid-template-columns", "10px [a] 20px", "30px [b] 40px", 0.0), "10px [a] 20px");
  EXPECT_EQ(trk("grid-template-columns", "10px [a] 20px", "30px [b] 40px", 1.0), "30px [b] 40px");
}

/* A list with a repeat() is the generic combination's (a track list of the same shape item by item, any other discrete). */
TEST(CssAnimationInterpTracks, ARepeatIsLeftToTheGenericCombination) {
  EXPECT_EQ(trk("grid-template-columns", "repeat(auto-fill, 10px)", "repeat(auto-fill, 30px)", 0.5), mix("grid-template-columns", "repeat(auto-fill, 10px)", "repeat(auto-fill, 30px)", 0.5));
  EXPECT_EQ(trk("grid-template-columns", "repeat(auto-fill, 10px)", "repeat(auto-fit, 30px)", 0.25), mix("grid-template-columns", "repeat(auto-fill, 10px)", "repeat(auto-fit, 30px)", 0.25));
}

/* Addition and accumulation take the same steps per track. */
TEST(CssAnimationInterpTracks, AdditionAndAccumulationAreAlsoPerTrack) {
  EXPECT_EQ(trk("grid-template-columns", "10px 1fr", "20px 3fr", 0.0, CSS_BLEND_ACCUMULATE), "30px 4fr");
  EXPECT_EQ(trk("grid-template-columns", "10px 1fr", "20px 30px", 0.0, CSS_BLEND_ACCUMULATE), "30px 30px") << "a pair that cannot be added is replaced";
}

TEST(CssAnimationInterpOom, EveryAllocationOfATrackListIsSwept) {
  Computed x("grid-template-columns", "10px [a] minmax(10px, 1fr) [b]"), y("grid-template-columns", "30px minmax(30px, 3fr) [c]");
  EXPECT_GE(sweep_oom([&](const GTEXT_Allocator * a, char ** text, size_t * len) {
    bool d = false;
    return css_interp_tracks(a, CSS_BLEND_LERP, x.root, y.root, 0.25, nullptr, text, len, &d);
  }), 4u);
}

std::string pal(const std::string & a, const std::string & b, double p, css_blend_op op = CSS_BLEND_LERP) {
  Computed x("font-palette", a), y("font-palette", b);
  EXPECT_NE(x.root, nullptr) << a;
  EXPECT_NE(y.root, nullptr) << b;
  char * text = nullptr;
  size_t n = 0;
  bool d = true;
  const GTEXT_CSS_Status st = css_interp_palette(nullptr, op, x.root, y.root, p, &text, &n, &d);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + gtext_css_status_string(st) + ">";
  }
  EXPECT_FALSE(d);
  std::string out(text, n);
  gtext_css_serialize_buffer_free(nullptr, text);
  return out;
}

/* Fonts 4, `font-palette`, "Animation type: by computed value": the palette between two is the `palette-mix()` of them; the pinned font-palette-interpolation page. */
TEST(CssAnimationInterpPalette, TheBetweenIsAPaletteMixAndTheEndsAreThePalettes) {
  EXPECT_EQ(pal("light", "dark", 0.3), "palette-mix(in oklab, light 70%, dark 30%)");
  EXPECT_EQ(pal("light", "dark", 0.6), "palette-mix(in oklab, light 40%, dark 60%)");
  EXPECT_EQ(pal("light", "dark", 0.0), "light");
  EXPECT_EQ(pal("light", "dark", 1.0), "dark");
  EXPECT_EQ(pal("light", "dark", -0.25), "light") << "a mix cannot be outside its palettes";
  EXPECT_EQ(pal("light", "dark", 1.5), "dark");
  EXPECT_EQ(pal("--custom-palette", "normal", 0.3), "palette-mix(in oklab, --custom-palette 70%, normal 30%)");
  EXPECT_EQ(pal("normal", "normal", 0.3), "normal") << "equal endpoints are simplified";
  EXPECT_EQ(pal("light", "dark", 0.25), "palette-mix(in oklab, light 75%, dark 25%)");
}

TEST(CssAnimationInterpPalette, AdditionAndAccumulationAreReplacementAndAMixOfMixesNests) {
  EXPECT_EQ(pal("light", "dark", 0.0, CSS_BLEND_ADD), "dark");
  EXPECT_EQ(pal("light", "dark", 0.5, CSS_BLEND_ACCUMULATE), "dark");
  EXPECT_EQ(pal("palette-mix(in oklab, light, dark)", "normal", 0.5), "palette-mix(in oklab, palette-mix(light, dark) 50%, normal 50%)");
}

TEST(CssAnimationInterpOom, EveryAllocationOfAPaletteMixIsSwept) {
  Computed x("font-palette", "light"), y("font-palette", "dark");
  EXPECT_GE(sweep_oom([&](const GTEXT_Allocator * a, char ** text, size_t * len) {
    bool d = false;
    return css_interp_palette(a, CSS_BLEND_LERP, x.root, y.root, 0.5, text, len, &d);
  }), 3u);
}

}  // namespace
