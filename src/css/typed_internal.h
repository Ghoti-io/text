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

#ifndef GHOTI_IO_GTEXT_SRC_CSS_TYPED_INTERNAL_H
#define GHOTI_IO_GTEXT_SRC_CSS_TYPED_INTERNAL_H

#include <ghoti.io/text/macros.h>
#include <ghoti.io/text/css/css_math.h>
#include <ghoti.io/text/css/css_typed.h>

/// "reify a math expression" from a calculation of the math layer (typed_numeric.c).
GTEXT_INTERNAL_API GTEXT_CSS_Status typed_reify_math(const GTEXT_Allocator * allocator, const GTEXT_CSS_Math * math, GTEXT_Typed_Value ** out);

#endif
