#pragma once

#include <glib.h>

/* One mod folder discovered on disk. */
typedef struct
{
  gchar *folder_name;
  gchar *path;
  gchar *name;
  gchar *author;
  gchar *version;
  gchar *nexus_url;
  gint64 mod_id;
  gint64 file_id;
  gchar *category;
  gint64 size;       /* actual bytes on disk */
  gboolean personal; /* local-only overlay (never uploaded) */
} CnMod;

/* Scan @mods_dir for subdirectories containing a meta.ini. @personal_prefixes
 * is a comma-separated list of folder prefixes that should be treated as a
 * user-supplied personal overlay. Returns an empty array when nothing is
 * found. */
GPtrArray *cn_mods_scan (const gchar *mods_dir, const gchar *personal_prefixes);

void cn_mods_free (GPtrArray *mods);

/* Resolve the mods directory, preferring an explicit override and then the
 * an external mod-manager <library>/Cyberpunk 2077/mods layout. */
gchar *cn_mods_default_dir (const gchar *steam_library, const gchar *game_path);
