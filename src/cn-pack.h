#pragma once

#include <glib.h>
#include <json-glib/json-glib.h>

typedef enum
{
  CN_ROLE_CORE,
  CN_ROLE_DEFAULT,
  CN_ROLE_OPTIONAL,
  CN_ROLE_CHOICE,
} CnRole;

typedef struct
{
  gchar *key;
  gchar *name;
  gint64 nexus_mod_id;
  gint64 file_id;
  gchar *version;
  gchar *md5;
  CnRole role;
  gboolean default_enabled;
  gchar *group;
  gchar *source;   /* nexus | local */
  gchar *path;     /* local overlay only */
  gchar *sha256;   /* local overlay only */
  GPtrArray *required;
  GPtrArray *optional;
  GPtrArray *recommended;
  GPtrArray *conflicts;
} CnPackMod;

typedef struct
{
  gchar *id;
  gchar *name;
  gboolean optional;
} CnPackGroup;

typedef struct
{
  gchar *build_id;
  gchar *version;
  gchar *status;
} CnPackBuild;

typedef struct
{
  gchar *id;
  gchar *name;
  gchar *provider;
  GPtrArray *enabled_groups;
  GPtrArray *enabled_mods;
} CnPackPlaystyle;

typedef struct
{
  gint schema_version;
  gchar *pack_version;
  gchar *min_app_version;
  gint64 steam_app_id;
  gchar *nexus_domain;
  gint64 nexus_game_id;
  GPtrArray *builds;     /* CnPackBuild * */
  GPtrArray *groups;     /* CnPackGroup * */
  GPtrArray *mods;       /* CnPackMod * */
  GPtrArray *playstyles; /* CnPackPlaystyle * */
} CnPack;

CnPack *cn_pack_load_file (const gchar *path, GError **error);
CnPack *cn_pack_load_data (const gchar *data, gsize length, GError **error);
void cn_pack_free (CnPack *pack);

/* Resolve the active pack manifest. Order: CYBER_NEXUS_PACK_FILE, ./pack/
 * pack.json, ~/.local/share/cyber-nexus/pack.json, then the installed data
 * directory. Returns a newly allocated path even when no file exists. */
gchar *cn_pack_default_path (void);

CnPackMod *cn_pack_find_mod (CnPack *pack, const gchar *key);
CnPackGroup *cn_pack_find_group (CnPack *pack, const gchar *id);

/* Merge a local overlay manifest into a public pack. Overlay groups and mods
 * are appended; a duplicate key replaces nothing and is skipped (the public
 * pack remains authoritative). Playstyles are not merged. */
void cn_pack_merge (CnPack *pack, CnPack *overlay);

/* Validate structure and the required-dependency graph. Appends human-readable
 * strings to @issues when it is non-NULL. Returns TRUE when there are no
 * errors (warnings do not fail validation). */
gboolean cn_pack_validate (CnPack *pack, GPtrArray **issues);

const gchar *cn_role_to_string (CnRole role);
CnRole cn_role_from_string (const gchar *str);
