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
 * JSON Patch (RFC 6902) and JSON Merge Patch (RFC 7386) operations on JSON DOM.
 *
 * This header provides functions for applying JSON Patch and JSON Merge Patch
 * operations to JSON DOM trees.
 *
 * JSON Patch (RFC 6902) allows modifying JSON documents using a sequence of
 * operations (add, remove, replace, move, copy, test).
 *
 * JSON Merge Patch (RFC 7386) allows modifying JSON documents by merging a
 * patch document into a target document recursively.
 */

#ifndef GHOTI_IO_GTEXT_JSON_JSON_PATCH_H
#define GHOTI_IO_GTEXT_JSON_JSON_PATCH_H

#include <ghoti.io/text/json/json_core.h>
#include <ghoti.io/text/macros.h>
#include <stddef.h>


#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Apply a JSON Patch to a JSON DOM tree
 *
 * Applies a sequence of patch operations to a JSON value. The patch
 * is represented as a JSON array of operation objects. Operations
 * are applied in order, and if any operation fails, the entire patch
 * application fails (atomicity).
 *
 * JSON Patch format (RFC 6902):
 * - Patch is a JSON array of operation objects
 * - Each operation has an "op" field (add, remove, replace, move, copy, test)
 * - Each operation has a "path" field (JSON Pointer, RFC 6901)
 * - Operations may have "from", "value" fields as needed
 *
 * Operation types:
 * - "add": Add a value at path (replaces if exists, inserts into arrays)
 * - "remove": Remove value at path (must exist)
 * - "replace": Replace value at path (must exist)
 * - "move": Move value from "from" to "path" (from must exist, from != path
 * prefix)
 * - "copy": Copy value from "from" to "path" (from must exist)
 * - "test": Test that value at path equals "value" (fails if not equal)
 *
 * @param root Root JSON value to apply patch to (must not be NULL)
 * @param patch_array JSON array of patch operations (must not be NULL, must be
 * GTEXT_JSON_ARRAY)
 * @param err Error output structure (can be NULL if error details not needed)
 * @return GTEXT_JSON_OK on success, error code on failure
 */
GTEXT_API GTEXT_JSON_Status gtext_json_patch_apply(GTEXT_JSON_Value * root,
    const GTEXT_JSON_Value * patch_array, GTEXT_JSON_Error * err);

/**
 * @brief gtext_json_patch_apply() with its own limit on copying
 *
 * A "copy" operation can double the document, so what the copies of one patch
 * create is limited: each value copied counts 64, plus the length of its
 * strings, numbers and member names. A patch that would pass the limit is
 * refused with GTEXT_JSON_E_LIMIT and the document is left as it was.
 * gtext_json_patch_apply() allows 67,108,864.
 *
 * @param root As gtext_json_patch_apply()
 * @param patch_array As gtext_json_patch_apply()
 * @param max_copied The limit: 0 for the default, SIZE_MAX for none
 * @param err As gtext_json_patch_apply()
 * @return As gtext_json_patch_apply()
 */
GTEXT_API GTEXT_JSON_Status gtext_json_patch_apply_with_limit(
    GTEXT_JSON_Value * root, const GTEXT_JSON_Value * patch_array,
    size_t max_copied, GTEXT_JSON_Error * err);

/**
 * @brief Apply a JSON Merge Patch to a JSON DOM tree
 *
 * Applies a JSON Merge Patch (RFC 7386) to a JSON value. The patch document
 * is merged recursively into the target document.
 *
 * JSON Merge Patch semantics (RFC 7386):
 * - If the patch is not an object, it replaces the target entirely
 * - If the patch is an object:
 *   - If the target is not an object, it is treated as an empty object first
 *   - For each member in the patch:
 *     - If the value is null, the member is removed from the target
 *     - If the value is non-null, it is recursively merged into the target
 * - Arrays are replaced entirely (not merged)
 *
 * Examples:
 * - Target: {"a":"b"}, Patch: {"a":"c"} -> Result: {"a":"c"}
 * - Target: {"a":"b"}, Patch: {"b":"c"} -> Result: {"a":"b","b":"c"}
 * - Target: {"a":"b"}, Patch: {"a":null} -> Result: {}
 * - Target: {"a":["b"]}, Patch: {"a":"c"} -> Result: {"a":"c"}
 * - Target: ["a","b"], Patch: ["c","d"] -> Result: ["c","d"]
 * - Target: {"a":"foo"}, Patch: null -> Result: null
 *
 * @param target Target JSON value to apply patch to (must not be NULL)
 * @param patch Patch JSON value to merge into target (must not be NULL)
 * @param err Error output structure (can be NULL if error details not needed)
 * @return GTEXT_JSON_OK on success, error code on failure
 */
GTEXT_API GTEXT_JSON_Status gtext_json_merge_patch(GTEXT_JSON_Value * target,
    const GTEXT_JSON_Value * patch, GTEXT_JSON_Error * err);

#ifdef __cplusplus
}
#endif

#endif // GHOTI_IO_GTEXT_JSON_JSON_PATCH_H
