#include "cn-nexus.h"

#include "cn-settings.h"
#include "config.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <string.h>

#ifdef HAVE_LIBSOUP
#include <libsoup/soup.h>
#endif

#ifdef HAVE_LIBSECRET
#include <libsecret/secret.h>
#endif

#define NEXUS_AUTHORIZE_URL "https://users.nexusmods.com/oauth/authorize"
#define NEXUS_TOKEN_URL     "https://users.nexusmods.com/oauth/token"
#define NEXUS_API_BASE      "https://api.nexusmods.com/v1"
#define NEXUS_REDIRECT_URI  "nxm://oauth/callback"
#define NEXUS_SCOPE         "openid profile"

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */

static gchar *
base64url (const guint8 *data, gsize length)
{
  gchar *encoded = g_base64_encode (data, length);
  GString *out = g_string_new (NULL);

  for (const gchar *p = encoded; *p != '\0'; p++)
    {
      if (*p == '+')
        g_string_append_c (out, '-');
      else if (*p == '/')
        g_string_append_c (out, '_');
      else if (*p != '=')
        g_string_append_c (out, *p);
    }

  g_free (encoded);
  return g_string_free (out, FALSE);
}

static gchar *
sha256_base64url (const gchar *text)
{
  gchar *hex = g_compute_checksum_for_data (G_CHECKSUM_SHA256,
                                            (const guchar *) text,
                                            strlen (text));
  gsize hex_length = strlen (hex);
  gsize raw_length = hex_length / 2;
  guint8 *raw = g_malloc (raw_length);

  for (gsize i = 0; i < raw_length; i++)
    {
      gchar pair[3] = { hex[i * 2], hex[i * 2 + 1], '\0' };
      raw[i] = (guint8) g_ascii_strtoull (pair, NULL, 16);
    }

  gchar *result = base64url (raw, raw_length);

  g_free (raw);
  g_free (hex);
  return result;
}

static gchar *
config_path (const gchar *name)
{
  return g_build_filename (g_get_user_config_dir (), "ncpd", name, NULL);
}

static gchar *
legacy_config_path (const gchar *name)
{
  return g_build_filename (g_get_user_config_dir (), "cyber-nexus", name, NULL);
}

/* Read a per-user state file written by NCPD, falling back to the file from
 * the pre-rename Cyber Nexus config directory once. Writers always use the
 * new location. */
static gboolean
read_config_file (const gchar *name, gchar **contents)
{
  gchar *path = config_path (name);
  gboolean ok = g_file_get_contents (path, contents, NULL, NULL);

  g_free (path);

  if (ok)
    return TRUE;

  gchar *legacy = legacy_config_path (name);

  ok = g_file_get_contents (legacy, contents, NULL, NULL);
  g_free (legacy);
  return ok;
}

static gboolean
remove_config_file (const gchar *name)
{
  gchar *path = config_path (name);
  gboolean removed = g_remove (path) == 0;

  g_free (path);

  gchar *legacy = legacy_config_path (name);

  if (g_remove (legacy) == 0)
    removed = TRUE;

  g_free (legacy);
  return removed;
}

static gboolean
ensure_config_dir (GError **error)
{
  gchar *directory = g_build_filename (g_get_user_config_dir (),
                                       "ncpd", NULL);
  gboolean ok = g_mkdir_with_parents (directory, 0700) == 0;

  if (!ok)
    g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                 "Cannot create '%s'", directory);

  g_free (directory);
  return ok;
}

/* ------------------------------------------------------------------------- */
/* HTTP                                                                      */
/* ------------------------------------------------------------------------- */

typedef struct
{
  gint status;
  GBytes *body;
} HttpResponse;

static void
http_response_free (HttpResponse *response)
{
  if (response == NULL)
    return;

  if (response->body != NULL)
    g_bytes_unref (response->body);

  g_free (response);
}

static HttpResponse *
http_request (const gchar *method,
              const gchar *url,
              const gchar *content_type,
              const gchar *body,
              GHashTable *headers,
              GError **error)
{
#ifdef HAVE_LIBSOUP
  SoupSession *session = soup_session_new_with_options (
    "timeout", 30, "user-agent", "NCPD/" CN_VERSION, NULL);
  SoupMessage *message = soup_message_new (method, url);

  if (message == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Invalid URL: %s", url);
      g_object_unref (session);
      return NULL;
    }

  if (headers != NULL)
    {
      GHashTableIter iter;
      gpointer key, value;

      g_hash_table_iter_init (&iter, headers);

      while (g_hash_table_iter_next (&iter, &key, &value))
        soup_message_headers_append (soup_message_get_request_headers (message),
                                     key, value);
    }

  if (body != NULL)
    {
      GBytes *bytes = g_bytes_new (body, strlen (body));
      soup_message_set_request_body_from_bytes (
        message, content_type != NULL ? content_type
                                      : "application/octet-stream",
        bytes);
      g_bytes_unref (bytes);
    }

  GBytes *response_bytes = soup_session_send_and_read (session, message, NULL,
                                                       error);
  gint status = soup_message_get_status (message);

  g_object_unref (message);
  g_object_unref (session);

  if (response_bytes == NULL)
    return NULL;

  HttpResponse *response = g_new0 (HttpResponse, 1);
  response->status = status;
  response->body = response_bytes;
  return response;
#else
  (void) method;
  (void) url;
  (void) content_type;
  (void) body;
  (void) headers;
  g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                       "Built without libsoup; Nexus requests are unavailable");
  return NULL;
#endif
}

static gchar *
bytes_to_string (GBytes *bytes)
{
  gsize length = 0;
  const gchar *data = g_bytes_get_data (bytes, &length);
  return g_strndup (data, length);
}

static gboolean
status_ok (gint status)
{
  return status >= 200 && status < 300;
}

static gchar *
json_string_member (JsonObject *object, const gchar *member)
{
  if (object == NULL || !json_object_has_member (object, member))
    return NULL;

  JsonNode *node = json_object_get_member (object, member);

  if (node == NULL)
    return NULL;

  if (JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_STRING)
    return g_strdup (json_node_get_string (node));

  return NULL;
}

static gboolean
json_bool_member (JsonObject *object, const gchar *member)
{
  if (object == NULL || !json_object_has_member (object, member))
    return FALSE;

  JsonNode *node = json_object_get_member (object, member);
  return node != NULL && JSON_NODE_HOLDS_VALUE (node) &&
         json_node_get_value_type (node) == G_TYPE_BOOLEAN &&
         json_node_get_boolean (node);
}

static JsonObject *
parse_object (const gchar *text, GError **error)
{
  JsonParser *parser = json_parser_new ();

  if (!json_parser_load_from_data (parser, text, -1, error))
    {
      g_object_unref (parser);
      return NULL;
    }

  JsonNode *root = json_parser_get_root (parser);

  if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root))
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "Nexus response is not a JSON object");
      g_object_unref (parser);
      return NULL;
    }

  /* Return an owned copy by serialising and reparsing would be wasteful; keep
   * the parser alive with the object through a wrapper instead. Callers use
   * the object immediately, so hand ownership of the parser to the caller via
   * a hidden reference is not possible. Use json_object_ref(). */
  JsonObject *object = json_object_ref (json_node_get_object (root));
  g_object_unref (parser);
  return object;
}

static void
object_free (JsonObject *object)
{
  if (object != NULL)
    json_object_unref (object);
}

/* ------------------------------------------------------------------------- */
/* Token storage                                                             */
/* ------------------------------------------------------------------------- */

gchar *
cn_nexus_token_path (void)
{
  return config_path ("token.json");
}

#ifdef HAVE_LIBSECRET
static const SecretSchema cn_secret_schema = {
  .name = "io.github._0pl1v10n.NCPD.Token",
  .flags = SECRET_SCHEMA_NONE,
  .attributes = {
    { "account", SECRET_SCHEMA_ATTRIBUTE_STRING },
    { NULL, 0 },
  },
};

static const SecretSchema cn_secret_legacy_schema = {
  .name = "io.github._0pl1v10n.CyberNexus.Token",
  .flags = SECRET_SCHEMA_NONE,
  .attributes = {
    { "account", SECRET_SCHEMA_ATTRIBUTE_STRING },
    { NULL, 0 },
  },
};
#endif

static gchar *
token_to_json (CnNexusToken *token)
{
  JsonBuilder *builder = json_builder_new ();

  json_builder_begin_object (builder);
  json_builder_set_member_name (builder, "access_token");
  json_builder_add_string_value (builder,
                                 token->access_token != NULL
                                   ? token->access_token : "");
  json_builder_set_member_name (builder, "refresh_token");
  json_builder_add_string_value (builder,
                                 token->refresh_token != NULL
                                   ? token->refresh_token : "");
  json_builder_set_member_name (builder, "expires_at");
  json_builder_add_int_value (builder, token->expires_at);
  json_builder_set_member_name (builder, "user_name");
  json_builder_add_string_value (builder,
                                 token->user_name != NULL
                                   ? token->user_name : "");
  json_builder_set_member_name (builder, "premium");
  json_builder_add_boolean_value (builder, token->premium);
  json_builder_end_object (builder);

  JsonNode *root = json_builder_get_root (builder);
  JsonGenerator *generator = json_generator_new ();
  json_generator_set_root (generator, root);
  gchar *text = json_generator_to_data (generator, NULL);

  g_object_unref (generator);
  json_node_free (root);
  g_object_unref (builder);

  return text;
}

static CnNexusToken *
token_from_json (const gchar *text)
{
  JsonParser *parser = json_parser_new ();

  if (!json_parser_load_from_data (parser, text, -1, NULL))
    {
      g_object_unref (parser);
      return NULL;
    }

  JsonNode *root = json_parser_get_root (parser);
  JsonObject *object = root != NULL && JSON_NODE_HOLDS_OBJECT (root)
                         ? json_node_get_object (root) : NULL;

  if (object == NULL)
    {
      g_object_unref (parser);
      return NULL;
    }

  CnNexusToken *token = g_new0 (CnNexusToken, 1);
  token->access_token = json_string_member (object, "access_token");
  token->refresh_token = json_string_member (object, "refresh_token");
  token->user_name = json_string_member (object, "user_name");

  if (json_object_has_member (object, "expires_at"))
    token->expires_at = json_node_get_int (
      json_object_get_member (object, "expires_at"));

  token->premium = json_bool_member (object, "premium");

  g_object_unref (parser);

  if (token->access_token == NULL || *token->access_token == '\0')
    {
      cn_nexus_token_free (token);
      return NULL;
    }

  return token;
}

CnNexusToken *
cn_nexus_token_load (void)
{
#ifdef HAVE_LIBSECRET
  GError *error = NULL;
  gchar *blob = secret_password_lookup_sync (&cn_secret_schema, NULL, &error,
                                             "account", "nexus", NULL);

  if (error != NULL)
    g_clear_error (&error);

  if (blob != NULL)
    {
      CnNexusToken *token = token_from_json (blob);
      secret_password_free (blob);
      return token;
    }

  error = NULL;
  blob = secret_password_lookup_sync (&cn_secret_legacy_schema, NULL, &error,
                                      "account", "nexus", NULL);

  if (error != NULL)
    g_clear_error (&error);

  if (blob != NULL)
    {
      CnNexusToken *token = token_from_json (blob);
      secret_password_free (blob);
      return token;
    }
#endif

  gchar *contents = NULL;
  CnNexusToken *token = NULL;

  if (read_config_file ("token.json", &contents))
    token = token_from_json (contents);

  g_free (contents);
  return token;
}

gboolean
cn_nexus_token_save (CnNexusToken *token, GError **error)
{
  if (token == NULL || token->access_token == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "Token is not set");
      return FALSE;
    }

  gchar *json = token_to_json (token);
  gboolean stored = FALSE;

#ifdef HAVE_LIBSECRET
  GError *secret_error = NULL;

  stored = secret_password_store_sync (&cn_secret_schema,
                                       SECRET_COLLECTION_DEFAULT,
                                       "NCPD OAuth token", json,
                                       NULL, &secret_error,
                                       "account", "nexus", NULL);

  if (!stored)
    g_clear_error (&secret_error);
#endif

  if (!stored)
    {
      if (!ensure_config_dir (error))
        {
          g_free (json);
          return FALSE;
        }

      gchar *path = cn_nexus_token_path ();

      if (!g_file_set_contents (path, json, -1, error))
        {
          g_free (path);
          g_free (json);
          return FALSE;
        }

      g_chmod (path, 0600);
      g_free (path);
    }

  g_free (json);
  return TRUE;
}

void
cn_nexus_token_clear (void)
{
#ifdef HAVE_LIBSECRET
  GError *error = NULL;
  secret_password_clear_sync (&cn_secret_schema, NULL, &error,
                              "account", "nexus", NULL);

  if (error != NULL)
    g_clear_error (&error);

  error = NULL;
  secret_password_clear_sync (&cn_secret_legacy_schema, NULL, &error,
                              "account", "nexus", NULL);

  if (error != NULL)
    g_clear_error (&error);
#endif

  remove_config_file ("token.json");
}

void
cn_nexus_token_free (CnNexusToken *token)
{
  if (token == NULL)
    return;

  g_free (token->access_token);
  g_free (token->refresh_token);
  g_free (token->user_name);
  g_free (token);
}

gboolean
cn_nexus_token_expired (CnNexusToken *token)
{
  if (token == NULL || token->expires_at == 0)
    return FALSE;

  return token->expires_at <= (g_get_real_time () / G_USEC_PER_SEC) + 30;
}

/* ------------------------------------------------------------------------- */
/* OAuth                                                                     */
/* ------------------------------------------------------------------------- */

static gchar *
pending_path (void)
{
  return config_path ("oauth-pending.json");
}

gchar *
cn_nexus_begin_oauth (const gchar *client_id, GError **error)
{
  if (client_id == NULL || *client_id == '\0')
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "A Nexus OAuth client id must be configured");
      return NULL;
    }

  gchar *first = g_uuid_string_random ();
  gchar *second = g_uuid_string_random ();
  gchar *third = g_uuid_string_random ();
  gchar *verifier = g_strconcat (first, second, third, NULL);
  gchar *challenge = sha256_base64url (verifier);
  gchar *state = g_uuid_string_random ();

  if (!ensure_config_dir (error))
    {
      g_free (first);
      g_free (second);
      g_free (third);
      g_free (verifier);
      g_free (challenge);
      g_free (state);
      return NULL;
    }

  JsonBuilder *builder = json_builder_new ();
  json_builder_begin_object (builder);
  json_builder_set_member_name (builder, "client_id");
  json_builder_add_string_value (builder, client_id);
  json_builder_set_member_name (builder, "verifier");
  json_builder_add_string_value (builder, verifier);
  json_builder_set_member_name (builder, "state");
  json_builder_add_string_value (builder, state);
  json_builder_set_member_name (builder, "created");
  json_builder_add_int_value (builder, g_get_real_time () / G_USEC_PER_SEC);
  json_builder_end_object (builder);

  JsonNode *root = json_builder_get_root (builder);
  JsonGenerator *generator = json_generator_new ();
  json_generator_set_root (generator, root);
  gchar *json = json_generator_to_data (generator, NULL);
  gchar *path = pending_path ();
  gboolean ok = g_file_set_contents (path, json, -1, error);

  if (ok)
    g_chmod (path, 0600);

  g_object_unref (generator);
  json_node_free (root);
  g_object_unref (builder);
  g_free (json);
  g_free (path);

  gchar *url = NULL;

  if (ok)
    {
      gchar *escaped_redirect = g_uri_escape_string (NEXUS_REDIRECT_URI,
                                                     NULL, TRUE);
      gchar *escaped_scope = g_uri_escape_string (NEXUS_SCOPE, NULL, TRUE);
      gchar *escaped_client = g_uri_escape_string (client_id, NULL, TRUE);
      gchar *escaped_state = g_uri_escape_string (state, NULL, TRUE);

      url = g_strdup_printf (
        "%s?response_type=code&client_id=%s&redirect_uri=%s&scope=%s"
        "&state=%s&code_challenge=%s&code_challenge_method=S256",
        NEXUS_AUTHORIZE_URL, escaped_client, escaped_redirect, escaped_scope,
        escaped_state, challenge);

      g_free (escaped_redirect);
      g_free (escaped_scope);
      g_free (escaped_client);
      g_free (escaped_state);
    }

  g_free (first);
  g_free (second);
  g_free (third);
  g_free (verifier);
  g_free (challenge);
  g_free (state);

  return url;
}

static GHashTable *
parse_query_params (const gchar *query)
{
  if (query == NULL)
    return g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);

  return g_uri_parse_params (query, -1, "&", G_URI_PARAMS_NONE, NULL);
}

static gchar *
query_value (GHashTable *params, const gchar *key)
{
  const gchar *value = g_hash_table_lookup (params, key);
  return g_strdup (value != NULL ? value : "");
}

static CnNexusUser *
validate_internal (const gchar *access_token, const gchar *api_key,
                   CnNexusToken *token, GError **error)
{
  GHashTable *headers = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
                                               g_free);
  gchar *auth = NULL;

  if (api_key != NULL && *api_key != '\0')
    {
      g_hash_table_insert (headers, g_strdup ("apikey"), g_strdup (api_key));
    }
  else if (access_token != NULL && *access_token != '\0')
    {
      auth = g_strdup_printf ("Bearer %s", access_token);
      g_hash_table_insert (headers, g_strdup ("Authorization"), auth);
    }

  gchar *url = g_strdup_printf ("%s/users/validate.json", NEXUS_API_BASE);
  HttpResponse *response = http_request ("GET", url, NULL, NULL, headers, error);

  g_free (url);
  g_hash_table_destroy (headers);

  if (response == NULL)
    return NULL;

  CnNexusUser *user = NULL;

  if (!status_ok (response->status))
    {
      gchar *body = bytes_to_string (response->body);
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Nexus rejected the credentials (HTTP %d)%s%s",
                   response->status, *body != '\0' ? ": " : "",
                   *body != '\0' ? body : "");
      g_free (body);
      http_response_free (response);
      return NULL;
    }

  gchar *text = bytes_to_string (response->body);
  GError *json_error = NULL;
  JsonObject *object = parse_object (text, &json_error);

  g_free (text);

  if (object == NULL)
    {
      g_propagate_error (error, json_error);
      http_response_free (response);
      return NULL;
    }

  user = g_new0 (CnNexusUser, 1);
  user->user_id = json_string_member (object, "user_id");

  if (user->user_id == NULL)
    {
      JsonNode *node = json_object_get_member (object, "user_id");

      if (node != NULL && JSON_NODE_HOLDS_VALUE (node))
        {
          gchar *as_text = json_to_string (node, FALSE);
          user->user_id = as_text;
        }
    }

  user->name = json_string_member (object, "name");
  user->premium = json_bool_member (object, "is_premium");
  user->supporter = json_bool_member (object, "is_supporter");

  if (user->name == NULL)
    user->name = g_strdup ("");

  if (token != NULL)
    {
      g_free (token->user_name);
      token->user_name = g_strdup (user->name);
      token->premium = user->premium;
    }

  object_free (object);
  http_response_free (response);

  return user;
}

CnNexusUser *
cn_nexus_validate (const gchar *api_key, GError **error)
{
  gchar *trimmed_key = api_key != NULL ? g_strdup (api_key) : NULL;

  if (trimmed_key != NULL)
    g_strstrip (trimmed_key);

  if (trimmed_key != NULL && *trimmed_key != '\0')
    {
      CnNexusUser *user = validate_internal (NULL, trimmed_key, NULL, error);
      g_free (trimmed_key);
      return user;
    }

  g_free (trimmed_key);
  CnNexusToken *token = cn_nexus_token_load ();

  if (token == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                           "Not signed in to Nexus Mods");
      return NULL;
    }

  if (cn_nexus_token_expired (token))
    {
      if (!cn_nexus_refresh (token, error))
        {
          cn_nexus_token_free (token);
          return NULL;
        }
    }

  CnNexusUser *user = validate_internal (token->access_token, NULL, token,
                                         error);

  if (user != NULL)
    cn_nexus_token_save (token, NULL);

  cn_nexus_token_free (token);
  return user;
}

CnNexusUser *
cn_nexus_finish_oauth (const gchar *callback_url, GError **error)
{
  if (callback_url == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "No OAuth callback URL");
      return NULL;
    }

  GError *uri_error = NULL;
  GUri *uri = g_uri_parse (callback_url, G_URI_FLAGS_NONE, &uri_error);

  if (uri == NULL)
    {
      g_propagate_error (error, uri_error);
      return NULL;
    }

  GHashTable *params = parse_query_params (g_uri_get_query (uri));
  gchar *code = query_value (params, "code");
  gchar *state = query_value (params, "state");
  gchar *error_code = query_value (params, "error");

  g_uri_unref (uri);

  if (*error_code != '\0')
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Nexus authorization failed: %s", error_code);
      g_free (code);
      g_free (state);
      g_free (error_code);
      g_hash_table_destroy (params);
      return NULL;
    }

  if (*code == '\0' || *state == '\0')
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "OAuth callback is missing code or state");
      g_free (code);
      g_free (state);
      g_free (error_code);
      g_hash_table_destroy (params);
      return NULL;
    }

  gchar *path = pending_path ();
  gchar *contents = NULL;

  if (!read_config_file ("oauth-pending.json", &contents))
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                           "No pending OAuth request; start sign-in again");
      g_free (path);
      g_free (code);
      g_free (state);
      g_free (error_code);
      g_hash_table_destroy (params);
      return NULL;
    }

  GError *json_error = NULL;
  JsonObject *pending = parse_object (contents, &json_error);

  g_free (contents);

  if (pending == NULL)
    {
      g_propagate_error (error, json_error);
      g_free (path);
      g_free (code);
      g_free (state);
      g_free (error_code);
      g_hash_table_destroy (params);
      return NULL;
    }

  gchar *stored_state = json_string_member (pending, "state");
  gchar *verifier = json_string_member (pending, "verifier");
  gchar *client_id = json_string_member (pending, "client_id");
  object_free (pending);
  remove_config_file ("oauth-pending.json");

  if (g_strcmp0 (stored_state, state) != 0)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                           "OAuth state mismatch; ignoring callback");
      g_free (stored_state);
      g_free (verifier);
      g_free (client_id);
      g_free (path);
      g_free (code);
      g_free (state);
      g_free (error_code);
      g_hash_table_destroy (params);
      return NULL;
    }

  gchar *escaped_redirect = g_uri_escape_string (NEXUS_REDIRECT_URI, NULL, TRUE);
  gchar *escaped_code = g_uri_escape_string (code, NULL, TRUE);
  gchar *escaped_client = g_uri_escape_string (client_id != NULL ? client_id : "",
                                               NULL, TRUE);
  gchar *escaped_verifier = g_uri_escape_string (verifier != NULL ? verifier : "",
                                                 NULL, TRUE);

  gchar *body = g_strdup_printf (
    "grant_type=authorization_code&code=%s&redirect_uri=%s&client_id=%s"
    "&code_verifier=%s",
    escaped_code, escaped_redirect, escaped_client, escaped_verifier);

  HttpResponse *response = http_request (
    "POST", NEXUS_TOKEN_URL, "application/x-www-form-urlencoded", body, NULL,
    error);

  g_free (body);
  g_free (escaped_redirect);
  g_free (escaped_code);
  g_free (escaped_client);
  g_free (escaped_verifier);
  g_free (stored_state);
  g_free (verifier);
  g_free (client_id);
  g_free (path);
  g_free (code);
  g_free (state);
  g_free (error_code);
  g_hash_table_destroy (params);

  if (response == NULL)
    return NULL;

  gchar *text = bytes_to_string (response->body);

  if (!status_ok (response->status))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Nexus token exchange failed (HTTP %d): %s",
                   response->status, text);
      g_free (text);
      http_response_free (response);
      return NULL;
    }

  GError *token_error = NULL;
  JsonObject *object = parse_object (text, &token_error);

  g_free (text);
  http_response_free (response);

  if (object == NULL)
    {
      g_propagate_error (error, token_error);
      return NULL;
    }

  CnNexusToken *token = g_new0 (CnNexusToken, 1);
  token->access_token = json_string_member (object, "access_token");
  token->refresh_token = json_string_member (object, "refresh_token");

  gint64 expires_in = 0;

  if (json_object_has_member (object, "expires_in"))
    expires_in = json_node_get_int (json_object_get_member (object,
                                                            "expires_in"));

  token->expires_at = expires_in > 0
                        ? g_get_real_time () / G_USEC_PER_SEC + expires_in : 0;

  object_free (object);

  if (token->access_token == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "Nexus token response has no access token");
      cn_nexus_token_free (token);
      return NULL;
    }

  CnNexusUser *user = validate_internal (token->access_token, NULL, token,
                                         error);

  if (user == NULL)
    {
      cn_nexus_token_free (token);
      return NULL;
    }

  token->user_name = g_strdup (user->name);
  token->premium = user->premium;

  if (!cn_nexus_token_save (token, error))
    {
      cn_nexus_token_free (token);
      cn_nexus_user_free (user);
      return NULL;
    }

  cn_nexus_token_free (token);
  return user;
}

gboolean
cn_nexus_refresh (CnNexusToken *token, GError **error)
{
  if (token == NULL || token->refresh_token == NULL ||
      *token->refresh_token == '\0')
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                           "No refresh token is available");
      return FALSE;
    }

  CnSettings *settings = cn_settings_load ();
  gchar *escaped_refresh = g_uri_escape_string (token->refresh_token, NULL, TRUE);
  gchar *escaped_client = g_uri_escape_string (settings->client_id, NULL, TRUE);

  gchar *body = g_strdup_printf (
    "grant_type=refresh_token&refresh_token=%s&client_id=%s",
    escaped_refresh, escaped_client);

  HttpResponse *response = http_request (
    "POST", NEXUS_TOKEN_URL, "application/x-www-form-urlencoded", body, NULL,
    error);

  g_free (body);
  g_free (escaped_refresh);
  g_free (escaped_client);
  cn_settings_free (settings);

  if (response == NULL)
    return FALSE;

  gchar *text = bytes_to_string (response->body);

  if (!status_ok (response->status))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Nexus token refresh failed (HTTP %d): %s",
                   response->status, text);
      g_free (text);
      http_response_free (response);
      return FALSE;
    }

  GError *json_error = NULL;
  JsonObject *object = parse_object (text, &json_error);
  g_free (text);
  http_response_free (response);

  if (object == NULL)
    {
      g_propagate_error (error, json_error);
      return FALSE;
    }

  gchar *access = json_string_member (object, "access_token");
  gchar *refresh = json_string_member (object, "refresh_token");
  gint64 expires_in = 0;

  if (json_object_has_member (object, "expires_in"))
    expires_in = json_node_get_int (json_object_get_member (object,
                                                            "expires_in"));

  object_free (object);

  if (access == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "Nexus refresh response has no access token");
      g_free (refresh);
      return FALSE;
    }

  g_free (token->access_token);
  token->access_token = access;

  if (refresh != NULL)
    {
      g_free (token->refresh_token);
      token->refresh_token = refresh;
    }

  token->expires_at = expires_in > 0
                        ? g_get_real_time () / G_USEC_PER_SEC + expires_in : 0;

  return cn_nexus_token_save (token, error);
}

/* ------------------------------------------------------------------------- */
/* API                                                                       */
/* ------------------------------------------------------------------------- */

gchar *
cn_nexus_api_get (const gchar *path, const gchar *api_key, GError **error)
{
  CnNexusToken *token = NULL;
  gchar *access = NULL;
  gchar *trimmed_key = api_key != NULL ? g_strdup (api_key) : NULL;

  if (trimmed_key != NULL)
    g_strstrip (trimmed_key);

  if (trimmed_key == NULL || *trimmed_key == '\0')
    {
      g_clear_pointer (&trimmed_key, g_free);
      token = cn_nexus_token_load ();

      if (token == NULL)
        {
          g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                               "Not signed in to Nexus Mods");
          return NULL;
        }

      if (cn_nexus_token_expired (token))
        {
          if (!cn_nexus_refresh (token, error))
            {
              cn_nexus_token_free (token);
              return NULL;
            }
        }

      access = g_strdup (token->access_token);
    }

  GHashTable *headers = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
                                               g_free);

  if (access != NULL)
    {
      gchar *auth = g_strdup_printf ("Bearer %s", access);
      g_hash_table_insert (headers, g_strdup ("Authorization"), auth);
    }
  else
    {
      g_hash_table_insert (headers, g_strdup ("apikey"), g_strdup (trimmed_key));
    }

  gchar *url = g_strdup_printf ("%s/%s", NEXUS_API_BASE,
                                path != NULL ? path : "");
  HttpResponse *response = http_request ("GET", url, NULL, NULL, headers, error);

  g_free (url);
  g_hash_table_destroy (headers);
  g_free (trimmed_key);
  g_free (access);
  cn_nexus_token_free (token);

  if (response == NULL)
    return NULL;

  if (!status_ok (response->status))
    {
      gchar *body = bytes_to_string (response->body);
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Nexus API request failed (HTTP %d): %s",
                   response->status, body);
      g_free (body);
      http_response_free (response);
      return NULL;
    }

  gchar *text = bytes_to_string (response->body);
  http_response_free (response);
  return text;
}

gchar *
cn_nexus_graphql (const gchar *query, const gchar *variables_json,
                  GError **error)
{
  if (query == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "A GraphQL query is required");
      return NULL;
    }

  JsonBuilder *builder = json_builder_new ();

  json_builder_begin_object (builder);
  json_builder_set_member_name (builder, "query");
  json_builder_add_string_value (builder, query);

  if (variables_json != NULL && *variables_json != '\0')
    {
      JsonParser *parser = json_parser_new ();

      if (!json_parser_load_from_data (parser, variables_json, -1, error))
        {
          g_object_unref (parser);
          g_object_unref (builder);
          return NULL;
        }

      json_builder_set_member_name (builder, "variables");
      json_builder_add_value (builder,
                              json_node_copy (json_parser_get_root (parser)));
      g_object_unref (parser);
    }

  json_builder_end_object (builder);

  JsonGenerator *generator = json_generator_new ();
  JsonNode *root = json_builder_get_root (builder);
  json_generator_set_root (generator, root);
  gchar *body = json_generator_to_data (generator, NULL);

  json_node_free (root);
  g_object_unref (generator);
  g_object_unref (builder);

  GHashTable *headers = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
                                               g_free);
  g_hash_table_insert (headers, g_strdup ("Content-Type"),
                       g_strdup ("application/json"));
  g_hash_table_insert (headers, g_strdup ("Accept"),
                       g_strdup ("application/json"));

  HttpResponse *response = http_request (
    "POST", "https://api.nexusmods.com/v2/graphql", "application/json", body,
    headers, error);

  g_free (body);
  g_hash_table_destroy (headers);

  if (response == NULL)
    return NULL;

  gchar *text = bytes_to_string (response->body);

  if (!status_ok (response->status))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Nexus GraphQL request failed (HTTP %d): %s",
                   response->status, text);
      g_free (text);
      http_response_free (response);
      return NULL;
    }

  http_response_free (response);
  return text;
}

static gchar *
download_link_internal (gint64 mod_id,
                        gint64 file_id,
                        const gchar *api_key,
                        const gchar *key,
                        gint64 expires,
                        GError **error)
{
  gchar *path = g_strdup_printf (
    "games/%s/mods/%" G_GINT64_FORMAT "/files/%" G_GINT64_FORMAT
    "/download_link.json", CN_NEXUS_GAME_DOMAIN, mod_id, file_id);

  if (key != NULL && *key != '\0')
    {
      gchar *escaped = g_uri_escape_string (key, NULL, TRUE);
      gchar *with_query = g_strdup_printf (
        "%s?key=%s&expires=%" G_GINT64_FORMAT, path, escaped, expires);
      g_free (escaped);
      g_free (path);
      path = with_query;
    }

  gchar *text = cn_nexus_api_get (path, api_key, error);
  g_free (path);

  if (text == NULL)
    return NULL;

  JsonParser *parser = json_parser_new ();

  if (!json_parser_load_from_data (parser, text, -1, error))
    {
      g_free (text);
      g_object_unref (parser);
      return NULL;
    }

  JsonNode *root = json_parser_get_root (parser);
  JsonArray *array = root != NULL && JSON_NODE_HOLDS_ARRAY (root)
                       ? json_node_get_array (root) : NULL;
  gchar *link = NULL;

  if (array != NULL && json_array_get_length (array) > 0)
    {
      JsonObject *entry = json_array_get_object_element (array, 0);

      if (entry != NULL)
        {
          link = json_string_member (entry, "URI");

          if (link == NULL)
            link = json_string_member (entry, "uri");
        }
    }

  if (link == NULL)
    g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                         "Nexus returned no download link (Premium is required "
                         "for direct downloads)");

  g_object_unref (parser);
  g_free (text);
  return link;
}

gchar *
cn_nexus_download_link (gint64 mod_id, gint64 file_id, GError **error)
{
  return download_link_internal (mod_id, file_id, NULL, NULL, 0, error);
}

gchar *
cn_nexus_download_link_auth (gint64 mod_id,
                             gint64 file_id,
                             const gchar *api_key,
                             const gchar *key,
                             gint64 expires,
                             GError **error)
{
  return download_link_internal (mod_id, file_id, api_key, key, expires,
                                 error);
}

gchar *
cn_nexus_nxm_url (gint64 mod_id, gint64 file_id)
{
  return g_strdup_printf ("nxm://%s/mods/%" G_GINT64_FORMAT
                          "/files/%" G_GINT64_FORMAT,
                          CN_NEXUS_GAME_DOMAIN, mod_id, file_id);
}

gchar *
cn_nexus_file_page_url (gint64 mod_id, gint64 file_id)
{
  return g_strdup_printf (
    "https://www.nexusmods.com/%s/mods/%" G_GINT64_FORMAT
    "?tab=files&file_id=%" G_GINT64_FORMAT,
    CN_NEXUS_GAME_DOMAIN, mod_id, file_id);
}

void
cn_nexus_user_free (CnNexusUser *user)
{
  if (user == NULL)
    return;

  g_free (user->user_id);
  g_free (user->name);
  g_free (user);
}
