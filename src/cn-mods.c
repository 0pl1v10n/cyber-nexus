#include "cn-mods.h"

#include "cn-util.h"

#include <glib/gstdio.h>
#include <json-glib/json-glib.h>
#include <string.h>

static gboolean
name_has_prefix (const gchar *name, const gchar *prefixes)
{
  if (prefixes == NULL || *prefixes == '\0')
    return FALSE;

  gchar **parts = g_strsplit (prefixes, ",", -1);
  gboolean matched = FALSE;

  for (guint i = 0; parts[i] != NULL && !matched; i++)
    {
      gchar *prefix = g_strstrip (parts[i]);

      if (*prefix != '\0' &&
          g_ascii_strncasecmp (name, prefix, strlen (prefix)) == 0)
        matched = TRUE;
    }

  g_strfreev (parts);
  return matched;
}

static void
cn_mod_free (CnMod *mod)
{
  if (mod == NULL)
    return;

  g_free (mod->folder_name);
  g_free (mod->path);
  g_free (mod->name);
  g_free (mod->author);
  g_free (mod->version);
  g_free (mod->nexus_url);
  g_free (mod->category);
  g_free (mod->source);
  g_free (mod);
}

static gint
mod_compare (gconstpointer a, gconstpointer b)
{
  const CnMod *ma = *(const CnMod * const *) a;
  const CnMod *mb = *(const CnMod * const *) b;

  return g_ascii_strcasecmp (ma->name, mb->name);
}

static gboolean
dir_has_files_recursive (const gchar *path, guint depth)
{
  GDir *dir = g_dir_open (path, 0, NULL);
  const gchar *name;
  gboolean found = FALSE;
  if (dir == NULL)
    return FALSE;
  while (!found && (name = g_dir_read_name (dir)) != NULL)
    {
      gchar *child = g_build_filename (path, name, NULL);
      if (g_file_test (child, G_FILE_TEST_IS_REGULAR))
        found = TRUE;
      else if (depth > 0 && g_file_test (child, G_FILE_TEST_IS_DIR))
        found = dir_has_files_recursive (child, depth - 1);
      g_free (child);
    }
  g_dir_close (dir);
  return found;
}

static CnMod *
mod_from_meta (const gchar *mods_dir, const gchar *name,
               GHashTable *meta, const gchar *personal_prefixes,
               const gchar *source_label)
{
  CnMod *mod = g_new0 (CnMod, 1);
  mod->folder_name = g_strdup (name);
  mod->path = g_build_filename (mods_dir, name, NULL);

  const gchar *nexus_name = meta ? g_hash_table_lookup (meta, "nexusname") : NULL;
  const gchar *author = meta ? g_hash_table_lookup (meta, "author") : NULL;
  const gchar *version = meta ? g_hash_table_lookup (meta, "version") : NULL;
  const gchar *url = meta ? g_hash_table_lookup (meta, "nexusurl") : NULL;
  const gchar *mod_id = meta ? g_hash_table_lookup (meta, "modid") : NULL;
  const gchar *file_id = meta ? g_hash_table_lookup (meta, "fileid") : NULL;
  const gchar *category = meta ? g_hash_table_lookup (meta, "categoryname") : NULL;

  mod->name = g_strdup ((nexus_name != NULL && *nexus_name != '\0') ? nexus_name : name);
  mod->author = g_strdup (author != NULL ? author : "");
  mod->version = g_strdup (version != NULL ? version : "");
  mod->nexus_url = g_strdup (url != NULL ? url : "");
  mod->category = g_strdup ((category != NULL && *category != '\0') ? category :
                            (source_label != NULL ? source_label : ""));
  mod->source = g_strdup (source_label != NULL && *source_label != '\0'
                            ? source_label : "NCPD");
  mod->mod_id = mod_id != NULL ? g_ascii_strtoll (mod_id, NULL, 10) : 0;
  mod->file_id = file_id != NULL ? g_ascii_strtoll (file_id, NULL, 10) : 0;
  mod->personal = name_has_prefix (name, personal_prefixes);
  mod->size = (gint64) cn_dir_size (mod->path);
  return mod;
}

GPtrArray *
cn_mods_scan (const gchar *mods_dir, const gchar *personal_prefixes)
{
  GPtrArray *mods = g_ptr_array_new_with_free_func ((GDestroyNotify) cn_mod_free);
  if (mods_dir == NULL)
    return mods;
  GDir *dir = g_dir_open (mods_dir, 0, NULL);
  if (dir == NULL)
    return mods;
  const gchar *name;
  while ((name = g_dir_read_name (dir)) != NULL)
    {
      if (name[0] == '.')
        continue;
      gchar *path = g_build_filename (mods_dir, name, NULL);
      if (!g_file_test (path, G_FILE_TEST_IS_DIR))
        { g_free (path); continue; }
      gchar *meta_path = g_build_filename (path, "meta.ini", NULL);
      GHashTable *meta = cn_parse_ini_file (meta_path);
      if (meta != NULL)
        {
          g_ptr_array_add (mods, mod_from_meta (mods_dir, name, meta,
                                                personal_prefixes,
                                                "NCPD"));
          g_hash_table_destroy (meta);
        }
      g_free (meta_path);
      g_free (path);
    }
  g_dir_close (dir);
  g_ptr_array_sort (mods, mod_compare);
  g_info ("Scanned mods dir %s: %u mods", mods_dir, mods->len);
  return mods;
}

GPtrArray *
cn_mods_scan_lenient (const gchar *mods_dir,
                      const gchar *personal_prefixes,
                      const gchar *source_label)
{
  GPtrArray *mods = g_ptr_array_new_with_free_func ((GDestroyNotify) cn_mod_free);
  if (mods_dir == NULL)
    return mods;
  GDir *dir = g_dir_open (mods_dir, 0, NULL);
  if (dir == NULL)
    {
      g_debug ("Mods scan: cannot open %s", mods_dir);
      return mods;
    }
  const gchar *name;
  while ((name = g_dir_read_name (dir)) != NULL)
    {
      if (name[0] == '.')
        continue;
      gchar *path = g_build_filename (mods_dir, name, NULL);
      if (!g_file_test (path, G_FILE_TEST_IS_DIR))
        { g_free (path); continue; }
      gchar *meta_path = g_build_filename (path, "meta.ini", NULL);
      GHashTable *meta = cn_parse_ini_file (meta_path);
      if (meta != NULL)
        {
          g_ptr_array_add (mods, mod_from_meta (mods_dir, name, meta,
                                                personal_prefixes, source_label));
          g_hash_table_destroy (meta);
        }
      else if (dir_has_files_recursive (path, 3))
        {
          /* Amethyst/manual mod folders often have no meta.ini. */
          g_ptr_array_add (mods, mod_from_meta (mods_dir, name, NULL,
                                                personal_prefixes, source_label));
        }
      g_free (meta_path);
      g_free (path);
    }
  g_dir_close (dir);
  g_ptr_array_sort (mods, mod_compare);
  g_info ("Scanned mods dir %s (%s): %u mods", mods_dir,
          source_label != NULL ? source_label : "mods", mods->len);
  return mods;
}

void
cn_mods_free (GPtrArray *mods)
{
  if (mods != NULL)
    g_ptr_array_free (mods, TRUE);
}

static gboolean
file_matches_extension (const gchar *name, const gchar *const *extensions)
{
  if (extensions == NULL)
    return TRUE;

  for (guint i = 0; extensions[i] != NULL; i++)
    {
      gsize ext_len = strlen (extensions[i]);
      gsize name_len = strlen (name);

      if (name_len >= ext_len &&
          g_ascii_strcasecmp (name + name_len - ext_len, extensions[i]) == 0)
        return TRUE;
    }

  return FALSE;
}

static gboolean
stock_game_dll (const gchar *name)
{
  static const gchar *const stock[] = {
    "libcrypto-1_1-x64.dll",
    "libssl-1_1-x64.dll",
    "pcre2-16.dll",
    "pcre2-8.dll",
    "PocoFoundation.dll",
    "PocoJSON.dll",
    "Qt5Core.dll",
    "Qt5Network.dll",
    "zlib1.dll",
    "steam_api.dll",
    "steam_api64.dll",
    "Galaxy64.dll",
    "GOG Galaxy.dll",
    NULL
  };

  for (guint i = 0; stock[i] != NULL; i++)
    if (g_ascii_strcasecmp (name, stock[i]) == 0)
      return TRUE;

  return FALSE;
}

/* Deployed mods often land as loose files (for example archive/pc/mod
 * archives or r6/tweaks YAML files) rather than folders. Surface each regular
 * file as its own entry so the Files page can show what is actually in the
 * Steam game directory. */
static void
add_loose_files_from_dir (GPtrArray *mods, GHashTable *seen_paths,
                          const gchar *dir, const gchar *personal_prefixes,
                          const gchar *source_label,
                          const gchar *const *extensions,
                          gboolean skip_stock_dlls)
{
  if (dir == NULL || *dir == '\0')
    return;

  gchar *canonical = g_canonicalize_filename (dir, NULL);
  GDir *handle = g_dir_open (canonical, 0, NULL);

  if (handle == NULL)
    {
      g_free (canonical);
      return;
    }

  const gchar *name;

  while ((name = g_dir_read_name (handle)) != NULL)
    {
      if (name[0] == '.' || !file_matches_extension (name, extensions))
        continue;

      if (skip_stock_dlls && stock_game_dll (name))
        continue;

      gchar *path = g_build_filename (canonical, name, NULL);
      GStatBuf st;

      if (g_stat (path, &st) != 0 || !S_ISREG (st.st_mode))
        {
          g_free (path);
          continue;
        }

      if (g_hash_table_contains (seen_paths, path))
        {
          g_free (path);
          continue;
        }

      CnMod *mod = g_new0 (CnMod, 1);
      mod->folder_name = g_strdup (name);
      mod->path = path;
      mod->name = g_strdup (name);
      mod->author = g_strdup ("");
      mod->version = g_strdup ("");
      mod->nexus_url = g_strdup ("");
      mod->category = g_strdup (source_label != NULL ? source_label : "Game");
      mod->source = g_strdup (source_label != NULL ? source_label : "Game");
      mod->size = (gint64) st.st_size;
      mod->personal = name_has_prefix (name, personal_prefixes);
      g_hash_table_add (seen_paths, g_strdup (path));
      g_ptr_array_add (mods, mod);
    }

  g_dir_close (handle);
  g_free (canonical);
}

gchar *
cn_mods_default_dir (const gchar *steam_library, const gchar *game_path)
{
  const gchar *env = cn_env_override ("MODS_DIR");

  if (env != NULL && *env != '\0')
    return g_strdup (env);

  /* Prefer a NCPD library inside the detected Steam library. Keep using a
   * pre-rename cyber-nexus-mods folder when it already exists so owned mods
   * are not orphaned. */
  if (steam_library != NULL && *steam_library != '\0')
    {
      gchar *legacy = g_build_filename (steam_library, "cyber-nexus-mods",
                                        NULL);
      gchar *library = g_build_filename (steam_library, "ncpd-mods", NULL);

      if (!g_file_test (library, G_FILE_TEST_IS_DIR) &&
          g_file_test (legacy, G_FILE_TEST_IS_DIR))
        {
          g_free (library);
          return legacy;
        }

      g_free (legacy);
      g_mkdir_with_parents (library, 0755);
      return library;
    }

  if (game_path != NULL && *game_path != '\0')
    {
      gchar *legacy = g_build_filename (game_path, "cyber-nexus-mods", NULL);
      gchar *library = g_build_filename (game_path, "ncpd-mods", NULL);

      if (!g_file_test (library, G_FILE_TEST_IS_DIR) &&
          g_file_test (legacy, G_FILE_TEST_IS_DIR))
        {
          g_free (library);
          return legacy;
        }

      g_free (legacy);
      g_mkdir_with_parents (library, 0755);
      return library;
    }

  gchar *library = g_build_filename (g_get_user_data_dir (), "ncpd",
                                     "mods", NULL);
  gchar *legacy = g_build_filename (g_get_user_data_dir (), "cyber-nexus",
                                    "mods", NULL);

  if (!g_file_test (library, G_FILE_TEST_IS_DIR) &&
      g_file_test (legacy, G_FILE_TEST_IS_DIR))
    {
      g_free (library);
      return legacy;
    }

  g_free (legacy);
  g_mkdir_with_parents (library, 0755);
  return library;
}

static void
add_mods_from_dir (GPtrArray *mods, GHashTable *seen_paths,
                   const gchar *dir, const gchar *personal_prefixes,
                   const gchar *source_label, gboolean lenient)
{
  if (dir == NULL || *dir == '\0')
    return;

  gchar *canonical = g_canonicalize_filename (dir, NULL);

  if (!g_file_test (canonical, G_FILE_TEST_IS_DIR))
    {
      g_free (canonical);
      return;
    }

  GPtrArray *found = lenient
                       ? cn_mods_scan_lenient (canonical, personal_prefixes,
                                               source_label)
                       : cn_mods_scan (canonical, personal_prefixes);
  for (guint i = 0; i < found->len; i++)
    {
      CnMod *mod = g_ptr_array_index (found, i);
      if (mod->path == NULL || g_hash_table_contains (seen_paths, mod->path))
        continue;
      g_hash_table_add (seen_paths, g_strdup (mod->path));
      g_ptr_array_add (mods, mod);
      g_ptr_array_index (found, i) = NULL;
    }
  g_ptr_array_unref (found);
  g_free (canonical);
}

static gchar *
expand_tilde (const gchar *path)
{
  if (path == NULL || *path == '\0')
    return NULL;

  if (g_strcmp0 (path, "~") == 0)
    return g_strdup (g_get_home_dir ());

  if (g_str_has_prefix (path, "~/"))
    return g_build_filename (g_get_home_dir (), path + 2, NULL);

  return g_strdup (path);
}

/* Read Amethyst's per-game paths.json and scan its staging_path/mods folder. */
static void
add_amethyst_config (GPtrArray *mods, GHashTable *seen_paths,
                     const gchar *config_dir, const gchar *personal_prefixes)
{
  if (config_dir == NULL || *config_dir == '\0')
    return;

  gchar *paths_json = g_build_filename (config_dir, "games",
                                        "Cyberpunk 2077", "paths.json", NULL);

  if (g_file_test (paths_json, G_FILE_TEST_IS_REGULAR))
    {
      JsonParser *parser = json_parser_new ();
      GError *error = NULL;

      if (json_parser_load_from_file (parser, paths_json, &error))
        {
          JsonNode *root = json_parser_get_root (parser);
          JsonObject *object = root != NULL && JSON_NODE_HOLDS_OBJECT (root)
                                 ? json_node_get_object (root) : NULL;
          JsonNode *node = object != NULL
                             ? json_object_get_member (object, "staging_path")
                             : NULL;

          if (node != NULL && JSON_NODE_HOLDS_VALUE (node) &&
              json_node_get_value_type (node) == G_TYPE_STRING)
            {
              const gchar *staging = json_node_get_string (node);

              if (staging != NULL && *staging != '\0')
                {
                  gchar *expanded = expand_tilde (staging);
                  gchar *staging_mods = g_build_filename (expanded, "mods",
                                                          NULL);
                  g_info ("Amethyst paths.json: staging=%s", expanded);
                  add_mods_from_dir (mods, seen_paths, staging_mods,
                                     personal_prefixes, "Amethyst", TRUE);
                  g_free (staging_mods);
                  g_free (expanded);
                }
            }
        }
      else
        {
          g_debug ("Cannot parse Amethyst paths.json %s: %s", paths_json,
                   error != NULL ? error->message : "unknown error");
        }

      g_clear_error (&error);
      g_object_unref (parser);
    }

  g_free (paths_json);

  /* Legacy Profiles layout (still used by older Amethyst installs). */
  gchar *legacy = g_build_filename (config_dir, "Profiles",
                                    "Cyberpunk 2077", "mods", NULL);
  add_mods_from_dir (mods, seen_paths, legacy, personal_prefixes,
                     "Amethyst", TRUE);
  g_free (legacy);
}

static void
add_amethyst_override (GPtrArray *mods, GHashTable *seen_paths,
                       const gchar *override, const gchar *personal_prefixes)
{
  gchar *expanded = expand_tilde (override);

  if (expanded == NULL)
    return;

  g_info ("Amethyst scan override: %s", expanded);

  /* Treat the override as a per-game staging folder, staging root, or
   * Amethyst config directory; whichever exists is scanned. */
  const gchar *suffixes[] = {
    "mods",
    "Cyberpunk 2077/mods",
    "games/Cyberpunk 2077/mods",
    NULL
  };

  for (guint i = 0; suffixes[i] != NULL; i++)
    {
      gchar *candidate = g_build_filename (expanded, suffixes[i], NULL);
      add_mods_from_dir (mods, seen_paths, candidate, personal_prefixes,
                         "Amethyst", TRUE);
      g_free (candidate);
    }

  add_amethyst_config (mods, seen_paths, expanded, personal_prefixes);
  g_free (expanded);
}

GPtrArray *
cn_mods_scan_sources (const gchar *mods_dir,
                      const gchar *steam_library,
                      const gchar *game_path,
                      const gchar *amethyst_dir,
                      const gchar *personal_prefixes)
{
  (void) steam_library;
  GPtrArray *mods = g_ptr_array_new_with_free_func ((GDestroyNotify) cn_mod_free);
  GHashTable *seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  add_mods_from_dir (mods, seen, mods_dir, personal_prefixes, "NCPD", FALSE);

  /* Game install mod locations: REDmod/mods, CET Lua mods, RED4EXT plugins,
   * archive mod folders/loose archives, and tweak/audioware configs. */
  if (game_path != NULL)
    {
      static const gchar *const archive_exts[] = { ".archive", NULL };
      static const gchar *const tweak_exts[] = { ".yaml", ".yml", ".toml",
                                                  NULL };
      static const gchar *const script_exts[] = { ".reds", NULL };
      static const gchar *const plugin_exts[] = { ".asi", ".dll", NULL };
      static const gchar *const root_exts[] = { ".dll", NULL };
      static const gchar *const input_exts[] = { ".xml", ".reds", NULL };
      gchar *game_mods = g_build_filename (game_path, "mods", NULL);
      gchar *plugins = g_build_filename (game_path, "bin", "x64", "plugins",
                                         NULL);
      gchar *cet = g_build_filename (plugins, "cyber_engine_tweaks", "mods",
                                     NULL);
      gchar *red4ext = g_build_filename (game_path, "red4ext", "plugins",
                                         NULL);
      gchar *archive = g_build_filename (game_path, "archive", "pc", "mod",
                                         NULL);
      gchar *tweaks = g_build_filename (game_path, "r6", "tweaks", NULL);
      gchar *scripts = g_build_filename (game_path, "r6", "scripts", NULL);
      gchar *input = g_build_filename (game_path, "r6", "input", NULL);
      gchar *audioware = g_build_filename (game_path, "r6", "audioware", NULL);

      g_info ("Scanning Cyberpunk game directory: %s", game_path);
      add_mods_from_dir (mods, seen, game_mods, personal_prefixes,
                         "REDmod", TRUE);
      add_mods_from_dir (mods, seen, plugins, personal_prefixes, "Plugin",
                         TRUE);
      add_loose_files_from_dir (mods, seen, plugins, personal_prefixes,
                                "Plugin", plugin_exts, FALSE);
      add_mods_from_dir (mods, seen, cet, personal_prefixes, "CET", TRUE);
      add_mods_from_dir (mods, seen, red4ext, personal_prefixes, "RED4EXT",
                         TRUE);
      add_mods_from_dir (mods, seen, archive, personal_prefixes, "Archive",
                         TRUE);
      add_loose_files_from_dir (mods, seen, archive, personal_prefixes,
                                "Archive", archive_exts, FALSE);
      add_mods_from_dir (mods, seen, tweaks, personal_prefixes, "Tweak",
                         TRUE);
      add_loose_files_from_dir (mods, seen, tweaks, personal_prefixes,
                                "Tweak", tweak_exts, FALSE);
      add_mods_from_dir (mods, seen, scripts, personal_prefixes, "Script",
                         TRUE);
      add_loose_files_from_dir (mods, seen, scripts, personal_prefixes,
                                "Script", script_exts, FALSE);
      add_mods_from_dir (mods, seen, input, personal_prefixes, "Input", TRUE);
      add_loose_files_from_dir (mods, seen, input, personal_prefixes,
                                "Input", input_exts, FALSE);
      add_mods_from_dir (mods, seen, audioware, personal_prefixes,
                         "Audioware", TRUE);
      add_loose_files_from_dir (mods, seen, audioware, personal_prefixes,
                                "Audioware", tweak_exts, FALSE);
      add_loose_files_from_dir (mods, seen, game_path, personal_prefixes,
                                "Game DLL", root_exts, TRUE);

      g_free (game_mods);
      g_free (plugins);
      g_free (cet);
      g_free (red4ext);
      g_free (archive);
      g_free (tweaks);
      g_free (scripts);
      g_free (input);
      g_free (audioware);
    }

  if (amethyst_dir != NULL && *amethyst_dir != '\0')
    add_amethyst_override (mods, seen, amethyst_dir, personal_prefixes);
  else
    {
      const gchar *home = g_get_home_dir ();

      /* Amethyst's default Cyberpunk staging folder (see
       * Utils/config_paths.py: get_default_game_staging_root). */
      gchar *staging_mods = g_build_filename (home, "Games", "Amethyst",
                                              "Cyberpunk 2077", "mods", NULL);
      add_mods_from_dir (mods, seen, staging_mods, personal_prefixes,
                         "Amethyst", TRUE);
      g_free (staging_mods);

      /* Legacy/fresh Profiles root under ~/Games/Amethyst/Profiles. */
      gchar *profiles = g_build_filename (home, "Games", "Amethyst",
                                          "Profiles", "Cyberpunk 2077",
                                          "mods", NULL);
      add_mods_from_dir (mods, seen, profiles, personal_prefixes,
                         "Amethyst", TRUE);
      g_free (profiles);

      /* Amethyst config directory: paths.json + legacy Profiles folder. */
      gchar *config = g_build_filename (g_get_user_config_dir (),
                                        "AmethystModManager", NULL);
      add_amethyst_config (mods, seen, config, personal_prefixes);
      g_free (config);

      /* $MOD_MANAGER_PROFILES_DIR override used by Amethyst AppImage/nix. */
      const gchar *env_profiles = g_getenv ("MOD_MANAGER_PROFILES_DIR");

      if (env_profiles != NULL && *env_profiles != '\0')
        {
          gchar *expanded = expand_tilde (env_profiles);
          gchar *env_mods = g_build_filename (expanded, "Cyberpunk 2077",
                                              "mods", NULL);
          add_mods_from_dir (mods, seen, env_mods, personal_prefixes,
                             "Amethyst", TRUE);
          g_free (env_mods);
          g_free (expanded);
        }
    }

  g_hash_table_destroy (seen);
  g_ptr_array_sort (mods, mod_compare);
  g_info ("Total mods discovered across sources: %u", mods->len);
  return mods;
}
