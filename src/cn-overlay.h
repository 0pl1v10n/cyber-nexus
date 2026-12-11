#pragma once

#include "cn-mods.h"

#include <glib.h>

/* Default location of the generated local overlay manifest:
 * ~/.local/share/cyber-nexus/local-pack.json */
gchar *cn_overlay_default_path (void);

/* Write a local overlay manifest containing the personal mods from @mods.
 *
 * Only entries where CnMod.personal is TRUE are written. When @hash is TRUE,
 * each mod folder is hashed with SHA-256 so the overlay can be verified later.
 * The file is never uploaded; it documents what the user already owns. */
gboolean cn_overlay_write (const gchar *path,
                           GPtrArray *mods,
                           gboolean hash,
                           GError **error);
