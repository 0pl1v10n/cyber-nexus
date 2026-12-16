#pragma once

#include <glib.h>

#define CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE 24
#define CN_SETTINGS_MIN_STORE_PAGE_SIZE 6
#define CN_SETTINGS_MAX_STORE_PAGE_SIZE 60

/* Persistent application settings stored in
 * ~/.config/cyber-nexus/settings.ini. */
typedef struct
{
  gchar *client_id;       /* Nexus OAuth client id */
  gchar *api_key;         /* personal API key, development fallback */
  gchar *pack_source_url; /* remote pack manifest URL */
  gchar *github_repo;     /* owner/name used for app and pack updates */

  gchar *mods_dir;        /* optional Cyber Nexus mod library override */
  gchar *downloads_dir;   /* optional downloads directory override */
  gchar *amethyst_dir;    /* optional Amethyst game staging/config directory */

  guint store_page_size;  /* mods per Nexus store page */
  gboolean hide_adult;    /* hide adult content in the Nexus store */
  gboolean auto_update_check; /* check GitHub releases on launch */
} CnSettings;

gchar *cn_settings_default_path (void);

CnSettings *cn_settings_load (void);
gboolean cn_settings_save (CnSettings *settings, GError **error);
void cn_settings_free (CnSettings *settings);
