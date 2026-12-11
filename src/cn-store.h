#pragma once

#include <glib.h>

/* A mod returned by the built-in Nexus store browser. */
typedef struct
{
  gint64 mod_id;
  gchar *name;
  gchar *author;
  gchar *summary;
  gchar *version;
  gchar *category;
  gchar *picture_url;
  gchar *updated_at;
  guint64 downloads;
  guint64 endorsements;
  gboolean adult;
} CnStoreMod;

/* One downloadable file for a store mod. */
typedef struct
{
  gint64 file_id;
  gchar *name;
  gchar *version;
  gchar *category;
  gchar *file_name;
  guint64 size;      /* bytes */
  gint64 uploaded;   /* Unix time */
  gboolean primary;
} CnStoreFile;

typedef void (*CnStoreProgressFunc) (const gchar *stage,
                                     guint64 received,
                                     guint64 total,
                                     gpointer user_data);

GPtrArray *cn_store_search (const gchar *query,
                            const gchar *sort,
                            guint count,
                            guint offset,
                            GError **error);
void cn_store_mods_free (GPtrArray *mods);

GPtrArray *cn_store_files (gint64 mod_id,
                           const gchar *api_key,
                           GError **error);
void cn_store_files_free (GPtrArray *files);

/* Best file to install: newest MAIN, then primary/optional, then newest. */
CnStoreFile *cn_store_choose_file (GPtrArray *files);

/* Full store install: pick the main file, request a direct download link,
 * download the archive, and install it below @mods_dir. Blocking; run it in
 * a worker thread. On success @installed_path and @chosen_file are owned. */
gboolean cn_store_install (gint64 mod_id,
                           const gchar *display_name,
                           const gchar *author,
                           const gchar *version,
                           const gchar *mods_dir,
                           const gchar *downloads_dir,
                           const gchar *api_key,
                           CnStoreProgressFunc progress,
                           gpointer user_data,
                           gchar **installed_path,
                           gchar **chosen_file,
                           GError **error);

/* Remove every mod folder whose meta.ini reports @mod_id. Returns the number
 * of folders removed. Refuses paths outside @mods_dir. */
guint cn_store_uninstall (gint64 mod_id,
                          const gchar *mods_dir,
                          GError **error);
