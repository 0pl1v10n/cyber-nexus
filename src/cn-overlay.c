#include "cn-overlay.h"

#include "cn-util.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>
#include <string.h>

static gchar *
slugify (const gchar *text)
{
  GString *slug = g_string_new (NULL);
  gboolean last_dash = FALSE;

  for (const gchar *p = text; p != NULL && *p != '\0'; p++)
    {
      if (g_ascii_isalnum (*p))
        {
          g_string_append_c (slug, g_ascii_tolower (*p));
          last_dash = FALSE;
        }
      else if (!last_dash && slug->len > 0)
        {
          g_string_append_c (slug, '-');
          last_dash = TRUE;
        }
    }

  while (slug->len > 0 && slug->str[slug->len - 1] == '-')
    g_string_truncate (slug, slug->len - 1);

  if (slug->len == 0)
    g_string_append (slug, "mod");

  return g_string_free (slug, FALSE);
}

static void
builder_add_string (JsonBuilder *builder, const gchar *member, const gchar *value)
{
  json_builder_set_member_name (builder, member);
  json_builder_add_string_value (builder, value != NULL ? value : "");
}

gchar *
cn_overlay_default_path (void)
{
  return g_build_filename (g_get_user_data_dir (), "cyber-nexus",
                           "local-pack.json", NULL);
}

gboolean
cn_overlay_write (const gchar *path,
                  GPtrArray *mods,
                  gboolean hash,
                  GError **error)
{
  if (path == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "Overlay path is not set");
      return FALSE;
    }

  JsonBuilder *builder = json_builder_new ();
  GHashTable *keys = g_hash_table_new_full (g_str_hash, g_str_equal,
                                            g_free, NULL);

  json_builder_begin_object (builder);

  json_builder_set_member_name (builder, "schema_version");
  json_builder_add_int_value (builder, 1);

  builder_add_string (builder, "source", "local");
  builder_add_string (builder, "generated_by", "cyber-nexus");

  json_builder_set_member_name (builder, "groups");
  json_builder_begin_array (builder);
  json_builder_begin_object (builder);
  builder_add_string (builder, "id", "outfits");
  builder_add_string (builder, "name", "Outfits");
  json_builder_set_member_name (builder, "optional");
  json_builder_add_boolean_value (builder, TRUE);
  json_builder_end_object (builder);
  json_builder_end_array (builder);

  json_builder_set_member_name (builder, "mods");
  json_builder_begin_array (builder);

  for (guint i = 0; mods != NULL && i < mods->len; i++)
    {
      CnMod *mod = g_ptr_array_index (mods, i);

      if (!mod->personal)
        continue;

      gchar *key = slugify (mod->folder_name != NULL ? mod->folder_name
                                                     : mod->name);
      guint suffix = 1;

      while (g_hash_table_contains (keys, key))
        {
          gchar *next = g_strdup_printf ("%s-%u", key, suffix++);
          g_free (key);
          key = next;
        }

      g_hash_table_add (keys, g_strdup (key));

      json_builder_begin_object (builder);
      builder_add_string (builder, "key", key);
      builder_add_string (builder, "name", mod->name);
      builder_add_string (builder, "author", mod->author);
      builder_add_string (builder, "version", mod->version);
      builder_add_string (builder, "role", "optional");
      builder_add_string (builder, "group", "outfits");
      builder_add_string (builder, "source", "local");
      builder_add_string (builder, "path", mod->path);
      builder_add_string (builder, "nexus_url", mod->nexus_url);

      json_builder_set_member_name (builder, "personal");
      json_builder_add_boolean_value (builder, TRUE);

      json_builder_set_member_name (builder, "nexus_mod_id");
      json_builder_add_int_value (builder, mod->mod_id);

      json_builder_set_member_name (builder, "file_id");
      json_builder_add_int_value (builder, mod->file_id);

      json_builder_set_member_name (builder, "size");
      json_builder_add_int_value (builder, mod->size);

      if (hash)
        {
          gchar *sha256 = cn_sha256_dir (mod->path);
          builder_add_string (builder, "sha256",
                              sha256 != NULL ? sha256 : "");
          g_free (sha256);
        }

      json_builder_end_object (builder);
      g_free (key);
    }

  json_builder_end_array (builder);
  json_builder_end_object (builder);

  JsonNode *root = json_builder_get_root (builder);
  JsonGenerator *generator = json_generator_new ();
  json_generator_set_root (generator, root);
  json_generator_set_pretty (generator, TRUE);

  gchar *directory = g_path_get_dirname (path);
  gboolean ok = TRUE;

  if (g_mkdir_with_parents (directory, 0755) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create directory '%s'", directory);
      ok = FALSE;
    }
  else
    {
      ok = json_generator_to_file (generator, path, error);
    }

  g_free (directory);
  g_object_unref (generator);
  json_node_free (root);
  g_object_unref (builder);
  g_hash_table_destroy (keys);

  return ok;
}
