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
 * CSS Typed OM, CSSColorValue and its subclasses (css_typed.h): the rectification of the channels, the constructors and setters, and CSSColorValue.parse(). The rows are those of the pinned
 * web-platform-tests pages stylevalue-subclasses/css{ColorValue,RGB,HSL,HWB,Lab,LCH,OKLab,OKLCH}.html.
 */

#include <cmath>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <ghoti.io/text/css.h>

#include "markup_test_support.h"

namespace {

using V = GTEXT_Typed_Value *;
using C = GTEXT_Typed_Channel;

V unit(double n, const char * u) {
  V v = nullptr;
  EXPECT_EQ(gtext_typed_unit_new(nullptr, n, u, strlen(u), &v), GTEXT_CSS_OK);
  return v;
}

C num(double n) {
  return {GTEXT_TYPED_CHANNEL_NUMBER, n, nullptr, 0, nullptr};
}
C str(const char * s) {
  return {GTEXT_TYPED_CHANNEL_STRING, 0, s, strlen(s), nullptr};
}
C val(V v) {
  return {GTEXT_TYPED_CHANNEL_VALUE, 0, nullptr, 0, v};
}

std::string text(V v) {
  char * s = nullptr;
  size_t n = 0;
  EXPECT_EQ(gtext_typed_to_string(v, &s, &n), GTEXT_CSS_OK);
  std::string out(s, n);
  gtext_typed_string_free(nullptr, s);
  return out;
}

const char * err(GTEXT_CSS_Status st) {
  return gtext_typed_error_name(st) ? gtext_typed_error_name(st) : "?";
}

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

/// A color made from the channels, as its text or the name of the error.
std::string made(GTEXT_Typed_Kind kind, const C & a, const C & b, const C & c, const C * alpha = nullptr) {
  V v = nullptr;
  const GTEXT_CSS_Status st = gtext_typed_color_new(nullptr, kind, &a, &b, &c, alpha, &v);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + err(st) + ">";
  }
  const std::string out = text(v);
  gtext_typed_release(v);
  return out;
}

std::string parsed(const std::string & css) {
  V v = nullptr;
  const GTEXT_CSS_Status st = gtext_typed_color_parse(nullptr, css.data(), css.size(), &v);
  if (st != GTEXT_CSS_OK) {
    return std::string("<") + err(st) + ">";
  }
  const char * kind = "?";
  switch (gtext_typed_kind(v)) {
  case GTEXT_TYPED_RGB: kind = "CSSRGB"; break;
  case GTEXT_TYPED_HSL: kind = "CSSHSL"; break;
  case GTEXT_TYPED_HWB: kind = "CSSHWB"; break;
  case GTEXT_TYPED_LAB: kind = "CSSLab"; break;
  case GTEXT_TYPED_LCH: kind = "CSSLCH"; break;
  case GTEXT_TYPED_OKLAB: kind = "CSSOKLab"; break;
  case GTEXT_TYPED_OKLCH: kind = "CSSOKLCH"; break;
  case GTEXT_TYPED_COLOR: kind = "CSSColor"; break;
  case GTEXT_TYPED_KEYWORD: kind = "CSSKeywordValue"; break;
  case GTEXT_TYPED_STYLE: kind = "CSSStyleValue"; break;
  default: break;
  }
  const std::string out = std::string(kind) + "(" + text(v) + ")";
  gtext_typed_release(v);
  return out;
}

}  // namespace

// cssRGB.html
TEST(TypedColor, RGBChannelsAreRectified) {
  Hold h;
  EXPECT_EQ(made(GTEXT_TYPED_RGB, num(0.5), num(0.2), num(0.3), nullptr), "rgb(50% 20% 30%)") << "a number is a percentage of 100 times its value";
  C n73 = val(h(unit(73, "number"))), p91 = val(h(unit(91, "percent")));
  C half = num(0.5);
  EXPECT_EQ(made(GTEXT_TYPED_RGB, half, n73, p91), "rgb(50% 73 91%)");
  C a = num(0.4);
  EXPECT_EQ(made(GTEXT_TYPED_RGB, half, n73, p91, &a), "rgb(50% 73 91% / 40%)");
  C zero = num(0);
  // the channels that are not a number, a percentage or none
  C deg = val(h(unit(1, "deg")));
  EXPECT_EQ(made(GTEXT_TYPED_RGB, deg, zero, zero), "<SyntaxError>");
  EXPECT_EQ(made(GTEXT_TYPED_RGB, zero, deg, zero), "<SyntaxError>");
  EXPECT_EQ(made(GTEXT_TYPED_RGB, zero, zero, deg), "<SyntaxError>");
  EXPECT_EQ(made(GTEXT_TYPED_RGB, zero, zero, zero, &deg), "<SyntaxError>");
  C px = val(h(unit(1, "px")));
  V sum = nullptr;
  GTEXT_Typed_Numberish pxn[1] = {{0, px.value}};
  ASSERT_EQ(gtext_typed_math_new(nullptr, GTEXT_TYPED_SUM, pxn, 1, &sum), GTEXT_CSS_OK);
  h(sum);
  C sumc = val(sum);
  EXPECT_EQ(made(GTEXT_TYPED_RGB, sumc, zero, zero), "<SyntaxError>") << "a calculation that does not match <number>";
  C calc = str("calc(10 + 10%)");
  EXPECT_EQ(made(GTEXT_TYPED_RGB, calc, zero, zero), "<SyntaxError>") << "a string is a keyword, and only none is one";
  EXPECT_EQ(made(GTEXT_TYPED_RGB, zero, zero, zero, nullptr), "rgb(0% 0% 0%)");
  C none = str("none");
  EXPECT_EQ(made(GTEXT_TYPED_RGB, none, zero, zero), "rgb(none 0% 0%)");
  C NONE = str("NONE");
  EXPECT_EQ(made(GTEXT_TYPED_RGB, NONE, zero, zero), "rgb(NONE 0% 0%)") << "ASCII case-insensitive";
  C one = val(h(unit(1, "number")));
  EXPECT_EQ(made(GTEXT_TYPED_RGB, zero, zero, zero, &one), "<SyntaxError>") << "an alpha is a percentage";
  // a missing channel is none of them
  V v = nullptr;
  EXPECT_EQ(gtext_typed_color_new(nullptr, GTEXT_TYPED_RGB, nullptr, &zero, &zero, nullptr, &v), GTEXT_CSS_E_SYNTAX);
  // sums, products, minimums and maximums of percentages are accepted
  GTEXT_Typed_Numberish two[2] = {{0, h(unit(10, "percent"))}, {0, h(unit(20, "percent"))}};
  V s2 = nullptr, mx = nullptr, mn = nullptr;
  ASSERT_EQ(gtext_typed_math_new(nullptr, GTEXT_TYPED_SUM, two, 2, &s2), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_typed_math_new(nullptr, GTEXT_TYPED_MAX, two, 2, &mx), GTEXT_CSS_OK);
  ASSERT_EQ(gtext_typed_math_new(nullptr, GTEXT_TYPED_MIN, two, 2, &mn), GTEXT_CSS_OK);
  h(s2);
  h(mx);
  h(mn);
  for (V m : {s2, mx, mn}) {
    C c = val(m);
    EXPECT_NE(made(GTEXT_TYPED_RGB, c, zero, zero).find("rgb("), std::string::npos) << text(m);
  }
}

TEST(TypedColor, SettersRectifyAndKeepTheOldValueOnAnError) {
  Hold h;
  C zero = num(0), a0 = num(0);
  V v = nullptr;
  ASSERT_EQ(gtext_typed_color_new(nullptr, GTEXT_TYPED_RGB, &zero, &zero, &zero, &a0, &v), GTEXT_CSS_OK);
  h(v);
  C deg = val(h(unit(1, "deg")));
  EXPECT_EQ(gtext_typed_color_set(v, 0, &deg), GTEXT_CSS_E_SYNTAX);
  EXPECT_EQ(text(gtext_typed_color_get(v, 0)), "0%");
  C n = num(0.25);
  EXPECT_EQ(gtext_typed_color_set(v, 1, &n), GTEXT_CSS_OK);
  EXPECT_EQ(text(v), "rgb(0% 25% 0% / 0%)");
  C one = val(h(unit(1, "number")));
  EXPECT_EQ(gtext_typed_color_set(v, 3, &one), GTEXT_CSS_E_SYNTAX) << "alpha";
}

// cssHSL.html, cssHWB.html, cssLab.html, cssLCH.html, cssOKLab.html, cssOKLCH.html
TEST(TypedColor, HueLightnessAndTheOthers) {
  Hold h;
  C deg = val(h(unit(180, "deg"))), rad = val(h(unit(1, "rad"))), grad = val(h(unit(81, "grad")));
  C half = num(0.5), zero = num(0);
  EXPECT_EQ(made(GTEXT_TYPED_HSL, deg, half, half), "hsl(180deg 50% 50%)");
  EXPECT_EQ(made(GTEXT_TYPED_HWB, rad, half, half), "hwb(1rad 50% 50%)");
  EXPECT_EQ(made(GTEXT_TYPED_HWB, grad, half, half), "hwb(81grad 50% 50%)");
  C n180 = num(180);
  EXPECT_EQ(made(GTEXT_TYPED_HSL, n180, half, half), "hsl(180deg 50% 50%)") << "a number is degrees for a CSSColorAngle";
  EXPECT_EQ(made(GTEXT_TYPED_HWB, n180, zero, zero), "<TypeError>") << "the hue of a CSSHWB is a CSSNumericValue by its IDL";
  C px = val(h(unit(1, "px")));
  EXPECT_EQ(made(GTEXT_TYPED_HWB, px, zero, zero), "<SyntaxError>");
  EXPECT_EQ(made(GTEXT_TYPED_HSL, px, zero, zero), "<SyntaxError>") << "the draft's last step says TypeError; the pinned pages say SyntaxError";
  EXPECT_EQ(made(GTEXT_TYPED_HWB, zero, zero, zero), "<TypeError>");
  C p50 = val(h(unit(50, "percent"))), l27 = val(h(unit(27, "percent"))), n7 = num(7), n8 = val(h(unit(8, "number")));
  EXPECT_EQ(made(GTEXT_TYPED_LAB, l27, n7, n8), "lab(27% 7 8)");
  EXPECT_EQ(made(GTEXT_TYPED_LAB, half, zero, zero), "lab(50% 0 0)");
  EXPECT_EQ(made(GTEXT_TYPED_LAB, px, zero, zero), "<SyntaxError>");
  EXPECT_EQ(made(GTEXT_TYPED_LAB, deg, zero, zero), "<SyntaxError>");
  EXPECT_EQ(made(GTEXT_TYPED_OKLAB, p50, n7, n8), "oklab(50% 7 8)");
  C seven_tenths = num(0.7), eight = num(8);
  EXPECT_EQ(made(GTEXT_TYPED_LCH, l27, seven_tenths, eight), "lch(27% 70% 8deg)");
  EXPECT_EQ(made(GTEXT_TYPED_OKLCH, l27, seven_tenths, eight), "oklch(27% 70% 8deg)");
}

TEST(TypedColor, ColorFunction) {
  Hold h;
  C space = str("display-p3"), a = num(0.1), b = num(0.2), c = num(0.3);
  C ch[3] = {a, b, c};
  V v = nullptr;
  ASSERT_EQ(gtext_typed_color_function_new(nullptr, &space, ch, 3, nullptr, &v), GTEXT_CSS_OK);
  h(v);
  EXPECT_EQ(text(v), "color(display-p3 10% 20% 30%)");
  EXPECT_EQ(gtext_typed_color_channel_count(v), 3u);
  EXPECT_EQ(text(gtext_typed_color_space(v)), "display-p3");
  C a2 = num(0.5);
  EXPECT_EQ(gtext_typed_color_set(v, 3, &a2), GTEXT_CSS_OK);
  EXPECT_EQ(text(v), "color(display-p3 10% 20% 30% / 50%)");
  C d = num(0.4);
  EXPECT_EQ(gtext_typed_color_channel_set(v, 3, &d), GTEXT_CSS_OK) << "an append";
  EXPECT_EQ(gtext_typed_color_channel_count(v), 4u);
  EXPECT_EQ(gtext_typed_color_channel_set(v, 6, &d), GTEXT_CSS_E_RANGE_ERROR);
  EXPECT_EQ(gtext_typed_color_channel_delete(v, 0), GTEXT_CSS_OK);
  EXPECT_EQ(text(v), "color(display-p3 20% 30% 40% / 50%)");
  C srgb = str("srgb");
  EXPECT_EQ(gtext_typed_color_set_space(v, &srgb), GTEXT_CSS_OK);
  EXPECT_EQ(text(gtext_typed_color_space(v)), "srgb");
  C bad = val(h(unit(1, "px")));
  EXPECT_EQ(gtext_typed_color_channel_set(v, 0, &bad), GTEXT_CSS_E_SYNTAX);
  EXPECT_EQ(gtext_typed_color_function_new(nullptr, &bad, ch, 3, nullptr, &v), GTEXT_CSS_E_TYPE_ERROR) << "a color space is a keyword";
}

// cssColorValue.html
TEST(TypedColor, Parse) {
  EXPECT_EQ(parsed("rgb(255,255,255)"), "CSSRGB(rgb(255 255 255))");
  EXPECT_EQ(parsed("rgba(100,255,255, 1)"), "CSSRGB(rgb(100 255 255))") << "an alpha of 1 is 100%";
  EXPECT_EQ(parsed("rgba(100,255,255, 0.5)"), "CSSRGB(rgb(100 255 255 / 50%))");
  EXPECT_EQ(parsed("#00bfff"), "CSSRGB(rgb(0 191 255))");
  EXPECT_EQ(parsed("hsl(195, 100%, 50%)"), "CSSHSL(hsl(195deg 100% 50%))");
  EXPECT_EQ(parsed("hsla(123, 100%, 20%, .5)"), "CSSHSL(hsl(123deg 100% 20% / 50%))");
  EXPECT_EQ(parsed("hwb(200 31% 38%)"), "CSSHWB(hwb(200deg 31% 38%))");
  EXPECT_EQ(parsed("hwb(200 31% 38% / 0.5)"), "CSSHWB(hwb(200deg 31% 38% / 50%))");
  EXPECT_EQ(parsed("blue"), "CSSRGB(rgb(0 0 255))");
  EXPECT_EQ(parsed("transparent"), "CSSRGB(rgb(0 0 0 / 0%))");
  EXPECT_EQ(parsed("lab(50% 20 30)"), "CSSLab(lab(50% 20 30))");
  EXPECT_EQ(parsed("oklch(60% 0.2 120deg)"), "CSSOKLCH(oklch(60% 0.2 120deg))");
  EXPECT_EQ(parsed("color(display-p3 1 0.5 0)"), "CSSColor(color(display-p3 1 0.5 0))");
  EXPECT_EQ(parsed("rgb(none 0 0)"), "CSSRGB(rgb(none 0 0))");
  EXPECT_EQ(parsed("rgb(calc(1 + 2) 0 0)"), "CSSRGB(rgb(3 0 0))") << "a calculation of numbers is its simplified value";
  EXPECT_EQ(parsed("lch(50% 20 120)"), "CSSLCH(lch(50% 20 120deg))") << "a hue written as a number is degrees";
  EXPECT_EQ(parsed("color-mix(in srgb, red, blue)"), "CSSStyleValue(color-mix(in srgb, red, blue))") << "no class";
  EXPECT_EQ(parsed("rgb(from red r g b)"), "CSSStyleValue(rgb(from red r g b))") << "a relative color: no class";
  // the system colors and currentcolor are keywords (lower case)
  EXPECT_EQ(parsed("GrayText"), "CSSKeywordValue(graytext)");
  EXPECT_EQ(parsed("Canvas"), "CSSKeywordValue(canvas)");
  EXPECT_EQ(parsed("currentColor"), "CSSKeywordValue(currentcolor)");
  for (const char * bad : {"abcdef", "--foo", "--bar", "abc()", "initial", "inherit", "unset", "revert", "revert-layer", "", "red blue", "1px"}) {
    EXPECT_EQ(parsed(bad), "<SyntaxError>") << bad;
  }
}

TEST(TypedColor, EveryAllocationMayFail) {
  const char * rows[] = {"rgba(100,255,255, 0.5)", "hsl(195, 100%, 50%)", "color(display-p3 1 0.5 0)", "blue", "color-mix(in srgb, red, blue)", "rgb(calc(1 + 2) 0 0)"};
  for (const char * row : rows) {
    size_t failures = 0;
    for (size_t n = 1; n < 2000; n++) {
      FaultAllocator fa;
      V v = nullptr;
      fa.arm(n);
      GTEXT_CSS_Status st = gtext_typed_color_parse(&fa.alloc, row, strlen(row), &v);
      std::string s;
      if (st == GTEXT_CSS_OK) {
        char * out = nullptr;
        size_t len = 0;
        st = gtext_typed_to_string(v, &out, &len);
        if (st == GTEXT_CSS_OK) {
          s.assign(out, len);
          gtext_typed_string_free(&fa.alloc, out);
        }
      }
      const bool failed = fa.failed;
      fa.disarm();
      gtext_typed_release(v);
      EXPECT_TRUE(fa.live.empty()) << row << " " << n << ": " << fa.live.size() << " left";
      if (!failed) {
        EXPECT_EQ(st, GTEXT_CSS_OK) << row;
        break;
      }
      failures++;
      EXPECT_EQ(st, GTEXT_CSS_E_OOM) << row << " " << n;
    }
    EXPECT_GT(failures, 0u) << row;
  }
}
