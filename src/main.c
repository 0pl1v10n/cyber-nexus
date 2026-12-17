#include <gtk/gtk.h>
#include <stdio.h>

#include "config.h"

#include "cn-app.h"
#include "cn-archive.h"
#include "cn-deploy.h"
#include "cn-deps.h"
#include "cn-download.h"
#include "cn-install.h"
#include "cn-log.h"
#include "cn-mods.h"
#include "cn-nexus.h"
#include "cn-overlay.h"
#include "cn-pack.h"
#include "cn-provider.h"
#include "cn-selection.h"
#include "cn-settings.h"
#include "cn-steam.h"
#include "cn-updates.h"
#include "cn-util.h"

static const gchar *
personal_prefixes (void)
{
  const gchar *prefixes = cn_env_override ("LOCAL_PREFIXES");
  return prefixes != NULL ? prefixes : "Sky0_";
}

static CnSteamGame *
detect_game (void)
{
  return cn_steam_detect ();
}

static GPtrArray *
scan_mods_dir (CnSteamGame *game, gchar **mods_dir_out)
{
  gchar *mods_dir = cn_mods_default_dir (
    game != NULL ? game->library_path : NULL,
    game != NULL ? game->game_path : NULL);

  GPtrArray *mods = cn_mods_scan (mods_dir, personal_prefixes ());

  if (mods_dir_out != NULL)
    *mods_dir_out = mods_dir;
  else
    g_free (mods_dir);

  return mods;
}

static int
dump_detection (void)
{
  CnSteamGame *game = detect_game ();
  gchar *mods_dir = NULL;

  g_print ("Steam library  : %s\n",
           game != NULL && game->library_path != NULL
             ? game->library_path : "(not detected)");
  g_print ("Game install   : %s\n",
           game != NULL && game->game_path != NULL
             ? game->game_path : "(not detected)");
  g_print ("Installed build: %s\n",
           game != NULL && game->build_id != NULL
             ? game->build_id : "unknown");

  GPtrArray *mods = scan_mods_dir (game, &mods_dir);
  guint personal = 0;
  guint64 bytes = 0;

  for (guint i = 0; i < mods->len; i++)
    {
      CnMod *mod = g_ptr_array_index (mods, i);

      if (mod->personal)
        personal++;

      bytes += (guint64) mod->size;
    }

  g_print ("Mods directory : %s\n",
           mods_dir != NULL ? mods_dir : "(not found)");
  g_print ("Detected mods  : %u (%u personal, %" G_GUINT64_FORMAT " bytes)\n",
           mods->len, personal, bytes);

  gchar *pack_path = cn_pack_default_path ();
  GError *error = NULL;
  CnPack *pack = cn_pack_load_file (pack_path, &error);

  if (pack != NULL)
    {
      GPtrArray *issues = NULL;
      gboolean ok = cn_pack_validate (pack, &issues);

      g_print ("Pack manifest  : %s\n", pack_path);
      g_print ("Pack version   : %s (%u mods, %u groups, %u playstyles)\n",
               pack->pack_version, pack->mods->len, pack->groups->len,
               pack->playstyles->len);
      g_print ("Pack validation: %s (%u issues)\n",
               ok ? "ok" : "failed",
               issues != NULL ? issues->len : 0);

      for (guint i = 0; issues != NULL && i < issues->len; i++)
        g_print ("  %s\n", (const gchar *) g_ptr_array_index (issues, i));

      if (issues != NULL)
        g_ptr_array_unref (issues);

      cn_pack_free (pack);
    }
  else
    {
      g_print ("Pack manifest  : %s (not loaded: %s)\n", pack_path,
               error != NULL ? error->message : "unknown error");
      g_clear_error (&error);
    }

  g_free (pack_path);

  g_print ("Personal overlay (%s):\n", personal_prefixes ());

  for (guint i = 0; i < mods->len; i++)
    {
      CnMod *mod = g_ptr_array_index (mods, i);

      if (!mod->personal)
        continue;

      g_print ("  %-46s v%-6s %" G_GINT64_FORMAT " bytes  [%s]\n",
               mod->name != NULL ? mod->name : mod->folder_name,
               mod->version, mod->size,
               mod->mod_id > 0 ? "nexus-metadata" : "local");
    }

  cn_mods_free (mods);
  g_free (mods_dir);
  cn_steam_game_free (game);

  return 0;
}

static const gchar *
option_value (int argc, char **argv, const gchar *option)
{
  for (int i = 1; i + 1 < argc; i++)
    {
      if (g_strcmp0 (argv[i], option) == 0)
        return argv[i + 1];
    }

  return NULL;
}

/* Load a pack and merge the user's local overlay unless explicitly disabled. */
static gboolean has_flag (int argc, char **argv, const gchar *flag);

static CnPack *
load_effective_pack (int argc, char **argv, gchar **path_out)
{
  const gchar *explicit_path = option_value (argc, argv, "--pack");
  gchar *path = explicit_path != NULL ? g_strdup (explicit_path)
                                      : cn_pack_default_path ();
  GError *error = NULL;
  CnPack *pack = cn_pack_load_file (path, &error);

  if (pack == NULL)
    {
      g_printerr ("error: cannot load %s: %s\n", path,
                  error != NULL ? error->message : "unknown error");
      g_clear_error (&error);
      g_free (path);
      return NULL;
    }

  if (!has_flag (argc, argv, "--no-overlay"))
    {
      gchar *overlay_path = cn_overlay_default_path ();
      CnPack *overlay = cn_pack_load_file (overlay_path, NULL);

      if (overlay != NULL)
        {
          cn_pack_merge (pack, overlay);
          cn_pack_free (overlay);
        }

      g_free (overlay_path);
    }

  if (path_out != NULL)
    *path_out = path;
  else
    g_free (path);

  return pack;
}

static gboolean
has_flag (int argc, char **argv, const gchar *flag)
{
  for (int i = 1; i < argc; i++)
    {
      if (g_strcmp0 (argv[i], flag) == 0)
        return TRUE;
    }

  return FALSE;
}

static int
generate_overlay (int argc, char **argv)
{
  CnSteamGame *game = detect_game ();
  GPtrArray *mods = scan_mods_dir (game, NULL);
  guint personal = 0;
  guint64 bytes = 0;

  for (guint i = 0; i < mods->len; i++)
    {
      CnMod *mod = g_ptr_array_index (mods, i);

      if (mod->personal)
        {
          personal++;
          bytes += (guint64) mod->size;
        }
    }

  gchar *path = cn_overlay_default_path ();
  const gchar *explicit_path = option_value (argc, argv, "--overlay");

  if (explicit_path != NULL && *explicit_path != '\0' &&
      *explicit_path != '-')
    {
      g_free (path);
      path = g_strdup (explicit_path);
    }

  gboolean hash = !has_flag (argc, argv, "--no-hash");
  GError *error = NULL;

  g_print ("Personal mods: %u (%" G_GUINT64_FORMAT " bytes)\n", personal,
           bytes);
  g_print ("Overlay      : %s\n", path);
  g_print ("Hashing      : %s\n", hash ? "yes" : "no (--no-hash)");

  if (personal == 0)
    g_printerr ("warning: no personal mods found; the overlay will be empty\n");

  gboolean ok = cn_overlay_write (path, mods, hash, &error);

  if (!ok)
    {
      g_printerr ("error: %s\n",
                  error != NULL ? error->message : "cannot write overlay");
      g_clear_error (&error);
    }
  else
    {
      g_print ("Wrote %s\n", path);
    }

  g_free (path);
  cn_mods_free (mods);
  cn_steam_game_free (game);

  return ok ? 0 : 1;
}

static int
validate_pack (int argc, char **argv)
{
  const gchar *explicit_path = option_value (argc, argv, "--validate-pack");
  gchar *path = NULL;

  if (explicit_path != NULL && *explicit_path != '\0' &&
      *explicit_path != '-')
    path = g_strdup (explicit_path);
  else
    path = cn_pack_default_path ();

  GError *error = NULL;
  CnPack *pack = cn_pack_load_file (path, &error);

  if (pack == NULL)
    {
      g_printerr ("error: cannot load %s: %s\n", path,
                  error != NULL ? error->message : "unknown error");
      g_clear_error (&error);
      g_free (path);
      return 1;
    }

  GPtrArray *issues = NULL;
  gboolean ok = cn_pack_validate (pack, &issues);

  g_print ("Pack       : %s\n", path);
  g_print ("Version    : %s\n", pack->pack_version);
  g_print ("Mods       : %u across %u groups\n", pack->mods->len,
           pack->groups->len);
  g_print ("Playstyles : %u\n", pack->playstyles->len);
  g_print ("Validation : %s\n", ok ? "ok" : "failed");

  for (guint i = 0; issues != NULL && i < issues->len; i++)
    g_print ("  %s\n", (const gchar *) g_ptr_array_index (issues, i));

  if (issues != NULL)
    g_ptr_array_unref (issues);

  cn_pack_free (pack);
  g_free (path);

  return ok ? 0 : 1;
}

static int
resolve_playstyle (int argc, char **argv)
{
  const gchar *style_id = option_value (argc, argv, "--resolve");

  if (style_id == NULL)
    {
      g_printerr ("usage: ncpd --resolve <playstyle-id> "
                  "[--pack <file>]\n");
      return 2;
    }

  const gchar *explicit_path = option_value (argc, argv, "--pack");
  gchar *path = explicit_path != NULL ? g_strdup (explicit_path)
                                      : cn_pack_default_path ();
  GError *error = NULL;
  CnPack *pack = cn_pack_load_file (path, &error);

  if (pack == NULL)
    {
      g_printerr ("error: cannot load %s: %s\n", path,
                  error != NULL ? error->message : "unknown error");
      g_clear_error (&error);
      g_free (path);
      return 1;
    }

  CnPackPlaystyle *style = NULL;

  for (guint i = 0; i < pack->playstyles->len; i++)
    {
      CnPackPlaystyle *candidate = g_ptr_array_index (pack->playstyles, i);

      if (g_strcmp0 (candidate->id, style_id) == 0)
        {
          style = candidate;
          break;
        }
    }

  if (style == NULL)
    {
      g_printerr ("error: unknown playstyle '%s' (available: ", style_id);

      for (guint i = 0; i < pack->playstyles->len; i++)
        {
          CnPackPlaystyle *candidate = g_ptr_array_index (pack->playstyles, i);
          g_printerr ("%s%s", i > 0 ? ", " : "", candidate->id);
        }

      g_printerr (")\n");
      cn_pack_free (pack);
      g_free (path);
      return 1;
    }

  GPtrArray *missing = NULL;
  GPtrArray *enabled = cn_deps_resolve (pack, style->enabled_groups,
                                        style->enabled_mods, &missing);

  g_print ("Playstyle: %s (%s)\n", style->name, style->id);
  g_print ("Enabled  : %u mods\n", enabled->len);

  for (guint i = 0; i < enabled->len; i++)
    {
      const gchar *key = g_ptr_array_index (enabled, i);
      CnPackMod *mod = cn_pack_find_mod (pack, key);

      g_print ("  %-24s %-8s %s\n", key,
               mod != NULL ? cn_role_to_string (mod->role) : "?",
               mod != NULL ? mod->name : "(unknown)");
    }

  if (missing != NULL)
    {
      for (guint i = 0; i < missing->len; i++)
        g_print ("  missing required dependency: %s\n",
                 (const gchar *) g_ptr_array_index (missing, i));

      g_ptr_array_unref (missing);
    }

  g_ptr_array_unref (enabled);
  cn_pack_free (pack);
  g_free (path);

  return 0;
}

static CnSelection *
selection_for_command (int argc, char **argv, CnPack *pack)
{
  const gchar *style = option_value (argc, argv, "--playstyle");

  if (style != NULL)
    return cn_selection_for_playstyle (pack, style);

  const gchar *explicit_sel = option_value (argc, argv, "--selection");
  gchar *default_path = cn_selection_default_path ();
  CnSelection *selection = cn_selection_load (
    explicit_sel != NULL ? explicit_sel : default_path);

  if (selection == NULL && explicit_sel == NULL)
    {
      gchar *legacy = cn_selection_legacy_path ();

      selection = cn_selection_load (legacy);
      g_free (legacy);
    }

  g_free (default_path);

  if (selection == NULL && pack != NULL && pack->playstyles->len > 0)
    selection = cn_selection_for_playstyle (
      pack, g_ptr_array_index (pack->playstyles, 0));

  return selection;
}

static int
deploy_command (int argc, char **argv)
{
  CnSteamGame *game = detect_game ();

  if (game == NULL || game->game_path == NULL)
    {
      g_printerr ("error: Cyberpunk 2077 was not detected\n");
      cn_steam_game_free (game);
      return 1;
    }

  gchar *pack_path = NULL;
  CnPack *pack = load_effective_pack (argc, argv, &pack_path);

  if (pack == NULL)
    {
      cn_steam_game_free (game);
      return 1;
    }

  CnSelection *selection = selection_for_command (argc, argv, pack);

  if (selection == NULL)
    {
      g_printerr ("error: no selection available\n");
      cn_pack_free (pack);
      g_free (pack_path);
      cn_steam_game_free (game);
      return 1;
    }

  GPtrArray *missing = NULL;
  GPtrArray *reenabled = NULL;
  GPtrArray *enabled = cn_deps_resolve_full (
    pack, selection->groups, selection->enabled_mods,
    selection->disabled_mods, &missing, &reenabled);

  const gchar *mods_override = option_value (argc, argv, "--mods-dir");
  gchar *mods_dir = mods_override != NULL
                      ? g_strdup (mods_override)
                      : cn_mods_default_dir (game->library_path,
                                             game->game_path);
  GPtrArray *mods = cn_mods_scan (mods_dir, personal_prefixes ());

  GPtrArray *missing_folders = NULL;
  GPtrArray *conflicts = NULL;
  GError *error = NULL;
  CnDeployment *plan = cn_install_plan (pack, enabled, mods,
                                        &missing_folders, &conflicts, &error);

  g_print ("Pack       : %s (%s)\n", pack_path, pack->pack_version);
  g_print ("Playstyle  : %s\n", selection->playstyle_id);
  g_print ("Enabled    : %u mods\n", enabled->len);
  g_print ("Mods dir   : %s\n", mods_dir != NULL ? mods_dir : "(none)");

  for (guint i = 0; reenabled != NULL && i < reenabled->len; i++)
    g_print ("  re-enabled required dependency: %s\n",
             (const gchar *) g_ptr_array_index (reenabled, i));

  for (guint i = 0; missing != NULL && i < missing->len; i++)
    g_print ("  missing from manifest: %s\n",
             (const gchar *) g_ptr_array_index (missing, i));

  for (guint i = 0; missing_folders != NULL && i < missing_folders->len; i++)
    g_print ("  no folder on disk    : %s\n",
             (const gchar *) g_ptr_array_index (missing_folders, i));

  for (guint i = 0; conflicts != NULL && i < conflicts->len; i++)
    g_print ("  conflict             : %s\n",
             (const gchar *) g_ptr_array_index (conflicts, i));

  int status = 1;

  if (plan == NULL)
    {
      g_printerr ("error: %s\n",
                  error != NULL ? error->message : "cannot build deployment");
      g_clear_error (&error);
    }
  else if (has_flag (argc, argv, "--dry-run"))
    {
      g_print ("Plan       : %u files (dry run)\n", plan->files->len);

      for (guint i = 0; i < plan->files->len; i++)
        {
          CnDeployFile *file = g_ptr_array_index (plan->files, i);
          g_print ("  %s\n", file->relative);
        }

      status = 0;
    }
  else
    {
      gchar *journal_path = cn_deploy_journal_path (game->game_path);

      g_print ("Plan       : %u files\n", plan->files->len);
      g_print ("Journal    : %s\n", journal_path);
      g_free (journal_path);

      if (cn_deployment_apply (plan, game->game_path, &error))
        {
          g_print ("Deployed   : ok\n");
          status = 0;
        }
      else
        {
          g_printerr ("error: %s\n",
                      error != NULL ? error->message : "deployment failed");
          g_clear_error (&error);
        }
    }

  if (plan != NULL)
    cn_deployment_free (plan);

  g_ptr_array_unref (missing_folders);
  g_ptr_array_unref (conflicts);
  g_ptr_array_unref (enabled);
  cn_selection_free (selection);
  cn_mods_free (mods);
  g_free (mods_dir);
  cn_pack_free (pack);
  g_free (pack_path);
  cn_steam_game_free (game);

  return status;
}

static int
switch_command (int argc, char **argv)
{
  const gchar *playstyle = option_value (argc, argv, "--switch");

  if (playstyle == NULL || *playstyle == '\0')
    {
      g_printerr ("usage: ncpd --switch <playstyle-id>\n");
      return 2;
    }

  CnSteamGame *game = detect_game ();

  if (game == NULL || game->game_path == NULL)
    {
      g_printerr ("error: Cyberpunk 2077 was not detected\n");
      cn_steam_game_free (game);
      return 1;
    }

  gchar *pack_path = NULL;
  CnPack *pack = load_effective_pack (argc, argv, &pack_path);

  if (pack == NULL)
    {
      cn_steam_game_free (game);
      return 1;
    }

  CnSelection *selection = cn_selection_for_playstyle (pack, playstyle);

  if (selection == NULL)
    {
      g_printerr ("error: unknown playstyle '%s'\n", playstyle);
      cn_pack_free (pack);
      g_free (pack_path);
      cn_steam_game_free (game);
      return 1;
    }

  GPtrArray *enabled = cn_deps_resolve_full (pack, selection->groups,
                                             selection->enabled_mods,
                                             selection->disabled_mods,
                                             NULL, NULL);
  const gchar *mods_override = option_value (argc, argv, "--mods-dir");
  gchar *mods_dir = mods_override != NULL
                      ? g_strdup (mods_override)
                      : cn_mods_default_dir (game->library_path,
                                             game->game_path);
  GPtrArray *mods = cn_mods_scan (mods_dir, personal_prefixes ());
  GPtrArray *missing_folders = NULL;
  GPtrArray *conflicts = NULL;
  GError *error = NULL;
  CnDeployment *plan = cn_install_plan (pack, enabled, mods,
                                        &missing_folders, &conflicts, &error);
  int status = 1;

  if (plan == NULL)
    {
      g_printerr ("error: %s\n",
                  error != NULL ? error->message : "cannot build deployment");
      g_clear_error (&error);
    }
  else if ((missing_folders != NULL && missing_folders->len > 0) ||
           (conflicts != NULL && conflicts->len > 0))
    {
      g_printerr ("error: the target profile cannot be applied cleanly\n");

      for (guint i = 0; missing_folders != NULL && i < missing_folders->len; i++)
        g_printerr ("  missing folder: %s\n",
                    (const gchar *) g_ptr_array_index (missing_folders, i));

      for (guint i = 0; conflicts != NULL && i < conflicts->len; i++)
        g_printerr ("  conflict      : %s\n",
                    (const gchar *) g_ptr_array_index (conflicts, i));
    }
  else
    {
      g_print ("Switching to : %s\n", selection->playstyle_id);
      g_print ("Plan         : %u files\n", plan->files->len);

      gchar *journal = cn_deploy_journal_path (game->game_path);
      gboolean deployed = journal != NULL &&
                          g_file_test (journal, G_FILE_TEST_IS_REGULAR);
      g_free (journal);

      gboolean ok = deployed
                      ? cn_deployment_undeploy (game->game_path, &error)
                      : TRUE;

      if (!ok)
        {
          g_printerr ("error: cannot remove the current deployment: %s\n",
                      error != NULL ? error->message : "undeploy failed");
          g_clear_error (&error);
        }
      else if (!cn_deployment_apply (plan, game->game_path, &error))
        {
          g_printerr ("error: %s\n",
                      error != NULL ? error->message : "deployment failed");
          g_clear_error (&error);
        }
      else
        {
          gchar *selection_path = cn_selection_default_path ();
          const gchar *explicit_sel = option_value (argc, argv, "--selection");

          if (cn_selection_save (selection,
                                 explicit_sel != NULL ? explicit_sel
                                                      : selection_path,
                                 NULL))
            g_print ("Selection    : saved to %s\n",
                     explicit_sel != NULL ? explicit_sel : selection_path);

          g_free (selection_path);
          g_print ("Switched     : clean-state deployment applied\n");
          status = 0;
        }
    }

  cn_deployment_free (plan);
  g_ptr_array_unref (missing_folders);
  g_ptr_array_unref (conflicts);
  g_ptr_array_unref (enabled);
  cn_selection_free (selection);
  cn_mods_free (mods);
  g_free (mods_dir);
  cn_pack_free (pack);
  g_free (pack_path);
  cn_steam_game_free (game);

  return status;
}

static int
verify_command (int argc, char **argv)
{
  (void) argc;
  (void) argv;

  CnSteamGame *game = detect_game ();

  if (game == NULL || game->game_path == NULL)
    {
      g_printerr ("error: Cyberpunk 2077 was not detected\n");
      cn_steam_game_free (game);
      return 1;
    }

  GPtrArray *failures = NULL;
  GError *error = NULL;
  gboolean ok = cn_deployment_verify (game->game_path, &failures, &error);

  if (error != NULL)
    {
      g_printerr ("error: %s\n", error->message);
      g_clear_error (&error);
      cn_steam_game_free (game);
      return 1;
    }

  g_print ("Deployment : %s\n", ok ? "verified" : "has problems");

  for (guint i = 0; failures != NULL && i < failures->len; i++)
    g_print ("  %s\n", (const gchar *) g_ptr_array_index (failures, i));

  g_ptr_array_unref (failures);
  cn_steam_game_free (game);

  return ok ? 0 : 1;
}

static int
undeploy_command (int argc, char **argv)
{
  (void) argc;
  (void) argv;

  CnSteamGame *game = detect_game ();

  if (game == NULL || game->game_path == NULL)
    {
      g_printerr ("error: Cyberpunk 2077 was not detected\n");
      cn_steam_game_free (game);
      return 1;
    }

  GError *error = NULL;
  gboolean ok = cn_deployment_undeploy (game->game_path, &error);

  if (!ok)
    {
      g_printerr ("error: %s\n",
                  error != NULL ? error->message : "undeploy failed");
      g_clear_error (&error);
    }
  else
    {
      g_print ("Undeployed : all journalled files removed\n");
    }

  cn_steam_game_free (game);
  return ok ? 0 : 1;
}

static int
updates_command (int argc, char **argv)
{
  CnSteamGame *game = detect_game ();
  gchar *pack_path = NULL;
  CnPack *pack = load_effective_pack (argc, argv, &pack_path);
  GError *error = NULL;
  gchar *published = cn_updates_fetch_published_build (&error);

  if (published == NULL)
    {
      g_printerr ("error: %s\n",
                  error != NULL ? error->message : "update check failed");
      g_clear_error (&error);
      cn_pack_free (pack);
      g_free (pack_path);
      cn_steam_game_free (game);
      return 1;
    }

  const gchar *installed = game != NULL ? game->build_id : NULL;
  gboolean tested = FALSE;

  if (pack != NULL && installed != NULL)
    {
      for (guint i = 0; i < pack->builds->len; i++)
        {
          CnPackBuild *build = g_ptr_array_index (pack->builds, i);

          if (g_strcmp0 (build->build_id, installed) == 0)
            tested = g_strcmp0 (build->status, "tested") == 0;
        }
    }

  gchar *summary = cn_updates_summary (installed, published, tested);

  g_print ("Installed build : %s\n",
           installed != NULL ? installed : "unknown");
  g_print ("Public build    : %s\n", published);
  g_print ("Pack            : %s\n", pack_path);
  g_print ("Status          : %s\n", summary);

  g_free (summary);
  g_free (published);
  cn_pack_free (pack);
  g_free (pack_path);
  cn_steam_game_free (game);

  return 0;
}

static int
update_pack_command (int argc, char **argv)
{
  const gchar *url = option_value (argc, argv, "--url");
  CnSettings *settings = NULL;

  if (url == NULL || *url == '\0')
    {
      settings = cn_settings_load ();
      url = settings->pack_source_url;
    }

  if (url == NULL || *url == '\0')
    {
      g_printerr ("error: pass --url or set a pack source URL in Settings\n");
      cn_settings_free (settings);
      return 1;
    }

  gchar *pack_path = NULL;
  CnPack *pack = load_effective_pack (argc, argv, &pack_path);
  const gchar *local_version = pack != NULL ? pack->pack_version : NULL;
  GError *error = NULL;
  CnPackUpdate *update = cn_updates_fetch_pack (url, local_version, &error);

  if (update == NULL)
    {
      g_printerr ("error: %s\n",
                  error != NULL ? error->message : "pack update check failed");
      g_clear_error (&error);
      cn_pack_free (pack);
      g_free (pack_path);
      cn_settings_free (settings);
      return 1;
    }

  g_print ("Local pack  : %s\n",
           local_version != NULL ? local_version : "unknown");
  g_print ("Remote pack : %s\n", update->remote_version);

  gboolean force = has_flag (argc, argv, "--force");

  if (!update->newer && !force)
    {
      g_print ("Status      : already current\n");
      cn_pack_update_free (update);
      cn_pack_free (pack);
      g_free (pack_path);
      cn_settings_free (settings);
      return 0;
    }

  gchar *dest = g_strdup (option_value (argc, argv, "--dest"));

  if (dest == NULL)
    dest = g_build_filename (g_get_user_data_dir (), "ncpd",
                             "pack.json", NULL);

  gchar *parent = g_path_get_dirname (dest);
  int status = 1;

  if (g_mkdir_with_parents (parent, 0755) != 0)
    {
      g_printerr ("error: cannot create '%s'\n", parent);
    }
  else if (!g_file_set_contents (dest, update->manifest, -1, &error))
    {
      g_printerr ("error: cannot write %s: %s\n", dest,
                  error != NULL ? error->message : "unknown error");
      g_clear_error (&error);
    }
  else
    {
      g_print ("Installed   : %s\n", dest);
      status = 0;
    }

  g_free (parent);
  g_free (dest);
  cn_pack_update_free (update);
  cn_pack_free (pack);
  g_free (pack_path);
  cn_settings_free (settings);

  return status;
}

static void
download_progress (guint64 received, guint64 total, gpointer user_data)
{
  (void) user_data;

  if (total > 0)
    g_print ("\r%" G_GUINT64_FORMAT "/%" G_GUINT64_FORMAT " bytes (%.0f%%)",
             received, total, 100.0 * (gdouble) received / (gdouble) total);
  else
    g_print ("\r%" G_GUINT64_FORMAT " bytes", received);

  fflush (stdout);
}

static int
download_command (int argc, char **argv)
{
  const gchar *url = option_value (argc, argv, "--download");
  const gchar *dest = option_value (argc, argv, "--dest");

  if (url == NULL || dest == NULL)
    {
      g_printerr ("usage: ncpd --download <url> --dest <file>\n");
      return 2;
    }

  GError *error = NULL;
  gboolean ok = cn_download_file (url, dest, NULL, download_progress, NULL,
                                  &error);

  g_print ("\n");

  if (!ok)
    {
      g_printerr ("error: %s\n",
                  error != NULL ? error->message : "download failed");
      g_clear_error (&error);
      return 1;
    }

  g_print ("Downloaded %s -> %s\n", url, dest);
  return 0;
}

static gchar *
nexus_client_id (int argc, char **argv)
{
  const gchar *explicit_id = option_value (argc, argv, "--client-id");

  if (explicit_id != NULL)
    return g_strdup (explicit_id);

  CnSettings *settings = cn_settings_load ();
  gchar *client_id = g_strdup (settings->client_id);
  cn_settings_free (settings);
  return client_id;
}

static int
oauth_url_command (int argc, char **argv)
{
  gchar *client_id = nexus_client_id (argc, argv);
  GError *error = NULL;
  gchar *url = cn_nexus_begin_oauth (client_id, &error);

  g_free (client_id);

  if (url == NULL)
    {
      g_printerr ("error: %s\n",
                  error != NULL ? error->message : "cannot start OAuth");
      g_clear_error (&error);
      return 1;
    }

  g_print ("%s\n", url);

  if (has_flag (argc, argv, "--open"))
    g_app_info_launch_default_for_uri (url, NULL, NULL);

  g_free (url);
  return 0;
}

static int
oauth_callback_command (int argc, char **argv)
{
  const gchar *url = option_value (argc, argv, "--oauth-callback");

  if (url == NULL)
    {
      g_printerr ("usage: ncpd --oauth-callback <nxm-url>\n");
      return 2;
    }

  GError *error = NULL;
  CnNexusUser *user = cn_nexus_finish_oauth (url, &error);

  if (user == NULL)
    {
      g_printerr ("error: %s\n",
                  error != NULL ? error->message : "OAuth failed");
      g_clear_error (&error);
      return 1;
    }

  g_print ("Signed in as %s%s\n", user->name,
           user->premium ? " (Premium)" : " (free account)");
  cn_nexus_user_free (user);
  return 0;
}

static int
whoami_command (int argc, char **argv)
{
  const gchar *api_key = option_value (argc, argv, "--api-key");
  GError *error = NULL;
  CnNexusUser *user = cn_nexus_validate (api_key, &error);

  if (user == NULL)
    {
      g_printerr ("error: %s\n",
                  error != NULL ? error->message : "validation failed");
      g_clear_error (&error);
      return 1;
    }

  g_print ("User    : %s\n", user->name);
  g_print ("User id : %s\n",
           user->user_id != NULL ? user->user_id : "unknown");
  g_print ("Premium : %s\n", user->premium ? "yes" : "no");
  cn_nexus_user_free (user);
  return 0;
}

static int
providers_command (int argc, char **argv)
{
  (void) argc;
  (void) argv;

  CnSteamGame *game = detect_game ();
  gchar *mods_dir = cn_mods_default_dir (game != NULL ? game->library_path
                                                      : NULL,
                                         game != NULL ? game->game_path : NULL);
  GPtrArray *mods = mods_dir != NULL
                      ? cn_mods_scan (mods_dir, personal_prefixes ())
                      : g_ptr_array_new ();
  GPtrArray *providers = cn_provider_list ();

  for (guint i = 0; i < providers->len; i++)
    {
      CnProvider *provider = g_ptr_array_index (providers, i);
      gboolean installed = cn_provider_installed (provider, mods);
      gchar *compat = cn_provider_compat_text (
        provider, game != NULL ? game->build_id : NULL);

      g_print ("%s (%s)\n", provider->name, provider->id);
      g_print ("  Installed : %s\n", installed ? "yes" : "no");
      g_print ("  Connect   : %s\n",
               provider->connect_uri != NULL ? provider->connect_uri
                                             : "(no deep link; in-game co-op)");
      g_print ("  Servers   : %s\n",
               provider->server_api != NULL ? provider->server_api
                                            : "(no public server API)");
      g_print ("  Notes     : %s\n", compat);
      g_print ("\n");

      g_free (compat);
    }

  cn_providers_free (providers);
  cn_mods_free (mods);
  g_free (mods_dir);
  cn_steam_game_free (game);
  return 0;
}

static int
connect_command (int argc, char **argv)
{
  const gchar *id = option_value (argc, argv, "--connect");

  if (id == NULL || *id == '\0')
    {
      g_printerr ("usage: ncpd --connect <provider> [--server <id>]\n");
      return 2;
    }

  CnProvider *provider = cn_provider_find (id);

  if (provider == NULL)
    {
      g_printerr ("error: unknown provider '%s'\n", id);
      return 1;
    }

  const gchar *server = option_value (argc, argv, "--server");
  gchar *uri = cn_provider_connect_uri (provider, server);

  if (uri == NULL)
    {
      g_print ("%s has no deep link. Launch it from inside the game.\n",
               provider->name);
      cn_provider_free (provider);
      return 0;
    }

  g_print ("%s\n", uri);

  if (has_flag (argc, argv, "--open"))
    {
      GError *error = NULL;

      if (!g_app_info_launch_default_for_uri (uri, NULL, &error))
        {
          g_printerr ("error: cannot open %s: %s\n", uri,
                      error != NULL ? error->message : "unknown error");
          g_clear_error (&error);
          g_free (uri);
          cn_provider_free (provider);
          return 1;
        }
    }

  g_free (uri);
  cn_provider_free (provider);
  return 0;
}

static int
install_archive_command (int argc, char **argv)
{
  const gchar *archive = option_value (argc, argv, "--install-archive");

  if (archive == NULL || *archive == '\0')
    {
      g_printerr ("usage: ncpd --install-archive <file> "
                  "[--name <folder>] [--mod-id N] [--file-id N] "
                  "[--version V] [--author A] [--mods-dir DIR]\n");
      return 2;
    }

  CnSteamGame *game = detect_game ();
  const gchar *explicit_mods = option_value (argc, argv, "--mods-dir");
  gchar *mods_dir = explicit_mods != NULL ? g_strdup (explicit_mods)
                    : cn_mods_default_dir (game != NULL ? game->library_path
                                                        : NULL,
                                           game != NULL ? game->game_path
                                                        : NULL);
  gchar *derived_name = NULL;
  const gchar *name = option_value (argc, argv, "--name");

  if (name == NULL || *name == '\0')
    {
      derived_name = g_path_get_basename (archive);
      gchar *dot = strrchr (derived_name, '.');

      if (dot != NULL && dot != derived_name)
        *dot = '\0';

      name = derived_name;
    }

  const gchar *mod_id = option_value (argc, argv, "--mod-id");
  const gchar *file_id = option_value (argc, argv, "--file-id");
  CnArchiveIdentity identity = {
    .mod_id = mod_id != NULL ? g_ascii_strtoll (mod_id, NULL, 10) : 0,
    .file_id = file_id != NULL ? g_ascii_strtoll (file_id, NULL, 10) : 0,
    .name = name,
    .nexus_name = name,
    .version = option_value (argc, argv, "--version"),
    .author = option_value (argc, argv, "--author"),
  };

  GError *error = NULL;
  gchar *installed = NULL;
  gboolean ok = cn_archive_install (archive, mods_dir, &identity, &installed,
                                    &error);

  if (!ok)
    g_printerr ("error: %s\n",
                error != NULL ? error->message : "install failed");
  else
    g_print ("Installed %s -> %s\n", archive, installed);

  g_clear_error (&error);
  g_free (installed);
  g_free (derived_name);
  g_free (mods_dir);
  cn_steam_game_free (game);

  return ok ? 0 : 1;
}

static gboolean
parse_global_options (int *argc, char ***argv, gchar **log_file,
                      gboolean *verbose, gboolean *version)
{
  gint out = 1;

  for (gint i = 1; i < *argc; i++)
    {
      const gchar *arg = (*argv)[i];

      if (g_strcmp0 (arg, "--verbose") == 0 || g_strcmp0 (arg, "-v") == 0)
        {
          *verbose = TRUE;
          continue;
        }

      if (g_strcmp0 (arg, "--version") == 0 || g_strcmp0 (arg, "-V") == 0)
        {
          *version = TRUE;
          continue;
        }

      if (g_strcmp0 (arg, "--log-file") == 0)
        {
          if (i + 1 >= *argc)
            {
              g_printerr ("error: --log-file needs a path\n");
              return FALSE;
            }

          g_free (*log_file);
          *log_file = g_strdup ((*argv)[++i]);
          continue;
        }

      (*argv)[out++] = (*argv)[i];
    }

  (*argv)[out] = NULL;
  *argc = out;
  return TRUE;
}

static void
print_usage (const gchar *program)
{
  g_print ("Usage: %s [command]\n\n", program);
  g_print ("  (no command)            Open the GUI\n");
  g_print ("  --dump                  Print Steam/game/mods/pack status\n");
  g_print ("  --validate-pack [file]  Validate a pack manifest\n");
  g_print ("  --overlay [file]        Write local-pack.json from personal "
           "mods\n");
  g_print ("  --resolve <playstyle>   Show the enabled mod closure\n");
  g_print ("  --deploy                Deploy the selected pack mods\n");
  g_print ("  --switch <playstyle>    Clean-state switch to another playstyle\n");
  g_print ("  --verify                Verify every deployed file\n");
  g_print ("  --undeploy              Remove all journalled files\n");
  g_print ("  --check-updates         Compare installed and public game builds\n");
  g_print ("  --update-pack [--url U] [--dest F] [--force]\n");
  g_print ("                          Fetch and install a newer pack manifest\n\n");
  g_print ("Multiplayer:\n");
  g_print ("  --providers             List OPEN//77, NightCoop and CyberMP status\n");
  g_print ("  --connect <id> [--server S] [--open]\n");
  g_print ("                          Print or open a provider connect link\n\n");
  g_print ("Nexus:\n");
  g_print ("  --oauth-url             Print the OAuth URL (--client-id, --open)\n");
  g_print ("  --oauth-callback <url>  Complete sign-in from an nxm callback\n");
  g_print ("  --whoami [--api-key K]  Validate the stored token or API key\n\n");
  g_print ("Downloads:\n");
  g_print ("  --download <url> --dest <file>\n");
  g_print ("                          Download with resume support\n\n");
  g_print ("Archives:\n");
  g_print ("  --install-archive <file> [--name N] [--mod-id I] "
           "[--file-id I]\n");
  g_print ("                          Extract and install an archive safely\n\n");
  g_print ("Options:\n");
  g_print ("  --no-hash               Skip SHA-256 hashing when writing "
           "the overlay\n");
  g_print ("  --pack <file>           Manifest for --resolve/--deploy\n");
  g_print ("  --playstyle <id>        Playstyle for --deploy\n");
  g_print ("  --selection <file>      Selection file for --deploy\n");
  g_print ("  --mods-dir <dir>        Override the scanned mods folder\n");
  g_print ("  --no-overlay            Do not merge local-pack.json\n");
  g_print ("  --dry-run               List deployment files without writing\n\n");
  g_print ("Diagnostics:\n");
  g_print ("  --version               Print the installed version\n");
  g_print ("  --verbose               Include debug messages in the log\n");
  g_print ("  --log-file <path>       Override the log file location\n");
  g_print ("  (GUI) Updates → Open log file\n\n");
  g_print ("Environment:\n");
  g_print ("  NCPD_MODS_DIR, NCPD_LOCAL_PREFIXES,\n");
  g_print ("  NCPD_PACK_FILE, STEAM_ROOT,\n");
  g_print ("  NCPD_LOG_FILE, NCPD_NO_UPDATE_CHECK\n");
}

int
main (int argc, char **argv)
{
  gchar *log_file = NULL;
  gboolean verbose = FALSE;
  gboolean show_version = FALSE;

  if (!parse_global_options (&argc, &argv, &log_file, &verbose,
                             &show_version))
    {
      g_free (log_file);
      return 2;
    }

  cn_log_init (log_file, verbose);
  g_free (log_file);
  atexit (cn_log_shutdown);

  if (show_version)
    {
      g_print ("NCPD %s\n", CN_VERSION);
      return 0;
    }

  if (argc > 1 && (g_strcmp0 (argv[1], "--help") == 0 ||
                   g_strcmp0 (argv[1], "-h") == 0))
    {
      print_usage (argv[0]);
      return 0;
    }

  if (argc > 1 && g_strcmp0 (argv[1], "--dump") == 0)
    return dump_detection ();

  if (argc > 1 && g_strcmp0 (argv[1], "--validate-pack") == 0)
    return validate_pack (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--overlay") == 0)
    return generate_overlay (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--resolve") == 0)
    return resolve_playstyle (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--deploy") == 0)
    return deploy_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--switch") == 0)
    return switch_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--verify") == 0)
    return verify_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--undeploy") == 0)
    return undeploy_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--check-updates") == 0)
    return updates_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--update-pack") == 0)
    return update_pack_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--providers") == 0)
    return providers_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--connect") == 0)
    return connect_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--download") == 0)
    return download_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--install-archive") == 0)
    return install_archive_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--oauth-url") == 0)
    return oauth_url_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--oauth-callback") == 0)
    return oauth_callback_command (argc, argv);

  if (argc > 1 && g_strcmp0 (argv[1], "--whoami") == 0)
    return whoami_command (argc, argv);

  g_set_application_name ("NCPD");

  CnApp *app = cn_app_new ();
  int status = g_application_run (G_APPLICATION (app), argc, argv);
  g_object_unref (app);

  return status;
}
