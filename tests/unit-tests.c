/* Unit tests for Cyber Nexus core services. */

#include <glib.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>

#include "cn-archive.h"
#include "cn-deps.h"
#include "cn-install.h"
#include "cn-mods.h"
#include "cn-overlay.h"
#include "cn-pack.h"
#include "cn-provider.h"
#include "cn-selection.h"
#include "cn-store.h"
#include "cn-updates.h"

static gchar *
test_pack_path (void)
{
  const gchar *env = g_getenv ("CN_TEST_PACK");

  if (env != NULL && *env != '\0')
    return g_strdup (env);

  return g_build_filename ("..", "pack", "pack.json", NULL);
}

static gboolean
write_text (const gchar *path, const gchar *text)
{
  gchar *parent = g_path_get_dirname (path);
  gboolean ok = g_mkdir_with_parents (parent, 0755) == 0 &&
                g_file_set_contents (path, text, -1, NULL);
  g_free (parent);

  return ok;
}

static void
test_version_compare (void)
{
  g_assert_cmpint (cn_updates_version_compare ("1.2.3", "1.2.3"), ==, 0);
  g_assert_cmpint (cn_updates_version_compare ("1.2.3", "1.2.10"), <, 0);
  g_assert_cmpint (cn_updates_version_compare ("2.0", "1.9.9"), >, 0);
  g_assert_cmpint (cn_updates_version_compare ("1.21.0", "1.21"), >=, 0);
  g_assert_cmpint (cn_updates_version_compare (NULL, "1.0"), <, 0);
}

static void
test_pack_load_validate (void)
{
  gchar *path = test_pack_path ();
  GError *error = NULL;
  CnPack *pack = cn_pack_load_file (path, &error);

  g_assert_no_error (error);
  g_assert_nonnull (pack);
  g_assert_cmpint (pack->schema_version, ==, 1);
  g_assert_cmpuint (pack->mods->len, >, 0);
  g_assert_cmpuint (pack->groups->len, >, 0);
  g_assert_nonnull (cn_pack_find_mod (pack, "red4ext"));
  g_assert_nonnull (cn_pack_find_group (pack, "core"));

  GPtrArray *issues = NULL;
  g_assert_true (cn_pack_validate (pack, &issues));
  g_assert_true (issues == NULL || issues->len == 0);

  if (issues != NULL)
    g_ptr_array_unref (issues);

  cn_pack_free (pack);
  g_free (path);
}

static void
test_deps_enhanced (void)
{
  gchar *path = test_pack_path ();
  CnPack *pack = cn_pack_load_file (path, NULL);
  CnPackPlaystyle *style = NULL;

  g_assert_nonnull (pack);

  for (guint i = 0; i < pack->playstyles->len; i++)
    {
      CnPackPlaystyle *candidate = g_ptr_array_index (pack->playstyles, i);

      if (g_strcmp0 (candidate->id, "enhanced") == 0)
        style = candidate;
    }

  g_assert_nonnull (style);

  GPtrArray *missing = NULL;
  GPtrArray *enabled = cn_deps_resolve (pack, style->enabled_groups,
                                        style->enabled_mods, &missing);

  g_assert_nonnull (enabled);
  g_assert_cmpuint (enabled->len, >, 0);
  g_assert_true (missing == NULL || missing->len == 0);

  /* Every required dependency of every enabled mod must be present. */
  for (guint i = 0; i < enabled->len; i++)
    {
      const gchar *key = g_ptr_array_index (enabled, i);
      CnPackMod *mod = cn_pack_find_mod (pack, key);

      g_assert_nonnull (mod);

      for (guint r = 0; r < mod->required->len; r++)
        {
          const gchar *dep = g_ptr_array_index (mod->required, r);
          g_assert_true (g_ptr_array_find_with_equal_func (
            enabled, dep, g_str_equal, NULL));
        }
    }

  g_ptr_array_unref (enabled);

  if (missing != NULL)
    g_ptr_array_unref (missing);

  cn_pack_free (pack);
  g_free (path);
}

static void
test_provider_table (void)
{
  GPtrArray *providers = cn_provider_list ();

  g_assert_cmpuint (providers->len, ==, 3);

  CnProvider *open77 = cn_provider_find ("open77");
  g_assert_nonnull (open77);
  g_assert_false (open77->linux_client);
  g_assert_true (open77->uses_proton);
  g_assert_nonnull (open77->server_api);

  gchar *uri = cn_provider_connect_uri (open77, "42");
  g_assert_cmpstr (uri, ==, "open77://connect?server=42");
  g_free (uri);

  CnProvider *nightcoop = cn_provider_find ("nightcoop");
  g_assert_nonnull (nightcoop);
  g_assert_null (nightcoop->connect_uri);

  cn_providers_free (providers);
}

static void
test_overlay_roundtrip (void)
{
  gchar *root = g_dir_make_tmp ("cn-test-overlay-XXXXXX", NULL);
  g_assert_nonnull (root);

  gchar *mods_dir = g_build_filename (root, "mods", NULL);
  gchar *mod_dir = g_build_filename (mods_dir, "Sky0_Test", NULL);
  gchar *meta = g_build_filename (mod_dir, "meta.ini", NULL);
  gchar *asset = g_build_filename (mod_dir, "archive", "pc", "mod",
                                   "test.archive", NULL);

  g_assert_true (write_text (meta,
    "[General]\n"
    "modid=1\n"
    "fileid=2\n"
    "nexusname=Sky0 Test Outfit\n"
    "author=SkylineXXC\n"
    "version=1.0\n"
    "nexusurl=https://www.nexusmods.com/cyberpunk2077/mods/1\n"));
  g_assert_true (write_text (asset, "outfit-bytes"));

  GPtrArray *mods = cn_mods_scan (mods_dir, "Sky0_");
  g_assert_cmpuint (mods->len, ==, 1);

  CnMod *mod = g_ptr_array_index (mods, 0);
  g_assert_true (mod->personal);
  g_assert_cmpstr (mod->name, ==, "Sky0 Test Outfit");
  g_assert_cmpint (mod->mod_id, ==, 1);

  gchar *overlay_path = g_build_filename (root, "local-pack.json", NULL);
  GError *error = NULL;
  g_assert_true (cn_overlay_write (overlay_path, mods, TRUE, &error));
  g_assert_no_error (error);

  JsonParser *parser = json_parser_new ();
  g_assert_true (json_parser_load_from_file (parser, overlay_path, &error));
  g_assert_no_error (error);

  JsonObject *object = json_node_get_object (json_parser_get_root (parser));
  JsonArray *entries = json_object_get_array_member (object, "mods");

  g_assert_cmpuint (json_array_get_length (entries), ==, 1);

  JsonObject *entry = json_array_get_object_element (entries, 0);
  const gchar *sha = json_object_get_string_member (entry, "sha256");

  g_assert_nonnull (sha);
  g_assert_cmpuint (strlen (sha), ==, 64);
  g_assert_true (json_object_get_boolean_member (entry, "personal"));

  g_object_unref (parser);
  cn_mods_free (mods);
  cn_remove_tree (root);
  g_free (overlay_path);
  g_free (asset);
  g_free (meta);
  g_free (mod_dir);
  g_free (mods_dir);
  g_free (root);
}

static void
test_selection_roundtrip (void)
{
  gchar *path = test_pack_path ();
  CnPack *pack = cn_pack_load_file (path, NULL);
  g_assert_nonnull (pack);

  CnSelection *selection = cn_selection_for_playstyle (pack, "open77");
  g_assert_nonnull (selection);
  g_assert_cmpstr (selection->playstyle_id, ==, "open77");

  cn_selection_set_group (selection, "appearance", TRUE);
  cn_selection_set_mod (selection, "virtual-atelier", FALSE);

  gchar *root = g_dir_make_tmp ("cn-test-selection-XXXXXX", NULL);
  gchar *dest = g_build_filename (root, "selection.json", NULL);
  GError *error = NULL;

  g_assert_true (cn_selection_save (selection, dest, &error));
  g_assert_no_error (error);

  CnSelection *loaded = cn_selection_load (dest);
  g_assert_nonnull (loaded);
  g_assert_cmpstr (loaded->playstyle_id, ==, "open77");
  g_assert_true (cn_selection_has_group (loaded, "appearance"));
  g_assert_true (cn_selection_has_disabled_mod (loaded, "virtual-atelier"));

  cn_selection_free (loaded);
  cn_selection_free (selection);
  cn_remove_tree (root);
  g_free (dest);
  g_free (root);
  cn_pack_free (pack);
  g_free (path);
}

static void
test_install_find_folder (void)
{
  gchar *root = g_dir_make_tmp ("cn-test-install-XXXXXX", NULL);
  g_assert_nonnull (root);

  gchar *mods_dir = g_build_filename (root, "mods", NULL);
  gchar *mod_dir = g_build_filename (mods_dir, "ArchiveXL", NULL);
  gchar *meta = g_build_filename (mod_dir, "meta.ini", NULL);
  gchar *asset = g_build_filename (mod_dir, "archive", "pc", "mod",
                                   "archivexl.archive", NULL);

  g_assert_true (write_text (meta,
    "[General]\n"
    "modid = 4198\n"
    "fileid = 184341\n"
    "nexusname = ArchiveXL\n"
    "author = psiberx\n"
    "version = 1.28.13\n"));
  g_assert_true (write_text (asset, "framework-bytes"));

  GPtrArray *mods = cn_mods_scan (mods_dir, "Sky0_");
  g_assert_cmpuint (mods->len, ==, 1);

  gchar *pack_path = test_pack_path ();
  CnPack *pack = cn_pack_load_file (pack_path, NULL);
  g_assert_nonnull (pack);

  CnPackMod *archivexl = cn_pack_find_mod (pack, "archivexl");
  g_assert_nonnull (archivexl);

  CnMod *found = cn_install_find_folder (archivexl, mods);
  g_assert_nonnull (found);
  g_assert_cmpstr (found->folder_name, ==, "ArchiveXL");

  /* A mod the collection does not contain stays unmatched. */
  CnPackMod *equipment = cn_pack_find_mod (pack, "equipment-ex");
  g_assert_nonnull (equipment);
  g_assert_null (cn_install_find_folder (equipment, mods));

  cn_pack_free (pack);
  cn_mods_free (mods);
  cn_remove_tree (root);
  g_free (asset);
  g_free (meta);
  g_free (mod_dir);
  g_free (mods_dir);
  g_free (pack_path);
  g_free (root);
}

static void
test_store_choose_file (void)
{
  CnStoreFile main = { .file_id = 1, .category = "MAIN", .uploaded = 100 };
  CnStoreFile optional_new = {
    .file_id = 2, .category = "OPTIONAL", .uploaded = 900,
  };
  CnStoreFile optional_primary = {
    .file_id = 3, .category = "OPTIONAL", .primary = TRUE, .uploaded = 50,
  };
  CnStoreFile old = {
    .file_id = 4, .category = "OLD_VERSION", .uploaded = 1000,
  };
  CnStoreFile update = {
    .file_id = 5, .category = "UPDATE", .uploaded = 1000,
  };

  GPtrArray *files = g_ptr_array_new ();
  g_ptr_array_add (files, &optional_new);
  g_ptr_array_add (files, &old);
  g_ptr_array_add (files, &main);
  g_ptr_array_add (files, &update);

  g_assert_true (cn_store_choose_file (files) == &main);

  g_ptr_array_remove (files, &main);
  g_assert_true (cn_store_choose_file (files) == &optional_new);

  g_ptr_array_add (files, &optional_primary);
  g_assert_true (cn_store_choose_file (files) == &optional_primary);

  GPtrArray *empty = g_ptr_array_new ();
  g_assert_null (cn_store_choose_file (empty));
  g_ptr_array_free (empty, TRUE);
  g_ptr_array_free (files, TRUE);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/version/compare", test_version_compare);
  g_test_add_func ("/pack/load-validate", test_pack_load_validate);
  g_test_add_func ("/deps/enhanced", test_deps_enhanced);
  g_test_add_func ("/provider/table", test_provider_table);
  g_test_add_func ("/overlay/roundtrip", test_overlay_roundtrip);
  g_test_add_func ("/selection/roundtrip", test_selection_roundtrip);
  g_test_add_func ("/install/find-folder", test_install_find_folder);
  g_test_add_func ("/store/choose-file", test_store_choose_file);

  return g_test_run ();
}
