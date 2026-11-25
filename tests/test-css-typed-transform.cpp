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
 * CSS Typed OM, CSSTransformValue and the CSSTransformComponents (css_typed.h): the constructors and their checks, `toMatrix()`, the serialization, and the reification of `transform`. The rows are those of
 * the pinned web-platform-tests pages (stylevalue-subclasses/css{Translate,Rotate,Scale,Skew,SkewX,SkewY,Perspective,MatrixComponent}*.html, cssTransformComponent-*.html, cssTransformValue*.html,
 * stylevalue-serialization/cssTransformValue.tentative.html, stylevalue-normalization/transformvalue-normalization.tentative.html).
 */

#include <cmath>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/text/css.h>

#include "css_registry_test_support.h"
#include "markup_test_support.h"

namespace {

using V = GTEXT_Typed_Value *;

V px(double n) {
  V v = nullptr;
  EXPECT_EQ(gtext_typed_unit_new(nullptr, n, "px", 2, &v), GTEXT_CSS_OK);
  return v;
}
V unit(double n, const char * u) {
  V v = nullptr;
  EXPECT_EQ(gtext_typed_unit_new(nullptr, n, u, strlen(u), &v), GTEXT_CSS_OK);
  return v;
}
GTEXT_Typed_Numberish num(double n) {
  return {n, nullptr};
}
GTEXT_Typed_Numberish val(V v) {
  return {0, v};
}

std::string str(V v) {
  char * s = nullptr;
  size_t n = 0;
  EXPECT_EQ(gtext_typed_to_string(v, &s, &n), GTEXT_CSS_OK);
  std::string out(s, n);
  gtext_typed_string_free(nullptr, s);
  return out;
}

/// Releases the values it is given when it dies, so that a test reads as the draft's calls.
struct Hold {
  std::vector<V> held;
  V operator()(V v) {
    held.push_back(v);
    return v;
  }
  ~Hold() {
    for (V v : held) {
      gtext_typed_release(v);
    }
  }
};

std::string matrix_text(V c) {
  double m[16];
  bool is2d = false;
  const GTEXT_CSS_Status st = gtext_typed_to_matrix(c, m, &is2d);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + (gtext_typed_error_name(st) ? gtext_typed_error_name(st) : "?") + ">";
  }
  std::string out = is2d ? "2d:" : "3d:";
  for (int i = 0; i < 16; i++) {
    char b[32];
    const double r = std::fabs(m[i]) < 1e-9 ? 0 : std::round(m[i] * 1e6) / 1e6;
    snprintf(b, sizeof b, "%s%g", i ? " " : "", r + 0.0);
    out += b;
  }
  return out;
}

/// Reifies a `transform` and describes it by its serialization, or a status.
std::string reify_transform(const std::string & text, bool computed = false) {
  GTEXT_CSS_Property_Options po;
  memset(&po, 0, sizeof po);
  GTEXT_CSS_Property_Value pv;
  const GTEXT_CSS_Status st = gtext_css_parse_property_text(reg::shared(), "transform", 9, text.data(), text.size(), &po, &pv);
  if (st != GTEXT_CSS_OK || pv.outcome != GTEXT_CSS_PROP_RESULT_VALID) {
    gtext_css_property_value_free(&pv);
    return "<parse>";
  }
  V v = nullptr;
  const GTEXT_CSS_Status rs = gtext_typed_reify(nullptr, "transform", 9, &pv, computed, &v);
  gtext_css_property_value_free(&pv);
  if (rs != GTEXT_CSS_OK) {
    return std::string("<") + gtext_css_status_string(rs) + ">";
  }
  std::string out = (gtext_typed_kind(v) == GTEXT_TYPED_TRANSFORM ? "CSSTransformValue(" : gtext_typed_kind(v) == GTEXT_TYPED_KEYWORD ? "CSSKeywordValue(" : "other(") + str(v) + ")";
  gtext_typed_release(v);
  return out;
}

}  // namespace

// stylevalue-serialization/cssTransformValue.tentative.html: the serialization of each component.
TEST(TypedTransform, Serialization) {
  Hold h;
  V t = nullptr;
  ASSERT_EQ(gtext_typed_translate_new(nullptr, h(unit(1, "percent")), h(px(1)), nullptr, &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "translate(1%, 1px)");
  ASSERT_EQ(gtext_typed_translate_new(nullptr, h(px(1)), h(unit(2, "percent")), h(px(3)), &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "translate3d(1px, 2%, 3px)");
  GTEXT_Typed_Numberish two = num(2), three = num(3), one = num(1);
  ASSERT_EQ(gtext_typed_scale_new(nullptr, &two, &three, nullptr, &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "scale(2, 3)");
  ASSERT_EQ(gtext_typed_scale_new(nullptr, &one, &two, &three, &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "scale3d(1, 2, 3)");
  ASSERT_EQ(gtext_typed_scale_new(nullptr, &two, &two, nullptr, &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "scale(2)") << "equal x and y: one number";
  ASSERT_EQ(gtext_typed_rotate_new(nullptr, h(unit(90, "deg")), &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "rotate(90deg)");
  ASSERT_EQ(gtext_typed_rotate3d_new(nullptr, &one, &two, &three, h(unit(90, "deg")), &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "rotate3d(1, 2, 3, 90deg)") << "the draft writes no space before the angle; the pinned page does";
  ASSERT_EQ(gtext_typed_skew_new(nullptr, GTEXT_TYPED_SKEW, h(unit(90, "deg")), h(unit(45, "deg")), &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "skew(90deg, 45deg)");
  ASSERT_EQ(gtext_typed_skew_new(nullptr, GTEXT_TYPED_SKEW, h(unit(90, "deg")), h(unit(0, "turn")), &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "skew(90deg)") << "a zero y angle is left out";
  ASSERT_EQ(gtext_typed_skew_new(nullptr, GTEXT_TYPED_SKEWX, h(unit(90, "deg")), nullptr, &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "skewX(90deg)");
  ASSERT_EQ(gtext_typed_skew_new(nullptr, GTEXT_TYPED_SKEWY, h(unit(90, "deg")), nullptr, &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "skewY(90deg)");
  ASSERT_EQ(gtext_typed_perspective_new(nullptr, h(px(1)), &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "perspective(1px)");
  ASSERT_EQ(gtext_typed_perspective_new(nullptr, h(px(-1)), &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "perspective(calc(-1px))") << "below the minimum of 0px";
  ASSERT_EQ(gtext_typed_perspective_new(nullptr, h(unit(1, "em")), &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "perspective(calc(1em))") << "its size against 0px cannot be known";
  V none = nullptr;
  ASSERT_EQ(gtext_typed_keyword_new(nullptr, "NoNe", 4, &none), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_typed_perspective_new(nullptr, h(none), &t), GTEXT_CSS_OK) << "ASCII case-insensitive";
  EXPECT_EQ(str(h(t)), "perspective(NoNe)") << "the keyword is written as it was given";
  const double m6[16] = {1, 2, 0, 0, 3, 4, 0, 0, 0, 0, 1, 0, 5, 6, 0, 1};
  ASSERT_EQ(gtext_typed_matrix_new(nullptr, m6, true, nullptr, &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "matrix(1, 2, 3, 4, 5, 6)");
  double m16[16];
  for (int i = 0; i < 16; i++) {
    m16[i] = i + 1;
  }
  ASSERT_EQ(gtext_typed_matrix_new(nullptr, m16, false, nullptr, &t), GTEXT_CSS_OK);
  EXPECT_EQ(str(h(t)), "matrix3d(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16)");
}

TEST(TypedTransform, ATransformValueIsItsComponentsSeparatedBySpaces) {
  Hold h;
  V a = nullptr, b = nullptr, v = nullptr;
  ASSERT_EQ(gtext_typed_translate_new(nullptr, h(px(1)), h(px(0)), nullptr, &a), GTEXT_CSS_OK);
  h(a);
  ASSERT_EQ(gtext_typed_rotate_new(nullptr, h(unit(90, "deg")), &b), GTEXT_CSS_OK);
  h(b);
  V parts[2] = {a, b};
  ASSERT_EQ(gtext_typed_transform_new(nullptr, parts, 2, &v), GTEXT_CSS_OK);
  h(v);
  EXPECT_EQ(str(v), "translate(1px, 0px) rotate(90deg)");
  EXPECT_EQ(gtext_typed_transform_length(v), 2u);
  EXPECT_TRUE(gtext_typed_transform_is_2d(v));
  EXPECT_EQ(gtext_typed_transform_new(nullptr, parts, 0, &v), GTEXT_CSS_E_TYPE_ERROR) << "no components";
  V num = px(1);
  h(num);
  EXPECT_EQ(gtext_typed_transform_new(nullptr, &num, 1, &v), GTEXT_CSS_E_TYPE_ERROR) << "only components";
  EXPECT_EQ(gtext_typed_transform_set(v, 3, a), GTEXT_CSS_E_RANGE_ERROR);
  EXPECT_EQ(gtext_typed_transform_set(v, 2, a), GTEXT_CSS_OK) << "an append";
  EXPECT_EQ(gtext_typed_transform_length(v), 3u);
  EXPECT_EQ(gtext_typed_transform_set(v, 0, b), GTEXT_CSS_OK);
  EXPECT_EQ(gtext_typed_transform_at(v, 0), b);
}

// cssTransformValue.tentative.html: "CSSTransformValue with updated is2D serializes as 2D transforms"
TEST(TypedTransform, TheTwoDFlagChangesWhatIsWritten) {
  Hold h;
  V t = nullptr, r = nullptr, s = nullptr, v = nullptr;
  ASSERT_EQ(gtext_typed_translate_new(nullptr, h(px(1)), h(px(2)), h(px(3)), &t), GTEXT_CSS_OK);
  h(t);
  GTEXT_Typed_Numberish n1 = num(1), n2 = num(2), n3 = num(3);
  ASSERT_EQ(gtext_typed_rotate3d_new(nullptr, &n1, &n2, &n3, h(unit(90, "deg")), &r), GTEXT_CSS_OK);
  h(r);
  ASSERT_EQ(gtext_typed_scale_new(nullptr, &n1, &n2, &n3, &s), GTEXT_CSS_OK);
  h(s);
  V parts[3] = {t, r, s};
  ASSERT_EQ(gtext_typed_transform_new(nullptr, parts, 3, &v), GTEXT_CSS_OK);
  h(v);
  EXPECT_FALSE(gtext_typed_transform_is_2d(v));
  for (V p : parts) {
    EXPECT_EQ(gtext_typed_component_set_is_2d(p, true), GTEXT_CSS_OK);
  }
  EXPECT_EQ(str(v), "translate(1px, 2px) rotate(90deg) scale(1, 2)");
  EXPECT_TRUE(gtext_typed_transform_is_2d(v));
  V sk = nullptr;
  ASSERT_EQ(gtext_typed_skew_new(nullptr, GTEXT_TYPED_SKEWX, h(unit(1, "deg")), nullptr, &sk), GTEXT_CSS_OK);
  h(sk);
  EXPECT_EQ(gtext_typed_component_set_is_2d(sk, false), GTEXT_CSS_OK);
  EXPECT_TRUE(gtext_typed_component_is_2d(sk)) << "a skew is always 2D: the setter does nothing";
  V pe = nullptr;
  ASSERT_EQ(gtext_typed_perspective_new(nullptr, h(px(1)), &pe), GTEXT_CSS_OK);
  h(pe);
  EXPECT_EQ(gtext_typed_component_set_is_2d(pe, true), GTEXT_CSS_OK);
  EXPECT_FALSE(gtext_typed_component_is_2d(pe)) << "a perspective is always 3D";
}

// The checks of the constructors and the setters.
TEST(TypedTransform, ConstructorsCheckTheTypes) {
  Hold h;
  V t = nullptr;
  EXPECT_EQ(gtext_typed_translate_new(nullptr, h(unit(1, "deg")), h(px(1)), nullptr, &t), GTEXT_CSS_E_TYPE_ERROR) << "x is a <length-percentage>";
  EXPECT_EQ(gtext_typed_translate_new(nullptr, h(px(1)), h(unit(1, "percent")), h(unit(1, "percent")), &t), GTEXT_CSS_E_TYPE_ERROR) << "z is a <length>";
  EXPECT_EQ(gtext_typed_rotate_new(nullptr, h(px(1)), &t), GTEXT_CSS_E_TYPE_ERROR) << "an angle";
  GTEXT_Typed_Numberish n1 = num(1), p = val(h(px(1)));
  EXPECT_EQ(gtext_typed_scale_new(nullptr, &n1, &p, nullptr, &t), GTEXT_CSS_E_TYPE_ERROR) << "a number";
  EXPECT_EQ(gtext_typed_skew_new(nullptr, GTEXT_TYPED_SKEWX, h(px(1)), nullptr, &t), GTEXT_CSS_E_TYPE_ERROR);
  EXPECT_EQ(gtext_typed_perspective_new(nullptr, h(unit(1, "deg")), &t), GTEXT_CSS_E_TYPE_ERROR);
  V kw = nullptr;
  ASSERT_EQ(gtext_typed_keyword_new(nullptr, "auto", 4, &kw), GTEXT_CSS_OK);
  h(kw);
  EXPECT_EQ(gtext_typed_perspective_new(nullptr, kw, &t), GTEXT_CSS_E_TYPE_ERROR) << "only none";
  // a calculation of lengths is a length, and a percentage mixed in is a <length-percentage>
  GTEXT_Typed_Numberish a[2] = {val(h(px(1))), val(h(unit(2, "percent")))};
  V sum = nullptr;
  ASSERT_EQ(gtext_typed_math_new(nullptr, GTEXT_TYPED_SUM, a, 2, &sum), GTEXT_CSS_OK);
  h(sum);
  EXPECT_EQ(gtext_typed_translate_new(nullptr, sum, h(px(0)), nullptr, &t), GTEXT_CSS_OK);
  h(t);
  EXPECT_EQ(gtext_typed_translate_new(nullptr, h(px(0)), h(px(0)), sum, &t), GTEXT_CSS_E_TYPE_ERROR) << "but not for a <length>";
  // setters
  GTEXT_Typed_Numberish deg = val(h(unit(1, "deg")));
  EXPECT_EQ(gtext_typed_component_set(t, GTEXT_TYPED_SLOT_X, &deg), GTEXT_CSS_E_TYPE_ERROR);
  GTEXT_Typed_Numberish l = val(h(px(7)));
  EXPECT_EQ(gtext_typed_component_set(t, GTEXT_TYPED_SLOT_X, &l), GTEXT_CSS_OK);
  EXPECT_EQ(str(t), "translate(7px, 0px)");
}

// cssTransformComponent-toMatrix.html, -2d-flattening.html, -relative-units.html
TEST(TypedTransform, ToMatrix) {
  Hold h;
  V c = nullptr;
  ASSERT_EQ(gtext_typed_translate_new(nullptr, h(px(1)), h(px(2)), h(px(3)), &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "3d:1 0 0 0 0 1 0 0 0 0 1 0 1 2 3 1");
  gtext_typed_component_set_is_2d(c, true);
  EXPECT_EQ(matrix_text(c), "2d:1 0 0 0 0 1 0 0 0 0 1 0 1 2 0 1") << "flattened when told it is 2D";
  GTEXT_Typed_Numberish n1 = num(1), n2 = num(2), n3 = num(3);
  ASSERT_EQ(gtext_typed_scale_new(nullptr, &n1, &n2, &n3, &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "3d:1 0 0 0 0 2 0 0 0 0 3 0 0 0 0 1");
  gtext_typed_component_set_is_2d(c, true);
  EXPECT_EQ(matrix_text(c), "2d:1 0 0 0 0 2 0 0 0 0 1 0 0 0 0 1");
  ASSERT_EQ(gtext_typed_rotate_new(nullptr, h(unit(90, "deg")), &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "2d:0 1 0 0 -1 0 0 0 0 0 1 0 0 0 0 1");
  ASSERT_EQ(gtext_typed_rotate3d_new(nullptr, &n1, &n2, &n3, h(unit(90, "deg")), &c), GTEXT_CSS_OK);
  h(c);
  gtext_typed_component_set_is_2d(c, true);
  EXPECT_EQ(matrix_text(c), "2d:0 1 0 0 -1 0 0 0 0 0 1 0 0 0 0 1") << "rotate3d flattened is a rotation about z";
  ASSERT_EQ(gtext_typed_skew_new(nullptr, GTEXT_TYPED_SKEWX, h(unit(45, "deg")), nullptr, &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "2d:1 0 0 0 1 1 0 0 0 0 1 0 0 0 0 1");
  GTEXT_Typed_Numberish z0 = num(0);
  ASSERT_EQ(gtext_typed_rotate3d_new(nullptr, &z0, &z0, &z0, h(unit(90, "deg")), &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "3d:1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1") << "a zero axis is no rotation";
  ASSERT_EQ(gtext_typed_skew_new(nullptr, GTEXT_TYPED_SKEW, h(unit(45, "deg")), h(unit(0, "deg")), &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "2d:1 0 0 0 1 1 0 0 0 0 1 0 0 0 0 1") << "ax is the x skew";
  ASSERT_EQ(gtext_typed_skew_new(nullptr, GTEXT_TYPED_SKEW, h(unit(0, "deg")), h(unit(45, "deg")), &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "2d:1 1 0 0 0 1 0 0 0 0 1 0 0 0 0 1") << "ay is the y skew";
  ASSERT_EQ(gtext_typed_skew_new(nullptr, GTEXT_TYPED_SKEWY, h(unit(45, "deg")), nullptr, &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "2d:1 1 0 0 0 1 0 0 0 0 1 0 0 0 0 1");
  for (double len : {10.0, 1.0, 0.5, 0.0, -10.0}) {
    ASSERT_EQ(gtext_typed_perspective_new(nullptr, h(px(len)), &c), GTEXT_CSS_OK);
    h(c);
    const std::string want = len >= 1 ? std::string("3d:1 0 0 0 0 1 0 0 0 0 1 ") + (len == 10 ? "-0.1" : "-1") + " 0 0 0 1" : "3d:1 0 0 0 0 1 0 0 0 0 1 -1 0 0 0 1";
    EXPECT_EQ(matrix_text(c), want) << len;
  }
  double m16[16];
  for (int i = 0; i < 16; i++) {
    m16[i] = i + 1;
  }
  ASSERT_EQ(gtext_typed_matrix_new(nullptr, m16, false, nullptr, &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "3d:1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16");
  gtext_typed_component_set_is_2d(c, true);
  EXPECT_EQ(matrix_text(c), "2d:1 2 0 0 5 6 0 0 0 0 1 0 13 14 0 1") << "[1, 2, 5, 6, 13, 14]";
  // relative units have no matrix
  ASSERT_EQ(gtext_typed_translate_new(nullptr, h(px(1)), h(unit(1, "em")), nullptr, &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "<TypeError>");
  ASSERT_EQ(gtext_typed_perspective_new(nullptr, h(unit(1, "em")), &c), GTEXT_CSS_OK);
  h(c);
  EXPECT_EQ(matrix_text(c), "<TypeError>");
}

// cssTransformValue-toMatrix.html: the components multiply in order.
TEST(TypedTransform, AValueMultipliesItsComponents) {
  Hold h;
  V a = nullptr, b = nullptr, v = nullptr;
  ASSERT_EQ(gtext_typed_translate_new(nullptr, h(px(10)), h(px(20)), nullptr, &a), GTEXT_CSS_OK);
  h(a);
  GTEXT_Typed_Numberish two = num(2);
  ASSERT_EQ(gtext_typed_scale_new(nullptr, &two, &two, nullptr, &b), GTEXT_CSS_OK);
  h(b);
  V parts[2] = {a, b};
  ASSERT_EQ(gtext_typed_transform_new(nullptr, parts, 2, &v), GTEXT_CSS_OK);
  h(v);
  // translate then scale: a point is scaled, then moved
  EXPECT_EQ(matrix_text(v), "2d:2 0 0 0 0 2 0 0 0 0 1 0 10 20 0 1");
  V parts2[2] = {b, a};
  V w = nullptr;
  ASSERT_EQ(gtext_typed_transform_new(nullptr, parts2, 2, &w), GTEXT_CSS_OK);
  h(w);
  EXPECT_EQ(matrix_text(w), "2d:2 0 0 0 0 2 0 0 0 0 1 0 20 40 0 1");
}

// stylevalue-normalization/transformvalue-normalization.tentative.html: "reify a <transform-list>"
TEST(TypedTransform, ReifyTheTransformProperty) {
  EXPECT_EQ(reify_transform("none"), "CSSKeywordValue(none)");
  EXPECT_EQ(reify_transform("matrix(1, 2, 3, 4, 5, 6)"), "CSSTransformValue(matrix(1, 2, 3, 4, 5, 6))");
  EXPECT_EQ(reify_transform("matrix3d(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16)"), "CSSTransformValue(matrix3d(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16))");
  EXPECT_EQ(reify_transform("translate(1px)"), "CSSTransformValue(translate(1px, 0px))");
  EXPECT_EQ(reify_transform("translate(1%, 1px)"), "CSSTransformValue(translate(1%, 1px))");
  EXPECT_EQ(reify_transform("translateX(1%)"), "CSSTransformValue(translate(1%, 0px))");
  EXPECT_EQ(reify_transform("translateY(1px)"), "CSSTransformValue(translate(0px, 1px))");
  EXPECT_EQ(reify_transform("translate3d(1px, 2%, 3px)"), "CSSTransformValue(translate3d(1px, 2%, 3px))");
  EXPECT_EQ(reify_transform("translateZ(1px)"), "CSSTransformValue(translate3d(0px, 0px, 1px))");
  EXPECT_EQ(reify_transform("scale(2)"), "CSSTransformValue(scale(2, 2))") << "a value of a declaration is written as the CSSOM writes it: both factors";
  EXPECT_EQ(reify_transform("scale(2, 3)"), "CSSTransformValue(scale(2, 3))");
  EXPECT_EQ(reify_transform("scaleX(2)"), "CSSTransformValue(scale(2, 1))");
  EXPECT_EQ(reify_transform("scaleY(2)"), "CSSTransformValue(scale(1, 2))");
  EXPECT_EQ(reify_transform("scale3d(1, 2, 3)"), "CSSTransformValue(scale3d(1, 2, 3))");
  EXPECT_EQ(reify_transform("scaleZ(3)"), "CSSTransformValue(scale3d(1, 1, 3))");
  EXPECT_EQ(reify_transform("rotate(90deg)"), "CSSTransformValue(rotate(90deg))");
  EXPECT_EQ(reify_transform("rotate(0)"), "CSSTransformValue(rotate(0deg))") << "a unitless zero is an angle of 0deg";
  EXPECT_EQ(reify_transform("rotate3d(1, 2, 3, 90deg)"), "CSSTransformValue(rotate3d(1, 2, 3, 90deg))");
  EXPECT_EQ(reify_transform("rotateX(90deg)"), "CSSTransformValue(rotate3d(1, 0, 0, 90deg))");
  EXPECT_EQ(reify_transform("rotateY(90deg)"), "CSSTransformValue(rotate3d(0, 1, 0, 90deg))");
  EXPECT_EQ(reify_transform("rotateZ(90deg)"), "CSSTransformValue(rotate3d(0, 0, 1, 90deg))");
  EXPECT_EQ(reify_transform("skew(90deg)"), "CSSTransformValue(skew(90deg))");
  EXPECT_EQ(reify_transform("skew(90deg, 45deg)"), "CSSTransformValue(skew(90deg, 45deg))");
  EXPECT_EQ(reify_transform("skewX(90deg)"), "CSSTransformValue(skewX(90deg))");
  EXPECT_EQ(reify_transform("skewY(90deg)"), "CSSTransformValue(skewY(90deg))");
  EXPECT_EQ(reify_transform("perspective(1px)"), "CSSTransformValue(perspective(1px))");
  EXPECT_EQ(reify_transform("perspective(none)"), "CSSTransformValue(perspective(none))");
  EXPECT_EQ(reify_transform("translate(1px, 2px) rotate(90deg) scale(2)"), "CSSTransformValue(translate(1px, 2px) rotate(90deg) scale(2, 2))");
  EXPECT_EQ(reify_transform("translate(calc(1px + 2em), 0px)"), "CSSTransformValue(translate(calc(1px + 2em), 0px))");
}

// Failing every allocation in turn.
TEST(TypedTransform, EveryAllocationMayFail) {
  for (size_t n = 1; n < 400; n++) {
    FaultAllocator fa;
    fa.arm(n);
    GTEXT_CSS_Status st = GTEXT_CSS_OK;
    V x = nullptr, y = nullptr, t = nullptr, r = nullptr, v = nullptr;
    std::string s;
    st = gtext_typed_unit_new(&fa.alloc, 1, "px", 2, &x);
    if (st == GTEXT_CSS_OK) {
      st = gtext_typed_unit_new(&fa.alloc, 2, "px", 2, &y);
    }
    if (st == GTEXT_CSS_OK) {
      st = gtext_typed_translate_new(&fa.alloc, x, y, nullptr, &t);
    }
    if (st == GTEXT_CSS_OK) {
      GTEXT_Typed_Numberish a = num(1), b = num(2), c = num(3);
      V angle = nullptr;
      st = gtext_typed_unit_new(&fa.alloc, 90, "deg", 3, &angle);
      if (st == GTEXT_CSS_OK) {
        st = gtext_typed_rotate3d_new(&fa.alloc, &a, &b, &c, angle, &r);
      }
      gtext_typed_release(angle);
    }
    if (st == GTEXT_CSS_OK) {
      V parts[2] = {t, r};
      st = gtext_typed_transform_new(&fa.alloc, parts, 2, &v);
    }
    if (st == GTEXT_CSS_OK) {
      char * out = nullptr;
      size_t len = 0;
      st = gtext_typed_to_string(v, &out, &len);
      if (st == GTEXT_CSS_OK) {
        s.assign(out, len);
        gtext_typed_string_free(&fa.alloc, out);
      }
    }
    if (st == GTEXT_CSS_OK) {
      double m[16];
      bool two = false;
      st = gtext_typed_to_matrix(v, m, &two);
    }
    const bool failed = fa.failed;
    fa.disarm();
    gtext_typed_release(v);
    gtext_typed_release(r);
    gtext_typed_release(t);
    gtext_typed_release(x);
    gtext_typed_release(y);
    EXPECT_TRUE(fa.live.empty()) << n << ": " << fa.live.size() << " left";
    if (!failed) {
      EXPECT_EQ(st, GTEXT_CSS_OK);
      EXPECT_EQ(s, "translate(1px, 2px) rotate3d(1, 2, 3, 90deg)");
      break;
    }
    EXPECT_EQ(st, GTEXT_CSS_E_OOM) << n;
  }
}
