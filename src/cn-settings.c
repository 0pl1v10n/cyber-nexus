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
  const gchar *override = cn_env_override ("SETTINGS_FILE");

  if (override != NULL && *override != '\0')
    return g_strdup (override);

  return g_build_filename (g_get_user_config_dir (), "ncpd",
                           "settings.ini", NULL);
}

static gchar *
take_value (GHashTable *values, const gchar *key)
{
  const gchar *value = g_hash_table_lookup (values, key);
  gchar *copy = g_strdup (value != NULL ? value : "");
  g_strstrip (copy);
  return copy;
}

static gboolean
parse_bool (const gchar *value, gboolean fallback)
{
  if (value == NULL || *value == '\0')
    return fallback;

  if (g_ascii_strcasecmp (value, "true") == 0 ||
      g_ascii_strcasecmp (value, "yes") == 0 ||
      g_ascii_strcasecmp (value, "on") == 0 ||
      g_strcmp0 (value, "1") == 0)
    return TRUE;

  if (g_ascii_strcasecmp (value, "false") == 0 ||
      g_ascii_strcasecmp (value, "no") == 0 ||
      g_ascii_strcasecmp (value, "off") == 0 ||
      g_strcmp0 (value, "0") == 0)
    return FALSE;

  return fallback;
}

static guint
parse_page_size (const gchar *value)
{
  if (value == NULL || *value == '\0')
    return CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE;

  gchar *end = NULL;
  gint64 parsed = g_ascii_strtoll (value, &end, 10);

  if (end == value || (end != NULL && *end != '\0'))
    return CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE;

  if (parsed < CN_SETTINGS_MIN_STORE_PAGE_SIZE)
    parsed = CN_SETTINGS_MIN_STORE_PAGE_SIZE;

  if (parsed > CN_SETTINGS_MAX_STORE_PAGE_SIZE)
    parsed = CN_SETTINGS_MAX_STORE_PAGE_SIZE;

  return (guint) parsed;
}

static void
set_defaults (CnSettings *settings)
{
  settings->client_id = g_strdup ("");
  settings->api_key = g_strdup ("");
  settings->github_repo = g_strdup (CN_GITHUB_REPO);
  settings->pack_source_url = g_strdup_printf (
    "https://github.com/%s/releases/latest/download/pack.json",
    CN_GITHUB_REPO);

  settings->mods_dir = g_strdup ("");
  settings->downloads_dir = g_strdup ("");
  settings->amethyst_dir = g_strdup ("");
  settings->store_page_size = CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE;
  settings->hide_adult = TRUE;
  settings->auto_update_check = TRUE;
}

CnSettings *
cn_settings_load (void)
{
  CnSettings *settings = g_new0 (CnSettings, 1);
  gchar *path = cn_settings_default_path ();
  GHashTable *values = cn_parse_ini_file (path);
  const gchar *override = cn_env_override ("SETTINGS_FILE");

  /* First launch after the NCPD rename: read the old settings file so the
   * stored account/API key and preferences carry over. Saves always go to the
   * new path. */
  if (values == NULL && (override == NULL || *override == '\0'))
    {
      gchar *legacy = g_build_filename (g_get_user_config_dir (), "cyber-nexus",
                                        "settings.ini", NULL);

      if (g_file_test (legacy, G_FILE_TEST_IS_REGULAR))
        {
          values = cn_parse_ini_file (legacy);

          if (values != NULL)
            g_info ("Imported legacy settings from %s", legacy);
        }

      g_free (legacy);
    }

  g_free (path);

  if (values == NULL)
    {
      set_defaults (settings);
      return settings;
    }

  settings->client_id = take_value (values, "client_id");
  settings->api_key = take_value (values, "api_key");
  settings->pack_source_url = take_value (values, "pack_source_url");
  settings->github_repo = take_value (values, "github_repo");

  settings->mods_dir = take_value (values, "mods_dir");
  settings->downloads_dir = take_value (values, "downloads_dir");
  settings->amethyst_dir = take_value (values, "amethyst_dir");

  settings->store_page_size = parse_page_size (
    g_hash_table_lookup (values, "store_page_size"));
  settings->hide_adult = parse_bool (
    g_hash_table_lookup (values, "hide_adult"), TRUE);
  settings->auto_update_check = parse_bool (
    g_hash_table_lookup (values, "auto_update_check"), TRUE);

  if (settings->github_repo == NULL || *settings->github_repo == '\0')
    {
      g_free (settings->github_repo);
      settings->github_repo = g_strdup (CN_GITHUB_REPO);
    }
  else if (g_strcmp0 (settings->github_repo, "0pl1v10n/cyber-nexus") == 0)
    {
      /* Follow the repository rename unless the user chose a custom repo. */
      g_free (settings->github_repo);
      settings->github_repo = g_strdup (CN_GITHUB_REPO);
    }

  if (settings->pack_source_url != NULL &&
      strstr (settings->pack_source_url,
              "github.com/0pl1v10n/cyber-nexus") != NULL)
    {
      g_free (settings->pack_source_url);
      settings->pack_source_url = g_strdup_printf (
        "https://github.com/%s/releases/latest/download/pack.json",
        settings->github_repo);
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

  guint page_size = settings->store_page_size;
  if (page_size < CN_SETTINGS_MIN_STORE_PAGE_SIZE ||
      page_size > CN_SETTINGS_MAX_STORE_PAGE_SIZE)
    page_size = CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE;

  gchar *contents = g_strdup_printf (
    "[account]\n"
    "client_id=%s\n"
    "api_key=%s\n"
    "\n[pack]\n"
    "pack_source_url=%s\n"
    "\n[updates]\n"
    "github_repo=%s\n"
    "\n[paths]\n"
    "mods_dir=%s\n"
    "downloads_dir=%s\n"
    "amethyst_dir=%s\n"
    "\n[store]\n"
    "store_page_size=%u\n"
    "hide_adult=%s\n"
    "\n[behavior]\n"
    "auto_update_check=%s\n",
    settings->client_id != NULL ? settings->client_id : "",
    settings->api_key != NULL ? settings->api_key : "",
    settings->pack_source_url != NULL ? settings->pack_source_url : "",
    settings->github_repo != NULL ? settings->github_repo : "",
    settings->mods_dir != NULL ? settings->mods_dir : "",
    settings->downloads_dir != NULL ? settings->downloads_dir : "",
    settings->amethyst_dir != NULL ? settings->amethyst_dir : "",
    page_size,
    settings->hide_adult ? "true" : "false",
    settings->auto_update_check ? "true" : "false");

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
  g_free (settings->mods_dir);
  g_free (settings->downloads_dir);
  g_free (settings->amethyst_dir);
  g_free (settings);
}
