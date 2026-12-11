#pragma once

#include "cn-pack.h"

#include <glib.h>

/* Resolve the set of enabled mod keys for a playstyle.
 *
 * Starting from playstyle groups plus explicit mods, core mods are always
 * included, then the required-dependency closure is pulled in. Dependencies
 * that are not present in the pack are reported through @missing (owned
 * strings) instead of being silently ignored.
 *
 * @groups and @mods may be NULL or empty. The returned array and @missing
 * array are owned by the caller (free with g_ptr_array_unref). */
GPtrArray *cn_deps_resolve (CnPack *pack,
                            GPtrArray *groups,
                            GPtrArray *mods,
                            GPtrArray **missing);

/* Full resolver: also honour an explicit disabled set. Required dependencies
 * of selected mods are always pulled in; when that overrides a user disable,
 * the affected keys are reported through @reenabled (owned strings, optional).
 * Arrays may be NULL. */
GPtrArray *cn_deps_resolve_full (CnPack *pack,
                                 GPtrArray *groups,
                                 GPtrArray *mods,
                                 GPtrArray *disabled,
                                 GPtrArray **missing,
                                 GPtrArray **reenabled);

/* Return the subset of @enabled that transitively requires @key. The result
 * excludes @key itself. Used to warn before disabling a dependency. */
GPtrArray *cn_deps_dependents (CnPack *pack,
                               const gchar *key,
                               GPtrArray *enabled);

/* TRUE when @key is a required dependency reachable from @from. */
gboolean cn_deps_requires (CnPack *pack, const gchar *from, const gchar *key);
