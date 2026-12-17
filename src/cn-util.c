#include "cn-util.h"

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <sys/stat.h>
#include <string.h>

const gchar *
cn_env_override (const gchar *suffix)
{
  if (suffix == NULL)
    return NULL;

  gchar *primary = g_strconcat ("NCPD_", suffix, NULL);
  const gchar *value = g_getenv (primary);
  g_free (primary);

  if (value != NULL && *value != '\0')
    return value;

  gchar *legacy = g_strconcat ("CYBER_NEXUS_", suffix, NULL);
  value = g_getenv (legacy);
  g_free (legacy);

  return value != NULL && *value != '\0' ? value : NULL;
}

GHashTable *
cn_parse_ini_file (const char *path)
{
  gchar *contents = NULL;

  if (!g_file_get_contents (path, &contents, NULL, NULL))
    return NULL;

  GHashTable *map = g_hash_table_new_full (g_str_hash, g_str_equal,
                                           g_free, g_free);
  gchar **lines = g_strsplit (contents, "\n", -1);

  for (guint i = 0; lines[i] != NULL; i++)
    {
      gchar *line = g_strstrip (lines[i]);

      if (*line == '\0' || *line == '#' || *line == ';' || *line == '[')
        continue;

      gchar *eq = strchr (line, '=');
      if (eq == NULL)
        continue;

      *eq = '\0';

      gchar *key = g_strstrip (line);
      gchar *value = g_strstrip (eq + 1);

      if (*key != '\0')
        g_hash_table_replace (map, g_strdup (key), g_strdup (value));
    }

  g_strfreev (lines);
  g_free (contents);

  return map;
}

guint64
cn_dir_size (const char *path)
{
  GDir *dir = g_dir_open (path, 0, NULL);
  if (dir == NULL)
    return 0;

  guint64 total = 0;
  const gchar *name;

  while ((name = g_dir_read_name (dir)) != NULL)
    {
      gchar *child = g_build_filename (path, name, NULL);
      GStatBuf st;

      if (g_stat (child, &st) == 0)
        {
          if (S_ISDIR (st.st_mode))
            total += cn_dir_size (child);
          else if (S_ISREG (st.st_mode))
            total += (guint64) st.st_size;
        }

      g_free (child);
    }

  g_dir_close (dir);
  return total;
}

gchar *
cn_sha256_file (const char *path)
{
  GFile *file = g_file_new_for_path (path);
  GFileInputStream *stream = g_file_read (file, NULL, NULL);

  g_object_unref (file);

  if (stream == NULL)
    return NULL;

  GChecksum *checksum = g_checksum_new (G_CHECKSUM_SHA256);
  guint8 buffer[65536];
  gssize read;

  while ((read = g_input_stream_read (G_INPUT_STREAM (stream), buffer,
                                      sizeof buffer, NULL, NULL)) > 0)
    g_checksum_update (checksum, buffer, (gsize) read);

  g_input_stream_close (G_INPUT_STREAM (stream), NULL, NULL);
  g_object_unref (stream);

  gchar *result = g_strdup (g_checksum_get_string (checksum));
  g_checksum_free (checksum);

  return result;
}

static void
collect_files (const gchar *root, GPtrArray *files)
{
  GDir *dir = g_dir_open (root, 0, NULL);
  if (dir == NULL)
    return;

  const gchar *name;

  while ((name = g_dir_read_name (dir)) != NULL)
    {
      gchar *child = g_build_filename (root, name, NULL);
      GStatBuf st;

      if (g_stat (child, &st) != 0)
        {
          g_free (child);
          continue;
        }

      if (S_ISDIR (st.st_mode))
        {
          collect_files (child, files);
          g_free (child);
        }
      else if (S_ISREG (st.st_mode))
        {
          /* Ownership moves to the array. */
          g_ptr_array_add (files, child);
        }
      else
        {
          g_free (child);
        }
    }

  g_dir_close (dir);
}

static gint
str_ptr_compare (gconstpointer a, gconstpointer b)
{
  return g_strcmp0 (*(const gchar * const *) a, *(const gchar * const *) b);
}

gchar *
cn_sha256_dir (const char *path)
{
  GPtrArray *files = g_ptr_array_new_with_free_func (g_free);
  collect_files (path, files);

  if (files->len == 0)
    {
      g_ptr_array_free (files, TRUE);
      return NULL;
    }

  g_ptr_array_sort (files, str_ptr_compare);

  GChecksum *checksum = g_checksum_new (G_CHECKSUM_SHA256);

  for (guint i = 0; i < files->len; i++)
    {
      const gchar *file = g_ptr_array_index (files, i);
      const gchar *relative = file + strlen (path);
      while (*relative == '/')
        relative++;

      gchar *file_hash = cn_sha256_file (file);

      g_checksum_update (checksum, (const guchar *) relative, strlen (relative));
      g_checksum_update (checksum, (const guchar *) "\0", 1);

      if (file_hash != NULL)
        {
          g_checksum_update (checksum, (const guchar *) file_hash,
                             strlen (file_hash));
          g_free (file_hash);
        }

      g_checksum_update (checksum, (const guchar *) "\n", 1);
    }

  gchar *result = g_strdup (g_checksum_get_string (checksum));
  g_checksum_free (checksum);
  g_ptr_array_free (files, TRUE);

  return result;
}
