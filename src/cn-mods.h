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
  gchar *source;     /* where it was discovered: Cyber Nexus, Amethyst, Steam… */
  gint64 size;       /* actual bytes on disk */
  gboolean personal; /* local-only overlay (never uploaded) */
} CnMod;

/* Scan @mods_dir for subdirectories containing a meta.ini. @personal_prefixes
 * is a comma-separated list of folder prefixes that should be treated as a
 * user-supplied personal overlay. Returns an empty array when nothing is
 * found. */
GPtrArray *cn_mods_scan (const gchar *mods_dir, const gchar *personal_prefixes);

/* Scan @mods_dir for subdirectories that look like mods even when no meta.ini
 * exists (e.g. Amethyst / manual installs). Folders containing meta.ini are
 * parsed the same way as cn_mods_scan(); other folders are included with
 * best-effort metadata. */
GPtrArray *cn_mods_scan_lenient (const gchar *mods_dir,
                                 const gchar *personal_prefixes,
                                 const gchar *source_label);

void cn_mods_free (GPtrArray *mods);

/* Resolve Cyber Nexus's own mods directory (never the game dir). */
gchar *cn_mods_default_dir (const gchar *steam_library, const gchar *game_path);

/* Scan Cyber Nexus mods plus known game/Amethyst locations. @amethyst_dir is
 * an optional override: either the Amethyst per-game staging folder, the
 * Amethyst staging root (containing "Cyberpunk 2077/mods"), or the Amethyst
 * config directory (containing games/Cyberpunk 2077/paths.json). */
GPtrArray *cn_mods_scan_sources (const gchar *mods_dir,
                                 const gchar *steam_library,
                                 const gchar *game_path,
                                 const gchar *amethyst_dir,
                                 const gchar *personal_prefixes);
