#include "cn-store.h"

#include "cn-archive.h"
#include "cn-download.h"
#include "cn-mods.h"
#include "cn-nexus.h"
#include "cn-util.h"

#include <json-glib/json-glib.h>
#include <errno.h>
#include <glib/gstdio.h>
#include <string.h>

#define STORE_SEARCH_COUNT 24

static void
store_mod_free (CnStoreMod *mod)
{
  if (mod == NULL)
    return;

  g_free (mod->name);
  g_free (mod->author);
  g_free (mod->summary);
  g_free (mod->version);
  g_free (mod->category);
  g_free (mod->picture_url);
  g_free (mod->updated_at);
  g_free (mod);
}

static void
store_file_free (CnStoreFile *file)
{
  if (file == NULL)
    return;

  g_free (file->name);
  g_free (file->version);
  g_free (file->category);
  g_free (file->file_name);
  g_free (file);
}

void
cn_store_mods_free (GPtrArray *mods)
{
  if (mods != NULL)
    g_ptr_array_free (mods, TRUE);
}

void
cn_store_files_free (GPtrArray *files)
{
  if (files != NULL)
    g_ptr_array_free (files, TRUE);
}

static JsonObject *
object_member (JsonObject *object, const gchar *member)
{
  if (object == NULL || !json_object_has_member (object, member))
    return NULL;

  JsonNode *node = json_object_get_member (object, member);

  if (node == NULL || !JSON_NODE_HOLDS_OBJECT (node))
    return NULL;

  return json_node_get_object (node);
}

static JsonArray *
array_member (JsonObject *object, const gchar *member)
{
  if (object == NULL || !json_object_has_member (object, member))
    return NULL;

  JsonNode *node = json_object_get_member (object, member);

  if (node == NULL || !JSON_NODE_HOLDS_ARRAY (node))
    return NULL;

  return json_node_get_array (node);
}

static gchar *
string_member (JsonObject *object, const gchar *member)
{
  if (object == NULL || !json_object_has_member (object, member))
    return NULL;

  JsonNode *node = json_object_get_member (object, member);

  if (node == NULL || !JSON_NODE_HOLDS_VALUE (node) ||
      json_node_get_value_type (node) != G_TYPE_STRING)
    return NULL;

  return g_strdup (json_node_get_string (node));
}

static gint64
int_member (JsonObject *object, const gchar *member)
{
  if (object == NULL || !json_object_has_member (object, member))
    return 0;

  JsonNode *node = json_object_get_member (object, member);

  if (node == NULL || !JSON_NODE_HOLDS_VALUE (node))
    return 0;

  GType type = json_node_get_value_type (node);

  if (type == G_TYPE_INT64 || type == G_TYPE_INT || type == G_TYPE_DOUBLE)
    return (gint64) json_node_get_double (node);

  if (type == G_TYPE_STRING)
    return g_ascii_strtoll (json_node_get_string (node), NULL, 10);

  return 0;
}

static gboolean
bool_member (JsonObject *object, const gchar *member)
{
  if (object == NULL || !json_object_has_member (object, member))
    return FALSE;

  JsonNode *node = json_object_get_member (object, member);

  return node != NULL && JSON_NODE_HOLDS_VALUE (node) &&
         json_node_get_value_type (node) == G_TYPE_BOOLEAN &&
         json_node_get_boolean (node);
}

static const gchar *
sort_field (const gchar *sort)
{
  if (sort == NULL)
    return "downloads";

  if (g_strcmp0 (sort, "endorsements") == 0 ||
      g_strcmp0 (sort, "trending") == 0)
    return "endorsements";

  if (g_strcmp0 (sort, "updated") == 0)
    return "updatedAt";

  if (g_strcmp0 (sort, "new") == 0)
    return "createdAt";

  return "downloads";
}

static void
add_condition_object (JsonBuilder *builder, const gchar *field,
                      const gchar *value, const gchar *op, gboolean array)
{
  json_builder_begin_object (builder);

  if (array)
    {
      json_builder_set_member_name (builder, field);
      json_builder_begin_array (builder);
      json_builder_begin_object (builder);
      json_builder_set_member_name (builder, "value");
      json_builder_add_string_value (builder, value);

      if (op != NULL)
        {
          json_builder_set_member_name (builder, "op");
          json_builder_add_string_value (builder, op);
        }

      json_builder_end_object (builder);
      json_builder_end_array (builder);
    }
  else
    {
      json_builder_set_member_name (builder, field);
      json_builder_begin_object (builder);
      json_builder_set_member_name (builder, "value");
      json_builder_add_string_value (builder, value);
      json_builder_end_object (builder);
    }

  json_builder_end_object (builder);
}

static gchar *
build_filter_json (const gchar *query, const gchar *sort, guint count,
                   guint offset)
{
  JsonBuilder *builder = json_builder_new ();

  json_builder_begin_object (builder);
  json_builder_set_member_name (builder, "op");
  json_builder_add_string_value (builder, "AND");
  json_builder_set_member_name (builder, "filter");
  json_builder_begin_array (builder);

  add_condition_object (builder, "gameDomainName", CN_NEXUS_GAME_DOMAIN, NULL,
                        FALSE);

  if (g_strcmp0 (sort, "trending") == 0)
    {
      gint64 cutoff = g_get_real_time () / G_USEC_PER_SEC -
                      (7 * 24 * 60 * 60);
      gchar *value = g_strdup_printf ("%" G_GINT64_FORMAT, cutoff);
      add_condition_object (builder, "createdAt", value, "GTE", TRUE);
      g_free (value);
    }

  gchar *trimmed = query != NULL ? g_strstrip (g_strdup (query)) : NULL;

  if (trimmed != NULL && *trimmed != '\0')
    {
      gboolean numeric = TRUE;

      for (const gchar *p = trimmed; *p != '\0'; p++)
        {
          if (!g_ascii_isdigit (*p))
            {
              numeric = FALSE;
              break;
            }
        }

      if (numeric && strlen (trimmed) <= 10)
        {
          /* The GraphQL schema requires gameId and modId in one condition. */
          gchar *game_id = g_strdup_printf ("%d", CN_NEXUS_GAME_ID);

          json_builder_begin_object (builder);
          json_builder_set_member_name (builder, "gameId");
          json_builder_begin_array (builder);
          json_builder_begin_object (builder);
          json_builder_set_member_name (builder, "value");
          json_builder_add_string_value (builder, game_id);
          json_builder_set_member_name (builder, "op");
          json_builder_add_string_value (builder, "EQUALS");
          json_builder_end_object (builder);
          json_builder_end_array (builder);
          json_builder_set_member_name (builder, "modId");
          json_builder_begin_array (builder);
          json_builder_begin_object (builder);
          json_builder_set_member_name (builder, "value");
          json_builder_add_string_value (builder, trimmed);
          json_builder_set_member_name (builder, "op");
          json_builder_add_string_value (builder, "EQUALS");
          json_builder_end_object (builder);
          json_builder_end_array (builder);
          json_builder_end_object (builder);
          g_free (game_id);
        }
      else if (strlen (trimmed) >= 2)
        {
          add_condition_object (builder, "name", trimmed, "WILDCARD", TRUE);
        }
    }

  g_free (trimmed);
  json_builder_end_array (builder);
  json_builder_end_object (builder);

  JsonNode *condition = json_builder_get_root (builder);
  g_object_unref (builder);

  JsonBuilder *variables = json_builder_new ();
  json_builder_begin_object (variables);
  json_builder_set_member_name (variables, "filter");
  json_builder_add_value (variables, condition);
  json_builder_set_member_name (variables, "count");
  json_builder_add_int_value (variables,
                              count > 0 ? (gint64) count
                                        : STORE_SEARCH_COUNT);
  json_builder_set_member_name (variables, "offset");
  json_builder_add_int_value (variables, (gint64) offset);
  json_builder_end_object (variables);

  JsonGenerator *generator = json_generator_new ();
  JsonNode *root = json_builder_get_root (variables);
  json_generator_set_root (generator, root);
  gchar *json = json_generator_to_data (generator, NULL);

  json_node_free (root);
  g_object_unref (generator);
  g_object_unref (variables);

  return json;
}

GPtrArray *
cn_store_search (const gchar *query,
                 const gchar *sort,
                 guint count,
                 guint offset,
                 GError **error)
{
  GPtrArray *mods = g_ptr_array_new_with_free_func (
    (GDestroyNotify) store_mod_free);
  const gchar *field = sort_field (sort);
  gchar *filter = build_filter_json (query, sort, count, offset);
  gchar *query_text = g_strdup_printf (
    "query StoreSearch($filter: ModsFilter, $count: Int, $offset: Int) {"
    "  mods(filter: $filter, sort: [{ %s: { direction: DESC } }], "
    "count: $count, offset: $offset) {"
    "    nodes { modId name summary author version endorsements downloads "
    "      pictureUrl adultContent updatedAt modCategory { name } }"
    "  }"
    "}",
    field);

  gchar *body = cn_nexus_graphql (query_text, filter, error);

  g_free (filter);
  g_free (query_text);

  if (body == NULL)
    {
      g_ptr_array_free (mods, TRUE);
      return NULL;
    }

  JsonParser *parser = json_parser_new ();

  if (!json_parser_load_from_data (parser, body, -1, error))
    {
      g_free (body);
      g_object_unref (parser);
      g_ptr_array_free (mods, TRUE);
      return NULL;
    }

  g_free (body);

  JsonNode *root = json_parser_get_root (parser);
  JsonObject *envelope = root != NULL && JSON_NODE_HOLDS_OBJECT (root)
                           ? json_node_get_object (root) : NULL;

  if (envelope != NULL && json_object_has_member (envelope, "errors"))
    {
      JsonArray *errors = array_member (envelope, "errors");
      gchar *message = NULL;

      if (errors != NULL && json_array_get_length (errors) > 0)
        {
          JsonObject *first = json_array_get_object_element (errors, 0);
          message = string_member (first, "message");
        }

      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Nexus store search failed: %s",
                   message != NULL ? message : "unknown GraphQL error");
      g_free (message);
      g_object_unref (parser);
      g_ptr_array_free (mods, TRUE);
      return NULL;
    }

  JsonObject *data = object_member (envelope, "data");
  JsonObject *mods_object = object_member (data, "mods");
  JsonArray *nodes = array_member (mods_object, "nodes");

  if (nodes == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "Nexus store returned no mod list");
      g_object_unref (parser);
      g_ptr_array_free (mods, TRUE);
      return NULL;
    }

  for (guint i = 0; i < json_array_get_length (nodes); i++)
    {
      JsonObject *node = json_array_get_object_element (nodes, i);

      if (node == NULL)
        continue;

      CnStoreMod *mod = g_new0 (CnStoreMod, 1);
      JsonObject *category = object_member (node, "modCategory");

      mod->mod_id = int_member (node, "modId");
      mod->name = string_member (node, "name");
      mod->author = string_member (node, "author");
      mod->summary = string_member (node, "summary");
      mod->version = string_member (node, "version");
      mod->category = string_member (category, "name");
      mod->picture_url = string_member (node, "pictureUrl");
      mod->updated_at = string_member (node, "updatedAt");
      mod->downloads = (guint64) int_member (node, "downloads");
      mod->endorsements = (guint64) int_member (node, "endorsements");
      mod->adult = bool_member (node, "adultContent");

      if (mod->mod_id > 0)
        g_ptr_array_add (mods, mod);
      else
        store_mod_free (mod);
    }

  g_object_unref (parser);
  return mods;
}

GPtrArray *
cn_store_files (gint64 mod_id, const gchar *api_key, GError **error)
{
  GPtrArray *files = g_ptr_array_new_with_free_func (
    (GDestroyNotify) store_file_free);
  gchar *path = g_strdup_printf (
    "games/%s/mods/%" G_GINT64_FORMAT "/files.json",
    CN_NEXUS_GAME_DOMAIN, mod_id);
  gchar *body = cn_nexus_api_get (path, api_key, error);

  g_free (path);

  if (body == NULL)
    {
      g_ptr_array_free (files, TRUE);
      return NULL;
    }

  JsonParser *parser = json_parser_new ();

  if (!json_parser_load_from_data (parser, body, -1, error))
    {
      g_free (body);
      g_object_unref (parser);
      g_ptr_array_free (files, TRUE);
      return NULL;
    }

  g_free (body);

  JsonNode *root = json_parser_get_root (parser);
  JsonArray *array = root != NULL && JSON_NODE_HOLDS_ARRAY (root)
                       ? json_node_get_array (root) : NULL;

  if (array == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "Nexus returned an invalid file list");
      g_object_unref (parser);
      g_ptr_array_free (files, TRUE);
      return NULL;
    }

  for (guint i = 0; i < json_array_get_length (array); i++)
    {
      JsonObject *node = json_array_get_object_element (array, i);

      if (node == NULL)
        continue;

      CnStoreFile *file = g_new0 (CnStoreFile, 1);

      file->file_id = int_member (node, "file_id");
      file->name = string_member (node, "name");
      file->version = string_member (node, "version");
      file->category = string_member (node, "category_name");
      file->file_name = string_member (node, "file_name");
      file->uploaded = int_member (node, "uploaded_timestamp");
      file->primary = bool_member (node, "is_primary");
      file->size = (guint64) int_member (node, "size") * 1024;

      if (file->file_id > 0)
        g_ptr_array_add (files, file);
      else
        store_file_free (file);
    }

  g_object_unref (parser);
  return files;
}

static gint
file_score (CnStoreFile *file)
{
  gint score = 0;

  if (file->category != NULL)
    {
      if (g_ascii_strcasecmp (file->category, "MAIN") == 0)
        score = 40;
      else if (g_ascii_strcasecmp (file->category, "OPTIONAL") == 0)
        score = 20;
      else if (g_ascii_strcasecmp (file->category, "UPDATE") == 0)
        score = 10;
      else if (g_ascii_strcasecmp (file->category, "OLD_VERSION") == 0 ||
               g_ascii_strcasecmp (file->category, "ARCHIVED") == 0 ||
               g_ascii_strcasecmp (file->category, "MISCELLANEOUS") == 0)
        score = -10;
    }

  if (file->primary)
    score += 5;

  return score;
}

CnStoreFile *
cn_store_choose_file (GPtrArray *files)
{
  if (files == NULL || files->len == 0)
    return NULL;

  CnStoreFile *best = NULL;
  gint best_score = G_MININT;

  for (guint i = 0; i < files->len; i++)
    {
      CnStoreFile *file = g_ptr_array_index (files, i);
      gint score = file_score (file);

      if (best == NULL || score > best_score ||
          (score == best_score && file->uploaded > best->uploaded))
        {
          best = file;
          best_score = score;
        }
    }

  return best;
}

static gchar *
safe_download_name (CnStoreFile *file, gint64 mod_id)
{
  const gchar *source = file->file_name != NULL && *file->file_name != '\0'
                          ? file->file_name : file->name;
  gchar *base = source != NULL ? g_path_get_basename (source) : NULL;
  GString *out = g_string_new (NULL);

  if (base != NULL)
    {
      for (const gchar *p = base; *p != '\0'; p++)
        {
          if (*p == '/' || *p == '\\' || *p == ':' || g_ascii_iscntrl (*p))
            g_string_append_c (out, '_');
          else
            g_string_append_c (out, *p);
        }
    }

  g_free (base);

  gchar *name = g_string_free (out, FALSE);

  if (*name == '\0')
    {
      g_free (name);
      name = g_strdup_printf ("nexus-%" G_GINT64_FORMAT "-%"
                              G_GINT64_FORMAT ".archive",
                              mod_id, file->file_id);
    }

  return name;
}

typedef struct
{
  const gchar *stage;
  CnStoreProgressFunc progress;
  gpointer user_data;
} ProgressBridge;

static void
download_progress (guint64 received, guint64 total, gpointer user_data)
{
  ProgressBridge *bridge = user_data;

  if (bridge->progress != NULL)
    bridge->progress (bridge->stage, received, total, bridge->user_data);
}

static void
report (CnStoreProgressFunc progress, gpointer user_data, const gchar *stage)
{
  if (progress != NULL)
    progress (stage, 0, 0, user_data);
}

gboolean
cn_store_install (gint64 mod_id,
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
                  GError **error)
{
  if (installed_path != NULL)
    *installed_path = NULL;

  if (chosen_file != NULL)
    *chosen_file = NULL;

  if (mod_id <= 0 || mods_dir == NULL || downloads_dir == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "A mod id, mods folder and downloads folder are "
                           "required");
      return FALSE;
    }

  report (progress, user_data, "Fetching the Nexus file list…");

  GPtrArray *files = cn_store_files (mod_id,
                                     api_key != NULL && *api_key != '\0'
                                       ? api_key : NULL,
                                     error);

  if (files == NULL)
    return FALSE;

  CnStoreFile *file = cn_store_choose_file (files);

  if (file == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                           "This mod has no downloadable files");
      cn_store_files_free (files);
      return FALSE;
    }

  gchar *stage = g_strdup_printf ("Requesting a download link for %s…",
                                  file->name != NULL ? file->name
                                                     : "the main file");
  report (progress, user_data, stage);
  g_free (stage);

  gchar *link = cn_nexus_download_link_auth (
    mod_id, file->file_id,
    api_key != NULL && *api_key != '\0' ? api_key : NULL, NULL, 0, error);

  if (link == NULL)
    {
      cn_store_files_free (files);
      return FALSE;
    }

  gchar *name = safe_download_name (file, mod_id);
  gchar *archive = g_build_filename (downloads_dir, name, NULL);

  if (g_mkdir_with_parents (downloads_dir, 0755) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create '%s'", downloads_dir);
      g_free (archive);
      g_free (name);
      g_free (link);
      cn_store_files_free (files);
      return FALSE;
    }

  /* A previous interrupted attempt may have left a complete or partial
   * archive. Start fresh so a corrupt partial never reaches the installer. */
  if (g_file_test (archive, G_FILE_TEST_EXISTS))
    g_remove (archive);

  ProgressBridge bridge = {
    .stage = "Downloading the archive…",
    .progress = progress,
    .user_data = user_data,
  };

  report (progress, user_data, bridge.stage);

  gboolean downloaded = cn_download_file (link, archive, NULL, download_progress,
                                          &bridge, error);

  g_free (link);

  if (!downloaded)
    {
      g_free (archive);
      g_free (name);
      cn_store_files_free (files);
      return FALSE;
    }

  report (progress, user_data, "Extracting and installing…");

  CnArchiveIdentity identity = {
    .mod_id = mod_id,
    .file_id = file->file_id,
    .name = display_name,
    .nexus_name = display_name,
    .version = version != NULL && *version != '\0' ? version : file->version,
    .author = author,
  };

  gboolean installed = cn_archive_install (archive, mods_dir, &identity,
                                           installed_path, error);

  if (installed && chosen_file != NULL)
    *chosen_file = g_strdup (file->name != NULL ? file->name : name);

  g_free (archive);
  g_free (name);
  cn_store_files_free (files);
  return installed;
}

guint
cn_store_uninstall (gint64 mod_id, const gchar *mods_dir, GError **error)
{
  if (mod_id <= 0 || mods_dir == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "A mod id and mods folder are required");
      return 0;
    }

  GPtrArray *mods = cn_mods_scan (mods_dir, NULL);
  guint removed = 0;
  gchar *root = g_canonicalize_filename (mods_dir, NULL);

  for (guint i = 0; i < mods->len; i++)
    {
      CnMod *mod = g_ptr_array_index (mods, i);

      if (mod->mod_id != mod_id)
        continue;

      gchar *path = g_canonicalize_filename (mod->path, NULL);
      gsize root_len = strlen (root);
      gboolean inside = g_str_has_prefix (path, root) &&
                        (path[root_len] == '\0' ||
                         path[root_len] == G_DIR_SEPARATOR);

      if (!inside)
        {
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                       "Refusing to remove a folder outside the mod library: "
                       "%s", mod->path);
          g_free (path);
          g_free (root);
          cn_mods_free (mods);
          return removed;
        }

      if (!cn_remove_tree (path))
        {
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Could not remove %s", path);
          g_free (path);
          g_free (root);
          cn_mods_free (mods);
          return removed;
        }

      removed++;
      g_free (path);
    }

  if (removed == 0)
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                         "No installed folder matches this Nexus mod id");

  g_free (root);
  cn_mods_free (mods);
  return removed;
}
