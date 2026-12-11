#include "cn-mods.h"

#include "cn-util.h"

#include <glib/gstdio.h>
#include <string.h>

static gboolean
name_has_prefix (const gchar *name, const gchar *prefixes)
{
  if (prefixes == NULL || *prefixes == '\0')
    return FALSE;

  gchar **parts = g_strsplit (prefixes, ",", -1);
  gboolean matched = FALSE;

  for (guint i = 0; parts[i] != NULL && !matched; i++)
    {
      gchar *prefix = g_strstrip (parts[i]);

      if (*prefix != '\0' &&
          g_ascii_strncasecmp (name, prefix, strlen (prefix)) == 0)
        matched = TRUE;
    }

  g_strfreev (parts);
  return matched;
}

static void
cn_mod_free (CnMod *mod)
{
  if (mod == NULL)
    return;

  g_free (mod->folder_name);
  g_free (mod->path);
  g_free (mod->name);
  g_free (mod->author);
  g_free (mod->version);
  g_free (mod->nexus_url);
  g_free (mod->category);
  g_free (mod);
}

static gint
mod_compare (gconstpointer a, gconstpointer b)
{
  const CnMod *ma = *(const CnMod * const *) a;
  const CnMod *mb = *(const CnMod * const *) b;

  return g_ascii_strcasecmp (ma->name, mb->name);
}

GPtrArray *
cn_mods_scan (const gchar *mods_dir, const gchar *personal_prefixes)
{
  GPtrArray *mods = g_ptr_array_new_with_free_func ((GDestroyNotify) cn_mod_free);

  if (mods_dir == NULL)
    return mods;

  GDir *dir = g_dir_open (mods_dir, 0, NULL);
  if (dir == NULL)
    return mods;

  const gchar *name;

  while ((name = g_dir_read_name (dir)) != NULL)
    {
      if (name[0] == '.')
        continue;

      gchar *path = g_build_filename (mods_dir, name, NULL);

      if (!g_file_test (path, G_FILE_TEST_IS_DIR))
        {
          g_free (path);
          continue;
        }

      gchar *meta_path = g_build_filename (path, "meta.ini", NULL);
      GHashTable *meta = cn_parse_ini_file (meta_path);

      if (meta != NULL)
        {
          CnMod *mod = g_new0 (CnMod, 1);

          mod->folder_name = g_strdup (name);
          mod->path = g_strdup (path);

          const gchar *nexus_name = g_hash_table_lookup (meta, "nexusname");
          const gchar *author = g_hash_table_lookup (meta, "author");
          const gchar *version = g_hash_table_lookup (meta, "version");
          const gchar *url = g_hash_table_lookup (meta, "nexusurl");
          const gchar *mod_id = g_hash_table_lookup (meta, "modid");
          const gchar *file_id = g_hash_table_lookup (meta, "fileid");
          const gchar *category = g_hash_table_lookup (meta, "categoryname");

          mod->name = g_strdup ((nexus_name != NULL && *nexus_name != '\0')
                                  ? nexus_name : name);
          mod->author = g_strdup (author != NULL ? author : "");
          mod->version = g_strdup (version != NULL ? version : "");
          mod->nexus_url = g_strdup (url != NULL ? url : "");
          mod->category = g_strdup (category != NULL ? category : "");
          mod->mod_id = mod_id != NULL ? g_ascii_strtoll (mod_id, NULL, 10) : 0;
          mod->file_id = file_id != NULL ? g_ascii_strtoll (file_id, NULL, 10) : 0;
          mod->personal = name_has_prefix (name, personal_prefixes);
          mod->size = (gint64) cn_dir_size (path);

          g_ptr_array_add (mods, mod);
          g_hash_table_destroy (meta);
        }

      g_free (meta_path);
      g_free (path);
    }

  g_dir_close (dir);
  g_ptr_array_sort (mods, mod_compare);

  return mods;
}

void
cn_mods_free (GPtrArray *mods)
{
  if (mods != NULL)
    g_ptr_array_free (mods, TRUE);
}

gchar *
cn_mods_default_dir (const gchar *steam_library, const gchar *game_path)
{
  const gchar *env = g_getenv ("CYBER_NEXUS_MODS_DIR");

  if (env != NULL && *env != '\0')
    return g_strdup (env);

  (void) steam_library;
  (void) game_path;

  /* Cyber Nexus owns its mod library. It is deliberately separate from any
   * other mod manager's folder and from the game install; deployment copies
   * only the selected files into the game. */
  gchar *library = g_build_filename (g_get_user_data_dir (), "cyber-nexus",
                                     "mods", NULL);
  g_mkdir_with_parents (library, 0755);
  return library;
}
