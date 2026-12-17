#include "cn-pack.h"

#include "cn-util.h"
#include "config.h"

#include <stdarg.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* JSON helpers                                                              */
/* ------------------------------------------------------------------------- */

static const gchar *
obj_str (JsonObject *object, const gchar *member)
{
  if (!json_object_has_member (object, member))
    return NULL;

  JsonNode *node = json_object_get_member (object, member);

  if (!JSON_NODE_HOLDS_VALUE (node))
    return NULL;

  if (json_node_get_value_type (node) != G_TYPE_STRING)
    return NULL;

  return json_node_get_string (node);
}

static gint64
obj_int (JsonObject *object, const gchar *member, gint64 fallback)
{
  if (!json_object_has_member (object, member))
    return fallback;

  JsonNode *node = json_object_get_member (object, member);

  if (!JSON_NODE_HOLDS_VALUE (node))
    return fallback;

  return json_node_get_int (node);
}

static gboolean
obj_bool (JsonObject *object, const gchar *member, gboolean fallback)
{
  if (!json_object_has_member (object, member))
    return fallback;

  JsonNode *node = json_object_get_member (object, member);

  if (!JSON_NODE_HOLDS_VALUE (node))
    return fallback;

  return json_node_get_boolean (node);
}

static JsonObject *
obj_object (JsonObject *object, const gchar *member)
{
  if (!json_object_has_member (object, member))
    return NULL;

  JsonNode *node = json_object_get_member (object, member);

  if (!JSON_NODE_HOLDS_OBJECT (node))
    return NULL;

  return json_node_get_object (node);
}

static JsonArray *
obj_array (JsonObject *object, const gchar *member)
{
  if (!json_object_has_member (object, member))
    return NULL;

  JsonNode *node = json_object_get_member (object, member);

  if (!JSON_NODE_HOLDS_ARRAY (node))
    return NULL;

  return json_node_get_array (node);
}

static GPtrArray *
parse_string_array (JsonObject *object, const gchar *member)
{
  GPtrArray *values = g_ptr_array_new_with_free_func (g_free);
  JsonArray *array = obj_array (object, member);

  if (array == NULL)
    return values;

  guint length = json_array_get_length (array);

  for (guint i = 0; i < length; i++)
    {
      const gchar *value = json_array_get_string_element (array, i);

      if (value != NULL)
        g_ptr_array_add (values, g_strdup (value));
    }

  return values;
}

/* ------------------------------------------------------------------------- */
/* Roles                                                                     */
/* ------------------------------------------------------------------------- */

const gchar *
cn_role_to_string (CnRole role)
{
  switch (role)
    {
    case CN_ROLE_CORE:     return "core";
    case CN_ROLE_DEFAULT:  return "default";
    case CN_ROLE_OPTIONAL: return "optional";
    case CN_ROLE_CHOICE:   return "choice";
    }

  return "default";
}

CnRole
cn_role_from_string (const gchar *str)
{
  if (g_strcmp0 (str, "core") == 0)
    return CN_ROLE_CORE;
  if (g_strcmp0 (str, "optional") == 0)
    return CN_ROLE_OPTIONAL;
  if (g_strcmp0 (str, "choice") == 0)
    return CN_ROLE_CHOICE;

  return CN_ROLE_DEFAULT;
}

/* ------------------------------------------------------------------------- */
/* Parsing                                                                   */
/* ------------------------------------------------------------------------- */

static void
pack_mod_free (CnPackMod *mod)
{
  if (mod == NULL)
    return;

  g_free (mod->key);
  g_free (mod->name);
  g_free (mod->version);
  g_free (mod->md5);
  g_free (mod->group);
  g_free (mod->source);
  g_free (mod->path);
  g_free (mod->sha256);

  g_ptr_array_free (mod->required, TRUE);
  g_ptr_array_free (mod->optional, TRUE);
  g_ptr_array_free (mod->recommended, TRUE);
  g_ptr_array_free (mod->conflicts, TRUE);

  g_free (mod);
}

static CnPackMod *
parse_mod (JsonObject *object)
{
  CnPackMod *mod = g_new0 (CnPackMod, 1);

  mod->key = g_strdup (obj_str (object, "key") != NULL
                         ? obj_str (object, "key") : "");
  mod->name = g_strdup (obj_str (object, "name") != NULL
                          ? obj_str (object, "name") : mod->key);
  mod->nexus_mod_id = obj_int (object, "nexus_mod_id", 0);
  mod->file_id = obj_int (object, "file_id", 0);
  mod->version = g_strdup (obj_str (object, "version") != NULL
                             ? obj_str (object, "version") : "");
  mod->md5 = g_strdup (obj_str (object, "md5") != NULL
                         ? obj_str (object, "md5") : "");
  mod->role = cn_role_from_string (obj_str (object, "role"));
  mod->default_enabled = obj_bool (object, "default_enabled",
                                   mod->role != CN_ROLE_OPTIONAL);
  mod->group = g_strdup (obj_str (object, "group") != NULL
                           ? obj_str (object, "group") : "");
  mod->source = g_strdup (obj_str (object, "source") != NULL
                            ? obj_str (object, "source") : "nexus");
  mod->path = g_strdup (obj_str (object, "path") != NULL
                          ? obj_str (object, "path") : "");
  mod->sha256 = g_strdup (obj_str (object, "sha256") != NULL
                            ? obj_str (object, "sha256") : "");

  JsonObject *deps = obj_object (object, "dependencies");

  if (deps != NULL)
    {
      mod->required = parse_string_array (deps, "required");
      mod->optional = parse_string_array (deps, "optional");
      mod->recommended = parse_string_array (deps, "recommended");
    }
  else
    {
      mod->required = g_ptr_array_new_with_free_func (g_free);
      mod->optional = g_ptr_array_new_with_free_func (g_free);
      mod->recommended = g_ptr_array_new_with_free_func (g_free);
    }

  mod->conflicts = parse_string_array (object, "conflicts");

  return mod;
}

static void
pack_group_free (CnPackGroup *group)
{
  if (group == NULL)
    return;

  g_free (group->id);
  g_free (group->name);
  g_free (group);
}

static void
pack_build_free (CnPackBuild *build)
{
  if (build == NULL)
    return;

  g_free (build->build_id);
  g_free (build->version);
  g_free (build->status);
  g_free (build);
}

static void
pack_playstyle_free (CnPackPlaystyle *style)
{
  if (style == NULL)
    return;

  g_free (style->id);
  g_free (style->name);
  g_free (style->provider);
  g_ptr_array_free (style->enabled_groups, TRUE);
  g_ptr_array_free (style->enabled_mods, TRUE);
  g_free (style);
}

CnPack *
cn_pack_load_data (const gchar *data, gsize length, GError **error)
{
  JsonParser *parser = json_parser_new ();

  if (!json_parser_load_from_data (parser, data, (gssize) length, error))
    {
      g_object_unref (parser);
      return NULL;
    }

  JsonNode *root = json_parser_get_root (parser);

  if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root))
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                           "Pack manifest root must be a JSON object");
      g_object_unref (parser);
      return NULL;
    }

  JsonObject *object = json_node_get_object (root);
  CnPack *pack = g_new0 (CnPack, 1);

  pack->schema_version = (gint) obj_int (object, "schema_version", 0);
  pack->pack_version = g_strdup (obj_str (object, "pack_version") != NULL
                                   ? obj_str (object, "pack_version") : "");
  pack->min_app_version = g_strdup (obj_str (object, "min_app_version") != NULL
                                      ? obj_str (object, "min_app_version") : "");

  JsonObject *game = obj_object (object, "game");

  if (game != NULL)
    {
      pack->steam_app_id = obj_int (game, "steam_app_id", 0);
      pack->nexus_domain = g_strdup (obj_str (game, "nexus_domain") != NULL
                                       ? obj_str (game, "nexus_domain") : "");
      pack->nexus_game_id = obj_int (game, "nexus_game_id", 0);

      pack->builds = g_ptr_array_new_with_free_func (
        (GDestroyNotify) pack_build_free);
      JsonArray *builds = obj_array (game, "tested_builds");

      if (builds != NULL)
        {
          guint length = json_array_get_length (builds);

          for (guint i = 0; i < length; i++)
            {
              JsonObject *build_obj = json_array_get_object_element (builds, i);

              if (build_obj == NULL)
                continue;

              CnPackBuild *build = g_new0 (CnPackBuild, 1);

              build->build_id = g_strdup (obj_str (build_obj, "build_id") != NULL
                                            ? obj_str (build_obj, "build_id") : "");
              build->version = g_strdup (obj_str (build_obj, "version") != NULL
                                           ? obj_str (build_obj, "version") : "");
              build->status = g_strdup (obj_str (build_obj, "status") != NULL
                                          ? obj_str (build_obj, "status") : "");
              g_ptr_array_add (pack->builds, build);
            }
        }
    }
  else
    {
      pack->nexus_domain = g_strdup ("");
      pack->builds = g_ptr_array_new_with_free_func (
        (GDestroyNotify) pack_build_free);
    }

  pack->groups = g_ptr_array_new_with_free_func (
    (GDestroyNotify) pack_group_free);
  JsonArray *groups = obj_array (object, "groups");

  if (groups != NULL)
    {
      guint length = json_array_get_length (groups);

      for (guint i = 0; i < length; i++)
        {
          JsonObject *group_obj = json_array_get_object_element (groups, i);

          if (group_obj == NULL)
            continue;

          CnPackGroup *group = g_new0 (CnPackGroup, 1);

          group->id = g_strdup (obj_str (group_obj, "id") != NULL
                                  ? obj_str (group_obj, "id") : "");
          group->name = g_strdup (obj_str (group_obj, "name") != NULL
                                    ? obj_str (group_obj, "name") : group->id);
          group->optional = obj_bool (group_obj, "optional", FALSE);
          g_ptr_array_add (pack->groups, group);
        }
    }

  pack->mods = g_ptr_array_new_with_free_func (
    (GDestroyNotify) pack_mod_free);
  JsonArray *mods = obj_array (object, "mods");

  if (mods != NULL)
    {
      guint length = json_array_get_length (mods);

      for (guint i = 0; i < length; i++)
        {
          JsonObject *mod_obj = json_array_get_object_element (mods, i);

          if (mod_obj != NULL)
            g_ptr_array_add (pack->mods, parse_mod (mod_obj));
        }
    }

  pack->playstyles = g_ptr_array_new_with_free_func (
    (GDestroyNotify) pack_playstyle_free);
  JsonArray *playstyles = obj_array (object, "playstyles");

  if (playstyles != NULL)
    {
      guint length = json_array_get_length (playstyles);

      for (guint i = 0; i < length; i++)
        {
          JsonObject *style_obj = json_array_get_object_element (playstyles, i);

          if (style_obj == NULL)
            continue;

          CnPackPlaystyle *style = g_new0 (CnPackPlaystyle, 1);

          style->id = g_strdup (obj_str (style_obj, "id") != NULL
                                  ? obj_str (style_obj, "id") : "");
          style->name = g_strdup (obj_str (style_obj, "name") != NULL
                                    ? obj_str (style_obj, "name") : style->id);
          style->provider = g_strdup (obj_str (style_obj, "provider") != NULL
                                        ? obj_str (style_obj, "provider") : "");
          style->enabled_groups = parse_string_array (style_obj, "enabled_groups");
          style->enabled_mods = parse_string_array (style_obj, "enabled_mods");
          g_ptr_array_add (pack->playstyles, style);
        }
    }

  g_object_unref (parser);
  return pack;
}

gchar *
cn_pack_default_path (void)
{
  const gchar *env = cn_env_override ("PACK_FILE");

  if (env != NULL && *env != '\0')
    return g_strdup (env);

  /* A pack downloaded through the Updates page always wins, so source-tree
   * checkouts and installed copies both pick up the newest manifest. */
  gchar *user = g_build_filename (g_get_user_data_dir (), "ncpd",
                                  "pack.json", NULL);

  if (g_file_test (user, G_FILE_TEST_IS_REGULAR))
    return user;

  /* Preserve a pack installed by the pre-rename Cyber Nexus build. */
  gchar *legacy = g_build_filename (g_get_user_data_dir (), "cyber-nexus",
                                    "pack.json", NULL);

  if (g_file_test (legacy, G_FILE_TEST_IS_REGULAR))
    {
      g_free (user);
      g_info ("Using legacy pack manifest %s", legacy);
      return legacy;
    }

  g_free (legacy);
  g_free (user);

  const gchar *candidates[] = {
    "pack/pack.json",
    "pack.json",
    NULL,
  };

  for (guint i = 0; candidates[i] != NULL; i++)
    {
      if (g_file_test (candidates[i], G_FILE_TEST_IS_REGULAR))
        return g_canonicalize_filename (candidates[i], NULL);
    }

  gchar *installed = g_build_filename (CN_DATADIR, "pack.json", NULL);

  if (g_file_test (installed, G_FILE_TEST_IS_REGULAR))
    return installed;

  g_free (installed);

  return g_strdup ("pack/pack.json");
}

CnPack *
cn_pack_load_file (const gchar *path, GError **error)
{
  gchar *contents = NULL;
  gsize length = 0;

  if (!g_file_get_contents (path, &contents, &length, error))
    return NULL;

  CnPack *pack = cn_pack_load_data (contents, length, error);
  g_free (contents);

  return pack;
}

void
cn_pack_free (CnPack *pack)
{
  if (pack == NULL)
    return;

  g_free (pack->pack_version);
  g_free (pack->min_app_version);
  g_free (pack->nexus_domain);

  g_ptr_array_free (pack->builds, TRUE);
  g_ptr_array_free (pack->groups, TRUE);
  g_ptr_array_free (pack->mods, TRUE);
  g_ptr_array_free (pack->playstyles, TRUE);
  g_free (pack);
}

CnPackMod *
cn_pack_find_mod (CnPack *pack, const gchar *key)
{
  if (pack == NULL || key == NULL)
    return NULL;

  for (guint i = 0; i < pack->mods->len; i++)
    {
      CnPackMod *mod = g_ptr_array_index (pack->mods, i);

      if (g_strcmp0 (mod->key, key) == 0)
        return mod;
    }

  return NULL;
}

CnPackGroup *
cn_pack_find_group (CnPack *pack, const gchar *id)
{
  if (pack == NULL || id == NULL)
    return NULL;

  for (guint i = 0; i < pack->groups->len; i++)
    {
      CnPackGroup *group = g_ptr_array_index (pack->groups, i);

      if (g_strcmp0 (group->id, id) == 0)
        return group;
    }

  return NULL;
}

/* ------------------------------------------------------------------------- */
/* Merge                                                                     */
/* ------------------------------------------------------------------------- */

static CnPackGroup *
copy_group (CnPackGroup *group)
{
  CnPackGroup *copy = g_new0 (CnPackGroup, 1);

  copy->id = g_strdup (group->id);
  copy->name = g_strdup (group->name);
  copy->optional = group->optional;
  return copy;
}

static CnPackMod *
copy_mod (CnPackMod *mod)
{
  CnPackMod *copy = g_new0 (CnPackMod, 1);

  copy->key = g_strdup (mod->key);
  copy->name = g_strdup (mod->name);
  copy->nexus_mod_id = mod->nexus_mod_id;
  copy->file_id = mod->file_id;
  copy->version = g_strdup (mod->version);
  copy->md5 = g_strdup (mod->md5);
  copy->role = mod->role;
  copy->default_enabled = mod->default_enabled;
  copy->group = g_strdup (mod->group);
  copy->source = g_strdup (mod->source);
  copy->path = g_strdup (mod->path);
  copy->sha256 = g_strdup (mod->sha256);
  copy->required = g_ptr_array_new_with_free_func (g_free);
  copy->optional = g_ptr_array_new_with_free_func (g_free);
  copy->recommended = g_ptr_array_new_with_free_func (g_free);
  copy->conflicts = g_ptr_array_new_with_free_func (g_free);

  for (guint i = 0; i < mod->required->len; i++)
    g_ptr_array_add (copy->required,
                     g_strdup (g_ptr_array_index (mod->required, i)));

  for (guint i = 0; i < mod->optional->len; i++)
    g_ptr_array_add (copy->optional,
                     g_strdup (g_ptr_array_index (mod->optional, i)));

  for (guint i = 0; i < mod->recommended->len; i++)
    g_ptr_array_add (copy->recommended,
                     g_strdup (g_ptr_array_index (mod->recommended, i)));

  for (guint i = 0; i < mod->conflicts->len; i++)
    g_ptr_array_add (copy->conflicts,
                     g_strdup (g_ptr_array_index (mod->conflicts, i)));

  return copy;
}

void
cn_pack_merge (CnPack *pack, CnPack *overlay)
{
  if (pack == NULL || overlay == NULL)
    return;

  for (guint i = 0; i < overlay->groups->len; i++)
    {
      CnPackGroup *group = g_ptr_array_index (overlay->groups, i);

      if (cn_pack_find_group (pack, group->id) == NULL)
        g_ptr_array_add (pack->groups, copy_group (group));
    }

  for (guint i = 0; i < overlay->mods->len; i++)
    {
      CnPackMod *mod = g_ptr_array_index (overlay->mods, i);

      if (cn_pack_find_mod (pack, mod->key) == NULL)
        g_ptr_array_add (pack->mods, copy_mod (mod));
    }

  for (guint i = 0; i < overlay->builds->len; i++)
    {
      CnPackBuild *build = g_ptr_array_index (overlay->builds, i);
      gboolean duplicate = FALSE;

      for (guint j = 0; j < pack->builds->len && !duplicate; j++)
        {
          CnPackBuild *existing = g_ptr_array_index (pack->builds, j);
          duplicate = g_strcmp0 (existing->build_id, build->build_id) == 0;
        }

      if (!duplicate)
        {
          CnPackBuild *copy = g_new0 (CnPackBuild, 1);
          copy->build_id = g_strdup (build->build_id);
          copy->version = g_strdup (build->version);
          copy->status = g_strdup (build->status);
          g_ptr_array_add (pack->builds, copy);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Validation                                                                */
/* ------------------------------------------------------------------------- */

static void
add_issue (GPtrArray **issues, const gchar *format, ...)
{
  va_list args;

  va_start (args, format);
  gchar *message = g_strdup_vprintf (format, args);
  va_end (args);

  if (*issues == NULL)
    *issues = g_ptr_array_new_with_free_func (g_free);

  g_ptr_array_add (*issues, message);
}

static void
visit_dependency (CnPackMod *mod,
                  GHashTable *mods,
                  GHashTable *color,
                  GPtrArray **issues,
                  gboolean *ok)
{
  g_hash_table_replace (color, g_strdup (mod->key), GINT_TO_POINTER (1));

  for (guint i = 0; i < mod->required->len; i++)
    {
      const gchar *dependency = g_ptr_array_index (mod->required, i);
      CnPackMod *target = g_hash_table_lookup (mods, dependency);

      if (target == NULL)
        continue;

      gint state = GPOINTER_TO_INT (g_hash_table_lookup (color, target->key));

      if (state == 1)
        {
          add_issue (issues,
                     "error: dependency cycle involving '%s' and '%s'",
                     mod->key, target->key);
          *ok = FALSE;
        }
      else if (state == 0)
        {
          visit_dependency (target, mods, color, issues, ok);
        }
    }

  g_hash_table_replace (color, g_strdup (mod->key), GINT_TO_POINTER (2));
}

gboolean
cn_pack_validate (CnPack *pack, GPtrArray **issues)
{
  if (pack == NULL)
    return FALSE;

  gboolean ok = TRUE;

  if (pack->schema_version != 1)
    {
      add_issue (issues, "error: unsupported schema_version %d",
                 pack->schema_version);
      ok = FALSE;
    }

  if (pack->pack_version == NULL || *pack->pack_version == '\0')
    {
      add_issue (issues, "error: pack_version is missing");
      ok = FALSE;
    }

  if (pack->steam_app_id != 0 && pack->steam_app_id != 1091500)
    {
      add_issue (issues, "warning: unexpected steam_app_id %" G_GINT64_FORMAT,
                 pack->steam_app_id);
    }

  GHashTable *group_ids = g_hash_table_new (g_str_hash, g_str_equal);

  for (guint i = 0; i < pack->groups->len; i++)
    {
      CnPackGroup *group = g_ptr_array_index (pack->groups, i);

      if (group->id == NULL || *group->id == '\0')
        {
          add_issue (issues, "error: group with empty id");
          ok = FALSE;
          continue;
        }

      if (g_hash_table_contains (group_ids, group->id))
        {
          add_issue (issues, "error: duplicate group '%s'", group->id);
          ok = FALSE;
        }
      else
        {
          g_hash_table_add (group_ids, group->id);
        }
    }

  GHashTable *mods = g_hash_table_new (g_str_hash, g_str_equal);

  for (guint i = 0; i < pack->mods->len; i++)
    {
      CnPackMod *mod = g_ptr_array_index (pack->mods, i);

      if (mod->key == NULL || *mod->key == '\0')
        {
          add_issue (issues, "error: mod with empty key");
          ok = FALSE;
          continue;
        }

      if (g_hash_table_contains (mods, mod->key))
        {
          add_issue (issues, "error: duplicate mod key '%s'", mod->key);
          ok = FALSE;
          continue;
        }

      g_hash_table_insert (mods, mod->key, mod);

      if (mod->group != NULL && *mod->group != '\0' &&
          !g_hash_table_contains (group_ids, mod->group))
        {
          add_issue (issues, "warning: mod '%s' uses unknown group '%s'",
                     mod->key, mod->group);
        }

      if (mod->role == CN_ROLE_CORE && !mod->default_enabled)
        {
          add_issue (issues, "warning: core mod '%s' is not enabled by default",
                     mod->key);
        }
    }

  for (guint i = 0; i < pack->mods->len; i++)
    {
      CnPackMod *mod = g_ptr_array_index (pack->mods, i);

      if (mod->key == NULL || *mod->key == '\0')
        continue;

      for (guint j = 0; j < mod->required->len; j++)
        {
          const gchar *dependency = g_ptr_array_index (mod->required, j);

          if (g_strcmp0 (dependency, mod->key) == 0)
            {
              add_issue (issues, "error: mod '%s' requires itself", mod->key);
              ok = FALSE;
            }
          else if (!g_hash_table_contains (mods, dependency))
            {
              add_issue (issues,
                         "error: mod '%s' requires unknown mod '%s'",
                         mod->key, dependency);
              ok = FALSE;
            }
        }

      for (guint j = 0; j < mod->optional->len; j++)
        {
          const gchar *dependency = g_ptr_array_index (mod->optional, j);

          if (!g_hash_table_contains (mods, dependency))
            add_issue (issues,
                       "warning: mod '%s' lists unknown optional mod '%s'",
                       mod->key, dependency);
        }

      for (guint j = 0; j < mod->recommended->len; j++)
        {
          const gchar *dependency = g_ptr_array_index (mod->recommended, j);

          if (!g_hash_table_contains (mods, dependency))
            add_issue (issues,
                       "warning: mod '%s' lists unknown recommended mod '%s'",
                       mod->key, dependency);
        }

      for (guint j = 0; j < mod->conflicts->len; j++)
        {
          const gchar *conflict = g_ptr_array_index (mod->conflicts, j);

          if (g_strcmp0 (conflict, mod->key) == 0)
            {
              add_issue (issues, "error: mod '%s' conflicts with itself",
                         mod->key);
              ok = FALSE;
            }
        }
    }

  GHashTable *color = g_hash_table_new_full (g_str_hash, g_str_equal,
                                             g_free, NULL);

  for (guint i = 0; i < pack->mods->len; i++)
    {
      CnPackMod *mod = g_ptr_array_index (pack->mods, i);

      if (mod->key == NULL || *mod->key == '\0')
        continue;

      if (GPOINTER_TO_INT (g_hash_table_lookup (color, mod->key)) == 0)
        visit_dependency (mod, mods, color, issues, &ok);
    }

  for (guint i = 0; i < pack->playstyles->len; i++)
    {
      CnPackPlaystyle *style = g_ptr_array_index (pack->playstyles, i);

      for (guint j = 0; j < style->enabled_groups->len; j++)
        {
          const gchar *group = g_ptr_array_index (style->enabled_groups, j);

          if (!g_hash_table_contains (group_ids, group))
            add_issue (issues,
                       "warning: playstyle '%s' enables unknown group '%s'",
                       style->id, group);
        }

      for (guint j = 0; j < style->enabled_mods->len; j++)
        {
          const gchar *mod = g_ptr_array_index (style->enabled_mods, j);

          if (!g_hash_table_contains (mods, mod))
            add_issue (issues,
                       "warning: playstyle '%s' enables unknown mod '%s'",
                       style->id, mod);
        }
    }

  g_hash_table_destroy (color);
  g_hash_table_destroy (mods);
  g_hash_table_destroy (group_ids);

  return ok;
}
