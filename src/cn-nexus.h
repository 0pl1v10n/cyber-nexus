#pragma once

#include <glib.h>
#include <json-glib/json-glib.h>

#define CN_NEXUS_GAME_DOMAIN "cyberpunk2077"
#define CN_NEXUS_GAME_ID 3333

typedef struct
{
  gchar *access_token;
  gchar *refresh_token;
  gint64 expires_at; /* Unix time; 0 when unknown */
  gchar *user_name;
  gboolean premium;
} CnNexusToken;

typedef struct
{
  gchar *user_id;
  gchar *name;
  gboolean premium;
  gboolean supporter;
} CnNexusUser;

/* --- token storage ------------------------------------------------------ */

gchar *cn_nexus_token_path (void);
CnNexusToken *cn_nexus_token_load (void);
gboolean cn_nexus_token_save (CnNexusToken *token, GError **error);
void cn_nexus_token_clear (void);
void cn_nexus_token_free (CnNexusToken *token);

gboolean cn_nexus_token_expired (CnNexusToken *token);

/* --- OAuth 2.0 + PKCE --------------------------------------------------- */

/* Build an authorize URL, persist the PKCE verifier and state, and return the
 * URL the caller should open in a browser. */
gchar *cn_nexus_begin_oauth (const gchar *client_id, GError **error);

/* Complete the flow from an nxm://oauth/callback URL. Exchanges the code,
 * stores the token, and returns the validated account. */
CnNexusUser *cn_nexus_finish_oauth (const gchar *callback_url, GError **error);

/* Refresh an expired access token using the stored refresh token. */
gboolean cn_nexus_refresh (CnNexusToken *token, GError **error);

/* --- API ---------------------------------------------------------------- */

/* Validate the current token or the given API key. Returns the account. */
CnNexusUser *cn_nexus_validate (const gchar *api_key, GError **error);

/* GET an API path (for example "games/cyberpunk2077/mods/107.json") and
 * return the body. Uses the stored token, refreshing it when needed. When
 * @api_key is non-NULL it is sent as the apikey header instead. */
gchar *cn_nexus_api_get (const gchar *path,
                        const gchar *api_key,
                        GError **error);

/* Premium direct download link for a file, or NULL when the account cannot
 * use the API (free accounts must use the nxm:// handoff). */
gchar *cn_nexus_download_link (gint64 mod_id,
                               gint64 file_id,
                               GError **error);

/* Direct download link using a personal API key instead of the stored OAuth
 * token. @key and @expires carry a free account's nxm:// credentials. */
gchar *cn_nexus_download_link_auth (gint64 mod_id,
                                    gint64 file_id,
                                    const gchar *api_key,
                                    const gchar *key,
                                    gint64 expires,
                                    GError **error);

/* Run a public Nexus GraphQL v2 query. Anonymous; no token is required.
 * Returns the raw JSON response body. */
gchar *cn_nexus_graphql (const gchar *query,
                         const gchar *variables_json,
                         GError **error);

/* nxm:// URL for the browser handoff. */
gchar *cn_nexus_nxm_url (gint64 mod_id, gint64 file_id);

/* Website file page used when no nxm key is available. */
gchar *cn_nexus_file_page_url (gint64 mod_id, gint64 file_id);

void cn_nexus_user_free (CnNexusUser *user);
