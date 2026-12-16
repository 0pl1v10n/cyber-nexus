#define _DEFAULT_SOURCE

#include "cn-deploy.h"

#include "cn-util.h"

#include <errno.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* ------------------------------------------------------------------------- */
/* Paths                                                                     */
/* ------------------------------------------------------------------------- */

gchar *
cn_deploy_staging_root (const gchar *game_path)
{
  if (game_path == NULL)
    return NULL;

  const gchar *marker = g_strstr_len (game_path, -1, "/steamapps/common/");

  if (marker != NULL)
    {
      gchar *prefix = g_strndup (game_path, (gsize) (marker - game_path));
      gchar *root = g_build_filename (prefix, "steamapps", "cyber-nexus",
                                      "staging", NULL);
      g_free (prefix);
      return root;
    }

  return g_build_filename (game_path, ".cyber-nexus", "staging", NULL);
}

gchar *
cn_deploy_journal_path (const gchar *game_path)
{
  gchar *root = cn_deploy_staging_root (game_path);
  gchar *path = g_build_filename (root, "journal.json", NULL);
  g_free (root);
  return path;
}

/* ------------------------------------------------------------------------- */
/* Deployment model                                                          */
/* ------------------------------------------------------------------------- */

static void
deploy_file_free (CnDeployFile *file)
{
  if (file == NULL)
    return;

  g_free (file->relative);
  g_free (file->source);
  g_free (file->sha256);
  g_free (file);
}

CnDeployment *
cn_deployment_new (void)
{
  CnDeployment *deployment = g_new0 (CnDeployment, 1);
  deployment->files = g_ptr_array_new_with_free_func (
    (GDestroyNotify) deploy_file_free);
  return deployment;
}

void
cn_deployment_free (CnDeployment *deployment)
{
  if (deployment == NULL)
    return;

  g_ptr_array_unref (deployment->files);
  g_free (deployment);
}

static gint
file_compare (gconstpointer a, gconstpointer b)
{
  const CnDeployFile *fa = *(const CnDeployFile * const *) a;
  const CnDeployFile *fb = *(const CnDeployFile * const *) b;

  return g_strcmp0 (fa->relative, fb->relative);
}

static CnDeployFile *
find_relative (CnDeployment *deployment, const gchar *relative)
{
  for (guint i = 0; i < deployment->files->len; i++)
    {
      CnDeployFile *file = g_ptr_array_index (deployment->files, i);

      if (g_strcmp0 (file->relative, relative) == 0)
        return file;
    }

  return NULL;
}

static gboolean
add_file (CnDeployment *deployment,
          const gchar *relative,
          const gchar *source,
          GError **error)
{
  CnDeployFile *existing = find_relative (deployment, relative);
  gchar *sha256 = cn_sha256_file (source);

  if (sha256 == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Cannot hash '%s'", source);
      return FALSE;
    }

  if (existing != NULL)
    {
      if (g_strcmp0 (existing->sha256, sha256) != 0)
        {
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Conflicting source for '%s': '%s' and '%s'",
                       relative, existing->source, source);
          g_free (sha256);
          return FALSE;
        }

      g_free (sha256);
      return TRUE;
    }

  GStatBuf st;

  if (g_stat (source, &st) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot stat '%s'", source);
      g_free (sha256);
      return FALSE;
    }

  CnDeployFile *file = g_new0 (CnDeployFile, 1);
  file->relative = g_strdup (relative);
  file->source = g_strdup (source);
  file->sha256 = sha256;
  file->size = st.st_size;
  file->own = TRUE;
  g_ptr_array_add (deployment->files, file);

  return TRUE;
}

static gboolean
add_tree_internal (CnDeployment *deployment,
                   const gchar *root,
                   const gchar *directory,
                   GError **error)
{
  GDir *dir = g_dir_open (directory, 0, error);

  if (dir == NULL)
    return FALSE;

  const gchar *name;

  while ((name = g_dir_read_name (dir)) != NULL)
    {
      if (g_strcmp0 (name, ".git") == 0 ||
          g_strcmp0 (name, ".svn") == 0 ||
          g_strcmp0 (name, ".DS_Store") == 0 ||
          g_strcmp0 (name, "thumbs.db") == 0)
        continue;

      gchar *path = g_build_filename (directory, name, NULL);
      GStatBuf st;

      if (g_lstat (path, &st) != 0)
        {
          g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                       "Cannot stat '%s'", path);
          g_free (path);
          g_dir_close (dir);
          return FALSE;
        }

      if (S_ISDIR (st.st_mode))
        {
          if (!add_tree_internal (deployment, root, path, error))
            {
              g_free (path);
              g_dir_close (dir);
              return FALSE;
            }
        }
      else if (S_ISREG (st.st_mode))
        {
          /* Never deploy manager metadata into the game. */
          if (g_strcmp0 (name, "meta.ini") == 0)
            {
              g_free (path);
              continue;
            }

          const gchar *relative = path + strlen (root);

          while (*relative == '/')
            relative++;

          if (!add_file (deployment, relative, path, error))
            {
              g_free (path);
              g_dir_close (dir);
              return FALSE;
            }
        }
      else if (S_ISLNK (st.st_mode))
        {
          /* Skip symlinks rather than following them outside the tree. */
          g_free (path);
          continue;
        }

      g_free (path);
    }

  g_dir_close (dir);
  return TRUE;
}

gboolean
cn_deployment_add_tree (CnDeployment *deployment,
                        const gchar *source_root,
                        GError **error)
{
  if (deployment == NULL || source_root == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "Deployment and source are required");
      return FALSE;
    }

  if (!g_file_test (source_root, G_FILE_TEST_IS_DIR))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_DIRECTORY,
                   "'%s' is not a directory", source_root);
      return FALSE;
    }

  gboolean ok = add_tree_internal (deployment, source_root, source_root, error);

  if (ok)
    g_ptr_array_sort (deployment->files, file_compare);

  return ok;
}

/* ------------------------------------------------------------------------- */
/* Journal                                                                   */
/* ------------------------------------------------------------------------- */

static gboolean
write_journal (CnDeployment *deployment,
               const gchar *game_path,
               const gchar *journal_path,
               GError **error)
{
  JsonBuilder *builder = json_builder_new ();

  json_builder_begin_object (builder);
  json_builder_set_member_name (builder, "schema_version");
  json_builder_add_int_value (builder, 1);
  json_builder_set_member_name (builder, "game_path");
  json_builder_add_string_value (builder, game_path);
  json_builder_set_member_name (builder, "files");
  json_builder_begin_array (builder);

  for (guint i = 0; i < deployment->files->len; i++)
    {
      CnDeployFile *file = g_ptr_array_index (deployment->files, i);

      json_builder_begin_object (builder);
      json_builder_set_member_name (builder, "relative");
      json_builder_add_string_value (builder, file->relative);
      json_builder_set_member_name (builder, "source");
      json_builder_add_string_value (builder, file->source);
      json_builder_set_member_name (builder, "sha256");
      json_builder_add_string_value (builder, file->sha256);
      json_builder_set_member_name (builder, "size");
      json_builder_add_int_value (builder, file->size);
      json_builder_set_member_name (builder, "own");
      json_builder_add_boolean_value (builder, file->own);
      json_builder_end_object (builder);
    }

  json_builder_end_array (builder);
  json_builder_end_object (builder);

  JsonNode *root = json_builder_get_root (builder);
  JsonGenerator *generator = json_generator_new ();
  json_generator_set_root (generator, root);
  json_generator_set_pretty (generator, TRUE);

  gchar *directory = g_path_get_dirname (journal_path);
  gboolean ok = g_mkdir_with_parents (directory, 0755) == 0;

  if (!ok)
    g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                 "Cannot create '%s'", directory);
  else
    ok = json_generator_to_file (generator, journal_path, error);

  g_free (directory);
  g_object_unref (generator);
  json_node_free (root);
  g_object_unref (builder);

  return ok;
}

static CnDeployment *
load_journal (const gchar *journal_path, GError **error)
{
  if (!g_file_test (journal_path, G_FILE_TEST_IS_REGULAR))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                   "No deployment journal at '%s'", journal_path);
      return NULL;
    }

  JsonParser *parser = json_parser_new ();

  if (!json_parser_load_from_file (parser, journal_path, error))
    {
      g_object_unref (parser);
      return NULL;
    }

  JsonNode *root = json_parser_get_root (parser);

  if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root))
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "Deployment journal is not an object");
      g_object_unref (parser);
      return NULL;
    }

  JsonObject *object = json_node_get_object (root);
  JsonNode *files_node = json_object_get_member (object, "files");
  CnDeployment *deployment = cn_deployment_new ();

  if (files_node != NULL && JSON_NODE_HOLDS_ARRAY (files_node))
    {
      JsonArray *files = json_node_get_array (files_node);
      guint length = json_array_get_length (files);

      for (guint i = 0; i < length; i++)
        {
          JsonObject *file_obj = json_array_get_object_element (files, i);

          if (file_obj == NULL)
            continue;

          CnDeployFile *file = g_new0 (CnDeployFile, 1);
          JsonNode *node;

          node = json_object_get_member (file_obj, "relative");
          file->relative = node != NULL ? g_strdup (json_node_get_string (node))
                                        : g_strdup ("");
          node = json_object_get_member (file_obj, "source");
          file->source = node != NULL ? g_strdup (json_node_get_string (node))
                                      : g_strdup ("");
          node = json_object_get_member (file_obj, "sha256");
          file->sha256 = node != NULL ? g_strdup (json_node_get_string (node))
                                      : g_strdup ("");
          node = json_object_get_member (file_obj, "size");
          file->size = node != NULL ? json_node_get_int (node) : 0;
          node = json_object_get_member (file_obj, "own");
          file->own = node != NULL ? json_node_get_boolean (node) : TRUE;

          g_ptr_array_add (deployment->files, file);
        }
    }

  g_object_unref (parser);
  return deployment;
}

/* ------------------------------------------------------------------------- */
/* Apply                                                                     */
/* ------------------------------------------------------------------------- */

static gboolean
ensure_parent (const gchar *path, GError **error)
{
  gchar *directory = g_path_get_dirname (path);
  gboolean ok = g_mkdir_with_parents (directory, 0755) == 0;

  if (!ok)
    g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                 "Cannot create '%s'", directory);

  g_free (directory);
  return ok;
}

static gboolean
link_or_copy (const gchar *source, const gchar *target, GError **error)
{
  if (link (source, target) == 0)
    return TRUE;

  GFile *source_file = g_file_new_for_path (source);
  GFile *target_file = g_file_new_for_path (target);
  gboolean ok = g_file_copy (source_file, target_file, G_FILE_COPY_NONE,
                             NULL, NULL, NULL, error);

  g_object_unref (source_file);
  g_object_unref (target_file);

  return ok;
}

static gboolean
same_file (const gchar *path, const gchar *sha256, gint64 size)
{
  GStatBuf st;

  if (g_stat (path, &st) != 0 || st.st_size != size)
    return FALSE;

  gchar *actual = cn_sha256_file (path);

  if (actual == NULL)
    return FALSE;

  gboolean equal = g_strcmp0 (actual, sha256) == 0;
  g_free (actual);

  return equal;
}

static gboolean
stage_and_link_files (CnDeployment *deployment,
                      const gchar *game_path,
                      GError **error)
{
  gchar *staging_root = cn_deploy_staging_root (game_path);
  gchar *staging_files = g_build_filename (staging_root, "files", NULL);
  gboolean ok = TRUE;

  for (guint i = 0; i < deployment->files->len && ok; i++)
    {
      CnDeployFile *file = g_ptr_array_index (deployment->files, i);
      gchar *target = g_build_filename (game_path, file->relative, NULL);
      gchar *staged = g_build_filename (staging_files, file->relative, NULL);

      if (g_file_test (target, G_FILE_TEST_EXISTS))
        {
          /* Already present with matching content (pre-flight verified). */
        }
      else if (!ensure_parent (target, error) || !ensure_parent (staged, error))
        {
          ok = FALSE;
        }
      else
        {
          if (g_file_test (staged, G_FILE_TEST_EXISTS) &&
              !same_file (staged, file->sha256, file->size))
            g_remove (staged);

          if (!g_file_test (staged, G_FILE_TEST_EXISTS) &&
              !link_or_copy (file->source, staged, error))
            {
              ok = FALSE;
            }
          else if (!link_or_copy (staged, target, error))
            {
              ok = FALSE;
            }
        }

      g_free (staged);
      g_free (target);
    }

  g_free (staging_files);
  g_free (staging_root);
  return ok;
}

gboolean
cn_deployment_apply (CnDeployment *deployment,
                     const gchar *game_path,
                     GError **error)
{
  if (deployment == NULL || game_path == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "Deployment and game path are required");
      return FALSE;
    }

  gchar *journal_path = cn_deploy_journal_path (game_path);

  if (g_file_test (journal_path, G_FILE_TEST_IS_REGULAR))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_EXISTS,
                   "A deployment already exists at '%s'; undeploy it first",
                   journal_path);
      g_free (journal_path);
      return FALSE;
    }

  /* Pre-flight: never overwrite a file we do not own, and record which game
   * files this deployment is actually responsible for. */
  gboolean ok = TRUE;

  for (guint i = 0; i < deployment->files->len && ok; i++)
    {
      CnDeployFile *file = g_ptr_array_index (deployment->files, i);
      gchar *target = g_build_filename (game_path, file->relative, NULL);

      if (!g_file_test (file->source, G_FILE_TEST_IS_REGULAR))
        {
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                       "Source disappeared: '%s'", file->source);
          ok = FALSE;
        }
      else if (g_file_test (target, G_FILE_TEST_EXISTS))
        {
          if (!same_file (target, file->sha256, file->size))
            {
              g_set_error (error, G_IO_ERROR, G_IO_ERROR_EXISTS,
                           "Refusing to overwrite unmanaged file '%s'", target);
              ok = FALSE;
            }
          else
            {
              file->own = FALSE;
            }
        }
      else
        {
          file->own = TRUE;
        }

      g_free (target);
    }

  if (!ok || !write_journal (deployment, game_path, journal_path, error))
    {
      g_free (journal_path);
      return FALSE;
    }

  if (ok)
    ok = stage_and_link_files (deployment, game_path, error);

  g_free (journal_path);

  return ok;
}

gboolean
cn_deployment_import_mod (const gchar *game_path,
                          const gchar *source_root,
                          guint *added_out,
                          guint *skipped_out,
                          GError **error)
{
  if (added_out != NULL)
    *added_out = 0;

  if (skipped_out != NULL)
    *skipped_out = 0;

  if (game_path == NULL || source_root == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "Game path and mod folder are required");
      return FALSE;
    }

  CnDeployment *additions = cn_deployment_new ();

  if (!cn_deployment_add_tree (additions, source_root, error))
    {
      cn_deployment_free (additions);
      return FALSE;
    }

  if (additions->files->len == 0)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                           "The mod folder has no deployable files");
      cn_deployment_free (additions);
      return FALSE;
    }

  gchar *journal_path = cn_deploy_journal_path (game_path);
  CnDeployment *deployment = NULL;

  if (g_file_test (journal_path, G_FILE_TEST_IS_REGULAR))
    {
      deployment = load_journal (journal_path, error);

      if (deployment == NULL)
        {
          cn_deployment_free (additions);
          g_free (journal_path);
          return FALSE;
        }
    }
  else
    {
      deployment = cn_deployment_new ();
    }

  gboolean ok = TRUE;
  guint added = 0;
  guint skipped = 0;

  for (guint i = 0; i < additions->files->len && ok; i++)
    {
      CnDeployFile *file = g_ptr_array_index (additions->files, i);
      CnDeployFile *existing = find_relative (deployment, file->relative);

      if (existing != NULL)
        {
          if (g_strcmp0 (existing->sha256, file->sha256) != 0)
            {
              g_set_error (
                error, G_IO_ERROR, G_IO_ERROR_EXISTS,
                "Deploying '%s' would conflict with an already deployed file",
                file->relative);
              ok = FALSE;
            }
          else
            {
              skipped++;
            }

          continue;
        }

      gchar *target = g_build_filename (game_path, file->relative, NULL);

      if (g_file_test (target, G_FILE_TEST_EXISTS))
        {
          if (!same_file (target, file->sha256, file->size))
            {
              g_set_error (
                error, G_IO_ERROR, G_IO_ERROR_EXISTS,
                "Refusing to overwrite unmanaged game file '%s'", target);
              ok = FALSE;
            }
          else
            {
              file->own = FALSE;
            }
        }
      else
        {
          file->own = TRUE;
        }

      g_free (target);

      if (!ok)
        break;

      /* Transfer ownership from the temporary list to the journal. */
      g_ptr_array_index (additions->files, i) = NULL;
      g_ptr_array_add (deployment->files, file);
      added++;
    }

  if (ok && added > 0)
    {
      g_ptr_array_sort (deployment->files, file_compare);

      if (!write_journal (deployment, game_path, journal_path, error))
        ok = FALSE;
      else
        ok = stage_and_link_files (deployment, game_path, error);
    }

  if (ok)
    {
      if (added_out != NULL)
        *added_out = added;
      if (skipped_out != NULL)
        *skipped_out = skipped;
      g_info ("Imported %s into deployment: %u new files, %u already present",
              source_root, added, skipped);
    }

  cn_deployment_free (additions);
  cn_deployment_free (deployment);
  g_free (journal_path);
  return ok;
}

/* ------------------------------------------------------------------------- */
/* Verify and undeploy                                                       */
/* ------------------------------------------------------------------------- */

gboolean
cn_deployment_verify (const gchar *game_path,
                      GPtrArray **failures,
                      GError **error)
{
  gchar *journal_path = cn_deploy_journal_path (game_path);
  CnDeployment *deployment = load_journal (journal_path, error);

  g_free (journal_path);

  if (deployment == NULL)
    return FALSE;

  GPtrArray *result = g_ptr_array_new_with_free_func (g_free);

  for (guint i = 0; i < deployment->files->len; i++)
    {
      CnDeployFile *file = g_ptr_array_index (deployment->files, i);
      gchar *target = g_build_filename (game_path, file->relative, NULL);

      if (!g_file_test (target, G_FILE_TEST_IS_REGULAR))
        g_ptr_array_add (result,
                         g_strdup_printf ("%s: missing", file->relative));
      else if (!same_file (target, file->sha256, file->size))
        g_ptr_array_add (result,
                         g_strdup_printf ("%s: content mismatch",
                                          file->relative));

      g_free (target);
    }

  gboolean ok = result->len == 0;

  if (failures != NULL)
    *failures = result;
  else
    g_ptr_array_unref (result);

  cn_deployment_free (deployment);

  return ok;
}

static void
prune_empty_parents (const gchar *path, const gchar *stop)
{
  gchar *directory = g_path_get_dirname (path);

  while (directory != NULL && g_strcmp0 (directory, stop) != 0 &&
         g_str_has_prefix (directory, stop))
    {
      if (g_rmdir (directory) != 0)
        break;

      gchar *parent = g_path_get_dirname (directory);
      g_free (directory);
      directory = parent;
    }

  g_free (directory);
}

static gboolean
path_is_within (const gchar *path, const gchar *root)
{
  if (path == NULL || root == NULL)
    return FALSE;

  gchar *canonical_path = g_canonicalize_filename (path, NULL);
  gchar *canonical_root = g_canonicalize_filename (root, NULL);
  gsize root_len = strlen (canonical_root);
  gboolean inside = root_len > 0 &&
                    g_str_has_prefix (canonical_path, canonical_root) &&
                    (canonical_path[root_len] == '\0' ||
                     canonical_path[root_len] == G_DIR_SEPARATOR);

  g_free (canonical_path);
  g_free (canonical_root);
  return inside;
}

gboolean
cn_deployment_remove_source (const gchar *game_path,
                             const gchar *source_root,
                             GError **error)
{
  if (game_path == NULL || source_root == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "Game path and mod folder are required");
      return FALSE;
    }

  gchar *journal_path = cn_deploy_journal_path (game_path);
  CnDeployment *deployment = load_journal (journal_path, error);

  if (deployment == NULL)
    {
      g_free (journal_path);
      return FALSE;
    }

  gchar *staging_root = cn_deploy_staging_root (game_path);
  gchar *staging_files = g_build_filename (staging_root, "files", NULL);
  CnDeployment *remaining = cn_deployment_new ();
  gboolean ok = TRUE;
  guint removed = 0;

  for (guint i = 0; i < deployment->files->len; i++)
    {
      CnDeployFile *file = g_ptr_array_index (deployment->files, i);

      if (!path_is_within (file->source, source_root))
        {
          g_ptr_array_add (remaining->files, file);
          g_ptr_array_index (deployment->files, i) = NULL;
          continue;
        }

      gchar *target = g_build_filename (game_path, file->relative, NULL);
      gchar *staged = g_build_filename (staging_files, file->relative, NULL);

      if (file->own && g_file_test (target, G_FILE_TEST_IS_REGULAR) &&
          g_remove (target) != 0)
        {
          g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                       "Cannot remove '%s'", target);
          ok = FALSE;
        }

      if (g_file_test (staged, G_FILE_TEST_IS_REGULAR))
        g_remove (staged);

      if (file->own)
        prune_empty_parents (target, game_path);
      prune_empty_parents (staged, staging_files);

      g_free (staged);
      g_free (target);
      removed++;
    }

  if (ok)
    {
      if (remaining->files->len == 0)
        g_remove (journal_path);
      else if (removed > 0)
        ok = write_journal (remaining, game_path, journal_path, error);
    }

  if (ok)
    g_info ("Removed %u journalled files for %s", removed, source_root);

  cn_deployment_free (remaining);
  cn_deployment_free (deployment);
  g_free (staging_files);
  g_free (staging_root);
  g_free (journal_path);
  return ok;
}

gboolean
cn_deployment_undeploy (const gchar *game_path, GError **error)
{
  gchar *journal_path = cn_deploy_journal_path (game_path);
  CnDeployment *deployment = load_journal (journal_path, error);

  if (deployment == NULL)
    {
      g_free (journal_path);
      return FALSE;
    }

  gchar *staging_root = cn_deploy_staging_root (game_path);
  gchar *staging_files = g_build_filename (staging_root, "files", NULL);
  gboolean ok = TRUE;

  for (guint i = 0; i < deployment->files->len; i++)
    {
      CnDeployFile *file = g_ptr_array_index (deployment->files, i);
      gchar *target = g_build_filename (game_path, file->relative, NULL);
      gchar *staged = g_build_filename (staging_files, file->relative, NULL);

      if (file->own && g_file_test (target, G_FILE_TEST_IS_REGULAR) &&
          g_remove (target) != 0)
        {
          g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                       "Cannot remove '%s'", target);
          ok = FALSE;
        }

      if (g_file_test (staged, G_FILE_TEST_IS_REGULAR))
        g_remove (staged);

      if (file->own)
        prune_empty_parents (target, game_path);
      prune_empty_parents (staged, staging_files);

      g_free (staged);
      g_free (target);
    }

  /* A second pass catches directories that were shared with files removed
   * later in the loop above. */
  for (guint i = 0; i < deployment->files->len; i++)
    {
      CnDeployFile *file = g_ptr_array_index (deployment->files, i);
      gchar *target = g_build_filename (game_path, file->relative, NULL);
      gchar *staged = g_build_filename (staging_files, file->relative, NULL);

      if (file->own)
        prune_empty_parents (target, game_path);
      prune_empty_parents (staged, staging_files);

      g_free (staged);
      g_free (target);
    }

  if (ok)
    g_remove (journal_path);

  g_free (staging_files);
  g_free (staging_root);
  g_free (journal_path);
  cn_deployment_free (deployment);

  return ok;
}
