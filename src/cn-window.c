#include "cn-window.h"

#include "config.h"

#include "cn-archive.h"
#include "cn-deps.h"
#include "cn-deploy.h"
#include "cn-download.h"
#include "cn-install.h"
#include "cn-log.h"
#include "cn-mods.h"
#include "cn-nexus.h"
#include "cn-overlay.h"
#include "cn-pack.h"
#include "cn-provider.h"
#include "cn-selection.h"
#include "cn-settings.h"
#include "cn-steam.h"
#include "cn-store.h"
#include "cn-theme.h"
#include "cn-updates.h"

#include <glib/gstdio.h>

#ifdef HAVE_LIBSOUP
#include <libsoup/soup.h>
#endif

/* File browser columns */
enum
{
  FCOL_NAME,
  FCOL_AUTHOR,
  FCOL_VERSION,
  FCOL_SOURCE,
  FCOL_SIZE,
  FCOL_COUNT
};

/* Pack selection columns */
enum
{
  PCOL_ENABLED,
  PCOL_NAME,
  PCOL_ROLE,
  PCOL_GROUP,
  PCOL_STATUS,
  PCOL_DEPS,
  PCOL_KEY,
  PCOL_IS_GROUP,
  PCOL_TOGGLEABLE,
  PCOL_COUNT
};

/* Download queue columns */
enum
{
  DCOL_NAME,
  DCOL_STATUS,
  DCOL_PROGRESS,
  DCOL_COUNT
};

struct _CnWindow
{
  GtkApplicationWindow parent;

  GtkWidget *stack;
  GtkWidget *sidebar_list;
  GtkWidget *lbl_side_account;

  /* Dashboard */
  GtkWidget *lbl_library;
  GtkWidget *lbl_game;
  GtkWidget *lbl_build;
  GtkWidget *lbl_pack;
  GtkWidget *lbl_pack_detail;
  GtkWidget *lbl_compat;
  GtkWidget *lbl_playstyle;
  GtkWidget *lbl_selection;
  GtkWidget *lbl_mods_dir;
  GtkWidget *lbl_counts;
  GtkWidget *lbl_deploy;
  GtkWidget *lbl_journal;
  GtkWidget *lbl_play_state;
  GtkWidget *btn_deploy;
  GtkWidget *btn_verify;
  GtkWidget *btn_undeploy;
  GtkWidget *btn_play;
  GtkWidget *btn_play_hero;
  guint play_timer;
  guint play_launch_timer;
  gint64 play_launch_until;

  /* Pack selection */
  GtkTreeStore *pack_store;
  GtkWidget *pack_view;
  GtkWidget *pack_counts;
  GtkWidget *playstyle_combo;
  gboolean updating_combo;

  /* Files on disk */
  GtkListStore *files_store;
  GtkTreeModelFilter *files_filter;
  GtkWidget *files_view;
  GtkWidget *files_search;
  GtkWidget *lbl_files_count;

  /* Profiles */
  GtkWidget *profiles_list;
  GtkWidget *providers_box;

  /* Downloads */
  GtkListStore *download_store;
  GtkWidget *download_view;
  GtkWidget *lbl_download_dir;
  GtkWidget *btn_open_downloads;
  GtkWidget *downloads_stack;

  /* Nexus store */
  GtkWidget *store_gate_stack;
  GtkWidget *store_list;
  GtkWidget *store_search;
  GtkWidget *store_sort;
  GtkWidget *store_status;
  GtkWidget *store_spinner;
  GtkWidget *store_load_more;
  GPtrArray *store_mods;
  gchar *store_query;
  gchar *store_sort_key;
  guint store_offset;
  gboolean store_loaded;
  gboolean store_loading;

  /* Updates */
  GtkWidget *lbl_updates_installed;
  GtkWidget *lbl_updates_published;
  GtkWidget *lbl_updates_state;
  GtkWidget *lbl_pack_update;
  GtkWidget *lbl_mod_updates;
  GtkWidget *lbl_app_update;
  GtkWidget *btn_check_updates;
  GtkWidget *btn_check_pack;
  GtkWidget *btn_install_pack;
  GtkWidget *btn_check_mods;
  GtkWidget *btn_check_app;
  GtkWidget *btn_open_release;
  GtkWidget *btn_open_log;
  GtkWidget *app_update_bar;
  GtkWidget *lbl_app_update_bar;
  gchar *app_release_url;
  gboolean app_check_running;
  guint app_check_timeout;

  /* Account/settings */
  GtkWidget *lbl_account;
  GtkWidget *btn_signin;
  GtkWidget *btn_signout;
  GtkWidget *entry_client_id;
  GtkWidget *entry_api_key;
  GtkWidget *entry_pack_url;
  GtkWidget *entry_github_repo;

  /* Model */
  CnSteamGame *game;
  CnPack *pack;
  CnSelection *selection;
  GPtrArray *mods;
  gchar *mods_dir;
};

G_DEFINE_TYPE (CnWindow, cn_window, GTK_TYPE_APPLICATION_WINDOW)

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

static gchar *
format_size (guint64 bytes)
{
  const gchar *units[] = { "B", "KB", "MB", "GB", "TB", NULL };
  gdouble value = (gdouble) bytes;
  guint unit = 0;

  while (value >= 1024.0 && units[unit + 1] != NULL)
    {
      value /= 1024.0;
      unit++;
    }

  if (unit == 0)
    return g_strdup_printf ("%" G_GUINT64_FORMAT " B", bytes);

  return g_strdup_printf ("%.1f %s", value, units[unit]);
}

static GtkWidget *
grid_add_pair (GtkGrid *grid, gint row, const gchar *key, const gchar *value)
{
  GtkWidget *key_label = gtk_label_new (key);
  gtk_widget_set_halign (key_label, GTK_ALIGN_START);
  gtk_widget_set_valign (key_label, GTK_ALIGN_START);
  gtk_style_context_add_class (gtk_widget_get_style_context (key_label),
                               "dim-label");

  GtkWidget *value_label = gtk_label_new (value);
  gtk_label_set_xalign (GTK_LABEL (value_label), 0.0f);
  gtk_label_set_selectable (GTK_LABEL (value_label), TRUE);
  gtk_label_set_line_wrap (GTK_LABEL (value_label), TRUE);

  gtk_grid_attach (grid, key_label, 0, row, 1, 1);
  gtk_grid_attach (grid, value_label, 1, row, 1, 1);

  return value_label;
}

static GtkWidget *
make_page_box (void)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 14);
  gtk_style_context_add_class (gtk_widget_get_style_context (box), "cn-page");
  return box;
}

static GtkWidget *
make_title (const gchar *text)
{
  GtkWidget *label = gtk_label_new (text);
  gtk_widget_set_halign (label, GTK_ALIGN_START);
  gtk_style_context_add_class (gtk_widget_get_style_context (label),
                               "cn-page-title");
  return label;
}

static GtkWidget *
make_subtitle (const gchar *text)
{
  GtkWidget *label = gtk_label_new (text);
  gtk_label_set_xalign (GTK_LABEL (label), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
  gtk_style_context_add_class (gtk_widget_get_style_context (label),
                               "dim-label");
  return label;
}

static GtkWidget *
make_section_label (const gchar *text)
{
  GtkWidget *label = gtk_label_new (text);
  gtk_widget_set_halign (label, GTK_ALIGN_START);
  gtk_style_context_add_class (gtk_widget_get_style_context (label),
                               "cn-section-title");
  return label;
}

static GtkWidget *
make_card (void)
{
  GtkWidget *card = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
  gtk_style_context_add_class (gtk_widget_get_style_context (card), "cn-card");
  return card;
}

static GtkWidget *
make_dim_label (const gchar *text)
{
  GtkWidget *label = gtk_label_new (text);
  gtk_label_set_xalign (GTK_LABEL (label), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (label),
                               "dim-label");
  return label;
}

static GtkWidget *
make_pill (const gchar *text, const gchar *style_class)
{
  GtkWidget *label = gtk_label_new (text);
  GtkStyleContext *context = gtk_widget_get_style_context (label);

  gtk_style_context_add_class (context, "cn-pill");
  gtk_style_context_add_class (context, style_class);
  return label;
}

/* A dashboard tile: caption on top, big value below. @value_out receives the
 * value label so refresh code can update it. */
static GtkWidget *
make_stat_tile (const gchar *caption, GtkWidget **value_out)
{
  GtkWidget *tile = make_card ();
  GtkWidget *caption_label = gtk_label_new (caption);
  GtkWidget *value = gtk_label_new ("…");

  gtk_widget_set_halign (caption_label, GTK_ALIGN_START);
  gtk_style_context_add_class (gtk_widget_get_style_context (caption_label),
                               "cn-stat-label");
  gtk_label_set_xalign (GTK_LABEL (value), 0.0f);
  gtk_label_set_ellipsize (GTK_LABEL (value), PANGO_ELLIPSIZE_END);
  gtk_style_context_add_class (gtk_widget_get_style_context (value),
                               "cn-stat-value");

  gtk_box_pack_start (GTK_BOX (tile), caption_label, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (tile), value, FALSE, FALSE, 0);
  gtk_widget_set_hexpand (tile, TRUE);

  if (value_out != NULL)
    *value_out = value;

  return tile;
}

static GtkWidget *
make_page_scroll (GtkWidget *child)
{
  GtkWidget *scroll = gtk_scrolled_window_new (NULL, NULL);

  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll),
                                  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_container_add (GTK_CONTAINER (scroll), child);
  return scroll;
}

static GtkWidget *
make_framed_scroll (GtkWidget *child)
{
  GtkWidget *scroll = gtk_scrolled_window_new (NULL, NULL);

  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll),
                                  GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
  gtk_container_add (GTK_CONTAINER (scroll), child);
  gtk_style_context_add_class (gtk_widget_get_style_context (scroll),
                               "cn-frame");
  gtk_widget_set_vexpand (scroll, TRUE);
  return scroll;
}

static gchar *
format_dependencies (CnPack *pack, CnPackMod *mod)
{
  GString *text = g_string_new (NULL);

  struct
  {
    const gchar *label;
    GPtrArray *keys;
  } sections[] = {
    { "required", mod->required },
    { "optional", mod->optional },
    { "recommended", mod->recommended },
  };

  for (guint i = 0; i < G_N_ELEMENTS (sections); i++)
    {
      if (sections[i].keys == NULL || sections[i].keys->len == 0)
        continue;

      if (text->len > 0)
        g_string_append (text, " · ");

      g_string_append_printf (text, "%s: ", sections[i].label);

      for (guint j = 0; j < sections[i].keys->len; j++)
        {
          const gchar *key = g_ptr_array_index (sections[i].keys, j);
          CnPackMod *dependency = cn_pack_find_mod (pack, key);

          if (j > 0)
            g_string_append (text, ", ");

          g_string_append (text, dependency != NULL ? dependency->name : key);
        }
    }

  return g_string_free (text, FALSE);
}

static gchar *
join_mod_names (CnPack *pack, GPtrArray *keys)
{
  GString *text = g_string_new (NULL);

  for (guint i = 0; keys != NULL && i < keys->len; i++)
    {
      const gchar *key = g_ptr_array_index (keys, i);
      CnPackMod *mod = cn_pack_find_mod (pack, key);

      if (i > 0)
        g_string_append (text, ", ");

      g_string_append (text, mod != NULL ? mod->name : key);
    }

  return g_string_free (text, FALSE);
}

static const gchar *
role_label (CnRole role)
{
  switch (role)
    {
    case CN_ROLE_CORE:     return "core (required)";
    case CN_ROLE_DEFAULT:  return "default";
    case CN_ROLE_OPTIONAL: return "optional";
    case CN_ROLE_CHOICE:   return "choice";
    }

  return "default";
}

static CnPackPlaystyle *
find_playstyle (CnPack *pack, const gchar *id)
{
  if (pack == NULL || id == NULL)
    return NULL;

  for (guint i = 0; i < pack->playstyles->len; i++)
    {
      CnPackPlaystyle *style = g_ptr_array_index (pack->playstyles, i);

      if (g_strcmp0 (style->id, id) == 0)
        return style;
    }

  return NULL;
}

/* ------------------------------------------------------------------------- */
/* Deployment actions                                                        */
/* ------------------------------------------------------------------------- */

static void refresh_data (CnWindow *self);
static void update_play_state (CnWindow *self);
static void populate_store (CnWindow *self);
static const gchar *pack_build_status (CnPack *pack, const gchar *build_id);

static void
show_message (CnWindow *self, GtkMessageType type, const gchar *primary,
              const gchar *secondary)
{
  GtkWidget *dialog = gtk_message_dialog_new (
    GTK_WINDOW (self), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    type, GTK_BUTTONS_OK, "%s", primary);

  if (secondary != NULL && *secondary != '\0')
    gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (dialog),
                                              "%s", secondary);

  gtk_dialog_run (GTK_DIALOG (dialog));
  gtk_widget_destroy (dialog);
}

static CnDeployment *
build_plan_for_selection (CnWindow *self,
                          CnSelection *selection,
                          GPtrArray **missing_folders,
                          GPtrArray **conflicts,
                          GError **error)
{
  if (self->pack == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                           "No pack manifest is loaded");
      return NULL;
    }

  if (self->game == NULL || self->game->game_path == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                           "Cyberpunk 2077 was not detected");
      return NULL;
    }

  GPtrArray *groups = selection != NULL ? selection->groups : NULL;
  GPtrArray *mods_on = selection != NULL ? selection->enabled_mods : NULL;
  GPtrArray *mods_off = selection != NULL ? selection->disabled_mods : NULL;

  GPtrArray *enabled = cn_deps_resolve_full (self->pack, groups, mods_on,
                                             mods_off, NULL, NULL);
  CnDeployment *plan = cn_install_plan (self->pack, enabled, self->mods,
                                        missing_folders, conflicts, error);
  g_ptr_array_unref (enabled);
  return plan;
}

static CnDeployment *
build_window_plan (CnWindow *self,
                   GPtrArray **missing_folders,
                   GPtrArray **conflicts,
                   GError **error)
{
  return build_plan_for_selection (self, self->selection, missing_folders,
                                   conflicts, error);
}

static void
on_deploy_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  GPtrArray *missing = NULL;
  GPtrArray *conflicts = NULL;
  GError *error = NULL;
  CnDeployment *plan = build_window_plan (self, &missing, &conflicts, &error);

  if (plan == NULL)
    {
      gchar *detail = g_strdup (error != NULL ? error->message
                                              : "Cannot build a deployment");
      show_message (self, GTK_MESSAGE_ERROR, "Deployment failed", detail);
      g_free (detail);
      g_clear_error (&error);
      g_ptr_array_unref (missing);
      g_ptr_array_unref (conflicts);
      return;
    }

  GString *details = g_string_new (NULL);
  gchar *journal = cn_deploy_journal_path (self->game->game_path);
  gboolean existing = journal != NULL &&
                      g_file_test (journal, G_FILE_TEST_IS_REGULAR);

  if (existing)
    g_string_append (details,
                     "An existing deployment will be removed first, then the "
                     "current selection is applied.\n\n");

  if (missing->len > 0)
    {
      g_string_append_printf (details,
                              "%u selected mods have no folder on disk:\n",
                              missing->len);

      for (guint i = 0; i < missing->len; i++)
        g_string_append_printf (details, "  • %s\n",
                                (const gchar *) g_ptr_array_index (missing, i));
    }

  if (plan->files->len == 0)
    {
      g_string_append (details, "Nothing to deploy.");
    }
  else
    {
      g_string_append_printf (details, "%u files will be linked into\n%s",
                              plan->files->len, self->game->game_path);
    }

  GtkWidget *dialog = gtk_message_dialog_new (
    GTK_WINDOW (self), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    missing->len > 0 ? GTK_MESSAGE_WARNING : GTK_MESSAGE_QUESTION,
    GTK_BUTTONS_NONE, "Deploy %u files?", plan->files->len);
  gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (dialog),
                                            "%s", details->str);
  gtk_dialog_add_buttons (GTK_DIALOG (dialog),
                          "Cancel", GTK_RESPONSE_CANCEL,
                          "Deploy", GTK_RESPONSE_ACCEPT, NULL);
  gint response = gtk_dialog_run (GTK_DIALOG (dialog));
  gtk_widget_destroy (dialog);
  g_string_free (details, TRUE);

  if (response == GTK_RESPONSE_ACCEPT && plan->files->len > 0)
    {
      gboolean ok = TRUE;

      if (existing)
        ok = cn_deployment_undeploy (self->game->game_path, &error);

      if (ok && cn_deployment_apply (plan, self->game->game_path, &error))
        show_message (self, GTK_MESSAGE_INFO, "Deployment complete",
                      "All files were linked through the staging journal. "
                      "Use Verify to compare them against the journal.");
      else
        show_message (self, GTK_MESSAGE_ERROR, "Deployment failed",
                      error != NULL ? error->message : "Unknown error");

      g_clear_error (&error);
      refresh_data (self);
    }

  g_free (journal);
  g_ptr_array_unref (missing);
  g_ptr_array_unref (conflicts);
  cn_deployment_free (plan);
}

static void
on_verify_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  if (self->game == NULL || self->game->game_path == NULL)
    {
      show_message (self, GTK_MESSAGE_ERROR, "No game detected", NULL);
      return;
    }

  GPtrArray *failures = NULL;
  GError *error = NULL;
  gboolean ok = cn_deployment_verify (self->game->game_path, &failures, &error);

  if (error != NULL)
    {
      show_message (self, GTK_MESSAGE_ERROR, "Verification failed",
                    error->message);
      g_clear_error (&error);
    }
  else if (ok)
    {
      show_message (self, GTK_MESSAGE_INFO, "Deployment verified",
                    "Every journalled file matches its recorded hash.");
    }
  else
    {
      GString *detail = g_string_new (NULL);

      for (guint i = 0; failures != NULL && i < failures->len; i++)
        g_string_append_printf (detail, "%s\n",
                                (const gchar *) g_ptr_array_index (failures, i));

      show_message (self, GTK_MESSAGE_WARNING, "Deployment has problems",
                    detail->str);
      g_string_free (detail, TRUE);
    }

  if (failures != NULL)
    g_ptr_array_unref (failures);
}

static void
on_undeploy_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  if (self->game == NULL || self->game->game_path == NULL)
    {
      show_message (self, GTK_MESSAGE_ERROR, "No game detected", NULL);
      return;
    }

  GtkWidget *dialog = gtk_message_dialog_new (
    GTK_WINDOW (self), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
    "Remove every journalled file?");
  gtk_message_dialog_format_secondary_text (
    GTK_MESSAGE_DIALOG (dialog),
    "Only files recorded in the deployment journal are removed. Your mod "
    "folders and unmanaged game files are left untouched.");
  gint response = gtk_dialog_run (GTK_DIALOG (dialog));
  gtk_widget_destroy (dialog);

  if (response != GTK_RESPONSE_YES)
    return;

  GError *error = NULL;

  if (cn_deployment_undeploy (self->game->game_path, &error))
    show_message (self, GTK_MESSAGE_INFO, "Undeployed",
                  "The game is back to its pre-deployment file set.");
  else
    show_message (self, GTK_MESSAGE_ERROR, "Undeploy failed",
                  error != NULL ? error->message : "Unknown error");

  g_clear_error (&error);
  refresh_data (self);
}

/* ------------------------------------------------------------------------- */
/* Update check                                                              */
/* ------------------------------------------------------------------------- */

typedef struct
{
  gchar *published;
  gchar *error;
} UpdateResult;

static void
update_result_free (UpdateResult *result)
{
  if (result == NULL)
    return;

  g_free (result->published);
  g_free (result->error);
  g_free (result);
}

static void
update_worker (GTask *task,
               gpointer source,
               gpointer task_data,
               GCancellable *cancellable)
{
  (void) source;
  (void) task_data;
  (void) cancellable;

  UpdateResult *result = g_new0 (UpdateResult, 1);
  GError *error = NULL;

  result->published = cn_updates_fetch_published_build (&error);

  if (result->published == NULL)
    result->error = g_strdup (error != NULL ? error->message
                                            : "Unknown update-check error");

  g_clear_error (&error);
  g_task_return_pointer (task, result, (GDestroyNotify) update_result_free);
}

static void
on_update_checked (GObject *source, GAsyncResult *result, gpointer user_data)
{
  (void) source;
  CnWindow *self = user_data;
  GError *error = NULL;
  UpdateResult *checked = g_task_propagate_pointer (G_TASK (result), &error);

  gtk_widget_set_sensitive (self->btn_check_updates, TRUE);
  gtk_spinner_stop (GTK_SPINNER (
    g_object_get_data (G_OBJECT (self->btn_check_updates), "spinner")));

  if (checked == NULL || checked->published == NULL)
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_updates_published),
                          "Unavailable");
      gtk_label_set_text (GTK_LABEL (self->lbl_updates_state),
                          checked != NULL && checked->error != NULL
                            ? checked->error
                            : (error != NULL ? error->message
                                             : "Update check failed"));
      update_result_free (checked);
      g_clear_error (&error);
      return;
    }

  const gchar *installed = self->game != NULL ? self->game->build_id : NULL;
  const gchar *status = pack_build_status (self->pack, installed);
  gboolean tested = status != NULL && g_strcmp0 (status, "tested") == 0;
  gchar *summary = cn_updates_summary (installed, checked->published, tested);

  gtk_label_set_text (GTK_LABEL (self->lbl_updates_published),
                      checked->published);
  gtk_label_set_text (GTK_LABEL (self->lbl_updates_state), summary);

  g_free (summary);
  update_result_free (checked);
  g_clear_error (&error);
}

static void
on_check_updates_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  gtk_widget_set_sensitive (self->btn_check_updates, FALSE);

  GtkWidget *spinner = g_object_get_data (G_OBJECT (self->btn_check_updates),
                                          "spinner");

  if (spinner != NULL)
    gtk_spinner_start (GTK_SPINNER (spinner));

  gtk_label_set_text (GTK_LABEL (self->lbl_updates_state),
                      "Checking Steam's public app info…");

  GTask *task = g_task_new (self, NULL, on_update_checked, self);
  g_task_run_in_thread (task, update_worker);
  g_object_unref (task);
}

/* ------------------------------------------------------------------------- */
/* Downloads                                                                 */
/* ------------------------------------------------------------------------- */

static gchar *
downloads_dir (void)
{
  return g_build_filename (g_get_user_data_dir (), "cyber-nexus", "downloads",
                           NULL);
}

static void
set_download_row (GtkListStore *store,
                  const gchar *path,
                  const gchar *status,
                  gdouble fraction)
{
  GtkTreeIter iter;

  if (store == NULL || path == NULL ||
      !gtk_tree_model_get_iter_from_string (GTK_TREE_MODEL (store), &iter,
                                            path))
    return;

  gtk_list_store_set (store, &iter, DCOL_STATUS, status,
                      DCOL_PROGRESS, fraction, -1);
}

typedef struct
{
  GtkListStore *store;
  gchar *path;
  gchar *status;
  gdouble fraction;
} DownloadUiUpdate;

static gboolean
apply_download_ui_update (gpointer data)
{
  DownloadUiUpdate *update = data;

  set_download_row (update->store, update->path, update->status,
                    update->fraction);
  g_object_unref (update->store);
  g_free (update->path);
  g_free (update->status);
  g_free (update);
  return G_SOURCE_REMOVE;
}

static gchar *
human_size (guint64 bytes)
{
  return format_size (bytes);
}

typedef struct
{
  GtkListStore *store;
  gchar *path;
  gint64 last_update;
} DownloadProgress;

static void
on_download_progress (guint64 received, guint64 total, gpointer user_data)
{
  DownloadProgress *progress = user_data;
  gint64 now = g_get_monotonic_time ();

  if (now - progress->last_update < 150000)
    return;

  progress->last_update = now;

  DownloadUiUpdate *update = g_new0 (DownloadUiUpdate, 1);
  update->store = g_object_ref (progress->store);
  update->path = g_strdup (progress->path);

  if (total > 0)
    {
      gchar *got = human_size (received);
      gchar *all = human_size (total);
      update->status = g_strdup_printf ("%s of %s", got, all);
      update->fraction = MIN (1.0, (gdouble) received / (gdouble) total);
      g_free (got);
      g_free (all);
    }
  else
    {
      gchar *got = human_size (received);
      update->status = g_strdup_printf ("%s downloaded", got);
      update->fraction = 0.0;
      g_free (got);
    }

  g_idle_add (apply_download_ui_update, update);
}

typedef struct
{
  gchar *url;
  gchar *dest;
  gchar *path;
  GtkListStore *store;
} DownloadTask;

static void
download_task_free (DownloadTask *task)
{
  if (task == NULL)
    return;

  g_free (task->url);
  g_free (task->dest);
  g_free (task->path);
  g_object_unref (task->store);
  g_free (task);
}

typedef struct
{
  gchar *path;
  gchar *dest;
  gchar *error;
} DownloadResult;

static void
download_result_free (DownloadResult *result)
{
  if (result == NULL)
    return;

  g_free (result->path);
  g_free (result->dest);
  g_free (result->error);
  g_free (result);
}

static void
download_worker (GTask *task,
                 gpointer source,
                 gpointer task_data,
                 GCancellable *cancellable)
{
  (void) source;

  DownloadTask *data = task_data;
  DownloadProgress progress = {
    .store = data->store,
    .path = data->path,
    .last_update = 0,
  };
  GError *error = NULL;

  if (cn_download_file (data->url, data->dest, cancellable,
                        on_download_progress, &progress, &error))
    {
      DownloadResult *result = g_new0 (DownloadResult, 1);
      result->path = g_strdup (data->path);
      result->dest = g_strdup (data->dest);
      g_task_return_pointer (task, result, (GDestroyNotify) download_result_free);
      return;
    }

  DownloadResult *result = g_new0 (DownloadResult, 1);
  result->path = g_strdup (data->path);
  result->dest = g_strdup (data->dest);
  result->error = g_strdup (error != NULL ? error->message
                                          : "Download failed");
  g_clear_error (&error);
  g_task_return_pointer (task, result, (GDestroyNotify) download_result_free);
}

static void
on_download_finished (GObject *source, GAsyncResult *result, gpointer user_data)
{
  (void) user_data;

  CnWindow *self = CN_WINDOW (source);
  GError *error = NULL;
  DownloadResult *finished = g_task_propagate_pointer (G_TASK (result),
                                                       &error);

  if (finished == NULL)
    {
      show_message (self, GTK_MESSAGE_ERROR, "Download failed",
                    error != NULL ? error->message : "Unknown error");
      g_clear_error (&error);
      return;
    }

  if (finished->error != NULL)
    {
      gchar *status = g_strdup_printf ("Failed: %s", finished->error);
      set_download_row (self->download_store, finished->path, status, 0.0);
      g_free (status);
      show_message (self, GTK_MESSAGE_ERROR, "Download failed",
                    finished->error);
    }
  else
    {
      gchar *base = g_path_get_basename (finished->dest);
      gchar *status = g_strdup_printf ("Downloaded: %s", base);
      set_download_row (self->download_store, finished->path, status, 1.0);
      g_free (status);
      g_free (base);
    }

  download_result_free (finished);
}

static void
enqueue_download (CnWindow *self,
                  const gchar *name,
                  const gchar *url,
                  const gchar *dest)
{
  GtkTreeIter iter;

  gtk_list_store_append (self->download_store, &iter);
  gtk_list_store_set (self->download_store, &iter,
                      DCOL_NAME, name,
                      DCOL_STATUS, "Queued",
                      DCOL_PROGRESS, 0.0,
                      -1);

  if (self->downloads_stack != NULL)
    gtk_stack_set_visible_child_name (GTK_STACK (self->downloads_stack),
                                      "list");

  DownloadTask *task_data = g_new0 (DownloadTask, 1);
  task_data->url = g_strdup (url);
  task_data->dest = g_strdup (dest);
  task_data->path = gtk_tree_model_get_string_from_iter (
    GTK_TREE_MODEL (self->download_store), &iter);
  task_data->store = g_object_ref (self->download_store);

  GTask *task = g_task_new (self, NULL, on_download_finished, self);
  g_task_set_task_data (task, task_data, (GDestroyNotify) download_task_free);
  g_task_run_in_thread (task, download_worker);
  g_object_unref (task);
}

static gchar *
filename_from_url (const gchar *url)
{
  GError *error = NULL;
  GUri *uri = g_uri_parse (url, G_URI_FLAGS_NONE, &error);

  if (uri == NULL)
    {
      g_clear_error (&error);
      return NULL;
    }

  const gchar *path = g_uri_get_path (uri);
  gchar *base = path != NULL ? g_path_get_basename (path) : NULL;
  gchar *unescaped = base != NULL ? g_uri_unescape_string (base, NULL) : NULL;

  g_free (base);
  g_uri_unref (uri);

  if (unescaped == NULL || *unescaped == '\0' || g_strcmp0 (unescaped, "/") == 0)
    {
      g_free (unescaped);
      return NULL;
    }

  /* Strip query-ish characters that can survive a malformed URL. */
  for (gchar *p = unescaped; *p != '\0'; p++)
    {
      if (*p == '/' || *p == '\\')
        *p = '_';
    }

  return unescaped;
}

static void
download_nexus_file (CnWindow *self, gint64 mod_id, gint64 file_id)
{
  GError *error = NULL;
  gchar *link = cn_nexus_download_link (mod_id, file_id, &error);

  if (link == NULL)
    {
      gchar *page = cn_nexus_file_page_url (mod_id, file_id);
      GError *launch_error = NULL;

      g_app_info_launch_default_for_uri (page, NULL, &launch_error);
      g_clear_error (&launch_error);

      gchar *detail = g_strdup_printf (
        "%s\n\nFree Nexus accounts need the browser download: choose "
        "\"Manual download\" on the file page, then keep the archive for "
        "import. Premium accounts download directly inside Cyber Nexus.\n\n"
        "File page: %s",
        error != NULL ? error->message : "No direct download link is available.",
        page);

      show_message (self, GTK_MESSAGE_INFO, "Browser download required",
                    detail);
      g_free (detail);
      g_free (page);
      g_clear_error (&error);
      return;
    }

  gchar *name = filename_from_url (link);

  if (name == NULL)
    name = g_strdup_printf ("nexus-%" G_GINT64_FORMAT "-%" G_GINT64_FORMAT
                            ".download", mod_id, file_id);

  gchar *directory = downloads_dir ();

  if (g_mkdir_with_parents (directory, 0755) != 0)
    {
      show_message (self, GTK_MESSAGE_ERROR, "Cannot create downloads folder",
                    directory);
      g_free (directory);
      g_free (name);
      g_free (link);
      return;
    }

  gchar *dest = g_build_filename (directory, name, NULL);

  enqueue_download (self, name, link, dest);

  if (GTK_IS_STACK (self->stack))
    gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "downloads");

  g_free (dest);
  g_free (directory);
  g_free (name);
  g_free (link);
}

void
cn_window_handle_nxm (GtkWidget *window, const gchar *url)
{
  CnWindow *self = CN_WINDOW (window);

  if (url == NULL)
    return;

  GError *error = NULL;
  GUri *uri = g_uri_parse (url, G_URI_FLAGS_NONE, &error);

  if (uri == NULL)
    {
      show_message (self, GTK_MESSAGE_ERROR, "Invalid Nexus link",
                    error != NULL ? error->message : url);
      g_clear_error (&error);
      return;
    }

  const gchar *host = g_uri_get_host (uri);
  gchar **parts = g_strsplit (g_uri_get_path (uri), "/", -1);
  gint64 mod_id = 0;
  gint64 file_id = 0;

  for (guint i = 0; parts[i] != NULL; i++)
    {
      if (g_strcmp0 (parts[i], "mods") == 0 && parts[i + 1] != NULL)
        mod_id = g_ascii_strtoll (parts[i + 1], NULL, 10);

      if (g_strcmp0 (parts[i], "files") == 0 && parts[i + 1] != NULL)
        file_id = g_ascii_strtoll (parts[i + 1], NULL, 10);
    }

  g_strfreev (parts);
  g_uri_unref (uri);

  if (host == NULL || g_strcmp0 (host, CN_NEXUS_GAME_DOMAIN) != 0 ||
      mod_id <= 0 || file_id <= 0)
    {
      show_message (self, GTK_MESSAGE_WARNING, "Unsupported Nexus link",
                    "Cyber Nexus only handles Cyberpunk 2077 mod files from "
                    "Nexus Mods.");
      return;
    }

  download_nexus_file (self, mod_id, file_id);
}

void
cn_window_show_notice (GtkWidget *window,
                       GtkMessageType type,
                       const gchar *title,
                       const gchar *detail)
{
  show_message (CN_WINDOW (window), type, title, detail);
}

static void
on_open_downloads_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  gchar *directory = downloads_dir ();
  GError *error = NULL;
  gchar *uri = g_filename_to_uri (directory, NULL, &error);

  if (uri != NULL)
    {
      g_app_info_launch_default_for_uri (uri, NULL, NULL);
      g_free (uri);
    }
  else
    {
      show_message (self, GTK_MESSAGE_WARNING, "Cannot open downloads folder",
                    error != NULL ? error->message : directory);
      g_clear_error (&error);
    }

  g_free (directory);
}

/* ------------------------------------------------------------------------- */
/* Pack and mod update checks                                                */
/* ------------------------------------------------------------------------- */

typedef struct
{
  gchar *url;
  gchar *local_version;
  gchar *dest;
} PackCheckRequest;

typedef struct
{
  gchar *message;
  gchar *error;
  gboolean newer;
} TextResult;

typedef struct
{
  gchar *name;
  gint64 mod_id;
  gint64 file_id;
  gchar *version;
} ModCheckItem;

typedef struct
{
  GPtrArray *items; /* ModCheckItem * */
  gchar *api_key;
} ModCheckRequest;

typedef struct
{
  gchar *message;
  gchar *error;
} ModCheckResult;

static void
pack_check_request_free (PackCheckRequest *request)
{
  if (request == NULL)
    return;

  g_free (request->url);
  g_free (request->local_version);
  g_free (request->dest);
  g_free (request);
}

static void
mod_check_item_free (ModCheckItem *item)
{
  if (item == NULL)
    return;

  g_free (item->name);
  g_free (item->version);
  g_free (item);
}

static void
mod_check_request_free (ModCheckRequest *request)
{
  if (request == NULL)
    return;

  g_clear_pointer (&request->items, g_ptr_array_unref);
  g_free (request->api_key);
  g_free (request);
}

static void
mod_check_result_free (ModCheckResult *result)
{
  if (result == NULL)
    return;

  g_free (result->message);
  g_free (result->error);
  g_free (result);
}

static void
text_result_free (TextResult *result)
{
  if (result == NULL)
    return;

  g_free (result->message);
  g_free (result->error);
  g_free (result);
}

static void
pack_check_worker (GTask *task,
                   gpointer source,
                   gpointer task_data,
                   GCancellable *cancellable)
{
  (void) source;
  (void) cancellable;

  PackCheckRequest *request = task_data;
  GError *error = NULL;
  CnPackUpdate *update = cn_updates_fetch_pack (request->url,
                                                request->local_version,
                                                &error);
  TextResult *result = g_new0 (TextResult, 1);

  if (update == NULL)
    {
      result->error = g_strdup (error != NULL ? error->message
                                              : "Pack update check failed");
    }
  else if (update->newer)
    {
      result->message = g_strdup_printf (
        "Pack update available: %s (installed %s).",
        update->remote_version,
        request->local_version != NULL ? request->local_version : "unknown");
    }
  else
    {
      result->message = g_strdup_printf (
        "Pack is current (%s).", request->local_version != NULL
                                   ? request->local_version : "unknown");
    }

  result->newer = update != NULL && update->newer;
  cn_pack_update_free (update);
  g_clear_error (&error);
  g_task_return_pointer (task, result, (GDestroyNotify) text_result_free);
}

static void
on_pack_check_finished (GObject *source, GAsyncResult *result,
                        gpointer user_data)
{
  (void) user_data;

  CnWindow *self = CN_WINDOW (source);
  GError *error = NULL;
  TextResult *checked = g_task_propagate_pointer (G_TASK (result), &error);

  gtk_widget_set_sensitive (self->btn_check_pack, TRUE);
  gtk_widget_set_sensitive (self->btn_install_pack,
                            checked != NULL && checked->newer);

  if (checked == NULL || checked->error != NULL)
    gtk_label_set_text (GTK_LABEL (self->lbl_pack_update),
                        checked != NULL && checked->error != NULL
                          ? checked->error
                          : (error != NULL ? error->message
                                           : "Pack update check failed"));
  else
    gtk_label_set_text (GTK_LABEL (self->lbl_pack_update), checked->message);

  text_result_free (checked);
  g_clear_error (&error);
}

static void
mod_check_worker (GTask *task,
                  gpointer source,
                  gpointer task_data,
                  GCancellable *cancellable)
{
  (void) source;
  (void) cancellable;

  ModCheckRequest *request = task_data;
  GString *updates = g_string_new (NULL);
  GString *problems = g_string_new (NULL);
  guint checked = 0;

  for (guint i = 0; i < request->items->len; i++)
    {
      ModCheckItem *item = g_ptr_array_index (request->items, i);

      if (item->mod_id <= 0 || item->file_id <= 0)
        continue;

      GError *error = NULL;
      gchar *remote = cn_updates_mod_version (item->mod_id, item->file_id,
                                              request->api_key, &error);

      if (remote == NULL)
        {
          if (problems->len < 400)
            g_string_append_printf (problems, "%s: %s\n", item->name,
                                    error != NULL ? error->message
                                                  : "lookup failed");
        }
      else
        {
          checked++;

          if (item->version != NULL && *item->version != '\0' &&
              cn_updates_version_compare (remote, item->version) != 0)
            g_string_append_printf (updates, "%s: pinned %s, Nexus %s\n",
                                    item->name, item->version, remote);
        }

      g_free (remote);
      g_clear_error (&error);
    }

  ModCheckResult *result = g_new0 (ModCheckResult, 1);

  if (updates->len > 0)
    result->message = g_strdup (updates->str);
  else if (problems->len > 0 && checked == 0)
    result->error = g_strdup (problems->str);
  else
    result->message = g_strdup_printf (
      "Checked %u pinned mod files; no version changes reported.",
      checked);

  if (problems->len > 0 && updates->len > 0)
    {
      gchar *note = g_strdup_printf ("\nSome lookups failed:\n%s",
                                     problems->str);
      gchar *combined = g_strconcat (result->message, note, NULL);
      g_free (result->message);
      result->message = combined;
      g_free (note);
    }

  g_string_free (updates, TRUE);
  g_string_free (problems, TRUE);
  g_task_return_pointer (task, result,
                         (GDestroyNotify) mod_check_result_free);
}

static void
on_mod_check_finished (GObject *source, GAsyncResult *result,
                       gpointer user_data)
{
  (void) user_data;

  CnWindow *self = CN_WINDOW (source);
  GError *error = NULL;
  ModCheckResult *checked = g_task_propagate_pointer (G_TASK (result), &error);

  gtk_widget_set_sensitive (self->btn_check_mods, TRUE);

  if (checked == NULL || checked->error != NULL)
    gtk_label_set_text (GTK_LABEL (self->lbl_mod_updates),
                        checked != NULL && checked->error != NULL
                          ? checked->error
                          : (error != NULL ? error->message
                                           : "Mod update check failed"));
  else
    gtk_label_set_text (GTK_LABEL (self->lbl_mod_updates), checked->message);

  mod_check_result_free (checked);
  g_clear_error (&error);
}

static void
on_check_mods_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  if (self->pack == NULL)
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_mod_updates),
                          "No pack manifest is loaded.");
      return;
    }

  ModCheckRequest *request = g_new0 (ModCheckRequest, 1);
  request->items = g_ptr_array_new_with_free_func (
    (GDestroyNotify) mod_check_item_free);

  for (guint i = 0; i < self->pack->mods->len; i++)
    {
      CnPackMod *mod = g_ptr_array_index (self->pack->mods, i);

      if (mod->nexus_mod_id <= 0 || mod->file_id <= 0)
        continue;

      ModCheckItem *item = g_new0 (ModCheckItem, 1);
      item->name = g_strdup (mod->name);
      item->mod_id = mod->nexus_mod_id;
      item->file_id = mod->file_id;
      item->version = g_strdup (mod->version);
      g_ptr_array_add (request->items, item);
    }

  if (request->items->len == 0)
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_mod_updates),
                          "No pack mods are pinned to a Nexus file id yet.");
      mod_check_request_free (request);
      return;
    }

  CnSettings *settings = cn_settings_load ();
  request->api_key = g_strdup (settings->api_key);
  cn_settings_free (settings);

  gtk_widget_set_sensitive (self->btn_check_mods, FALSE);
  gtk_label_set_text (GTK_LABEL (self->lbl_mod_updates),
                      "Checking pinned mod versions on Nexus…");

  GTask *task = g_task_new (self, NULL, on_mod_check_finished, self);
  g_task_set_task_data (task, request,
                        (GDestroyNotify) mod_check_request_free);
  g_task_run_in_thread (task, mod_check_worker);
  g_object_unref (task);
}

static void
on_check_pack_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  CnSettings *settings = cn_settings_load ();

  if (settings->pack_source_url == NULL || *settings->pack_source_url == '\0')
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_pack_update),
                          "Set a pack source URL in Settings first.");
      cn_settings_free (settings);
      return;
    }

  gtk_widget_set_sensitive (self->btn_check_pack, FALSE);
  gtk_label_set_text (GTK_LABEL (self->lbl_pack_update),
                      "Checking the pack source…");

  PackCheckRequest *request = g_new0 (PackCheckRequest, 1);
  request->url = g_strdup (settings->pack_source_url);
  request->local_version = self->pack != NULL
                             ? g_strdup (self->pack->pack_version) : NULL;

  cn_settings_free (settings);

  GTask *task = g_task_new (self, NULL, on_pack_check_finished, self);
  g_task_set_task_data (task, request,
                        (GDestroyNotify) pack_check_request_free);
  g_task_run_in_thread (task, pack_check_worker);
  g_object_unref (task);
}

static void
pack_apply_worker (GTask *task,
                   gpointer source,
                   gpointer task_data,
                   GCancellable *cancellable)
{
  (void) source;
  (void) cancellable;

  PackCheckRequest *request = task_data;
  GError *error = NULL;
  CnPackUpdate *update = cn_updates_fetch_pack (request->url,
                                                request->local_version,
                                                &error);
  TextResult *result = g_new0 (TextResult, 1);

  if (update == NULL)
    {
      result->error = g_strdup (error != NULL ? error->message
                                              : "Pack download failed");
    }
  else
    {
      gchar *parent = g_path_get_dirname (request->dest);

      if (g_mkdir_with_parents (parent, 0755) != 0)
        {
          result->error = g_strdup_printf ("Cannot create '%s'", parent);
        }
      else if (!g_file_set_contents (request->dest, update->manifest, -1,
                                     &error))
        {
          result->error = g_strdup_printf (
            "Cannot write %s: %s", request->dest,
            error != NULL ? error->message : "unknown error");
        }
      else
        {
          result->message = g_strdup_printf (
            "Pack %s installed at %s. Reloading the pack view.",
            update->remote_version, request->dest);
        }

      g_free (parent);
    }

  cn_pack_update_free (update);
  g_clear_error (&error);
  g_task_return_pointer (task, result, (GDestroyNotify) text_result_free);
}

static void
on_pack_apply_finished (GObject *source, GAsyncResult *result,
                        gpointer user_data)
{
  (void) user_data;

  CnWindow *self = CN_WINDOW (source);
  GError *error = NULL;
  TextResult *applied = g_task_propagate_pointer (G_TASK (result), &error);

  gtk_widget_set_sensitive (self->btn_check_pack, TRUE);
  gtk_widget_set_sensitive (self->btn_install_pack, FALSE);

  if (applied == NULL || applied->error != NULL)
    {
      gchar *message = g_strdup (applied != NULL && applied->error != NULL
                                   ? applied->error
                                   : (error != NULL ? error->message
                                                    : "Pack install failed"));
      gtk_label_set_text (GTK_LABEL (self->lbl_pack_update), message);
      show_message (self, GTK_MESSAGE_ERROR, "Pack update failed", message);
      g_free (message);
    }
  else
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_pack_update), applied->message);
      refresh_data (self);
    }

  text_result_free (applied);
  g_clear_error (&error);
}

static void
on_install_pack_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  CnSettings *settings = cn_settings_load ();

  if (settings->pack_source_url == NULL || *settings->pack_source_url == '\0')
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_pack_update),
                          "Set a pack source URL in Settings first.");
      cn_settings_free (settings);
      return;
    }

  PackCheckRequest *request = g_new0 (PackCheckRequest, 1);
  request->url = g_strdup (settings->pack_source_url);
  request->local_version = self->pack != NULL
                             ? g_strdup (self->pack->pack_version) : NULL;
  request->dest = g_build_filename (g_get_user_data_dir (), "cyber-nexus",
                                    "pack.json", NULL);
  cn_settings_free (settings);

  gtk_widget_set_sensitive (self->btn_install_pack, FALSE);
  gtk_label_set_text (GTK_LABEL (self->lbl_pack_update),
                      "Downloading the pack manifest…");

  GTask *task = g_task_new (self, NULL, on_pack_apply_finished, self);
  g_task_set_task_data (task, request,
                        (GDestroyNotify) pack_check_request_free);
  g_task_run_in_thread (task, pack_apply_worker);
  g_object_unref (task);
}


/* ------------------------------------------------------------------------- */
/* Play                                                                      */
/* ------------------------------------------------------------------------- */

typedef struct
{
  gchar *repo;
  gchar *version;
  gboolean automatic;
} AppCheckRequest;

typedef struct
{
  gchar *message;
  gchar *page_url;
  gchar *error;
  gchar *version;
  gboolean newer;
  gboolean automatic;
} AppCheckResult;

static void
app_check_request_free (AppCheckRequest *request)
{
  if (request == NULL)
    return;

  g_free (request->repo);
  g_free (request->version);
  g_free (request);
}

static void
app_check_result_free (AppCheckResult *result)
{
  if (result == NULL)
    return;

  g_free (result->message);
  g_free (result->page_url);
  g_free (result->error);
  g_free (result->version);
  g_free (result);
}

static void
app_check_worker (GTask *task,
                  gpointer source,
                  gpointer task_data,
                  GCancellable *cancellable)
{
  (void) source;
  (void) cancellable;

  AppCheckRequest *request = task_data;
  GError *error = NULL;
  CnAppRelease *release = cn_updates_fetch_app_release (request->repo,
                                                        request->version,
                                                        &error);
  AppCheckResult *result = g_new0 (AppCheckResult, 1);

  result->automatic = request->automatic;

  if (release == NULL)
    {
      result->error = g_strdup (error != NULL ? error->message
                                              : "Update check failed");
    }
  else
    {
      result->page_url = g_strdup (release->page_url);
      result->version = g_strdup (release->version);
      result->newer = release->newer;

      if (release->newer)
        result->message = g_strdup_printf (
          "Cyber Nexus %s is available (you have %s).\n\n%s",
          release->version,
          request->version != NULL ? request->version : CN_VERSION,
          release->notes != NULL && *release->notes != '\0'
            ? release->notes : "Open the release page to download it.");
      else
        result->message = g_strdup_printf (
          "Cyber Nexus %s is up to date (latest release: %s).",
          request->version != NULL ? request->version : CN_VERSION,
          release->version);
    }

  cn_app_release_free (release);
  g_clear_error (&error);
  g_task_return_pointer (task, result, (GDestroyNotify) app_check_result_free);
}

static void on_open_release_clicked (GtkButton *button, CnWindow *self);

static void
show_app_update_reminder (CnWindow *self, const gchar *version)
{
  if (self->app_update_bar != NULL && self->lbl_app_update_bar != NULL)
    {
      gchar *text = g_strdup_printf (
        "Cyber Nexus %s is available. You are running %s.",
        version, CN_VERSION);
      gtk_label_set_text (GTK_LABEL (self->lbl_app_update_bar), text);
      gtk_widget_show_all (self->app_update_bar);
      g_free (text);
    }

  GApplication *application = G_APPLICATION (
    gtk_window_get_application (GTK_WINDOW (self)));

  if (application != NULL)
    {
      gchar *title = g_strdup_printf ("Cyber Nexus %s is available", version);
      gchar *body = g_strdup_printf (
        "You are running %s. Open the Updates page to see what changed and "
        "download the new release.", CN_VERSION);
      GNotification *notification = g_notification_new (title);

      g_notification_set_body (notification, body);
      g_notification_set_priority (notification, G_NOTIFICATION_PRIORITY_NORMAL);
      g_application_send_notification (application, "app-update-available",
                                       notification);
      g_object_unref (notification);
      g_free (body);
      g_free (title);
    }
}

static void
on_app_check_finished (GObject *source, GAsyncResult *result,
                       gpointer user_data)
{
  (void) user_data;

  CnWindow *self = CN_WINDOW (source);
  GError *error = NULL;
  AppCheckResult *checked = g_task_propagate_pointer (G_TASK (result), &error);

  self->app_check_running = FALSE;
  gtk_widget_set_sensitive (self->btn_check_app, TRUE);

  if (checked == NULL || checked->error != NULL)
    {
      g_warning ("Cyber Nexus update check failed: %s",
                 checked != NULL && checked->error != NULL
                   ? checked->error
                   : (error != NULL ? error->message : "unknown error"));

      if (checked != NULL && checked->automatic)
        gtk_label_set_text (GTK_LABEL (self->lbl_app_update),
                            "Could not check for a Cyber Nexus update. Use "
                            "Check app update to try again.");
      else
        gtk_label_set_text (GTK_LABEL (self->lbl_app_update),
                            checked != NULL && checked->error != NULL
                              ? checked->error
                              : (error != NULL ? error->message
                                               : "Update check failed"));

      gtk_widget_set_sensitive (self->btn_open_release, FALSE);
    }
  else
    {
      g_info ("Cyber Nexus update check: local %s, latest %s%s",
              CN_VERSION, checked->version != NULL ? checked->version : "?",
              checked->newer ? " (newer available)" : " (up to date)");
      gtk_label_set_text (GTK_LABEL (self->lbl_app_update), checked->message);
      g_free (self->app_release_url);
      self->app_release_url = g_strdup (checked->page_url);
      gtk_widget_set_sensitive (self->btn_open_release,
                                self->app_release_url != NULL &&
                                *self->app_release_url != '\0');

      if (checked->automatic && checked->newer && checked->version != NULL)
        show_app_update_reminder (self, checked->version);
    }

  app_check_result_free (checked);
  g_clear_error (&error);
}

static void
start_app_check (CnWindow *self, gboolean automatic)
{
  if (self->app_check_running)
    return;

  CnSettings *settings = cn_settings_load ();
  const gchar *repo = settings->github_repo != NULL &&
                      *settings->github_repo != '\0'
                        ? settings->github_repo : CN_GITHUB_REPO;

  AppCheckRequest *request = g_new0 (AppCheckRequest, 1);
  request->repo = g_strdup (repo);
  request->version = g_strdup (CN_VERSION);
  request->automatic = automatic;
  cn_settings_free (settings);

  self->app_check_running = TRUE;
  g_debug ("Checking GitHub releases for %s (automatic: %s)", repo,
           automatic ? "yes" : "no");
  gtk_widget_set_sensitive (self->btn_check_app, FALSE);
  gtk_widget_set_sensitive (self->btn_open_release, FALSE);
  gtk_label_set_text (GTK_LABEL (self->lbl_app_update),
                      "Checking GitHub releases…");

  GTask *task = g_task_new (self, NULL, on_app_check_finished, self);
  g_task_set_task_data (task, request,
                        (GDestroyNotify) app_check_request_free);
  g_task_run_in_thread (task, app_check_worker);
  g_object_unref (task);
}

static gboolean
auto_app_check (gpointer user_data)
{
  CnWindow *self = user_data;

  self->app_check_timeout = 0;

  if (g_getenv ("CYBER_NEXUS_NO_UPDATE_CHECK") == NULL)
    start_app_check (self, TRUE);

  return G_SOURCE_REMOVE;
}

static void
on_check_app_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  start_app_check (self, FALSE);
}

static void
on_app_update_bar_response (GtkInfoBar *bar, gint response, CnWindow *self)
{
  if (response == GTK_RESPONSE_ACCEPT)
    on_open_release_clicked (NULL, self);

  gtk_widget_hide (GTK_WIDGET (bar));
}

static void
on_open_release_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  if (self->app_release_url == NULL || *self->app_release_url == '\0')
    return;

  GError *error = NULL;

  if (!g_app_info_launch_default_for_uri (self->app_release_url, NULL, &error))
    {
      show_message (self, GTK_MESSAGE_WARNING, "Cannot open the release page",
                    error != NULL ? error->message : self->app_release_url);
      g_clear_error (&error);
    }
}

static void
on_open_log_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  GError *error = NULL;

  if (!cn_log_open_file (&error))
    {
      show_message (self, GTK_MESSAGE_WARNING, "Cannot open the log file",
                    error != NULL ? error->message
                                  : "No log file is available.");
      g_clear_error (&error);
    }
}

/* ------------------------------------------------------------------------- */
/* Play                                                                      */
/* ------------------------------------------------------------------------- */

static void
set_play_button (GtkWidget *button, const gchar *label)
{
  if (button == NULL)
    return;

  gtk_button_set_label (GTK_BUTTON (button), label);
}

static void
update_play_state (CnWindow *self)
{
  gboolean running = cn_steam_game_running ();
  gboolean available = self->game != NULL && self->game->game_path != NULL &&
                       g_file_test (self->game->game_path, G_FILE_TEST_IS_DIR);
  gboolean launching = self->play_launch_until > 0 &&
                       g_get_monotonic_time () < self->play_launch_until;

  if (running)
    {
      launching = FALSE;
      self->play_launch_until = 0;
    }

  const gchar *label = running ? "Playing" : (launching ? "Launching…"
                                                        : "Play");

  if (self->btn_play != NULL)
    {
      set_play_button (self->btn_play, label);
      gtk_widget_set_sensitive (self->btn_play,
                                available && !running && !launching);
      gtk_widget_set_tooltip_text (
        self->btn_play,
        running ? "Cyberpunk 2077 is running"
                : launching ? "Waiting for Steam to start the game"
                            : (available
                                 ? "Launch Cyberpunk 2077 through Steam/Proton"
                                 : "The game install was not detected"));
    }

  if (self->btn_play_hero != NULL)
    {
      set_play_button (self->btn_play_hero, label);
      gtk_widget_set_sensitive (self->btn_play_hero,
                                available && !running && !launching);
    }

  if (self->lbl_play_state != NULL)
    {
      gchar *text;

      if (running)
        text = g_strdup ("Cyberpunk 2077 is running through Steam/Proton.");
      else if (launching)
        text = g_strdup ("Asking Steam to start Cyberpunk 2077. The game may "
                         "take a moment to appear.");
      else if (available)
        text = g_strdup ("Game and pack are ready. Launch through Steam/Proton "
                         "with the selected mods deployed.");
      else
        text = g_strdup ("Cyberpunk 2077 was not found. Install it through "
                         "Steam, then press Refresh.");

      gtk_label_set_text (GTK_LABEL (self->lbl_play_state), text);
      g_free (text);
    }
}

static gboolean
play_state_tick (gpointer user_data)
{
  update_play_state (CN_WINDOW (user_data));
  return G_SOURCE_CONTINUE;
}

static gboolean
play_launch_tick (gpointer user_data)
{
  CnWindow *self = CN_WINDOW (user_data);

  self->play_launch_timer = 0;
  update_play_state (self);
  return G_SOURCE_REMOVE;
}

static void
on_play_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  if (cn_steam_game_running ())
    {
      show_message (self, GTK_MESSAGE_INFO, "Cyberpunk 2077 is already running",
                    "Steam reports an active Cyberpunk 2077 process.");
      update_play_state (self);
      return;
    }

  GError *error = NULL;

  if (!cn_steam_launch_game (&error))
    {
      g_warning ("Cannot launch Cyberpunk 2077: %s",
                 error != NULL ? error->message : "Steam returned an error");
      show_message (self, GTK_MESSAGE_ERROR, "Cannot launch the game",
                    error != NULL ? error->message
                                  : "Steam could not start Cyberpunk 2077.");
      g_clear_error (&error);
      return;
    }

  g_info ("Asked Steam to launch Cyberpunk 2077");

  if (self->lbl_play_state != NULL)
    gtk_label_set_text (GTK_LABEL (self->lbl_play_state),
                        "Asking Steam to start Cyberpunk 2077…");

  self->play_launch_until = g_get_monotonic_time () +
                            30 * G_TIME_SPAN_SECOND;

  if (self->btn_play != NULL)
    {
      set_play_button (self->btn_play, "Launching…");
      gtk_widget_set_sensitive (self->btn_play, FALSE);
    }

  if (self->btn_play_hero != NULL)
    {
      set_play_button (self->btn_play_hero, "Launching…");
      gtk_widget_set_sensitive (self->btn_play_hero, FALSE);
    }

  /* Steam starts Proton and the game some seconds later; the periodic tick
   * switches the buttons to "Playing" once the process exists. */
  if (self->play_launch_timer != 0)
    g_source_remove (self->play_launch_timer);

  self->play_launch_timer = g_timeout_add_seconds (4, play_launch_tick, self);
}

static GtkWidget *
make_play_button (CnWindow *self, const gchar *style_class, gboolean hero)
{
  GtkWidget *button = gtk_button_new_with_label ("Play");
  GtkWidget *icon = gtk_image_new_from_icon_name (
    "media-playback-start-symbolic", GTK_ICON_SIZE_BUTTON);

  gtk_button_set_image (GTK_BUTTON (button), icon);
  gtk_button_set_always_show_image (GTK_BUTTON (button), TRUE);
  gtk_style_context_add_class (gtk_widget_get_style_context (button),
                               "cn-play-button");
  gtk_style_context_add_class (gtk_widget_get_style_context (button),
                               style_class);
  gtk_widget_set_tooltip_text (button,
                               "Launch Cyberpunk 2077 through Steam/Proton");
  g_signal_connect (button, "clicked", G_CALLBACK (on_play_clicked), self);

  if (hero)
    self->btn_play_hero = button;
  else
    self->btn_play = button;

  return button;
}

static GtkWidget *
build_play_hero (CnWindow *self)
{
  GtkWidget *hero = make_card ();
  GtkWidget *row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 18);
  GtkWidget *left = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  GtkWidget *eyebrow = make_section_label ("CYBERPUNK 2077");
  GtkWidget *title = gtk_label_new ("Ready to play");

  gtk_style_context_add_class (gtk_widget_get_style_context (hero), "cn-hero");
  gtk_label_set_xalign (GTK_LABEL (title), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (title),
                               "cn-hero-title");

  self->lbl_play_state = gtk_label_new ("Checking the game install…");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_play_state), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_play_state), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (self->lbl_play_state), 64);
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->lbl_play_state), "dim-label");

  gtk_box_pack_start (GTK_BOX (left), eyebrow, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (left), title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (left), self->lbl_play_state, FALSE, FALSE, 0);

  GtkWidget *right = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  GtkWidget *play = make_play_button (self, "cn-play-hero", TRUE);
  GtkWidget *hint = gtk_label_new ("via Steam / Proton");

  gtk_widget_set_valign (right, GTK_ALIGN_CENTER);
  gtk_widget_set_halign (right, GTK_ALIGN_END);
  gtk_widget_set_halign (hint, GTK_ALIGN_CENTER);
  gtk_style_context_add_class (gtk_widget_get_style_context (hint),
                               "cn-brand-sub");
  gtk_box_pack_start (GTK_BOX (right), play, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (right), hint, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (row), left, TRUE, TRUE, 0);
  gtk_box_pack_end (GTK_BOX (row), right, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (hero), row, FALSE, FALSE, 0);

  return hero;
}

static GtkWidget *
build_dashboard (CnWindow *self)
{
  GtkWidget *box = make_page_box ();

  gtk_box_pack_start (GTK_BOX (box), make_title ("Dashboard"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Your game, pack and deployment status at "
                                     "a glance. Launch straight into "
                                     "Cyberpunk 2077 when everything is ready."),
                      FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (box), build_play_hero (self), FALSE, FALSE, 0);

  GtkWidget *tiles = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);

  gtk_box_pack_start (GTK_BOX (tiles),
                      make_stat_tile ("GAME BUILD", &self->lbl_build),
                      TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (tiles),
                      make_stat_tile ("PACK", &self->lbl_pack),
                      TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (tiles),
                      make_stat_tile ("SELECTION", &self->lbl_selection),
                      TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (tiles),
                      make_stat_tile ("DEPLOYMENT", &self->lbl_deploy),
                      TRUE, TRUE, 0);

  GtkWidget *notice = make_card ();
  self->lbl_compat = gtk_label_new ("…");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_compat), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_compat), TRUE);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->lbl_compat),
                               "cn-notice");
  gtk_box_pack_start (GTK_BOX (notice), self->lbl_compat, FALSE, FALSE, 0);

  GtkWidget *actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  self->btn_deploy = gtk_button_new_with_label ("Deploy selected mods");
  self->btn_verify = gtk_button_new_with_label ("Verify deployment");
  self->btn_undeploy = gtk_button_new_with_label ("Undeploy");

  gtk_style_context_add_class (gtk_widget_get_style_context (self->btn_deploy),
                               "suggested-action");
  g_signal_connect (self->btn_deploy, "clicked",
                    G_CALLBACK (on_deploy_clicked), self);
  g_signal_connect (self->btn_verify, "clicked",
                    G_CALLBACK (on_verify_clicked), self);
  g_signal_connect (self->btn_undeploy, "clicked",
                    G_CALLBACK (on_undeploy_clicked), self);

  gtk_box_pack_start (GTK_BOX (actions), self->btn_deploy, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (actions), self->btn_verify, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (actions), self->btn_undeploy, FALSE, FALSE, 0);

  GtkWidget *details = make_card ();
  GtkWidget *grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (grid), 10);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 20);

  self->lbl_library = grid_add_pair (GTK_GRID (grid), 0, "Steam library", "…");
  self->lbl_game = grid_add_pair (GTK_GRID (grid), 1, "Game install", "…");
  self->lbl_mods_dir = grid_add_pair (GTK_GRID (grid), 2, "Mod library", "…");
  self->lbl_counts = grid_add_pair (GTK_GRID (grid), 3, "Detected files", "…");
  self->lbl_pack_detail = grid_add_pair (GTK_GRID (grid), 4, "Pack manifest", "…");
  self->lbl_playstyle = grid_add_pair (GTK_GRID (grid), 5, "Playstyle", "…");
  self->lbl_journal = grid_add_pair (GTK_GRID (grid), 6, "Journal", "…");

  gtk_box_pack_start (GTK_BOX (details), make_section_label ("ENVIRONMENT"),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (details), grid, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (box), tiles, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), notice, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), actions, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), details, FALSE, FALSE, 0);

  return box;
}

/* ------------------------------------------------------------------------- */
/* Pack selection page                                                       */
/* ------------------------------------------------------------------------- */

static void
save_selection (CnWindow *self)
{
  if (self->selection == NULL)
    return;

  gchar *path = cn_selection_default_path ();
  GError *error = NULL;

  if (!cn_selection_save (self->selection, path, &error))
    {
      g_warning ("cannot save selection: %s", error->message);
      g_clear_error (&error);
    }

  g_free (path);
}

static void
populate_playstyle_combo (CnWindow *self)
{
  self->updating_combo = TRUE;
  gtk_combo_box_text_remove_all (GTK_COMBO_BOX_TEXT (self->playstyle_combo));

  if (self->pack != NULL)
    {
      for (guint i = 0; i < self->pack->playstyles->len; i++)
        {
          CnPackPlaystyle *style = g_ptr_array_index (self->pack->playstyles, i);
          gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (self->playstyle_combo),
                                     style->id, style->name);
        }

      if (self->selection != NULL)
        gtk_combo_box_set_active_id (GTK_COMBO_BOX (self->playstyle_combo),
                                     self->selection->playstyle_id);
    }

  self->updating_combo = FALSE;
}

static void
populate_pack_view (CnWindow *self)
{
  gtk_tree_store_clear (self->pack_store);

  if (self->pack == NULL)
    {
      GtkTreeIter iter;
      gtk_tree_store_append (self->pack_store, &iter, NULL);
      gtk_tree_store_set (self->pack_store, &iter,
                          PCOL_ENABLED, FALSE,
                          PCOL_NAME, "No pack manifest loaded",
                          PCOL_ROLE, "",
                          PCOL_GROUP, "",
                          PCOL_STATUS, "",
                          PCOL_DEPS, "",
                          PCOL_KEY, "",
                          PCOL_IS_GROUP, TRUE,
                          PCOL_TOGGLEABLE, FALSE,
                          -1);
      gtk_label_set_text (GTK_LABEL (self->pack_counts),
                          "No pack loaded");
      return;
    }

  GPtrArray *enabled = cn_deps_resolve_full (
    self->pack,
    self->selection != NULL ? self->selection->groups : NULL,
    self->selection != NULL ? self->selection->enabled_mods : NULL,
    self->selection != NULL ? self->selection->disabled_mods : NULL,
    NULL, NULL);
  GHashTable *enabled_set = g_hash_table_new (g_str_hash, g_str_equal);

  for (guint i = 0; i < enabled->len; i++)
    g_hash_table_add (enabled_set, g_ptr_array_index (enabled, i));

  GPtrArray *loose = g_ptr_array_new ();

  for (guint g = 0; g < self->pack->groups->len; g++)
    {
      CnPackGroup *group = g_ptr_array_index (self->pack->groups, g);
      gboolean group_enabled = !group->optional ||
                               cn_selection_has_group (self->selection,
                                                       group->id);
      GtkTreeIter group_iter;

      gtk_tree_store_append (self->pack_store, &group_iter, NULL);
      gchar *group_label = g_strdup_printf (
        "%s%s", group->name, group->optional ? " · optional" : " · required");
      gtk_tree_store_set (self->pack_store, &group_iter,
                          PCOL_ENABLED, group_enabled,
                          PCOL_NAME, group_label,
                          PCOL_ROLE, "",
                          PCOL_GROUP, "",
                          PCOL_STATUS, "",
                          PCOL_DEPS, "",
                          PCOL_KEY, group->id,
                          PCOL_IS_GROUP, TRUE,
                          PCOL_TOGGLEABLE, group->optional,
                          -1);
      g_free (group_label);

      for (guint m = 0; m < self->pack->mods->len; m++)
        {
          CnPackMod *mod = g_ptr_array_index (self->pack->mods, m);

          if (g_strcmp0 (mod->group, group->id) != 0)
            continue;

          GtkTreeIter mod_iter;
          gchar *deps = format_dependencies (self->pack, mod);
          CnMod *found = cn_install_find_folder (mod, self->mods);

          gtk_tree_store_append (self->pack_store, &mod_iter, &group_iter);
          gtk_tree_store_set (self->pack_store, &mod_iter,
                              PCOL_ENABLED,
                              g_hash_table_contains (enabled_set, mod->key),
                              PCOL_NAME, mod->name,
                              PCOL_ROLE, role_label (mod->role),
                              PCOL_GROUP, group->name,
                              PCOL_STATUS, found != NULL ? "Installed"
                                                         : "Missing",
                              PCOL_DEPS, deps,
                              PCOL_KEY, mod->key,
                              PCOL_IS_GROUP, FALSE,
                              PCOL_TOGGLEABLE, mod->role != CN_ROLE_CORE,
                              -1);
          g_free (deps);
        }
    }

  for (guint m = 0; m < self->pack->mods->len; m++)
    {
      CnPackMod *mod = g_ptr_array_index (self->pack->mods, m);

      if (cn_pack_find_group (self->pack, mod->group) == NULL)
        g_ptr_array_add (loose, mod);
    }

  if (loose->len > 0)
    {
      GtkTreeIter group_iter;

      gtk_tree_store_append (self->pack_store, &group_iter, NULL);
      gtk_tree_store_set (self->pack_store, &group_iter,
                          PCOL_ENABLED, TRUE,
                          PCOL_NAME, "Ungrouped",
                          PCOL_ROLE, "",
                          PCOL_GROUP, "",
                          PCOL_STATUS, "",
                          PCOL_DEPS, "",
                          PCOL_KEY, "",
                          PCOL_IS_GROUP, TRUE,
                          PCOL_TOGGLEABLE, FALSE,
                          -1);

      for (guint i = 0; i < loose->len; i++)
        {
          CnPackMod *mod = g_ptr_array_index (loose, i);
          GtkTreeIter mod_iter;
          gchar *deps = format_dependencies (self->pack, mod);
          CnMod *found = cn_install_find_folder (mod, self->mods);

          gtk_tree_store_append (self->pack_store, &mod_iter, &group_iter);
          gtk_tree_store_set (self->pack_store, &mod_iter,
                              PCOL_ENABLED,
                              g_hash_table_contains (enabled_set, mod->key),
                              PCOL_NAME, mod->name,
                              PCOL_ROLE, role_label (mod->role),
                              PCOL_GROUP, "",
                              PCOL_STATUS, found != NULL ? "Installed"
                                                         : "Missing",
                              PCOL_DEPS, deps,
                              PCOL_KEY, mod->key,
                              PCOL_IS_GROUP, FALSE,
                              PCOL_TOGGLEABLE, mod->role != CN_ROLE_CORE,
                              -1);
          g_free (deps);
        }
    }

  g_ptr_array_unref (loose);

  guint present = 0;

  for (guint i = 0; i < self->pack->mods->len; i++)
    {
      CnPackMod *mod = g_ptr_array_index (self->pack->mods, i);

      if (cn_install_find_folder (mod, self->mods) != NULL)
        present++;
    }

  gchar *counts = g_strdup_printf ("%u of %u mods enabled · %u/%u on disk",
                                   enabled->len, self->pack->mods->len,
                                   present, self->pack->mods->len);
  gtk_label_set_text (GTK_LABEL (self->pack_counts), counts);
  g_free (counts);

  g_hash_table_destroy (enabled_set);
  g_ptr_array_unref (enabled);

  gtk_tree_view_expand_all (GTK_TREE_VIEW (self->pack_view));
}

static void
update_playstyle_labels (CnWindow *self)
{
  if (self->selection == NULL)
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_playstyle), "Not selected");
      gtk_label_set_text (GTK_LABEL (self->lbl_selection), "No selection");
      return;
    }

  CnPackPlaystyle *style = find_playstyle (self->pack,
                                           self->selection->playstyle_id);

  gtk_label_set_text (GTK_LABEL (self->lbl_playstyle),
                      style != NULL ? style->name
                                    : (self->selection->playstyle_id != NULL
                                         ? self->selection->playstyle_id
                                         : "Not selected"));

  GPtrArray *enabled = cn_deps_resolve_full (
    self->pack, self->selection->groups, self->selection->enabled_mods,
    self->selection->disabled_mods, NULL, NULL);
  gchar *text = g_strdup_printf ("%u mods enabled", enabled->len);
  gtk_label_set_text (GTK_LABEL (self->lbl_selection), text);
  g_free (text);
  g_ptr_array_unref (enabled);
}

static void
on_playstyle_changed (GtkComboBox *combo, CnWindow *self)
{
  if (self->updating_combo || self->pack == NULL)
    return;

  const gchar *id = gtk_combo_box_get_active_id (combo);

  if (id == NULL)
    return;

  CnSelection *next = cn_selection_for_playstyle (self->pack, id);

  if (next == NULL)
    return;

  g_clear_pointer (&self->selection, cn_selection_free);
  self->selection = next;
  save_selection (self);
  populate_pack_view (self);
  update_playstyle_labels (self);
}

static void
on_pack_toggled (GtkCellRendererToggle *renderer,
                 gchar *path_string,
                 CnWindow *self)
{
  (void) renderer;

  if (self->pack == NULL || self->selection == NULL)
    return;

  GtkTreeModel *model = GTK_TREE_MODEL (self->pack_store);
  GtkTreeIter iter;

  if (!gtk_tree_model_get_iter_from_string (model, &iter, path_string))
    return;

  gboolean enabled = FALSE;
  gboolean is_group = FALSE;
  gboolean toggleable = FALSE;
  gchar *key = NULL;

  gtk_tree_model_get (model, &iter,
                      PCOL_ENABLED, &enabled,
                      PCOL_IS_GROUP, &is_group,
                      PCOL_TOGGLEABLE, &toggleable,
                      PCOL_KEY, &key,
                      -1);

  if (!toggleable || key == NULL || *key == '\0')
    {
      g_free (key);
      return;
    }

  if (is_group)
    {
      cn_selection_set_group (self->selection, key, !enabled);
      save_selection (self);
      populate_pack_view (self);
      update_playstyle_labels (self);
      g_free (key);
      return;
    }

  CnPackMod *mod = cn_pack_find_mod (self->pack, key);

  if (mod == NULL || mod->role == CN_ROLE_CORE)
    {
      g_free (key);
      return;
    }

  if (enabled)
    {
      GPtrArray *resolved = cn_deps_resolve_full (
        self->pack, self->selection->groups, self->selection->enabled_mods,
        self->selection->disabled_mods, NULL, NULL);
      GPtrArray *dependents = cn_deps_dependents (self->pack, key, resolved);

      g_ptr_array_unref (resolved);

      if (dependents->len > 0)
        {
          gchar *names = join_mod_names (self->pack, dependents);
          GtkWidget *dialog = gtk_message_dialog_new (
            GTK_WINDOW (self), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
            GTK_MESSAGE_WARNING, GTK_BUTTONS_YES_NO,
            "Disable “%s” and its dependents?", mod->name);
          gtk_message_dialog_format_secondary_text (
            GTK_MESSAGE_DIALOG (dialog),
            "These enabled mods require it:\n\n%s\n\nDisabling them together "
            "keeps the selection valid.", names);
          gint response = gtk_dialog_run (GTK_DIALOG (dialog));
          gtk_widget_destroy (dialog);
          g_free (names);

          if (response != GTK_RESPONSE_YES)
            {
              g_ptr_array_unref (dependents);
              g_free (key);
              return;
            }

          for (guint i = 0; i < dependents->len; i++)
            cn_selection_set_mod (self->selection,
                                  g_ptr_array_index (dependents, i), FALSE);
        }

      g_ptr_array_unref (dependents);
      cn_selection_set_mod (self->selection, key, FALSE);
    }
  else
    {
      cn_selection_set_mod (self->selection, key, TRUE);
    }

  save_selection (self);
  populate_pack_view (self);
  update_playstyle_labels (self);
  g_free (key);
}

static void
open_mod_page (CnWindow *self, CnPackMod *mod)
{
  if (mod == NULL || mod->nexus_mod_id <= 0)
    return;

  gchar *url = g_strdup_printf (
    "https://www.nexusmods.com/%s/mods/%" G_GINT64_FORMAT,
    CN_NEXUS_GAME_DOMAIN, mod->nexus_mod_id);
  GError *error = NULL;

  if (!g_app_info_launch_default_for_uri (url, NULL, &error))
    {
      show_message (self, GTK_MESSAGE_WARNING, "Cannot open the Nexus page",
                    error != NULL ? error->message : url);
      g_clear_error (&error);
    }

  g_free (url);
}

static void
on_mod_download_activate (GtkMenuItem *item, CnWindow *self)
{
  const gchar *key = g_object_get_data (G_OBJECT (item), "mod-key");
  CnPackMod *mod = key != NULL ? cn_pack_find_mod (self->pack, key) : NULL;

  if (mod == NULL)
    return;

  if (mod->nexus_mod_id > 0 && mod->file_id > 0)
    download_nexus_file (self, mod->nexus_mod_id, mod->file_id);
  else
    show_message (self, GTK_MESSAGE_INFO, "No Nexus file pinned",
                  "This pack entry has no Nexus mod/file id yet. Install the "
                  "archive from the Files page instead.");
}

static void
on_mod_page_activate (GtkMenuItem *item, CnWindow *self)
{
  const gchar *key = g_object_get_data (G_OBJECT (item), "mod-key");

  open_mod_page (self, key != NULL ? cn_pack_find_mod (self->pack, key) : NULL);
}

static void
on_pack_row_activated (GtkTreeView *view,
                       GtkTreePath *path,
                       GtkTreeViewColumn *column,
                       CnWindow *self)
{
  (void) view;
  (void) column;

  GtkTreeIter iter;
  gboolean is_group = FALSE;
  gchar *key = NULL;

  if (!gtk_tree_model_get_iter (GTK_TREE_MODEL (self->pack_store), &iter, path))
    return;

  gtk_tree_model_get (GTK_TREE_MODEL (self->pack_store), &iter,
                      PCOL_IS_GROUP, &is_group, PCOL_KEY, &key, -1);

  if (!is_group && key != NULL && *key != '\0')
    open_mod_page (self, cn_pack_find_mod (self->pack, key));

  g_free (key);
}

static gboolean
on_pack_button_press (GtkWidget *widget, GdkEventButton *event, CnWindow *self)
{
  if (event->type != GDK_BUTTON_PRESS || event->button != 3)
    return FALSE;

  GtkTreePath *path = NULL;

  if (!gtk_tree_view_get_path_at_pos (GTK_TREE_VIEW (widget), event->x, event->y,
                                     &path, NULL, NULL, NULL))
    return FALSE;

  GtkTreeModel *model = GTK_TREE_MODEL (self->pack_store);
  GtkTreeIter iter;
  gboolean is_group = FALSE;
  gchar *key = NULL;

  if (gtk_tree_model_get_iter (model, &iter, path))
    gtk_tree_model_get (model, &iter, PCOL_IS_GROUP, &is_group,
                        PCOL_KEY, &key, -1);

  gtk_tree_path_free (path);

  if (is_group || key == NULL || *key == '\0')
    {
      g_free (key);
      return FALSE;
    }

  GtkWidget *menu = gtk_menu_new ();
  GtkWidget *download = gtk_menu_item_new_with_label ("Download from Nexus");
  GtkWidget *page = gtk_menu_item_new_with_label ("Open Nexus page");

  g_object_set_data_full (G_OBJECT (download), "mod-key", g_strdup (key),
                          g_free);
  g_object_set_data_full (G_OBJECT (page), "mod-key", g_strdup (key), g_free);
  g_signal_connect (download, "activate",
                    G_CALLBACK (on_mod_download_activate), self);
  g_signal_connect (page, "activate", G_CALLBACK (on_mod_page_activate), self);
  gtk_menu_shell_append (GTK_MENU_SHELL (menu), download);
  gtk_menu_shell_append (GTK_MENU_SHELL (menu), page);
  gtk_widget_show_all (menu);
  gtk_menu_popup_at_pointer (GTK_MENU (menu), (GdkEvent *) event);
  g_free (key);

  return TRUE;
}

static GtkWidget *
build_mods (CnWindow *self)
{
  GtkWidget *box = make_page_box ();

  GtkWidget *toolbar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);

  GtkWidget *label = gtk_label_new ("Playstyle");
  gtk_style_context_add_class (gtk_widget_get_style_context (label),
                               "dim-label");
  gtk_box_pack_start (GTK_BOX (toolbar), label, FALSE, FALSE, 0);

  self->playstyle_combo = gtk_combo_box_text_new ();
  gtk_widget_set_size_request (self->playstyle_combo, 220, -1);
  g_signal_connect (self->playstyle_combo, "changed",
                    G_CALLBACK (on_playstyle_changed), self);
  gtk_box_pack_start (GTK_BOX (toolbar), self->playstyle_combo, FALSE, FALSE, 0);

  self->pack_counts = gtk_label_new ("");
  gtk_style_context_add_class (gtk_widget_get_style_context (self->pack_counts),
                               "cn-pill");
  gtk_style_context_add_class (gtk_widget_get_style_context (self->pack_counts),
                               "cn-pill-info");
  gtk_box_pack_end (GTK_BOX (toolbar), self->pack_counts, FALSE, FALSE, 0);

  self->pack_store = gtk_tree_store_new (PCOL_COUNT,
                                         G_TYPE_BOOLEAN, /* enabled     */
                                         G_TYPE_STRING,  /* name        */
                                         G_TYPE_STRING,  /* role        */
                                         G_TYPE_STRING,  /* group       */
                                         G_TYPE_STRING,  /* status      */
                                         G_TYPE_STRING,  /* dependencies*/
                                         G_TYPE_STRING,  /* key         */
                                         G_TYPE_BOOLEAN, /* is group    */
                                         G_TYPE_BOOLEAN  /* toggleable  */);

  self->pack_view = gtk_tree_view_new_with_model (GTK_TREE_MODEL (self->pack_store));
  gtk_tree_view_set_headers_clickable (GTK_TREE_VIEW (self->pack_view), TRUE);
  g_signal_connect (self->pack_view, "button-press-event",
                    G_CALLBACK (on_pack_button_press), self);
  g_signal_connect (self->pack_view, "row-activated",
                    G_CALLBACK (on_pack_row_activated), self);

  GtkCellRenderer *toggle = gtk_cell_renderer_toggle_new ();
  GtkTreeViewColumn *toggle_column = gtk_tree_view_column_new_with_attributes (
    "On", toggle, "active", PCOL_ENABLED, "activatable", PCOL_TOGGLEABLE, NULL);
  gtk_tree_view_append_column (GTK_TREE_VIEW (self->pack_view), toggle_column);
  g_signal_connect (toggle, "toggled", G_CALLBACK (on_pack_toggled), self);

  GtkCellRenderer *name = gtk_cell_renderer_text_new ();
  GtkTreeViewColumn *name_column = gtk_tree_view_column_new_with_attributes (
    "Mod", name, "text", PCOL_NAME, NULL);
  gtk_tree_view_column_set_expand (name_column, TRUE);
  gtk_tree_view_append_column (GTK_TREE_VIEW (self->pack_view), name_column);

  GtkCellRenderer *role = gtk_cell_renderer_text_new ();
  GtkTreeViewColumn *role_column = gtk_tree_view_column_new_with_attributes (
    "Role", role, "text", PCOL_ROLE, NULL);
  gtk_tree_view_append_column (GTK_TREE_VIEW (self->pack_view), role_column);

  GtkCellRenderer *group = gtk_cell_renderer_text_new ();
  GtkTreeViewColumn *group_column = gtk_tree_view_column_new_with_attributes (
    "Group", group, "text", PCOL_GROUP, NULL);
  gtk_tree_view_append_column (GTK_TREE_VIEW (self->pack_view), group_column);

  GtkCellRenderer *status = gtk_cell_renderer_text_new ();
  GtkTreeViewColumn *status_column = gtk_tree_view_column_new_with_attributes (
    "On disk", status, "text", PCOL_STATUS, NULL);
  gtk_tree_view_append_column (GTK_TREE_VIEW (self->pack_view), status_column);

  GtkCellRenderer *deps = gtk_cell_renderer_text_new ();
  GtkTreeViewColumn *deps_column = gtk_tree_view_column_new_with_attributes (
    "Requires", deps, "text", PCOL_DEPS, NULL);
  gtk_tree_view_column_set_expand (deps_column, TRUE);
  gtk_tree_view_append_column (GTK_TREE_VIEW (self->pack_view), deps_column);

  GtkWidget *scroll = make_framed_scroll (self->pack_view);

  gtk_box_pack_start (GTK_BOX (box), make_title ("Mods"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Required mods cannot be disabled. "
                                     "Optional groups and mods can be toggled; "
                                     "required dependencies are pulled in "
                                     "automatically and protected when you try "
                                     "to disable something that depends on "
                                     "them. Right-click a mod to download it "
                                     "from Nexus or open its page."),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), toolbar, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), scroll, TRUE, TRUE, 0);

  return box;
}

/* ------------------------------------------------------------------------- */
/* Files on disk page                                                        */
/* ------------------------------------------------------------------------- */

typedef struct
{
  gchar *archive;
  gchar *name;
  gchar *mods_dir;
} InstallRequest;

typedef struct
{
  gchar *installed;
  gchar *error;
} InstallOutcome;

static void
install_request_free (InstallRequest *request)
{
  if (request == NULL)
    return;

  g_free (request->archive);
  g_free (request->name);
  g_free (request->mods_dir);
  g_free (request);
}

static void
install_outcome_free (InstallOutcome *outcome)
{
  if (outcome == NULL)
    return;

  g_free (outcome->installed);
  g_free (outcome->error);
  g_free (outcome);
}

static gchar *
archive_display_name (const gchar *path)
{
  gchar *base = g_path_get_basename (path);
  gchar *dot = strrchr (base, '.');

  /* Handle .tar.gz/.tar.xz as well as single-extension archives. */
  if (dot != NULL)
    *dot = '\0';

  gchar *dot2 = strrchr (base, '.');

  if (dot2 != NULL && g_strcmp0 (dot2 + 1, "tar") == 0)
    *dot2 = '\0';

  return base;
}

static void
install_archive_worker (GTask *task,
                        gpointer source,
                        gpointer task_data,
                        GCancellable *cancellable)
{
  (void) source;
  (void) cancellable;

  InstallRequest *request = task_data;
  CnArchiveIdentity identity = {
    .mod_id = 0,
    .file_id = 0,
    .name = request->name,
    .nexus_name = request->name,
    .version = NULL,
    .author = NULL,
  };
  GError *error = NULL;
  gchar *installed = NULL;
  gboolean ok = cn_archive_install (request->archive, request->mods_dir,
                                    &identity, &installed, &error);

  InstallOutcome *outcome = g_new0 (InstallOutcome, 1);

  if (ok)
    outcome->installed = installed;
  else
    {
      outcome->error = g_strdup (error != NULL ? error->message
                                               : "Install failed");
      g_free (installed);
    }

  g_clear_error (&error);
  g_task_return_pointer (task, outcome, (GDestroyNotify) install_outcome_free);
}

static void
on_install_finished (GObject *source, GAsyncResult *result, gpointer user_data)
{
  CnWindow *self = CN_WINDOW (source);
  GtkWidget *dialog = user_data;
  GError *error = NULL;
  InstallOutcome *outcome = g_task_propagate_pointer (G_TASK (result), &error);
  gchar *detail = NULL;

  if (dialog != NULL)
    gtk_widget_hide (dialog);

  if (outcome != NULL && outcome->error == NULL)
    {
      detail = g_strdup_printf ("Installed to:\n%s", outcome->installed);
      show_message (self, GTK_MESSAGE_INFO, "Archive installed", detail);
      refresh_data (self);
    }
  else
    {
      detail = g_strdup (outcome != NULL ? outcome->error
                                         : (error != NULL ? error->message
                                                          : "Install failed"));
      show_message (self, GTK_MESSAGE_ERROR, "Cannot install archive", detail);
    }

  g_free (detail);
  install_outcome_free (outcome);
  g_clear_error (&error);

  if (dialog != NULL)
    gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
}

static void
start_archive_install (CnWindow *self, const gchar *archive)
{
  if (self->mods_dir == NULL)
    {
      show_message (self, GTK_MESSAGE_ERROR, "No mods folder",
                    "Cyber Nexus could not find a mods folder to install "
                    "into. Set CYBER_NEXUS_MODS_DIR or install the game and "
                    "rescan.");
      return;
    }

  if (archive == NULL)
    return;

  InstallRequest *request = g_new0 (InstallRequest, 1);
  request->archive = g_strdup (archive);
  request->name = archive_display_name (archive);
  request->mods_dir = g_strdup (self->mods_dir);

  GtkWidget *progress = gtk_dialog_new_with_buttons (
    "Installing archive", GTK_WINDOW (self),
    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    NULL, NULL, NULL);
  GtkWidget *content = gtk_dialog_get_content_area (GTK_DIALOG (progress));
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  GtkWidget *spinner = gtk_spinner_new ();
  GtkWidget *label = gtk_label_new (NULL);
  gchar *message = g_strdup_printf (
    "Extracting and installing %s…\nCyber Nexus checks every archive path and "
    "rejects links, device nodes and parent traversal.", request->name);

  gtk_label_set_text (GTK_LABEL (label), message);
  gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (label), 48);
  gtk_widget_set_margin_start (box, 16);
  gtk_widget_set_margin_end (box, 16);
  gtk_widget_set_margin_top (box, 16);
  gtk_widget_set_margin_bottom (box, 16);
  gtk_box_pack_start (GTK_BOX (box), spinner, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), label, TRUE, TRUE, 0);
  gtk_container_add (GTK_CONTAINER (content), box);
  gtk_widget_show_all (progress);
  gtk_spinner_start (GTK_SPINNER (spinner));

  GTask *task = g_task_new (self, NULL, on_install_finished, progress);
  g_task_set_task_data (task, request, (GDestroyNotify) install_request_free);
  g_task_run_in_thread (task, install_archive_worker);
  g_object_unref (task);

  gtk_dialog_run (GTK_DIALOG (progress));
  gtk_widget_destroy (progress);

  g_free (message);
}

static void
on_install_archive_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  if (self->mods_dir == NULL)
    {
      show_message (self, GTK_MESSAGE_ERROR, "No mods folder",
                    "Cyber Nexus could not find a mods folder to install "
                    "into. Set CYBER_NEXUS_MODS_DIR or install the game and "
                    "rescan.");
      return;
    }

  GtkWidget *chooser = gtk_file_chooser_dialog_new (
    "Install mod archive", GTK_WINDOW (self),
    GTK_FILE_CHOOSER_ACTION_OPEN, "_Cancel", GTK_RESPONSE_CANCEL,
    "_Choose", GTK_RESPONSE_ACCEPT, NULL);
  GtkFileFilter *filter = gtk_file_filter_new ();

  gtk_file_filter_set_name (filter, "Mod archives");
  gtk_file_filter_add_pattern (filter, "*.zip");
  gtk_file_filter_add_pattern (filter, "*.7z");
  gtk_file_filter_add_pattern (filter, "*.rar");
  gtk_file_filter_add_pattern (filter, "*.tar");
  gtk_file_filter_add_pattern (filter, "*.tar.gz");
  gtk_file_filter_add_pattern (filter, "*.tgz");
  gtk_file_filter_add_pattern (filter, "*.tar.xz");
  gtk_file_filter_add_pattern (filter, "*.txz");
  gtk_file_chooser_add_filter (GTK_FILE_CHOOSER (chooser), filter);

  if (gtk_dialog_run (GTK_DIALOG (chooser)) != GTK_RESPONSE_ACCEPT)
    {
      gtk_widget_destroy (chooser);
      return;
    }

  gchar *archive = gtk_file_chooser_get_filename (GTK_FILE_CHOOSER (chooser));
  gtk_widget_destroy (chooser);

  if (archive == NULL)
    return;

  start_archive_install (self, archive);
  g_free (archive);
}

/* Drag and drop: accepts an archive dropped on the Files page. */
static void
on_files_drag_data (GtkWidget *widget,
                    GdkDragContext *context,
                    gint x,
                    gint y,
                    GtkSelectionData *data,
                    guint info,
                    guint time,
                    CnWindow *self)
{
  (void) widget;
  (void) x;
  (void) y;
  (void) info;

  gchar **uris = gtk_selection_data_get_uris (data);

  if (uris == NULL || uris[0] == NULL)
    {
      gtk_drag_finish (context, FALSE, FALSE, time);
      return;
    }

  gchar *path = g_filename_from_uri (uris[0], NULL, NULL);

  g_strfreev (uris);

  if (path == NULL)
    {
      gtk_drag_finish (context, FALSE, FALSE, time);
      return;
    }

  start_archive_install (self, path);
  g_free (path);
  gtk_drag_finish (context, TRUE, FALSE, time);
}

static void
add_text_column (GtkWidget *view, const gchar *title, gint column,
                 gboolean expand)
{
  GtkCellRenderer *renderer = gtk_cell_renderer_text_new ();
  GtkTreeViewColumn *tree_column = gtk_tree_view_column_new_with_attributes (
    title, renderer, "text", column, NULL);

  gtk_tree_view_column_set_expand (tree_column, expand);
  gtk_tree_view_append_column (GTK_TREE_VIEW (view), tree_column);
}

static gboolean
files_visible (GtkTreeModel *model, GtkTreeIter *iter, gpointer user_data)
{
  CnWindow *self = user_data;
  const gchar *query = gtk_entry_get_text (GTK_ENTRY (self->files_search));

  if (query == NULL || *query == '\0')
    return TRUE;

  gchar *folded_query = g_utf8_casefold (query, -1);
  gchar *name = NULL;
  gchar *author = NULL;
  gchar *source = NULL;
  gboolean visible = FALSE;

  gtk_tree_model_get (model, iter, FCOL_NAME, &name, FCOL_AUTHOR, &author,
                      FCOL_SOURCE, &source, -1);

  const gchar *fields[] = { name, author, source };

  for (guint i = 0; i < G_N_ELEMENTS (fields) && !visible; i++)
    {
      if (fields[i] == NULL)
        continue;

      gchar *folded = g_utf8_casefold (fields[i], -1);
      visible = strstr (folded, folded_query) != NULL;
      g_free (folded);
    }

  g_free (name);
  g_free (author);
  g_free (source);
  g_free (folded_query);
  return visible;
}

static void
update_files_count (CnWindow *self)
{
  if (self->files_filter == NULL || self->lbl_files_count == NULL)
    return;

  GtkTreeModel *model = GTK_TREE_MODEL (self->files_filter);
  GtkTreeIter iter;
  guint count = 0;

  if (gtk_tree_model_get_iter_first (model, &iter))
    do
      count++;
    while (gtk_tree_model_iter_next (model, &iter));

  gchar *text = g_strdup_printf ("%u mods", count);
  gtk_label_set_text (GTK_LABEL (self->lbl_files_count), text);
  g_free (text);
}

static void
on_files_search_changed (GtkSearchEntry *entry, CnWindow *self)
{
  (void) entry;

  gtk_tree_model_filter_refilter (self->files_filter);
  update_files_count (self);
}

static GtkWidget *
build_files (CnWindow *self)
{
  GtkWidget *box = make_page_box ();

  self->files_store = gtk_list_store_new (FCOL_COUNT,
                                          G_TYPE_STRING, /* name    */
                                          G_TYPE_STRING, /* author  */
                                          G_TYPE_STRING, /* version */
                                          G_TYPE_STRING, /* source  */
                                          G_TYPE_STRING  /* size    */);

  self->files_filter = GTK_TREE_MODEL_FILTER (
    gtk_tree_model_filter_new (GTK_TREE_MODEL (self->files_store), NULL));
  gtk_tree_model_filter_set_visible_func (self->files_filter, files_visible,
                                          self, NULL);

  self->files_view = gtk_tree_view_new_with_model (
    GTK_TREE_MODEL (self->files_filter));
  gtk_tree_view_set_headers_clickable (GTK_TREE_VIEW (self->files_view), TRUE);

  /* Accept a mod archive dropped anywhere on the list. */
  GtkTargetEntry drop_targets[] = {
    { "text/uri-list", 0, 0 },
  };
  gtk_drag_dest_set (self->files_view, GTK_DEST_DEFAULT_ALL, drop_targets,
                     G_N_ELEMENTS (drop_targets), GDK_ACTION_COPY);
  g_signal_connect (self->files_view, "drag-data-received",
                    G_CALLBACK (on_files_drag_data), self);

  add_text_column (self->files_view, "Name", FCOL_NAME, TRUE);
  add_text_column (self->files_view, "Author", FCOL_AUTHOR, FALSE);
  add_text_column (self->files_view, "Version", FCOL_VERSION, FALSE);
  add_text_column (self->files_view, "Source", FCOL_SOURCE, FALSE);
  add_text_column (self->files_view, "On disk", FCOL_SIZE, FALSE);

  GtkWidget *toolbar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
  GtkWidget *install = gtk_button_new_with_label ("Install archive…");
  g_signal_connect (install, "clicked",
                    G_CALLBACK (on_install_archive_clicked), self);
  gtk_style_context_add_class (gtk_widget_get_style_context (install),
                               "suggested-action");
  gtk_box_pack_start (GTK_BOX (toolbar), install, FALSE, FALSE, 0);

  self->files_search = gtk_search_entry_new ();
  gtk_entry_set_placeholder_text (GTK_ENTRY (self->files_search),
                                  "Filter by name, author, or source");
  gtk_widget_set_hexpand (self->files_search, TRUE);
  g_signal_connect (self->files_search, "search-changed",
                    G_CALLBACK (on_files_search_changed), self);
  gtk_box_pack_start (GTK_BOX (toolbar), self->files_search, TRUE, TRUE, 0);

  self->lbl_files_count = make_pill ("0 mods", "cn-pill-info");
  gtk_box_pack_start (GTK_BOX (toolbar), self->lbl_files_count, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (box), make_title ("Files"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Mod folders discovered on disk. "
                                     "Personal = local overlay content that is "
                                     "never uploaded. Nexus = metadata found "
                                     "for a mod the public pack can fetch. "
                                     "Archives install into the mods folder "
                                     "as their own folder; you can also drop "
                                     "an archive onto the list."),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), toolbar, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), make_framed_scroll (self->files_view),
                      TRUE, TRUE, 0);

  return box;
}

/* ------------------------------------------------------------------------- */
/* Nexus store                                                               */
/* ------------------------------------------------------------------------- */

typedef struct
{
  gint64 mod_id;
  gchar *name;
  gchar *author;
  gchar *version;
} StoreModRef;

static void
store_mod_ref_free (StoreModRef *ref)
{
  if (ref == NULL)
    return;

  g_free (ref->name);
  g_free (ref->author);
  g_free (ref->version);
  g_free (ref);
}

static StoreModRef *
store_mod_ref_new (CnStoreMod *mod)
{
  StoreModRef *ref = g_new0 (StoreModRef, 1);

  ref->mod_id = mod->mod_id;
  ref->name = g_strdup (mod->name);
  ref->author = g_strdup (mod->author);
  ref->version = g_strdup (mod->version);
  return ref;
}

static gboolean
store_mod_installed (CnWindow *self, gint64 mod_id)
{
  for (guint i = 0; self->mods != NULL && i < self->mods->len; i++)
    {
      CnMod *mod = g_ptr_array_index (self->mods, i);

      if (mod->mod_id == mod_id)
        return TRUE;
    }

  return FALSE;
}

static gchar *
format_store_count (guint64 value)
{
  if (value >= 1000000)
    return g_strdup_printf ("%.1fM", value / 1000000.0);

  if (value >= 1000)
    return g_strdup_printf ("%.1fk", value / 1000.0);

  return g_strdup_printf ("%" G_GUINT64_FORMAT, value);
}

static void
on_store_view_clicked (GtkButton *button, CnWindow *self)
{
  StoreModRef *ref = g_object_get_data (G_OBJECT (button), "store-mod");

  if (ref == NULL || ref->mod_id <= 0)
    return;

  gchar *url = g_strdup_printf (
    "https://www.nexusmods.com/%s/mods/%" G_GINT64_FORMAT,
    CN_NEXUS_GAME_DOMAIN, ref->mod_id);
  GError *error = NULL;

  if (!g_app_info_launch_default_for_uri (url, NULL, &error))
    {
      show_message (self, GTK_MESSAGE_WARNING, "Cannot open the Nexus page",
                    error != NULL ? error->message : url);
      g_clear_error (&error);
    }

  g_free (url);
}

static void
open_store_file_page (gint64 mod_id)
{
  gchar *url = g_strdup_printf (
    "https://www.nexusmods.com/%s/mods/%" G_GINT64_FORMAT "?tab=files",
    CN_NEXUS_GAME_DOMAIN, mod_id);
  GError *error = NULL;

  g_app_info_launch_default_for_uri (url, NULL, &error);
  g_clear_error (&error);
  g_free (url);
}

typedef struct
{
  gint64 mod_id;
  gchar *name;
  gchar *author;
  gchar *version;
  gchar *mods_dir;
  gchar *downloads_dir;
  gchar *api_key;
  GtkWidget *bar;
  GtkWidget *label;
} StoreInstallRequest;

typedef struct
{
  gchar *installed;
  gchar *file;
  gchar *error;
} StoreInstallResult;

typedef struct
{
  GtkWidget *bar;
  GtkWidget *label;
  gchar *stage;
  guint64 received;
  guint64 total;
} StoreProgressUpdate;

static void
store_install_request_free (StoreInstallRequest *request)
{
  if (request == NULL)
    return;

  g_free (request->name);
  g_free (request->author);
  g_free (request->version);
  g_free (request->mods_dir);
  g_free (request->downloads_dir);
  g_free (request->api_key);

  if (request->bar != NULL)
    g_object_unref (request->bar);

  if (request->label != NULL)
    g_object_unref (request->label);

  g_free (request);
}

static void
store_install_result_free (StoreInstallResult *result)
{
  if (result == NULL)
    return;

  g_free (result->installed);
  g_free (result->file);
  g_free (result->error);
  g_free (result);
}

static gboolean
apply_store_progress (gpointer user_data)
{
  StoreProgressUpdate *update = user_data;

  if (update->bar != NULL)
    {
      if (update->total > 0)
        gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (update->bar),
                                       (gdouble) update->received /
                                       (gdouble) update->total);
      else
        gtk_progress_bar_pulse (GTK_PROGRESS_BAR (update->bar));
    }

  if (update->label != NULL && update->stage != NULL)
    {
      if (update->total > 0)
        {
          gchar *text = g_strdup_printf (
            "%s\n%u%% · %.1f / %.1f MB", update->stage,
            (guint) ((gdouble) update->received * 100.0 /
                     (gdouble) update->total),
            update->received / (1024.0 * 1024.0),
            update->total / (1024.0 * 1024.0));
          gtk_label_set_text (GTK_LABEL (update->label), text);
          g_free (text);
        }
      else
        gtk_label_set_text (GTK_LABEL (update->label), update->stage);
    }

  g_free (update->stage);

  if (update->bar != NULL)
    g_object_unref (update->bar);

  if (update->label != NULL)
    g_object_unref (update->label);

  g_free (update);
  return G_SOURCE_REMOVE;
}

static void
store_install_progress (const gchar *stage,
                        guint64 received,
                        guint64 total,
                        gpointer user_data)
{
  StoreInstallRequest *request = user_data;
  StoreProgressUpdate *update = g_new0 (StoreProgressUpdate, 1);

  update->bar = request->bar != NULL ? g_object_ref (request->bar) : NULL;
  update->label = request->label != NULL
                    ? g_object_ref (request->label) : NULL;
  update->stage = g_strdup (stage);
  update->received = received;
  update->total = total;

  g_idle_add (apply_store_progress, update);
}

static void
store_install_worker (GTask *task,
                      gpointer source,
                      gpointer task_data,
                      GCancellable *cancellable)
{
  (void) source;
  (void) cancellable;

  StoreInstallRequest *request = task_data;
  StoreInstallResult *result = g_new0 (StoreInstallResult, 1);
  GError *error = NULL;
  gchar *installed = NULL;
  gchar *file = NULL;

  if (cn_store_install (request->mod_id, request->name, request->author,
                        request->version, request->mods_dir,
                        request->downloads_dir, request->api_key,
                        store_install_progress, request, &installed, &file,
                        &error))
    {
      result->installed = installed;
      result->file = file;
    }
  else
    {
      result->error = g_strdup (error != NULL ? error->message
                                              : "Install failed");
      g_clear_error (&error);
      g_free (installed);
      g_free (file);
    }

  g_task_return_pointer (task, result,
                         (GDestroyNotify) store_install_result_free);
}

static void
on_store_install_finished (GObject *source,
                           GAsyncResult *result,
                           gpointer user_data)
{
  CnWindow *self = CN_WINDOW (source);
  GtkWidget *dialog = user_data;
  GError *error = NULL;
  StoreInstallResult *finished = g_task_propagate_pointer (
    G_TASK (result), &error);

  (void) self;

  if (finished == NULL)
    {
      GtkWidget *label = g_object_get_data (G_OBJECT (dialog), "status-label");
      gtk_label_set_text (GTK_LABEL (label),
                          error != NULL ? error->message : "Install failed");
      g_clear_error (&error);
      gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
      return;
    }

  g_object_set_data_full (G_OBJECT (dialog), "install-result", finished,
                          (GDestroyNotify) store_install_result_free);

  if (finished->error != NULL)
    {
      GtkWidget *label = g_object_get_data (G_OBJECT (dialog), "status-label");
      gtk_label_set_text (GTK_LABEL (label), finished->error);
    }

  gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
}

static void
on_store_install_clicked (GtkButton *button, CnWindow *self)
{
  StoreModRef *ref = g_object_get_data (G_OBJECT (button), "store-mod");

  if (ref == NULL)
    return;

  CnSettings *settings = cn_settings_load ();
  CnNexusToken *token = cn_nexus_token_load ();
  gboolean has_key = settings->api_key != NULL && *settings->api_key != '\0';

  if ((token == NULL || !token->premium) && !has_key)
    {
      if (token != NULL)
        {
          open_store_file_page (ref->mod_id);
          show_message (
            self, GTK_MESSAGE_INFO, "Free Nexus account",
            "Nexus does not allow direct downloads for free accounts. The mod "
            "page opened in your browser with the files tab selected.\n\n"
            "Choose a file and press “Download with manager”; Cyber Nexus "
            "handles the nxm:// download, then install it from the Files page. "
            "Premium accounts install in one click.");
        }
      else
        {
          gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "settings");
          show_message (
            self, GTK_MESSAGE_INFO, "Sign in to install",
            "Sign in to Nexus from Settings to install mods from the store. "
            "A personal API key also works as a development fallback.");
        }

      cn_nexus_token_free (token);
      cn_settings_free (settings);
      return;
    }

  gchar *downloads = downloads_dir ();
  GtkWidget *dialog = gtk_dialog_new_with_buttons (
    "Installing from Nexus", GTK_WINDOW (self),
    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    NULL, NULL, NULL);
  GtkWidget *content = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
  GtkWidget *title = gtk_label_new (NULL);
  GtkWidget *label = gtk_label_new ("Preparing the download…");
  GtkWidget *bar = gtk_progress_bar_new ();
  gchar *heading = g_strdup_printf ("Installing %s",
                                    ref->name != NULL ? ref->name : "mod");

  gtk_label_set_text (GTK_LABEL (title), heading);
  gtk_label_set_xalign (GTK_LABEL (title), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (title),
                               "cn-row-title");
  gtk_label_set_xalign (GTK_LABEL (label), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (label), 52);
  gtk_progress_bar_set_pulse_step (GTK_PROGRESS_BAR (bar), 0.08);
  gtk_widget_set_margin_start (box, 18);
  gtk_widget_set_margin_end (box, 18);
  gtk_widget_set_margin_top (box, 16);
  gtk_widget_set_margin_bottom (box, 16);
  gtk_box_pack_start (GTK_BOX (box), title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), label, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), bar, FALSE, FALSE, 0);
  gtk_container_add (GTK_CONTAINER (content), box);
  g_object_set_data (G_OBJECT (dialog), "status-label", label);
  gtk_widget_show_all (dialog);
  gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
  gtk_window_set_deletable (GTK_WINDOW (dialog), FALSE);

  StoreInstallRequest *request = g_new0 (StoreInstallRequest, 1);
  request->mod_id = ref->mod_id;
  request->name = g_strdup (ref->name);
  request->author = g_strdup (ref->author);
  request->version = g_strdup (ref->version);
  request->mods_dir = g_strdup (self->mods_dir);
  request->downloads_dir = g_strdup (downloads);
  request->api_key = has_key ? g_strdup (settings->api_key) : NULL;
  request->bar = g_object_ref (bar);
  request->label = g_object_ref (label);

  GTask *task = g_task_new (self, NULL, on_store_install_finished, dialog);
  g_task_set_task_data (task, request,
                        (GDestroyNotify) store_install_request_free);
  g_task_run_in_thread (task, store_install_worker);
  g_object_unref (task);

  gtk_dialog_run (GTK_DIALOG (dialog));

  StoreInstallResult *finished = g_object_get_data (G_OBJECT (dialog),
                                                    "install-result");
  gboolean ok = finished != NULL && finished->error == NULL;
  gchar *installed_path = g_strdup (finished != NULL ? finished->installed
                                                     : NULL);
  gchar *install_error = g_strdup (finished != NULL ? finished->error : NULL);

  gtk_widget_destroy (dialog);

  if (ok)
    {
      gchar *name = g_strdup (ref->name != NULL ? ref->name : "The mod");

      refresh_data (self);
      gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "files");

      gchar *detail = g_strdup_printf (
        "%s was installed into the Cyber Nexus mod library.\n%s",
        name, installed_path != NULL ? installed_path : "");
      show_message (self, GTK_MESSAGE_INFO, "Mod installed", detail);
      g_free (detail);
      g_free (name);
    }
  else
    {
      gchar *detail = g_strdup_printf (
        "%s\n\nThe archive stays in Downloads if it was fetched, so you can "
        "retry or install it from the Files page.",
        install_error != NULL ? install_error
                              : "The mod could not be installed.");
      show_message (self, GTK_MESSAGE_ERROR, "Install failed", detail);
      g_free (detail);
    }

  g_free (installed_path);
  g_free (install_error);
  g_free (heading);
  g_free (downloads);
  cn_nexus_token_free (token);
  cn_settings_free (settings);
}

static void
on_store_uninstall_clicked (GtkButton *button, CnWindow *self)
{
  StoreModRef *ref = g_object_get_data (G_OBJECT (button), "store-mod");

  if (ref == NULL)
    return;

  gchar *journal = (self->game != NULL && self->game->game_path != NULL)
                     ? cn_deploy_journal_path (self->game->game_path) : NULL;
  gboolean deployed = journal != NULL &&
                      g_file_test (journal, G_FILE_TEST_IS_REGULAR);
  g_free (journal);

  if (deployed)
    {
      show_message (
        self, GTK_MESSAGE_WARNING, "Undeploy before removing mods",
        "A deployment journal is present. Undeploy the current selection from "
        "the Dashboard first, otherwise the game would keep files from a mod "
        "that is no longer in the library.");
      return;
    }

  GtkWidget *dialog = gtk_message_dialog_new (
    GTK_WINDOW (self), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    GTK_MESSAGE_QUESTION, GTK_BUTTONS_CANCEL,
    "Remove %s from the mod library?", ref->name != NULL ? ref->name : "mod");
  gtk_message_dialog_format_secondary_text (
    GTK_MESSAGE_DIALOG (dialog),
    "Cyber Nexus removes only folders whose meta.ini reports this Nexus mod "
    "id. Nothing outside the mod library is touched.");
  gtk_dialog_add_button (GTK_DIALOG (dialog), "Remove", GTK_RESPONSE_ACCEPT);

  if (gtk_dialog_run (GTK_DIALOG (dialog)) != GTK_RESPONSE_ACCEPT)
    {
      gtk_widget_destroy (dialog);
      return;
    }

  gtk_widget_destroy (dialog);

  GError *error = NULL;
  guint removed = cn_store_uninstall (ref->mod_id, self->mods_dir, &error);

  if (removed == 0)
    {
      show_message (self, GTK_MESSAGE_ERROR, "Nothing was removed",
                    error != NULL ? error->message
                                  : "No matching folder was found.");
      g_clear_error (&error);
      return;
    }

  gchar *name = g_strdup (ref->name != NULL ? ref->name : "the mod");

  refresh_data (self);

  gchar *detail = g_strdup_printf (
    "Removed %u folder%s for %s from the mod library.",
    removed, removed == 1 ? "" : "s", name);
  show_message (self, GTK_MESSAGE_INFO, "Mod removed", detail);
  g_free (detail);
  g_free (name);
  g_clear_error (&error);
}


typedef struct
{
  GtkWidget *image;
  gchar *url;
  GdkPixbuf *pixbuf;
} StoreThumbRequest;

static gboolean
apply_store_thumb (gpointer user_data)
{
  StoreThumbRequest *request = user_data;

  if (request->image != NULL && GTK_IS_IMAGE (request->image) &&
      request->pixbuf != NULL)
    gtk_image_set_from_pixbuf (GTK_IMAGE (request->image), request->pixbuf);

  g_clear_object (&request->pixbuf);
  if (request->image != NULL)
    g_object_unref (request->image);
  g_free (request->url);
  g_free (request);
  return G_SOURCE_REMOVE;
}

static void
store_thumb_worker (GTask *task, gpointer source, gpointer task_data,
                    GCancellable *cancellable)
{
  (void) source;
  (void) cancellable;
  StoreThumbRequest *request = task_data;
#ifdef HAVE_LIBSOUP
  SoupSession *session = soup_session_new_with_options (
    "user-agent", "cyber-nexus/" CN_VERSION " (Linux; GTK3)",
    "timeout", 20,
    NULL);
  SoupMessage *message = soup_message_new ("GET", request->url);
  GError *error = NULL;
  GBytes *bytes = soup_session_send_and_read (session, message, NULL, &error);

  if (bytes != NULL && SOUP_STATUS_IS_SUCCESSFUL (soup_message_get_status (message)))
    {
      gsize size = 0;
      const guint8 *data = g_bytes_get_data (bytes, &size);
      GInputStream *stream = g_memory_input_stream_new_from_data (data, size, NULL);
      GdkPixbuf *loaded = gdk_pixbuf_new_from_stream (stream, NULL, NULL);
      g_object_unref (stream);

      if (loaded != NULL)
        {
          gint w = gdk_pixbuf_get_width (loaded);
          gint h = gdk_pixbuf_get_height (loaded);
          gint target_h = 158;
          gint target_w = 280;
          if (w > 0 && h > 0)
            {
              gdouble scale = MAX ((gdouble) target_w / w, (gdouble) target_h / h);
              gint sw = MAX (target_w, (gint) (w * scale));
              gint sh = MAX (target_h, (gint) (h * scale));
              GdkPixbuf *scaled = gdk_pixbuf_scale_simple (loaded, sw, sh,
                                                           GDK_INTERP_BILINEAR);
              g_object_unref (loaded);
              if (scaled != NULL)
                {
                  gint x = MAX (0, (gdk_pixbuf_get_width (scaled) - target_w) / 2);
                  gint y = MAX (0, (gdk_pixbuf_get_height (scaled) - target_h) / 2);
                  request->pixbuf = gdk_pixbuf_new_subpixbuf (scaled, x, y,
                                                              MIN (target_w, gdk_pixbuf_get_width (scaled)),
                                                              MIN (target_h, gdk_pixbuf_get_height (scaled)));
                  g_object_unref (scaled);
                }
            }
          else
            {
              g_object_unref (loaded);
            }
        }
    }

  g_clear_pointer (&bytes, g_bytes_unref);
  g_clear_error (&error);
  g_object_unref (message);
  g_object_unref (session);
#endif
  g_idle_add (apply_store_thumb, request);
  g_task_return_boolean (task, TRUE);
}

static void
load_store_thumb (CnWindow *self, GtkWidget *image, const gchar *url)
{
#ifndef HAVE_LIBSOUP
  (void) self; (void) image; (void) url; return;
#else
  (void) self;
  if (url == NULL || *url == '\0')
    return;

  StoreThumbRequest *request = g_new0 (StoreThumbRequest, 1);
  request->image = g_object_ref (image);
  request->url = g_strdup (url);
  GTask *task = g_task_new (NULL, NULL, NULL, NULL);
  g_task_set_task_data (task, request, NULL);
  g_task_run_in_thread (task, store_thumb_worker);
  g_object_unref (task);
#endif
}

static void
clear_store_list (CnWindow *self)
{
  if (self->store_list == NULL)
    return;

  GList *children = gtk_container_get_children (GTK_CONTAINER (self->store_list));

  for (GList *item = children; item != NULL; item = item->next)
    gtk_widget_destroy (GTK_WIDGET (item->data));

  g_list_free (children);
}

static GtkWidget *
build_store_card (CnWindow *self, CnStoreMod *mod)
{
  gboolean installed = store_mod_installed (self, mod->mod_id);
  GtkWidget *card = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *image = gtk_image_new_from_icon_name (
    "image-x-generic-symbolic", GTK_ICON_SIZE_DIALOG);
  GtkWidget *body = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  GtkWidget *name = gtk_label_new (mod->name != NULL ? mod->name : "Mod");
  GtkWidget *meta = gtk_label_new (NULL);
  GtkWidget *summary = gtk_label_new (
    mod->summary != NULL && *mod->summary != '\0'
      ? mod->summary : "No summary provided.");
  GtkWidget *badges = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *view = gtk_button_new_with_label ("View");
  GtkWidget *install = gtk_button_new_with_label (installed ? "Reinstall"
                                                            : "Install");

  gtk_style_context_add_class (gtk_widget_get_style_context (card), "cn-store-card");
  gtk_style_context_add_class (gtk_widget_get_style_context (image), "cn-store-thumb");
  gtk_widget_set_size_request (image, 280, 158);
  gtk_widget_set_halign (image, GTK_ALIGN_FILL);
  gtk_widget_set_valign (image, GTK_ALIGN_CENTER);

  if (mod->picture_url != NULL && *mod->picture_url != '\0')
    load_store_thumb (self, image, mod->picture_url);

  gtk_widget_set_margin_start (body, 12);
  gtk_widget_set_margin_end (body, 12);
  gtk_widget_set_margin_top (body, 10);
  gtk_widget_set_margin_bottom (body, 12);

  gtk_label_set_xalign (GTK_LABEL (name), 0.0f);
  gtk_label_set_ellipsize (GTK_LABEL (name), PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars (GTK_LABEL (name), 28);
  gtk_style_context_add_class (gtk_widget_get_style_context (name), "cn-store-name");

  gchar *downloads = format_store_count (mod->downloads);
  gchar *endorsements = format_store_count (mod->endorsements);
  gchar *meta_text = g_strdup_printf (
    "%s\n%s downloads · %s endorsements",
    mod->author != NULL && *mod->author != '\0' ? mod->author : "Unknown author",
    downloads, endorsements);
  gtk_label_set_text (GTK_LABEL (meta), meta_text);
  gtk_label_set_xalign (GTK_LABEL (meta), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (meta), TRUE);
  gtk_style_context_add_class (gtk_widget_get_style_context (meta), "cn-store-meta");

  gtk_label_set_xalign (GTK_LABEL (summary), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (summary), TRUE);
  gtk_label_set_lines (GTK_LABEL (summary), 3);
  gtk_label_set_ellipsize (GTK_LABEL (summary), PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars (GTK_LABEL (summary), 30);
  gtk_style_context_add_class (gtk_widget_get_style_context (summary), "cn-store-summary");

  if (mod->category != NULL && *mod->category != '\0')
    gtk_box_pack_start (GTK_BOX (badges),
                        make_pill (mod->category, "cn-pill-info"), FALSE, FALSE, 0);
  if (installed)
    gtk_box_pack_start (GTK_BOX (badges), make_pill ("INSTALLED", "cn-pill-ok"),
                        FALSE, FALSE, 0);
  if (mod->adult)
    {
      GtkWidget *adult = gtk_label_new ("18+");
      gtk_style_context_add_class (gtk_widget_get_style_context (adult), "cn-store-age");
      gtk_box_pack_start (GTK_BOX (badges), adult, FALSE, FALSE, 0);
    }

  gtk_style_context_add_class (gtk_widget_get_style_context (view), "cn-ghost");
  gtk_style_context_add_class (gtk_widget_get_style_context (install), "suggested-action");
  g_object_set_data_full (G_OBJECT (view), "store-mod", store_mod_ref_new (mod),
                          (GDestroyNotify) store_mod_ref_free);
  g_object_set_data_full (G_OBJECT (install), "store-mod", store_mod_ref_new (mod),
                          (GDestroyNotify) store_mod_ref_free);
  g_signal_connect (view, "clicked", G_CALLBACK (on_store_view_clicked), self);
  g_signal_connect (install, "clicked", G_CALLBACK (on_store_install_clicked), self);

  if (installed)
    {
      GtkWidget *uninstall = gtk_button_new_with_label ("Uninstall");
      gtk_style_context_add_class (gtk_widget_get_style_context (uninstall), "cn-ghost");
      g_object_set_data_full (G_OBJECT (uninstall), "store-mod",
                              store_mod_ref_new (mod),
                              (GDestroyNotify) store_mod_ref_free);
      g_signal_connect (uninstall, "clicked",
                        G_CALLBACK (on_store_uninstall_clicked), self);
      gtk_box_pack_start (GTK_BOX (actions), uninstall, FALSE, FALSE, 0);
    }

  gtk_box_pack_start (GTK_BOX (actions), view, FALSE, FALSE, 0);
  gtk_box_pack_end (GTK_BOX (actions), install, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (body), name, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (body), meta, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (body), badges, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (body), summary, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (body), actions, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (card), image, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (card), body, TRUE, TRUE, 0);

  g_free (meta_text);
  g_free (downloads);
  g_free (endorsements);
  return card;
}

static void
populate_store (CnWindow *self)
{
  if (self->store_list == NULL)
    return;

  clear_store_list (self);

  if (self->store_mods == NULL || self->store_mods->len == 0)
    {
      GtkWidget *empty = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
      GtkWidget *icon = gtk_image_new_from_icon_name (
        "system-search-symbolic", GTK_ICON_SIZE_DIALOG);
      GtkWidget *title = gtk_label_new ("No mods found");
      GtkWidget *hint = make_dim_label (
        "Search for a mod, or browse what Cyberpunk 2077 players are using on Nexus.");
      gtk_widget_set_halign (empty, GTK_ALIGN_CENTER);
      gtk_widget_set_valign (empty, GTK_ALIGN_CENTER);
      gtk_widget_set_margin_top (empty, 36);
      gtk_label_set_justify (GTK_LABEL (hint), GTK_JUSTIFY_CENTER);
      gtk_style_context_add_class (gtk_widget_get_style_context (title), "cn-stat-value");
      gtk_box_pack_start (GTK_BOX (empty), icon, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (empty), title, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (empty), hint, FALSE, FALSE, 0);
      gtk_container_add (GTK_CONTAINER (self->store_list), empty);
      gtk_widget_show_all (self->store_list);
      return;
    }

  for (guint i = 0; i < self->store_mods->len; i++)
    {
      CnStoreMod *mod = g_ptr_array_index (self->store_mods, i);
      gtk_flow_box_insert (GTK_FLOW_BOX (self->store_list),
                           build_store_card (self, mod), -1);
    }

  gtk_widget_show_all (self->store_list);
}

typedef struct
{
  gchar *query;
  gchar *sort;
  guint offset;
  gboolean append;
} StoreSearchRequest;

typedef struct
{
  GPtrArray *mods;
  gchar *error;
  gboolean append;
} StoreSearchResult;

static void
store_search_request_free (StoreSearchRequest *request)
{
  if (request == NULL)
    return;

  g_free (request->query);
  g_free (request->sort);
  g_free (request);
}

static void
store_search_result_free (StoreSearchResult *result)
{
  if (result == NULL)
    return;

  if (result->mods != NULL)
    cn_store_mods_free (result->mods);

  g_free (result->error);
  g_free (result);
}

static void
store_search_worker (GTask *task,
                     gpointer source,
                     gpointer task_data,
                     GCancellable *cancellable)
{
  (void) source;
  (void) cancellable;

  StoreSearchRequest *request = task_data;
  StoreSearchResult *result = g_new0 (StoreSearchResult, 1);
  GError *error = NULL;

  result->mods = cn_store_search (request->query, request->sort, 24,
                                  request->offset, &error);
  result->append = request->append;

  if (result->mods == NULL)
    {
      result->error = g_strdup (error != NULL ? error->message
                                             : "Nexus search failed");
      g_clear_error (&error);
    }

  g_task_return_pointer (task, result,
                         (GDestroyNotify) store_search_result_free);
}

static void
on_store_search_finished (GObject *source,
                          GAsyncResult *result,
                          gpointer user_data)
{
  (void) user_data;

  CnWindow *self = CN_WINDOW (source);
  GError *error = NULL;
  StoreSearchResult *finished = g_task_propagate_pointer (G_TASK (result),
                                                          &error);

  self->store_loading = FALSE;

  if (self->store_spinner != NULL)
    gtk_spinner_stop (GTK_SPINNER (self->store_spinner));

  if (finished == NULL)
    {
      const gchar *message = error != NULL ? error->message
                                           : "Nexus search failed";
      g_warning ("Nexus store search failed: %s", message);
      gtk_label_set_text (GTK_LABEL (self->store_status), message);
      g_clear_error (&error);
      return;
    }

  if (finished->error != NULL)
    {
      g_warning ("Nexus store search failed: %s", finished->error);
      gtk_label_set_text (GTK_LABEL (self->store_status), finished->error);
      return;
    }

  if (!finished->append)
    {
      g_clear_pointer (&self->store_mods, cn_store_mods_free);
      self->store_mods = finished->mods;
      finished->mods = NULL;
    }
  else
    {
      if (self->store_mods == NULL)
        self->store_mods = g_ptr_array_new_with_free_func (NULL);

      for (guint i = 0; i < finished->mods->len; i++)
        g_ptr_array_add (self->store_mods,
                         g_ptr_array_index (finished->mods, i));

      /* The elements now belong to the window; drop the result array without
       * freeing them. */
      g_ptr_array_set_size (finished->mods, 0);
    }

  self->store_loaded = TRUE;
  self->store_offset = self->store_mods->len;

  populate_store (self);

  guint count = self->store_mods->len;
  gchar *status = g_strdup_printf (
    "%u mod%s loaded · %s", count, count == 1 ? "" : "s",
    self->store_query != NULL && *self->store_query != '\0'
      ? "search results" : "popular on Nexus");
  gtk_label_set_text (GTK_LABEL (self->store_status), status);
  g_free (status);
  g_info ("Nexus store loaded %u mods", count);

  if (self->store_load_more != NULL)
    gtk_widget_set_sensitive (self->store_load_more, count >= 24);
}

static gboolean settings_has_api_key (void);
static void refresh_store_access (CnWindow *self);

static gboolean
store_is_signed_in (CnWindow *self)
{
  CnNexusToken *token = cn_nexus_token_load ();
  gboolean signed_in = token != NULL || settings_has_api_key ();

  (void) self;
  cn_nexus_token_free (token);
  return signed_in;
}

static void
start_store_search (CnWindow *self,
                    const gchar *query,
                    const gchar *sort,
                    guint offset,
                    gboolean append)
{
  if (self->store_loading || self->store_search == NULL)
    return;

  if (!store_is_signed_in (self))
    {
      refresh_store_access (self);
      return;
    }

  self->store_loading = TRUE;
  g_debug ("Nexus search: query=%s sort=%s offset=%u append=%s",
           query != NULL ? query : "", sort != NULL ? sort : "", offset,
           append ? "yes" : "no");

  g_free (self->store_query);
  self->store_query = g_strdup (query != NULL ? query : "");
  g_free (self->store_sort_key);
  self->store_sort_key = g_strdup (sort != NULL ? sort : "downloads");

  gtk_label_set_text (GTK_LABEL (self->store_status),
                      append ? "Loading more mods…" : "Searching Nexus…");
  gtk_widget_set_sensitive (self->store_load_more, FALSE);

  if (self->store_spinner != NULL)
    gtk_spinner_start (GTK_SPINNER (self->store_spinner));

  StoreSearchRequest *request = g_new0 (StoreSearchRequest, 1);
  request->query = g_strdup (self->store_query);
  request->sort = g_strdup (self->store_sort_key);
  request->offset = offset;
  request->append = append;

  GTask *task = g_task_new (self, NULL, on_store_search_finished, NULL);
  g_task_set_task_data (task, request,
                        (GDestroyNotify) store_search_request_free);
  g_task_run_in_thread (task, store_search_worker);
  g_object_unref (task);
}

static void
on_store_search_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  const gchar *query = gtk_entry_get_text (GTK_ENTRY (self->store_search));
  const gchar *sort = gtk_combo_box_get_active_id (GTK_COMBO_BOX (
    self->store_sort));

  start_store_search (self, query, sort, 0, FALSE);
}

static void
on_store_search_activated (GtkEntry *entry, CnWindow *self)
{
  (void) entry;

  const gchar *query = gtk_entry_get_text (GTK_ENTRY (self->store_search));
  const gchar *sort = gtk_combo_box_get_active_id (GTK_COMBO_BOX (
    self->store_sort));

  start_store_search (self, query, sort, 0, FALSE);
}

static void
on_store_sort_changed (GtkComboBox *combo, CnWindow *self)
{
  (void) combo;

  if (self->store_search == NULL ||
      gtk_entry_get_text (GTK_ENTRY (self->store_search)) == NULL)
    return;

  const gchar *query = gtk_entry_get_text (GTK_ENTRY (self->store_search));
  const gchar *sort = gtk_combo_box_get_active_id (GTK_COMBO_BOX (
    self->store_sort));

  start_store_search (self, query, sort, 0, FALSE);
}

static void
on_store_load_more_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  start_store_search (self, self->store_query, self->store_sort_key,
                      self->store_offset, TRUE);
}

static void
on_store_open_settings (GtkButton *button, CnWindow *self)
{
  (void) button;
  gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "settings");
}

static GtkWidget *
build_store_signed_out (CnWindow *self)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
  GtkWidget *icon = gtk_image_new_from_icon_name ("dialog-password-symbolic",
                                                  GTK_ICON_SIZE_DIALOG);
  GtkWidget *title = gtk_label_new ("Sign in to use the Nexus store");
  GtkWidget *hint = make_dim_label (
    "Add your Nexus personal API key in Settings, or sign in with OAuth, "
    "then come back here to browse and install mods.");
  GtkWidget *button = gtk_button_new_with_label ("Open Settings");

  gtk_widget_set_halign (box, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
  gtk_widget_set_margin_top (box, 60);
  gtk_widget_set_margin_bottom (box, 60);
  gtk_label_set_justify (GTK_LABEL (hint), GTK_JUSTIFY_CENTER);
  gtk_label_set_line_wrap (GTK_LABEL (hint), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (hint), 52);
  gtk_style_context_add_class (gtk_widget_get_style_context (title), "cn-stat-value");
  gtk_style_context_add_class (gtk_widget_get_style_context (button), "suggested-action");
  g_signal_connect (button, "clicked", G_CALLBACK (on_store_open_settings), self);

  gtk_box_pack_start (GTK_BOX (box), icon, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), hint, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), button, FALSE, FALSE, 6);
  return box;
}

static GtkWidget *
build_store (CnWindow *self)
{
  GtkWidget *outer = make_page_box ();
  GtkWidget *title_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);

  gtk_box_pack_start (GTK_BOX (title_row), make_title ("Store"), FALSE, FALSE,
                      0);
  gtk_box_pack_start (GTK_BOX (title_row),
                      make_pill ("NEXUS STORE", "cn-pill-info"), FALSE, FALSE,
                      0);

  GtkWidget *toolbar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);

  self->store_search = gtk_search_entry_new ();
  gtk_entry_set_placeholder_text (GTK_ENTRY (self->store_search),
                                  "Search Cyberpunk 2077 mods or paste a mod id");
  gtk_widget_set_hexpand (self->store_search, TRUE);
  g_signal_connect (self->store_search, "activate",
                    G_CALLBACK (on_store_search_activated), self);

  self->store_sort = gtk_combo_box_text_new ();
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (self->store_sort),
                             "downloads", "Most downloaded");
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (self->store_sort),
                             "trending", "Trending this week");
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (self->store_sort),
                             "updated", "Recently updated");
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (self->store_sort),
                             "new", "Newest");
  gtk_combo_box_set_active_id (GTK_COMBO_BOX (self->store_sort), "downloads");
  g_signal_connect (self->store_sort, "changed",
                    G_CALLBACK (on_store_sort_changed), self);

  GtkWidget *search = gtk_button_new_with_label ("Search");
  gtk_style_context_add_class (gtk_widget_get_style_context (search),
                               "suggested-action");
  g_signal_connect (search, "clicked", G_CALLBACK (on_store_search_clicked),
                    self);

  gtk_box_pack_start (GTK_BOX (toolbar), self->store_search, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (toolbar), self->store_sort, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (toolbar), search, FALSE, FALSE, 0);

  GtkWidget *status_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  self->store_spinner = gtk_spinner_new ();
  self->store_status = make_dim_label ("Sign in to browse Nexus mods.");
  gtk_box_pack_start (GTK_BOX (status_row), self->store_spinner, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (status_row), self->store_status, TRUE, TRUE, 0);

  self->store_list = gtk_flow_box_new ();
  gtk_flow_box_set_selection_mode (GTK_FLOW_BOX (self->store_list),
                                   GTK_SELECTION_NONE);
  gtk_flow_box_set_max_children_per_line (GTK_FLOW_BOX (self->store_list), 8);
  gtk_flow_box_set_min_children_per_line (GTK_FLOW_BOX (self->store_list), 1);
  gtk_flow_box_set_homogeneous (GTK_FLOW_BOX (self->store_list), TRUE);
  gtk_flow_box_set_row_spacing (GTK_FLOW_BOX (self->store_list), 14);
  gtk_flow_box_set_column_spacing (GTK_FLOW_BOX (self->store_list), 14);
  gtk_flow_box_set_activate_on_single_click (GTK_FLOW_BOX (self->store_list), FALSE);
  gtk_widget_set_valign (self->store_list, GTK_ALIGN_START);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->store_list),
                               "cn-store-grid");

  GtkWidget *scroll = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll),
                                  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_container_add (GTK_CONTAINER (scroll), self->store_list);
  gtk_widget_set_vexpand (scroll, TRUE);

  self->store_load_more = gtk_button_new_with_label ("Load more");
  gtk_widget_set_halign (self->store_load_more, GTK_ALIGN_CENTER);
  gtk_widget_set_sensitive (self->store_load_more, FALSE);
  g_signal_connect (self->store_load_more, "clicked",
                    G_CALLBACK (on_store_load_more_clicked), self);

  GtkWidget *store_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
  gtk_box_pack_start (GTK_BOX (store_box), toolbar, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (store_box), status_row, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (store_box), scroll, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (store_box), self->store_load_more, FALSE, FALSE, 0);

  self->store_gate_stack = gtk_stack_new ();
  gtk_stack_add_named (GTK_STACK (self->store_gate_stack),
                       build_store_signed_out (self), "signed-out");
  gtk_stack_add_named (GTK_STACK (self->store_gate_stack), store_box, "store");
  gtk_stack_set_visible_child_name (GTK_STACK (self->store_gate_stack),
                                    "signed-out");

  gtk_box_pack_start (GTK_BOX (outer), title_row, FALSE, FALSE, 0);
  gtk_box_pack_start (
    GTK_BOX (outer),
    make_subtitle ("Browse the Nexus catalogue without leaving Cyber Nexus. "
                   "Premium accounts install the main file in one click; free "
                   "accounts use Nexus's browser handoff. Cyber Nexus labels "
                   "non-pack mods as unsupported and never deploys anything "
                   "automatically."),
    FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (outer), self->store_gate_stack, TRUE, TRUE, 0);

  return outer;
}

/* ------------------------------------------------------------------------- */
/* Profiles                                                                  */
/* ------------------------------------------------------------------------- */

static void
clear_list_box (GtkWidget *list)
{
  GList *children = gtk_container_get_children (GTK_CONTAINER (list));

  for (GList *item = children; item != NULL; item = item->next)
    gtk_widget_destroy (GTK_WIDGET (item->data));

  g_list_free (children);
}

static GtkWidget *
make_profile_row (const gchar *name, const gchar *detail, const gchar *id,
                  gboolean active)
{
  GtkWidget *row = gtk_list_box_row_new ();
  GtkWidget *hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  GtkWidget *text = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget *title = gtk_label_new (name);
  GtkWidget *sub = gtk_label_new (detail);

  gtk_widget_set_margin_start (hbox, 14);
  gtk_widget_set_margin_end (hbox, 14);
  gtk_widget_set_margin_top (hbox, 10);
  gtk_widget_set_margin_bottom (hbox, 10);

  gtk_label_set_xalign (GTK_LABEL (title), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (title),
                               "cn-row-title");
  gtk_label_set_xalign (GTK_LABEL (sub), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (sub), TRUE);
  gtk_style_context_add_class (gtk_widget_get_style_context (sub),
                               "dim-label");

  gtk_box_pack_start (GTK_BOX (text), title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (text), sub, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (hbox), text, TRUE, TRUE, 0);

  if (active)
    gtk_box_pack_end (GTK_BOX (hbox), make_pill ("ACTIVE", "cn-pill-ok"),
                      FALSE, FALSE, 0);

  gtk_container_add (GTK_CONTAINER (row), hbox);
  g_object_set_data_full (G_OBJECT (row), "playstyle-id",
                          g_strdup (id != NULL ? id : ""), g_free);

  return row;
}

static void on_profile_activated (GtkListBox *list, GtkListBoxRow *row,
                                  CnWindow *self);

static void
populate_profiles (CnWindow *self);

typedef struct
{
  gchar *game_path;
  CnDeployment *plan;
} SwitchRequest;

typedef struct
{
  gchar *error;
} SwitchOutcome;

typedef struct
{
  CnWindow *window;
  CnSelection *selection;
  GtkWidget *dialog;
} SwitchContext;

static void
switch_request_free (SwitchRequest *request)
{
  if (request == NULL)
    return;

  g_free (request->game_path);
  cn_deployment_free (request->plan);
  g_free (request);
}

static void
switch_outcome_free (SwitchOutcome *outcome)
{
  if (outcome == NULL)
    return;

  g_free (outcome->error);
  g_free (outcome);
}

static void
switch_context_free (SwitchContext *context)
{
  if (context == NULL)
    return;

  g_clear_pointer (&context->selection, cn_selection_free);
  g_free (context);
}

static void
switch_profile_worker (GTask *task,
                       gpointer source,
                       gpointer task_data,
                       GCancellable *cancellable)
{
  (void) source;
  (void) cancellable;

  SwitchRequest *request = task_data;
  GError *error = NULL;
  gboolean ok = cn_deployment_undeploy (request->game_path, &error);

  if (ok)
    ok = cn_deployment_apply (request->plan, request->game_path, &error);

  SwitchOutcome *outcome = g_new0 (SwitchOutcome, 1);

  if (!ok)
    outcome->error = g_strdup (error != NULL ? error->message
                                             : "Profile switch failed");

  g_clear_error (&error);
  g_task_return_pointer (task, outcome,
                         (GDestroyNotify) switch_outcome_free);
}

static void
apply_selection (CnWindow *self, CnSelection *next)
{
  g_clear_pointer (&self->selection, cn_selection_free);
  self->selection = next;
  save_selection (self);
  populate_playstyle_combo (self);
  populate_pack_view (self);
  populate_profiles (self);
  update_playstyle_labels (self);
  refresh_data (self);
}

static void
on_switch_finished (GObject *source, GAsyncResult *result, gpointer user_data)
{
  SwitchContext *context = user_data;
  CnWindow *self = CN_WINDOW (source);
  GError *error = NULL;
  SwitchOutcome *outcome = g_task_propagate_pointer (G_TASK (result), &error);

  if (context->dialog != NULL)
    gtk_widget_hide (context->dialog);

  if (outcome != NULL && outcome->error == NULL)
    {
      apply_selection (self, g_steal_pointer (&context->selection));
      show_message (self, GTK_MESSAGE_INFO, "Profile switched",
                    "The previous deployment was removed and the new "
                    "clean-state deployment was applied.");
    }
  else
    {
      gchar *detail = g_strdup_printf (
        "%s\n\nThe profile was not changed. The game may be left in the "
        "base (undeployed) state; press Deploy to re-apply the current "
        "selection.",
        outcome != NULL && outcome->error != NULL
          ? outcome->error
          : (error != NULL ? error->message : "Profile switch failed"));
      show_message (self, GTK_MESSAGE_ERROR, "Profile switch failed", detail);
      g_free (detail);
    }

  switch_outcome_free (outcome);
  g_clear_error (&error);

  if (context->dialog != NULL)
    gtk_dialog_response (GTK_DIALOG (context->dialog), GTK_RESPONSE_OK);

  switch_context_free (context);
}

static void
switch_profile (CnWindow *self, CnSelection *next)
{
  if (self->selection != NULL &&
      g_strcmp0 (self->selection->playstyle_id, next->playstyle_id) == 0)
    {
      cn_selection_free (next);
      return;
    }

  gchar *journal = (self->game != NULL && self->game->game_path != NULL)
                     ? cn_deploy_journal_path (self->game->game_path)
                     : NULL;
  gboolean deployed = journal != NULL &&
                      g_file_test (journal, G_FILE_TEST_IS_REGULAR);

  g_free (journal);

  if (!deployed)
    {
      apply_selection (self, next);
      return;
    }

  GPtrArray *missing = NULL;
  GPtrArray *conflicts = NULL;
  GError *error = NULL;
  CnDeployment *plan = build_plan_for_selection (self, next, &missing,
                                                 &conflicts, &error);

  if (plan == NULL ||
      (missing != NULL && missing->len > 0) ||
      (conflicts != NULL && conflicts->len > 0))
    {
      GString *detail = g_string_new (NULL);

      if (error != NULL)
        g_string_append_printf (detail, "%s\n", error->message);

      for (guint i = 0; missing != NULL && i < missing->len; i++)
        g_string_append_printf (detail, "Missing folder: %s\n",
                                (const gchar *) g_ptr_array_index (missing, i));

      for (guint i = 0; conflicts != NULL && i < conflicts->len; i++)
        g_string_append_printf (detail, "Conflict: %s\n",
                                (const gchar *) g_ptr_array_index (conflicts,
                                                                   i));

      show_message (self, GTK_MESSAGE_ERROR, "Cannot switch profile",
                    detail->str != NULL && *detail->str != '\0'
                      ? detail->str
                      : "The target profile has no deployable files.");

      g_string_free (detail, TRUE);

      if (missing != NULL)
        g_ptr_array_unref (missing);

      if (conflicts != NULL)
        g_ptr_array_unref (conflicts);

      g_clear_error (&error);
      cn_deployment_free (plan);
      cn_selection_free (next);
      return;
    }

  if (missing != NULL)
    g_ptr_array_unref (missing);

  if (conflicts != NULL)
    g_ptr_array_unref (conflicts);

  g_clear_error (&error);

  SwitchContext *context = g_new0 (SwitchContext, 1);
  context->window = self;
  context->selection = next;

  GtkWidget *dialog = gtk_dialog_new_with_buttons (
    "Switching profile", GTK_WINDOW (self),
    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    NULL, NULL, NULL);
  GtkWidget *content = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  GtkWidget *spinner = gtk_spinner_new ();
  GtkWidget *label = gtk_label_new (
    "Removing the current deployment, then applying the new profile…");
  gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
  gtk_widget_set_margin_start (box, 16);
  gtk_widget_set_margin_end (box, 16);
  gtk_widget_set_margin_top (box, 16);
  gtk_widget_set_margin_bottom (box, 16);
  gtk_box_pack_start (GTK_BOX (box), spinner, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), label, TRUE, TRUE, 0);
  gtk_container_add (GTK_CONTAINER (content), box);
  gtk_widget_show_all (dialog);
  gtk_spinner_start (GTK_SPINNER (spinner));

  context->dialog = dialog;

  SwitchRequest *request = g_new0 (SwitchRequest, 1);
  request->game_path = g_strdup (self->game->game_path);
  request->plan = plan;

  GTask *task = g_task_new (self, NULL, on_switch_finished, context);
  g_task_set_task_data (task, request, (GDestroyNotify) switch_request_free);
  g_task_run_in_thread (task, switch_profile_worker);
  g_object_unref (task);

  gtk_dialog_run (GTK_DIALOG (dialog));
  gtk_widget_destroy (dialog);
}

static void
on_profile_activated (GtkListBox *list, GtkListBoxRow *row, CnWindow *self)
{
  (void) list;

  if (self->pack == NULL)
    return;

  const gchar *id = g_object_get_data (G_OBJECT (row), "playstyle-id");

  if (id == NULL || *id == '\0')
    return;

  CnSelection *next = cn_selection_for_playstyle (self->pack, id);

  if (next == NULL)
    return;

  switch_profile (self, next);
}

static void
populate_profiles (CnWindow *self)
{
  clear_list_box (self->profiles_list);

  if (self->pack == NULL)
    {
      GtkWidget *row = make_profile_row ("No pack manifest loaded", "", "",
                                         FALSE);
      gtk_container_add (GTK_CONTAINER (self->profiles_list), row);
      gtk_widget_show_all (self->profiles_list);
      return;
    }

  for (guint i = 0; i < self->pack->playstyles->len; i++)
    {
      CnPackPlaystyle *style = g_ptr_array_index (self->pack->playstyles, i);
      gboolean active = self->selection != NULL &&
                        g_strcmp0 (self->selection->playstyle_id,
                                   style->id) == 0;
      const gchar *detail;

      if (style->provider != NULL && *style->provider != '\0')
        detail = "Multiplayer profile · provider client runs through Proton";
      else
        detail = "Curated single-player pack";

      gtk_container_add (GTK_CONTAINER (self->profiles_list),
                         make_profile_row (style->name, detail, style->id,
                                           active));
    }

  gtk_widget_show_all (self->profiles_list);
}

static void
clear_container (GtkWidget *container)
{
  GList *children = gtk_container_get_children (GTK_CONTAINER (container));

  for (GList *item = children; item != NULL; item = item->next)
    gtk_widget_destroy (GTK_WIDGET (item->data));

  g_list_free (children);
}

static void
on_provider_page_clicked (GtkButton *button, gpointer user_data)
{
  (void) user_data;

  const gchar *url = g_object_get_data (G_OBJECT (button), "url");

  if (url == NULL)
    return;

  GError *error = NULL;

  if (!g_app_info_launch_default_for_uri (url, NULL, &error))
    {
      g_printerr ("cannot open %s: %s\n", url,
                  error != NULL ? error->message : "unknown error");
      g_clear_error (&error);
    }
}

static void
on_provider_copy_clicked (GtkButton *button, gpointer user_data)
{
  (void) user_data;

  const gchar *uri = g_object_get_data (G_OBJECT (button), "uri");

  if (uri == NULL)
    return;

  GtkClipboard *clipboard = gtk_clipboard_get (GDK_SELECTION_CLIPBOARD);
  gtk_clipboard_set_text (clipboard, uri, -1);
}

static gchar *
expand_connect_uri (const gchar *template, const gchar *server)
{
  gchar *escaped = g_uri_escape_string (server, NULL, TRUE);
  gchar **parts = g_strsplit (template, "{server}", -1);
  gchar *joined = g_strjoinv (escaped, parts);

  g_strfreev (parts);
  g_free (escaped);
  return joined;
}

static void
on_provider_connect_clicked (GtkButton *button, CnWindow *self)
{
  const gchar *template = g_object_get_data (G_OBJECT (button), "template");
  GtkWidget *entry = g_object_get_data (G_OBJECT (button), "entry");

  if (template == NULL || entry == NULL)
    return;

  const gchar *server = gtk_entry_get_text (GTK_ENTRY (entry));

  if (server == NULL || *server == '\0')
    return;

  gchar *uri = expand_connect_uri (template, server);
  GError *error = NULL;

  if (!g_app_info_launch_default_for_uri (uri, NULL, &error))
    {
      gchar *detail = g_strdup_printf (
        "No application is registered for this link yet:\n%s\n\nInstall the "
        "provider client inside the game's Proton prefix, then try again.\n\n"
        "Error: %s", uri, error != NULL ? error->message : "unknown");
      show_message (self, GTK_MESSAGE_WARNING, "Cannot open provider link",
                    detail);
      g_free (detail);
    }

  g_clear_error (&error);
  g_free (uri);
}

static void
populate_providers (CnWindow *self)
{
  if (self->providers_box == NULL)
    return;

  clear_container (self->providers_box);

  GPtrArray *providers = cn_provider_list ();
  const gchar *build_id = self->game != NULL ? self->game->build_id : NULL;

  for (guint i = 0; i < providers->len; i++)
    {
      CnProvider *provider = g_ptr_array_index (providers, i);
      gboolean installed = cn_provider_installed (provider, self->mods);
      gchar *compat = cn_provider_compat_text (provider, build_id);
      GtkWidget *card = make_card ();
      GtkWidget *head = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
      GtkWidget *heading = gtk_label_new (provider->name);
      GtkWidget *summary = make_dim_label (provider->summary);
      GtkWidget *notes = gtk_label_new (compat);
      GtkWidget *actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
      GtkWidget *page = gtk_button_new_with_label ("Open provider page");
      gboolean templated = provider->connect_uri != NULL &&
                           strstr (provider->connect_uri, "{server}") != NULL;

      gtk_label_set_xalign (GTK_LABEL (heading), 0.0f);
      gtk_style_context_add_class (gtk_widget_get_style_context (heading),
                                   "cn-row-title");
      gtk_label_set_line_wrap (GTK_LABEL (notes), TRUE);

      gtk_box_pack_start (GTK_BOX (head), heading, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (head),
                          make_pill (installed ? "INSTALLED" : "NOT INSTALLED",
                                     installed ? "cn-pill-ok"
                                               : "cn-pill-warn"),
                          FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (head),
                          make_pill (provider->linux_client ? "NATIVE LINUX"
                                                            : "PROTON",
                                     provider->linux_client ? "cn-pill-ok"
                                                            : "cn-pill-info"),
                          FALSE, FALSE, 0);

      if (provider->experimental)
        gtk_box_pack_start (GTK_BOX (head),
                            make_pill ("EXPERIMENTAL", "cn-pill-warn"),
                            FALSE, FALSE, 0);

      if (provider->requires_phantom_liberty)
        gtk_box_pack_start (GTK_BOX (head),
                            make_pill ("PHANTOM LIBERTY", "cn-pill-info"),
                            FALSE, FALSE, 0);

      if (provider->homepage != NULL)
        {
          g_object_set_data_full (G_OBJECT (page), "url",
                                  g_strdup (provider->homepage), g_free);
          g_signal_connect (page, "clicked",
                            G_CALLBACK (on_provider_page_clicked), NULL);
          gtk_box_pack_start (GTK_BOX (actions), page, FALSE, FALSE, 0);
        }

      if (templated)
        {
          GtkWidget *entry = gtk_entry_new ();
          GtkWidget *connect = gtk_button_new_with_label ("Connect");

          gtk_entry_set_text (GTK_ENTRY (entry), "1");
          gtk_entry_set_width_chars (GTK_ENTRY (entry), 8);
          gtk_entry_set_placeholder_text (GTK_ENTRY (entry), "Server id");
          gtk_style_context_add_class (gtk_widget_get_style_context (connect),
                                       "suggested-action");
          g_object_set_data_full (G_OBJECT (connect), "template",
                                  g_strdup (provider->connect_uri), g_free);
          g_object_set_data (G_OBJECT (connect), "entry", entry);
          g_signal_connect (connect, "clicked",
                            G_CALLBACK (on_provider_connect_clicked), self);

          gtk_box_pack_start (GTK_BOX (actions), entry, FALSE, FALSE, 0);
          gtk_box_pack_start (GTK_BOX (actions), connect, FALSE, FALSE, 0);
        }
      else if (provider->connect_uri != NULL)
        {
          GtkWidget *copy = gtk_button_new_with_label ("Copy connect link");
          g_object_set_data_full (G_OBJECT (copy), "uri",
                                  g_strdup (provider->connect_uri), g_free);
          g_signal_connect (copy, "clicked",
                            G_CALLBACK (on_provider_copy_clicked), NULL);
          gtk_box_pack_start (GTK_BOX (actions), copy, FALSE, FALSE, 0);
        }

      gtk_box_pack_start (GTK_BOX (card), head, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (card), summary, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (card), notes, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (card), actions, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (self->providers_box), card, FALSE, FALSE, 0);

      g_free (compat);
    }

  gtk_widget_show_all (self->providers_box);
  cn_providers_free (providers);
}

static GtkWidget *
build_profiles (CnWindow *self)
{
  GtkWidget *box = make_page_box ();

  self->profiles_list = gtk_list_box_new ();
  gtk_list_box_set_selection_mode (GTK_LIST_BOX (self->profiles_list),
                                   GTK_SELECTION_SINGLE);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->profiles_list),
                               "cn-card");
  g_signal_connect (self->profiles_list, "row-activated",
                    G_CALLBACK (on_profile_activated), self);

  gtk_box_pack_start (GTK_BOX (box), make_title ("Profiles"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Pick a playstyle. The selection is saved "
                                     "and restored on launch. If a deployment "
                                     "is active, switching profiles removes it "
                                     "first, then applies the new profile, so "
                                     "files from the previous playstyle never "
                                     "leak into the new one."),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), make_section_label ("PLAYSTYLES"),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), self->profiles_list, FALSE, FALSE, 0);

  self->providers_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
  gtk_box_pack_start (GTK_BOX (box),
                      make_section_label ("MULTIPLAYER PROVIDERS"),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Linux support is explicit: these clients "
                                     "are Windows binaries and run through the "
                                     "game's Proton prefix. Cyber Nexus never "
                                     "downloads or redistributes them."),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), self->providers_box, FALSE, FALSE, 0);

  return box;
}

/* ------------------------------------------------------------------------- */
/* Updates                                                                   */
/* ------------------------------------------------------------------------- */

static GtkWidget *
build_app_update_bar (CnWindow *self)
{
  GtkWidget *bar = gtk_info_bar_new ();

  gtk_info_bar_set_message_type (GTK_INFO_BAR (bar), GTK_MESSAGE_INFO);
  gtk_info_bar_set_show_close_button (GTK_INFO_BAR (bar), TRUE);
  gtk_widget_set_no_show_all (bar, TRUE);
  gtk_style_context_add_class (gtk_widget_get_style_context (bar),
                               "cn-update-bar");

  self->lbl_app_update_bar = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (self->lbl_app_update_bar), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_app_update_bar), TRUE);
  gtk_label_set_selectable (GTK_LABEL (self->lbl_app_update_bar), TRUE);
  gtk_box_pack_start (GTK_BOX (gtk_info_bar_get_content_area (
                                 GTK_INFO_BAR (bar))),
                      self->lbl_app_update_bar, TRUE, TRUE, 0);

  gtk_info_bar_add_button (GTK_INFO_BAR (bar), "View release",
                           GTK_RESPONSE_ACCEPT);
  g_signal_connect (bar, "response",
                    G_CALLBACK (on_app_update_bar_response), self);

  self->app_update_bar = bar;
  return bar;
}

static GtkWidget *
build_updates (CnWindow *self)
{
  GtkWidget *box = make_page_box ();
  GtkWidget *card = make_card ();

  GtkWidget *grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (grid), 10);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 20);

  self->lbl_updates_installed =
    grid_add_pair (GTK_GRID (grid), 0, "Installed build", "…");
  self->lbl_updates_published =
    grid_add_pair (GTK_GRID (grid), 1, "Steam public build", "Not checked yet");
  self->lbl_updates_state =
    grid_add_pair (GTK_GRID (grid), 2, "Status", "Run a check to compare");

  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_updates_state), TRUE);

  gtk_box_pack_start (GTK_BOX (card), make_section_label ("GAME"), FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (card), grid, FALSE, FALSE, 0);

  GtkWidget *actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *spinner = gtk_spinner_new ();
  GtkWidget *check = gtk_button_new_with_label ("Check for game updates");
  gtk_style_context_add_class (gtk_widget_get_style_context (check),
                               "suggested-action");

  self->btn_check_updates = check;
  g_object_set_data (G_OBJECT (check), "spinner", spinner);
  g_signal_connect (check, "clicked",
                    G_CALLBACK (on_check_updates_clicked), self);

  gtk_box_pack_start (GTK_BOX (actions), check, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (actions), spinner, FALSE, FALSE, 0);

  GtkWidget *pack_card = make_card ();
  CnSettings *initial_settings = cn_settings_load ();

  gchar *pack_hint = g_strdup_printf (
    "Pack source: %s\nPress “Check pack update” to compare it with the "
    "installed pack.",
    initial_settings->pack_source_url != NULL &&
    *initial_settings->pack_source_url != '\0'
      ? initial_settings->pack_source_url
      : "(not set — configure it in Settings)");
  cn_settings_free (initial_settings);

  self->lbl_pack_update = gtk_label_new (pack_hint);
  g_free (pack_hint);
  gtk_label_set_xalign (GTK_LABEL (self->lbl_pack_update), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_pack_update), TRUE);

  GtkWidget *pack_actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  self->btn_check_pack = gtk_button_new_with_label ("Check pack update");
  self->btn_install_pack = gtk_button_new_with_label ("Download pack update");
  gtk_widget_set_sensitive (self->btn_install_pack, FALSE);
  g_signal_connect (self->btn_check_pack, "clicked",
                    G_CALLBACK (on_check_pack_clicked), self);
  g_signal_connect (self->btn_install_pack, "clicked",
                    G_CALLBACK (on_install_pack_clicked), self);
  gtk_box_pack_start (GTK_BOX (pack_actions), self->btn_check_pack,
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (pack_actions), self->btn_install_pack,
                      FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (pack_card),
                      make_section_label ("CURATED PACK"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (pack_card), self->lbl_pack_update,
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (pack_card), pack_actions, FALSE, FALSE, 0);

  GtkWidget *mod_card = make_card ();

  self->lbl_mod_updates = gtk_label_new (
    "Checks pinned Nexus mod files against the versions in this pack.");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_mod_updates), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_mod_updates), TRUE);
  gtk_label_set_selectable (GTK_LABEL (self->lbl_mod_updates), TRUE);

  GtkWidget *mod_actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  self->btn_check_mods = gtk_button_new_with_label ("Check pinned mods");
  g_signal_connect (self->btn_check_mods, "clicked",
                    G_CALLBACK (on_check_mods_clicked), self);
  gtk_box_pack_start (GTK_BOX (mod_actions), self->btn_check_mods,
                      FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (mod_card), make_section_label ("PACK MODS"),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (mod_card), self->lbl_mod_updates,
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (mod_card), mod_actions, FALSE, FALSE, 0);

  GtkWidget *app_card = make_card ();

  self->lbl_app_update = gtk_label_new (
    "Check the GitHub release channel for a newer Cyber Nexus build.");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_app_update), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_app_update), TRUE);
  gtk_label_set_selectable (GTK_LABEL (self->lbl_app_update), TRUE);

  GtkWidget *app_actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  self->btn_check_app = gtk_button_new_with_label ("Check app update");
  self->btn_open_release = gtk_button_new_with_label ("Open release page");
  self->btn_open_log = gtk_button_new_with_label ("Open log file");
  gtk_widget_set_sensitive (self->btn_open_release, FALSE);
  g_signal_connect (self->btn_check_app, "clicked",
                    G_CALLBACK (on_check_app_clicked), self);
  g_signal_connect (self->btn_open_release, "clicked",
                    G_CALLBACK (on_open_release_clicked), self);
  g_signal_connect (self->btn_open_log, "clicked",
                    G_CALLBACK (on_open_log_clicked), self);
  gtk_box_pack_start (GTK_BOX (app_actions), self->btn_check_app, FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (app_actions), self->btn_open_release, FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (app_actions), self->btn_open_log, FALSE,
                      FALSE, 0);

  gtk_box_pack_start (GTK_BOX (app_card),
                      make_section_label ("CYBER NEXUS"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (app_card), self->lbl_app_update, FALSE, FALSE,
                      0);
  gtk_box_pack_start (GTK_BOX (app_card), app_actions, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (box), make_title ("Updates"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Compares the installed Steam build with "
                                     "the current public build, checks the "
                                     "curated pack and pinned Nexus files, and "
                                     "looks for a newer Cyber Nexus release on "
                                     "GitHub. Nothing is installed silently."),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), card, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), actions, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), pack_card, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), mod_card, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), app_card, FALSE, FALSE, 0);

  return box;
}

/* ------------------------------------------------------------------------- */
/* Downloads                                                                 */
/* ------------------------------------------------------------------------- */

static GtkWidget *
build_downloads (CnWindow *self)
{
  GtkWidget *box = make_page_box ();

  self->download_store = gtk_list_store_new (DCOL_COUNT,
                                             G_TYPE_STRING,
                                             G_TYPE_STRING,
                                             G_TYPE_DOUBLE);

  GtkWidget *view = gtk_tree_view_new_with_model (
    GTK_TREE_MODEL (self->download_store));
  gtk_tree_view_set_headers_visible (GTK_TREE_VIEW (view), TRUE);
  gtk_widget_set_vexpand (view, TRUE);

  GtkCellRenderer *name_renderer = gtk_cell_renderer_text_new ();
  GtkTreeViewColumn *name_column = gtk_tree_view_column_new_with_attributes (
    "File", name_renderer, "text", DCOL_NAME, NULL);
  gtk_tree_view_column_set_expand (name_column, TRUE);
  gtk_tree_view_append_column (GTK_TREE_VIEW (view), name_column);

  GtkCellRenderer *progress_renderer = gtk_cell_renderer_progress_new ();
  GtkTreeViewColumn *progress_column = gtk_tree_view_column_new_with_attributes (
    "Progress", progress_renderer, "value", DCOL_PROGRESS, "text",
    DCOL_STATUS, NULL);
  gtk_tree_view_column_set_expand (progress_column, TRUE);
  gtk_tree_view_append_column (GTK_TREE_VIEW (view), progress_column);

  GtkWidget *scroll = make_framed_scroll (view);
  self->download_view = view;

  GtkWidget *empty = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
  GtkWidget *empty_icon = gtk_image_new_from_icon_name ("folder-download-symbolic",
                                                        GTK_ICON_SIZE_DIALOG);
  GtkWidget *empty_title = gtk_label_new ("No downloads yet");
  GtkWidget *empty_hint = make_dim_label (
    "Nexus downloads started from an nxm:// link or the Mods page appear here.");
  gtk_widget_set_valign (empty, GTK_ALIGN_CENTER);
  gtk_widget_set_halign (empty, GTK_ALIGN_CENTER);
  gtk_label_set_justify (GTK_LABEL (empty_hint), GTK_JUSTIFY_CENTER);
  gtk_style_context_add_class (gtk_widget_get_style_context (empty_title),
                               "cn-stat-value");
  gtk_box_pack_start (GTK_BOX (empty), empty_icon, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (empty), empty_title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (empty), empty_hint, FALSE, FALSE, 0);

  self->downloads_stack = gtk_stack_new ();
  gtk_stack_add_named (GTK_STACK (self->downloads_stack), empty, "empty");
  gtk_stack_add_named (GTK_STACK (self->downloads_stack), scroll, "list");
  gtk_stack_set_visible_child_name (GTK_STACK (self->downloads_stack), "empty");

  gchar *directory = downloads_dir ();
  self->lbl_download_dir = gtk_label_new (directory);
  gtk_label_set_xalign (GTK_LABEL (self->lbl_download_dir), 0.0f);
  gtk_label_set_selectable (GTK_LABEL (self->lbl_download_dir), TRUE);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_download_dir), TRUE);
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->lbl_download_dir), "dim-label");
  g_free (directory);

  GtkWidget *actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  self->btn_open_downloads = gtk_button_new_with_label ("Open downloads folder");
  g_signal_connect (self->btn_open_downloads, "clicked",
                    G_CALLBACK (on_open_downloads_clicked), self);
  gtk_box_pack_start (GTK_BOX (actions), self->btn_open_downloads, FALSE,
                      FALSE, 0);

  gtk_box_pack_start (GTK_BOX (box), make_title ("Downloads"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Premium accounts download directly "
                                     "inside Cyber Nexus with resume support. "
                                     "Free accounts use Nexus's browser "
                                     "handoff: the nxm:// link opens Cyber "
                                     "Nexus, which then points you at the "
                                     "file page. Downloads are never "
                                     "extracted or deployed automatically."),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), self->downloads_stack, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (box), self->lbl_download_dir, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), actions, FALSE, FALSE, 0);

  return box;
}

/* ------------------------------------------------------------------------- */
/* Account                                                                   */
/* ------------------------------------------------------------------------- */

static void
settings_to_entries (CnWindow *self, CnSettings *settings)
{
  gtk_entry_set_text (GTK_ENTRY (self->entry_client_id),
                      settings->client_id != NULL ? settings->client_id : "");
  gtk_entry_set_text (GTK_ENTRY (self->entry_api_key),
                      settings->api_key != NULL ? settings->api_key : "");
  gtk_entry_set_text (GTK_ENTRY (self->entry_pack_url),
                      settings->pack_source_url != NULL
                        ? settings->pack_source_url : "");
  gtk_entry_set_text (GTK_ENTRY (self->entry_github_repo),
                      settings->github_repo != NULL
                        ? settings->github_repo : CN_GITHUB_REPO);
}

static CnSettings *
entries_to_settings (CnWindow *self)
{
  CnSettings *settings = g_new0 (CnSettings, 1);

  settings->client_id = g_strdup (
    gtk_entry_get_text (GTK_ENTRY (self->entry_client_id)));
  settings->api_key = g_strdup (
    gtk_entry_get_text (GTK_ENTRY (self->entry_api_key)));
  settings->pack_source_url = g_strdup (
    gtk_entry_get_text (GTK_ENTRY (self->entry_pack_url)));

  const gchar *repo = gtk_entry_get_text (GTK_ENTRY (self->entry_github_repo));
  settings->github_repo = g_strdup (
    repo != NULL && *repo != '\0' ? repo : CN_GITHUB_REPO);

  return settings;
}

static gboolean
settings_has_api_key (void)
{
  CnSettings *settings = cn_settings_load ();
  gboolean has = settings != NULL &&
                 settings->api_key != NULL &&
                 *settings->api_key != '\0';

  cn_settings_free (settings);
  return has;
}

static void
refresh_store_access (CnWindow *self)
{
  gboolean signed_in = FALSE;
  CnNexusToken *token = cn_nexus_token_load ();

  signed_in = token != NULL || settings_has_api_key ();
  cn_nexus_token_free (token);
  g_debug ("Store access: %s", signed_in ? "signed in" : "signed out");

  if (self->store_gate_stack == NULL)
    return;

  gtk_stack_set_visible_child_name (GTK_STACK (self->store_gate_stack),
                                    signed_in ? "store" : "signed-out");

  if (!signed_in)
    {
      if (self->store_spinner != NULL)
        gtk_spinner_stop (GTK_SPINNER (self->store_spinner));
      if (self->store_status != NULL)
        gtk_label_set_text (GTK_LABEL (self->store_status),
                            "Sign in to browse Nexus mods.");
      return;
    }

  if (!self->store_loaded && !self->store_loading)
    start_store_search (self, "", "downloads", 0, FALSE);
}

void
cn_window_refresh_account (GtkWidget *window)
{
  CnWindow *self = CN_WINDOW (window);

  if (self->lbl_account == NULL)
    return;

  CnNexusToken *token = cn_nexus_token_load ();
  CnSettings *settings = cn_settings_load ();
  gboolean has_key = settings != NULL &&
                     settings->api_key != NULL &&
                     *settings->api_key != '\0';
  gboolean signed_in = token != NULL || has_key;

  if (token != NULL)
    {
      gchar *text = g_strdup_printf ("Signed in as %s (%s account)",
                                     token->user_name != NULL &&
                                     *token->user_name != '\0'
                                       ? token->user_name : "Nexus user",
                                     token->premium ? "Premium" : "free");
      gtk_label_set_text (GTK_LABEL (self->lbl_account), text);
      g_free (text);
      gtk_widget_set_sensitive (self->btn_signin, FALSE);
      gtk_widget_set_sensitive (self->btn_signout, TRUE);

      if (cn_nexus_token_expired (token))
        gtk_label_set_text (GTK_LABEL (self->lbl_account),
                            "Signed in; the access token will refresh on the "
                            "next request.");
    }
  else if (has_key)
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_account),
                          "Signed in with a Nexus API key. Store and metadata "
                          "requests use this key. Add an OAuth client id to "
                          "use browser sign-in instead.");
      gtk_widget_set_sensitive (self->btn_signin, TRUE);
      gtk_widget_set_sensitive (self->btn_signout, FALSE);
    }
  else
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_account),
                          "Not signed in. Sign in with Nexus or add a personal "
                          "API key in Settings to use the store.");
      gtk_widget_set_sensitive (self->btn_signin, TRUE);
      gtk_widget_set_sensitive (self->btn_signout, FALSE);
    }

  if (self->lbl_side_account != NULL)
    {
      GtkStyleContext *context = gtk_widget_get_style_context (
        self->lbl_side_account);

      gtk_style_context_remove_class (context, "cn-pill-ok");
      gtk_style_context_remove_class (context, "cn-pill-warn");
      gtk_style_context_add_class (context,
                                   signed_in ? "cn-pill-ok" : "cn-pill-warn");
      gtk_label_set_text (GTK_LABEL (self->lbl_side_account),
                          signed_in ? "NEXUS · SIGNED IN"
                                    : "NEXUS · SIGNED OUT");
    }

  cn_settings_free (settings);
  cn_nexus_token_free (token);

  refresh_store_access (self);
}

static void
on_save_settings_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  CnSettings *settings = entries_to_settings (self);
  GError *error = NULL;

  if (cn_settings_save (settings, &error))
    {
      show_message (self, GTK_MESSAGE_INFO, "Settings saved",
                    "Account and pack settings were written to "
                    "~/.config/cyber-nexus/settings.ini.");
      cn_window_refresh_account (GTK_WIDGET (self));
    }
  else
    show_message (self, GTK_MESSAGE_ERROR, "Cannot save settings",
                  error != NULL ? error->message : "Unknown error");

  g_clear_error (&error);
  cn_settings_free (settings);
}

static void
on_signin_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  const gchar *client_id = gtk_entry_get_text (
    GTK_ENTRY (self->entry_client_id));

  if (client_id == NULL || *client_id == '\0')
    {
      show_message (self, GTK_MESSAGE_WARNING, "OAuth client id required",
                    "Enter the Nexus OAuth client id registered for Cyber "
                    "Nexus, then press Save settings before signing in.");
      return;
    }

  CnSettings *settings = entries_to_settings (self);
  cn_settings_save (settings, NULL);
  cn_settings_free (settings);

  GError *error = NULL;
  gchar *url = cn_nexus_begin_oauth (client_id, &error);

  if (url == NULL)
    {
      show_message (self, GTK_MESSAGE_ERROR, "Cannot start sign-in",
                    error != NULL ? error->message : "Unknown error");
      g_clear_error (&error);
      return;
    }

  GError *launch_error = NULL;

  if (!g_app_info_launch_default_for_uri (url, NULL, &launch_error))
    {
      gchar *detail = g_strdup_printf (
        "The browser could not be opened automatically:\n%s\n\nOpen this URL "
        "manually:\n%s", launch_error != NULL ? launch_error->message : "",
        url);
      show_message (self, GTK_MESSAGE_WARNING, "Open the sign-in URL", detail);
      g_free (detail);
      g_clear_error (&launch_error);
    }
  else
    {
      show_message (self, GTK_MESSAGE_INFO, "Complete sign-in in your browser",
                    "After approving access, Nexus redirects to an nxm:// "
                    "link. Cyber Nexus picks it up and finishes sign-in.");
    }

  g_free (url);
}

static void
on_signout_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  cn_nexus_token_clear ();
  cn_window_refresh_account (GTK_WIDGET (self));
  show_message (self, GTK_MESSAGE_INFO, "Signed out",
                "The stored Nexus token was removed.");
}

/* ------------------------------------------------------------------------- */
/* Settings                                                                  */
/* ------------------------------------------------------------------------- */

static GtkWidget *
build_settings (CnWindow *self)
{
  GtkWidget *box = make_page_box ();

  /* --- account ---------------------------------------------------------- */
  GtkWidget *account_card = make_card ();

  gtk_box_pack_start (GTK_BOX (account_card),
                      make_section_label ("NEXUS ACCOUNT"), FALSE, FALSE, 0);

  self->lbl_account = gtk_label_new ("Not signed in");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_account), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_account), TRUE);
  gtk_box_pack_start (GTK_BOX (account_card), self->lbl_account, FALSE, FALSE,
                      0);

  GtkWidget *account_actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  self->btn_signin = gtk_button_new_with_label ("Sign in with Nexus");
  self->btn_signout = gtk_button_new_with_label ("Sign out");
  gtk_style_context_add_class (gtk_widget_get_style_context (self->btn_signin),
                               "suggested-action");
  g_signal_connect (self->btn_signin, "clicked",
                    G_CALLBACK (on_signin_clicked), self);
  g_signal_connect (self->btn_signout, "clicked",
                    G_CALLBACK (on_signout_clicked), self);
  gtk_box_pack_start (GTK_BOX (account_actions), self->btn_signin, FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (account_actions), self->btn_signout, FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (account_card), account_actions, FALSE, FALSE, 0);

  GtkWidget *account_grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (account_grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (account_grid), 16);

  gtk_box_pack_start (GTK_BOX (account_card),
                      make_section_label ("CONNECTION"), FALSE, FALSE, 0);

  const struct
  {
    const gchar *label;
    GtkWidget **entry;
    gboolean secret;
  } fields[] = {
    { "OAuth client id", &self->entry_client_id, FALSE },
    { "API key (fallback)", &self->entry_api_key, TRUE },
    { "Pack source URL", &self->entry_pack_url, FALSE },
    { "GitHub repo (owner/name)", &self->entry_github_repo, FALSE },
  };

  for (guint i = 0; i < G_N_ELEMENTS (fields); i++)
    {
      GtkWidget *label = gtk_label_new (fields[i].label);
      gtk_widget_set_halign (label, GTK_ALIGN_START);
      gtk_style_context_add_class (gtk_widget_get_style_context (label),
                                   "dim-label");

      GtkWidget *entry = gtk_entry_new ();
      gtk_entry_set_visibility (GTK_ENTRY (entry), !fields[i].secret);
      gtk_widget_set_hexpand (entry, TRUE);
      gtk_widget_set_size_request (entry, 360, -1);
      *fields[i].entry = entry;

      gtk_grid_attach (GTK_GRID (account_grid), label, 0, i, 1, 1);
      gtk_grid_attach (GTK_GRID (account_grid), entry, 1, i, 1, 1);
    }

  gtk_box_pack_start (GTK_BOX (account_card), account_grid, FALSE, FALSE, 0);

  GtkWidget *save = gtk_button_new_with_label ("Save settings");
  gtk_widget_set_halign (save, GTK_ALIGN_START);
  g_signal_connect (save, "clicked", G_CALLBACK (on_save_settings_clicked),
                    self);
  gtk_box_pack_start (GTK_BOX (account_card), save, FALSE, FALSE, 0);

  /* --- paths ------------------------------------------------------------ */
  GtkWidget *path_card = make_card ();

  GtkWidget *grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (grid), 10);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 20);

  gchar *config_dir = g_build_filename (g_get_user_config_dir (), "cyber-nexus",
                                        NULL);
  gchar *data_dir = g_build_filename (g_get_user_data_dir (), "cyber-nexus",
                                      NULL);
  gchar *selection_path = cn_selection_default_path ();
  gchar *overlay_path = g_build_filename (data_dir, "local-pack.json", NULL);

  grid_add_pair (GTK_GRID (grid), 0, "Config directory", config_dir);
  grid_add_pair (GTK_GRID (grid), 1, "Data directory", data_dir);
  grid_add_pair (GTK_GRID (grid), 2, "Selection file", selection_path);
  grid_add_pair (GTK_GRID (grid), 3, "Local overlay", overlay_path);
  grid_add_pair (GTK_GRID (grid), 4, "Theme", "Graphite (built in)");
  grid_add_pair (GTK_GRID (grid), 5, "Mods override",
                 "CYBER_NEXUS_MODS_DIR environment variable");
  grid_add_pair (GTK_GRID (grid), 6, "Personal prefixes",
                 "CYBER_NEXUS_LOCAL_PREFIXES (default: Sky0_)");

  g_free (config_dir);
  g_free (data_dir);
  g_free (selection_path);
  g_free (overlay_path);

  gtk_box_pack_start (GTK_BOX (path_card), make_section_label ("PATHS"),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (path_card), grid, FALSE, FALSE, 0);

  CnSettings *settings = cn_settings_load ();
  settings_to_entries (self, settings);
  cn_settings_free (settings);

  gtk_box_pack_start (GTK_BOX (box), make_title ("Settings"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Nexus account, curated pack source, "
                                     "GitHub update channel, and paths. Tokens "
                                     "are stored in the system keyring when "
                                     "available, with a permission-restricted "
                                     "file fallback."),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), account_card, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), path_card, FALSE, FALSE, 0);

  return box;
}

/* ------------------------------------------------------------------------- */
/* Refresh                                                                   */
/* ------------------------------------------------------------------------- */

static const gchar *
pack_build_status (CnPack *pack, const gchar *build_id)
{
  if (pack == NULL || build_id == NULL)
    return NULL;

  for (guint i = 0; i < pack->builds->len; i++)
    {
      CnPackBuild *build = g_ptr_array_index (pack->builds, i);

      if (g_strcmp0 (build->build_id, build_id) == 0)
        return build->status;
    }

  return NULL;
}

static void
ensure_selection (CnWindow *self)
{
  gchar *path = cn_selection_default_path ();

  if (self->selection == NULL)
    self->selection = cn_selection_load (path);

  if (self->selection == NULL && self->pack != NULL)
    {
      self->selection = cn_selection_for_playstyle (self->pack, "enhanced");
      save_selection (self);
    }

  if (self->selection != NULL && self->pack != NULL &&
      find_playstyle (self->pack, self->selection->playstyle_id) == NULL)
    {
      g_clear_pointer (&self->selection, cn_selection_free);
      self->selection = cn_selection_for_playstyle (self->pack, "enhanced");
      save_selection (self);
    }

  g_free (path);
}

static void
refresh_data (CnWindow *self)
{
  if (self->game != NULL)
    {
      cn_steam_game_free (self->game);
      self->game = NULL;
    }

  self->game = cn_steam_detect ();
  g_info ("Steam scan: game path %s, build %s",
          self->game != NULL && self->game->game_path != NULL
            ? self->game->game_path : "not found",
          self->game != NULL && self->game->build_id != NULL
            ? self->game->build_id : "unknown");

  g_clear_pointer (&self->pack, cn_pack_free);

  gchar *pack_path = cn_pack_default_path ();
  GError *pack_error = NULL;

  self->pack = cn_pack_load_file (pack_path, &pack_error);

  if (self->pack != NULL)
    {
      gchar *overlay_path = cn_overlay_default_path ();
      CnPack *overlay = cn_pack_load_file (overlay_path, NULL);

      if (overlay != NULL)
        {
          cn_pack_merge (self->pack, overlay);
          cn_pack_free (overlay);
        }

      g_free (overlay_path);
    }

  if (self->pack == NULL)
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_pack), "Not loaded");
      gtk_label_set_text (GTK_LABEL (self->lbl_pack_detail), pack_path);
      gtk_label_set_text (GTK_LABEL (self->lbl_compat),
                          pack_error != NULL ? pack_error->message
                                             : "No pack manifest available");
      g_warning ("Cannot load pack manifest %s: %s", pack_path,
                 pack_error != NULL ? pack_error->message
                                    : "no manifest available");
      g_clear_error (&pack_error);
    }
  else
    {
      g_info ("Loaded pack %s from %s", self->pack->pack_version, pack_path);
      gtk_label_set_text (GTK_LABEL (self->lbl_pack), self->pack->pack_version);
      gchar *pack_detail =
        g_strdup_printf ("%u mods · %u groups · %u playstyles",
                         self->pack->mods->len, self->pack->groups->len,
                         self->pack->playstyles->len);
      gtk_label_set_text (GTK_LABEL (self->lbl_pack_detail), pack_detail);
      g_free (pack_detail);

      const gchar *build_id = self->game != NULL ? self->game->build_id : NULL;

      if (build_id == NULL)
        {
          gtk_label_set_text (GTK_LABEL (self->lbl_compat),
                              "Installed build unknown");
        }
      else
        {
          const gchar *status = pack_build_status (self->pack, build_id);
          gchar *compat;

          if (status != NULL && g_strcmp0 (status, "tested") == 0)
            compat = g_strdup_printf ("Build %s tested with pack %s",
                                      build_id, self->pack->pack_version);
          else if (status != NULL)
            compat = g_strdup_printf ("Build %s marked %s in pack %s",
                                      build_id, status,
                                      self->pack->pack_version);
          else
            compat = g_strdup_printf (
              "Build %s is not in the tested list — the game may have updated",
              build_id);

          gtk_label_set_text (GTK_LABEL (self->lbl_compat), compat);
          g_free (compat);
        }
    }

  /* Persist the observed build and warn once when Steam updates the game
   * between runs. The notification is advisory: nothing is undeployed or
   * changed automatically. */
  if (self->game != NULL && self->game->build_id != NULL)
    {
      gchar *previous = NULL;
      gboolean changed = cn_updates_note_build (self->game->build_id,
                                                &previous, NULL);

      if (changed)
        {
          gchar *warning = g_strdup_printf (
            "Cyberpunk 2077 updated from build %s to %s. Installed mods are "
            "likely out of date until the pack is refreshed.",
            previous != NULL ? previous : "unknown", self->game->build_id);
          gtk_label_set_text (GTK_LABEL (self->lbl_compat), warning);

          GApplication *application = G_APPLICATION (
            gtk_window_get_application (GTK_WINDOW (self)));

          if (application != NULL)
            {
              GNotification *notification = g_notification_new (
                "Cyberpunk 2077 updated");
              g_notification_set_body (notification, warning);
              g_notification_set_priority (notification,
                                           G_NOTIFICATION_PRIORITY_HIGH);
              g_application_send_notification (application,
                                               "game-build-changed",
                                               notification);
              g_object_unref (notification);
            }

          g_free (warning);
        }

      g_free (previous);
    }

  g_free (pack_path);

  ensure_selection (self);
  populate_playstyle_combo (self);
  populate_pack_view (self);
  populate_profiles (self);
  update_playstyle_labels (self);

  g_free (self->mods_dir);
  self->mods_dir = cn_mods_default_dir (
    self->game != NULL ? self->game->library_path : NULL,
    self->game != NULL ? self->game->game_path : NULL);

  if (self->mods != NULL)
    {
      cn_mods_free (self->mods);
      self->mods = NULL;
    }

  const gchar *prefixes = g_getenv ("CYBER_NEXUS_LOCAL_PREFIXES");
  if (prefixes == NULL)
    prefixes = "Sky0_";

  if (self->mods_dir != NULL)
    self->mods = cn_mods_scan (self->mods_dir, prefixes);
  else
    self->mods = g_ptr_array_new ();

  gtk_label_set_text (GTK_LABEL (self->lbl_library),
                      self->game != NULL ? self->game->library_path
                                         : "Not detected");
  gtk_label_set_text (GTK_LABEL (self->lbl_game),
                      self->game != NULL ? self->game->game_path
                                         : "Not detected");
  gtk_label_set_text (GTK_LABEL (self->lbl_build),
                      self->game != NULL && self->game->build_id != NULL
                        ? self->game->build_id
                        : "Unknown");
  gtk_label_set_text (GTK_LABEL (self->lbl_updates_installed),
                      self->game != NULL && self->game->build_id != NULL
                        ? self->game->build_id
                        : "Unknown");
  gtk_label_set_text (GTK_LABEL (self->lbl_mods_dir),
                      self->mods_dir != NULL ? self->mods_dir
                                             : "No mods folder found");

  guint total = self->mods->len;
  guint personal = 0;
  guint64 bytes = 0;

  for (guint i = 0; i < self->mods->len; i++)
    {
      CnMod *mod = g_ptr_array_index (self->mods, i);

      if (mod->personal)
        personal++;

      bytes += (guint64) mod->size;
    }

  gchar *total_size = format_size (bytes);
  gchar *counts = g_strdup_printf ("%u mods · %u personal · %s on disk",
                                   total, personal, total_size);
  gtk_label_set_text (GTK_LABEL (self->lbl_counts), counts);
  g_free (counts);
  g_free (total_size);

  gtk_list_store_clear (self->files_store);

  for (guint i = 0; i < self->mods->len; i++)
    {
      CnMod *mod = g_ptr_array_index (self->mods, i);
      GtkTreeIter iter;
      gchar *size = format_size ((guint64) mod->size);
      const gchar *source = mod->personal
                              ? "Personal"
                              : (mod->mod_id > 0 ? "Nexus" : "Local");

      gtk_list_store_append (self->files_store, &iter);
      gtk_list_store_set (self->files_store, &iter,
                          FCOL_NAME, mod->name,
                          FCOL_AUTHOR, mod->author,
                          FCOL_VERSION, mod->version,
                          FCOL_SOURCE, source,
                          FCOL_SIZE, size,
                          -1);
      g_free (size);
    }

  update_files_count (self);

  populate_providers (self);

  /* Deployment state */
  gchar *journal = (self->game != NULL && self->game->game_path != NULL)
                     ? cn_deploy_journal_path (self->game->game_path)
                     : NULL;
  gboolean deployed = journal != NULL &&
                      g_file_test (journal, G_FILE_TEST_IS_REGULAR);

  gtk_label_set_text (GTK_LABEL (self->lbl_deploy),
                      deployed ? "Deployed (journal present)"
                               : "Not deployed");
  gtk_label_set_text (GTK_LABEL (self->lbl_journal),
                      journal != NULL ? journal : "No game detected");

  gboolean can_act = self->game != NULL && self->game->game_path != NULL;
  gtk_widget_set_sensitive (self->btn_deploy, can_act && self->pack != NULL);
  gtk_widget_set_sensitive (self->btn_verify, can_act && deployed);
  gtk_widget_set_sensitive (self->btn_undeploy, can_act && deployed);

  update_play_state (self);
  populate_store (self);

  g_free (journal);
}

/* ------------------------------------------------------------------------- */
/* GObject                                                                   */
/* ------------------------------------------------------------------------- */

static void
cn_window_dispose (GObject *object)
{
  CnWindow *self = CN_WINDOW (object);

  if (self->play_timer != 0)
    {
      g_source_remove (self->play_timer);
      self->play_timer = 0;
    }

  if (self->play_launch_timer != 0)
    {
      g_source_remove (self->play_launch_timer);
      self->play_launch_timer = 0;
    }

  if (self->app_check_timeout != 0)
    {
      g_source_remove (self->app_check_timeout);
      self->app_check_timeout = 0;
    }

  g_clear_object (&self->files_store);
  g_clear_object (&self->files_filter);
  g_clear_object (&self->pack_store);
  g_clear_object (&self->download_store);
  g_clear_pointer (&self->store_mods, cn_store_mods_free);
  g_clear_pointer (&self->store_query, g_free);
  g_clear_pointer (&self->store_sort_key, g_free);
  g_clear_pointer (&self->app_release_url, g_free);
  g_clear_pointer (&self->mods_dir, g_free);
  g_clear_pointer (&self->pack, cn_pack_free);
  g_clear_pointer (&self->selection, cn_selection_free);

  if (self->mods != NULL)
    {
      cn_mods_free (self->mods);
      self->mods = NULL;
    }

  if (self->game != NULL)
    {
      cn_steam_game_free (self->game);
      self->game = NULL;
    }

  G_OBJECT_CLASS (cn_window_parent_class)->dispose (object);
}

static void
cn_window_class_init (CnWindowClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->dispose = cn_window_dispose;
}

static GtkWidget *
make_nav_row (const gchar *icon_name, const gchar *text, const gchar *page)
{
  GtkWidget *row = gtk_list_box_row_new ();
  GtkWidget *hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  GtkWidget *image = gtk_image_new_from_icon_name (icon_name,
                                                   GTK_ICON_SIZE_MENU);
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0.0f);
  gtk_box_pack_start (GTK_BOX (hbox), image, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (hbox), label, TRUE, TRUE, 0);
  gtk_container_add (GTK_CONTAINER (row), hbox);
  g_object_set_data_full (G_OBJECT (row), "page-name", g_strdup (page), g_free);

  return row;
}

static void
on_nav_activated (GtkListBox *list, GtkListBoxRow *row, CnWindow *self)
{
  (void) list;

  const gchar *page = g_object_get_data (G_OBJECT (row), "page-name");

  if (page != NULL)
    gtk_stack_set_visible_child_name (GTK_STACK (self->stack), page);
}

static void
on_stack_visible_child_changed (GObject *object, GParamSpec *pspec,
                                CnWindow *self)
{
  (void) object;
  (void) pspec;

  const gchar *page = gtk_stack_get_visible_child_name (GTK_STACK (self->stack));

  if (page == NULL || self->sidebar_list == NULL)
    return;

  GList *rows = gtk_container_get_children (GTK_CONTAINER (self->sidebar_list));

  for (GList *item = rows; item != NULL; item = item->next)
    {
      GtkWidget *row = GTK_WIDGET (item->data);
      const gchar *name = g_object_get_data (G_OBJECT (row), "page-name");

      if (g_strcmp0 (name, page) == 0)
        gtk_list_box_select_row (GTK_LIST_BOX (self->sidebar_list),
                                 GTK_LIST_BOX_ROW (row));
    }

  g_list_free (rows);

  if (g_strcmp0 (page, "store") == 0 && !self->store_loaded &&
      !self->store_loading)
    start_store_search (self, "", "downloads", 0, FALSE);
}

static GtkWidget *
build_sidebar (CnWindow *self)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_style_context_add_class (gtk_widget_get_style_context (box),
                               "cn-sidebar");
  gtk_widget_set_size_request (box, 244, -1);

  GtkWidget *brand_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  GtkWidget *logo = gtk_image_new_from_icon_name ("applications-games-symbolic",
                                                  GTK_ICON_SIZE_DND);
  gtk_style_context_add_class (gtk_widget_get_style_context (logo), "cn-logo");

  GtkWidget *brand_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 1);
  GtkWidget *brand = gtk_label_new ("Cyber Nexus");
  GtkWidget *brand_sub = gtk_label_new ("Cyberpunk 2077 · Linux");

  gtk_label_set_xalign (GTK_LABEL (brand), 0.0f);
  gtk_label_set_xalign (GTK_LABEL (brand_sub), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (brand),
                               "cn-brand");
  gtk_style_context_add_class (gtk_widget_get_style_context (brand_sub),
                               "cn-brand-sub");
  gtk_box_pack_start (GTK_BOX (brand_box), brand, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (brand_box), brand_sub, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (brand_row), logo, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (brand_row), brand_box, TRUE, TRUE, 0);
  gtk_widget_set_margin_start (brand_row, 18);
  gtk_widget_set_margin_end (brand_row, 18);
  gtk_widget_set_margin_top (brand_row, 20);
  gtk_widget_set_margin_bottom (brand_row, 16);
  gtk_box_pack_start (GTK_BOX (box), brand_row, FALSE, FALSE, 0);

  self->sidebar_list = gtk_list_box_new ();
  gtk_list_box_set_selection_mode (GTK_LIST_BOX (self->sidebar_list),
                                   GTK_SELECTION_SINGLE);
  g_signal_connect (self->sidebar_list, "row-activated",
                    G_CALLBACK (on_nav_activated), self);

  const struct
  {
    const gchar *icon;
    const gchar *label;
    const gchar *page;
  } nav[] = {
    { "go-home-symbolic", "Dashboard", "dashboard" },
    { "applications-games-symbolic", "Mods", "mods" },
    { "system-software-install-symbolic", "Store", "store" },
    { "folder-symbolic", "Files", "files" },
    { "software-update-available-symbolic", "Updates", "updates" },
    { "system-users-symbolic", "Profiles", "profiles" },
    { "folder-download-symbolic", "Downloads", "downloads" },
    { "emblem-system-symbolic", "Settings", "settings" },
  };

  for (guint i = 0; i < G_N_ELEMENTS (nav); i++)
    gtk_container_add (GTK_CONTAINER (self->sidebar_list),
                       make_nav_row (nav[i].icon, nav[i].label, nav[i].page));

  gtk_box_pack_start (GTK_BOX (box), self->sidebar_list, TRUE, TRUE, 0);

  GtkWidget *footer = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_set_margin_start (footer, 20);
  gtk_widget_set_margin_end (footer, 20);
  gtk_widget_set_margin_top (footer, 10);
  gtk_widget_set_margin_bottom (footer, 16);

  self->lbl_side_account = gtk_label_new ("NEXUS · SIGNED OUT");
  gtk_style_context_add_class (gtk_widget_get_style_context (
                                 self->lbl_side_account), "cn-pill");
  gtk_style_context_add_class (gtk_widget_get_style_context (
                                 self->lbl_side_account), "cn-pill-warn");
  gtk_widget_set_halign (self->lbl_side_account, GTK_ALIGN_START);

  GtkWidget *version = gtk_label_new ("v" CN_VERSION " · GTK3");
  gtk_style_context_add_class (gtk_widget_get_style_context (version),
                               "cn-brand-sub");
  gtk_widget_set_halign (version, GTK_ALIGN_START);

  gtk_box_pack_start (GTK_BOX (footer), self->lbl_side_account, FALSE, FALSE,
                      0);
  gtk_box_pack_start (GTK_BOX (footer), version, FALSE, FALSE, 0);
  gtk_box_pack_end (GTK_BOX (box), footer, FALSE, FALSE, 0);

  return box;
}

static void
cn_window_init (CnWindow *self)
{
  gtk_window_set_default_size (GTK_WINDOW (self), 1200, 780);
  gtk_window_set_title (GTK_WINDOW (self), "Cyber Nexus");

  GtkWidget *header = gtk_header_bar_new ();
  gtk_header_bar_set_show_close_button (GTK_HEADER_BAR (header), TRUE);

  GtkWidget *title_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *title = gtk_label_new ("Cyber Nexus");
  GtkWidget *subtitle = gtk_label_new ("Cyberpunk 2077 · curated pack");

  gtk_label_set_xalign (GTK_LABEL (title), 0.0f);
  gtk_label_set_xalign (GTK_LABEL (subtitle), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (title),
                               "cn-header-title");
  gtk_style_context_add_class (gtk_widget_get_style_context (subtitle),
                               "cn-header-sub");
  gtk_box_pack_start (GTK_BOX (title_box), title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (title_box), subtitle, FALSE, FALSE, 0);
  gtk_header_bar_set_custom_title (GTK_HEADER_BAR (header), title_box);
  gtk_window_set_titlebar (GTK_WINDOW (self), header);

  GtkWidget *refresh = gtk_button_new_from_icon_name ("view-refresh-symbolic",
                                                      GTK_ICON_SIZE_BUTTON);
  gtk_widget_set_tooltip_text (refresh, "Rescan Steam and the mods folder");
  g_signal_connect_swapped (refresh, "clicked", G_CALLBACK (refresh_data), self);
  gtk_header_bar_pack_end (GTK_HEADER_BAR (header), refresh);

  GtkWidget *play = make_play_button (self, "cn-play-header", FALSE);
  gtk_header_bar_pack_end (GTK_HEADER_BAR (header), play);

  self->stack = gtk_stack_new ();
  gtk_stack_set_transition_type (GTK_STACK (self->stack),
                                 GTK_STACK_TRANSITION_TYPE_SLIDE_LEFT_RIGHT);
  gtk_stack_set_transition_duration (GTK_STACK (self->stack), 180);
  g_signal_connect (self->stack, "notify::visible-child",
                    G_CALLBACK (on_stack_visible_child_changed), self);

  GtkWidget *root = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_box_pack_start (GTK_BOX (root), build_sidebar (self), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (root), self->stack, TRUE, TRUE, 0);

  GtkWidget *shell = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_box_pack_start (GTK_BOX (shell), build_app_update_bar (self), FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (shell), root, TRUE, TRUE, 0);
  gtk_container_add (GTK_CONTAINER (self), shell);

  gtk_stack_add_titled (GTK_STACK (self->stack),
                        make_page_scroll (build_dashboard (self)),
                        "dashboard", "Dashboard");
  gtk_stack_add_titled (GTK_STACK (self->stack), build_mods (self),
                        "mods", "Mods");
  gtk_stack_add_titled (GTK_STACK (self->stack), build_store (self),
                        "store", "Store");
  gtk_stack_add_titled (GTK_STACK (self->stack), build_files (self),
                        "files", "Files");
  gtk_stack_add_titled (GTK_STACK (self->stack),
                        make_page_scroll (build_updates (self)),
                        "updates", "Updates");
  gtk_stack_add_titled (GTK_STACK (self->stack),
                        make_page_scroll (build_profiles (self)),
                        "profiles", "Profiles");
  gtk_stack_add_titled (GTK_STACK (self->stack), build_downloads (self),
                        "downloads", "Downloads");
  gtk_stack_add_titled (GTK_STACK (self->stack),
                        make_page_scroll (build_settings (self)),
                        "settings", "Settings");

  refresh_data (self);
  cn_window_refresh_account (GTK_WIDGET (self));

  /* Poll cheaply for the game process so the Play buttons can flip to
   * "Playing" and back without another manual refresh. */
  self->play_timer = g_timeout_add_seconds (5, play_state_tick, self);

  /* GTK3 does not show children automatically; without this the window is
   * presented but empty. */
  gtk_widget_show_all (GTK_WIDGET (self));

  /* Check the release channel shortly after the window settles. The check is
   * silent when offline and only surfaces a banner when a newer build exists. */
  self->app_check_timeout = g_timeout_add_seconds (3, auto_app_check, self);
}

GtkWidget *
cn_window_new (GtkApplication *app)
{
  return g_object_new (CN_TYPE_WINDOW,
                       "application", app,
                       NULL);
}
