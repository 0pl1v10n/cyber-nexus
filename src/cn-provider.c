#include "cn-provider.h"

#include <string.h>

static CnProvider *
provider_new (const gchar *id,
              const gchar *name,
              const gchar *summary,
              const gchar *homepage,
              const gchar *connect_uri,
              const gchar *server_api,
              const gchar *folder_hint,
              const gchar *build_hint,
              gboolean linux_client,
              gboolean uses_proton,
              gboolean requires_phantom_liberty,
              gboolean experimental)
{
  CnProvider *provider = g_new0 (CnProvider, 1);

  provider->id = g_strdup (id);
  provider->name = g_strdup (name);
  provider->summary = g_strdup (summary);
  provider->homepage = g_strdup (homepage);
  provider->connect_uri = g_strdup (connect_uri);
  provider->server_api = g_strdup (server_api);
  provider->folder_hint = g_strdup (folder_hint);
  provider->build_hint = g_strdup (build_hint);
  provider->linux_client = linux_client;
  provider->uses_proton = uses_proton;
  provider->requires_phantom_liberty = requires_phantom_liberty;
  provider->experimental = experimental;

  return provider;
}

void
cn_provider_free (CnProvider *provider)
{
  if (provider == NULL)
    return;

  g_free (provider->id);
  g_free (provider->name);
  g_free (provider->summary);
  g_free (provider->homepage);
  g_free (provider->connect_uri);
  g_free (provider->server_api);
  g_free (provider->folder_hint);
  g_free (provider->build_hint);
  g_free (provider);
}

void
cn_providers_free (GPtrArray *providers)
{
  if (providers != NULL)
    g_ptr_array_unref (providers);
}

GPtrArray *
cn_provider_list (void)
{
  GPtrArray *providers = g_ptr_array_new_with_free_func (
    (GDestroyNotify) cn_provider_free);

  /* Rollout order: OPEN//77 first, then NightCoop, then CyberMP. */
  g_ptr_array_add (providers, provider_new (
    "open77",
    "OPEN//77",
    "Server-browser multiplayer with a standalone Windows launcher. "
    "Cyber Nexus lists servers and hands the connect link to the launcher.",
    "https://open77.dev/",
    "open77://connect?server={server}",
    "https://open77.dev/api/v1/servers",
    "open77",
    "Provider pins an exact game build and requires Phantom Liberty.",
    FALSE, TRUE, TRUE, FALSE));

  g_ptr_array_add (providers, provider_new (
    "nightcoop",
    "NightCoop",
    "In-game co-op built on RED4ext. The provider bundles its own RED4ext "
    "and ships per-build archives, so it must be switched in cleanly.",
    "https://www.nexusmods.com/cyberpunk2077/mods/9053",
    NULL,
    NULL,
    "nightcoop",
    "Per-build RED4ext archives; a game update invalidates the bundle.",
    FALSE, TRUE, FALSE, FALSE));

  g_ptr_array_add (providers, provider_new (
    "cybermp",
    "CyberMP",
    "Windows dedicated-server client with a gamemode SDK. Adapter is "
    "experimental until the server API is stable.",
    "https://cybermp.io/",
    "cybermp://connect/{server}",
    NULL,
    "cybermp",
    "Windows client; server builds must match the client.",
    FALSE, TRUE, FALSE, TRUE));

  return providers;
}

CnProvider *
cn_provider_find (const gchar *id)
{
  if (id == NULL)
    return NULL;

  GPtrArray *providers = cn_provider_list();
  CnProvider *found = NULL;

  for (guint i = 0; i < providers->len; i++)
    {
      CnProvider *provider = g_ptr_array_index (providers, i);

      if (g_ascii_strcasecmp (provider->id, id) == 0 ||
          g_ascii_strcasecmp (provider->name, id) == 0)
        {
          /* Steal so the array's free function does not free it too. */
          found = g_ptr_array_steal_index (providers, i);
          break;
        }
    }

  cn_providers_free (providers);
  return found;
}

static gboolean
folder_matches (const gchar *folder, const gchar *hint)
{
  if (folder == NULL || hint == NULL || *hint == '\0')
    return FALSE;

  gchar *lower_folder = g_ascii_strdown (folder, -1);
  gboolean match = strstr (lower_folder, hint) != NULL;
  g_free (lower_folder);
  return match;
}

gboolean
cn_provider_installed (CnProvider *provider, GPtrArray *mods)
{
  if (provider == NULL || mods == NULL)
    return FALSE;

  for (guint i = 0; i < mods->len; i++)
    {
      CnMod *mod = g_ptr_array_index (mods, i);

      if (folder_matches (mod->folder_name, provider->folder_hint) ||
          folder_matches (mod->name, provider->folder_hint))
        return TRUE;
    }

  return FALSE;
}

gchar *
cn_provider_connect_uri (CnProvider *provider, const gchar *server)
{
  if (provider == NULL || provider->connect_uri == NULL ||
      *provider->connect_uri == '\0')
    return NULL;

  if (server == NULL || *server == '\0')
    return g_strdup (provider->connect_uri);

  if (strstr (provider->connect_uri, "{server}") == NULL)
    return g_strdup (provider->connect_uri);

  gchar *escaped = g_uri_escape_string (server, NULL, FALSE);
  const gchar *token = strstr (provider->connect_uri, "{server}");
  gchar *prefix = g_strndup (provider->connect_uri,
                             (gsize) (token - provider->connect_uri));
  gchar *uri = g_strconcat (prefix, escaped, token + strlen ("{server}"),
                            NULL);
  g_free (prefix);
  g_free (escaped);
  return uri;
}

gchar *
cn_provider_compat_text (CnProvider *provider, const gchar *build_id)
{
  if (provider == NULL)
    return g_strdup ("Unknown provider.");

  GString *text = g_string_new (NULL);

  if (provider->experimental)
    g_string_append (text, "Experimental. ");

  if (!provider->linux_client)
    {
      g_string_append (
        text, "No native Linux client; use the provider's Windows launcher "
        "through the same Proton prefix as the game. ");
    }
  else
    {
      g_string_append (text, "Native Linux client. ");
    }

  if (provider->requires_phantom_liberty)
    g_string_append (text, "Phantom Liberty is required. ");

  if (provider->build_hint != NULL)
    g_string_append (text, provider->build_hint);

  if (build_id != NULL && *build_id != '\0')
    g_string_append_printf (text, " Detected build %s.", build_id);

  return g_string_free (text, FALSE);
}
