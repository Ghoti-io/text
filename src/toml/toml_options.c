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
 * @file toml_options.c
 * @brief The TOML module's default options.
 */

#include <string.h>

#include "toml_internal.h"

GTEXT_TOML_Parse_Options gtext_toml_parse_options_default(void) {
  GTEXT_TOML_Parse_Options opts;
  opts.allocator = NULL;
  /* 256, as the YAML module's default is. Deep enough that no document a
   * person wrote reaches it, shallow enough that a hostile one is refused
   * before it has allocated much. */
  opts.max_depth = 256;
  /* 64 MiB, as the JSON and YAML modules' defaults are. It was no limit, so a
   * caller who left the options alone had no bound on hostile input. */
  opts.max_total_bytes = (size_t) 64 * 1024 * 1024;
  /* The released specification, which is also what the oracle reads. 1.1.0 is
   * a draft; a default that tracked it would mean this module's answer to
   * "is this a TOML document" changed with somebody else's unreleased work. */
  opts.version = GTEXT_TOML_VERSION_1_0_0;
  /* A comment is not part of TOML's data model, so the caller who asked to
   * read a document did not ask for these; keeping them costs an allocation
   * per commented statement and is what gtext_toml_read_events() and the
   * tree's comment accessors are for. */
  opts.retain_comments = false;
  return opts;
}

GTEXT_TOML_Parse_Options toml_parse_options_effective(
    const GTEXT_TOML_Parse_Options * opts) {
  const GTEXT_TOML_Parse_Options defaults = gtext_toml_parse_options_default();
  GTEXT_TOML_Parse_Options effective = opts ? *opts : defaults;
  if (!effective.max_depth) effective.max_depth = defaults.max_depth;
  if (!effective.max_total_bytes) {
    effective.max_total_bytes = defaults.max_total_bytes;
  }
  return effective;
}

GTEXT_TOML_Write_Options gtext_toml_write_options_default(void) {
  GTEXT_TOML_Write_Options opts;
  /* Zeroed first, then every field said out loud. Setting each by hand alone
   * is correct only until the next field is added, and the YAML writer read
   * two uninitialised pointers off the stack that way; the explicit
   * assignments stay because a default worth documenting is worth writing
   * down. */
  memset(&opts, 0, sizeof(opts));
  opts.allocator = NULL;
  /* Reproduce what was read rather than impose a shape. TOML gives a table two
   * spellings and calls neither canonical, so the writer's job on a document
   * that came from a file is to give it back recognisable; a caller who wants
   * one shape says which. */
  opts.table_style = GTEXT_TOML_TABLE_STYLE_AS_READ;
  opts.datetime = NULL;
  /* v1.0.0 spellings, which every reader accepts. Each bit here makes the
   * output unreadable to one, so this is a caller's decision and not a
   * default. */
  opts.spellings = GTEXT_TOML_SPELL_1_0_0_ONLY;
  return opts;
}
