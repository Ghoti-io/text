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
 * What the color files share: the entry that reads a color into an arena (used by the
 * public call and by the value matcher), the serializer, and the name tables.
 *
 * css_color.c reads colors (an explicit stack of frames, so colors nested in colors
 * are a limit and not a recursion); css_color_serialize.c writes the declared value
 * (also with an explicit stack); css_color_names.c holds the tables.
 *
 * Reference: CSS Color Modules Levels 4 and 5, Editor's Drafts (served 2026-10-22).
 */

#ifndef GHOTI_IO_GTEXT_SRC_CSS_CSS_COLOR_INTERNAL_H
#define GHOTI_IO_GTEXT_SRC_CSS_CSS_COLOR_INTERNAL_H

#include <ghoti.io/text/css/css_color.h>
#include <ghoti.io/text/macros.h>

#include "css_internal.h"
#include "css_math_internal.h"

#ifdef __cplusplus
extern "C" {
#endif

/// Whether a component value can be a color at all: an identifier, a hash, or a function of a color function's name.
bool css_color_is_candidate(const GTEXT_CSS_Component_Value * v);

/**
 * Read the color at `value` into `arena`. OK with *valid false when it is not a color. `work` receives the units of work and `nodes` the colors made (each NULL if not wanted), `where`
 * the component value where a limit was reached (NULL if not wanted).
 * `max_nesting`, `max_math_depth` and `max_math_nodes` of 0 select the defaults.
 */
GTEXT_CSS_Status css_color_build(css_arena * arena, const GTEXT_Allocator * scratch, const GTEXT_CSS_Component_Value * value,
    size_t max_nesting, size_t max_math_depth, size_t max_math_nodes, GTEXT_CSS_Color ** out, bool * valid, size_t * work,
    size_t * nodes, GTEXT_CSS_Span * where);

/// What a serialization of a color computed in an environment does besides writing it as written: `pick` is 0 or 1 to write the light or the dark color of every `light-dark()` (-1 writes it as
/// written), and `number` is asked for the value of each calculation in a channel: a true answer writes that number in its place (a calculation of an environment that has no channel keyword left,
/// such as `sibling-index()`), false writes it as written.
typedef struct {
  int pick;
  bool (*number)(void * user, const GTEXT_CSS_Color_Component * channel, double * value);
  void * user;
} css_ser_opts;

/// css_color_serialize_to() with options (NULL: none).
GTEXT_CSS_Status css_color_serialize_opts_to(const GTEXT_CSS_Color * color, const GTEXT_Allocator * alloc, size_t max_bytes, const css_ser_opts * opts, char ** out,
    size_t * out_len);

/// Serialize a color into a new buffer (NUL-terminated, from `alloc`).
GTEXT_CSS_Status css_color_serialize_to(const GTEXT_CSS_Color * color, const GTEXT_Allocator * alloc, size_t max_bytes,
    char ** out, size_t * out_len);

/// A named color: its value as 0xRRGGBB and its canonical (lower case) spelling.
bool css_color_named_lookup(const char * name, size_t length, uint32_t * rgb, const char ** canonical);
/// The default palette color (light, or dark for a dark color scheme) of a system or deprecated system color given in lower case (see css_color_names.c): r, g, b in 0 to 255; false for any other word.
bool css_color_system_default(const char * lower, size_t length, bool dark, int rgb[3]);
/// 1 for a system color, 2 for a deprecated one, 0 for neither; `lower` (of `cap` bytes) receives the keyword in lower case.
int css_color_system_lookup(const char * name, size_t length, char * lower, size_t cap);

/// The sRGB value (r, g, b in 0 to 255, alpha 0 to 1) of an hsl or hwb color given as degrees, and percentages as numbers (0 to 100).
void css_color_hsl_to_srgb(double h, double s, double l, double rgb[3]);
void css_color_hwb_to_srgb(double h, double w, double b, double rgb[3]);

/// What the computation needs to know of a color function's channels: its space, the channel keywords of its relative form, each channel's reference range (what 100% is), the clamp of a
/// literal, whether it is a hue, and how many of the channel's units make 1 in the color's own space (255 for `rgb()`: its channels are 0 to 255).
typedef struct {
  GTEXT_CSS_Color_Space space;
  const char * sym[4];
  double ref[3], lo[3], hi[3], scale[3];
  bool hue[3];
  bool srgb_family;
} css_color_fninfo;

/// Fill `info` for a color of kind FUNCTION with three components (any custom color space is refused); false otherwise.
bool css_color_fn_info(const GTEXT_CSS_Color * color, css_color_fninfo * info);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GTEXT_SRC_CSS_CSS_COLOR_INTERNAL_H
