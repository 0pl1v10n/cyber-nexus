#include "cn-steam.h"

#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

#define CYBERPUNK_APP_ID "1091500"

/* Skip whitespace in a VDF fragment. */
static const gchar *
skip_ws (const gchar *p)
{
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
    p++;
  return p;
}

/* Read the quoted value that starts at @p. */
static gchar *
vdf_value_at (const gchar *p)
{
  p = skip_ws (p);

  if (*p != '"')
    return NULL;

  p++;

  const gchar *end = strchr (p, '"');
  if (end == NULL)
    return NULL;

  return g_strndup (p, end - p);
}

static gchar *
vdf_first_value (const gchar *text, const gchar *key)
{
  gchar *needle = g_strdup_printf ("\"%s\"", key);
  gsize needle_len = strlen (needle);
  const gchar *p = strstr (text, needle);

  g_free (needle);

  if (p == NULL)
    return NULL;

  return vdf_value_at (p + needle_len);
}

static GPtrArray *
vdf_all_values (const gchar *text, const gchar *key)
{
  GPtrArray *values = g_ptr_array_new_with_free_func (g_free);
  gchar *needle = g_strdup_printf ("\"%s\"", key);
  gsize needle_len = strlen (needle);
  const gchar *p = text;

  while ((p = strstr (p, needle)) != NULL)
    {
      gchar *value = vdf_value_at (p + needle_len);

      if (value != NULL)
        g_ptr_array_add (values, value);

      p += needle_len;
    }

  g_free (needle);
  return values;
}

static gchar *
find_steam_root (void)
{
  const gchar *env = g_getenv ("STEAM_ROOT");

  if (env != NULL && g_file_test (env, G_FILE_TEST_IS_DIR))
    return g_strdup (env);

  const gchar *home = g_get_home_dir ();
  const gchar *candidates[] = {
    ".local/share/Steam",
    ".steam/steam",
    ".steam/root",
    ".var/app/com.valvesoftware.Steam/data/Steam",
    NULL,
  };

  for (guint i = 0; candidates[i] != NULL; i++)
    {
      gchar *path = g_build_filename (home, candidates[i], NULL);

      if (g_file_test (path, G_FILE_TEST_IS_DIR))
        return path;

      g_free (path);
    }

  return NULL;
}

static gboolean
ptr_array_contains (GPtrArray *array, const gchar *value)
{
  for (guint i = 0; i < array->len; i++)
    {
      if (g_strcmp0 (g_ptr_array_index (array, i), value) == 0)
        return TRUE;
    }

  return FALSE;
}

CnSteamGame *
cn_steam_detect (void)
{
  gchar *root = find_steam_root ();

  if (root == NULL)
    return NULL;

  /* libraryfolders.vdf lives in steamapps on modern Steam and in config on
   * older clients. Try both. */
  gchar *library_file = g_build_filename (root, "steamapps",
                                          "libraryfolders.vdf", NULL);
  gchar *contents = NULL;

  if (!g_file_get_contents (library_file, &contents, NULL, NULL))
    {
      g_free (library_file);
      library_file = g_build_filename (root, "config",
                                       "libraryfolders.vdf", NULL);

      if (!g_file_get_contents (library_file, &contents, NULL, NULL))
        {
          g_free (library_file);
          g_free (root);
          return NULL;
        }
    }

  g_free (library_file);

  GPtrArray *libraries = g_ptr_array_new_with_free_func (g_free);
  g_ptr_array_add (libraries, g_strdup (root));

  GPtrArray *paths = vdf_all_values (contents, "path");
  for (guint i = 0; i < paths->len; i++)
    {
      const gchar *path = g_ptr_array_index (paths, i);

      if (!ptr_array_contains (libraries, path))
        g_ptr_array_add (libraries, g_strdup (path));
    }

  g_ptr_array_free (paths, TRUE);
  g_free (contents);

  CnSteamGame *result = NULL;
  gchar *manifest_name = g_strdup_printf ("appmanifest_%s.acf",
                                          CYBERPUNK_APP_ID);

  for (guint i = 0; i < libraries->len && result == NULL; i++)
    {
      const gchar *library = g_ptr_array_index (libraries, i);
      gchar *manifest = g_build_filename (library, "steamapps",
                                          manifest_name, NULL);
      gchar *manifest_contents = NULL;

      if (g_file_get_contents (manifest, &manifest_contents, NULL, NULL))
        {
          result = g_new0 (CnSteamGame, 1);
          result->library_path = g_strdup (library);
          result->appmanifest_path = g_strdup (manifest);
          result->build_id = vdf_first_value (manifest_contents, "buildid");
          result->game_path = g_build_filename (library, "steamapps", "common",
                                                "Cyberpunk 2077", NULL);

          g_free (manifest_contents);
        }

      g_free (manifest);
    }

  g_free (manifest_name);
  g_ptr_array_free (libraries, TRUE);
  g_free (root);

  return result;
}

void
cn_steam_game_free (CnSteamGame *game)
{
  if (game == NULL)
    return;

  g_free (game->library_path);
  g_free (game->game_path);
  g_free (game->appmanifest_path);
  g_free (game->build_id);
  g_free (game);
}

gboolean
cn_steam_launch_game (GError **error)
{
  gchar *steam = g_find_program_in_path ("steam");

  if (steam != NULL)
    {
      gchar *argv[] = { steam, "-applaunch", CYBERPUNK_APP_ID, NULL };

      if (g_spawn_async (NULL, argv, NULL,
                         G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                         G_SPAWN_STDERR_TO_DEV_NULL,
                         NULL, NULL, NULL, error))
        {
          g_free (steam);
          return TRUE;
        }

      g_free (steam);

      /* Fall through to the URI handler if spawning failed. */
      g_clear_error (error);
    }

  GError *launch_error = NULL;

  if (g_app_info_launch_default_for_uri (
        "steam://rungameid/" CYBERPUNK_APP_ID, NULL, &launch_error))
    return TRUE;

  g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
               "Could not ask Steam to launch Cyberpunk 2077: %s",
               launch_error != NULL ? launch_error->message
                                    : "no Steam handler found");
  g_clear_error (&launch_error);
  return FALSE;
}

static gboolean
process_matches (const gchar *pid)
{
  gchar *comm_path = g_build_filename ("/proc", pid, "comm", NULL);
  gchar *comm = NULL;
  gboolean match = FALSE;

  if (g_file_get_contents (comm_path, &comm, NULL, NULL))
    {
      g_strstrip (comm);

      if (strstr (comm, "Cyberpunk2077") != NULL ||
          strstr (comm, "Cyberpunk 2077") != NULL)
        match = TRUE;
    }

  g_free (comm);
  g_free (comm_path);

  if (match)
    return TRUE;

  gchar *cmdline_path = g_build_filename ("/proc", pid, "cmdline", NULL);
  gchar *cmdline = NULL;
  gsize length = 0;

  if (g_file_get_contents (cmdline_path, &cmdline, &length, NULL))
    {
      for (gsize i = 0; i < length; i++)
        {
          if (cmdline[i] == '\0')
            cmdline[i] = ' ';
        }

      if (strstr (cmdline, "Cyberpunk2077") != NULL ||
          strstr (cmdline, "Cyberpunk 2077") != NULL)
        match = TRUE;
    }

  g_free (cmdline);
  g_free (cmdline_path);
  return match;
}

gboolean
cn_steam_game_running (void)
{
  GDir *proc = g_dir_open ("/proc", 0, NULL);

  if (proc == NULL)
    return FALSE;

  const gchar *name;
  gboolean found = FALSE;

  while (!found && (name = g_dir_read_name (proc)) != NULL)
    {
      gboolean numeric = *name != '\0';

      for (const gchar *p = name; *p != '\0'; p++)
        {
          if (!g_ascii_isdigit (*p))
            {
              numeric = FALSE;
              break;
            }
        }

      if (numeric)
        found = process_matches (name);
    }

  g_dir_close (proc);
  return found;
}
