#include "cn-install.h"

#include <string.h>

/* Lower-case alphanumeric signature used for fuzzy folder matching. */
static gchar *
normalise (const gchar *text)
{
  GString *out = g_string_new (NULL);

  for (const gchar *p = text; p != NULL && *p != '\0'; p++)
    {
      if (g_ascii_isalnum (*p))
        g_string_append_c (out, g_ascii_tolower (*p));
    }

  return g_string_free (out, FALSE);
}

static gboolean
key_matches_folder (const gchar *key, const gchar *folder)
{
  gchar *a = normalise (key);
  gchar *b = normalise (folder);
  gboolean equal = g_strcmp0 (a, b) == 0;
  g_free (a);
  g_free (b);
  return equal;
}

static const gchar *
resolve_source_path (CnPackMod *mod, GPtrArray *mods)
{
  if (mod == NULL)
    return NULL;

  if (mod->path != NULL && *mod->path != '\0' &&
      g_file_test (mod->path, G_FILE_TEST_IS_DIR))
    return mod->path;

  if (mod->nexus_mod_id > 0)
    {
      for (guint i = 0; mods != NULL && i < mods->len; i++)
        {
          CnMod *candidate = g_ptr_array_index (mods, i);

          if (candidate->mod_id == mod->nexus_mod_id)
            return candidate->path;
        }
    }

  for (guint i = 0; mods != NULL && i < mods->len; i++)
    {
      CnMod *candidate = g_ptr_array_index (mods, i);

      if (key_matches_folder (mod->key, candidate->folder_name))
        return candidate->path;
    }

  for (guint i = 0; mods != NULL && i < mods->len; i++)
    {
      CnMod *candidate = g_ptr_array_index (mods, i);

      if (mod->name != NULL && key_matches_folder (mod->name, candidate->name))
        return candidate->path;
    }

  return NULL;
}

CnMod *
cn_install_find_folder (CnPackMod *mod, GPtrArray *mods)
{
  const gchar *path = resolve_source_path (mod, mods);

  if (path == NULL || mods == NULL)
    return NULL;

  for (guint i = 0; i < mods->len; i++)
    {
      CnMod *candidate = g_ptr_array_index (mods, i);

      if (g_strcmp0 (candidate->path, path) == 0)
        return candidate;
    }

  return NULL;
}

CnDeployment *
cn_install_plan (CnPack *pack,
                 GPtrArray *enabled,
                 GPtrArray *mods,
                 GPtrArray **missing,
                 GPtrArray **conflicts,
                 GError **error)
{
  (void) pack;

  CnDeployment *deployment = cn_deployment_new ();
  GPtrArray *missing_result = g_ptr_array_new_with_free_func (g_free);
  GPtrArray *conflict_result = g_ptr_array_new_with_free_func (g_free);
  gboolean ok = TRUE;

  for (guint i = 0; enabled != NULL && i < enabled->len && ok; i++)
    {
      const gchar *key = g_ptr_array_index (enabled, i);
      CnPackMod *mod = cn_pack_find_mod (pack, key);

      if (mod == NULL)
        {
          g_ptr_array_add (missing_result, g_strdup (key));
          continue;
        }

      const gchar *source = resolve_source_path (mod, mods);

      if (source == NULL)
        {
          g_ptr_array_add (missing_result,
                           g_strdup_printf ("%s (%s)", mod->name, mod->key));
          continue;
        }

      GError *tree_error = NULL;

      if (!cn_deployment_add_tree (deployment, source, &tree_error))
        {
          gchar *message = g_strdup_printf (
            "%s: %s", mod->name,
            tree_error != NULL ? tree_error->message : "cannot read folder");
          g_ptr_array_add (conflict_result, message);

          g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", message);
          g_clear_error (&tree_error);
          ok = FALSE;
        }
    }

  if (missing != NULL)
    *missing = missing_result;
  else
    g_ptr_array_unref (missing_result);

  if (conflicts != NULL)
    *conflicts = conflict_result;
  else
    g_ptr_array_unref (conflict_result);

  if (!ok)
    {
      cn_deployment_free (deployment);
      return NULL;
    }

  return deployment;
}
