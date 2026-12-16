#pragma once

#include <glib.h>

typedef struct
{
  gint64 mod_id;
  gint64 file_id;
  const gchar *name;        /* display / install folder name */
  const gchar *nexus_name;  /* Nexus mod title for meta.ini */
  const gchar *version;
  const gchar *author;
} CnArchiveIdentity;

/* Extract @archive into @dest, refusing absolute paths, parent traversal,
 * symlinks, hardlinks and device nodes. */
gboolean cn_archive_extract (const gchar *archive,
                             const gchar *dest,
                             GError **error);

/* Extract to a fresh temporary directory under the Cyber Nexus data dir.
 * Caller owns the returned path and should remove it recursively. */
gchar *cn_archive_extract_temp (const gchar *archive, GError **error);

/* Find the directory inside @root that contains a Cyberpunk mod layout
 * ("archive", "r6", "bin", "red4ext", or "mods"). Returns an owned absolute
 * path, or NULL when no layout marker is found. */
gchar *cn_archive_detect_root (const gchar *root);

/* Extract @archive, detect its layout, and install it below @mods_root as a
 * folder named after @identity. FOMOD installers use their default/recommended
 * selection; archives without a FOMOD are copied wholesale. On success
 * @installed_path (optional) receives the created folder. */
gboolean cn_archive_install (const gchar *archive,
                             const gchar *mods_root,
                             const CnArchiveIdentity *identity,
                             gchar **installed_path,
                             GError **error);

/* Like cn_archive_install(), but when @replace_existing is TRUE an existing
 * folder with the same name is replaced after the new archive has been
 * extracted successfully. */
gboolean cn_archive_install_ex (const gchar *archive,
                                const gchar *mods_root,
                                const CnArchiveIdentity *identity,
                                gboolean replace_existing,
                                gchar **installed_path,
                                GError **error);

/* Remove a directory tree. Returns FALSE when a file cannot be removed. */
gboolean cn_remove_tree (const gchar *path);
