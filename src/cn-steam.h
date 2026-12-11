#pragma once

#include <glib.h>

/* Everything Cyber Nexus currently knows about the Steam install. */
typedef struct
{
  gchar *library_path;      /* e.g. /home/user/Games/SteamLibrary         */
  gchar *game_path;         /* .../steamapps/common/Cyberpunk 2077       */
  gchar *appmanifest_path;  /* .../steamapps/appmanifest_1091500.acf    */
  gchar *build_id;          /* appmanifest buildid                       */
} CnSteamGame;

CnSteamGame *cn_steam_detect (void);
void cn_steam_game_free (CnSteamGame *game);

/* Launch Cyberpunk 2077 through Steam (which runs it through Proton on
 * Linux). Falls back to opening the steam:// URI when the steam binary is not
 * on PATH. */
gboolean cn_steam_launch_game (GError **error);

/* TRUE when a Cyberpunk2077 executable process is running (Proton or native).
 * Scans /proc without blocking. */
gboolean cn_steam_game_running (void);
