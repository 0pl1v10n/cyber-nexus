#include "cn-updates.h"

#include "cn-nexus.h"
#include "cn-pack.h"
#include "config.h"

#include <json-glib/json-glib.h>
#include <string.h>

#ifdef HAVE_LIBSOUP
#include <libsoup/soup.h>
#endif

static JsonObject *
child_object (JsonObject *object, const gchar *member)
{
  if (object == NULL || !json_object_has_member (object, member))
    return NULL;

  JsonNode *node = json_object_get_member (object, member);

  if (node == NULL || !JSON_NODE_HOLDS_OBJECT (node))
    return NULL;

  return json_node_get_object (node);
}

static const gchar *
child_string (JsonObject *object, const gchar *member)
{
  if (object == NULL || !json_object_has_member (object, member))
    return NULL;

  JsonNode *node = json_object_get_member (object, member);

  if (node == NULL || !JSON_NODE_HOLDS_VALUE (node))
    return NULL;

  if (json_node_get_value_type (node) != G_TYPE_STRING)
    return NULL;

  return json_node_get_string (node);
}

#ifdef HAVE_LIBSOUP
static gchar *
parse_steamcmd_json (const gchar *payload, gsize length, GError **error)
{
  JsonParser *parser = json_parser_new ();

  if (!json_parser_load_from_data (parser, payload, length, error))
    {
      g_object_unref (parser);
      return NULL;
    }

  JsonNode *root = json_parser_get_root (parser);

  if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root))
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "Steam app info is not a JSON object");
      g_object_unref (parser);
      return NULL;
    }

  /* {"data": {"1091500": {..., "depots": {"branches": {"public": { ... }}}}}} */
  JsonObject *envelope = child_object (json_node_get_object (root), "data");
  JsonObject *app = child_object (envelope, "1091500");
  JsonObject *depots = child_object (app, "depots");
  JsonObject *branches = child_object (depots, "branches");
  JsonObject *public_branch = child_object (branches, "public");
  const gchar *build = child_string (public_branch, "buildid");
  gchar *result = build != NULL ? g_strdup (build) : NULL;

  if (result == NULL)
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                         "Steam app info has no public buildid");

  g_object_unref (parser);
  return result;
}
#endif

gchar *
cn_updates_fetch_published_build (GError **error)
{
#ifdef HAVE_LIBSOUP
  SoupSession *session = soup_session_new_with_options (
    "timeout", 20, "user-agent", "CyberNexus/" CN_VERSION, NULL);
  SoupMessage *message = soup_message_new (
    "GET", "https://api.steamcmd.net/v1/info/1091500");

  if (message == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                           "Cannot create the Steam update request");
      g_object_unref (session);
      return NULL;
    }

  GBytes *bytes = soup_session_send_and_read (session, message, NULL, error);
  gchar *build = NULL;

  if (bytes != NULL)
    {
      gsize length = 0;
      const gchar *data = g_bytes_get_data (bytes, &length);
      build = parse_steamcmd_json (data, length, error);
      g_bytes_unref (bytes);
    }

  g_object_unref (message);
  g_object_unref (session);
  return build;
#else
  g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                       "Built without libsoup; update checks are unavailable");
  return NULL;
#endif
}

gchar *
cn_updates_summary (const gchar *installed, const gchar *published,
                    gboolean installed_tested)
{
  if (published == NULL || *published == '\0')
    return g_strdup ("Could not determine the current public build.");

  if (installed == NULL || *installed == '\0')
    return g_strdup_printf ("The game is not installed, or its build is "
                            "unknown. Public build: %s.", published);

  if (g_strcmp0 (installed, published) != 0)
    return g_strdup_printf (
      "The game has updated (installed %s, public %s). Installed mods are "
      "likely out of date until the pack is updated.",
      installed, published);

  if (!installed_tested)
    return g_strdup_printf (
      "Build %s is current, but it is not in the pack's tested list.",
      installed);

  return g_strdup_printf ("Build %s is current and tested with this pack.",
                          installed);
}

/* ------------------------------------------------------------------------- */
/* GitHub app releases                                                       */
/* ------------------------------------------------------------------------- */

static void
github_asset_free (CnGithubAsset *asset)
{
  if (asset == NULL)
    return;

  g_free (asset->name);
  g_free (asset->url);
  g_free (asset);
}

void
cn_app_release_free (CnAppRelease *release)
{
  if (release == NULL)
    return;

  g_free (release->tag);
  g_free (release->version);
  g_free (release->title);
  g_free (release->notes);
  g_free (release->page_url);
  g_free (release->published_at);

  if (release->assets != NULL)
    g_ptr_array_free (release->assets, TRUE);

  g_free (release);
}

static gchar *
strip_version_prefix (const gchar *tag)
{
  if (tag == NULL)
    return NULL;

  while (*tag == 'v' || *tag == 'V')
    tag++;

  return g_strdup (tag);
}

CnAppRelease *
cn_updates_fetch_app_release (const gchar *repo,
                              const gchar *local_version,
                              GError **error)
{
#ifdef HAVE_LIBSOUP
  if (repo == NULL || *repo == '\0' || strchr (repo, '/') == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "Set a GitHub repository as owner/name first");
      return NULL;
    }

  gchar *url = g_strdup_printf (
    "https://api.github.com/repos/%s/releases/latest", repo);
  SoupSession *session = soup_session_new_with_options (
    "timeout", 20, "user-agent", "CyberNexus/" CN_VERSION, NULL);
  SoupMessage *message = soup_message_new ("GET", url);

  g_free (url);

  if (message == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                           "Cannot create the GitHub release request");
      g_object_unref (session);
      return NULL;
    }

  soup_message_headers_append (soup_message_get_request_headers (message),
                               "Accept", "application/vnd.github+json");

  GBytes *bytes = soup_session_send_and_read (session, message, NULL, error);
  guint status = soup_message_get_status (message);
  gchar *body = NULL;

  if (bytes != NULL)
    {
      gsize length = 0;
      const gchar *data = g_bytes_get_data (bytes, &length);
      body = g_strndup (data, length);
      g_bytes_unref (bytes);
    }

  g_object_unref (message);
  g_object_unref (session);

  if (body == NULL)
    return NULL;

  if (status == 404)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                   "No published GitHub release was found for %s", repo);
      g_free (body);
      return NULL;
    }

  if (status < 200 || status >= 300)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "GitHub returned HTTP %u for %s", status, repo);
      g_free (body);
      return NULL;
    }

  JsonParser *parser = json_parser_new ();

  if (!json_parser_load_from_data (parser, body, -1, error))
    {
      g_free (body);
      g_object_unref (parser);
      return NULL;
    }

  g_free (body);

  JsonNode *root = json_parser_get_root (parser);
  JsonObject *object = root != NULL && JSON_NODE_HOLDS_OBJECT (root)
                         ? json_node_get_object (root) : NULL;

  if (object == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "GitHub returned an invalid release");
      g_object_unref (parser);
      return NULL;
    }

  CnAppRelease *release = g_new0 (CnAppRelease, 1);
  release->tag = g_strdup (child_string (object, "tag_name"));
  release->version = strip_version_prefix (release->tag);
  release->title = g_strdup (child_string (object, "name"));
  release->notes = g_strdup (child_string (object, "body"));
  release->page_url = g_strdup (child_string (object, "html_url"));
  release->published_at = g_strdup (child_string (object, "published_at"));
  release->assets = g_ptr_array_new_with_free_func (
    (GDestroyNotify) github_asset_free);

  JsonNode *assets_node = json_object_get_member (object, "assets");
  JsonArray *array = assets_node != NULL && JSON_NODE_HOLDS_ARRAY (assets_node)
                       ? json_node_get_array (assets_node) : NULL;

  for (guint i = 0; array != NULL && i < json_array_get_length (array); i++)
    {
      JsonObject *node = json_array_get_object_element (array, i);

      if (node == NULL)
        continue;

      CnGithubAsset *asset = g_new0 (CnGithubAsset, 1);
      asset->name = g_strdup (child_string (node, "name"));
      asset->url = g_strdup (child_string (node, "browser_download_url"));

      JsonNode *size = json_object_get_member (node, "size");

      if (size != NULL && JSON_NODE_HOLDS_VALUE (size))
        asset->size = (guint64) json_node_get_double (size);

      g_ptr_array_add (release->assets, asset);
    }

  if (release->version == NULL || *release->version == '\0')
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "The GitHub release has no version tag");
      cn_app_release_free (release);
      g_object_unref (parser);
      return NULL;
    }

  release->newer = local_version != NULL &&
                   cn_updates_version_compare (release->version,
                                               local_version) > 0;

  g_object_unref (parser);
  return release;
#else
  (void) repo;
  (void) local_version;
  g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                       "Built without libsoup; update checks are unavailable");
  return NULL;
#endif
}

/* ------------------------------------------------------------------------- */
/* Version comparison                                                        */
/* ------------------------------------------------------------------------- */

static gint
compare_token (const gchar *a, gsize a_len, const gchar *b, gsize b_len)
{
  gboolean a_number = a_len > 0;
  gboolean b_number = b_len > 0;

  for (gsize i = 0; i < a_len; i++)
    {
      if (!g_ascii_isdigit (a[i]))
        {
          a_number = FALSE;
          break;
        }
    }

  for (gsize i = 0; i < b_len; i++)
    {
      if (!g_ascii_isdigit (b[i]))
        {
          b_number = FALSE;
          break;
        }
    }

  if (a_number && b_number)
    {
      gchar *a_text = g_strndup (a, a_len);
      gchar *b_text = g_strndup (b, b_len);
      gint64 a_value = g_ascii_strtoll (a_text, NULL, 10);
      gint64 b_value = g_ascii_strtoll (b_text, NULL, 10);
      g_free (a_text);
      g_free (b_text);

      if (a_value < b_value)
        return -1;

      if (a_value > b_value)
        return 1;

      return 0;
    }

  if (a_number != b_number)
    return a_number ? 1 : -1;

  gchar *a_text = g_strndup (a, a_len);
  gchar *b_text = g_strndup (b, b_len);
  gint result = g_ascii_strcasecmp (a_text, b_text);
  g_free (a_text);
  g_free (b_text);

  return result < 0 ? -1 : (result > 0 ? 1 : 0);
}

/* Compare dotted version strings, treating numeric runs numerically so that
 * 1.10 > 1.9. Non-numeric suffixes fall back to a case-insensitive compare. */
gint
cn_updates_version_compare (const gchar *a, const gchar *b)
{
  if (g_strcmp0 (a, b) == 0)
    return 0;

  if (a == NULL)
    return -1;

  if (b == NULL)
    return 1;

  const gchar *pa = a;
  const gchar *pb = b;

  while (*pa != '\0' || *pb != '\0')
    {
      /* Skip separators. */
      while (*pa != '\0' && !g_ascii_isalnum (*pa))
        pa++;

      while (*pb != '\0' && !g_ascii_isalnum (*pb))
        pb++;

      if (*pa == '\0' || *pb == '\0')
        break;

      gboolean a_digit = g_ascii_isdigit (*pa);
      gboolean b_digit = g_ascii_isdigit (*pb);

      const gchar *a_start = pa;
      const gchar *b_start = pb;

      while (*pa != '\0' &&
             (a_digit ? g_ascii_isdigit (*pa) : g_ascii_isalpha (*pa)))
        pa++;

      while (*pb != '\0' &&
             (b_digit ? g_ascii_isdigit (*pb) : g_ascii_isalpha (*pb)))
        pb++;

      gint result = compare_token (a_start, (gsize) (pa - a_start),
                                   b_start, (gsize) (pb - b_start));

      if (result != 0)
        return result;
    }

  if (*pa != '\0')
    return 1;

  if (*pb != '\0')
    return -1;

  return 0;
}

/* ------------------------------------------------------------------------- */
/* Pack updates                                                              */
/* ------------------------------------------------------------------------- */

void
cn_pack_update_free (CnPackUpdate *update)
{
  if (update == NULL)
    return;

  g_free (update->remote_version);
  g_free (update->release_notes);
  g_free (update->manifest);
  g_free (update);
}

CnPackUpdate *
cn_updates_fetch_pack (const gchar *url, const gchar *local_version,
                       GError **error)
{
#ifdef HAVE_LIBSOUP
  if (url == NULL || *url == '\0')
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "No pack source URL is configured");
      return NULL;
    }

  SoupSession *session = soup_session_new_with_options (
    "timeout", 30, "user-agent", "CyberNexus/" CN_VERSION, NULL);
  SoupMessage *message = soup_message_new ("GET", url);

  if (message == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Invalid URL: %s",
                   url);
      g_object_unref (session);
      return NULL;
    }

  GBytes *bytes = soup_session_send_and_read (session, message, NULL, error);
  guint status = soup_message_get_status (message);
  gchar *body = NULL;

  if (bytes != NULL)
    {
      gsize length = 0;
      const gchar *data = g_bytes_get_data (bytes, &length);
      body = g_strndup (data, length);
      g_bytes_unref (bytes);
    }

  g_object_unref (message);
  g_object_unref (session);

  if (body == NULL)
    return NULL;

  if (status < 200 || status >= 300)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Pack server returned HTTP %u", status);
      g_free (body);
      return NULL;
    }

  CnPack *remote = cn_pack_load_data (body, strlen (body), error);

  if (remote == NULL)
    {
      g_free (body);
      return NULL;
    }

  CnPackUpdate *update = g_new0 (CnPackUpdate, 1);
  update->remote_version = g_strdup (remote->pack_version);
  update->manifest = body;
  update->newer = cn_updates_version_compare (remote->pack_version,
                                              local_version) > 0;
  cn_pack_free (remote);
  return update;
#else
  (void) url;
  (void) local_version;
  g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                       "Built without libsoup; pack updates are unavailable");
  return NULL;
#endif
}

/* ------------------------------------------------------------------------- */
/* Mod updates                                                               */
/* ------------------------------------------------------------------------- */

gchar *
cn_updates_mod_version (gint64 mod_id, gint64 file_id,
                        const gchar *api_key, GError **error)
{
  gchar *path = g_strdup_printf (
    "games/%s/mods/%" G_GINT64_FORMAT "/files/%" G_GINT64_FORMAT ".json",
    CN_NEXUS_GAME_DOMAIN, mod_id, file_id);
  gchar *text = cn_nexus_api_get (path, api_key, error);
  g_free (path);

  if (text == NULL)
    return NULL;

  JsonParser *parser = json_parser_new();
  gboolean ok = json_parser_load_from_data (parser, text, -1, error);
  g_free (text);

  if (!ok)
    {
      g_object_unref (parser);
      return NULL;
    }

  JsonNode *root = json_parser_get_root (parser);
  JsonObject *object = root != NULL && JSON_NODE_HOLDS_OBJECT (root)
                         ? json_node_get_object (root) : NULL;
  gchar *version = NULL;

  if (object != NULL && json_object_has_member (object, "version"))
    {
      JsonNode *node = json_object_get_member (object, "version");

      if (node != NULL && JSON_NODE_HOLDS_VALUE (node))
        {
          if (json_node_get_value_type (node) == G_TYPE_STRING)
            version = g_strdup (json_node_get_string (node));
          else
            version = json_to_string (node, FALSE);
        }
    }

  g_object_unref (parser);

  if (version == NULL)
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                         "Nexus returned no file version");

  return version;
}

/* ------------------------------------------------------------------------- */
/* Installed build tracking                                                  */
/* ------------------------------------------------------------------------- */

static gchar *
build_state_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "cyber-nexus",
                           "last-build", NULL);
}

gboolean
cn_updates_note_build (const gchar *build_id, gchar **previous, GError **error)
{
  if (previous != NULL)
    *previous = NULL;

  if (build_id == NULL || *build_id == '\0')
    return FALSE;

  gchar *path = build_state_path ();
  gchar *parent = g_path_get_dirname (path);

  if (g_mkdir_with_parents (parent, 0700) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create '%s'", parent);
      g_free (parent);
      g_free (path);
      return FALSE;
    }

  g_free (parent);

  gchar *stored = NULL;
  g_file_get_contents (path, &stored, NULL, NULL);

  if (stored != NULL)
    g_strstrip (stored);

  gboolean changed = stored != NULL && *stored != '\0' &&
                     g_strcmp0 (stored, build_id) != 0;

  if (changed && previous != NULL)
    *previous = g_strdup (stored);

  gchar *contents = g_strdup_printf ("%s\n", build_id);
  gboolean written = g_file_set_contents (path, contents, -1, error);
  g_free (contents);
  g_free (stored);
  g_free (path);

  if (!written)
    {
      g_clear_pointer (previous, g_free);
      return FALSE;
    }

  return changed;
}
