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
 * The index declared in text_index_internal.h: an AVL tree.
 */

#include <stdint.h>
#include <string.h>

#include "text_index_internal.h"

struct gtext_index_node {
  gtext_index_node * child[2];
  gtext_index_node * older;
  const void * owner;
  size_t len;
  size_t value;
  int height;
  unsigned char key[];
};

/* An AVL tree of 2^64 nodes is under 93 levels. */
#define GTEXT_INDEX_MAX_HEIGHT 96

GTEXT_INTERNAL_API void gtext_index_init(
    gtext_index * index, const GTEXT_Allocator * alloc) {
  index->root = NULL;
  index->newest = NULL;
  index->alloc = alloc;
}

GTEXT_INTERNAL_API void gtext_index_clear(gtext_index * index) {
  gtext_index_node * node = index->newest;
  while (node) {
    gtext_index_node * older = node->older;
    gtext_allocator_free(index->alloc, node);
    node = older;
  }
  index->root = NULL;
  index->newest = NULL;
}

static int index_compare(const void * owner, const void * key, size_t len,
    const gtext_index_node * node) {
  if (owner != node->owner) {
    return (uintptr_t)owner < (uintptr_t)node->owner ? -1 : 1;
  }
  if (len != node->len) {
    return len < node->len ? -1 : 1;
  }
  return len ? memcmp(key, node->key, len) : 0;
}

GTEXT_INTERNAL_API size_t * gtext_index_find(const gtext_index * index,
    const void * owner, const void * key, size_t len) {
  gtext_index_node * node = index->root;
  while (node) {
    int order = index_compare(owner, key, len, node);
    if (order == 0) {
      return &node->value;
    }
    node = node->child[order > 0];
  }
  return NULL;
}

static int index_height(const gtext_index_node * node) {
  return node ? node->height : 0;
}

static void index_measure(gtext_index_node * node) {
  int left = index_height(node->child[0]);
  int right = index_height(node->child[1]);
  node->height = 1 + (left > right ? left : right);
}

/* Lift the child on side @p side above @p node. */
static gtext_index_node * index_rotate(gtext_index_node * node, int side) {
  gtext_index_node * up = node->child[side];
  node->child[side] = up->child[!side];
  up->child[!side] = node;
  index_measure(node);
  index_measure(up);
  return up;
}

static gtext_index_node * index_balance(gtext_index_node * node) {
  index_measure(node);
  int lean = index_height(node->child[1]) - index_height(node->child[0]);
  if (lean >= -1 && lean <= 1) {
    return node;
  }
  int side = lean > 0;
  gtext_index_node * heavy = node->child[side];
  if (index_height(heavy->child[!side]) > index_height(heavy->child[side])) {
    node->child[side] = index_rotate(heavy, !side);
  }
  return index_rotate(node, side);
}

GTEXT_INTERNAL_API size_t * gtext_index_put(gtext_index * index,
    const void * owner, const void * key, size_t len, size_t value,
    bool * inserted) {
  gtext_index_node ** path[GTEXT_INDEX_MAX_HEIGHT];
  size_t depth = 0;
  gtext_index_node ** link = &index->root;
  if (inserted) {
    *inserted = false;
  }
  while (*link) {
    int order = index_compare(owner, key, len, *link);
    if (order == 0) {
      return &(*link)->value;
    }
    path[depth++] = link;
    link = &(*link)->child[order > 0];
  }
  if (len > SIZE_MAX - sizeof(gtext_index_node)) {
    return NULL;
  }
  gtext_index_node * node = (gtext_index_node *)gtext_allocator_malloc(
      index->alloc, sizeof(gtext_index_node) + len);
  if (!node) {
    return NULL;
  }
  node->child[0] = NULL;
  node->child[1] = NULL;
  node->older = index->newest;
  node->owner = owner;
  node->len = len;
  node->value = value;
  node->height = 1;
  if (len) {
    memcpy(node->key, key, len);
  }
  index->newest = node;
  *link = node;
  while (depth > 0) {
    gtext_index_node ** above = path[--depth];
    *above = index_balance(*above);
  }
  if (inserted) {
    *inserted = true;
  }
  return &node->value;
}
