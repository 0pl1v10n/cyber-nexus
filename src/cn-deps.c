#include "cn-deps.h"

static gboolean
str_array_contains (GPtrArray *array, const gchar *value)
{
  if (array == NULL)
    return FALSE;

  for (guint i = 0; i < array->len; i++)
    {
      if (g_strcmp0 (g_ptr_array_index (array, i), value) == 0)
        return TRUE;
    }

  return FALSE;
}

static void
include_mod (CnPack *pack,
             GHashTable *enabled,
             GHashTable *disabled,
             GPtrArray *missing,
             GHashTable *missing_set,
             GPtrArray *reenabled,
             GHashTable *reenabled_set,
             const gchar *key)
{
  if (key == NULL || *key == '\0' || g_hash_table_contains (enabled, key))
    return;

  CnPackMod *mod = cn_pack_find_mod (pack, key);

  if (mod == NULL)
    {
      if (!g_hash_table_contains (missing_set, key))
        {
          g_hash_table_add (missing_set, g_strdup (key));
          g_ptr_array_add (missing, g_strdup (key));
        }

      return;
    }

  if (disabled != NULL && g_hash_table_contains (disabled, key) &&
      !g_hash_table_contains (reenabled_set, key))
    {
      g_hash_table_add (reenabled_set, g_strdup (key));
      g_ptr_array_add (reenabled, g_strdup (key));
    }

  /* Insert before recursing so a dependency cycle cannot loop forever. */
  g_hash_table_add (enabled, g_strdup (key));

  for (guint i = 0; i < mod->required->len; i++)
    include_mod (pack, enabled, disabled, missing, missing_set,
                 reenabled, reenabled_set,
                 g_ptr_array_index (mod->required, i));
}

GPtrArray *
cn_deps_resolve_full (CnPack *pack,
                      GPtrArray *groups,
                      GPtrArray *mods,
                      GPtrArray *disabled,
                      GPtrArray **missing,
                      GPtrArray **reenabled)
{
  GPtrArray *result = g_ptr_array_new_with_free_func (g_free);
  GPtrArray *missing_result = g_ptr_array_new_with_free_func (g_free);
  GPtrArray *reenabled_result = g_ptr_array_new_with_free_func (g_free);
  GHashTable *enabled = g_hash_table_new_full (g_str_hash, g_str_equal,
                                               g_free, NULL);
  GHashTable *disabled_set = g_hash_table_new_full (g_str_hash, g_str_equal,
                                                    g_free, NULL);
  GHashTable *missing_set = g_hash_table_new_full (g_str_hash, g_str_equal,
                                                   g_free, NULL);
  GHashTable *reenabled_set = g_hash_table_new_full (g_str_hash, g_str_equal,
                                                     g_free, NULL);

  for (guint i = 0; disabled != NULL && i < disabled->len; i++)
    g_hash_table_add (disabled_set,
                      g_strdup (g_ptr_array_index (disabled, i)));

  if (missing != NULL)
    *missing = missing_result;
  else
    g_ptr_array_unref (missing_result);

  if (reenabled != NULL)
    *reenabled = reenabled_result;
  else
    g_ptr_array_unref (reenabled_result);

  if (pack != NULL)
    {
      GPtrArray *missing_target = missing != NULL
                                    ? missing_result
                                    : g_ptr_array_new_with_free_func (g_free);
      GPtrArray *reenabled_target = reenabled != NULL
                                      ? reenabled_result
                                      : g_ptr_array_new_with_free_func (g_free);

      for (guint i = 0; i < pack->mods->len; i++)
        {
          CnPackMod *mod = g_ptr_array_index (pack->mods, i);
          gboolean explicit_mod = str_array_contains (mods, mod->key);
          gboolean selected = FALSE;

          if (mod->role == CN_ROLE_CORE)
            selected = TRUE;
          else if (mod->group == NULL || *mod->group == '\0')
            selected = mod->default_enabled;
          else if (str_array_contains (groups, mod->group))
            selected = mod->default_enabled || explicit_mod;

          if (explicit_mod)
            selected = TRUE;

          if (selected && mod->role != CN_ROLE_CORE && !explicit_mod &&
              g_hash_table_contains (disabled_set, mod->key))
            selected = FALSE;

          if (selected)
            include_mod (pack, enabled, disabled_set, missing_target,
                         missing_set, reenabled_target, reenabled_set,
                         mod->key);
        }

      /* Deterministic output in manifest order. */
      for (guint i = 0; i < pack->mods->len; i++)
        {
          CnPackMod *mod = g_ptr_array_index (pack->mods, i);

          if (g_hash_table_contains (enabled, mod->key))
            g_ptr_array_add (result, g_strdup (mod->key));
        }

      if (missing == NULL)
        g_ptr_array_unref (missing_target);

      if (reenabled == NULL)
        g_ptr_array_unref (reenabled_target);
    }

  g_hash_table_destroy (reenabled_set);
  g_hash_table_destroy (missing_set);
  g_hash_table_destroy (disabled_set);
  g_hash_table_destroy (enabled);

  return result;
}

GPtrArray *
cn_deps_resolve (CnPack *pack,
                 GPtrArray *groups,
                 GPtrArray *mods,
                 GPtrArray **missing)
{
  return cn_deps_resolve_full (pack, groups, mods, NULL, missing, NULL);
}


static gboolean
requires_recursive (CnPack *pack,
                    const gchar *from,
                    const gchar *target,
                    GHashTable *visited)
{
  if (from == NULL || g_hash_table_contains (visited, from))
    return FALSE;

  g_hash_table_add (visited, g_strdup (from));

  CnPackMod *mod = cn_pack_find_mod (pack, from);

  if (mod == NULL)
    return FALSE;

  for (guint i = 0; i < mod->required->len; i++)
    {
      const gchar *dependency = g_ptr_array_index (mod->required, i);

      if (g_strcmp0 (dependency, target) == 0)
        return TRUE;

      if (requires_recursive (pack, dependency, target, visited))
        return TRUE;
    }

  return FALSE;
}

gboolean
cn_deps_requires (CnPack *pack, const gchar *from, const gchar *key)
{
  if (pack == NULL || from == NULL || key == NULL ||
      g_strcmp0 (from, key) == 0)
    return FALSE;

  GHashTable *visited = g_hash_table_new_full (g_str_hash, g_str_equal,
                                               g_free, NULL);
  gboolean result = requires_recursive (pack, from, key, visited);
  g_hash_table_destroy (visited);

  return result;
}

GPtrArray *
cn_deps_dependents (CnPack *pack, const gchar *key, GPtrArray *enabled)
{
  GPtrArray *result = g_ptr_array_new_with_free_func (g_free);

  if (pack == NULL || key == NULL || enabled == NULL)
    return result;

  for (guint i = 0; i < enabled->len; i++)
    {
      const gchar *candidate = g_ptr_array_index (enabled, i);

      if (g_strcmp0 (candidate, key) == 0)
        continue;

      if (cn_deps_requires (pack, candidate, key))
        g_ptr_array_add (result, g_strdup (candidate));
    }

  return result;
}
