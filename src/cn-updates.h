#pragma once

#include <glib.h>

/* Fetch the current public build id for Cyberpunk 2077 from Steam's public
 * app info. Returns NULL and sets @error when the lookup fails. */
gchar *cn_updates_fetch_published_build (GError **error);

/* Compare an installed build with the published build and the pack's tested
 * build list. Returns a newly allocated human-readable summary. */
gchar *cn_updates_summary (const gchar *installed,
                           const gchar *published,
                           gboolean installed_tested);

/* Download a remote pack manifest and report whether its version is newer
 * than @local_version. */
typedef struct
{
  gchar *remote_version;
  gchar *release_notes;
  gchar *manifest; /* raw JSON of the remote manifest */
  gboolean newer;
} CnPackUpdate;

CnPackUpdate *cn_updates_fetch_pack (const gchar *url,
                                     const gchar *local_version,
                                     GError **error);
void cn_pack_update_free (CnPackUpdate *update);

/* Query Nexus for the current version of a mod file. Returns NULL and sets
 * @error when the request fails. */
gchar *cn_updates_mod_version (gint64 mod_id,
                               gint64 file_id,
                               const gchar *api_key,
                               GError **error);

typedef struct
{
  gchar *name;
  gchar *url;
  guint64 size;
} CnGithubAsset;

typedef struct
{
  gchar *tag;          /* e.g. v0.2.0 */
  gchar *version;      /* tag without a leading v */
  gchar *title;
  gchar *notes;
  gchar *page_url;
  gchar *published_at;
  GPtrArray *assets;   /* CnGithubAsset * */
  gboolean newer;
} CnAppRelease;

/* Fetch the latest GitHub release for "owner/repo". */
CnAppRelease *cn_updates_fetch_app_release (const gchar *repo,
                                            const gchar *local_version,
                                            GError **error);
void cn_app_release_free (CnAppRelease *release);

/* Compare dotted version strings; returns <0, 0 or >0. */
gint cn_updates_version_compare (const gchar *a, const gchar *b);

/* Persist the last observed installed build. On a change (an existing stored
 * build differs from @build_id) returns TRUE and sets @previous. The stored
 * value is always refreshed for the current build. */
gboolean cn_updates_note_build (const gchar *build_id,
                                gchar **previous,
                                GError **error);

/* Release asset installers understood by NCPD's self-update. */
typedef enum
{
  CN_UPDATE_ASSET_NONE = 0,
  CN_UPDATE_ASSET_DEB,
  CN_UPDATE_ASSET_RPM,
  CN_UPDATE_ASSET_ARCH,
  CN_UPDATE_ASSET_TARBALL,
} CnUpdateAssetKind;

/* Detect the running distribution (ID/ID_LIKE from /etc/os-release) and CPU
 * architecture for release asset selection. Any out pointer may be NULL. */
void cn_updates_detect_system (gchar **os_id,
                               gchar **os_like,
                               gchar **arch);

/* Map distribution identifiers and architecture to the preferred installer.
 * Unrecognised distributions use the generic Linux tarball. */
CnUpdateAssetKind cn_updates_asset_kind_for_system (const gchar *os_id,
                                                    const gchar *os_like,
                                                    const gchar *arch);

/* Human-readable installer kind ("deb", "rpm", "arch", "tarball"). */
const gchar *cn_updates_asset_kind_name (CnUpdateAssetKind kind);

/* Find a release asset by exact name. Returns a borrowed pointer. */
CnGithubAsset *cn_updates_find_asset (CnAppRelease *release,
                                      const gchar *name);

/* Pick the matching release asset for a system. Prefers the native package
 * for the distribution, falling back to the generic Linux tarball. Returns a
 * borrowed asset pointer and sets @kind_out; NULL and @error when no suitable
 * asset exists. */
CnGithubAsset *cn_updates_select_asset (CnAppRelease *release,
                                        const gchar *os_id,
                                        const gchar *os_like,
                                        const gchar *arch,
                                        CnUpdateAssetKind *kind_out,
                                        GError **error);

/* Look up the SHA-256 digest for @asset_name in a SHA256SUMS file. Returns
 * the lowercase 64-character hex digest or NULL and @error. */
gchar *cn_updates_lookup_sha256 (const gchar *sums_text,
                                 const gchar *asset_name,
                                 GError **error);

/* Verify @path against an expected SHA-256 digest and optional expected size
 * (0 skips the size check). Returns FALSE and sets @error on any mismatch or
 * I/O error. */
gboolean cn_updates_verify_file (const gchar *path,
                                 const gchar *expected_sha256,
                                 guint64 expected_size,
                                 GError **error);
