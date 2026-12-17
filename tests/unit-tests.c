/* Unit tests for NCPD core services. */

#include <glib.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>

#include "cn-archive.h"
#include "cn-deps.h"
#include "cn-deploy.h"
#include "cn-install.h"
#include "cn-mods.h"
#include "cn-overlay.h"
#include "cn-pack.h"
#include "cn-provider.h"
#include "cn-selection.h"
#include "cn-settings.h"
#include "cn-store.h"
#include "cn-updates.h"
#include "cn-util.h"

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

static CnGithubAsset *
add_release_asset (CnAppRelease *release, const gchar *name,
                   const gchar *url, guint64 size)
{
  CnGithubAsset *asset = g_new0 (CnGithubAsset, 1);
  asset->name = g_strdup (name);
  asset->url = g_strdup (url);
  asset->size = size;
  g_ptr_array_add (release->assets, asset);
  return asset;
}

static void
test_update_system_selection (void)
{
  g_assert_cmpint (cn_updates_asset_kind_for_system ("ubuntu", "debian",
                                                     "x86_64"),
                   ==, CN_UPDATE_ASSET_DEB);
  g_assert_cmpint (cn_updates_asset_kind_for_system ("linuxmint", "ubuntu",
                                                     "x86_64"),
                   ==, CN_UPDATE_ASSET_DEB);
  g_assert_cmpint (cn_updates_asset_kind_for_system ("fedora", NULL,
                                                     "x86_64"),
                   ==, CN_UPDATE_ASSET_RPM);
  g_assert_cmpint (cn_updates_asset_kind_for_system ("nobara", "fedora",
                                                     "x86_64"),
                   ==, CN_UPDATE_ASSET_RPM);
  g_assert_cmpint (cn_updates_asset_kind_for_system ("cachyos", "arch",
                                                     "x86_64"),
                   ==, CN_UPDATE_ASSET_ARCH);
  g_assert_cmpint (cn_updates_asset_kind_for_system ("manjaro", "arch",
                                                     "x86_64"),
                   ==, CN_UPDATE_ASSET_ARCH);
  g_assert_cmpint (cn_updates_asset_kind_for_system ("opensuse-tumbleweed",
                                                     "suse", "x86_64"),
                   ==, CN_UPDATE_ASSET_RPM);
  g_assert_cmpint (cn_updates_asset_kind_for_system ("gentoo", NULL,
                                                     "x86_64"),
                   ==, CN_UPDATE_ASSET_TARBALL);
  g_assert_cmpint (cn_updates_asset_kind_for_system (NULL, NULL, NULL),
                   ==, CN_UPDATE_ASSET_TARBALL);
  g_assert_cmpstr (cn_updates_asset_kind_name (CN_UPDATE_ASSET_DEB), ==,
                   "deb");
  g_assert_cmpstr (cn_updates_asset_kind_name (CN_UPDATE_ASSET_ARCH), ==,
                   "arch");

  gchar *os_id = NULL;
  gchar *os_like = NULL;
  gchar *arch = NULL;
  cn_updates_detect_system (&os_id, &os_like, &arch);
  g_assert_nonnull (arch);
  g_assert_cmpstr (arch, !=, "");
  g_free (os_id);
  g_free (os_like);
  g_free (arch);
}

static void
test_update_asset_selection (void)
{
  CnAppRelease *release = g_new0 (CnAppRelease, 1);
  release->tag = g_strdup ("v0.2.0");
  release->version = g_strdup ("0.2.0");
  release->assets = g_ptr_array_new_with_free_func (
    (GDestroyNotify) NULL);
  /* Use the library's real free function by attaching assets manually and
   * clearing them through cn_app_release_free at the end. */

  add_release_asset (release, "ncpd_0.2.0_amd64.deb",
                     "https://example.test/deb", 100);
  add_release_asset (release, "ncpd-0.2.0-1.fc45.x86_64.rpm",
                     "https://example.test/rpm", 200);
  add_release_asset (release, "ncpd-0.2.0-arch-x86_64.zip",
                     "https://example.test/arch", 300);
  add_release_asset (release, "ncpd-0.2.0-linux-x86_64.tar.gz",
                     "https://example.test/tar", 400);
  add_release_asset (release, "SHA256SUMS", "https://example.test/sums", 50);
  add_release_asset (release, "ncpd_0.1.0_amd64.deb",
                     "https://example.test/old-deb", 90);

  g_assert_true (cn_updates_find_asset (release, "SHA256SUMS") != NULL);
  g_assert_null (cn_updates_find_asset (release, "missing.bin"));

  CnUpdateAssetKind kind = CN_UPDATE_ASSET_NONE;
  GError *error = NULL;
  CnGithubAsset *selected = cn_updates_select_asset (
    release, "debian", "debian", "x86_64", &kind, &error);
  g_assert_no_error (error);
  g_assert_cmpint (kind, ==, CN_UPDATE_ASSET_DEB);
  g_assert_cmpstr (selected->name, ==, "ncpd_0.2.0_amd64.deb");

  selected = cn_updates_select_asset (release, "fedora", NULL, "x86_64",
                                      &kind, &error);
  g_assert_no_error (error);
  g_assert_cmpint (kind, ==, CN_UPDATE_ASSET_RPM);
  g_assert_cmpstr (selected->name, ==, "ncpd-0.2.0-1.fc45.x86_64.rpm");

  selected = cn_updates_select_asset (release, "arch", "arch", "x86_64",
                                      &kind, &error);
  g_assert_no_error (error);
  g_assert_cmpint (kind, ==, CN_UPDATE_ASSET_ARCH);
  g_assert_cmpstr (selected->name, ==, "ncpd-0.2.0-arch-x86_64.zip");

  selected = cn_updates_select_asset (release, "gentoo", NULL, "amd64",
                                      &kind, &error);
  g_assert_no_error (error);
  g_assert_cmpint (kind, ==, CN_UPDATE_ASSET_TARBALL);
  g_assert_cmpstr (selected->name, ==, "ncpd-0.2.0-linux-x86_64.tar.gz");

  /* Nix packages are immutable; direct users to the flake instead of
   * extracting a tarball into /usr. */
  selected = cn_updates_select_asset (release, "nixos", NULL, "x86_64",
                                      &kind, &error);
  g_assert_null (selected);
  g_assert_cmpint (kind, ==, CN_UPDATE_ASSET_NONE);
  g_assert_nonnull (error);
  g_assert_true (g_error_matches (error, G_IO_ERROR,
                                  G_IO_ERROR_NOT_SUPPORTED));
  g_clear_error (&error);

  /* No arm64 assets in this release. */
  selected = cn_updates_select_asset (release, "ubuntu", "debian", "arm64",
                                      &kind, &error);
  g_assert_null (selected);
  g_assert_nonnull (error);
  g_assert_true (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND));
  g_clear_error (&error);

  /* Another release without assets fails cleanly. */
  CnAppRelease *empty = g_new0 (CnAppRelease, 1);
  empty->version = g_strdup ("0.2.0");
  empty->assets = g_ptr_array_new ();
  selected = cn_updates_select_asset (empty, "ubuntu", "debian", "x86_64",
                                      &kind, &error);
  g_assert_null (selected);
  g_assert_cmpint (kind, ==, CN_UPDATE_ASSET_NONE);
  g_assert_nonnull (error);
  g_clear_error (&error);
  cn_app_release_free (empty);

  /* A tag/version mismatch means none of the 0.2.0 filenames match. */
  CnAppRelease *other = g_new0 (CnAppRelease, 1);
  other->version = g_strdup ("0.3.0");
  other->assets = g_ptr_array_new ();
  add_release_asset (other, "ncpd_0.2.0_amd64.deb", "https://example.test/x",
                     1);
  selected = cn_updates_select_asset (other, "ubuntu", "debian", "x86_64",
                                      &kind, &error);
  g_assert_null (selected);
  g_assert_nonnull (error);
  g_clear_error (&error);
  cn_app_release_free (other);

  g_ptr_array_set_free_func (release->assets, NULL);
  g_ptr_array_set_size (release->assets, 0);
  cn_app_release_free (release);
}

static void
test_update_sums_and_verify (void)
{
  const gchar *hash_a =
    "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
  const gchar *hash_b =
    "ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789";
  gchar *sums = g_strdup_printf (
    "# generated checksums\n%s  ncpd_0.2.0_amd64.deb\n%s *ncpd-0.2.0-1.fc45.x86_64.rpm\n%s  short-hash.deb\n",
    hash_a, hash_b, "abc123");

  GError *error = NULL;
  gchar *found = cn_updates_lookup_sha256 (sums, "ncpd_0.2.0_amd64.deb",
                                           &error);
  g_assert_no_error (error);
  g_assert_cmpstr (found, ==, hash_a);
  g_free (found);

  found = cn_updates_lookup_sha256 (sums, "ncpd-0.2.0-1.fc45.x86_64.rpm",
                                    &error);
  g_assert_no_error (error);
  g_assert_cmpstr (found, ==, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
  g_free (found);

  found = cn_updates_lookup_sha256 (sums, "not-listed.deb", &error);
  g_assert_null (found);
  g_assert_nonnull (error);
  g_assert_true (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND));
  g_clear_error (&error);

  found = cn_updates_lookup_sha256 (sums, "short-hash.deb", &error);
  g_assert_null (found);
  g_assert_nonnull (error);
  g_assert_true (g_error_matches (error, G_IO_ERROR,
                                  G_IO_ERROR_INVALID_DATA));
  g_clear_error (&error);
  g_free (sums);

  gchar *tmp = g_dir_make_tmp ("cn-update-verify-XXXXXX", NULL);
  g_assert_nonnull (tmp);
  gchar *file = g_build_filename (tmp, "asset.bin", NULL);
  const gchar *content = "verified update payload\n";
  g_assert_true (write_text (file, content));
  gchar *hash = cn_sha256_file (file);
  g_assert_nonnull (hash);

  g_assert_true (cn_updates_verify_file (file, hash, strlen (content), &error));
  g_assert_no_error (error);

  gchar *upper = g_ascii_strup (hash, -1);
  g_assert_true (cn_updates_verify_file (file, upper, 0, &error));
  g_assert_no_error (error);
  g_free (upper);

  gchar *wrong = g_strdup (hash);
  wrong[0] = wrong[0] == '0' ? '1' : '0';
  g_assert_false (cn_updates_verify_file (file, wrong, strlen (content),
                                          &error));
  g_assert_nonnull (error);
  g_assert_true (g_error_matches (error, G_IO_ERROR,
                                  G_IO_ERROR_INVALID_DATA));
  g_clear_error (&error);
  g_free (wrong);

  g_assert_false (cn_updates_verify_file (file, hash, strlen (content) + 1,
                                          &error));
  g_assert_nonnull (error);
  g_assert_true (g_error_matches (error, G_IO_ERROR,
                                  G_IO_ERROR_INVALID_DATA));
  g_clear_error (&error);

  g_assert_false (cn_updates_verify_file (file, "not-a-hash",
                                          strlen (content), &error));
  g_assert_nonnull (error);
  g_assert_true (g_error_matches (error, G_IO_ERROR,
                                  G_IO_ERROR_INVALID_ARGUMENT));
  g_clear_error (&error);

  gchar *missing = g_build_filename (tmp, "missing.bin", NULL);
  g_assert_false (cn_updates_verify_file (missing, hash, 0, &error));
  g_assert_nonnull (error);
  g_clear_error (&error);

  g_free (missing);
  g_free (hash);
  g_free (file);
  cn_remove_tree (tmp);
  g_free (tmp);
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


static void
test_settings_roundtrip (void)
{
  gchar *root = g_dir_make_tmp ("cn-test-settings-XXXXXX", NULL);
  g_assert_nonnull (root);

  gchar *path = g_build_filename (root, "settings.ini", NULL);
  gchar *old_override = g_strdup (g_getenv ("NCPD_SETTINGS_FILE"));
  g_setenv ("NCPD_SETTINGS_FILE", path, TRUE);

  GError *error = NULL;
  CnSettings *defaults = cn_settings_load ();
  g_assert_no_error (error);
  g_assert_nonnull (defaults);
  g_assert_cmpuint (defaults->store_page_size, ==,
                    CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE);
  g_assert_true (defaults->hide_adult);
  g_assert_true (defaults->auto_update_check);
  cn_settings_free (defaults);

  g_assert_true (write_text (
    path,
    "[account]\n"
    "api_key=  test-key-123  \n"
    "\n[store]\n"
    "store_page_size=999\n"
    "hide_adult=no\n"
    "\n[behavior]\n"
    "auto_update_check=off\n"));
  CnSettings *loaded = cn_settings_load ();
  g_assert_cmpstr (loaded->api_key, ==, "test-key-123");
  g_assert_cmpuint (loaded->store_page_size, ==,
                    CN_SETTINGS_MAX_STORE_PAGE_SIZE);
  g_assert_false (loaded->hide_adult);
  g_assert_false (loaded->auto_update_check);
  cn_settings_free (loaded);

  CnSettings *saved = cn_settings_load ();
  g_free (saved->client_id);
  saved->client_id = g_strdup ("client-abc");
  g_free (saved->mods_dir);
  saved->mods_dir = g_strdup ("/tmp/mods");
  g_free (saved->downloads_dir);
  saved->downloads_dir = g_strdup ("/tmp/downloads");
  g_free (saved->amethyst_dir);
  saved->amethyst_dir = g_strdup ("/tmp/amethyst");
  saved->store_page_size = 36;
  saved->hide_adult = FALSE;
  saved->auto_update_check = FALSE;

  g_assert_true (cn_settings_save (saved, &error));
  g_assert_no_error (error);
  cn_settings_free (saved);

  CnSettings *reloaded = cn_settings_load ();
  g_assert_cmpstr (reloaded->client_id, ==, "client-abc");
  g_assert_cmpstr (reloaded->api_key, ==, "test-key-123");
  g_assert_cmpstr (reloaded->mods_dir, ==, "/tmp/mods");
  g_assert_cmpstr (reloaded->downloads_dir, ==, "/tmp/downloads");
  g_assert_cmpstr (reloaded->amethyst_dir, ==, "/tmp/amethyst");
  g_assert_cmpuint (reloaded->store_page_size, ==, 36);
  g_assert_false (reloaded->hide_adult);
  g_assert_false (reloaded->auto_update_check);
  cn_settings_free (reloaded);

  if (old_override != NULL)
    g_setenv ("NCPD_SETTINGS_FILE", old_override, TRUE);
  else
    g_unsetenv ("NCPD_SETTINGS_FILE");

  g_free (old_override);
  cn_remove_tree (root);
  g_free (path);
  g_free (root);
}

static void
test_env_override_legacy (void)
{
  g_unsetenv ("NCPD_UNIT_TEST_OVERRIDE");
  g_unsetenv ("CYBER_NEXUS_UNIT_TEST_OVERRIDE");
  g_assert_null (cn_env_override ("UNIT_TEST_OVERRIDE"));

  g_setenv ("CYBER_NEXUS_UNIT_TEST_OVERRIDE", "legacy", TRUE);
  g_assert_cmpstr (cn_env_override ("UNIT_TEST_OVERRIDE"), ==, "legacy");

  g_setenv ("NCPD_UNIT_TEST_OVERRIDE", "current", TRUE);
  g_assert_cmpstr (cn_env_override ("UNIT_TEST_OVERRIDE"), ==, "current");

  g_unsetenv ("NCPD_UNIT_TEST_OVERRIDE");
  g_unsetenv ("CYBER_NEXUS_UNIT_TEST_OVERRIDE");
}

static void
test_legacy_settings_import (void)
{
  gchar *root = g_dir_make_tmp ("cn-test-legacy-settings-XXXXXX", NULL);
  g_assert_nonnull (root);

  gchar *old_xdg = g_strdup (g_getenv ("XDG_CONFIG_HOME"));
  gchar *old_override = g_strdup (g_getenv ("NCPD_SETTINGS_FILE"));
  gchar *old_legacy_override = g_strdup (
    g_getenv ("CYBER_NEXUS_SETTINGS_FILE"));
  g_unsetenv ("NCPD_SETTINGS_FILE");
  g_unsetenv ("CYBER_NEXUS_SETTINGS_FILE");
  g_setenv ("XDG_CONFIG_HOME", root, TRUE);

  gchar *legacy_dir = g_build_filename (root, "cyber-nexus", NULL);
  g_assert_cmpint (g_mkdir_with_parents (legacy_dir, 0755), ==, 0);
  gchar *legacy_path = g_build_filename (legacy_dir, "settings.ini", NULL);
  g_assert_true (write_text (
    legacy_path,
    "[account]\n"
    "api_key=legacy-key-456\n"
    "\n[pack]\n"
    "pack_source_url=https://github.com/0pl1v10n/cyber-nexus/releases/latest/download/pack.json\n"
    "\n[updates]\n"
    "github_repo=0pl1v10n/cyber-nexus\n"
    "\n[store]\n"
    "store_page_size=12\n"
    "hide_adult=false\n"));

  CnSettings *loaded = cn_settings_load ();
  g_assert_nonnull (loaded);
  g_assert_cmpstr (loaded->api_key, ==, "legacy-key-456");
  g_assert_cmpstr (loaded->github_repo, ==, "0pl1v10n/ncpd");
  g_assert_nonnull (strstr (loaded->pack_source_url,
                            "github.com/0pl1v10n/ncpd/releases/latest/download/pack.json"));
  g_assert_cmpuint (loaded->store_page_size, ==, 12);
  g_assert_false (loaded->hide_adult);

  GError *error = NULL;
  g_assert_true (cn_settings_save (loaded, &error));
  g_assert_no_error (error);
  cn_settings_free (loaded);

  gchar *new_path = g_build_filename (root, "ncpd", "settings.ini", NULL);
  g_assert_true (g_file_test (new_path, G_FILE_TEST_IS_REGULAR));

  g_free (new_path);
  g_free (legacy_path);
  g_free (legacy_dir);
  if (old_xdg != NULL)
    g_setenv ("XDG_CONFIG_HOME", old_xdg, TRUE);
  else
    g_unsetenv ("XDG_CONFIG_HOME");
  if (old_override != NULL)
    g_setenv ("NCPD_SETTINGS_FILE", old_override, TRUE);
  else
    g_unsetenv ("NCPD_SETTINGS_FILE");
  if (old_legacy_override != NULL)
    g_setenv ("CYBER_NEXUS_SETTINGS_FILE", old_legacy_override, TRUE);
  else
    g_unsetenv ("CYBER_NEXUS_SETTINGS_FILE");
  g_free (old_xdg);
  g_free (old_override);
  g_free (old_legacy_override);
  cn_remove_tree (root);
  g_free (root);
}

static void
test_deployment_import_remove (void)
{
  gchar *root = g_dir_make_tmp ("cn-test-deploy-XXXXXX", NULL);
  g_assert_nonnull (root);

  gchar *game = g_build_filename (root, "game", NULL);
  gchar *library = g_build_filename (root, "mods", NULL);
  gchar *mod1 = g_build_filename (library, "ModOne", NULL);
  gchar *mod2 = g_build_filename (library, "ModTwo", NULL);
  gchar *mod3 = g_build_filename (library, "ModConflict", NULL);
  gchar *mod4 = g_build_filename (library, "ModUnmanaged", NULL);
  gchar *file1 = g_build_filename (mod1, "archive", "pc", "mod", "one.archive",
                                   NULL);
  gchar *meta1 = g_build_filename (mod1, "meta.ini", NULL);
  gchar *file2 = g_build_filename (mod2, "r6", "tweaks", "two.yaml", NULL);
  gchar *file3 = g_build_filename (mod3, "r6", "tweaks", "two.yaml", NULL);
  gchar *file4 = g_build_filename (mod4, "r6", "tweaks", "unmanaged.yaml",
                                   NULL);

  g_assert_true (write_text (file1, "one-bytes"));
  g_assert_true (write_text (meta1, "[General]\nmodid=1\n"));
  g_assert_true (write_text (file2, "two-bytes"));
  g_assert_true (write_text (file3, "different-bytes"));
  g_assert_true (write_text (file4, "unmanaged-mod-bytes"));

  gchar *target1 = g_build_filename (game, "archive", "pc", "mod",
                                     "one.archive", NULL);
  gchar *target2 = g_build_filename (game, "r6", "tweaks", "two.yaml", NULL);
  gchar *target4 = g_build_filename (game, "r6", "tweaks", "unmanaged.yaml",
                                     NULL);
  gchar *journal = cn_deploy_journal_path (game);

  GError *error = NULL;
  guint added = 0;
  guint skipped = 0;

  g_assert_true (cn_deployment_import_mod (game, mod1, &added, &skipped,
                                           &error));
  g_assert_no_error (error);
  g_assert_cmpuint (added, ==, 1);
  g_assert_cmpuint (skipped, ==, 0);
  g_assert_true (g_file_test (target1, G_FILE_TEST_IS_REGULAR));
  g_assert_false (g_file_test (g_build_filename (game, "meta.ini", NULL),
                               G_FILE_TEST_EXISTS));
  g_assert_true (g_file_test (journal, G_FILE_TEST_IS_REGULAR));

  g_assert_true (cn_deployment_import_mod (game, mod1, &added, &skipped,
                                           &error));
  g_assert_no_error (error);
  g_assert_cmpuint (added, ==, 0);
  g_assert_cmpuint (skipped, ==, 1);

  g_assert_true (cn_deployment_import_mod (game, mod2, &added, &skipped,
                                           &error));
  g_assert_no_error (error);
  g_assert_cmpuint (added, ==, 1);
  g_assert_true (g_file_test (target2, G_FILE_TEST_IS_REGULAR));

  GPtrArray *failures = NULL;
  g_assert_true (cn_deployment_verify (game, &failures, &error));
  g_assert_no_error (error);
  g_assert_true (failures == NULL || failures->len == 0);
  if (failures != NULL)
    g_ptr_array_unref (failures);

  /* Conflicting with an already deployed file is rejected. */
  g_assert_false (cn_deployment_import_mod (game, mod3, &added, &skipped,
                                            &error));
  g_assert_nonnull (error);
  g_assert_true (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_EXISTS));
  g_clear_error (&error);

  gchar *contents = NULL;
  g_assert_true (g_file_get_contents (target2, &contents, NULL, NULL));
  g_assert_cmpstr (contents, ==, "two-bytes");
  g_free (contents);

  /* Refuse to overwrite an unmanaged game file. */
  g_assert_true (write_text (target4, "stock-or-other-mod"));
  g_assert_false (cn_deployment_import_mod (game, mod4, &added, &skipped,
                                            &error));
  g_assert_nonnull (error);
  g_assert_true (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_EXISTS));
  g_clear_error (&error);
  g_assert_true (g_file_get_contents (target4, &contents, NULL, NULL));
  g_assert_cmpstr (contents, ==, "stock-or-other-mod");
  g_free (contents);
  g_assert_true (cn_deployment_verify (game, &failures, &error));
  g_assert_no_error (error);
  if (failures != NULL)
    g_ptr_array_unref (failures);

  /* Removing one source leaves the other source deployed. */
  g_assert_true (cn_deployment_remove_source (game, mod1, &error));
  g_assert_no_error (error);
  g_assert_false (g_file_test (target1, G_FILE_TEST_EXISTS));
  g_assert_true (g_file_test (target2, G_FILE_TEST_IS_REGULAR));
  g_assert_true (g_file_test (journal, G_FILE_TEST_IS_REGULAR));

  g_assert_true (cn_deployment_verify (game, &failures, &error));
  g_assert_no_error (error);
  g_assert_true (failures == NULL || failures->len == 0);
  if (failures != NULL)
    g_ptr_array_unref (failures);

  g_assert_true (cn_deployment_remove_source (game, mod2, &error));
  g_assert_no_error (error);
  g_assert_false (g_file_test (target2, G_FILE_TEST_EXISTS));
  g_assert_false (g_file_test (journal, G_FILE_TEST_EXISTS));

  g_free (target4);
  g_free (target2);
  g_free (target1);
  g_free (journal);
  g_free (file4);
  g_free (file3);
  g_free (file2);
  g_free (meta1);
  g_free (file1);
  g_free (mod4);
  g_free (mod3);
  g_free (mod2);
  g_free (mod1);
  g_free (library);
  g_free (game);
  cn_remove_tree (root);
  g_free (root);
}

static JsonObject *
find_filter_condition (JsonArray *filter, const gchar *member)
{
  for (guint i = 0; i < json_array_get_length (filter); i++)
    {
      JsonNode *node = json_array_get_element (filter, i);

      if (node == NULL || !JSON_NODE_HOLDS_OBJECT (node))
        continue;

      JsonObject *object = json_node_get_object (node);

      if (json_object_has_member (object, member))
        return object;
    }

  return NULL;
}

static void
test_store_search_variables (void)
{
  GError *error = NULL;
  gchar *variables = cn_store_build_search_variables (
    "8597", "downloads", "Gameplay", TRUE, 12, 24);
  g_assert_nonnull (variables);

  JsonParser *parser = json_parser_new ();
  g_assert_true (json_parser_load_from_data (parser, variables, -1, &error));
  g_assert_no_error (error);

  JsonObject *root = json_node_get_object (json_parser_get_root (parser));
  g_assert_cmpint (json_object_get_int_member (root, "count"), ==, 12);
  g_assert_cmpint (json_object_get_int_member (root, "offset"), ==, 24);

  JsonObject *filter = json_object_get_object_member (root, "filter");
  g_assert_cmpstr (json_object_get_string_member (filter, "op"), ==, "AND");
  JsonArray *conditions = json_object_get_array_member (filter, "filter");
  g_assert_cmpuint (json_array_get_length (conditions), ==, 4);

  JsonObject *game = find_filter_condition (conditions, "gameDomainName");
  g_assert_nonnull (game);
  JsonObject *game_value = json_object_get_object_member (game,
                                                           "gameDomainName");
  g_assert_cmpstr (json_object_get_string_member (game_value, "value"), ==,
                   "cyberpunk2077");

  JsonObject *category = find_filter_condition (conditions, "categoryName");
  g_assert_nonnull (category);
  JsonObject *category_value = json_object_get_object_member (category,
                                                               "categoryName");
  g_assert_cmpstr (json_object_get_string_member (category_value, "value"),
                   ==, "Gameplay");
  g_assert_cmpstr (json_object_get_string_member (category_value, "op"), ==,
                   "EQUALS");

  JsonObject *adult = find_filter_condition (conditions, "adultContent");
  g_assert_nonnull (adult);
  JsonObject *adult_value = json_object_get_object_member (adult,
                                                            "adultContent");
  g_assert_false (json_object_get_boolean_member (adult_value, "value"));

  JsonObject *numeric = find_filter_condition (conditions, "modId");
  g_assert_nonnull (numeric);
  JsonArray *mod_ids = json_object_get_array_member (numeric, "modId");
  g_assert_cmpuint (json_array_get_length (mod_ids), ==, 1);
  JsonObject *mod_id_value = json_array_get_object_element (mod_ids, 0);
  g_assert_cmpstr (json_object_get_string_member (mod_id_value, "value"), ==,
                   "8597");

  g_object_unref (parser);
  g_free (variables);

  variables = cn_store_build_search_variables ("outfit", "updated", NULL,
                                               FALSE, 24, 0);
  parser = json_parser_new ();
  g_assert_true (json_parser_load_from_data (parser, variables, -1, &error));
  g_assert_no_error (error);
  root = json_node_get_object (json_parser_get_root (parser));
  filter = json_object_get_object_member (root, "filter");
  conditions = json_object_get_array_member (filter, "filter");
  g_assert_cmpuint (json_array_get_length (conditions), ==, 2);
  g_assert_null (find_filter_condition (conditions, "adultContent"));
  JsonObject *name = find_filter_condition (conditions, "name");
  g_assert_nonnull (name);
  JsonArray *names = json_object_get_array_member (name, "name");
  g_assert_cmpuint (json_array_get_length (names), ==, 1);
  JsonObject *name_value = json_array_get_object_element (names, 0);
  g_assert_cmpstr (json_object_get_string_member (name_value, "value"), ==,
                   "outfit");
  g_assert_cmpstr (json_object_get_string_member (name_value, "op"), ==,
                   "WILDCARD");
  g_assert_cmpint (json_object_get_int_member (root, "count"), ==, 24);
  g_assert_cmpint (json_object_get_int_member (root, "offset"), ==, 0);

  g_object_unref (parser);
  g_free (variables);
}

static void
test_store_parse_files (void)
{
  GError *error = NULL;
  const gchar *wrapped =
    "{\"file_updates\":[],\"files\":["
    "{\"file_id\":11,\"name\":\"Main file\",\"version\":\"1.0\","
    "\"category_name\":\"MAIN\",\"file_name\":\"main.zip\","
    "\"uploaded_timestamp\":100,\"is_primary\":true,\"size_kb\":2048},"
    "{\"file_id\":12,\"name\":\"Optional file\",\"version\":\"0.9\","
    "\"category_name\":\"OPTIONAL\",\"file_name\":\"optional.zip\","
    "\"uploaded_timestamp\":200,\"is_primary\":false,\"size_kb\":512}"
    "]}";

  GPtrArray *files = cn_store_parse_files_json (8597, wrapped, &error);
  g_assert_no_error (error);
  g_assert_nonnull (files);
  g_assert_cmpuint (files->len, ==, 2);

  CnStoreFile *main = g_ptr_array_index (files, 0);
  g_assert_cmpint (main->file_id, ==, 11);
  g_assert_cmpstr (main->name, ==, "Main file");
  g_assert_cmpstr (main->category, ==, "MAIN");
  g_assert_true (main->primary);
  g_assert_cmpuint (main->size, ==, 2048u * 1024u);
  g_assert_true (cn_store_choose_file (files) == main);
  cn_store_files_free (files);

  const gchar *array_response =
    "[{\"file_id\":21,\"name\":\"Array file\","
    "\"category_name\":\"MAIN\",\"uploaded_timestamp\":300}]";
  files = cn_store_parse_files_json (8597, array_response, &error);
  g_assert_no_error (error);
  g_assert_nonnull (files);
  g_assert_cmpuint (files->len, ==, 1);
  g_assert_cmpint (((CnStoreFile *) g_ptr_array_index (files, 0))->file_id,
                   ==, 21);
  cn_store_files_free (files);

  const gchar *invalid = "{\"message\":\"Rate limited\"}";
  error = NULL;
  g_test_expect_message (NULL, G_LOG_LEVEL_WARNING,
                         "*invalid file list response*");
  files = cn_store_parse_files_json (8597, invalid, &error);
  g_test_assert_expected_messages ();
  g_assert_null (files);
  g_assert_nonnull (error);
  g_assert_true (g_error_matches (error, G_IO_ERROR,
                                  G_IO_ERROR_INVALID_DATA));
  g_assert_nonnull (strstr (error->message,
                            "Nexus returned an invalid file list for mod 8597"));
  g_assert_nonnull (strstr (error->message, "Rate limited"));
  g_clear_error (&error);
}

static gboolean
has_mod_named (GPtrArray *mods, const gchar *folder_name, const gchar *source)
{
  for (guint i = 0; i < mods->len; i++)
    {
      CnMod *mod = g_ptr_array_index (mods, i);

      if (g_strcmp0 (mod->folder_name, folder_name) == 0 &&
          (source == NULL || g_strcmp0 (mod->source, source) == 0))
        return TRUE;
    }

  return FALSE;
}

static void
test_scan_sources (void)
{
  gchar *root = g_dir_make_tmp ("cn-test-sources-XXXXXX", NULL);
  g_assert_nonnull (root);

  gchar *library = g_build_filename (root, "library", NULL);
  gchar *game = g_build_filename (root, "game", NULL);
  gchar *amethyst = g_build_filename (root, "amethyst", NULL);

  gchar *paths[] = {
    g_build_filename (library, "FromLibrary", "meta.ini", NULL),
    g_build_filename (library, "FromLibrary", "archive", "pc", "mod",
                      "lib.archive", NULL),
    g_build_filename (game, "mods", "RedMod", "info.json", NULL),
    g_build_filename (game, "bin", "x64", "plugins", "SomePlugin.asi", NULL),
    g_build_filename (game, "bin", "x64", "plugins", "cyber_engine_tweaks",
                      "mods", "CetMod", "init.lua", NULL),
    g_build_filename (game, "red4ext", "plugins", "RedExt", "RedExt.dll",
                      NULL),
    g_build_filename (game, "archive", "pc", "mod", "Loose.archive", NULL),
    g_build_filename (game, "archive", "pc", "mod", "ArchMod",
                      "ArchMod.archive", NULL),
    g_build_filename (game, "r6", "tweaks", "TweakFile.yaml", NULL),
    g_build_filename (game, "r6", "tweaks", "TweakDir", "inner.yaml", NULL),
    g_build_filename (game, "r6", "scripts", "Loose.reds", NULL),
    g_build_filename (game, "r6", "scripts", "ScriptDir", "script.reds",
                      NULL),
    g_build_filename (game, "r6", "input", "InputMod.xml", NULL),
    g_build_filename (game, "r6", "audioware", "AudioMod", "audio.wav", NULL),
    g_build_filename (game, "ImmersiveThirdPerson.dll", NULL),
    g_build_filename (game, "libcrypto-1_1-x64.dll", NULL),
    g_build_filename (amethyst, "mods", "AmethystMod", "meta.ini", NULL),
    g_build_filename (amethyst, "mods", "AmethystMod", "archive", "pc", "mod",
                      "amethyst.archive", NULL),
  };

  g_assert_true (write_text (paths[0],
                             "[General]\nnexusname=Library Mod\nmodid=5\n"));
  for (guint i = 1; i < G_N_ELEMENTS (paths); i++)
    g_assert_true (write_text (paths[i], "data"));

  GPtrArray *mods = cn_mods_scan_sources (library, NULL, game, amethyst,
                                          "Sky0_");
  g_assert_nonnull (mods);

  g_assert_true (has_mod_named (mods, "FromLibrary", "NCPD"));
  g_assert_true (has_mod_named (mods, "RedMod", "REDmod"));
  g_assert_true (has_mod_named (mods, "SomePlugin.asi", "Plugin"));
  g_assert_true (has_mod_named (mods, "CetMod", "CET"));
  g_assert_true (has_mod_named (mods, "RedExt", "RED4EXT"));
  g_assert_true (has_mod_named (mods, "Loose.archive", "Archive"));
  g_assert_true (has_mod_named (mods, "ArchMod", "Archive"));
  g_assert_true (has_mod_named (mods, "TweakFile.yaml", "Tweak"));
  g_assert_true (has_mod_named (mods, "TweakDir", "Tweak"));
  g_assert_true (has_mod_named (mods, "Loose.reds", "Script"));
  g_assert_true (has_mod_named (mods, "ScriptDir", "Script"));
  g_assert_true (has_mod_named (mods, "InputMod.xml", "Input"));
  g_assert_true (has_mod_named (mods, "AudioMod", "Audioware"));
  g_assert_true (has_mod_named (mods, "ImmersiveThirdPerson.dll",
                                "Game DLL"));
  g_assert_false (has_mod_named (mods, "libcrypto-1_1-x64.dll", NULL));
  g_assert_true (has_mod_named (mods, "AmethystMod", "Amethyst"));

  cn_mods_free (mods);
  for (guint i = 0; i < G_N_ELEMENTS (paths); i++)
    g_free (paths[i]);
  g_free (amethyst);
  g_free (game);
  g_free (library);
  cn_remove_tree (root);
  g_free (root);
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/version/compare", test_version_compare);
  g_test_add_func ("/update/system-selection", test_update_system_selection);
  g_test_add_func ("/update/asset-selection", test_update_asset_selection);
  g_test_add_func ("/update/sums-and-verify", test_update_sums_and_verify);
  g_test_add_func ("/pack/load-validate", test_pack_load_validate);
  g_test_add_func ("/deps/enhanced", test_deps_enhanced);
  g_test_add_func ("/provider/table", test_provider_table);
  g_test_add_func ("/overlay/roundtrip", test_overlay_roundtrip);
  g_test_add_func ("/selection/roundtrip", test_selection_roundtrip);
  g_test_add_func ("/install/find-folder", test_install_find_folder);
  g_test_add_func ("/store/choose-file", test_store_choose_file);
  g_test_add_func ("/settings/roundtrip", test_settings_roundtrip);
  g_test_add_func ("/settings/legacy-import", test_legacy_settings_import);
  g_test_add_func ("/util/env-override", test_env_override_legacy);
  g_test_add_func ("/deploy/import-remove", test_deployment_import_remove);
  g_test_add_func ("/store/search-variables", test_store_search_variables);
  g_test_add_func ("/store/parse-files", test_store_parse_files);
  g_test_add_func ("/scan/sources", test_scan_sources);

  return g_test_run ();
}
