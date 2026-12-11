#include "cn-settings.h"

#include "cn-util.h"
#include "config.h"

#include <errno.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

gchar *
cn_settings_default_path (void)
{
  return g_build_filename (g_get_user_config_dir (), "cyber-nexus",
                           "settings.ini", NULL);
}

static gchar *
take_value (GHashTable *values, const gchar *key)
{
  const gchar *value = g_hash_table_lookup (values, key);
  return g_strdup (value != NULL ? value : "");
}

CnSettings *
cn_settings_load (void)
{
  CnSettings *settings = g_new0 (CnSettings, 1);
  gchar *path = cn_settings_default_path ();
  GHashTable *values = cn_parse_ini_file (path);

  g_free (path);

  if (values == NULL)
    {
      settings->client_id = g_strdup ("");
      settings->api_key = g_strdup ("");
      settings->github_repo = g_strdup (CN_GITHUB_REPO);
      settings->pack_source_url = g_strdup_printf (
        "https://github.com/%s/releases/latest/download/pack.json",
        CN_GITHUB_REPO);
      return settings;
    }

  settings->client_id = take_value (values, "client_id");
  settings->api_key = take_value (values, "api_key");
  settings->pack_source_url = take_value (values, "pack_source_url");
  settings->github_repo = take_value (values, "github_repo");

  if (settings->github_repo == NULL || *settings->github_repo == '\0')
    {
      g_free (settings->github_repo);
      settings->github_repo = g_strdup (CN_GITHUB_REPO);
    }

  if (settings->pack_source_url == NULL || *settings->pack_source_url == '\0')
    {
      g_free (settings->pack_source_url);
      settings->pack_source_url = g_strdup_printf (
        "https://github.com/%s/releases/latest/download/pack.json",
        settings->github_repo);
    }

  g_hash_table_destroy (values);
  return settings;
}

gboolean
cn_settings_save (CnSettings *settings, GError **error)
{
  if (settings == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "Settings are not set");
      return FALSE;
    }

  gchar *path = cn_settings_default_path ();
  gchar *directory = g_path_get_dirname (path);

  if (g_mkdir_with_parents (directory, 0755) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create '%s'", directory);
      g_free (directory);
      g_free (path);
      return FALSE;
    }

  gchar *contents = g_strdup_printf (
    "[account]\n"
    "client_id=%s\n"
    "api_key=%s\n"
    "\n[pack]\n"
    "pack_source_url=%s\n"
    "\n[updates]\n"
    "github_repo=%s\n",
    settings->client_id != NULL ? settings->client_id : "",
    settings->api_key != NULL ? settings->api_key : "",
    settings->pack_source_url != NULL ? settings->pack_source_url : "",
    settings->github_repo != NULL ? settings->github_repo : "");

  gboolean ok = g_file_set_contents (path, contents, -1, error);

  if (ok)
    g_chmod (path, 0600);

  g_free (contents);
  g_free (directory);
  g_free (path);

  return ok;
}

void
cn_settings_free (CnSettings *settings)
{
  if (settings == NULL)
    return;

  g_free (settings->client_id);
  g_free (settings->api_key);
  g_free (settings->pack_source_url);
  g_free (settings->github_repo);
  g_free (settings);
}
