#pragma once

#include <glib.h>

/* Persistent application settings stored in
 * ~/.config/cyber-nexus/settings.ini. */
typedef struct
{
  gchar *client_id;       /* Nexus OAuth client id */
  gchar *api_key;         /* personal API key, development fallback */
  gchar *pack_source_url; /* remote pack manifest URL */
  gchar *github_repo;     /* owner/name used for app and pack updates */
} CnSettings;

gchar *cn_settings_default_path (void);

CnSettings *cn_settings_load (void);
gboolean cn_settings_save (CnSettings *settings, GError **error);
void cn_settings_free (CnSettings *settings);
