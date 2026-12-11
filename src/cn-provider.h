#pragma once

#include "cn-mods.h"

#include <glib.h>

/* Capability-based provider adapters.
 *
 * Provider support is deliberately narrow: Cyber Nexus does not redistribute
 * provider clients or pretend they run natively on Linux. Each adapter exposes
 * what it actually knows, and the UI shows the difference between "installed",
 * "supported on this platform", and "connectable". */

typedef struct
{
  gchar *id;
  gchar *name;
  gchar *summary;
  gchar *homepage;
  gchar *connect_uri;      /* template with {server} or NULL */
  gchar *server_api;       /* endpoint used to list public servers */
  gchar *folder_hint;      /* mod folder name fragment used for detection */
  gchar *build_hint;       /* expected game build note */
  gboolean linux_client;   /* provider ships a native Linux client */
  gboolean uses_proton;    /* works through the game's Proton prefix */
  gboolean requires_phantom_liberty;
  gboolean experimental;
} CnProvider;

/* Static provider table, in rollout order. */
GPtrArray *cn_provider_list (void); /* CnProvider *, free with cn_providers_free */
void cn_provider_free (CnProvider *provider);
void cn_providers_free (GPtrArray *providers);

CnProvider *cn_provider_find (const gchar *id);

/* TRUE when the provider's folder hint matches a scanned mod folder. */
gboolean cn_provider_installed (CnProvider *provider, GPtrArray *mods);

/* Build the connect URI for a server id. Returns NULL when the provider has no
 * deep link. */
gchar *cn_provider_connect_uri (CnProvider *provider, const gchar *server);

/* Human-readable compatibility line for the current build. */
gchar *cn_provider_compat_text (CnProvider *provider, const gchar *build_id);
