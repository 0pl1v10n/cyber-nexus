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
