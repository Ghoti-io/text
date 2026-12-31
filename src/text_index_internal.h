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
 * An ordered index from (owner, bytes) to a value, internal to the library.
 *
 * Duplicate detection is a question every format asks once per key, and a
 * linear scan answers it in time quadratic in the size of one mapping - which
 * the author of the document chooses. A tree rather than a hash table for the
 * same reason: an unkeyed hash has collisions its input can be built from,
 * and a balanced tree has no worst case to aim at.
 */

#ifndef GHOTI_IO_GTEXT_TEXT_INDEX_INTERNAL_H
#define GHOTI_IO_GTEXT_TEXT_INDEX_INTERNAL_H

#include <ghoti.io/text/allocator.h>
#include <ghoti.io/text/macros.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gtext_index_node gtext_index_node;

/** An index. Zero it, or call gtext_index_init(), before use. */
typedef struct {
  gtext_index_node * root;
  gtext_index_node * newest; ///< Every node, linked for release.
  const GTEXT_Allocator * alloc;
} gtext_index;

GTEXT_INTERNAL_API void gtext_index_init(
    gtext_index * index, const GTEXT_Allocator * alloc);

/** Release everything the index holds, leaving it empty and usable. */
GTEXT_INTERNAL_API void gtext_index_clear(gtext_index * index);

/** The value stored for a key, or NULL when it has none. */
GTEXT_INTERNAL_API size_t * gtext_index_find(const gtext_index * index,
    const void * owner, const void * key, size_t len);

/**
 * The value stored for a key, adding the key with @p value if it has none.
 *
 * The bytes are copied, so the caller's need not outlive the call. @p owner
 * is compared as an address only: it keeps one index apart for each of many
 * containers. @p inserted says whether the key was new. NULL means the
 * allocation failed. The returned pointer stays good until the clear.
 */
GTEXT_INTERNAL_API size_t * gtext_index_put(gtext_index * index,
    const void * owner, const void * key, size_t len, size_t value,
    bool * inserted);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GTEXT_TEXT_INDEX_INTERNAL_H
