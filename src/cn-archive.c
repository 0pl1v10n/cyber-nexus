#define _DEFAULT_SOURCE

#include "cn-archive.h"

#include "cn-util.h"
#include "config.h"

#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef HAVE_LIBARCHIVE
#include <archive.h>
#include <archive_entry.h>
#endif

#define CN_ARCHIVE_MAX_ENTRIES 500000
#define CN_ARCHIVE_MAX_BYTES (200ULL * 1024ULL * 1024ULL * 1024ULL)

/* ------------------------------------------------------------------------- */
/* Paths and files                                                           */
/* ------------------------------------------------------------------------- */

static gboolean
safe_relative_path (const gchar *path)
{
  if (path == NULL || *path == '\0')
    return FALSE;

  if (g_path_is_absolute (path) || strchr (path, '\\') != NULL)
    return FALSE;

  gchar **parts = g_strsplit (path, "/", -1);
  gboolean ok = TRUE;

  for (guint i = 0; parts[i] != NULL; i++)
    {
      if (g_strcmp0 (parts[i], "..") == 0)
        {
          ok = FALSE;
          break;
        }
    }

  g_strfreev (parts);
  return ok;
}

static gchar *
normalise_relative (const gchar *path)
{
  if (path == NULL)
    return NULL;

  gchar *copy = g_strdup (path);
  g_strdelimit (copy, "\\", '/');

  const gchar *start = copy;

  while (start[0] == '.' && start[1] == '/')
    start += 2;

  if (start != copy)
    memmove (copy, start, strlen (start) + 1);

  return copy;
}

gboolean
cn_remove_tree (const gchar *path)
{
  if (path == NULL || !g_file_test (path, G_FILE_TEST_EXISTS))
    return TRUE;

  GStatBuf st;

  if (g_lstat (path, &st) != 0)
    return FALSE;

  if (!S_ISDIR (st.st_mode) || S_ISLNK (st.st_mode))
    return g_remove (path) == 0;

  GDir *dir = g_dir_open (path, 0, NULL);

  if (dir == NULL)
    return FALSE;

  gboolean ok = TRUE;
  const gchar *name;

  while ((name = g_dir_read_name (dir)) != NULL)
    {
      gchar *child = g_build_filename (path, name, NULL);

      if (!cn_remove_tree (child))
        ok = FALSE;

      g_free (child);
    }

  g_dir_close (dir);

  if (ok)
    ok = g_rmdir (path) == 0;

  return ok;
}

static gboolean
copy_regular_file (const gchar *source, const gchar *dest, GError **error)
{
  gchar *parent = g_path_get_dirname (dest);

  if (g_mkdir_with_parents (parent, 0755) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create '%s'", parent);
      g_free (parent);
      return FALSE;
    }

  g_free (parent);

  GFile *from = g_file_new_for_path (source);
  GFile *to = g_file_new_for_path (dest);
  gboolean ok = g_file_copy (from, to,
                             G_FILE_COPY_OVERWRITE |
                             G_FILE_COPY_NOFOLLOW_SYMLINKS,
                             NULL, NULL, NULL, error);

  if (ok)
    {
      GStatBuf st;

      if (g_stat (source, &st) == 0)
        g_chmod (dest, st.st_mode & 0777);
    }

  g_object_unref (from);
  g_object_unref (to);
  return ok;
}

static gboolean
copy_tree (const gchar *source, const gchar *dest, GError **error)
{
  GStatBuf st;

  if (g_lstat (source, &st) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot read '%s'", source);
      return FALSE;
    }

  if (S_ISLNK (st.st_mode))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "Refusing to copy symlink '%s'", source);
      return FALSE;
    }

  if (S_ISDIR (st.st_mode))
    {
      if (g_mkdir_with_parents (dest, 0755) != 0)
        {
          g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                       "Cannot create '%s'", dest);
          return FALSE;
        }

      GDir *dir = g_dir_open (source, 0, error);

      if (dir == NULL)
        return FALSE;

      gboolean ok = TRUE;
      const gchar *name;

      while (ok && (name = g_dir_read_name (dir)) != NULL)
        {
          gchar *from = g_build_filename (source, name, NULL);
          gchar *to = g_build_filename (dest, name, NULL);

          ok = copy_tree (from, to, error);

          g_free (from);
          g_free (to);
        }

      g_dir_close (dir);
      return ok;
    }

  if (S_ISREG (st.st_mode))
    return copy_regular_file (source, dest, error);

  /* Device nodes, sockets and fifos never belong in a mod. */
  return TRUE;
}

/* ------------------------------------------------------------------------- */
/* Extraction                                                                */
/* ------------------------------------------------------------------------- */

#ifdef HAVE_LIBARCHIVE
static gboolean
copy_archive_entry (struct archive *archive,
                    const gchar *target,
                    GError **error)
{
  gchar *parent = g_path_get_dirname (target);

  if (g_mkdir_with_parents (parent, 0755) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create '%s'", parent);
      g_free (parent);
      return FALSE;
    }

  g_free (parent);

  gint fd = g_open (target, O_WRONLY | O_CREAT | O_TRUNC, 0600);

  if (fd < 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create '%s'", target);
      return FALSE;
    }

  guchar buffer[64 * 1024];
  gboolean ok = TRUE;

  for (;;)
    {
      la_ssize_t read = archive_read_data (archive, buffer, sizeof (buffer));

      if (read == 0)
        break;

      if (read < 0)
        {
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Cannot read archive entry: %s",
                       archive_error_string (archive));
          ok = FALSE;
          break;
        }

      gssize written = 0;

      while (written < read)
        {
          ssize_t chunk = write (fd, buffer + written,
                                 (size_t) (read - written));

          if (chunk < 0)
            {
              if (errno == EINTR)
                continue;

              g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                           "Cannot write '%s'", target);
              ok = FALSE;
              break;
            }

          written += chunk;
        }

      if (!ok)
        break;
    }

  if (close (fd) != 0 && ok)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot close '%s'", target);
      ok = FALSE;
    }

  if (!ok)
    g_remove (target);

  return ok;
}
#endif

gboolean
cn_archive_extract (const gchar *archive_path,
                    const gchar *dest,
                    GError **error)
{
#ifdef HAVE_LIBARCHIVE
  if (archive_path == NULL || dest == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "Archive path and destination are required");
      return FALSE;
    }

  if (g_mkdir_with_parents (dest, 0755) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create '%s'", dest);
      return FALSE;
    }

  struct archive *archive = archive_read_new ();
  archive_read_support_filter_all (archive);
  archive_read_support_format_all (archive);

  if (archive_read_open_filename (archive, archive_path, 64 * 1024) != ARCHIVE_OK)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Cannot open archive '%s': %s", archive_path,
                   archive_error_string (archive));
      archive_read_free (archive);
      return FALSE;
    }

  gboolean ok = TRUE;
  guint entries = 0;
  guint64 total = 0;
  struct archive_entry *entry;

  while (ok && archive_read_next_header (archive, &entry) == ARCHIVE_OK)
    {
      const gchar *raw = archive_entry_pathname_utf8 (entry);

      if (raw == NULL)
        raw = archive_entry_pathname (entry);

      gchar *relative = normalise_relative (raw);

      if (relative == NULL || *relative == '\0' ||
          g_strcmp0 (relative, ".") == 0)
        {
          g_free (relative);
          archive_read_data_skip (archive);
          continue;
        }

      if (!safe_relative_path (relative))
        {
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                       "Refusing unsafe archive path '%s'", relative);
          g_free (relative);
          ok = FALSE;
          break;
        }

      entries++;

      if (entries > CN_ARCHIVE_MAX_ENTRIES)
        {
          g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                               "Archive has too many entries");
          g_free (relative);
          ok = FALSE;
          break;
        }

      gint64 size = archive_entry_size (entry);

      if (size > 0)
        total += (guint64) size;

      if (total > CN_ARCHIVE_MAX_BYTES)
        {
          g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                               "Archive expands beyond the size limit");
          g_free (relative);
          ok = FALSE;
          break;
        }

      gchar *target = g_build_filename (dest, relative, NULL);
      mode_t type = archive_entry_filetype (entry);
      mode_t mode = archive_entry_perm (entry) & 0777;

      if (type == AE_IFDIR)
        {
          if (g_mkdir_with_parents (target, 0755) != 0)
            {
              g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                           "Cannot create '%s'", target);
              ok = FALSE;
            }
        }
      else if (type == AE_IFREG)
        {
          ok = copy_archive_entry (archive, target, error);

          if (ok && mode != 0)
            g_chmod (target, mode);
        }
      else
        {
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                       "Refusing non-regular archive entry '%s'", relative);
          ok = FALSE;
        }

      g_free (target);
      g_free (relative);
      archive_read_data_skip (archive);
    }

  if (ok)
    {
      int status = archive_read_free (archive);

      if (status != ARCHIVE_OK && error != NULL && *error == NULL)
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                             "Archive finished with an error");
      else
        return TRUE;
    }
  else
    {
      archive_read_free (archive);
    }

  return FALSE;
#else
  (void) archive_path;
  (void) dest;
  g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                       "Built without libarchive; archive installs are "
                       "unavailable");
  return FALSE;
#endif
}

gchar *
cn_archive_extract_temp (const gchar *archive_path, GError **error)
{
  gchar *base = g_build_filename (g_get_user_data_dir (), "cyber-nexus", "tmp",
                                  NULL);

  if (g_mkdir_with_parents (base, 0755) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create '%s'", base);
      g_free (base);
      return NULL;
    }

  gchar *template = g_build_filename (base, "extract-XXXXXX", NULL);
  gchar *dir = g_mkdtemp (template);

  if (dir == NULL)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create a temporary directory");
      g_free (template);
      g_free (base);
      return NULL;
    }

  gchar *result = g_strdup (dir);
  g_free (template);
  g_free (base);

  if (!cn_archive_extract (archive_path, result, error))
    {
      cn_remove_tree (result);
      g_free (result);
      return NULL;
    }

  return result;
}

/* ------------------------------------------------------------------------- */
/* Layout detection                                                          */
/* ------------------------------------------------------------------------- */

static const gchar *layout_markers[] = {
  "archive",
  "r6",
  "bin",
  "red4ext",
  "mods",
  NULL,
};

static gboolean
has_layout_marker (const gchar *dir)
{
  for (guint i = 0; layout_markers[i] != NULL; i++)
    {
      gchar *path = g_build_filename (dir, layout_markers[i], NULL);
      gboolean found = g_file_test (path, G_FILE_TEST_IS_DIR);
      g_free (path);

      if (found)
        return TRUE;
    }

  return FALSE;
}

static gchar *
search_layout (const gchar *dir, guint depth)
{
  if (depth > 3)
    return NULL;

  if (has_layout_marker (dir))
    return g_strdup (dir);

  gchar *gamedata = g_build_filename (dir, "gamedata", NULL);

  if (g_file_test (gamedata, G_FILE_TEST_IS_DIR))
    {
      if (has_layout_marker (gamedata))
        return gamedata;

      gchar *nested = search_layout (gamedata, depth + 1);

      if (nested != NULL)
        {
          g_free (gamedata);
          return nested;
        }
    }

  g_free (gamedata);

  GDir *children = g_dir_open (dir, 0, NULL);

  if (children == NULL)
    return NULL;

  const gchar *name;
  gchar *result = NULL;

  while (result == NULL && (name = g_dir_read_name (children)) != NULL)
    {
      gchar *child = g_build_filename (dir, name, NULL);

      if (g_file_test (child, G_FILE_TEST_IS_DIR))
        result = search_layout (child, depth + 1);

      g_free (child);
    }

  g_dir_close (children);
  return result;
}

gchar *
cn_archive_detect_root (const gchar *root)
{
  if (root == NULL)
    return NULL;

  return search_layout (root, 0);
}

/* ------------------------------------------------------------------------- */
/* FOMOD defaults                                                            */
/* ------------------------------------------------------------------------- */

typedef struct
{
  gchar *source;
  gchar *destination;
  gboolean folder;
} FomodEntry;

typedef struct
{
  gchar *name;
  gchar *type;
  GPtrArray *entries;
} FomodPlugin;

typedef struct
{
  gchar *type;
  GPtrArray *plugins;
} FomodGroup;

typedef struct
{
  GPtrArray *required;
  GPtrArray *groups;
  FomodGroup *group;
  FomodPlugin *plugin;
  GString *type_text;
  gboolean in_type;
  gboolean in_required;
} FomodSelection;

static void
fomod_entry_free (FomodEntry *entry)
{
  if (entry == NULL)
    return;

  g_free (entry->source);
  g_free (entry->destination);
  g_free (entry);
}

static void
fomod_plugin_free (FomodPlugin *plugin)
{
  if (plugin == NULL)
    return;

  g_free (plugin->name);
  g_free (plugin->type);
  g_ptr_array_unref (plugin->entries);
  g_free (plugin);
}

static void
fomod_group_free (FomodGroup *group)
{
  if (group == NULL)
    return;

  g_free (group->type);
  g_ptr_array_unref (group->plugins);
  g_free (group);
}

static void
fomod_selection_free (FomodSelection *selection)
{
  if (selection == NULL)
    return;

  g_ptr_array_unref (selection->required);
  g_ptr_array_unref (selection->groups);
  g_string_free (selection->type_text, TRUE);
  g_free (selection);
}

static const gchar *
attribute (const gchar **names, const gchar **values, const gchar *name)
{
  for (guint i = 0; names[i] != NULL; i++)
    {
      if (g_strcmp0 (names[i], name) == 0)
        return values[i];
    }

  return NULL;
}

static void
fomod_start (GMarkupParseContext *context,
             const gchar *element,
             const gchar **names,
             const gchar **values,
             gpointer user_data,
             GError **error)
{
  (void) context;
  (void) error;

  FomodSelection *selection = user_data;

  if (g_strcmp0 (element, "requiredInstallFiles") == 0)
    {
      selection->in_required = TRUE;
    }
  else if (g_strcmp0 (element, "group") == 0 && selection->group == NULL)
    {
      selection->group = g_new0 (FomodGroup, 1);
      selection->group->type = g_strdup (attribute (names, values, "type"));
      selection->group->plugins = g_ptr_array_new_with_free_func (
        (GDestroyNotify) fomod_plugin_free);
      g_ptr_array_add (selection->groups, selection->group);
    }
  else if (g_strcmp0 (element, "plugin") == 0 && selection->group != NULL &&
           selection->plugin == NULL)
    {
      selection->plugin = g_new0 (FomodPlugin, 1);
      selection->plugin->name = g_strdup (attribute (names, values, "name"));
      selection->plugin->entries = g_ptr_array_new_with_free_func (
        (GDestroyNotify) fomod_entry_free);
      g_ptr_array_add (selection->group->plugins, selection->plugin);
    }
  else if (g_strcmp0 (element, "typeDescriptor") == 0)
    {
      /* Marker; the child <type> carries the value. */
    }
  else if (g_strcmp0 (element, "type") == 0 && selection->plugin != NULL &&
           selection->plugin->type == NULL)
    {
      /* Standard FOMOD: <typeDescriptor><type name="Recommended"/></...>.
       * Some installers put the value in text instead. */
      const gchar *type_name = attribute (names, values, "name");

      if (type_name != NULL && *type_name != '\0')
        {
          selection->plugin->type = g_strdup (type_name);
        }
      else
        {
          selection->in_type = TRUE;
          g_string_truncate (selection->type_text, 0);
        }
    }
  else if ((g_strcmp0 (element, "file") == 0 ||
            g_strcmp0 (element, "folder") == 0))
    {
      const gchar *source = attribute (names, values, "source");
      const gchar *destination = attribute (names, values, "destination");

      if (source == NULL || *source == '\0')
        return;

      FomodEntry *entry = g_new0 (FomodEntry, 1);
      entry->source = normalise_relative (source);
      entry->destination = g_strdup (destination != NULL ? destination : "");
      entry->folder = g_strcmp0 (element, "folder") == 0;

      if (selection->in_required)
        {
          g_ptr_array_add (selection->required, entry);
        }
      else if (selection->plugin != NULL)
        {
          g_ptr_array_add (selection->plugin->entries, entry);
        }
      else
        {
          fomod_entry_free (entry);
        }
    }
}

static void
fomod_end (GMarkupParseContext *context,
           const gchar *element,
           gpointer user_data,
           GError **error)
{
  (void) context;
  (void) error;

  FomodSelection *selection = user_data;

  if (g_strcmp0 (element, "type") == 0 && selection->in_type)
    {
      selection->in_type = FALSE;

      if (selection->plugin != NULL && selection->plugin->type == NULL)
        selection->plugin->type = g_strdup (selection->type_text->str);
    }
  else if (g_strcmp0 (element, "plugin") == 0)
    {
      selection->plugin = NULL;
    }
  else if (g_strcmp0 (element, "group") == 0)
    {
      selection->group = NULL;
    }
  else if (g_strcmp0 (element, "requiredInstallFiles") == 0)
    {
      selection->in_required = FALSE;
    }
}

static void
fomod_text (GMarkupParseContext *context,
            const gchar *text,
            gsize length,
            gpointer user_data,
            GError **error)
{
  (void) context;
  (void) error;

  FomodSelection *selection = user_data;

  if (selection->in_type)
    g_string_append_len (selection->type_text, text, (gssize) length);
}

static FomodSelection *
fomod_parse (const gchar *path, GError **error)
{
  gchar *contents = NULL;

  if (!g_file_get_contents (path, &contents, NULL, error))
    return NULL;

  FomodSelection *selection = g_new0 (FomodSelection, 1);
  selection->required = g_ptr_array_new_with_free_func (
    (GDestroyNotify) fomod_entry_free);
  selection->groups = g_ptr_array_new_with_free_func (
    (GDestroyNotify) fomod_group_free);
  selection->type_text = g_string_new (NULL);

  GMarkupParser parser = {
    .start_element = fomod_start,
    .end_element = fomod_end,
    .text = fomod_text,
  };
  GMarkupParseContext *context = g_markup_parse_context_new (
    &parser, G_MARKUP_TREAT_CDATA_AS_TEXT, selection, NULL);

  gboolean ok = g_markup_parse_context_parse (context, contents, -1, error) &&
                g_markup_parse_context_end_parse (context, error);

  g_markup_parse_context_free (context);
  g_free (contents);

  if (!ok)
    {
      fomod_selection_free (selection);
      return NULL;
    }

  return selection;
}

static gboolean
plugin_is_recommended (FomodPlugin *plugin)
{
  return plugin->type != NULL &&
         g_ascii_strcasecmp (plugin->type, "Recommended") == 0;
}

static void
apply_fomod_entry (GPtrArray *selected, FomodEntry *entry)
{
  g_ptr_array_add (selected, entry);
}

static GPtrArray *
fomod_selection_entries (FomodSelection *selection)
{
  GPtrArray *selected = g_ptr_array_new ();

  for (guint i = 0; i < selection->required->len; i++)
    g_ptr_array_add (selected, g_ptr_array_index (selection->required, i));

  for (guint i = 0; i < selection->groups->len; i++)
    {
      FomodGroup *group = g_ptr_array_index (selection->groups, i);
      gboolean any_recommended = FALSE;
      gboolean all = group->type != NULL &&
                     g_ascii_strcasecmp (group->type, "SelectAll") == 0;

      for (guint j = 0; j < group->plugins->len; j++)
        {
          FomodPlugin *plugin = g_ptr_array_index (group->plugins, j);

          if (plugin_is_recommended (plugin))
            any_recommended = TRUE;
        }

      for (guint j = 0; j < group->plugins->len; j++)
        {
          FomodPlugin *plugin = g_ptr_array_index (group->plugins, j);
          gboolean take = all || plugin_is_recommended (plugin);

          if (!take && !any_recommended &&
              (g_ascii_strcasecmp (group->type != NULL ? group->type : "",
                                   "SelectExactlyOne") == 0 ||
               g_ascii_strcasecmp (group->type != NULL ? group->type : "",
                                   "SelectAtLeastOne") == 0))
            take = j == 0;

          if (!take)
            continue;

          for (guint k = 0; k < plugin->entries->len; k++)
            apply_fomod_entry (selected, g_ptr_array_index (plugin->entries, k));
        }
    }

  return selected;
}

static gboolean
copy_mapped_entry (const gchar *entry_source,
                   const gchar *entry_destination,
                   const gchar *base,
                   const gchar *dest_root,
                   gboolean folder,
                   GError **error)
{
  gchar *relative = normalise_relative (entry_source);

  if (relative == NULL || !safe_relative_path (relative))
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                   "FOMOD references an unsafe source path");
      g_free (relative);
      return FALSE;
    }

  gchar *source = g_build_filename (base, relative, NULL);
  g_free (relative);

  if (!g_file_test (source, G_FILE_TEST_EXISTS))
    {
      /* Some installers use paths relative to gamedata rather than the archive
       * root. Try the layout root as a fallback. */
      gchar *gamedata = g_build_filename (base, "gamedata", NULL);
      gchar *alternative = g_build_filename (gamedata, entry_source, NULL);
      g_free (gamedata);

      if (g_file_test (alternative, G_FILE_TEST_EXISTS))
        {
          g_free (source);
          source = alternative;
        }
      else
        {
          g_free (alternative);
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                       "FOMOD source is missing: %s", entry_source);
          g_free (source);
          return FALSE;
        }
    }

  gchar *relative_dest = normalise_relative (entry_destination);
  gchar *dest = NULL;

  if (relative_dest == NULL || *relative_dest == '\0' ||
      g_strcmp0 (relative_dest, ".") == 0)
    dest = g_strdup (dest_root);
  else
    {
      if (!safe_relative_path (relative_dest))
        {
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                       "FOMOD references an unsafe destination path");
          g_free (relative_dest);
          g_free (source);
          return FALSE;
        }

      dest = g_build_filename (dest_root, relative_dest, NULL);
    }

  gboolean ok;

  if (folder)
    ok = copy_tree (source, dest, error);
  else
    ok = copy_regular_file (source, dest, error);

  g_free (dest);
  g_free (relative_dest);
  g_free (source);
  return ok;
}

static gboolean
fomod_apply (const gchar *config_path,
             const gchar *source_root,
             const gchar *dest_root,
             gboolean *applied,
             GError **error)
{
  *applied = FALSE;

  FomodSelection *selection = fomod_parse (config_path, error);

  if (selection == NULL)
    return FALSE;

  GPtrArray *selected = fomod_selection_entries (selection);

  for (guint i = 0; i < selected->len; i++)
    {
      FomodEntry *entry = g_ptr_array_index (selected, i);

      if (!copy_mapped_entry (entry->source, entry->destination, source_root,
                              dest_root, entry->folder, error))
        {
          g_ptr_array_unref (selected);
          fomod_selection_free (selection);
          return FALSE;
        }

      *applied = TRUE;
    }

  g_ptr_array_unref (selected);
  fomod_selection_free (selection);
  return TRUE;
}

/* ------------------------------------------------------------------------- */
/* Install                                                                   */
/* ------------------------------------------------------------------------- */

static gchar *
sanitise_folder_name (const gchar *name)
{
  if (name == NULL || *name == '\0')
    return g_strdup ("Nexus Mod");

  GString *out = g_string_new (NULL);

  for (const gchar *p = name; *p != '\0'; p++)
    {
      if (*p == '/' || *p == '\\' || *p == ':' || g_ascii_iscntrl (*p))
        g_string_append_c (out, '_');
      else
        g_string_append_c (out, *p);
    }

  gchar *result = g_strstrip (g_string_free (out, FALSE));

  if (*result == '\0')
    {
      g_free (result);
      return g_strdup ("Nexus Mod");
    }

  return result;
}

static void
write_meta_ini (const gchar *folder, const CnArchiveIdentity *identity)
{
  gchar *path = g_build_filename (folder, "meta.ini", NULL);

  if (g_file_test (path, G_FILE_TEST_EXISTS))
    {
      g_free (path);
      return;
    }

  gchar *contents = g_strdup_printf (
    "[General]\n"
    "modid=%" G_GINT64_FORMAT "\n"
    "fileid=%" G_GINT64_FORMAT "\n"
    "nexusname=%s\n"
    "version=%s\n"
    "author=%s\n",
    identity->mod_id,
    identity->file_id,
    identity->nexus_name != NULL ? identity->nexus_name
                                 : (identity->name != NULL ? identity->name
                                                           : ""),
    identity->version != NULL ? identity->version : "",
    identity->author != NULL ? identity->author : "");

  g_file_set_contents (path, contents, -1, NULL);
  g_free (contents);
  g_free (path);
}

gboolean
cn_archive_install_ex (const gchar *archive,
                       const gchar *mods_root,
                       const CnArchiveIdentity *identity,
                       gboolean replace_existing,
                       gchar **installed_path,
                       GError **error)
{
  if (archive == NULL || mods_root == NULL || identity == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "Archive, mods folder and identity are required");
      return FALSE;
    }

  gchar *temporary = cn_archive_extract_temp (archive, error);

  if (temporary == NULL)
    return FALSE;

  gchar *layout = cn_archive_detect_root (temporary);
  const gchar *source_root = layout != NULL ? layout : temporary;

  gchar *folder_name = sanitise_folder_name (identity->name);

  if (g_mkdir_with_parents (mods_root, 0755) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create '%s'", mods_root);
      g_free (folder_name);
      g_free (layout);
      cn_remove_tree (temporary);
      g_free (temporary);
      return FALSE;
    }

  gchar *destination = g_build_filename (mods_root, folder_name, NULL);

  if (g_file_test (destination, G_FILE_TEST_EXISTS))
    {
      if (!replace_existing)
        {
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_EXISTS,
                       "'%s' is already installed", destination);
          g_free (destination);
          g_free (folder_name);
          g_free (layout);
          cn_remove_tree (temporary);
          g_free (temporary);
          return FALSE;
        }

      if (!cn_remove_tree (destination))
        {
          g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                       "Cannot replace existing '%s'", destination);
          g_free (destination);
          g_free (folder_name);
          g_free (layout);
          cn_remove_tree (temporary);
          g_free (temporary);
          return FALSE;
        }

      g_info ("Replacing existing mod folder %s", destination);
    }

  if (g_mkdir_with_parents (destination, 0755) != 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Cannot create '%s'", destination);
      g_free (destination);
      g_free (folder_name);
      g_free (layout);
      cn_remove_tree (temporary);
      g_free (temporary);
      return FALSE;
    }

  gchar *config = g_build_filename (temporary, "fomod", "ModuleConfig.xml",
                                    NULL);
  gboolean applied = FALSE;
  gboolean ok = TRUE;

  if (g_file_test (config, G_FILE_TEST_IS_REGULAR))
    ok = fomod_apply (config, temporary, destination, &applied, error);
  else
    {
      gchar *layout_config = g_build_filename (source_root, "fomod",
                                               "ModuleConfig.xml", NULL);

      if (g_file_test (layout_config, G_FILE_TEST_IS_REGULAR))
        ok = fomod_apply (layout_config, source_root, destination, &applied,
                          error);

      g_free (layout_config);
    }

  g_free (config);

  if (ok && !applied)
    ok = copy_tree (source_root, destination, error);

  if (ok)
    write_meta_ini (destination, identity);

  if (ok)
    {
      if (installed_path != NULL)
        *installed_path = g_strdup (destination);
    }
  else
    {
      cn_remove_tree (destination);
    }

  g_free (destination);
  g_free (folder_name);
  g_free (layout);
  cn_remove_tree (temporary);
  g_free (temporary);

  return ok;
}

gboolean
cn_archive_install (const gchar *archive,
                    const gchar *mods_root,
                    const CnArchiveIdentity *identity,
                    gchar **installed_path,
                    GError **error)
{
  return cn_archive_install_ex (archive, mods_root, identity, FALSE,
                                installed_path, error);
}
