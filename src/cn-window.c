#define _DEFAULT_SOURCE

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
#include "cn-util.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <json-glib/json-glib.h>
#include <cairo.h>
#include <math.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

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

typedef struct
{
  gchar *target;       /* conflicting relative file path or violation note */
  gchar *other_name;   /* package on the other side of the conflict */
  gchar *other_version;
  gboolean overwrite;  /* TRUE for a file-level overwrite conflict */
} ConflictNote;

typedef struct
{
  gchar *key;
  gchar *name;
  gchar *author;
  gchar *version;
  gchar *classification;
  gchar *filter_id;
  gchar *package_id;
  CnPackMod *pack_mod;   /* borrowed from CnWindow.pack */
  CnMod *disk_mod;       /* borrowed from CnWindow.mods */
  gboolean selected;
  gboolean installed;
  gboolean core;
  gboolean deployed;
  gboolean violation;
  gboolean update_available;
  guint journal_files;
  GPtrArray *conflict_notes; /* ConflictNote * */
} RegistryPackage;

struct _CnWindow
{
  GtkApplicationWindow parent;

  GtkWidget *stack;
  GtkWidget *sidebar_list;
  GtkWidget *lbl_side_account;
  GtkWidget *lbl_core_modules;
  GtkWidget *lbl_nav_compat;

  /* Tactical header */
  GtkWidget *lbl_chip_target;
  GtkWidget *lbl_chip_packages;
  GtkWidget *lbl_chip_inactive;
  GtkWidget *lbl_chip_violations;
  GtkWidget *btn_deploy_launch;

  /* Package registry + case file */
  GPtrArray *registry_packages;
  GtkWidget *registry_search;
  GtkWidget *registry_chips_box;
  GtkWidget *registry_list;
  GtkWidget *registry_empty_label;
  gchar *registry_filter;
  gchar *registry_selected_key;
  gboolean registry_populating;
  GtkWidget *case_schematic;
  GtkWidget *lbl_case_name;
  GtkWidget *lbl_case_meta;
  GtkWidget *case_report_card;
  GtkWidget *lbl_case_conflict_title;
  GtkWidget *lbl_case_conflict_desc;
  GtkWidget *lbl_case_conflict_files;
  GtkWidget *lbl_case_footer;
  GtkWidget *btn_case_resolve;
  GtkWidget *btn_case_load_order;
  GtkWidget *btn_case_open_dir;
  gint64 scan_time;
  guint scan_violations;
  guint scan_inactive;
  guint scan_deployed;
  guint scan_integrity;

  /* Precinct logs */
  GtkWidget *log_text_view;
  GtkWidget *lbl_log_path;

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
  GtkWidget *store_category;
  GtkWidget *store_hide_adult_check;
  GtkWidget *store_status;
  GtkWidget *store_spinner;
  GtkWidget *store_page_label;
  GtkWidget *store_prev;
  GtkWidget *store_next;
  GPtrArray *store_mods;
  gchar *store_query;
  gchar *store_sort_key;
  gchar *store_category_key;
  guint store_page;
  guint store_total_pages;
  guint store_total_count;
  guint store_page_size;
  gboolean store_loaded;
  gboolean store_loading;
  gboolean store_hide_adult;
  gboolean store_pending;
  gboolean updating_store_filters;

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
  GtkWidget *btn_install_app;
  GtkWidget *btn_restart_app;
  GtkWidget *btn_bar_install;
  GtkWidget *btn_open_release;
  GtkWidget *btn_open_log;
  GtkWidget *app_update_bar;
  GtkWidget *lbl_app_update_bar;
  GtkWidget *app_update_progress_bar;
  GtkWidget *lbl_app_update_progress;
  CnAppRelease *app_release;
  gchar *app_release_url;
  gboolean app_check_running;
  gboolean app_update_running;
  gboolean app_update_confirming;
  gboolean app_update_installed;
  gboolean app_auto_checked;
  guint app_check_timeout;

  /* Account/settings */
  GtkWidget *lbl_account;
  GtkWidget *btn_signin;
  GtkWidget *btn_signout;
  GtkWidget *entry_client_id;
  GtkWidget *entry_api_key;
  GtkWidget *entry_pack_url;
  GtkWidget *entry_github_repo;
  GtkWidget *entry_mods_dir;
  GtkWidget *entry_downloads_dir;
  GtkWidget *entry_amethyst_dir;
  GtkWidget *spin_store_page_size;
  GtkWidget *check_hide_adult;
  GtkWidget *check_auto_update;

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

/* Expand a leading "~" and trim whitespace from a user-supplied path. */
static gchar *
expand_user_path (const gchar *path)
{
  if (path == NULL)
    return NULL;

  gchar *trimmed = g_strstrip (g_strdup (path));

  if (*trimmed == '\0')
    {
      g_free (trimmed);
      return NULL;
    }

  gchar *result;

  if (g_strcmp0 (trimmed, "~") == 0)
    result = g_strdup (g_get_home_dir ());
  else if (g_str_has_prefix (trimmed, "~/"))
    result = g_build_filename (g_get_home_dir (), trimmed + 2, NULL);
  else
    result = g_strdup (trimmed);

  g_free (trimmed);
  return result;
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
static void refresh_registry_view (CnWindow *self);
static void load_log_tail (CnWindow *self);
static void on_play_clicked (GtkButton *button, CnWindow *self);
static void registry_apply_filters (CnWindow *self);
static void rebuild_registry_chips (CnWindow *self);
static void start_nxm_install (CnWindow *self,
                               gint64 mod_id,
                               gint64 file_id,
                               const gchar *key,
                               gint64 expires);
static const gchar *pack_build_status (CnPack *pack, const gchar *build_id);

static void
show_message (CnWindow *self, GtkMessageType type, const gchar *primary,
              const gchar *secondary)
{
  if (type == GTK_MESSAGE_ERROR)
    g_warning ("UI: %s%s%s", primary ? primary : "", secondary ? " — " : "", secondary ? secondary : "");
  else
    g_info ("UI: %s%s%s", primary ? primary : "", secondary ? " — " : "", secondary ? secondary : "");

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
deploy_selected (CnWindow *self, gboolean launch_after)
{
  if (launch_after)
    g_info ("UI action: deploy and launch");
  else
    g_info ("UI action: deploy");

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
    GTK_BUTTONS_NONE,
    launch_after ? "Deploy %u files and launch?" : "Deploy %u files?",
    plan->files->len);
  gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (dialog),
                                            "%s", details->str);
  gtk_dialog_add_buttons (GTK_DIALOG (dialog),
                          "Cancel", GTK_RESPONSE_CANCEL,
                          launch_after ? "Deploy & Launch" : "Deploy",
                          GTK_RESPONSE_ACCEPT, NULL);
  gint response = gtk_dialog_run (GTK_DIALOG (dialog));
  gtk_widget_destroy (dialog);
  g_string_free (details, TRUE);

  if (response == GTK_RESPONSE_ACCEPT)
    {
      gboolean ok = TRUE;

      if (plan->files->len > 0)
        {
          if (existing)
            ok = cn_deployment_undeploy (self->game->game_path, &error);

          if (ok)
            ok = cn_deployment_apply (plan, self->game->game_path, &error);
        }

      if (!ok)
        {
          show_message (self, GTK_MESSAGE_ERROR, "Deployment failed",
                        error != NULL ? error->message : "Unknown error");
          g_clear_error (&error);
        }
      else
        {
          refresh_data (self);

          if (launch_after)
            on_play_clicked (NULL, self);
          else
            show_message (self, GTK_MESSAGE_INFO, "Deployment complete",
                          "All files were linked through the staging journal. "
                          "Use Verify to compare them against the journal.");
        }
    }

  g_free (journal);
  g_ptr_array_unref (missing);
  g_ptr_array_unref (conflicts);
  cn_deployment_free (plan);
}

static void
on_deploy_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;
  deploy_selected (self, FALSE);
}

static void
on_deploy_and_launch_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;
  deploy_selected (self, TRUE);
}

static void
on_verify_clicked (GtkButton *button, CnWindow *self)
{
  g_info ("UI action: verify deployment");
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
  g_info ("UI action: undeploy");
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
  g_info ("UI action: check game updates");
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
  CnSettings *settings = cn_settings_load ();
  gchar *override = settings != NULL
                      ? expand_user_path (settings->downloads_dir) : NULL;

  cn_settings_free (settings);

  if (override != NULL)
    {
      g_info ("Using downloads directory override: %s", override);
      return override;
    }

  return g_build_filename (g_get_user_data_dir (), "ncpd", "downloads",
                           NULL);
}

static gchar *
nxm_query_value (GHashTable *params, const gchar *name)
{
  const gchar *raw = params != NULL ? g_hash_table_lookup (params, name) : NULL;

  if (raw == NULL || *raw == '\0')
    return NULL;

  gchar *decoded = g_uri_unescape_string (raw, NULL);
  return decoded != NULL ? decoded : g_strdup (raw);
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
  const gchar *query = g_uri_get_query (uri);
  GHashTable *params = g_uri_parse_params (query, -1, "&", G_URI_PARAMS_NONE,
                                           NULL);
  gchar *key = nxm_query_value (params, "key");
  gchar *expires_text = nxm_query_value (params, "expires");
  gint64 expires = expires_text != NULL
                     ? g_ascii_strtoll (expires_text, NULL, 10) : 0;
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

  g_info ("nxm:// link received (host=%s, mod=%" G_GINT64_FORMAT
          ", file=%" G_GINT64_FORMAT ", key=%s, expires=%" G_GINT64_FORMAT
          ")",
          host != NULL ? host : "(none)", mod_id, file_id,
          key != NULL && *key != '\0' ? "present" : "missing", expires);

  gboolean supported = host != NULL &&
                       g_strcmp0 (host, CN_NEXUS_GAME_DOMAIN) == 0 &&
                       mod_id > 0 && file_id > 0;

  g_strfreev (parts);
  g_free (expires_text);
  g_hash_table_destroy (params);
  g_uri_unref (uri);

  if (!supported)
    {
      g_warning ("Unsupported nxm:// link mod=%lld file=%lld",
                 (long long) mod_id, (long long) file_id);
      g_free (key);
      show_message (self, GTK_MESSAGE_WARNING, "Unsupported Nexus link",
                    "NCPD only handles Cyberpunk 2077 mod files from "
                    "Nexus Mods.");
      return;
    }

  /* start_nxm_install is defined below and resolves the link, installs the
   * archive and imports it into Cyberpunk in a worker thread. */
  start_nxm_install (self, mod_id, file_id, key, expires);
  g_free (key);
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
  g_info ("UI action: open downloads folder");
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
  g_info ("UI action: check mod updates");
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
  CnNexusToken *token = cn_nexus_token_load ();

  /* Prefer OAuth (which refreshes automatically) over a saved API key. */
  request->api_key = g_strdup (token == NULL ? settings->api_key : "");
  cn_nexus_token_free (token);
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
  g_info ("UI action: check pack update");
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
  g_info ("UI action: install pack update");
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
  request->dest = g_build_filename (g_get_user_data_dir (), "ncpd",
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
/* Self-update: download, verify SHA256SUMS, install, restart                */
/* ------------------------------------------------------------------------- */

static void set_app_update_buttons (CnWindow *self, gboolean can_install,
                                    gboolean can_restart);
static void set_app_update_progress (CnWindow *self, gboolean visible,
                                     gdouble fraction, const gchar *text);

typedef struct
{
  CnWindow *window;
  gchar *version;
  gchar *asset_name;
  gchar *asset_url;
  gchar *sums_url;
  gchar *sums_dest;
  gchar *dest;
  guint64 expected_size;
  CnUpdateAssetKind kind;
} AppUpdateRequest;

typedef struct
{
  gboolean ok;
  gchar *error;
  gchar *version;
  gchar *asset_name;
} AppUpdateResult;

typedef struct
{
  CnWindow *window;
  gdouble fraction;
  gchar *text;
} AppUpdateStatus;

static void
app_update_request_free (AppUpdateRequest *request)
{
  if (request == NULL)
    return;

  if (request->window != NULL)
    g_object_unref (request->window);

  g_free (request->version);
  g_free (request->asset_name);
  g_free (request->asset_url);
  g_free (request->sums_url);
  g_free (request->sums_dest);
  g_free (request->dest);
  g_free (request);
}

static void
app_update_result_free (AppUpdateResult *result)
{
  if (result == NULL)
    return;

  g_free (result->error);
  g_free (result->version);
  g_free (result->asset_name);
  g_free (result);
}

/* GtkInfoBar is marked no-show-all so the initial window show_all leaves the
 * reminder hidden. Showing the bar therefore has to opt in for the duration
 * of show_all, then restore the flag so later window-level show_all calls
 * don't resurrect a dismissed bar. Children that opt out of show_all (the
 * install/restart button) are still controlled explicitly by
 * set_app_update_buttons(). */
static void
show_app_update_bar (CnWindow *self)
{
  if (self->app_update_bar == NULL)
    return;

  gtk_widget_set_no_show_all (self->app_update_bar, FALSE);
  gtk_widget_show_all (self->app_update_bar);
  gtk_widget_set_no_show_all (self->app_update_bar, TRUE);
}

static gboolean
remove_stale_update_file (const gchar *path, GError **error)
{
  if (path == NULL || *path == '\0')
    return TRUE;

  if (g_unlink (path) == 0)
    {
      g_info ("Removed stale update file %s", path);
      return TRUE;
    }

  if (errno == ENOENT)
    return TRUE;

  gint saved_errno = errno;
  g_set_error (error, G_IO_ERROR, g_io_error_from_errno (saved_errno),
               "Cannot remove the stale update file '%s': %s", path,
               g_strerror (saved_errno));
  return FALSE;
}

static gboolean
app_update_status_idle (gpointer data)
{
  AppUpdateStatus *status = data;
  CnWindow *self = status->window;

  if (self->app_update_running)
    {
      if (self->app_update_progress_bar != NULL && status->fraction >= 0.0)
        gtk_progress_bar_set_fraction (
          GTK_PROGRESS_BAR (self->app_update_progress_bar), status->fraction);

      if (self->lbl_app_update_progress != NULL)
        {
          if (status->text != NULL)
            gtk_label_set_text (GTK_LABEL (self->lbl_app_update_progress),
                                status->text);
          gtk_widget_show (self->lbl_app_update_progress);
        }

      if (self->app_update_progress_bar != NULL)
        gtk_widget_show (self->app_update_progress_bar);

      if (self->lbl_app_update_bar != NULL && status->text != NULL)
        {
          gchar *line = g_strdup_printf ("NCPD update: %s", status->text);
          gtk_label_set_text (GTK_LABEL (self->lbl_app_update_bar), line);
          g_free (line);
        }

      show_app_update_bar (self);
    }

  g_object_unref (self);
  g_free (status->text);
  g_free (status);
  return G_SOURCE_REMOVE;
}

static void
app_update_post_status (CnWindow *self, gdouble fraction,
                        const gchar *text)
{
  AppUpdateStatus *status = g_new0 (AppUpdateStatus, 1);

  status->window = g_object_ref (self);
  status->fraction = fraction;
  status->text = g_strdup (text);
  g_idle_add (app_update_status_idle, status);
}

typedef struct
{
  CnWindow *window;
  const gchar *version;
} AppUpdateDownloadContext;

static void
app_update_download_progress (guint64 received, guint64 total,
                              gpointer user_data)
{
  AppUpdateDownloadContext *context = user_data;
  guint percent = total > 0
                    ? (guint) (((gdouble) received * 100.0) / (gdouble) total)
                    : 0;
  gchar *text;

  if (total > 0)
    text = g_strdup_printf ("Downloading NCPD %s… %u%% (%" G_GUINT64_FORMAT
                            " / %" G_GUINT64_FORMAT " bytes)",
                            context->version != NULL ? context->version : "?",
                            percent, received, total);
  else
    text = g_strdup_printf ("Downloading NCPD %s… (%" G_GUINT64_FORMAT
                            " bytes received)",
                            context->version != NULL ? context->version : "?",
                            received);

  app_update_post_status (context->window,
                          total > 0 ? (gdouble) received / (gdouble) total
                                    : -1.0,
                          text);
  g_free (text);
}

static gchar **
app_update_build_install_argv (CnUpdateAssetKind kind,
                               const gchar *path,
                               GError **error)
{
  gchar *pkexec = g_find_program_in_path ("pkexec");

  if (pkexec == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                           "pkexec was not found. Install polkit (or run the "
                           "installer manually from the release page).");
      return NULL;
    }

  GPtrArray *argv = g_ptr_array_new_with_free_func (g_free);
  g_ptr_array_add (argv, pkexec);

  switch (kind)
    {
    case CN_UPDATE_ASSET_DEB:
      {
        gchar *tool = g_find_program_in_path ("apt-get");

        if (tool != NULL)
          {
            g_ptr_array_add (argv, tool);
            g_ptr_array_add (argv, g_strdup ("-o"));
            g_ptr_array_add (argv, g_strdup ("APT::Sandbox::User=root"));
            g_ptr_array_add (argv, g_strdup ("-y"));
            g_ptr_array_add (argv, g_strdup ("install"));
            g_ptr_array_add (argv, g_strdup (path));
            break;
          }

        tool = g_find_program_in_path ("dpkg");

        if (tool != NULL)
          {
            g_ptr_array_add (argv, tool);
            g_ptr_array_add (argv, g_strdup ("-i"));
            g_ptr_array_add (argv, g_strdup (path));
            break;
          }

        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                             "Neither apt-get nor dpkg was found to install "
                             "the Debian package.");
        g_ptr_array_free (argv, TRUE);
        return NULL;
      }

    case CN_UPDATE_ASSET_RPM:
      {
        gchar *tool = g_find_program_in_path ("dnf");

        if (tool != NULL)
          {
            g_ptr_array_add (argv, tool);
            g_ptr_array_add (argv, g_strdup ("install"));
            g_ptr_array_add (argv, g_strdup ("-y"));
            g_ptr_array_add (argv, g_strdup (path));
            break;
          }

        tool = g_find_program_in_path ("rpm");

        if (tool != NULL)
          {
            g_ptr_array_add (argv, tool);
            g_ptr_array_add (argv, g_strdup ("-Uvh"));
            g_ptr_array_add (argv, g_strdup (path));
            break;
          }

        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                             "Neither dnf nor rpm was found to install the RPM "
                             "package.");
        g_ptr_array_free (argv, TRUE);
        return NULL;
      }

    case CN_UPDATE_ASSET_ARCH:
      {
        gchar *pacman = g_find_program_in_path ("pacman");

        if (pacman == NULL)
          {
            g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                                 "pacman was not found to install the Arch "
                                 "package.");
            g_ptr_array_free (argv, TRUE);
            return NULL;
          }

        g_ptr_array_add (argv, pacman);
        g_ptr_array_add (argv, g_strdup ("-U"));
        g_ptr_array_add (argv, g_strdup ("--noconfirm"));
        g_ptr_array_add (argv, g_strdup (path));
        break;
      }

    case CN_UPDATE_ASSET_TARBALL:
      {
        gchar *tar = g_find_program_in_path ("tar");
        gchar *shell = g_find_program_in_path ("sh");

        if (tar == NULL)
          {
            g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                                 "tar was not found to install the generic "
                                 "Linux tarball.");
            g_free (shell);
            g_ptr_array_free (argv, TRUE);
            return NULL;
          }

        if (shell == NULL)
          shell = g_strdup ("/bin/sh");

        /* Extract into / and refresh the desktop/icon caches in the same
         * elevated invocation so the update needs only one authentication
         * prompt and the new launcher/icon are immediately visible. */
        const gchar *script =
          "\"$1\" --no-same-owner -C / -xzf \"$2\" || exit $?; "
          "if command -v update-desktop-database >/dev/null 2>&1; then "
          "update-desktop-database -q /usr/share/applications || :; fi; "
          "if command -v gtk-update-icon-cache >/dev/null 2>&1; then "
          "gtk-update-icon-cache -q -t -f /usr/share/icons/hicolor || :; fi";

        g_ptr_array_add (argv, shell);
        g_ptr_array_add (argv, g_strdup ("-c"));
        g_ptr_array_add (argv, g_strdup (script));
        g_ptr_array_add (argv, g_strdup ("ncpd-install"));
        g_ptr_array_add (argv, tar);
        g_ptr_array_add (argv, g_strdup (path));
        break;
      }

    default:
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                           "No installer is available for this release asset.");
      g_ptr_array_free (argv, TRUE);
      return NULL;
    }

  g_ptr_array_add (argv, NULL);
  return (gchar **) g_ptr_array_free (argv, FALSE);
}

static void
app_update_worker (GTask *task, gpointer source, gpointer task_data,
                   GCancellable *cancellable)
{
  (void) source;

  AppUpdateRequest *request = task_data;
  CnWindow *self = request->window;
  AppUpdateResult *result = g_new0 (AppUpdateResult, 1);
  result->version = g_strdup (request->version);
  result->asset_name = g_strdup (request->asset_name);

  GError *error = NULL;
  gchar *sums_text = NULL;
  gchar *expected = NULL;
  gchar *install_path = NULL;
  gchar *extract_dir = NULL;
  gchar **argv = NULL;
  gchar *stdout_text = NULL;
  gchar *stderr_text = NULL;

  app_update_post_status (self, -1.0, "Downloading SHA256SUMS…");

  if (!remove_stale_update_file (request->sums_dest, &error))
    goto done;

  if (!cn_download_file (request->sums_url, request->sums_dest, cancellable,
                         NULL, NULL, &error))
    goto done;

  if (!g_file_get_contents (request->sums_dest, &sums_text, NULL, &error))
    goto done;

  expected = cn_updates_lookup_sha256 (sums_text, request->asset_name, &error);

  if (expected == NULL)
    goto done;

  gboolean verified = g_file_test (request->dest, G_FILE_TEST_IS_REGULAR) &&
                     cn_updates_verify_file (request->dest, expected,
                                             request->expected_size, NULL);

  if (!verified)
    {
      /* Never resume from an unverified asset: a stale or tampered partial
       * file could otherwise poison the Range download. Always start the
       * self-update asset from a clean file, then verify the checksum. */
      if (!remove_stale_update_file (request->dest, &error))
        goto done;

      app_update_post_status (self, 0.0,
                              "Downloading verified release asset…");

      AppUpdateDownloadContext download_context = { self, request->version };

      if (!cn_download_file (request->asset_url, request->dest, cancellable,
                             app_update_download_progress, &download_context,
                             &error))
        goto done;

      app_update_post_status (self, 1.0, "Verifying SHA-256 checksum…");

      if (!cn_updates_verify_file (request->dest, expected,
                                   request->expected_size, &error))
        {
          g_unlink (request->dest);
          goto done;
        }
    }

  app_update_post_status (self, 1.0,
                          "Checksum verified. Installing with administrator "
                          "authentication…");

  install_path = g_strdup (request->dest);

  if (request->kind == CN_UPDATE_ASSET_ARCH)
    {
      extract_dir = cn_archive_extract_temp (request->dest, &error);

      if (extract_dir == NULL)
        goto done;

      GDir *dir = g_dir_open (extract_dir, 0, &error);

      if (dir == NULL)
        goto done;

      const gchar *entry;
      gboolean found_package = FALSE;

      while ((entry = g_dir_read_name (dir)) != NULL)
        {
          if (g_str_has_prefix (entry, "ncpd-") &&
              strstr (entry, ".pkg.tar.") != NULL)
            {
              g_free (install_path);
              install_path = g_build_filename (extract_dir, entry, NULL);
              found_package = TRUE;
              break;
            }
        }

      g_dir_close (dir);

      if (!found_package)
        {
          g_set_error_literal (&error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                               "The Arch release archive does not contain a "
                               "ncpd package (.pkg.tar.*).");
          goto done;
        }
    }

  argv = app_update_build_install_argv (request->kind, install_path, &error);

  if (argv == NULL)
    goto done;

  gint wait_status = 0;

  if (!g_spawn_sync (NULL, argv, NULL, G_SPAWN_DEFAULT, NULL, NULL,
                     &stdout_text, &stderr_text, &wait_status, &error))
    goto done;

  gboolean exited_normally = WIFEXITED (wait_status);
  gint exit_code = exited_normally ? WEXITSTATUS (wait_status) : -1;

  if (!exited_normally || exit_code != 0)
    {
      if (exit_code == 126 || exit_code == 127)
        {
          result->error = g_strdup (
            "Administrator authentication was cancelled or not authorized. "
            "The update was not installed.");
        }
      else
        {
          const gchar *detail = stderr_text != NULL && *stderr_text != '\0'
                                  ? stderr_text
                                  : (stdout_text != NULL &&
                                     *stdout_text != '\0'
                                       ? stdout_text
                                       : "The installer produced no output.");
          gchar *trimmed = g_strstrip (g_strdup (detail));

          if (strlen (trimmed) > 1200)
            {
              gchar *tail = g_strdup (trimmed + strlen (trimmed) - 1200);
              g_free (trimmed);
              trimmed = tail;
            }

          result->error = exited_normally
                            ? g_strdup_printf (
                                "The package installer exited with status %d: "
                                "%s", exit_code, trimmed)
                            : g_strdup_printf (
                                "The package installer was terminated before "
                                "finishing: %s", trimmed);
          g_free (trimmed);
        }

      goto done;
    }

  result->ok = TRUE;
  app_update_post_status (self, 1.0, "NCPD update installed and verified.");

done:
  if (!result->ok && result->error == NULL)
    result->error = g_strdup (error != NULL ? error->message
                                            : "The update could not be "
                                              "completed.");

  if (error != NULL)
    g_warning ("NCPD self-update failed: %s", error->message);

  if (argv != NULL)
    g_strfreev (argv);

  if (extract_dir != NULL)
    {
      cn_remove_tree (extract_dir);
      g_free (extract_dir);
    }

  g_free (install_path);
  g_free (expected);
  g_free (sums_text);
  g_free (stdout_text);
  g_free (stderr_text);
  g_clear_error (&error);

  g_task_return_pointer (task, result,
                         (GDestroyNotify) app_update_result_free);
}

static void
on_app_update_finished (GObject *source, GAsyncResult *async_result,
                        gpointer user_data)
{
  (void) user_data;

  CnWindow *self = CN_WINDOW (source);
  GError *error = NULL;
  AppUpdateResult *result = g_task_propagate_pointer (G_TASK (async_result),
                                                      &error);

  self->app_update_running = FALSE;
  gtk_widget_set_sensitive (self->btn_check_app, TRUE);
  set_app_update_progress (self, FALSE, 0.0, NULL);

  if (result == NULL || !result->ok)
    {
      const gchar *detail = result != NULL && result->error != NULL
                              ? result->error
                              : (error != NULL ? error->message
                                               : "The update could not be "
                                                 "completed.");
      g_warning ("NCPD self-update failed: %s", detail);

      gchar *text = g_strdup_printf ("NCPD update failed: %s", detail);
      gtk_label_set_text (GTK_LABEL (self->lbl_app_update), text);

      if (self->lbl_app_update_bar != NULL)
        gtk_label_set_text (GTK_LABEL (self->lbl_app_update_bar), text);

      show_app_update_bar (self);

      self->app_update_installed = FALSE;
      set_app_update_buttons (self, self->app_release != NULL, FALSE);
      if (self->btn_open_release != NULL)
        gtk_widget_set_sensitive (self->btn_open_release,
                                  self->app_release_url != NULL &&
                                  *self->app_release_url != '\0');
      show_message (self, GTK_MESSAGE_ERROR, "NCPD update failed", detail);
      g_free (text);
    }
  else
    {
      g_info ("NCPD self-update installed %s from %s",
              result->version != NULL ? result->version : "?",
              result->asset_name != NULL ? result->asset_name : "release asset");

      self->app_update_installed = TRUE;

      gchar *done = g_strdup_printf (
        "NCPD %s is installed. Restart NCPD to use the new version.",
        result->version != NULL ? result->version : "update");
      gtk_label_set_text (GTK_LABEL (self->lbl_app_update), done);

      if (self->lbl_app_update_bar != NULL)
        gtk_label_set_text (GTK_LABEL (self->lbl_app_update_bar), done);

      show_app_update_bar (self);
      set_app_update_buttons (self, FALSE, TRUE);
      g_free (done);
    }

  app_update_result_free (result);
  g_clear_error (&error);
}

static void
start_app_update (CnWindow *self, AppUpdateRequest *request)
{
  self->app_update_running = TRUE;
  self->app_update_installed = FALSE;

  gtk_widget_set_sensitive (self->btn_check_app, FALSE);
  set_app_update_buttons (self, TRUE, FALSE);
  set_app_update_progress (self, TRUE, 0.0,
                           "Contacting GitHub release assets…");

  gchar *status = g_strdup_printf ("Updating NCPD to %s…", request->version);
  gtk_label_set_text (GTK_LABEL (self->lbl_app_update), status);
  g_free (status);

  if (self->lbl_app_update_bar != NULL)
    {
      gchar *bar = g_strdup_printf (
        "Downloading NCPD %s and verifying its SHA-256 checksum before "
        "installing…", request->version);
      gtk_label_set_text (GTK_LABEL (self->lbl_app_update_bar), bar);
      g_free (bar);
    }

  show_app_update_bar (self);

  GTask *task = g_task_new (self, NULL, on_app_update_finished, self);
  g_task_set_task_data (task, request,
                        (GDestroyNotify) app_update_request_free);
  g_task_run_in_thread (task, app_update_worker);
  g_object_unref (task);
}

static void
on_install_app_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;
  g_info ("UI action: download and install app update");

  if (self->app_update_running || self->app_check_running ||
      self->app_update_confirming)
    return;

  if (self->app_release == NULL)
    {
      show_message (self, GTK_MESSAGE_INFO, "No update is loaded",
                    "Use Check app update first to fetch the latest release "
                    "and its assets.");
      return;
    }

  gchar *os_id = NULL;
  gchar *os_like = NULL;
  gchar *arch = NULL;
  cn_updates_detect_system (&os_id, &os_like, &arch);

  GError *error = NULL;
  CnUpdateAssetKind kind = CN_UPDATE_ASSET_NONE;
  CnGithubAsset *asset = cn_updates_select_asset (self->app_release, os_id,
                                                  os_like, arch, &kind,
                                                  &error);

  if (asset == NULL)
    {
      show_message (self, GTK_MESSAGE_WARNING, "No matching update asset",
                    error != NULL ? error->message
                                  : "This release has no installer for this "
                                    "system. Open the release page instead.");
      g_clear_error (&error);
      g_free (os_id);
      g_free (os_like);
      g_free (arch);
      return;
    }

  CnGithubAsset *sums_asset = cn_updates_find_asset (self->app_release,
                                                     "SHA256SUMS");

  if (sums_asset == NULL || sums_asset->url == NULL ||
      *sums_asset->url == '\0')
    {
      show_message (self, GTK_MESSAGE_WARNING, "Update checksum unavailable",
                    "This release does not publish a SHA256SUMS asset, so "
                    "NCPD refuses to install it automatically. Open the "
                    "release page to install it manually.");
      g_free (os_id);
      g_free (os_like);
      g_free (arch);
      return;
    }

  /* Snapshot the release and asset details before the blocking confirmation
   * dialog: a timed background check can complete while the dialog spins the
   * main loop and replace self->app_release. */
  gchar *version = g_strdup (self->app_release->version);
  gchar *asset_name = g_strdup (asset->name);
  gchar *asset_url = g_strdup (asset->url);
  gchar *sums_url = g_strdup (sums_asset->url);
  guint64 asset_size = asset->size;

  gchar *size_text = asset_size > 0 ? g_format_size (asset_size)
                                    : g_strdup ("unknown size");
  gchar *detail = g_strdup_printf (
    "NCPD %s will download %s (%s) and SHA256SUMS from GitHub, verify the "
    "file's SHA-256 digest, and install it for %s (%s). The installer runs "
    "with administrator authentication; cancelling that prompt leaves your "
    "system unchanged. After installation, restart NCPD to use the new "
    "version.",
    version != NULL ? version : "update",
    asset_name, size_text,
    os_id != NULL && *os_id != '\0' ? os_id : "this Linux system",
    arch != NULL && *arch != '\0' ? arch : "unknown architecture");

  GtkWidget *dialog = gtk_message_dialog_new (
    GTK_WINDOW (self), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
    "Install NCPD %s?", version != NULL ? version : "update");
  gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (dialog),
                                            "%s", detail);
  gtk_dialog_add_button (GTK_DIALOG (dialog), "Cancel",
                         GTK_RESPONSE_CANCEL);
  GtkWidget *install_button = gtk_dialog_add_button (
    GTK_DIALOG (dialog), "Download & install", GTK_RESPONSE_ACCEPT);
  gtk_style_context_add_class (
    gtk_widget_get_style_context (install_button), "suggested-action");
  self->app_update_confirming = TRUE;
  gint response = gtk_dialog_run (GTK_DIALOG (dialog));
  self->app_update_confirming = FALSE;
  gtk_widget_destroy (dialog);

  g_free (detail);
  g_free (size_text);

  if (response != GTK_RESPONSE_ACCEPT)
    {
      g_info ("Self-update cancelled by user");
      g_free (version);
      g_free (asset_name);
      g_free (asset_url);
      g_free (sums_url);
      g_free (os_id);
      g_free (os_like);
      g_free (arch);
      return;
    }

  gchar *downloads = downloads_dir ();
  gchar *updates_dir = g_build_filename (downloads, "updates", NULL);
  gchar *dest = g_build_filename (updates_dir, asset_name, NULL);
  gchar *sums_dest = g_build_filename (updates_dir, "SHA256SUMS", NULL);

  AppUpdateRequest *request = g_new0 (AppUpdateRequest, 1);
  request->window = g_object_ref (self);
  request->version = g_strdup (version);
  request->asset_name = g_strdup (asset_name);
  request->asset_url = g_strdup (asset_url);
  request->sums_url = g_strdup (sums_url);
  request->sums_dest = g_strdup (sums_dest);
  request->dest = g_strdup (dest);
  request->expected_size = asset_size;
  request->kind = kind;

  g_free (downloads);
  g_free (updates_dir);
  g_free (dest);
  g_free (sums_dest);
  g_free (version);
  g_free (asset_name);
  g_free (asset_url);
  g_free (sums_url);
  g_free (os_id);
  g_free (os_like);
  g_free (arch);

  start_app_update (self, request);
}

static void
restart_ncpd (CnWindow *self)
{
  gchar *executable = NULL;
  gchar *link = g_file_read_link ("/proc/self/exe", NULL);

  if (link != NULL)
    {
      gsize length = strlen (link);
      const gchar *suffix = " (deleted)";

      if (length > strlen (suffix) &&
          g_str_has_suffix (link, suffix))
        link[length - strlen (suffix)] = '\0';

      if (g_file_test (link, G_FILE_TEST_IS_EXECUTABLE))
        executable = g_strdup (link);
    }

  g_free (link);

  if (executable == NULL &&
      g_file_test ("/usr/bin/ncpd", G_FILE_TEST_IS_EXECUTABLE))
    executable = g_strdup ("/usr/bin/ncpd");
  else if (executable == NULL &&
           g_file_test ("/usr/local/bin/ncpd", G_FILE_TEST_IS_EXECUTABLE))
    executable = g_strdup ("/usr/local/bin/ncpd");
  else if (executable == NULL)
    executable = g_find_program_in_path ("ncpd");

  if (executable == NULL)
    {
      show_message (self, GTK_MESSAGE_WARNING, "Cannot restart NCPD",
                    "The new ncpd executable could not be located. Close "
                    "NCPD and start it again.");
      return;
    }

  gchar *basename = g_path_get_basename (executable);

  if (g_strcmp0 (basename, "ncpd") != 0)
    {
      show_message (self, GTK_MESSAGE_WARNING, "Cannot restart NCPD",
                    "The running executable is not the installed ncpd "
                    "binary. Close NCPD and start ncpd again.");
      g_free (basename);
      g_free (executable);
      return;
    }

  g_free (basename);

  g_info ("Restarting NCPD via %s", executable);

  GError *error = NULL;
  gchar pid_text[32];
  g_snprintf (pid_text, sizeof pid_text, "%ld", (long) getpid ());
  gchar *argv[] = {
    (gchar *) "/bin/sh", (gchar *) "-c",
    (gchar *) "while kill -0 \"$2\" 2>/dev/null; do sleep 0.1; done; "
              "exec \"$1\"",
    (gchar *) "ncpd-restart", executable, pid_text, NULL
  };

  if (!g_spawn_async (NULL, argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL,
                      &error))
    {
      show_message (self, GTK_MESSAGE_ERROR, "Cannot restart NCPD",
                    error != NULL ? error->message
                                  : "The restart helper could not be started.");
      g_clear_error (&error);
      g_free (executable);
      return;
    }

  g_free (executable);

  GApplication *application = G_APPLICATION (
    gtk_window_get_application (GTK_WINDOW (self)));

  if (application != NULL)
    g_application_quit (application);
  else
    gtk_widget_destroy (GTK_WIDGET (self));
}

static void
on_restart_app_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;
  g_info ("UI action: restart NCPD for update");
  restart_ncpd (self);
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
  CnAppRelease *release; /* owned full release when newer */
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
  cn_app_release_free (result->release);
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
          "NCPD %s is available (you have %s).\n\n%s",
          release->version,
          request->version != NULL ? request->version : CN_VERSION,
          release->notes != NULL && *release->notes != '\0'
            ? release->notes : "Open the release page to download it.");
      else
        result->message = g_strdup_printf (
          "NCPD %s is up to date (latest release: %s).",
          request->version != NULL ? request->version : CN_VERSION,
          release->version);

      result->release = release; /* ownership moves to the result */
      release = NULL;
    }

  cn_app_release_free (release);
  g_clear_error (&error);
  g_task_return_pointer (task, result, (GDestroyNotify) app_check_result_free);
}

static void on_open_release_clicked (GtkButton *button, CnWindow *self);
static void on_install_app_clicked (GtkButton *button, CnWindow *self);
static void on_restart_app_clicked (GtkButton *button, CnWindow *self);
static void restart_ncpd (CnWindow *self);

static void
set_app_update_buttons (CnWindow *self, gboolean can_install,
                        gboolean can_restart)
{
  if (self->btn_install_app != NULL)
    {
      gtk_button_set_label (GTK_BUTTON (self->btn_install_app),
                            can_restart ? "Update installed"
                                        : "Download & install update");
      gtk_widget_set_sensitive (self->btn_install_app,
                                can_install && !self->app_update_running);
      gtk_widget_set_visible (self->btn_install_app, can_install);
    }

  if (self->btn_restart_app != NULL)
    {
      gtk_widget_set_sensitive (self->btn_restart_app,
                                can_restart && !self->app_update_running);
      gtk_widget_set_visible (self->btn_restart_app, can_restart);
    }

  if (self->btn_bar_install != NULL)
    {
      gtk_button_set_label (GTK_BUTTON (self->btn_bar_install),
                            can_restart ? "Restart NCPD"
                                        : "Download & install");
      gtk_widget_set_sensitive (self->btn_bar_install,
                                (can_install || can_restart) &&
                                !self->app_update_running);
      gtk_widget_set_visible (self->btn_bar_install,
                              can_install || can_restart);
    }
}

static void
set_app_update_progress (CnWindow *self, gboolean visible,
                         gdouble fraction, const gchar *text)
{
  if (self->app_update_progress_bar != NULL)
    {
      if (fraction >= 0.0)
        gtk_progress_bar_set_fraction (
          GTK_PROGRESS_BAR (self->app_update_progress_bar), fraction);
      gtk_widget_set_visible (self->app_update_progress_bar, visible);
    }

  if (self->lbl_app_update_progress != NULL)
    {
      if (text != NULL)
        gtk_label_set_text (GTK_LABEL (self->lbl_app_update_progress), text);
      gtk_widget_set_visible (self->lbl_app_update_progress, visible);
    }
}

static void
show_app_update_reminder (CnWindow *self, const gchar *version,
                          gboolean notify)
{
  if (self->app_update_bar != NULL && self->lbl_app_update_bar != NULL)
    {
      gchar *text = g_strdup_printf (
        "NCPD %s is available (installed: %s). Download & install verifies "
        "the release asset against SHA256SUMS before installing.",
        version, CN_VERSION);
      gtk_label_set_text (GTK_LABEL (self->lbl_app_update_bar), text);
      show_app_update_bar (self);
      set_app_update_buttons (self, TRUE, FALSE);
      g_free (text);
    }

  if (!notify)
    return;

  GApplication *application = G_APPLICATION (
    gtk_window_get_application (GTK_WINDOW (self)));

  if (application != NULL)
    {
      gchar *title = g_strdup_printf ("NCPD %s is available", version);
      gchar *body = g_strdup_printf (
        "You are running %s. Open NCPD and choose Download & install to "
        "verify and install the update.", CN_VERSION);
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
      g_warning ("NCPD update check failed: %s",
                 checked != NULL && checked->error != NULL
                   ? checked->error
                   : (error != NULL ? error->message : "unknown error"));

      if (checked != NULL && checked->automatic)
        gtk_label_set_text (GTK_LABEL (self->lbl_app_update),
                            "Could not check for a NCPD update. Use "
                            "Check app update to try again.");
      else
        gtk_label_set_text (GTK_LABEL (self->lbl_app_update),
                            checked != NULL && checked->error != NULL
                              ? checked->error
                              : (error != NULL ? error->message
                                               : "Update check failed"));

      gtk_widget_set_sensitive (
        self->btn_open_release,
        self->app_release_url != NULL && *self->app_release_url != '\0');
      set_app_update_buttons (self,
                              self->app_release != NULL &&
                                !self->app_update_installed,
                              self->app_update_installed);
    }
  else
    {
      g_info ("NCPD update check: local %s, latest %s%s",
              CN_VERSION, checked->version != NULL ? checked->version : "?",
              checked->newer ? " (newer available)" : " (up to date)");
      gtk_label_set_text (GTK_LABEL (self->lbl_app_update), checked->message);
      g_free (self->app_release_url);
      self->app_release_url = g_strdup (checked->page_url);
      gtk_widget_set_sensitive (self->btn_open_release,
                                self->app_release_url != NULL &&
                                *self->app_release_url != '\0');

      gboolean already_installed =
        self->app_update_installed && self->app_release != NULL &&
        checked->version != NULL &&
        g_strcmp0 (self->app_release->version, checked->version) == 0;

      if (checked->newer && checked->release != NULL && checked->version != NULL)
        {
          if (already_installed)
            {
              g_clear_pointer (&self->app_release, cn_app_release_free);
              self->app_release = checked->release;
              checked->release = NULL;

              gchar *done = g_strdup_printf (
                "NCPD %s is installed. Restart NCPD to use the new version.",
                checked->version);
              gtk_label_set_text (GTK_LABEL (self->lbl_app_update), done);
              if (self->lbl_app_update_bar != NULL)
                gtk_label_set_text (GTK_LABEL (self->lbl_app_update_bar),
                                    done);
              show_app_update_bar (self);
              set_app_update_progress (self, FALSE, 0.0, NULL);
              set_app_update_buttons (self, FALSE, TRUE);
              g_free (done);
            }
          else
            {
              g_clear_pointer (&self->app_release, cn_app_release_free);
              self->app_release = checked->release;
              checked->release = NULL;
              self->app_update_installed = FALSE;
              set_app_update_progress (self, FALSE, 0.0, NULL);
              show_app_update_reminder (self, checked->version,
                                        checked->automatic);
            }
        }
      else
        {
          g_clear_pointer (&self->app_release, cn_app_release_free);
          self->app_update_installed = FALSE;
          set_app_update_progress (self, FALSE, 0.0, NULL);
          set_app_update_buttons (self, FALSE, FALSE);
          if (self->app_update_bar != NULL)
            gtk_widget_hide (self->app_update_bar);
        }
    }

  app_check_result_free (checked);
  g_clear_error (&error);
}

static void
start_app_check (CnWindow *self, gboolean automatic)
{
  if (self->app_check_running || self->app_update_running ||
      self->app_update_confirming)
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
  if (self->btn_install_app != NULL)
    gtk_widget_set_sensitive (self->btn_install_app, FALSE);
  if (self->btn_bar_install != NULL)
    gtk_widget_set_sensitive (self->btn_bar_install, FALSE);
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

  if (cn_env_override ("NO_UPDATE_CHECK") != NULL)
    {
      g_info ("Automatic app update check disabled by "
              "NCPD_NO_UPDATE_CHECK");
      return G_SOURCE_REMOVE;
    }

  CnSettings *settings = cn_settings_load ();
  gboolean enabled = settings == NULL || settings->auto_update_check;
  cn_settings_free (settings);

  if (!enabled)
    {
      g_info ("Automatic app update check disabled in settings");
      return G_SOURCE_REMOVE;
    }

  self->app_auto_checked = TRUE;
  start_app_check (self, TRUE);
  return G_SOURCE_REMOVE;
}

static void
on_check_app_clicked (GtkButton *button, CnWindow *self)
{
  g_info ("UI action: check app update");
  (void) button;

  start_app_check (self, FALSE);
}

static void
on_app_update_bar_response (GtkInfoBar *bar, gint response, CnWindow *self)
{
  g_info ("UI action: app update bar response %d", response);

  if (response == GTK_RESPONSE_APPLY)
    {
      if (self->app_update_installed)
        restart_ncpd (self);
      else
        on_install_app_clicked (NULL, self);
      return;
    }

  if (response == GTK_RESPONSE_YES)
    {
      restart_ncpd (self);
      return;
    }

  if (response == GTK_RESPONSE_ACCEPT)
    {
      on_open_release_clicked (NULL, self);
      return;
    }

  gtk_widget_hide (GTK_WIDGET (bar));
}

static void
on_open_release_clicked (GtkButton *button, CnWindow *self)
{
  g_info ("UI action: open release page");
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
  g_info ("UI action: open log file");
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
  g_info ("UI action: play");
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

  gtk_box_pack_start (GTK_BOX (box),
                      make_title ("ENVIRONMENT // DASHBOARD"), FALSE, FALSE, 0);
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

  g_info ("UI action: select playstyle %s", id);
  CnSelection *next = cn_selection_for_playstyle (self->pack, id);

  if (next == NULL)
    return;

  g_clear_pointer (&self->selection, cn_selection_free);
  self->selection = next;
  save_selection (self);
  populate_pack_view (self);
  update_playstyle_labels (self);
  refresh_registry_view (self);
}

static void
apply_mod_toggle (CnWindow *self, const gchar *key, gboolean enable)
{
  if (self->pack == NULL || self->selection == NULL || key == NULL)
    return;

  CnPackMod *mod = cn_pack_find_mod (self->pack, key);

  if (mod == NULL || mod->role == CN_ROLE_CORE)
    return;

  g_info ("UI action: toggle mod %s -> %s", key, enable ? "on" : "off");

  if (!enable)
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
              refresh_registry_view (self);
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
  refresh_registry_view (self);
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
      g_info ("UI action: toggle group %s -> %s", key,
              enabled ? "off" : "on");
      cn_selection_set_group (self->selection, key, !enabled);
      save_selection (self);
      populate_pack_view (self);
      update_playstyle_labels (self);
      refresh_registry_view (self);
      g_free (key);
      return;
    }

  apply_mod_toggle (self, key, !enabled);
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
    {
      g_info ("UI action: download Nexus mod %" G_GINT64_FORMAT
              " file %" G_GINT64_FORMAT " from the Mods page",
              mod->nexus_mod_id, mod->file_id);
      start_nxm_install (self, mod->nexus_mod_id, mod->file_id, NULL, 0);
    }
  else
    {
      g_info ("UI action: download rejected for mod with no pinned file (%s)",
              key != NULL ? key : "unknown");
      show_message (self, GTK_MESSAGE_INFO, "No Nexus file pinned",
                    "This pack entry has no Nexus mod/file id yet. Install the "
                    "archive from the Files page instead.");
    }
}

static void
on_mod_page_activate (GtkMenuItem *item, CnWindow *self)
{
  const gchar *key = g_object_get_data (G_OBJECT (item), "mod-key");
  g_info ("UI action: open Nexus page for pack mod %s",
          key != NULL ? key : "unknown");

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

  g_info ("UI action: activate mod row %s (%s)",
          key != NULL ? key : "(none)", is_group ? "group" : "mod");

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

  g_info ("UI action: open context menu for mod %s", key);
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

  gtk_box_pack_start (GTK_BOX (box),
                      make_title ("LOAD ORDER // SEQUENCE"), FALSE, FALSE, 0);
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
                    "NCPD could not find a mods folder to install "
                    "into. Set NCPD_MODS_DIR or install the game and "
                    "rescan.");
      return;
    }

  if (archive == NULL)
    return;

  g_info ("UI action: install archive %s into %s", archive, self->mods_dir);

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
    "Extracting and installing %s…\nNCPD checks every archive path and "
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
  g_info ("UI action: open install archive chooser");
  (void) button;

  if (self->mods_dir == NULL)
    {
      show_message (self, GTK_MESSAGE_ERROR, "No mods folder",
                    "NCPD could not find a mods folder to install "
                    "into. Set NCPD_MODS_DIR or install the game and "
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
      g_info ("UI action: rejected dropped item (not a local file)");
      gtk_drag_finish (context, FALSE, FALSE, time);
      return;
    }

  g_info ("UI action: dropped archive %s", path);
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

  g_info ("UI action: files filter changed to \"%s\"",
          gtk_entry_get_text (GTK_ENTRY (self->files_search)));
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

  gtk_box_pack_start (GTK_BOX (box),
                      make_title ("QUARANTINE / CONFLICTS"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Mods discovered on disk across the "
                                     "NCPD library, the entire "
                                     "Cyberpunk Steam directory (REDmod, "
                                     "CET, RED4EXT, archive/pc/mod, r6 "
                                     "tweaks/audioware) and Amethyst's "
                                     "staging folder. Personal = local "
                                     "overlay content that is never uploaded. "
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
  g_info ("UI action: open store mod page");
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
  gint64 file_id; /* 0 = choose the best file; non-zero = nxm handoff file */
  gchar *name;
  gchar *author;
  gchar *version;
  gchar *mods_dir;
  gchar *downloads_dir;
  gchar *game_path;
  gchar *api_key;
  gchar *nxm_key;
  gint64 nxm_expires;
  GtkWidget *bar;
  GtkWidget *label;
} StoreInstallRequest;

typedef struct
{
  gchar *name;
  gchar *installed;
  gchar *file;
  gchar *error;
  gchar *import_error;
  gboolean needs_premium;
  gboolean imported;
  guint added;
  guint skipped;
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
  g_free (request->game_path);
  g_free (request->api_key);
  g_free (request->nxm_key);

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

  g_free (result->name);
  g_free (result->installed);
  g_free (result->file);
  g_free (result->error);
  g_free (result->import_error);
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

static gchar *
json_string_or_null (JsonObject *object, const gchar *member)
{
  if (object == NULL || !json_object_has_member (object, member))
    return NULL;

  JsonNode *node = json_object_get_member (object, member);

  if (node == NULL || !JSON_NODE_HOLDS_VALUE (node) ||
      json_node_get_value_type (node) != G_TYPE_STRING)
    return NULL;

  const gchar *value = json_node_get_string (node);
  return value != NULL && *value != '\0' ? g_strdup (value) : NULL;
}

/* nxm:// links carry the mod and file id but not the title/author. Look them
 * up from Nexus v1 so the installed library folder and meta.ini are useful. */
static void
fill_nxm_details (StoreInstallRequest *request)
{
  gchar *path = g_strdup_printf ("games/%s/mods/%" G_GINT64_FORMAT ".json",
                                 CN_NEXUS_GAME_DOMAIN, request->mod_id);
  GError *error = NULL;
  gchar *body = cn_nexus_api_get (path, request->api_key, &error);

  g_free (path);

  if (body == NULL)
    {
      g_info ("nxm: could not fetch mod details for %" G_GINT64_FORMAT ": %s",
              request->mod_id,
              error != NULL ? error->message : "unknown error");
      g_clear_error (&error);
      return;
    }

  JsonParser *parser = json_parser_new ();

  if (json_parser_load_from_data (parser, body, -1, &error))
    {
      JsonNode *root = json_parser_get_root (parser);
      JsonObject *object = root != NULL && JSON_NODE_HOLDS_OBJECT (root)
                             ? json_node_get_object (root) : NULL;
      gchar *name = json_string_or_null (object, "name");
      gchar *author = json_string_or_null (object, "author");
      gchar *version = json_string_or_null (object, "version");

      if (name != NULL)
        {
          g_free (request->name);
          request->name = name;
        }
      else
        g_free (name);

      if (author != NULL)
        {
          g_free (request->author);
          request->author = author;
        }
      else
        g_free (author);

      if (version != NULL)
        {
          g_free (request->version);
          request->version = version;
        }
      else
        g_free (version);

      g_info ("nxm: fetched details for mod %" G_GINT64_FORMAT ": %s",
              request->mod_id,
              request->name != NULL ? request->name : "(unnamed)");
    }
  else
    {
      g_debug ("nxm: detail JSON parse failed: %s",
               error != NULL ? error->message : "unknown error");
    }

  g_clear_error (&error);
  g_object_unref (parser);
  g_free (body);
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
  gboolean ok;

  if (request->file_id > 0)
    {
      fill_nxm_details (request);
      ok = cn_store_install_nxm (
        request->mod_id, request->file_id, request->name, request->author,
        request->version, request->mods_dir, request->downloads_dir,
        request->api_key, request->nxm_key, request->nxm_expires,
        store_install_progress, request, &installed, &file, &error);
    }
  else if (request->api_key != NULL && *request->api_key != '\0')
    {
      /* A personal API key works for metadata on free accounts but direct
       * CDN downloads require Premium. Validate the key in this worker so the
       * UI never assumes Premium and never blocks while checking. */
      CnNexusUser *user = cn_nexus_validate (request->api_key, &error);

      if (user == NULL)
        {
          ok = FALSE;
        }
      else if (!user->premium)
        {
          result->needs_premium = TRUE;
          result->error = g_strdup (
            "This Nexus API key belongs to a free account; direct CDN "
            "downloads require Premium.");
          g_info ("Store: API key account %s is not Premium; switching to "
                  "browser nxm handoff", user->name != NULL ? user->name : "");
          ok = FALSE;
        }
      else
        {
          g_info ("Store: API key account %s is Premium",
                  user->name != NULL ? user->name : "");
          ok = cn_store_install (request->mod_id, request->name,
                                 request->author, request->version,
                                 request->mods_dir, request->downloads_dir,
                                 request->api_key, store_install_progress,
                                 request, &installed, &file, &error);
        }

      cn_nexus_user_free (user);
    }
  else
    {
      ok = cn_store_install (request->mod_id, request->name, request->author,
                             request->version, request->mods_dir,
                             request->downloads_dir, request->api_key,
                             store_install_progress, request, &installed,
                             &file, &error);
    }

  if (ok)
    {
      result->name = g_strdup (request->name != NULL && *request->name != '\0'
                                 ? request->name : file);
      result->installed = installed;
      result->file = file;

      if (request->game_path != NULL && *request->game_path != '\0')
        {
          GError *import_error = NULL;
          guint added = 0;
          guint skipped = 0;

          if (cn_deployment_import_mod (request->game_path, installed, &added,
                                        &skipped, &import_error))
            {
              result->imported = TRUE;
              result->added = added;
              result->skipped = skipped;
              g_info ("Store: imported mod %" G_GINT64_FORMAT " into %s "
                      "(%u new files, %u already present)",
                      request->mod_id, request->game_path, added, skipped);
            }
          else
            {
              result->import_error = g_strdup (
                import_error != NULL ? import_error->message
                                     : "Direct import failed");
              g_warning ("Store: mod %" G_GINT64_FORMAT " installed to the "
                         "library but import into %s failed: %s",
                         request->mod_id, request->game_path,
                         result->import_error);
              g_clear_error (&import_error);
            }
        }
      else
        {
          g_info ("Store: no Cyberpunk install detected; mod %"
                  G_GINT64_FORMAT " installed to library only",
                  request->mod_id);
        }
    }
  else
    {
      if (error != NULL &&
          g_error_matches (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED))
        result->needs_premium = TRUE;

      if (result->error == NULL)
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

  if (finished->needs_premium)
    {
      GtkWidget *label = g_object_get_data (G_OBJECT (dialog), "status-label");
      gtk_label_set_text (GTK_LABEL (label),
                          "Switching to the browser nxm:// handoff…");
      g_info ("Store install needs browser nxm handoff (Nexus Premium is "
              "required for direct downloads)");
    }
  else if (finished->error != NULL)
    {
      GtkWidget *label = g_object_get_data (G_OBJECT (dialog), "status-label");
      gtk_label_set_text (GTK_LABEL (label), finished->error);
      g_warning ("Store install failed: %s", finished->error);
    }
  else
    {
      g_info ("Store install completed: %s (%s) imported=%s%s%s",
              finished->installed ? finished->installed : "unknown path",
              finished->file ? finished->file : "file",
              finished->imported ? "yes" : "no",
              finished->import_error != NULL ? " import_error=" : "",
              finished->import_error != NULL ? finished->import_error : "");
    }

  gtk_dialog_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
}

static GtkWidget *
create_install_dialog (CnWindow *self, const gchar *heading,
                       GtkWidget **label_out, GtkWidget **bar_out)
{
  GtkWidget *dialog = gtk_dialog_new_with_buttons (
    "Installing from Nexus", GTK_WINDOW (self),
    GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    NULL, NULL, NULL);
  GtkWidget *content = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
  GtkWidget *title = gtk_label_new (heading);
  GtkWidget *label = gtk_label_new ("Preparing the download…");
  GtkWidget *bar = gtk_progress_bar_new ();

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

  if (label_out != NULL)
    *label_out = label;

  if (bar_out != NULL)
    *bar_out = bar;

  return dialog;
}

static StoreInstallResult *
copy_install_result (const StoreInstallResult *source)
{
  StoreInstallResult *copy = g_new0 (StoreInstallResult, 1);

  if (source == NULL)
    return copy;

  copy->name = g_strdup (source->name);
  copy->installed = g_strdup (source->installed);
  copy->file = g_strdup (source->file);
  copy->error = g_strdup (source->error);
  copy->import_error = g_strdup (source->import_error);
  copy->needs_premium = source->needs_premium;
  copy->imported = source->imported;
  copy->added = source->added;
  copy->skipped = source->skipped;
  return copy;
}

static StoreInstallResult *
run_store_install_dialog (CnWindow *self,
                          StoreInstallRequest *request,
                          const gchar *heading)
{
  GtkWidget *label = NULL;
  GtkWidget *bar = NULL;
  GtkWidget *dialog = create_install_dialog (self, heading, &label, &bar);

  request->bar = g_object_ref (bar);
  request->label = g_object_ref (label);

  GTask *task = g_task_new (self, NULL, on_store_install_finished, dialog);
  g_task_set_task_data (task, request,
                        (GDestroyNotify) store_install_request_free);
  g_task_run_in_thread (task, store_install_worker);
  g_object_unref (task);

  gtk_dialog_run (GTK_DIALOG (dialog));

  StoreInstallResult *stored = g_object_get_data (G_OBJECT (dialog),
                                                  "install-result");
  StoreInstallResult *result = copy_install_result (stored);

  gtk_widget_destroy (dialog);
  return result;
}

static void
show_install_result (CnWindow *self, const StoreInstallResult *finished)
{
  if (finished == NULL)
    {
      show_message (self, GTK_MESSAGE_ERROR, "Install failed",
                    "The install worker returned no result.");
      return;
    }

  if (finished->error != NULL)
    {
      gchar *detail = g_strdup_printf (
        "%s\n\nThe archive stays in Downloads if it was fetched, so you can "
        "retry or install it from the Files page.",
        finished->error);
      show_message (self, GTK_MESSAGE_ERROR, "Install failed", detail);
      g_free (detail);
      return;
    }

  const gchar *name = finished->name != NULL && *finished->name != '\0'
                        ? finished->name : "The mod";
  GString *detail = g_string_new (NULL);

  g_string_append_printf (detail,
                          "%s was installed into the NCPD mod "
                          "library.\n%s",
                          name,
                          finished->installed != NULL
                            ? finished->installed : "");

  if (finished->imported)
    {
      g_string_append_printf (
        detail,
        "\n\nImported into Cyberpunk 2077 with the deployment journal: %u new "
        "file%s, %u already present.",
        finished->added, finished->added == 1 ? "" : "s", finished->skipped);
    }
  else if (finished->import_error != NULL)
    {
      g_string_append_printf (
        detail,
        "\n\nIt could not be imported into the game automatically:\n%s\n\n"
        "Nothing unmanaged was overwritten. Resolve the conflict and deploy "
        "from the Dashboard, or check the log for details.",
        finished->import_error);
    }
  else
    {
      g_string_append (
        detail,
        "\n\nNo Cyberpunk 2077 install was detected, so the mod was not "
        "imported into the game.");
    }

  GtkMessageType type = finished->import_error != NULL ? GTK_MESSAGE_WARNING
                                                        : GTK_MESSAGE_INFO;
  const gchar *title = finished->imported ? "Mod installed & imported"
                     : finished->import_error != NULL
                       ? "Installed; import needs attention"
                       : "Mod installed";

  g_info ("UI action result: %s (%s) imported=%s", title, name,
          finished->imported ? "yes" : "no");
  show_message (self, type, title, detail->str);
  g_string_free (detail, TRUE);

  refresh_data (self);

  if (self->stack != NULL)
    gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "files");
}

static void
free_premium_handoff (CnWindow *self, gint64 mod_id)
{
  open_store_file_page (mod_id);
  show_message (
    self, GTK_MESSAGE_INFO, "Free Nexus account",
    "Nexus does not allow direct CDN downloads for free accounts. The mod "
    "page opened in your browser with the files tab selected.\n\n"
    "Choose a file and press “Download with manager”. Your browser sends an "
    "nxm:// link to NCPD, which downloads the archive, installs it in "
    "the library and imports it into Cyberpunk through the deployment "
    "journal. Premium accounts install in one click.");
}

static void
on_store_install_clicked (GtkButton *button, CnWindow *self)
{
  StoreModRef *ref = g_object_get_data (G_OBJECT (button), "store-mod");

  if (ref == NULL)
    return;

  g_info ("UI action: install requested for mod %lld (%s)",
          (long long) ref->mod_id,
          ref->name != NULL ? ref->name : "unknown");

  CnSettings *settings = cn_settings_load ();
  CnNexusToken *token = cn_nexus_token_load ();
  gboolean has_key = settings->api_key != NULL && *settings->api_key != '\0';
  gboolean token_premium = token != NULL && token->premium;

  if (token != NULL && !token_premium)
    {
      g_info ("Store install: OAuth account is not Premium; using browser "
              "nxm handoff");
      free_premium_handoff (self, ref->mod_id);
      cn_nexus_token_free (token);
      cn_settings_free (settings);
      return;
    }

  if (token == NULL && !has_key)
    {
      g_info ("Store install: not signed in");
      gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "settings");
      show_message (
        self, GTK_MESSAGE_INFO, "Sign in to install",
        "Sign in to Nexus from Settings to install mods from the store. "
        "A personal API key also works as a development fallback.");
      cn_nexus_token_free (token);
      cn_settings_free (settings);
      return;
    }

  gchar *downloads = downloads_dir ();
  gchar *heading = g_strdup_printf ("Installing %s",
                                    ref->name != NULL ? ref->name : "mod");
  StoreInstallRequest *request = g_new0 (StoreInstallRequest, 1);

  request->mod_id = ref->mod_id;
  request->name = g_strdup (ref->name);
  request->author = g_strdup (ref->author);
  request->version = g_strdup (ref->version);
  request->mods_dir = g_strdup (self->mods_dir);
  request->downloads_dir = g_strdup (downloads);
  request->game_path = self->game != NULL
                         ? g_strdup (self->game->game_path) : NULL;

  /* Prefer the OAuth token so it can refresh automatically; only pass the API
   * key when there is no stored OAuth token. */
  request->api_key = token == NULL && has_key
                       ? g_strdup (settings->api_key) : NULL;

  g_info ("Store install request: mod=%lld file=auto auth=%s game=%s",
          (long long) ref->mod_id,
          request->api_key != NULL ? "api-key" : "oauth-token",
          request->game_path != NULL ? request->game_path : "(none)");

  StoreInstallResult *finished = run_store_install_dialog (self, request,
                                                           heading);

  if (finished != NULL && finished->needs_premium)
    {
      g_info ("Store install: API key account is not Premium; falling back "
              "to browser nxm handoff");
      free_premium_handoff (self, ref->mod_id);
    }
  else
    {
      show_install_result (self, finished);
    }

  store_install_result_free (finished);
  g_free (heading);
  g_free (downloads);
  cn_nexus_token_free (token);
  cn_settings_free (settings);
}

static void
start_nxm_install (CnWindow *self,
                   gint64 mod_id,
                   gint64 file_id,
                   const gchar *key,
                   gint64 expires)
{
  g_info ("nxm install: mod=%lld file=%lld key=%s expires=%lld",
          (long long) mod_id, (long long) file_id,
          key != NULL && *key != '\0' ? "present" : "missing",
          (long long) expires);

  CnSettings *settings = cn_settings_load ();
  CnNexusToken *token = cn_nexus_token_load ();
  gboolean has_key = settings->api_key != NULL && *settings->api_key != '\0';

  if (token == NULL && !has_key)
    {
      g_info ("nxm install: no credentials available");
      gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "settings");
      show_message (
        self, GTK_MESSAGE_INFO, "Sign in to download nxm links",
        "NCPD needs a Nexus OAuth sign-in or a personal API key in "
        "Settings to resolve the nxm:// download link. Re-open the link from "
        "Nexus after signing in.");
      cn_nexus_token_free (token);
      cn_settings_free (settings);
      return;
    }

  gchar *downloads = downloads_dir ();
  gchar *heading = g_strdup_printf ("Downloading Nexus file %lld",
                                    (long long) file_id);
  StoreInstallRequest *request = g_new0 (StoreInstallRequest, 1);

  request->mod_id = mod_id;
  request->file_id = file_id;
  request->nxm_key = g_strdup (key != NULL ? key : "");
  request->nxm_expires = expires;
  request->mods_dir = g_strdup (self->mods_dir);
  request->downloads_dir = g_strdup (downloads);
  request->game_path = self->game != NULL
                         ? g_strdup (self->game->game_path) : NULL;
  request->api_key = token == NULL && has_key
                       ? g_strdup (settings->api_key) : NULL;

  g_info ("nxm install request: auth=%s mods_dir=%s game=%s",
          request->api_key != NULL ? "api-key" : "oauth-token",
          request->mods_dir != NULL ? request->mods_dir : "(none)",
          request->game_path != NULL ? request->game_path : "(none)");

  StoreInstallResult *finished = run_store_install_dialog (self, request,
                                                           heading);

  if (finished != NULL && finished->needs_premium)
    {
      gchar *page = cn_nexus_file_page_url (mod_id, file_id);
      GError *launch_error = NULL;
      g_app_info_launch_default_for_uri (page, NULL, &launch_error);
      g_clear_error (&launch_error);

      gchar *detail = g_strdup_printf (
        "The nxm:// link was rejected or has expired.\n%s\n\nOpen the file "
        "page and press “Download with manager” again to generate a fresh "
        "nxm:// link:\n%s",
        finished->error != NULL ? finished->error
                                : "Nexus requires a fresh link.",
        page);
      show_message (self, GTK_MESSAGE_WARNING, "Nexus link expired", detail);
      g_free (detail);
      g_free (page);
    }
  else
    {
      show_install_result (self, finished);
    }

  store_install_result_free (finished);
  g_free (heading);
  g_free (downloads);
  cn_nexus_token_free (token);
  cn_settings_free (settings);
}

static void
on_store_uninstall_clicked (GtkButton *button, CnWindow *self)
{
  g_info ("UI action: uninstall store mod");
  StoreModRef *ref = g_object_get_data (G_OBJECT (button), "store-mod");

  if (ref == NULL)
    return;

  gchar *journal = (self->game != NULL && self->game->game_path != NULL)
                     ? cn_deploy_journal_path (self->game->game_path) : NULL;
  gboolean deployed = journal != NULL &&
                      g_file_test (journal, G_FILE_TEST_IS_REGULAR);
  g_free (journal);

  g_info ("Store uninstall request: mod=%" G_GINT64_FORMAT " name=%s "
          "deployed=%s", ref->mod_id,
          ref->name != NULL ? ref->name : "(unnamed)",
          deployed ? "yes" : "no");

  GtkWidget *dialog = gtk_message_dialog_new (
    GTK_WINDOW (self), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    GTK_MESSAGE_QUESTION, GTK_BUTTONS_CANCEL,
    "Remove %s from the mod library?", ref->name != NULL ? ref->name : "mod");
  gtk_message_dialog_format_secondary_text (
    GTK_MESSAGE_DIALOG (dialog),
    deployed
      ? "NCPD removes only folders whose meta.ini reports this Nexus "
        "mod id, and removes the game files recorded in the deployment journal "
        "for those folders. Unmanaged game files are never touched."
      : "NCPD removes only folders whose meta.ini reports this Nexus "
        "mod id. Nothing outside the mod library is touched.");
  gtk_dialog_add_button (GTK_DIALOG (dialog), "Remove", GTK_RESPONSE_ACCEPT);

  if (gtk_dialog_run (GTK_DIALOG (dialog)) != GTK_RESPONSE_ACCEPT)
    {
      g_info ("Store uninstall: cancelled by user");
      gtk_widget_destroy (dialog);
      return;
    }

  gtk_widget_destroy (dialog);

  GError *error = NULL;
  gboolean removed_deployed = FALSE;

  if (deployed && self->game != NULL && self->game->game_path != NULL &&
      self->mods_dir != NULL)
    {
      GPtrArray *mods = cn_mods_scan (self->mods_dir, NULL);

      for (guint i = 0; i < mods->len; i++)
        {
          CnMod *mod = g_ptr_array_index (mods, i);

          if (mod->mod_id != ref->mod_id)
            continue;

          if (!cn_deployment_remove_source (self->game->game_path, mod->path,
                                            &error))
            {
              g_warning ("Store uninstall: cannot remove deployed files for "
                         "%s: %s", mod->path,
                         error != NULL ? error->message : "unknown error");
              gchar *detail = g_strdup_printf (
                "The mod was not removed because its deployed game files "
                "could not be cleaned up:\n%s",
                error != NULL ? error->message : "Unknown error");
              show_message (self, GTK_MESSAGE_ERROR,
                            "Cannot remove deployed mod", detail);
              g_free (detail);
              g_clear_error (&error);
              cn_mods_free (mods);
              return;
            }

          removed_deployed = TRUE;
          g_info ("Store uninstall: removed journalled game files from %s",
                  mod->path);
        }

      cn_mods_free (mods);
    }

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
    "Removed %u folder%s for %s from the mod library.%s",
    removed, removed == 1 ? "" : "s", name,
    removed_deployed
      ? " The game files recorded in the deployment journal for this mod were "
        "removed too."
      : "");
  g_info ("Store uninstall: removed %u folder(s) for mod %" G_GINT64_FORMAT
          " deployed_cleanup=%s", removed, ref->mod_id,
          removed_deployed ? "yes" : "no");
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
    "user-agent", "ncpd/" CN_VERSION " (Linux; GTK3)",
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

  guint visible = 0;
  guint hidden = 0;

  if (self->store_mods != NULL)
    {
      for (guint i = 0; i < self->store_mods->len; i++)
        {
          CnStoreMod *mod = g_ptr_array_index (self->store_mods, i);

          if (self->store_hide_adult && mod->adult)
            {
              hidden++;
              continue;
            }

          gtk_flow_box_insert (GTK_FLOW_BOX (self->store_list),
                               build_store_card (self, mod), -1);
          visible++;
        }
    }

  if (visible == 0)
    {
      const gchar *title_text;
      const gchar *hint_text;

      if (self->store_mods != NULL && hidden > 0)
        {
          title_text = "Adult content hidden";
          hint_text = "Every mod on this page is hidden by the adult-content "
                      "filter. Turn off “Hide 18+” to show them.";
        }
      else if (self->store_loaded)
        {
          title_text = "No mods match these filters";
          hint_text = "Try a different search term, category or sort order.";
        }
      else
        {
          title_text = "Browse Nexus mods";
          hint_text = "Use search and filters to find Cyberpunk 2077 mods on "
                      "Nexus.";
        }

      GtkWidget *empty = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
      GtkWidget *icon = gtk_image_new_from_icon_name (
        "system-search-symbolic", GTK_ICON_SIZE_DIALOG);
      GtkWidget *title = gtk_label_new (title_text);
      GtkWidget *hint = make_dim_label (hint_text);
      gtk_widget_set_halign (empty, GTK_ALIGN_CENTER);
      gtk_widget_set_valign (empty, GTK_ALIGN_CENTER);
      gtk_widget_set_margin_top (empty, 36);
      gtk_label_set_justify (GTK_LABEL (hint), GTK_JUSTIFY_CENTER);
      gtk_label_set_line_wrap (GTK_LABEL (hint), TRUE);
      gtk_style_context_add_class (gtk_widget_get_style_context (title), "cn-stat-value");
      gtk_box_pack_start (GTK_BOX (empty), icon, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (empty), title, FALSE, FALSE, 0);
      gtk_box_pack_start (GTK_BOX (empty), hint, FALSE, FALSE, 0);
      gtk_container_add (GTK_CONTAINER (self->store_list), empty);
    }

  gtk_widget_show_all (self->store_list);
}

typedef struct
{
  gchar *query;
  gchar *sort;
  gchar *category;
  gboolean hide_adult;
  guint count;
  guint offset;
  gboolean append;
} StoreSearchRequest;

typedef struct
{
  GPtrArray *mods;
  gchar *error;
  guint total_count;
  gboolean append;
} StoreSearchResult;

static void
store_search_request_free (StoreSearchRequest *request)
{
  if (request == NULL)
    return;

  g_free (request->query);
  g_free (request->sort);
  g_free (request->category);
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

static void clear_list_box (GtkWidget *list);
static void update_store_pager (CnWindow *self);
static void start_store_search (CnWindow *self,
                                const gchar *query,
                                const gchar *sort,
                                guint page,
                                gboolean reset_page);

static guint
store_visible_count (CnWindow *self)
{
  if (self->store_mods == NULL)
    return 0;

  guint count = 0;

  for (guint i = 0; i < self->store_mods->len; i++)
    {
      CnStoreMod *mod = g_ptr_array_index (self->store_mods, i);

      if (!(self->store_hide_adult && mod->adult))
        count++;
    }

  return count;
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

  result->mods = cn_store_search (request->query, request->sort,
                                  request->category, request->hide_adult,
                                  request->count, request->offset,
                                  &result->total_count, &error);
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
      update_store_pager (self);
      g_clear_error (&error);

      if (self->store_pending)
        {
          self->store_pending = FALSE;
          start_store_search (self,
                              gtk_entry_get_text (GTK_ENTRY (self->store_search)),
                              gtk_combo_box_get_active_id (
                                GTK_COMBO_BOX (self->store_sort)),
                              0, TRUE);
        }

      return;
    }

  if (finished->error != NULL)
    {
      g_warning ("Nexus store search failed: %s", finished->error);
      gtk_label_set_text (GTK_LABEL (self->store_status), finished->error);
      update_store_pager (self);

      if (self->store_pending)
        {
          self->store_pending = FALSE;
          start_store_search (self,
                              gtk_entry_get_text (GTK_ENTRY (self->store_search)),
                              gtk_combo_box_get_active_id (
                                GTK_COMBO_BOX (self->store_sort)),
                              0, TRUE);
        }

      return;
    }

  g_clear_pointer (&self->store_mods, cn_store_mods_free);
  self->store_mods = finished->mods;
  finished->mods = NULL;

  guint count = self->store_mods != NULL ? self->store_mods->len : 0;
  guint visible = store_visible_count (self);
  guint page_size = self->store_page_size > 0
                      ? self->store_page_size
                      : CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE;

  self->store_total_count = finished->total_count;
  self->store_total_pages = self->store_total_count > 0
                              ? (self->store_total_count + page_size - 1) /
                                page_size
                              : 0;

  /* If the API omitted totalCount, fall back to the old has-next heuristic. */
  if (self->store_total_pages == 0 && count > 0)
    self->store_total_pages = self->store_page + 1;

  self->store_loaded = TRUE;
  populate_store (self);

  GString *status = g_string_new (NULL);

  g_string_append_printf (status, "Page %u", self->store_page + 1);

  if (self->store_total_pages > 0)
    g_string_append_printf (status, " of %u", self->store_total_pages);

  g_string_append_printf (status, " · %u mod%s shown", visible,
                          visible == 1 ? "" : "s");

  if (self->store_total_count > 0)
    g_string_append_printf (status, " · %u matching total",
                            self->store_total_count);
  else if (self->store_query != NULL && *self->store_query != '\0')
    g_string_append (status, " · matching search");
  else
    g_string_append (status, " · from Nexus");

  gtk_label_set_text (GTK_LABEL (self->store_status), status->str);
  g_string_free (status, TRUE);

  g_info ("Nexus store page %u loaded (%u returned, %u visible, total %u, "
          "pages %u)", self->store_page + 1, count, visible,
          self->store_total_count, self->store_total_pages);
  update_store_pager (self);

  if (self->store_pending)
    {
      self->store_pending = FALSE;
      start_store_search (self,
                          gtk_entry_get_text (GTK_ENTRY (self->store_search)),
                          gtk_combo_box_get_active_id (
                            GTK_COMBO_BOX (self->store_sort)),
                          0, TRUE);
    }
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

static const gchar *
current_store_category (CnWindow *self)
{
  if (self->store_category == NULL)
    return NULL;

  const gchar *id = gtk_combo_box_get_active_id (
    GTK_COMBO_BOX (self->store_category));

  return (id != NULL && *id != '\0') ? id : NULL;
}

static void
persist_hide_adult_preference (gboolean hide)
{
  CnSettings *settings = cn_settings_load ();

  if (settings == NULL)
    return;

  if (settings->hide_adult != hide)
    {
      settings->hide_adult = hide;
      GError *error = NULL;

      if (cn_settings_save (settings, &error))
        g_info ("Store preference saved: hide_adult=%s",
                hide ? "true" : "false");
      else
        {
          g_warning ("Cannot save hide_adult preference: %s",
                     error != NULL ? error->message : "unknown error");
          g_clear_error (&error);
        }
    }

  cn_settings_free (settings);
}

static void
update_store_pager (CnWindow *self)
{
  guint page = MAX (1u, self->store_page + 1);
  gchar *text;

  if (self->store_total_pages > 0)
    text = g_strdup_printf ("Page %u of %u", page,
                            MAX (page, self->store_total_pages));
  else
    text = g_strdup_printf ("Page %u", page);

  if (self->store_page_label != NULL)
    gtk_label_set_text (GTK_LABEL (self->store_page_label), text);
  g_free (text);

  if (self->store_prev != NULL)
    gtk_widget_set_sensitive (self->store_prev,
                              !self->store_loading && self->store_page > 0);

  gboolean has_next = FALSE;

  if (!self->store_loading)
    {
      if (self->store_total_pages > 0)
        has_next = self->store_page + 1 < self->store_total_pages;
      else if (self->store_mods != NULL)
        {
          guint page_size = self->store_page_size > 0
                              ? self->store_page_size
                              : CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE;
          has_next = self->store_mods->len == page_size;
        }
    }

  if (self->store_next != NULL)
    gtk_widget_set_sensitive (self->store_next, has_next);
}

static void
start_store_search (CnWindow *self,
                    const gchar *query,
                    const gchar *sort,
                    guint page,
                    gboolean reset_page)
{
  if (self->store_search == NULL)
    return;

  if (self->store_loading)
    {
      self->store_pending = TRUE;
      g_info ("Nexus store: queued search request while a page is loading");
      return;
    }

  if (!store_is_signed_in (self))
    {
      refresh_store_access (self);
      return;
    }

  if (reset_page)
    page = 0;

  guint page_size = self->store_page_size > 0
                      ? self->store_page_size
                      : CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE;
  const gchar *category = current_store_category (self);
  gboolean hide_adult = self->store_hide_adult;

  /* Unload the previous page before loading the next one. */
  if (self->store_mods != NULL)
    g_info ("Nexus store: unloading page %u (%u mods)",
            self->store_page + 1, self->store_mods->len);

  self->store_loading = TRUE;
  self->store_page = page;
  self->store_total_pages = 0;
  self->store_total_count = 0;
  self->store_loaded = FALSE;

  g_free (self->store_query);
  self->store_query = g_strdup (query != NULL ? query : "");
  g_free (self->store_sort_key);
  self->store_sort_key = g_strdup (sort != NULL ? sort : "downloads");
  g_free (self->store_category_key);
  self->store_category_key = g_strdup (category != NULL ? category : "");

  g_info ("Nexus store: loading page %u (query=\"%s\", sort=%s, category=%s, "
          "hide_adult=%s, page_size=%u, offset=%u)",
          page + 1, self->store_query, self->store_sort_key,
          category != NULL ? category : "(all)",
          hide_adult ? "yes" : "no", page_size, page * page_size);

  g_clear_pointer (&self->store_mods, cn_store_mods_free);
  clear_list_box (self->store_list);
  gtk_label_set_text (GTK_LABEL (self->store_status), "Loading page…");
  update_store_pager (self);

  if (self->store_spinner != NULL)
    gtk_spinner_start (GTK_SPINNER (self->store_spinner));

  StoreSearchRequest *request = g_new0 (StoreSearchRequest, 1);
  request->query = g_strdup (self->store_query);
  request->sort = g_strdup (self->store_sort_key);
  request->category = g_strdup (category != NULL ? category : "");
  request->hide_adult = hide_adult;
  request->count = page_size;
  request->offset = page * page_size;
  request->append = FALSE;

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
  g_info ("UI action: store search clicked");
  start_store_search (self,
                      gtk_entry_get_text (GTK_ENTRY (self->store_search)),
                      gtk_combo_box_get_active_id (GTK_COMBO_BOX (self->store_sort)),
                      0, TRUE);
}

static void
on_store_search_activated (GtkEntry *entry, CnWindow *self)
{
  (void) entry;
  g_info ("UI action: store search activated");
  start_store_search (self,
                      gtk_entry_get_text (GTK_ENTRY (self->store_search)),
                      gtk_combo_box_get_active_id (GTK_COMBO_BOX (self->store_sort)),
                      0, TRUE);
}

static void
on_store_sort_changed (GtkComboBox *combo, CnWindow *self)
{
  if (self->store_search == NULL)
    return;

  const gchar *sort = gtk_combo_box_get_active_id (combo);
  g_info ("UI action: store sort changed to %s",
          sort != NULL ? sort : "downloads");
  start_store_search (self,
                      gtk_entry_get_text (GTK_ENTRY (self->store_search)),
                      sort, 0, TRUE);
}

static void
on_store_category_changed (GtkComboBox *combo, CnWindow *self)
{
  if (self->updating_store_filters || self->store_search == NULL)
    return;

  const gchar *category = gtk_combo_box_get_active_id (combo);
  g_info ("UI action: store category changed to %s",
          category != NULL && *category != '\0' ? category : "all");
  start_store_search (self,
                      gtk_entry_get_text (GTK_ENTRY (self->store_search)),
                      gtk_combo_box_get_active_id (GTK_COMBO_BOX (self->store_sort)),
                      0, TRUE);
}

static void
on_store_hide_adult_toggled (GtkToggleButton *toggle, CnWindow *self)
{
  if (self->updating_store_filters)
    return;

  gboolean active = gtk_toggle_button_get_active (toggle);
  self->store_hide_adult = active;

  if (self->check_hide_adult != NULL)
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (self->check_hide_adult),
                                  active);

  g_info ("UI action: hide adult content %s",
          active ? "enabled" : "disabled");
  persist_hide_adult_preference (active);

  if (self->store_search != NULL)
    start_store_search (self,
                        gtk_entry_get_text (GTK_ENTRY (self->store_search)),
                        gtk_combo_box_get_active_id (GTK_COMBO_BOX (self->store_sort)),
                        0, TRUE);
}

static void
on_store_prev_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  if (self->store_page == 0)
    return;

  g_info ("UI action: store previous page (to page %u)",
          self->store_page);
  start_store_search (self, self->store_query, self->store_sort_key,
                      self->store_page - 1, FALSE);
}

static void
on_store_next_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;

  if (self->store_total_pages > 0 &&
      self->store_page + 1 >= self->store_total_pages)
    {
      g_info ("UI action: store next page ignored (already on last page)");
      return;
    }

  g_info ("UI action: store next page (to page %u)", self->store_page + 2);
  start_store_search (self, self->store_query, self->store_sort_key,
                      self->store_page + 1, FALSE);
}

static void
open_settings_page (CnWindow *self)
{
  g_info ("UI action: open settings");
  gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "settings");
}

static void
on_store_open_settings (GtkButton *button, CnWindow *self)
{
  (void) button;
  g_info ("UI action: open settings from store gate");
  open_settings_page (self);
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

  gtk_box_pack_start (GTK_BOX (title_row),
                      make_title ("NEXUS STORE"), FALSE, FALSE, 0);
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

  self->store_category = gtk_combo_box_text_new ();
  gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (self->store_category),
                             "", "All categories");
  static const gchar *const categories[] = {
    "Adverts", "Animations", "Appearance Change Unlocker Preset",
    "Armour and Clothing", "Audio", "Gameplay", "Locations",
    "Miscellaneous", "User Interface", "Utilities", "Vehicles",
    "Visuals and Graphics", "Weapons", NULL
  };

  for (guint i = 0; categories[i] != NULL; i++)
    gtk_combo_box_text_append (GTK_COMBO_BOX_TEXT (self->store_category),
                               categories[i], categories[i]);

  gtk_combo_box_set_active (GTK_COMBO_BOX (self->store_category), 0);
  g_signal_connect (self->store_category, "changed",
                    G_CALLBACK (on_store_category_changed), self);

  GtkWidget *search = gtk_button_new_with_label ("Search");
  gtk_style_context_add_class (gtk_widget_get_style_context (search),
                               "suggested-action");
  g_signal_connect (search, "clicked", G_CALLBACK (on_store_search_clicked),
                    self);

  gtk_box_pack_start (GTK_BOX (toolbar), self->store_search, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (toolbar), self->store_sort, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (toolbar), self->store_category, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (toolbar), search, FALSE, FALSE, 0);

  GtkWidget *filter_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
  self->store_hide_adult_check = gtk_check_button_new_with_label (
    "Hide 18+ content");
  gtk_toggle_button_set_active (
    GTK_TOGGLE_BUTTON (self->store_hide_adult_check),
    self->store_hide_adult);
  g_signal_connect (self->store_hide_adult_check, "toggled",
                    G_CALLBACK (on_store_hide_adult_toggled), self);
  gtk_box_pack_start (GTK_BOX (filter_row), self->store_hide_adult_check,
                      FALSE, FALSE, 0);
  gtk_box_pack_start (
    GTK_BOX (filter_row),
    make_dim_label ("Filters are sent to the Nexus catalogue; each page "
                    "replaces the previous one."),
    TRUE, TRUE, 0);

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

  GtkWidget *pager = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_set_halign (pager, GTK_ALIGN_CENTER);
  self->store_prev = gtk_button_new_with_label ("Previous");
  self->store_page_label = gtk_label_new ("Page 1");
  self->store_next = gtk_button_new_with_label ("Next");
  gtk_widget_set_sensitive (self->store_prev, FALSE);
  gtk_widget_set_sensitive (self->store_next, FALSE);
  g_signal_connect (self->store_prev, "clicked", G_CALLBACK (on_store_prev_clicked), self);
  g_signal_connect (self->store_next, "clicked", G_CALLBACK (on_store_next_clicked), self);
  gtk_box_pack_start (GTK_BOX (pager), self->store_prev, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (pager), self->store_page_label, FALSE, FALSE, 10);
  gtk_box_pack_start (GTK_BOX (pager), self->store_next, FALSE, FALSE, 0);

  GtkWidget *store_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
  gtk_box_pack_start (GTK_BOX (store_box), toolbar, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (store_box), filter_row, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (store_box), status_row, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (store_box), scroll, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (store_box), pager, FALSE, FALSE, 0);

  self->store_gate_stack = gtk_stack_new ();
  gtk_stack_add_named (GTK_STACK (self->store_gate_stack),
                       build_store_signed_out (self), "signed-out");
  gtk_stack_add_named (GTK_STACK (self->store_gate_stack), store_box, "store");
  gtk_stack_set_visible_child_name (GTK_STACK (self->store_gate_stack),
                                    "signed-out");

  gtk_box_pack_start (GTK_BOX (outer), title_row, FALSE, FALSE, 0);
  gtk_box_pack_start (
    GTK_BOX (outer),
    make_subtitle ("Browse the Nexus catalogue page by page without leaving "
                   "NCPD. Premium accounts install the main file in "
                   "one click; free accounts use Nexus's browser nxm:// "
                   "handoff, and NCPD downloads and imports the archive "
                   "into Cyberpunk through a safe deployment journal. Mods "
                   "outside the curated pack are unsupported custom mods."),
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

  g_info ("UI action: activate profile %s", id);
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

  g_info ("UI action: open provider page %s", url);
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

  g_info ("UI action: copy provider connect link %s", uri);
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

  g_info ("UI action: connect provider with server %s", server);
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

  gtk_box_pack_start (GTK_BOX (box),
                      make_title ("PLAYSTYLE PROFILES"), FALSE, FALSE, 0);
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
                                     "game's Proton prefix. NCPD never "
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

  self->btn_bar_install = gtk_info_bar_add_button (
    GTK_INFO_BAR (bar), "Download & install", GTK_RESPONSE_APPLY);
  gtk_widget_set_no_show_all (self->btn_bar_install, TRUE);
  gtk_widget_set_visible (self->btn_bar_install, FALSE);
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->btn_bar_install), "suggested-action");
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
    "Check the GitHub release channel for a newer NCPD build.");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_app_update), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_app_update), TRUE);
  gtk_label_set_selectable (GTK_LABEL (self->lbl_app_update), TRUE);

  self->app_update_progress_bar = gtk_progress_bar_new ();
  gtk_widget_set_no_show_all (self->app_update_progress_bar, TRUE);
  gtk_widget_set_visible (self->app_update_progress_bar, FALSE);
  self->lbl_app_update_progress = gtk_label_new (NULL);
  gtk_label_set_xalign (GTK_LABEL (self->lbl_app_update_progress), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_app_update_progress), TRUE);
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->lbl_app_update_progress),
    "dim-label");
  gtk_widget_set_no_show_all (self->lbl_app_update_progress, TRUE);
  gtk_widget_set_visible (self->lbl_app_update_progress, FALSE);

  GtkWidget *app_actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  self->btn_check_app = gtk_button_new_with_label ("Check app update");
  self->btn_install_app = gtk_button_new_with_label (
    "Download & install update");
  self->btn_restart_app = gtk_button_new_with_label ("Restart NCPD");
  self->btn_open_release = gtk_button_new_with_label ("Open release page");
  self->btn_open_log = gtk_button_new_with_label ("Open log file");
  gtk_widget_set_sensitive (self->btn_install_app, FALSE);
  gtk_widget_set_no_show_all (self->btn_install_app, TRUE);
  gtk_widget_set_visible (self->btn_install_app, FALSE);
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->btn_install_app),
    "suggested-action");
  gtk_widget_set_sensitive (self->btn_restart_app, FALSE);
  gtk_widget_set_no_show_all (self->btn_restart_app, TRUE);
  gtk_widget_set_visible (self->btn_restart_app, FALSE);
  gtk_widget_set_sensitive (self->btn_open_release, FALSE);
  g_signal_connect (self->btn_check_app, "clicked",
                    G_CALLBACK (on_check_app_clicked), self);
  g_signal_connect (self->btn_install_app, "clicked",
                    G_CALLBACK (on_install_app_clicked), self);
  g_signal_connect (self->btn_restart_app, "clicked",
                    G_CALLBACK (on_restart_app_clicked), self);
  g_signal_connect (self->btn_open_release, "clicked",
                    G_CALLBACK (on_open_release_clicked), self);
  g_signal_connect (self->btn_open_log, "clicked",
                    G_CALLBACK (on_open_log_clicked), self);
  gtk_box_pack_start (GTK_BOX (app_actions), self->btn_check_app, FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (app_actions), self->btn_install_app, FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (app_actions), self->btn_restart_app, FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (app_actions), self->btn_open_release, FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (app_actions), self->btn_open_log, FALSE,
                      FALSE, 0);

  gtk_box_pack_start (GTK_BOX (app_card),
                      make_section_label ("NCPD APPLICATION"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (app_card), self->lbl_app_update, FALSE, FALSE,
                      0);
  gtk_box_pack_start (GTK_BOX (app_card), self->app_update_progress_bar,
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (app_card), self->lbl_app_update_progress,
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (app_card), app_actions, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (box),
                      make_title ("COMPATIBILITY SCAN"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Compares the installed Steam build with "
                                     "the current public build, checks the "
                                     "curated pack and pinned Nexus files, and "
                                     "looks for a newer NCPD release on "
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
    "Nexus archives are downloaded and installed directly from the Store, "
    "Mods page or an nxm:// link; finished archives stay in this folder.");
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

  gtk_box_pack_start (GTK_BOX (box), make_title ("DOWNLOAD QUEUE"), FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Premium accounts install in one click "
                                     "from the Store. Free accounts use "
                                     "Nexus's browser nxm:// handoff: the "
                                     "link opens NCPD, which downloads "
                                     "the archive, installs it in the library "
                                     "and imports it into Cyberpunk through "
                                     "the safe deployment journal. Archives "
                                     "are kept in the downloads folder."),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), self->downloads_stack, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (box), self->lbl_download_dir, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), actions, FALSE, FALSE, 0);

  return box;
}

/* ------------------------------------------------------------------------- */
/* Account                                                                   */
/* ------------------------------------------------------------------------- */

static gchar *
entry_text (GtkWidget *entry)
{
  if (entry == NULL)
    return g_strdup ("");

  return g_strstrip (g_strdup (gtk_entry_get_text (GTK_ENTRY (entry))));
}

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
  gtk_entry_set_text (GTK_ENTRY (self->entry_mods_dir),
                      settings->mods_dir != NULL ? settings->mods_dir : "");
  gtk_entry_set_text (GTK_ENTRY (self->entry_downloads_dir),
                      settings->downloads_dir != NULL
                        ? settings->downloads_dir : "");
  gtk_entry_set_text (GTK_ENTRY (self->entry_amethyst_dir),
                      settings->amethyst_dir != NULL
                        ? settings->amethyst_dir : "");
  gtk_spin_button_set_value (
    GTK_SPIN_BUTTON (self->spin_store_page_size),
    (gdouble) settings->store_page_size);
  gtk_toggle_button_set_active (
    GTK_TOGGLE_BUTTON (self->check_hide_adult), settings->hide_adult);
  gtk_toggle_button_set_active (
    GTK_TOGGLE_BUTTON (self->check_auto_update),
    settings->auto_update_check);
}

static CnSettings *
entries_to_settings (CnWindow *self)
{
  CnSettings *settings = g_new0 (CnSettings, 1);

  settings->client_id = entry_text (self->entry_client_id);
  settings->api_key = entry_text (self->entry_api_key);
  settings->pack_source_url = entry_text (self->entry_pack_url);

  gchar *repo = entry_text (self->entry_github_repo);
  settings->github_repo = *repo != '\0' ? g_strdup (repo)
                                        : g_strdup (CN_GITHUB_REPO);
  g_free (repo);

  if (settings->pack_source_url == NULL || *settings->pack_source_url == '\0')
    {
      g_free (settings->pack_source_url);
      settings->pack_source_url = g_strdup_printf (
        "https://github.com/%s/releases/latest/download/pack.json",
        settings->github_repo);
    }

  settings->mods_dir = entry_text (self->entry_mods_dir);
  settings->downloads_dir = entry_text (self->entry_downloads_dir);
  settings->amethyst_dir = entry_text (self->entry_amethyst_dir);
  settings->store_page_size = (guint) gtk_spin_button_get_value_as_int (
    GTK_SPIN_BUTTON (self->spin_store_page_size));
  settings->hide_adult = gtk_toggle_button_get_active (
    GTK_TOGGLE_BUTTON (self->check_hide_adult));
  settings->auto_update_check = gtk_toggle_button_get_active (
    GTK_TOGGLE_BUTTON (self->check_auto_update));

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
apply_settings_to_window (CnWindow *self)
{
  CnSettings *settings = cn_settings_load ();

  if (settings == NULL)
    return;

  guint page_size = settings->store_page_size;
  if (page_size < CN_SETTINGS_MIN_STORE_PAGE_SIZE ||
      page_size > CN_SETTINGS_MAX_STORE_PAGE_SIZE)
    page_size = CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE;

  gboolean store_changed = page_size != self->store_page_size ||
                           settings->hide_adult != self->store_hide_adult;
  gboolean auto_update = settings->auto_update_check;

  self->store_page_size = page_size;
  self->store_hide_adult = settings->hide_adult;
  self->updating_store_filters = TRUE;

  if (self->store_hide_adult_check != NULL)
    gtk_toggle_button_set_active (
      GTK_TOGGLE_BUTTON (self->store_hide_adult_check), self->store_hide_adult);

  if (self->check_hide_adult != NULL)
    gtk_toggle_button_set_active (
      GTK_TOGGLE_BUTTON (self->check_hide_adult), self->store_hide_adult);

  self->updating_store_filters = FALSE;

  if (!auto_update && self->app_check_timeout != 0)
    {
      g_source_remove (self->app_check_timeout);
      self->app_check_timeout = 0;
    }
  else if (auto_update && !self->app_auto_checked &&
           !self->app_check_running && self->app_check_timeout == 0 &&
           cn_env_override ("NO_UPDATE_CHECK") == NULL)
    {
      self->app_check_timeout = g_timeout_add_seconds (2, auto_app_check, self);
    }

  g_info ("Settings applied: mods_dir=%s downloads_dir=%s amethyst_dir=%s "
          "page_size=%u hide_adult=%s auto_update=%s",
          settings->mods_dir != NULL && *settings->mods_dir != '\0'
            ? settings->mods_dir : "(default)",
          settings->downloads_dir != NULL && *settings->downloads_dir != '\0'
            ? settings->downloads_dir : "(default)",
          settings->amethyst_dir != NULL && *settings->amethyst_dir != '\0'
            ? settings->amethyst_dir : "(auto)",
          page_size, settings->hide_adult ? "true" : "false",
          auto_update ? "true" : "false");

  cn_settings_free (settings);

  refresh_data (self);

  if (store_changed && self->store_loaded && !self->store_loading &&
      self->store_search != NULL)
    start_store_search (self,
                        gtk_entry_get_text (GTK_ENTRY (self->store_search)),
                        gtk_combo_box_get_active_id (
                          GTK_COMBO_BOX (self->store_sort)),
                        0, TRUE);
}

static void
on_save_settings_clicked (GtkButton *button, CnWindow *self)
{
  g_info ("UI action: save settings");
  (void) button;

  CnSettings *settings = entries_to_settings (self);
  GError *error = NULL;

  if (cn_settings_save (settings, &error))
    {
      show_message (self, GTK_MESSAGE_INFO, "Settings saved",
                    "Settings were written to "
                    "~/.config/ncpd/settings.ini and applied.");
      cn_window_refresh_account (GTK_WIDGET (self));
      apply_settings_to_window (self);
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
  g_info ("UI action: sign in with Nexus");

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
                    "link. NCPD picks it up and finishes sign-in.");
    }

  g_free (url);
}

static void
on_signout_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;
  g_info ("UI action: sign out of Nexus");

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

  /* --- libraries and downloads ----------------------------------------- */
  GtkWidget *library_card = make_card ();
  GtkWidget *library_grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (library_grid), 8);
  gtk_grid_set_column_spacing (GTK_GRID (library_grid), 16);

  gtk_box_pack_start (GTK_BOX (library_card),
                      make_section_label ("LIBRARIES & DOWNLOADS"), FALSE,
                      FALSE, 0);

  const struct
  {
    const gchar *label;
    const gchar *placeholder;
    GtkWidget **entry;
  } path_fields[] = {
    { "Mod library folder", "Leave blank for the Steam/XGD default",
      &self->entry_mods_dir },
    { "Downloads folder", "Leave blank for ~/.local/share/ncpd/downloads",
      &self->entry_downloads_dir },
    { "Amethyst folder", "Leave blank to auto-detect Amethyst",
      &self->entry_amethyst_dir },
  };

  for (guint i = 0; i < G_N_ELEMENTS (path_fields); i++)
    {
      GtkWidget *label = gtk_label_new (path_fields[i].label);
      gtk_widget_set_halign (label, GTK_ALIGN_START);
      gtk_style_context_add_class (gtk_widget_get_style_context (label),
                                   "dim-label");

      GtkWidget *entry = gtk_entry_new ();
      gtk_entry_set_placeholder_text (GTK_ENTRY (entry),
                                      path_fields[i].placeholder);
      gtk_widget_set_hexpand (entry, TRUE);
      gtk_widget_set_size_request (entry, 360, -1);
      *path_fields[i].entry = entry;

      gtk_grid_attach (GTK_GRID (library_grid), label, 0, i, 1, 1);
      gtk_grid_attach (GTK_GRID (library_grid), entry, 1, i, 1, 1);
    }

  GtkWidget *library_hint = make_dim_label (
    "Supports ~ for your home folder. The Amethyst override may point to its "
    "per-game staging folder, staging root, or config directory. "
    "NCPD_MODS_DIR still takes precedence over the library override.");
  gtk_label_set_line_wrap (GTK_LABEL (library_hint), TRUE);
  gtk_box_pack_start (GTK_BOX (library_card), library_grid, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (library_card), library_hint, FALSE, FALSE, 0);

  /* --- store and behaviour --------------------------------------------- */
  GtkWidget *behaviour_card = make_card ();
  GtkWidget *behaviour_grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (behaviour_grid), 10);
  gtk_grid_set_column_spacing (GTK_GRID (behaviour_grid), 16);

  gtk_box_pack_start (GTK_BOX (behaviour_card),
                      make_section_label ("STORE & BEHAVIOUR"), FALSE, FALSE,
                      0);

  GtkWidget *page_label = gtk_label_new ("Mods per store page");
  gtk_widget_set_halign (page_label, GTK_ALIGN_START);
  gtk_style_context_add_class (gtk_widget_get_style_context (page_label),
                               "dim-label");
  self->spin_store_page_size = gtk_spin_button_new_with_range (
    CN_SETTINGS_MIN_STORE_PAGE_SIZE, CN_SETTINGS_MAX_STORE_PAGE_SIZE, 1);
  gtk_spin_button_set_value (GTK_SPIN_BUTTON (self->spin_store_page_size),
                             CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE);
  gtk_widget_set_tooltip_text (
    self->spin_store_page_size,
    "Number of store cards loaded per page (6–60). The previous page is "
    "unloaded before the next one is fetched.");
  gtk_grid_attach (GTK_GRID (behaviour_grid), page_label, 0, 0, 1, 1);
  gtk_grid_attach (GTK_GRID (behaviour_grid), self->spin_store_page_size, 1,
                   0, 1, 1);

  self->check_hide_adult = gtk_check_button_new_with_label (
    "Hide 18+ content in the Nexus store");
  self->check_auto_update = gtk_check_button_new_with_label (
    "Check GitHub releases automatically on launch");
  gtk_grid_attach (GTK_GRID (behaviour_grid), self->check_hide_adult, 0, 1,
                   2, 1);
  gtk_grid_attach (GTK_GRID (behaviour_grid), self->check_auto_update, 0, 2,
                   2, 1);
  gtk_box_pack_start (GTK_BOX (behaviour_card), behaviour_grid, FALSE, FALSE,
                      0);

  /* --- paths info ------------------------------------------------------- */
  GtkWidget *path_card = make_card ();

  GtkWidget *grid = gtk_grid_new ();
  gtk_grid_set_row_spacing (GTK_GRID (grid), 10);
  gtk_grid_set_column_spacing (GTK_GRID (grid), 20);

  gchar *config_dir = g_build_filename (g_get_user_config_dir (), "ncpd",
                                        NULL);
  gchar *data_dir = g_build_filename (g_get_user_data_dir (), "ncpd",
                                      NULL);
  gchar *selection_path = cn_selection_default_path ();
  gchar *overlay_path = g_build_filename (data_dir, "local-pack.json", NULL);

  grid_add_pair (GTK_GRID (grid), 0, "Config directory", config_dir);
  grid_add_pair (GTK_GRID (grid), 1, "Data directory", data_dir);
  grid_add_pair (GTK_GRID (grid), 2, "Selection file", selection_path);
  grid_add_pair (GTK_GRID (grid), 3, "Local overlay", overlay_path);
  grid_add_pair (GTK_GRID (grid), 4, "Log file",
                 cn_log_path () != NULL ? cn_log_path () : "(not initialised)");
  grid_add_pair (GTK_GRID (grid), 5, "Theme", "NCPD Tactical (built in)");
  grid_add_pair (GTK_GRID (grid), 6, "Env overrides",
                 "NCPD_MODS_DIR, NCPD_LOCAL_PREFIXES, NCPD_LOG_FILE, "
                 "NCPD_PACK_FILE, NCPD_SETTINGS_FILE, NCPD_STYLE_FILE, "
                 "NCPD_ICON_FILE");

  g_free (config_dir);
  g_free (data_dir);
  g_free (selection_path);
  g_free (overlay_path);

  gtk_box_pack_start (GTK_BOX (path_card), make_section_label ("PATHS"),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (path_card), grid, FALSE, FALSE, 0);

  GtkWidget *save_row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *save = gtk_button_new_with_label ("Save settings");
  gtk_style_context_add_class (gtk_widget_get_style_context (save),
                               "suggested-action");
  g_signal_connect (save, "clicked", G_CALLBACK (on_save_settings_clicked),
                    self);
  GtkWidget *open_log = gtk_button_new_with_label ("Open log file");
  g_signal_connect (open_log, "clicked", G_CALLBACK (on_open_log_clicked), self);
  gtk_box_pack_start (GTK_BOX (save_row), save, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (save_row), open_log, FALSE, FALSE, 0);

  CnSettings *settings = cn_settings_load ();
  settings_to_entries (self, settings);
  cn_settings_free (settings);

  gtk_box_pack_start (GTK_BOX (box),
                      make_title ("SYSTEM SETTINGS"), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Nexus account, curated pack source, "
                                     "GitHub update channel, library paths, "
                                     "store filters and application behaviour. "
                                     "Tokens are stored in the system keyring "
                                     "when available, with a "
                                     "permission-restricted file fallback."),
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), account_card, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), library_card, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), behaviour_card, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), path_card, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), save_row, FALSE, FALSE, 0);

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
  gboolean imported = FALSE;

  if (self->selection == NULL)
    self->selection = cn_selection_load (path);

  if (self->selection == NULL)
    {
      gchar *legacy = cn_selection_legacy_path ();

      if (g_file_test (legacy, G_FILE_TEST_IS_REGULAR))
        {
          self->selection = cn_selection_load (legacy);

          if (self->selection != NULL)
            {
              imported = TRUE;
              g_info ("Imported legacy selection from %s", legacy);
            }
        }

      g_free (legacy);
    }

  if (self->selection == NULL && self->pack != NULL)
    {
      self->selection = cn_selection_for_playstyle (self->pack, "enhanced");
      save_selection (self);
    }
  else if (self->selection != NULL && self->pack != NULL &&
           find_playstyle (self->pack, self->selection->playstyle_id) == NULL)
    {
      g_clear_pointer (&self->selection, cn_selection_free);
      self->selection = cn_selection_for_playstyle (self->pack, "enhanced");
      save_selection (self);
    }
  else if (imported && self->selection != NULL && self->pack != NULL)
    {
      save_selection (self);
    }

  g_free (path);
}

static void
refresh_data (CnWindow *self)
{
  g_info ("UI action: refresh/rescan");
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

  CnSettings *mod_settings = cn_settings_load ();
  const gchar *mods_env = cn_env_override ("MODS_DIR");
  gchar *mods_override = mod_settings != NULL
                           ? expand_user_path (mod_settings->mods_dir) : NULL;
  gchar *amethyst_override = mod_settings != NULL
                               ? expand_user_path (mod_settings->amethyst_dir)
                               : NULL;

  g_free (self->mods_dir);

  if (mods_env != NULL && *mods_env != '\0')
    {
      self->mods_dir = g_strdup (mods_env);
      g_info ("Mods directory from NCPD_MODS_DIR/CYBER_NEXUS_MODS_DIR: %s",
              mods_env);
    }
  else if (mods_override != NULL)
    {
      g_mkdir_with_parents (mods_override, 0755);
      self->mods_dir = g_strdup (mods_override);
      g_info ("Mods directory override from settings: %s", mods_override);
    }
  else
    {
      self->mods_dir = cn_mods_default_dir (
        self->game != NULL ? self->game->library_path : NULL,
        self->game != NULL ? self->game->game_path : NULL);
    }

  if (amethyst_override != NULL)
    g_info ("Amethyst directory override from settings: %s",
            amethyst_override);
  else
    g_info ("Amethyst directory: auto-detect");

  g_free (mods_override);
  cn_settings_free (mod_settings);

  if (self->mods != NULL)
    {
      cn_mods_free (self->mods);
      self->mods = NULL;
    }

  const gchar *prefixes = cn_env_override ("LOCAL_PREFIXES");
  if (prefixes == NULL)
    prefixes = "Sky0_";

  self->mods = cn_mods_scan_sources (self->mods_dir,
                                      self->game != NULL ? self->game->library_path : NULL,
                                      self->game != NULL ? self->game->game_path : NULL,
                                      amethyst_override,
                                      prefixes);
  g_free (amethyst_override);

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
                              : (mod->source != NULL && *mod->source != '\0'
                                   ? mod->source
                                   : (mod->mod_id > 0 ? "Nexus" : "Local"));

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
  if (self->btn_deploy_launch != NULL)
    gtk_widget_set_sensitive (self->btn_deploy_launch,
                              can_act && self->pack != NULL);

  update_play_state (self);
  populate_store (self);

  self->scan_time = g_get_real_time ();
  refresh_registry_view (self);
  load_log_tail (self);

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
  g_clear_pointer (&self->app_release, cn_app_release_free);
  g_clear_pointer (&self->mods_dir, g_free);
  g_clear_pointer (&self->registry_packages, g_ptr_array_unref);
  g_clear_pointer (&self->registry_filter, g_free);
  g_clear_pointer (&self->registry_selected_key, g_free);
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

/* ------------------------------------------------------------------------- */
/* Package registry and case file                                            */
/* ------------------------------------------------------------------------- */

static void
conflict_note_free (ConflictNote *note)
{
  if (note == NULL)
    return;

  g_free (note->target);
  g_free (note->other_name);
  g_free (note->other_version);
  g_free (note);
}

static void
registry_package_free (RegistryPackage *package)
{
  if (package == NULL)
    return;

  g_free (package->key);
  g_free (package->name);
  g_free (package->author);
  g_free (package->version);
  g_free (package->classification);
  g_free (package->filter_id);
  g_free (package->package_id);

  if (package->conflict_notes != NULL)
    g_ptr_array_unref (package->conflict_notes);

  g_free (package);
}

static RegistryPackage *
find_registry_package (CnWindow *self, const gchar *key)
{
  if (self->registry_packages == NULL || key == NULL)
    return NULL;

  for (guint i = 0; i < self->registry_packages->len; i++)
    {
      RegistryPackage *package = g_ptr_array_index (self->registry_packages, i);

      if (g_strcmp0 (package->key, key) == 0)
        return package;
    }

  return NULL;
}

static void
package_add_conflict (RegistryPackage *package,
                      const gchar *target,
                      const gchar *other_name,
                      const gchar *other_version,
                      gboolean overwrite)
{
  if (package == NULL || target == NULL || *target == '\0')
    return;

  if (package->conflict_notes == NULL)
    package->conflict_notes = g_ptr_array_new_with_free_func (
      (GDestroyNotify) conflict_note_free);

  for (guint i = 0; i < package->conflict_notes->len; i++)
    {
      ConflictNote *existing = g_ptr_array_index (package->conflict_notes, i);

      if (g_strcmp0 (existing->target, target) == 0 &&
          g_strcmp0 (existing->other_name, other_name) == 0 &&
          existing->overwrite == overwrite)
        return;
    }

  ConflictNote *note = g_new0 (ConflictNote, 1);
  note->target = g_strdup (target);
  note->other_name = g_strdup (other_name);
  note->other_version = g_strdup (other_version);
  note->overwrite = overwrite;
  g_ptr_array_add (package->conflict_notes, note);
}

static gboolean
path_is_within (const gchar *path, const gchar *root)
{
  if (path == NULL || root == NULL || *root == '\0')
    return FALSE;

  gchar *canon_path = g_canonicalize_filename (path, NULL);
  gchar *canon_root = g_canonicalize_filename (root, NULL);
  gsize length = strlen (canon_root);
  gboolean within = strncmp (canon_path, canon_root, length) == 0 &&
                    (canon_path[length] == '\0' || canon_path[length] == '/');
  g_free (canon_path);
  g_free (canon_root);
  return within;
}

static const gchar *
group_friendly_name (const gchar *group_id)
{
  if (g_strcmp0 (group_id, "core") == 0)
    return "Core / Framework";
  if (g_strcmp0 (group_id, "appearance") == 0)
    return "Appearance";
  if (g_strcmp0 (group_id, "stores") == 0)
    return "Virtual Stores";
  if (g_strcmp0 (group_id, "outfits") == 0)
    return "Outfits";
  if (g_strcmp0 (group_id, "multiplayer") == 0)
    return "Multiplayer";
  return NULL;
}

static gchar *
classification_for_mod (CnWindow *self, CnPackMod *mod)
{
  const gchar *friendly = group_friendly_name (mod->group);

  if (friendly != NULL)
    return g_strdup (friendly);

  CnPackGroup *group = cn_pack_find_group (self->pack, mod->group);

  if (group != NULL && group->name != NULL && *group->name != '\0')
    return g_strdup (group->name);

  if (mod->role == CN_ROLE_CORE)
    return g_strdup ("Core / Framework");

  return g_strdup ("General");
}

static const gchar *
group_chip_label (const gchar *group_id)
{
  const gchar *friendly = group_friendly_name (group_id);

  if (g_strcmp0 (group_id, "core") == 0)
    return "CORE / FRAMEWORKS";
  if (g_strcmp0 (group_id, "appearance") == 0)
    return "APPEARANCE";
  if (g_strcmp0 (group_id, "stores") == 0)
    return "VIRTUAL STORES";
  if (g_strcmp0 (group_id, "outfits") == 0)
    return "OUTFITS";
  if (g_strcmp0 (group_id, "multiplayer") == 0)
    return "MULTIPLAYER";

  (void) friendly;
  return NULL;
}

typedef struct
{
  gchar *relative;
  gchar *source;
  gint64 size;
} JournalFile;

static void
journal_file_free (JournalFile *file)
{
  if (file == NULL)
    return;

  g_free (file->relative);
  g_free (file->source);
  g_free (file);
}

static GPtrArray *
parse_journal_files (const gchar *path)
{
  GPtrArray *files = g_ptr_array_new_with_free_func (
    (GDestroyNotify) journal_file_free);
  JsonParser *parser = json_parser_new ();

  if (!json_parser_load_from_file (parser, path, NULL))
    {
      g_object_unref (parser);
      return files;
    }

  JsonNode *root = json_parser_get_root (parser);

  if (root == NULL || !JSON_NODE_HOLDS_OBJECT (root))
    {
      g_object_unref (parser);
      return files;
    }

  JsonNode *node = json_object_get_member (json_node_get_object (root),
                                           "files");

  if (node != NULL && JSON_NODE_HOLDS_ARRAY (node))
    {
      JsonArray *array = json_node_get_array (node);

      for (guint i = 0; i < json_array_get_length (array); i++)
        {
          JsonObject *object = json_array_get_object_element (array, i);
          JournalFile *file;

          if (object == NULL)
            continue;

          file = g_new0 (JournalFile, 1);
          JsonNode *member = json_object_get_member (object, "relative");
          file->relative = member != NULL && JSON_NODE_HOLDS_VALUE (member)
                             ? g_strdup (json_node_get_string (member))
                             : g_strdup ("");
          member = json_object_get_member (object, "source");
          file->source = member != NULL && JSON_NODE_HOLDS_VALUE (member)
                           ? g_strdup (json_node_get_string (member))
                           : g_strdup ("");
          member = json_object_get_member (object, "size");
          file->size = member != NULL && JSON_NODE_HOLDS_VALUE (member)
                         ? json_node_get_int (member) : 0;
          g_ptr_array_add (files, file);
        }
    }

  g_object_unref (parser);
  return files;
}

typedef struct
{
  gchar *relative;
  gchar *path;
} RegistryFile;

static void
registry_file_free (RegistryFile *file)
{
  g_free (file->relative);
  g_free (file->path);
  g_free (file);
}

static void
collect_registry_files (const gchar *root,
                        const gchar *directory,
                        GPtrArray *out)
{
  GDir *dir = g_dir_open (directory, 0, NULL);

  if (dir == NULL)
    return;

  const gchar *name;

  while ((name = g_dir_read_name (dir)) != NULL)
    {
      if (g_strcmp0 (name, ".git") == 0 ||
          g_strcmp0 (name, ".svn") == 0 ||
          g_strcmp0 (name, ".DS_Store") == 0 ||
          g_strcmp0 (name, "thumbs.db") == 0 ||
          g_strcmp0 (name, "meta.ini") == 0)
        continue;

      gchar *path = g_build_filename (directory, name, NULL);
      GStatBuf st;

      if (g_lstat (path, &st) != 0)
        {
          g_free (path);
          continue;
        }

      if (S_ISDIR (st.st_mode))
        {
          collect_registry_files (root, path, out);
        }
      else if (S_ISREG (st.st_mode))
        {
          const gchar *relative = path + strlen (root);

          while (*relative == '/')
            relative++;

          RegistryFile *file = g_new0 (RegistryFile, 1);
          file->relative = g_strdup (relative);
          file->path = g_strdup (path);
          g_ptr_array_add (out, file);
        }

      g_free (path);
    }

  g_dir_close (dir);
}

typedef struct
{
  gchar *key;
  gchar *path;
  gchar *hash;
} RegistryClaim;

static void
registry_claim_free (RegistryClaim *claim)
{
  if (claim == NULL)
    return;

  g_free (claim->key);
  g_free (claim->path);
  g_free (claim->hash);
  g_free (claim);
}

static void
rebuild_registry_model (CnWindow *self)
{
  if (self->registry_packages != NULL)
    g_ptr_array_unref (self->registry_packages);

  self->registry_packages = g_ptr_array_new_with_free_func (
    (GDestroyNotify) registry_package_free);
  self->scan_deployed = 0;
  self->scan_inactive = 0;
  self->scan_violations = 0;
  self->scan_integrity = 100;

  if (self->pack == NULL)
    return;

  GPtrArray *enabled = cn_deps_resolve_full (
    self->pack,
    self->selection != NULL ? self->selection->groups : NULL,
    self->selection != NULL ? self->selection->enabled_mods : NULL,
    self->selection != NULL ? self->selection->disabled_mods : NULL,
    NULL, NULL);
  GHashTable *enabled_set = g_hash_table_new (g_str_hash, g_str_equal);

  if (enabled != NULL)
    for (guint i = 0; i < enabled->len; i++)
      g_hash_table_add (enabled_set, g_ptr_array_index (enabled, i));

  for (guint i = 0; i < self->pack->mods->len; i++)
    {
      CnPackMod *mod = g_ptr_array_index (self->pack->mods, i);
      RegistryPackage *package = g_new0 (RegistryPackage, 1);
      CnMod *found = cn_install_find_folder (mod, self->mods);

      package->key = g_strdup (mod->key);
      package->name = g_strdup (mod->name != NULL ? mod->name : mod->key);
      package->version = g_strdup (mod->version != NULL && *mod->version != '\0'
                                     ? mod->version
                                     : (found != NULL && found->version != NULL &&
                                        *found->version != '\0'
                                          ? found->version : "—"));
      package->filter_id = g_strdup (mod->group != NULL && *mod->group != '\0'
                                       ? mod->group : "general");
      package->classification = classification_for_mod (self, mod);
      package->pack_mod = mod;
      package->disk_mod = found;
      package->core = mod->role == CN_ROLE_CORE;
      package->selected = g_hash_table_contains (enabled_set, mod->key);
      package->installed = found != NULL;
      package->author = g_strdup (found != NULL && found->author != NULL &&
                                  *found->author != '\0'
                                    ? found->author
                                    : (g_strcmp0 (mod->source, "local") == 0
                                         ? "Local overlay" : "NCPD"));
      if (mod->nexus_mod_id > 0)
        package->package_id = g_strdup_printf ("CP-MOD-%05" G_GINT64_FORMAT,
                                               mod->nexus_mod_id);
      else
        package->package_id = g_strdup_printf ("CP-LOCAL-%s",
                                               mod->key != NULL ? mod->key
                                                                : "UNKNOWN");
      package->conflict_notes = g_ptr_array_new_with_free_func (
        (GDestroyNotify) conflict_note_free);
      package->update_available =
        found != NULL && mod->version != NULL && *mod->version != '\0' &&
        found->version != NULL && *found->version != '\0' &&
        cn_updates_version_compare (mod->version, found->version) > 0;

      g_ptr_array_add (self->registry_packages, package);
    }

  /* Inspect the deployment journal: which packages own files and whether any
   * deployed game file is missing or changed in size. */
  const gchar *game_path = self->game != NULL ? self->game->game_path : NULL;
  gboolean journal_exists = FALSE;
  GPtrArray *journal = NULL;

  if (game_path != NULL && *game_path != '\0')
    {
      gchar *journal_path = cn_deploy_journal_path (game_path);
      journal_exists = journal_path != NULL &&
                       g_file_test (journal_path, G_FILE_TEST_IS_REGULAR);

      if (journal_exists)
        journal = parse_journal_files (journal_path);

      g_free (journal_path);
    }

  if (journal != NULL)
    {
      for (guint i = 0; i < journal->len; i++)
        {
          JournalFile *entry = g_ptr_array_index (journal, i);
          RegistryPackage *owner = NULL;

          for (guint p = 0; p < self->registry_packages->len; p++)
            {
              RegistryPackage *package = g_ptr_array_index (self->registry_packages,
                                                             p);

              if (package->disk_mod != NULL && package->disk_mod->path != NULL &&
                  path_is_within (entry->source, package->disk_mod->path))
                {
                  owner = package;
                  package->journal_files++;
                  break;
                }
            }

          if (owner == NULL || game_path == NULL || entry->relative == NULL)
            continue;

          gchar *target = g_build_filename (game_path, entry->relative, NULL);
          GStatBuf st;

          if (g_stat (target, &st) != 0)
            {
              gchar *detail = g_strdup_printf (
                "Deployed file missing: %s", entry->relative);
              package_add_conflict (owner, detail, NULL, NULL, FALSE);
              g_free (detail);
            }
          else if (entry->size > 0 && st.st_size != entry->size)
            {
              gchar *detail = g_strdup_printf (
                "Deployed file modified: %s", entry->relative);
              package_add_conflict (owner, detail, NULL, NULL, FALSE);
              g_free (detail);
            }

          g_free (target);
        }

      g_ptr_array_unref (journal);
    }

  for (guint i = 0; i < self->registry_packages->len; i++)
    {
      RegistryPackage *package = g_ptr_array_index (self->registry_packages, i);
      package->deployed = journal_exists && package->journal_files > 0;
    }

  /* File-level conflicts between enabled packages on disk. */
  GHashTable *claims = g_hash_table_new_full (g_str_hash, g_str_equal, g_free,
                                               (GDestroyNotify) registry_claim_free);

  for (guint i = 0; i < self->registry_packages->len; i++)
    {
      RegistryPackage *package = g_ptr_array_index (self->registry_packages, i);

      if (!package->selected || !package->installed ||
          package->disk_mod == NULL || package->disk_mod->path == NULL)
        continue;

      GPtrArray *files = g_ptr_array_new_with_free_func (
        (GDestroyNotify) registry_file_free);
      collect_registry_files (package->disk_mod->path, package->disk_mod->path,
                              files);

      for (guint f = 0; f < files->len; f++)
        {
          RegistryFile *file = g_ptr_array_index (files, f);
          RegistryClaim *claim = g_hash_table_lookup (claims, file->relative);

          if (claim == NULL)
            {
              RegistryClaim *fresh = g_new0 (RegistryClaim, 1);
              fresh->key = g_strdup (package->key);
              fresh->path = g_strdup (file->path);
              fresh->hash = cn_sha256_file (file->path);
              g_hash_table_insert (claims, g_strdup (file->relative), fresh);
            }
          else if (g_strcmp0 (claim->key, package->key) != 0)
            {
              gchar *hash = cn_sha256_file (file->path);

              if (g_strcmp0 (hash, claim->hash) != 0)
                {
                  RegistryPackage *other = find_registry_package (self,
                                                                  claim->key);

                  if (other != NULL)
                    {
                      package_add_conflict (package, file->relative,
                                            other->name, other->version, TRUE);
                      package_add_conflict (other, file->relative,
                                            package->name, package->version,
                                            TRUE);
                    }
                }

              g_free (hash);
            }
        }

      g_ptr_array_unref (files);
    }

  g_hash_table_destroy (claims);

  /* Declared incompatibilities from the manifest. */
  for (guint i = 0; i < self->registry_packages->len; i++)
    {
      RegistryPackage *package = g_ptr_array_index (self->registry_packages, i);

      if (!package->selected || package->pack_mod == NULL ||
          package->pack_mod->conflicts == NULL)
        continue;

      for (guint c = 0; c < package->pack_mod->conflicts->len; c++)
        {
          const gchar *other_key = g_ptr_array_index (package->pack_mod->conflicts,
                                                      c);

          if (!g_hash_table_contains (enabled_set, other_key))
            continue;

          RegistryPackage *other = find_registry_package (self, other_key);

          if (other == NULL || other == package || !other->selected)
            continue;

          gchar *forward = g_strdup_printf ("Declared conflict with %s",
                                            other->name);
          gchar *reverse = g_strdup_printf ("Declared conflict with %s",
                                            package->name);
          package_add_conflict (package, forward, NULL, NULL, FALSE);
          package_add_conflict (other, reverse, NULL, NULL, FALSE);
          g_free (forward);
          g_free (reverse);
        }
    }

  guint missing_enabled = 0;

  for (guint i = 0; i < self->registry_packages->len; i++)
    {
      RegistryPackage *package = g_ptr_array_index (self->registry_packages, i);

      package->violation = package->conflict_notes != NULL &&
                           package->conflict_notes->len > 0;

      if (package->violation)
        self->scan_violations++;

      if (package->deployed)
        self->scan_deployed++;

      if (!package->selected || !package->installed)
        {
          self->scan_inactive++;

          if (package->selected && !package->installed)
            missing_enabled++;
        }
    }

  gint integrity = 100 - (gint) (self->scan_violations * 8) -
                   (gint) (missing_enabled * 4);

  if (integrity < 0)
    integrity = 0;

  self->scan_integrity = (guint) integrity;

  g_hash_table_destroy (enabled_set);

  if (enabled != NULL)
    g_ptr_array_unref (enabled);
}

static const gchar *
registry_status_label (RegistryPackage *package, const gchar **pill_class)
{
  if (package->violation)
    {
      *pill_class = "cn-pill-bad";
      return "VIOLATION DETECTED";
    }

  if (!package->selected || !package->installed)
    {
      *pill_class = "cn-pill-muted";
      return "INACTIVE";
    }

  if (package->deployed)
    {
      *pill_class = "cn-pill-ok";
      return "DEPLOYED";
    }

  *pill_class = "cn-pill-info";
  return "READY";
}

static gchar *
registry_scan_clock (CnWindow *self)
{
  if (self->scan_time <= 0)
    return g_strdup ("--:--:--");

  GDateTime *dt = g_date_time_new_from_unix_local (self->scan_time /
                                                   G_USEC_PER_SEC);
  gchar *text = g_date_time_format (dt, "%H:%M:%S");
  g_date_time_unref (dt);
  return text;
}

static void
update_case_footer (CnWindow *self)
{
  if (self->lbl_case_footer == NULL)
    return;

  gchar *clock = registry_scan_clock (self);
  gchar *text = g_strdup_printf (
    "SYSTEM INTEGRITY: %u%% · CONFLICTS: %u · SCAN TIME: %s",
    self->scan_integrity, self->scan_violations, clock);
  gtk_label_set_text (GTK_LABEL (self->lbl_case_footer), text);
  g_free (text);
  g_free (clock);
}

static void
update_core_modules_label (CnWindow *self)
{
  if (self->lbl_core_modules == NULL)
    return;

  static const struct
  {
    const gchar *label;
    const gchar *key;
    const gchar *needle;
  } modules[] = {
    { "CET", "cyber-engine-tweaks", "cyber engine tweaks" },
    { "REDSCRIPT", "redscript", "redscript" },
    { "ARCHIVEXL", "archivexl", "archivexl" },
  };
  GString *text = g_string_new (NULL);

  for (guint i = 0; i < G_N_ELEMENTS (modules); i++)
    {
      RegistryPackage *found = NULL;

      for (guint p = 0; self->registry_packages != NULL &&
                        p < self->registry_packages->len; p++)
        {
          RegistryPackage *package = g_ptr_array_index (self->registry_packages,
                                                         p);
          gchar *folded = package->name != NULL
                            ? g_utf8_casefold (package->name, -1) : NULL;
          gboolean name_match = folded != NULL &&
                                strstr (folded, modules[i].needle) != NULL;

          if (g_strcmp0 (package->key, modules[i].key) == 0 || name_match)
            {
              found = package;
              g_free (folded);
              break;
            }

          g_free (folded);
        }

      if (i > 0)
        g_string_append (text, " · ");

      if (found != NULL)
        g_string_append_printf (text, "%s v%s (%s)", modules[i].label,
                                found->version != NULL ? found->version : "?",
                                found->installed ? "OK" : "MISSING");
      else
        g_string_append_printf (text, "%s (NOT IN PACK)", modules[i].label);
    }

  gtk_label_set_text (GTK_LABEL (self->lbl_core_modules), text->str);
  g_string_free (text, TRUE);
}

static void
update_tactical_status (CnWindow *self)
{
  if (self->lbl_chip_target != NULL)
    {
      gchar *text = NULL;

      if (self->game != NULL && self->game->game_path != NULL)
        {
          const gchar *build = self->game->build_id != NULL &&
                               *self->game->build_id != '\0'
                                 ? self->game->build_id : "unknown";
          const gchar *platform =
            strstr (self->game->game_path, "steamapps") != NULL
              ? "Steam" : "Local";
          text = g_strdup_printf ("TARGET: Cyberpunk 2077 (v%s · %s)",
                                  build, platform);
        }
      else
        {
          text = g_strdup ("TARGET: Cyberpunk 2077 (NOT DETECTED)");
        }

      gtk_label_set_text (GTK_LABEL (self->lbl_chip_target), text);
      g_free (text);
    }

  gchar *count = g_strdup_printf ("PACKAGES: %u DEPLOYED", self->scan_deployed);
  if (self->lbl_chip_packages != NULL)
    gtk_label_set_text (GTK_LABEL (self->lbl_chip_packages), count);
  g_free (count);

  count = g_strdup_printf ("INACTIVE: %u", self->scan_inactive);
  if (self->lbl_chip_inactive != NULL)
    gtk_label_set_text (GTK_LABEL (self->lbl_chip_inactive), count);
  g_free (count);

  count = g_strdup_printf ("VIOLATIONS: %u DETECTED", self->scan_violations);
  if (self->lbl_chip_violations != NULL)
    {
      gtk_label_set_text (GTK_LABEL (self->lbl_chip_violations), count);
      GtkStyleContext *context = gtk_widget_get_style_context (
        self->lbl_chip_violations);
      gtk_style_context_remove_class (context, "cn-chip-bad");
      gtk_style_context_remove_class (context, "cn-chip-muted");
      gtk_style_context_add_class (context, self->scan_violations > 0
                                                ? "cn-chip-bad"
                                                : "cn-chip-muted");
    }
  g_free (count);

  if (self->lbl_nav_compat != NULL)
    {
      gchar *nav = g_strdup_printf ("COMPATIBILITY SCAN [%u]",
                                    self->scan_violations);
      gtk_label_set_text (GTK_LABEL (self->lbl_nav_compat), nav);
      g_free (nav);
    }

  update_core_modules_label (self);
  update_case_footer (self);
}

static void
on_case_schematic_draw (GtkWidget *widget, cairo_t *cr, CnWindow *self)
{
  (void) self;
  gint width = gtk_widget_get_allocated_width (widget);
  gint height = gtk_widget_get_allocated_height (widget);

  if (width <= 0 || height <= 0)
    return;

  /* Blueprint background and grid. */
  cairo_set_source_rgb (cr, 0.040, 0.072, 0.105);
  cairo_rectangle (cr, 0, 0, width, height);
  cairo_fill (cr);

  cairo_set_line_width (cr, 0.6);
  cairo_set_source_rgba (cr, 0.25, 0.48, 0.64, 0.14);

  for (gint x = 8; x < width; x += 16)
    {
      cairo_move_to (cr, x + 0.5, 0);
      cairo_line_to (cr, x + 0.5, height);
    }

  for (gint y = 8; y < height; y += 16)
    {
      cairo_move_to (cr, 0, y + 0.5);
      cairo_line_to (cr, width, y + 0.5);
    }

  cairo_stroke (cr);

  cairo_set_line_width (cr, 0.8);
  cairo_set_source_rgba (cr, 0.31, 0.60, 0.78, 0.22);
  for (gint x = 24; x < width; x += 64)
    {
      cairo_move_to (cr, x + 0.5, 0);
      cairo_line_to (cr, x + 0.5, height);
    }
  for (gint y = 24; y < height; y += 64)
    {
      cairo_move_to (cr, 0, y + 0.5);
      cairo_line_to (cr, width, y + 0.5);
    }
  cairo_stroke (cr);

  /* Frame + corner brackets. */
  cairo_set_source_rgba (cr, 0.25, 0.48, 0.64, 0.45);
  cairo_set_line_width (cr, 1.0);
  cairo_rectangle (cr, 1.5, 1.5, width - 3, height - 3);
  cairo_stroke (cr);
  cairo_set_source_rgb (cr, 0.42, 0.76, 0.92);
  cairo_set_line_width (cr, 1.4);
  const gdouble m = 7.5, l = 9.0;
  cairo_move_to (cr, m, m + l); cairo_line_to (cr, m, m);
  cairo_line_to (cr, m + l, m);
  cairo_move_to (cr, width - m - l, m); cairo_line_to (cr, width - m, m);
  cairo_line_to (cr, width - m, m + l);
  cairo_move_to (cr, m, height - m - l); cairo_line_to (cr, m, height - m);
  cairo_line_to (cr, m + l, height - m);
  cairo_move_to (cr, width - m - l, height - m);
  cairo_line_to (cr, width - m, height - m);
  cairo_line_to (cr, width - m, height - m - l);
  cairo_stroke (cr);

  /* Wireframe vehicle schematic. */
  gdouble scale = MIN ((width - 30.0) / 220.0, (height - 30.0) / 100.0);

  if (scale <= 0.1)
    scale = 0.5;

  gdouble ox = (width - 220.0 * scale) / 2.0;
  gdouble oy = (height - 100.0 * scale) / 2.0 + 2.0;

#define SX(v) (ox + (v) * scale)
#define SY(v) (oy + (v) * scale)

  cairo_save (cr);
  cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);
  cairo_set_line_join (cr, CAIRO_LINE_JOIN_ROUND);

  /* Ground line. */
  cairo_set_source_rgba (cr, 0.31, 0.60, 0.78, 0.45);
  cairo_set_line_width (cr, 1.0);
  cairo_move_to (cr, SX (12), SY (88));
  cairo_line_to (cr, SX (210), SY (88));
  cairo_stroke (cr);

  /* Body silhouette. */
  cairo_set_source_rgb (cr, 0.52, 0.82, 0.96);
  cairo_set_line_width (cr, 1.7 * scale + 0.5);
  cairo_move_to (cr, SX (16), SY (78));
  cairo_curve_to (cr, SX (22), SY (66), SX (38), SY (58), SX (58), SY (55));
  cairo_line_to (cr, SX (82), SY (36));
  cairo_curve_to (cr, SX (96), SY (31), SX (120), SY (30), SX (138), SY (34));
  cairo_line_to (cr, SX (162), SY (52));
  cairo_curve_to (cr, SX (182), SY (55), SX (202), SY (62), SX (208), SY (76));
  cairo_line_to (cr, SX (204), SY (84));
  cairo_line_to (cr, SX (22), SY (84));
  cairo_close_path (cr);
  cairo_stroke (cr);

  /* Window / canopy line. */
  cairo_set_source_rgba (cr, 0.38, 0.72, 0.90, 0.85);
  cairo_set_line_width (cr, 1.0);
  cairo_move_to (cr, SX (76), SY (52));
  cairo_line_to (cr, SX (92), SY (38));
  cairo_curve_to (cr, SX (108), SY (34), SX (124), SY (34), SX (136), SY (38));
  cairo_line_to (cr, SX (152), SY (52));
  cairo_stroke (cr);
  cairo_move_to (cr, SX (116), SY (52));
  cairo_line_to (cr, SX (116), SY (35));
  cairo_stroke (cr);

  /* Body detail lines. */
  cairo_set_source_rgba (cr, 0.31, 0.60, 0.78, 0.72);
  cairo_set_line_width (cr, 0.9);
  cairo_move_to (cr, SX (24), SY (72));
  cairo_line_to (cr, SX (198), SY (72));
  cairo_stroke (cr);
  cairo_move_to (cr, SX (58), SY (55));
  cairo_line_to (cr, SX (64), SY (84));
  cairo_move_to (cr, SX (162), SY (52));
  cairo_line_to (cr, SX (158), SY (84));
  cairo_stroke (cr);
  cairo_move_to (cr, SX (24), SY (78));
  cairo_line_to (cr, SX (38), SY (78));
  cairo_move_to (cr, SX (190), SY (78));
  cairo_line_to (cr, SX (204), SY (78));
  cairo_stroke (cr);

  /* Wheels. */
  const gdouble wheels[] = { 54.0, 172.0 };
  for (guint w = 0; w < G_N_ELEMENTS (wheels); w++)
    {
      gdouble cx = SX (wheels[w]);
      gdouble cy = SY (82);
      gdouble radius = 15.0 * scale;
      cairo_set_source_rgb (cr, 0.56, 0.84, 0.97);
      cairo_set_line_width (cr, 1.5);
      cairo_arc (cr, cx, cy, radius, 0, 2 * G_PI);
      cairo_stroke (cr);
      cairo_set_source_rgba (cr, 0.31, 0.60, 0.78, 0.8);
      cairo_set_line_width (cr, 0.9);
      cairo_arc (cr, cx, cy, radius * 0.55, 0, 2 * G_PI);
      cairo_stroke (cr);
      for (gint spoke = 0; spoke < 6; spoke++)
        {
          gdouble angle = spoke * G_PI / 3.0;
          cairo_move_to (cr, cx, cy);
          cairo_line_to (cr, cx + cos (angle) * radius * 0.55,
                         cy + sin (angle) * radius * 0.55);
        }
      cairo_stroke (cr);
    }

  /* Dimension lines. */
  cairo_set_source_rgba (cr, 0.31, 0.60, 0.78, 0.55);
  cairo_set_line_width (cr, 0.7);
  cairo_move_to (cr, SX (16), SY (93));
  cairo_line_to (cr, SX (208), SY (93));
  cairo_move_to (cr, SX (16), SY (90));
  cairo_line_to (cr, SX (16), SY (96));
  cairo_move_to (cr, SX (208), SY (90));
  cairo_line_to (cr, SX (208), SY (96));
  cairo_stroke (cr);

  cairo_restore (cr);

#undef SX
#undef SY

  /* Tiny schematic annotations. */
  cairo_select_font_face (cr, "DejaVu Sans Mono", CAIRO_FONT_SLANT_NORMAL,
                          CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size (cr, 7.0);
  cairo_set_source_rgba (cr, 0.42, 0.72, 0.88, 0.78);
  cairo_move_to (cr, 10, height - 8);
  cairo_show_text (cr, "NCPD // TECHNICAL SCHEMATIC");
  cairo_move_to (cr, width - 95, height - 8);
  cairo_show_text (cr, "SCALE 1:24 // REV 04");
}

static void
update_case_file (CnWindow *self)
{
  RegistryPackage *package = find_registry_package (
    self, self->registry_selected_key);

  if (package == NULL)
    {
      if (self->lbl_case_name != NULL)
        gtk_label_set_text (GTK_LABEL (self->lbl_case_name),
                            "No package selected");
      if (self->lbl_case_meta != NULL)
        gtk_label_set_text (GTK_LABEL (self->lbl_case_meta),
                            "Select a package from the registry to inspect its "
                            "compatibility report.");
      if (self->lbl_case_conflict_title != NULL)
        gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_title),
                            "AWAITING SELECTION");
      if (self->lbl_case_conflict_desc != NULL)
        gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_desc),
                            "Compatibility and deployment diagnostics appear "
                            "here.");
      if (self->lbl_case_conflict_files != NULL)
        gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_files), "");
      if (self->case_report_card != NULL)
        {
          GtkStyleContext *context = gtk_widget_get_style_context (
            self->case_report_card);
          gtk_style_context_remove_class (context, "cn-violation-card");
          gtk_style_context_remove_class (context, "cn-case-ok-card");
          gtk_style_context_add_class (context, "cn-case-neutral-card");
        }
      if (self->btn_case_resolve != NULL)
        gtk_widget_set_sensitive (self->btn_case_resolve, FALSE);
      if (self->btn_case_load_order != NULL)
        gtk_widget_set_sensitive (self->btn_case_load_order, FALSE);
      if (self->btn_case_open_dir != NULL)
        gtk_widget_set_sensitive (self->btn_case_open_dir, FALSE);
      if (self->case_schematic != NULL)
        gtk_widget_queue_draw (self->case_schematic);
      update_case_footer (self);
      return;
    }

  gtk_label_set_text (GTK_LABEL (self->lbl_case_name), package->name);
  gchar *meta = g_strdup_printf ("Author: %s · Package ID: %s",
                                 package->author != NULL ? package->author
                                                         : "Unknown",
                                 package->package_id != NULL
                                   ? package->package_id : "—");
  gtk_label_set_text (GTK_LABEL (self->lbl_case_meta), meta);
  g_free (meta);

  GtkStyleContext *card_context = gtk_widget_get_style_context (
    self->case_report_card);
  gtk_style_context_remove_class (card_context, "cn-violation-card");
  gtk_style_context_remove_class (card_context, "cn-case-ok-card");
  gtk_style_context_remove_class (card_context, "cn-case-neutral-card");

  if (package->violation)
    {
      gtk_style_context_add_class (card_context, "cn-violation-card");

      ConflictNote *first_overwrite = NULL;

      for (guint i = 0; i < package->conflict_notes->len; i++)
        {
          ConflictNote *note = g_ptr_array_index (package->conflict_notes, i);

          if (note->overwrite)
            {
              first_overwrite = note;
              break;
            }
        }

      if (first_overwrite != NULL)
        {
          gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_title),
                              "⚠ FILE OVERWRITE VIOLATION");
          gchar *desc = g_strdup_printf (
            "Target file '%s' modified by multiple packages:",
            first_overwrite->target);
          gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_desc), desc);
          g_free (desc);

          GString *bullets = g_string_new (NULL);
          g_string_append_printf (bullets, "• %s (v%s)\n", package->name,
                                  package->version != NULL
                                    ? package->version : "?");
          for (guint i = 0; i < package->conflict_notes->len; i++)
            {
              ConflictNote *note = g_ptr_array_index (package->conflict_notes,
                                                      i);

              if (note->overwrite)
                g_string_append_printf (bullets, "• %s (v%s)\n",
                                        note->other_name != NULL
                                          ? note->other_name : "Unknown",
                                        note->other_version != NULL
                                          ? note->other_version : "?");
              else
                g_string_append_printf (bullets, "• %s\n", note->target);
            }
          gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_files),
                              bullets->str);
          g_string_free (bullets, TRUE);
        }
      else
        {
          gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_title),
                              "⚠ COMPATIBILITY VIOLATION");
          gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_desc),
                              "The deployment journal or manifest reports "
                              "problems for this package:");

          GString *bullets = g_string_new (NULL);
          for (guint i = 0; i < package->conflict_notes->len; i++)
            {
              ConflictNote *note = g_ptr_array_index (package->conflict_notes,
                                                      i);
              g_string_append_printf (bullets, "• %s\n", note->target);
            }
          gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_files),
                              bullets->str);
          g_string_free (bullets, TRUE);
        }
    }
  else
    {
      gtk_style_context_add_class (card_context, "cn-case-ok-card");
      gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_title),
                          "✓ COMPATIBILITY VERIFIED");

      const gchar *desc;

      if (!package->installed)
        desc = "The package folder is not present in the scanned library or "
               "game directories. Install it before deploying.";
      else if (package->update_available)
        desc = "No file or deployment violations detected. The on-disk "
               "version differs from the curated pack version.";
      else if (package->deployed)
        desc = "No file conflicts or deployment violations detected. "
               "Journalled files match the recorded deployment.";
      else
        desc = "No file conflicts detected. The package is selected but not "
               "currently present in the deployment journal.";

      gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_desc), desc);
      gtk_label_set_text (GTK_LABEL (self->lbl_case_conflict_files), "");
    }

  gboolean can_resolve = package->violation && package->pack_mod != NULL &&
                         !package->core;
  gboolean has_package_dir = package->disk_mod != NULL &&
                             package->disk_mod->path != NULL &&
                             g_file_test (package->disk_mod->path,
                                          G_FILE_TEST_IS_DIR);
  gtk_widget_set_sensitive (self->btn_case_resolve, TRUE);
  gtk_widget_set_sensitive (self->btn_case_load_order,
                            package->pack_mod != NULL);
  gtk_widget_set_sensitive (self->btn_case_open_dir,
                            has_package_dir || self->mods_dir != NULL);

  if (self->btn_case_resolve != NULL)
    gtk_button_set_label (
      GTK_BUTTON (self->btn_case_resolve),
      can_resolve
        ? "[ RESOLVE VIOLATION ]"
        : (package->violation ? "[ INSPECT VIOLATION ]"
                              : "[ OPEN COMPATIBILITY SCAN ]"));
  if (self->btn_case_load_order != NULL)
    gtk_button_set_label (GTK_BUTTON (self->btn_case_load_order),
                          "[ MANAGE LOAD ORDER SEQUENCE ]");
  if (self->btn_case_open_dir != NULL)
    gtk_button_set_label (
      GTK_BUTTON (self->btn_case_open_dir),
      has_package_dir ? "[ OPEN PACKAGE DIRECTORY ]"
                      : "[ OPEN MODS LIBRARY ]");

  if (self->case_schematic != NULL)
    gtk_widget_queue_draw (self->case_schematic);

  update_case_footer (self);
}

typedef struct
{
  CnWindow *self;
  gchar *key;
  gboolean enable;
} RegistryToggleRequest;

static gboolean
registry_toggle_idle (gpointer data)
{
  RegistryToggleRequest *request = data;
  apply_mod_toggle (request->self, request->key, request->enable);
  g_object_unref (request->self);
  g_free (request->key);
  g_free (request);
  return G_SOURCE_REMOVE;
}

static gboolean
on_registry_switch_state_set (GtkSwitch *widget,
                              gboolean state,
                              CnWindow *self)
{
  (void) widget;
  const gchar *key = g_object_get_data (G_OBJECT (widget), "pkg-key");

  if (key == NULL || *key == '\0')
    return TRUE;

  RegistryToggleRequest *request = g_new0 (RegistryToggleRequest, 1);
  request->self = g_object_ref (self);
  request->key = g_strdup (key);
  request->enable = state;
  g_idle_add (registry_toggle_idle, request);
  return TRUE;
}

static void
open_directory_in_file_manager (CnWindow *self,
                                const gchar *directory,
                                const gchar *description)
{
  if (directory == NULL || *directory == '\0')
    {
      show_message (self, GTK_MESSAGE_WARNING, "No directory available",
                    "Select a package with a folder on disk first.");
      return;
    }

  GError *error = NULL;
  gchar *uri = g_filename_to_uri (directory, NULL, &error);

  if (uri != NULL && g_app_info_launch_default_for_uri (uri, NULL, &error))
    {
      g_info ("UI action: open %s directory %s", description, directory);
      g_free (uri);
      return;
    }

  show_message (self, GTK_MESSAGE_WARNING, "Cannot open the directory",
                error != NULL ? error->message : directory);
  g_clear_error (&error);
  g_free (uri);
}

static void
on_registry_action_clicked (GtkButton *button, CnWindow *self)
{
  const gchar *key = g_object_get_data (G_OBJECT (button), "pkg-key");
  RegistryPackage *package = find_registry_package (self, key);

  if (package == NULL)
    return;

  if (!package->installed)
    {
      if (package->pack_mod != NULL && package->pack_mod->nexus_mod_id > 0 &&
          package->pack_mod->file_id > 0)
        {
          g_info ("UI action: install package %s from Nexus", package->key);
          start_nxm_install (self, package->pack_mod->nexus_mod_id,
                             package->pack_mod->file_id, NULL, 0);
        }
      else
        {
          g_info ("UI action: install requested for missing package %s",
                  package->key);
          show_message (self, GTK_MESSAGE_INFO, "Package folder missing",
                        "No folder matches this pack entry and no pinned "
                        "Nexus download is available. Install the mod archive "
                        "from the Quarantine page instead.");
        }
      return;
    }

  if (package->disk_mod == NULL || package->disk_mod->path == NULL)
    return;

  gboolean owned = self->mods_dir != NULL &&
                   path_is_within (package->disk_mod->path, self->mods_dir);

  if (!owned)
    {
      g_info ("UI action: uninstall refused for unmanaged source %s",
              package->disk_mod->path);
      show_message (self, GTK_MESSAGE_WARNING,
                    "Managed outside the NCPD library",
                    "This folder was discovered in the game or Amethyst "
                    "directories. Remove or disable it from its source "
                    "manager to avoid damaging game files.");
      return;
    }

  g_info ("UI action: uninstall package %s", package->key);
  GtkWidget *dialog = gtk_message_dialog_new (
    GTK_WINDOW (self), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
    GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
    "Uninstall “%s”?", package->name);
  gtk_message_dialog_format_secondary_text (
    GTK_MESSAGE_DIALOG (dialog),
    "The mod folder will be removed from %s. If it is deployed, its "
    "journalled game files are removed first.",
    package->disk_mod->path);
  gint response = gtk_dialog_run (GTK_DIALOG (dialog));
  gtk_widget_destroy (dialog);

  if (response != GTK_RESPONSE_YES)
    {
      g_info ("Uninstall package %s: cancelled by user", package->key);
      return;
    }

  GError *error = NULL;

  if (self->game != NULL && self->game->game_path != NULL)
    {
      gchar *journal = cn_deploy_journal_path (self->game->game_path);

      if (journal != NULL && g_file_test (journal, G_FILE_TEST_IS_REGULAR))
        cn_deployment_remove_source (self->game->game_path,
                                     package->disk_mod->path, &error);
      g_clear_error (&error);
      g_free (journal);
    }

  if (!cn_remove_tree (package->disk_mod->path))
    {
      show_message (self, GTK_MESSAGE_ERROR, "Uninstall failed",
                    "Some files in the package folder could not be removed.");
      return;
    }

  g_info ("Uninstalled package %s from %s", package->key,
          package->disk_mod->path);
  refresh_data (self);
}

static void
on_registry_row_selected (GtkListBox *list, GtkListBoxRow *row, CnWindow *self)
{
  (void) list;

  if (self->registry_populating)
    return;

  const gchar *key = row != NULL
                       ? g_object_get_data (G_OBJECT (row), "pkg-key") : NULL;

  if (key == NULL || g_strcmp0 (key, self->registry_selected_key) == 0)
    return;

  g_info ("UI action: select package %s", key);
  g_free (self->registry_selected_key);
  self->registry_selected_key = g_strdup (key);
  update_case_file (self);
}

static void
on_registry_search_changed (GtkSearchEntry *entry, CnWindow *self)
{
  (void) entry;
  g_info ("UI action: registry filter changed to \"%s\"",
          gtk_entry_get_text (GTK_ENTRY (self->registry_search)));
  registry_apply_filters (self);
}

static void
on_registry_chip_clicked (GtkButton *button, CnWindow *self)
{
  const gchar *filter = g_object_get_data (G_OBJECT (button), "filter-id");

  if (filter == NULL)
    return;

  g_info ("UI action: registry chip %s", filter);
  g_free (self->registry_filter);
  self->registry_filter = g_strdup (filter);
  rebuild_registry_chips (self);
  registry_apply_filters (self);
}

static void
on_case_resolve_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;
  RegistryPackage *package = find_registry_package (
    self, self->registry_selected_key);

  if (package == NULL)
    return;

  g_info ("UI action: resolve violation for %s", package->key);

  if (package->violation && package->pack_mod != NULL && !package->core)
    {
      GtkWidget *dialog = gtk_message_dialog_new (
        GTK_WINDOW (self), GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        GTK_MESSAGE_QUESTION, GTK_BUTTONS_YES_NO,
        "Resolve violation for “%s”?", package->name);
      gtk_message_dialog_format_secondary_text (
        GTK_MESSAGE_DIALOG (dialog),
        "Disabling this package removes it from the next deployment and "
        "clears its file-overwrite conflict. You can re-enable it at any "
        "time in Load Order // Sequence.");
      gint response = gtk_dialog_run (GTK_DIALOG (dialog));
      gtk_widget_destroy (dialog);

      if (response == GTK_RESPONSE_YES)
        apply_mod_toggle (self, package->key, FALSE);

      return;
    }

  gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "updates");
}

static void
on_case_load_order_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;
  g_info ("UI action: open load order sequence from case file");
  gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "mods");
}

static void
on_case_open_dir_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;
  RegistryPackage *package = find_registry_package (
    self, self->registry_selected_key);

  if (package != NULL && package->disk_mod != NULL &&
      package->disk_mod->path != NULL &&
      g_file_test (package->disk_mod->path, G_FILE_TEST_IS_DIR))
    {
      open_directory_in_file_manager (self, package->disk_mod->path,
                                      "package");
      return;
    }

  if (package != NULL && self->mods_dir != NULL)
    {
      g_info ("UI action: package %s has no folder; opening mods library",
              package->key);
      open_directory_in_file_manager (self, self->mods_dir, "mods library");
      return;
    }

  show_message (self, GTK_MESSAGE_WARNING, "No directory available",
                "The selected package has no folder on disk.");
}

static GtkWidget *
make_table_column_label (const gchar *text, gint width)
{
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (label),
                               "cn-table-head");

  if (width > 0)
    gtk_widget_set_size_request (label, width, -1);
  else
    gtk_widget_set_hexpand (label, TRUE);

  return label;
}

static GtkWidget *
build_registry_row (CnWindow *self, RegistryPackage *package)
{
  GtkWidget *row = gtk_list_box_row_new ();
  GtkWidget *outer = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *name_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
  GtkWidget *name = gtk_label_new (package->name);
  const gchar *pill_style = NULL;
  const gchar *status = registry_status_label (package, &pill_style);

  gtk_style_context_add_class (gtk_widget_get_style_context (row),
                               "cn-registry-row");

  if (package->violation)
    gtk_style_context_add_class (gtk_widget_get_style_context (row),
                                 "cn-registry-conflict");
  else if (package->core)
    gtk_style_context_add_class (gtk_widget_get_style_context (row),
                                 "cn-registry-core");

  g_object_set_data_full (G_OBJECT (row), "pkg-key",
                          g_strdup (package->key), g_free);

  gtk_label_set_xalign (GTK_LABEL (name), 0.0f);
  gtk_label_set_ellipsize (GTK_LABEL (name), PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars (GTK_LABEL (name), 38);
  gtk_style_context_add_class (gtk_widget_get_style_context (name),
                               "cn-registry-name");
  gtk_box_pack_start (GTK_BOX (name_box), name, FALSE, FALSE, 0);

  gchar *subline = NULL;
  const gchar *subline_class = "cn-registry-ok-line";

  if (package->violation && package->conflict_notes->len > 0)
    {
      ConflictNote *note = g_ptr_array_index (package->conflict_notes, 0);

      if (note->overwrite)
        subline = g_strdup_printf ("⚠ Conflicting file: %s", note->target);
      else
        subline = g_strdup_printf ("⚠ %s", note->target);

      subline_class = "cn-registry-conflict-line";
    }
  else if (package->update_available)
    {
      subline = g_strdup ("↻ UPDATE AVAILABLE");
      subline_class = "cn-registry-update-line";
    }
  else if (!package->installed && package->selected)
    {
      subline = g_strdup ("⚠ Folder missing on disk");
      subline_class = "cn-registry-update-line";
    }
  else if (package->deployed)
    {
      subline = g_strdup ("✓ OK");
      subline_class = "cn-registry-ok-line";
    }
  else if (!package->selected)
    {
      subline = g_strdup ("Disabled in load order");
      subline_class = "cn-registry-dim-line";
    }

  if (subline != NULL)
    {
      GtkWidget *sub = gtk_label_new (subline);
      gtk_label_set_xalign (GTK_LABEL (sub), 0.0f);
      gtk_label_set_ellipsize (GTK_LABEL (sub), PANGO_ELLIPSIZE_END);
      gtk_label_set_max_width_chars (GTK_LABEL (sub), 44);
      gtk_style_context_add_class (gtk_widget_get_style_context (sub),
                                   subline_class);
      gtk_box_pack_start (GTK_BOX (name_box), sub, FALSE, FALSE, 0);
      g_free (subline);
    }

  gtk_widget_set_hexpand (name_box, TRUE);
  gtk_widget_set_valign (name_box, GTK_ALIGN_CENTER);

  GtkWidget *version = gtk_label_new (package->version != NULL
                                        ? package->version : "—");
  gtk_label_set_xalign (GTK_LABEL (version), 0.0f);
  gtk_label_set_ellipsize (GTK_LABEL (version), PANGO_ELLIPSIZE_END);
  gtk_widget_set_size_request (version, 58, -1);
  gtk_widget_set_valign (version, GTK_ALIGN_CENTER);
  gtk_style_context_add_class (gtk_widget_get_style_context (version),
                               "cn-mono");

  GtkWidget *classification = gtk_label_new (package->classification);
  gtk_label_set_xalign (GTK_LABEL (classification), 0.0f);
  gtk_label_set_ellipsize (GTK_LABEL (classification), PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars (GTK_LABEL (classification), 16);
  gtk_widget_set_size_request (classification, 104, -1);
  gtk_widget_set_valign (classification, GTK_ALIGN_CENTER);
  gtk_style_context_add_class (gtk_widget_get_style_context (classification),
                               "cn-registry-class");

  GtkWidget *status_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  GtkWidget *pill = make_pill (status, pill_style);
  gtk_widget_set_valign (pill, GTK_ALIGN_CENTER);
  gtk_widget_set_size_request (status_box, 124, -1);
  gtk_box_pack_start (GTK_BOX (status_box), pill, FALSE, FALSE, 0);

  GtkWidget *actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_set_size_request (actions, 150, -1);
  gtk_widget_set_valign (actions, GTK_ALIGN_CENTER);
  gboolean has_nexus = package->pack_mod != NULL &&
                       package->pack_mod->nexus_mod_id > 0 &&
                       package->pack_mod->file_id > 0;
  const gchar *action_label = package->installed ? "UNINSTALL"
                                                 : (has_nexus ? "INSTALL"
                                                              : "DETAILS");
  GtkWidget *action = gtk_button_new_with_label (action_label);
  gtk_style_context_add_class (gtk_widget_get_style_context (action),
                               "cn-row-button");
  gtk_widget_set_tooltip_text (
    action,
    package->installed
      ? (package->update_available
           ? "Remove this package folder from disk (the pack version differs)"
           : "Remove this package folder from disk")
      : (has_nexus ? "Download and install the pinned Nexus file"
                   : "Show why this package has no folder or download"));
  g_object_set_data_full (G_OBJECT (action), "pkg-key",
                          g_strdup (package->key), g_free);
  g_signal_connect (action, "clicked",
                    G_CALLBACK (on_registry_action_clicked), self);
  gtk_box_pack_start (GTK_BOX (actions), action, FALSE, FALSE, 0);

  GtkWidget *sw = gtk_switch_new ();
  gtk_switch_set_active (GTK_SWITCH (sw), package->selected);
  gtk_widget_set_valign (sw, GTK_ALIGN_CENTER);
  gtk_widget_set_sensitive (sw, package->pack_mod != NULL && !package->core);
  gtk_widget_set_tooltip_text (sw,
                               package->core
                                 ? "Required core framework (always enabled)"
                                 : "Enable or disable this package in the "
                                   "current selection");
  g_object_set_data_full (G_OBJECT (sw), "pkg-key",
                          g_strdup (package->key), g_free);
  g_signal_connect (sw, "state-set",
                    G_CALLBACK (on_registry_switch_state_set), self);
  gtk_box_pack_start (GTK_BOX (actions), sw, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (outer), name_box, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (outer), version, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (outer), classification, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (outer), status_box, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (outer), actions, FALSE, FALSE, 0);
  gtk_container_add (GTK_CONTAINER (row), outer);

  return row;
}

static gboolean
package_matches_search (RegistryPackage *package, const gchar *folded_query)
{
  if (folded_query == NULL || *folded_query == '\0')
    return TRUE;

  const gchar *fields[8] = {
    package->name, package->version, package->classification,
    package->package_id, package->author, package->key,
    package->filter_id, NULL
  };

  for (guint i = 0; fields[i] != NULL; i++)
    {
      if (fields[i] == NULL)
        continue;

      gchar *folded = g_utf8_casefold (fields[i], -1);
      gboolean match = strstr (folded, folded_query) != NULL;
      g_free (folded);

      if (match)
        return TRUE;
    }

  if (package->conflict_notes != NULL)
    for (guint i = 0; i < package->conflict_notes->len; i++)
      {
        ConflictNote *note = g_ptr_array_index (package->conflict_notes, i);
        gchar *folded = note->target != NULL
                          ? g_utf8_casefold (note->target, -1) : NULL;
        gboolean match = folded != NULL &&
                         strstr (folded, folded_query) != NULL;
        g_free (folded);

        if (match)
          return TRUE;
      }

  return FALSE;
}

static void
registry_apply_filters (CnWindow *self)
{
  if (self->registry_list == NULL)
    return;

  self->registry_populating = TRUE;
  GList *children = gtk_container_get_children (GTK_CONTAINER (self->registry_list));

  for (GList *item = children; item != NULL; item = item->next)
    gtk_widget_destroy (GTK_WIDGET (item->data));

  g_list_free (children);

  const gchar *query = self->registry_search != NULL
                         ? gtk_entry_get_text (GTK_ENTRY (self->registry_search))
                         : "";
  gchar *folded_query = g_utf8_casefold (query != NULL ? query : "", -1);
  const gchar *filter = self->registry_filter != NULL
                          ? self->registry_filter : "all";
  GtkListBoxRow *selected_row = NULL;
  GtkListBoxRow *first_row = NULL;
  gboolean selected_visible = FALSE;

  for (guint i = 0; self->registry_packages != NULL &&
                    i < self->registry_packages->len; i++)
    {
      RegistryPackage *package = g_ptr_array_index (self->registry_packages, i);

      if (g_strcmp0 (filter, "all") != 0 &&
          !(g_strcmp0 (filter, "violations") == 0 && package->violation) &&
          !(g_strcmp0 (filter, "violations") != 0 &&
            g_strcmp0 (filter, package->filter_id) == 0))
        continue;

      if (!package_matches_search (package, folded_query))
        continue;

      GtkWidget *row = build_registry_row (self, package);
      gtk_container_add (GTK_CONTAINER (self->registry_list), row);
      gtk_widget_show_all (row);

      if (first_row == NULL)
        first_row = GTK_LIST_BOX_ROW (row);

      if (self->registry_selected_key != NULL &&
          g_strcmp0 (package->key, self->registry_selected_key) == 0)
        {
          selected_row = GTK_LIST_BOX_ROW (row);
          selected_visible = TRUE;
        }
    }

  g_free (folded_query);

  if (!selected_visible)
    {
      GtkListBoxRow *chosen = first_row != NULL ? first_row : selected_row;

      if (chosen != NULL)
        {
          const gchar *key = g_object_get_data (G_OBJECT (chosen), "pkg-key");
          g_free (self->registry_selected_key);
          self->registry_selected_key = g_strdup (key);
          selected_row = chosen;
        }
    }

  if (selected_row != NULL)
    gtk_list_box_select_row (GTK_LIST_BOX (self->registry_list), selected_row);
  else
    gtk_list_box_unselect_all (GTK_LIST_BOX (self->registry_list));

  self->registry_populating = FALSE;
  update_case_file (self);
}

static void
rebuild_registry_chips (CnWindow *self)
{
  if (self->registry_chips_box == NULL)
    return;

  GList *children = gtk_container_get_children (
    GTK_CONTAINER (self->registry_chips_box));

  for (GList *item = children; item != NULL; item = item->next)
    gtk_widget_destroy (GTK_WIDGET (item->data));

  g_list_free (children);

  if (self->registry_filter == NULL)
    self->registry_filter = g_strdup ("all");

  GHashTable *counts = g_hash_table_new (g_str_hash, g_str_equal);
  guint all = self->registry_packages != NULL ? self->registry_packages->len : 0;
  guint violations = 0;

  for (guint i = 0; self->registry_packages != NULL &&
                    i < self->registry_packages->len; i++)
    {
      RegistryPackage *package = g_ptr_array_index (self->registry_packages, i);

      if (package->violation)
        violations++;

      gpointer current = g_hash_table_lookup (counts, package->filter_id);
      guint value = GPOINTER_TO_UINT (current);
      g_hash_table_insert (counts, package->filter_id,
                           GUINT_TO_POINTER (value + 1));
    }

  /* Build the ordered filter list: ALL, pack groups, VIOLATIONS. */
  GString *labels = g_string_new (NULL);
  const gchar *ids[64];
  gchar *label_texts[64];
  guint count = 0;

  ids[count] = "all";
  label_texts[count] = g_strdup_printf ("ALL (%u)", all);
  count++;

  if (self->pack != NULL)
    {
      for (guint g = 0; g < self->pack->groups->len && count < 62; g++)
        {
          CnPackGroup *group = g_ptr_array_index (self->pack->groups, g);
          guint group_count = GPOINTER_TO_UINT (
            g_hash_table_lookup (counts, group->id));

          if (group_count == 0)
            continue;

          const gchar *chip_label = group_chip_label (group->id);
          gchar *upper = chip_label != NULL ? g_strdup (chip_label)
                                            : g_utf8_strup (group->name != NULL
                                                              ? group->name
                                                              : group->id,
                                                            -1);
          ids[count] = group->id;
          label_texts[count] = g_strdup_printf ("%s (%u)", upper, group_count);
          g_free (upper);
          count++;
        }
    }

  ids[count] = "violations";
  label_texts[count] = g_strdup_printf ("VIOLATIONS (%u)", violations);
  count++;

  for (guint i = 0; i < count; i++)
    {
      GtkWidget *chip = gtk_button_new_with_label (label_texts[i]);
      GtkStyleContext *context = gtk_widget_get_style_context (chip);
      gtk_style_context_add_class (context, "cn-filter-chip");

      if (g_strcmp0 (ids[i], "violations") == 0)
        gtk_style_context_add_class (context, "cn-filter-chip-violation");
      if (g_strcmp0 (self->registry_filter, ids[i]) == 0)
        gtk_style_context_add_class (context, "cn-filter-chip-active");

      g_object_set_data_full (G_OBJECT (chip), "filter-id", g_strdup (ids[i]),
                              g_free);
      g_signal_connect (chip, "clicked",
                        G_CALLBACK (on_registry_chip_clicked), self);
      gtk_box_pack_start (GTK_BOX (self->registry_chips_box), chip, FALSE,
                          FALSE, 0);
      gtk_widget_show_all (chip);
      g_free (label_texts[i]);
    }

  g_string_free (labels, TRUE);
  g_hash_table_destroy (counts);
}

static GtkWidget *
build_registry_page (CnWindow *self)
{
  self->registry_filter = g_strdup ("all");

  GtkWidget *layout = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  gtk_style_context_add_class (gtk_widget_get_style_context (layout),
                               "cn-registry-layout");

  /* --- centre: package registry ---------------------------------------- */
  GtkWidget *center = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
  gtk_style_context_add_class (gtk_widget_get_style_context (center),
                               "cn-panel");
  gtk_style_context_add_class (gtk_widget_get_style_context (center),
                               "cn-registry-panel");
  gtk_widget_set_hexpand (center, TRUE);

  gtk_box_pack_start (GTK_BOX (center), make_title ("PACKAGE REGISTRY"),
                      FALSE, FALSE, 0);

  self->registry_search = gtk_search_entry_new ();
  gtk_entry_set_placeholder_text (GTK_ENTRY (self->registry_search),
                                  "Filter deployed packages, tags, hashes...");
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->registry_search), "cn-registry-search");
  g_signal_connect (self->registry_search, "search-changed",
                    G_CALLBACK (on_registry_search_changed), self);
  gtk_box_pack_start (GTK_BOX (center), self->registry_search, FALSE, FALSE, 0);

  GtkWidget *chips_scroll = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (chips_scroll),
                                  GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
  gtk_scrolled_window_set_overlay_scrolling (GTK_SCROLLED_WINDOW (chips_scroll),
                                             FALSE);
  gtk_widget_set_size_request (chips_scroll, -1, 30);
  gtk_style_context_add_class (gtk_widget_get_style_context (chips_scroll),
                               "cn-chip-scroll");
  self->registry_chips_box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_container_add (GTK_CONTAINER (chips_scroll), self->registry_chips_box);
  gtk_box_pack_start (GTK_BOX (center), chips_scroll, FALSE, FALSE, 0);

  /* Table header. */
  GtkWidget *table = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_style_context_add_class (gtk_widget_get_style_context (table),
                               "cn-registry-table");
  GtkWidget *header = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_style_context_add_class (gtk_widget_get_style_context (header),
                               "cn-table-header");
  GtkWidget *head_name = make_table_column_label ("PACKAGE NAME", 0);
  GtkWidget *head_version = make_table_column_label ("VERSION", 58);
  GtkWidget *head_class = make_table_column_label ("CLASSIFICATION", 104);
  GtkWidget *head_status = make_table_column_label ("STATUS", 124);
  GtkWidget *head_actions = make_table_column_label ("ACTIONS", 150);
  gtk_box_pack_start (GTK_BOX (header), head_name, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (header), head_version, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (header), head_class, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (header), head_status, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (header), head_actions, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (table), header, FALSE, FALSE, 0);

  self->registry_list = gtk_list_box_new ();
  gtk_list_box_set_selection_mode (GTK_LIST_BOX (self->registry_list),
                                   GTK_SELECTION_SINGLE);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->registry_list),
                               "cn-registry-list");
  g_signal_connect (self->registry_list, "row-selected",
                    G_CALLBACK (on_registry_row_selected), self);
  self->registry_empty_label = gtk_label_new (
    "NO PACKAGES MATCH THE CURRENT TACTICAL FILTER");
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->registry_empty_label),
    "cn-registry-empty");
  gtk_widget_show (self->registry_empty_label);
  gtk_list_box_set_placeholder (GTK_LIST_BOX (self->registry_list),
                                self->registry_empty_label);

  GtkWidget *scroll = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll),
                                  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_style_context_add_class (gtk_widget_get_style_context (scroll),
                               "cn-registry-scroll");
  gtk_widget_set_vexpand (scroll, TRUE);
  gtk_container_add (GTK_CONTAINER (scroll), self->registry_list);
  gtk_box_pack_start (GTK_BOX (table), scroll, TRUE, TRUE, 0);

  gtk_box_pack_start (GTK_BOX (center), table, TRUE, TRUE, 0);

  /* --- right: case file ------------------------------------------------ */
  GtkWidget *right = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
  gtk_style_context_add_class (gtk_widget_get_style_context (right),
                               "cn-panel");
  gtk_style_context_add_class (gtk_widget_get_style_context (right),
                               "cn-case-panel");
  gtk_widget_set_size_request (right, 286, -1);

  GtkWidget *case_header = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *case_icon = gtk_image_new_from_icon_name (
    "dialog-warning-symbolic", GTK_ICON_SIZE_MENU);
  GtkWidget *case_title = gtk_label_new ("CASE FILE // COMPATIBILITY REPORT");
  gtk_label_set_xalign (GTK_LABEL (case_title), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (case_title),
                               "cn-panel-title");
  gtk_box_pack_start (GTK_BOX (case_header), case_icon, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (case_header), case_title, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (right), case_header, FALSE, FALSE, 0);

  GtkWidget *case_file = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
  gtk_style_context_add_class (gtk_widget_get_style_context (case_file),
                               "cn-case-file");

  self->lbl_case_name = gtk_label_new ("No package selected");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_case_name), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_case_name), TRUE);
  gtk_label_set_ellipsize (GTK_LABEL (self->lbl_case_name),
                           PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars (GTK_LABEL (self->lbl_case_name), 30);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->lbl_case_name),
                               "cn-case-name");

  self->lbl_case_meta = gtk_label_new (
    "Select a package from the registry to inspect its compatibility "
    "report.");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_case_meta), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_case_meta), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (self->lbl_case_meta), 36);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->lbl_case_meta),
                               "cn-case-meta");

  self->case_schematic = gtk_drawing_area_new ();
  gtk_widget_set_size_request (self->case_schematic, 248, 126);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->case_schematic),
                               "cn-schematic");
  g_signal_connect (self->case_schematic, "draw",
                    G_CALLBACK (on_case_schematic_draw), self);

  gtk_box_pack_start (GTK_BOX (case_file), self->lbl_case_name, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (case_file), self->lbl_case_meta, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (case_file), self->case_schematic, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (right), case_file, FALSE, FALSE, 0);

  self->case_report_card = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->case_report_card),
                               "cn-case-neutral-card");

  self->lbl_case_conflict_title = gtk_label_new ("AWAITING SELECTION");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_case_conflict_title), 0.0f);
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->lbl_case_conflict_title),
    "cn-case-report-title");

  self->lbl_case_conflict_desc = gtk_label_new (
    "Compatibility and deployment diagnostics appear here.");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_case_conflict_desc), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_case_conflict_desc), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (self->lbl_case_conflict_desc), 38);
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->lbl_case_conflict_desc),
    "cn-case-report-desc");

  self->lbl_case_conflict_files = gtk_label_new ("");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_case_conflict_files), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_case_conflict_files), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (self->lbl_case_conflict_files), 40);
  gtk_label_set_selectable (GTK_LABEL (self->lbl_case_conflict_files), TRUE);
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->lbl_case_conflict_files),
    "cn-case-report-files");

  gtk_box_pack_start (GTK_BOX (self->case_report_card),
                      self->lbl_case_conflict_title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (self->case_report_card),
                      self->lbl_case_conflict_desc, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (self->case_report_card),
                      self->lbl_case_conflict_files, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (right), self->case_report_card, FALSE, FALSE, 0);

  GtkWidget *case_actions = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
  gtk_style_context_add_class (gtk_widget_get_style_context (case_actions),
                               "cn-case-actions");

  self->btn_case_resolve = gtk_button_new_with_label ("[ RESOLVE VIOLATION ]");
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->btn_case_resolve),
    "suggested-action");
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->btn_case_resolve), "cn-case-primary");
  g_signal_connect (self->btn_case_resolve, "clicked",
                    G_CALLBACK (on_case_resolve_clicked), self);

  self->btn_case_load_order = gtk_button_new_with_label (
    "[ MANAGE LOAD ORDER SEQUENCE ]");
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->btn_case_load_order), "cn-case-button");
  g_signal_connect (self->btn_case_load_order, "clicked",
                    G_CALLBACK (on_case_load_order_clicked), self);

  self->btn_case_open_dir = gtk_button_new_with_label (
    "[ OPEN DIRECTORY IN FILE EXPLORER ]");
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->btn_case_open_dir), "cn-case-button");
  g_signal_connect (self->btn_case_open_dir, "clicked",
                    G_CALLBACK (on_case_open_dir_clicked), self);

  gtk_box_pack_start (GTK_BOX (case_actions), self->btn_case_resolve, FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (case_actions), self->btn_case_load_order,
                      FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (case_actions), self->btn_case_open_dir, FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (right), case_actions, FALSE, FALSE, 0);

  self->lbl_case_footer = gtk_label_new (
    "SYSTEM INTEGRITY: 100% · CONFLICTS: 0 · SCAN TIME: --:--:--");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_case_footer), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_case_footer), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (self->lbl_case_footer), 40);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->lbl_case_footer),
                               "cn-case-footer");
  gtk_box_pack_end (GTK_BOX (right), self->lbl_case_footer, FALSE, FALSE, 0);

  gtk_box_pack_start (GTK_BOX (layout), center, TRUE, TRUE, 0);
  gtk_box_pack_start (GTK_BOX (layout), right, FALSE, FALSE, 0);
  return layout;
}

static void
refresh_registry_view (CnWindow *self)
{
  rebuild_registry_model (self);
  rebuild_registry_chips (self);
  registry_apply_filters (self);
  update_tactical_status (self);
  update_case_file (self);
}

/* ------------------------------------------------------------------------- */
/* Precinct logs                                                             */
/* ------------------------------------------------------------------------- */

static void
load_log_tail (CnWindow *self)
{
  if (self->log_text_view == NULL)
    return;

  const gchar *path = cn_log_path ();

  if (self->lbl_log_path != NULL)
    gtk_label_set_text (GTK_LABEL (self->lbl_log_path),
                        path != NULL ? path : "(log not initialised)");

  gchar *contents = NULL;
  gsize length = 0;
  GtkTextBuffer *buffer = gtk_text_view_get_buffer (
    GTK_TEXT_VIEW (self->log_text_view));

  if (path != NULL && g_file_get_contents (path, &contents, &length, NULL) &&
      contents != NULL)
    {
      const gsize limit = 96 * 1024;
      const gchar *start = contents;

      if (length > limit)
        {
          start = contents + length - limit;
          const gchar *newline = strchr (start, '\n');

          if (newline != NULL)
            start = newline + 1;
        }

      gchar *text = g_strdup (start);
      g_free (contents);

      if (!g_utf8_validate (text, -1, NULL))
        {
          gchar *valid = g_utf8_make_valid (text, -1);
          g_free (text);
          text = valid;
        }

      gtk_text_buffer_set_text (buffer, text, -1);
      g_free (text);
    }
  else
    {
      gtk_text_buffer_set_text (
        buffer, "No log file has been written yet.\n", -1);
    }

  GtkTextIter end;
  gtk_text_buffer_get_end_iter (buffer, &end);
  gtk_text_view_scroll_to_iter (GTK_TEXT_VIEW (self->log_text_view), &end,
                                0.0, FALSE, 0.0, 0.0);
}

static void
on_log_refresh_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;
  g_info ("UI action: refresh precinct logs");
  load_log_tail (self);
}

static void
on_log_open_clicked (GtkButton *button, CnWindow *self)
{
  (void) button;
  g_info ("UI action: open log file from precinct logs");
  GError *error = NULL;

  if (!cn_log_open_file (&error))
    {
      show_message (self, GTK_MESSAGE_WARNING, "Cannot open the log file",
                    error != NULL ? error->message
                                  : "No log file is available.");
      g_clear_error (&error);
    }
}

static GtkWidget *
build_logs_page (CnWindow *self)
{
  GtkWidget *box = make_page_box ();

  gtk_box_pack_start (GTK_BOX (box), make_title ("PRECINCT LOGS"), FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box),
                      make_subtitle ("Rotating action, deployment, store and "
                                     "diagnostic log for NCPD. The newest "
                                     "entries are shown below; the full file is "
                                     "mirrored to stderr and kept under the "
                                     "user state directory."),
                      FALSE, FALSE, 0);

  GtkWidget *toolbar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *refresh = gtk_button_new_with_label ("[ REFRESH LOG ]");
  gtk_style_context_add_class (gtk_widget_get_style_context (refresh),
                               "suggested-action");
  g_signal_connect (refresh, "clicked", G_CALLBACK (on_log_refresh_clicked), self);
  GtkWidget *open = gtk_button_new_with_label ("[ OPEN LOG FILE ]");
  g_signal_connect (open, "clicked", G_CALLBACK (on_log_open_clicked), self);
  self->lbl_log_path = gtk_label_new ("");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_log_path), 0.0f);
  gtk_label_set_ellipsize (GTK_LABEL (self->lbl_log_path), PANGO_ELLIPSIZE_MIDDLE);
  gtk_label_set_selectable (GTK_LABEL (self->lbl_log_path), TRUE);
  gtk_widget_set_hexpand (self->lbl_log_path, TRUE);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->lbl_log_path),
                               "cn-mono");
  gtk_box_pack_start (GTK_BOX (toolbar), refresh, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (toolbar), open, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (toolbar), self->lbl_log_path, TRUE, TRUE, 0);

  self->log_text_view = gtk_text_view_new ();
  gtk_text_view_set_editable (GTK_TEXT_VIEW (self->log_text_view), FALSE);
  gtk_text_view_set_cursor_visible (GTK_TEXT_VIEW (self->log_text_view), FALSE);
  gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (self->log_text_view),
                               GTK_WRAP_NONE);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->log_text_view),
                               "cn-log-view");
  gtk_widget_set_vexpand (self->log_text_view, TRUE);

  GtkWidget *scroll = make_framed_scroll (self->log_text_view);
  gtk_box_pack_start (GTK_BOX (box), toolbar, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (box), scroll, TRUE, TRUE, 0);
  return box;
}

static GtkWidget *
make_nav_header (const gchar *text)
{
  GtkWidget *row = gtk_list_box_row_new ();
  GtkWidget *label = gtk_label_new (text);

  gtk_label_set_xalign (GTK_LABEL (label), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (label),
                               "cn-nav-header");
  gtk_list_box_row_set_selectable (GTK_LIST_BOX_ROW (row), FALSE);
  gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (row), FALSE);
  gtk_container_add (GTK_CONTAINER (row), label);
  return row;
}

static GtkWidget *
make_nav_row (const gchar *icon_name,
              const gchar *text,
              const gchar *page,
              GtkWidget **label_out)
{
  GtkWidget *row = gtk_list_box_row_new ();
  GtkWidget *hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
  GtkWidget *marker = gtk_label_new ("▸");
  GtkWidget *label = gtk_label_new (text);

  gtk_style_context_add_class (gtk_widget_get_style_context (row),
                               "cn-nav-row");
  gtk_style_context_add_class (gtk_widget_get_style_context (hbox),
                               "cn-nav-row-content");
  gtk_style_context_add_class (gtk_widget_get_style_context (marker),
                               "cn-nav-marker");
  gtk_label_set_xalign (GTK_LABEL (label), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (label),
                               "cn-nav-label");
  gtk_widget_set_tooltip_text (row, icon_name);

  gtk_box_pack_start (GTK_BOX (hbox), marker, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (hbox), label, TRUE, TRUE, 0);
  gtk_container_add (GTK_CONTAINER (row), hbox);
  g_object_set_data_full (G_OBJECT (row), "page-name", g_strdup (page), g_free);

  if (label_out != NULL)
    *label_out = label;

  return row;
}

static void
on_nav_activated (GtkListBox *list, GtkListBoxRow *row, CnWindow *self)
{
  (void) list;

  const gchar *page = g_object_get_data (G_OBJECT (row), "page-name");

  if (page != NULL)
    {
      g_info ("UI action: navigate to %s", page);
      gtk_stack_set_visible_child_name (GTK_STACK (self->stack), page);
    }
}

static void
on_stack_visible_child_changed (GObject *object, GParamSpec *pspec,
                                CnWindow *self)
{
  (void) object;
  (void) pspec;

  const gchar *page = gtk_stack_get_visible_child_name (GTK_STACK (self->stack));

  if (page != NULL)
    g_info ("UI page: %s", page);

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

  if (g_strcmp0 (page, "logs") == 0)
    load_log_tail (self);
}

static GtkWidget *
build_sidebar (CnWindow *self)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_style_context_add_class (gtk_widget_get_style_context (box),
                               "cn-sidebar");
  gtk_widget_set_size_request (box, 218, -1);

  self->sidebar_list = gtk_list_box_new ();
  gtk_list_box_set_selection_mode (GTK_LIST_BOX (self->sidebar_list),
                                   GTK_SELECTION_SINGLE);
  gtk_style_context_add_class (gtk_widget_get_style_context (self->sidebar_list),
                               "cn-nav-list");
  g_signal_connect (self->sidebar_list, "row-activated",
                    G_CALLBACK (on_nav_activated), self);

  const struct
  {
    const gchar *text;
    const gchar *page;
    const gchar *icon;
    gboolean is_compat;
  } primary_nav[] = {
    { "PACKAGE REGISTRY", "registry", "view-list-symbolic", FALSE },
    { "LOAD ORDER // SEQUENCE", "mods", "view-sort-ascending-symbolic", FALSE },
    { "COMPATIBILITY SCAN [0]", "updates", "dialog-warning-symbolic", TRUE },
    { "QUARANTINE / CONFLICTS", "files", "user-trash-symbolic", FALSE },
    { "PRECINCT LOGS", "logs", "utilities-terminal-symbolic", FALSE },
    { "SYSTEM SETTINGS", "settings", "emblem-system-symbolic", FALSE },
  };

  gtk_container_add (GTK_CONTAINER (self->sidebar_list),
                     make_nav_header ("TACTICAL REGISTRY // MENU"));

  for (guint i = 0; i < G_N_ELEMENTS (primary_nav); i++)
    {
      GtkWidget *label = NULL;
      GtkWidget *row = make_nav_row (primary_nav[i].icon,
                                     primary_nav[i].text,
                                     primary_nav[i].page,
                                     primary_nav[i].is_compat ? &label : NULL);

      if (primary_nav[i].is_compat)
        self->lbl_nav_compat = label;

      gtk_container_add (GTK_CONTAINER (self->sidebar_list), row);
    }

  gtk_container_add (GTK_CONTAINER (self->sidebar_list),
                     make_nav_header ("AUXILIARY SYSTEMS"));

  const struct
  {
    const gchar *text;
    const gchar *page;
    const gchar *icon;
  } secondary_nav[] = {
    { "NEXUS STORE", "store", "system-software-install-symbolic" },
    { "DOWNLOAD QUEUE", "downloads", "folder-download-symbolic" },
    { "PLAYSTYLE PROFILES", "profiles", "system-users-symbolic" },
    { "ENVIRONMENT // DASHBOARD", "dashboard", "go-home-symbolic" },
  };

  for (guint i = 0; i < G_N_ELEMENTS (secondary_nav); i++)
    gtk_container_add (GTK_CONTAINER (self->sidebar_list),
                       make_nav_row (secondary_nav[i].icon,
                                     secondary_nav[i].text,
                                     secondary_nav[i].page, NULL));

  GtkWidget *nav_scroll = gtk_scrolled_window_new (NULL, NULL);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (nav_scroll),
                                  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_overlay_scrolling (GTK_SCROLLED_WINDOW (nav_scroll),
                                             TRUE);
  gtk_container_add (GTK_CONTAINER (nav_scroll), self->sidebar_list);
  gtk_style_context_add_class (gtk_widget_get_style_context (nav_scroll),
                               "cn-nav-scroll");
  gtk_box_pack_start (GTK_BOX (box), nav_scroll, TRUE, TRUE, 0);

  /* Footer: core modules status. */
  GtkWidget *core_card = gtk_box_new (GTK_ORIENTATION_VERTICAL, 5);
  gtk_style_context_add_class (gtk_widget_get_style_context (core_card),
                               "cn-core-card");
  gtk_widget_set_margin_start (core_card, 12);
  gtk_widget_set_margin_end (core_card, 12);
  gtk_widget_set_margin_top (core_card, 8);
  gtk_widget_set_margin_bottom (core_card, 12);

  GtkWidget *core_title = gtk_label_new ("CORE MODULES");
  gtk_label_set_xalign (GTK_LABEL (core_title), 0.0f);
  gtk_style_context_add_class (gtk_widget_get_style_context (core_title),
                               "cn-core-title");

  self->lbl_core_modules = gtk_label_new ("Scanning runtime modules…");
  gtk_label_set_xalign (GTK_LABEL (self->lbl_core_modules), 0.0f);
  gtk_label_set_line_wrap (GTK_LABEL (self->lbl_core_modules), TRUE);
  gtk_label_set_max_width_chars (GTK_LABEL (self->lbl_core_modules), 29);
  gtk_style_context_add_class (gtk_widget_get_style_context (
                                 self->lbl_core_modules), "cn-core-modules");

  self->lbl_side_account = gtk_label_new ("NEXUS · SIGNED OUT");
  gtk_style_context_add_class (gtk_widget_get_style_context (
                                 self->lbl_side_account), "cn-pill");
  gtk_style_context_add_class (gtk_widget_get_style_context (
                                 self->lbl_side_account), "cn-pill-warn");
  gtk_widget_set_halign (self->lbl_side_account, GTK_ALIGN_START);

  GtkWidget *version = gtk_label_new ("NCPD // v" CN_VERSION " · GTK3");
  gtk_style_context_add_class (gtk_widget_get_style_context (version),
                               "cn-brand-sub");
  gtk_widget_set_halign (version, GTK_ALIGN_START);

  gtk_box_pack_start (GTK_BOX (core_card), core_title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (core_card), self->lbl_core_modules, FALSE, FALSE,
                      0);
  gtk_box_pack_start (GTK_BOX (core_card), self->lbl_side_account, FALSE, FALSE,
                      4);
  gtk_box_pack_start (GTK_BOX (core_card), version, FALSE, FALSE, 0);
  gtk_box_pack_end (GTK_BOX (box), core_card, FALSE, FALSE, 0);

  return box;
}

static GtkWidget *
make_header_chip (const gchar *text, const gchar *extra_class)
{
  GtkWidget *label = gtk_label_new (text);

  gtk_widget_set_valign (label, GTK_ALIGN_CENTER);
  gtk_style_context_add_class (gtk_widget_get_style_context (label),
                               "cn-chip");
  if (extra_class != NULL)
    gtk_style_context_add_class (gtk_widget_get_style_context (label),
                                 extra_class);
  return label;
}

static GtkWidget *
build_tactical_header (CnWindow *self)
{
  GtkWidget *header = gtk_header_bar_new ();
  gtk_header_bar_set_show_close_button (GTK_HEADER_BAR (header), TRUE);
  gtk_style_context_add_class (gtk_widget_get_style_context (header),
                               "cn-headerbar");

  GtkWidget *bar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_style_context_add_class (gtk_widget_get_style_context (bar),
                               "cn-topbar");

  gchar *logo_path = cn_theme_icon_path ();
  GtkWidget *logo = NULL;

  if (logo_path != NULL)
    {
      GdkPixbuf *pixbuf = gdk_pixbuf_new_from_file_at_scale (
        logo_path, 38, 38, TRUE, NULL);

      if (pixbuf != NULL)
        {
          logo = gtk_image_new_from_pixbuf (pixbuf);
          g_object_unref (pixbuf);
        }
    }

  if (logo == NULL)
    {
      logo = gtk_image_new_from_icon_name ("applications-games-symbolic",
                                           GTK_ICON_SIZE_DND);
      gtk_style_context_add_class (gtk_widget_get_style_context (logo),
                                   "cn-logo");
    }
  else
    {
      gtk_style_context_add_class (gtk_widget_get_style_context (logo),
                                   "cn-header-logo");
    }

  g_free (logo_path);

  GtkWidget *brand_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *title = gtk_label_new (
    "NCPD // NIGHT CITY PACKAGE DISTRIBUTOR");
  gchar *sub_text = g_strdup_printf (
    "v%s // DEPLOYMENT & COMPATIBILITY PROTOCOL", CN_VERSION);
  GtkWidget *subtitle = gtk_label_new (sub_text);
  g_free (sub_text);

  gtk_label_set_xalign (GTK_LABEL (title), 0.0f);
  gtk_label_set_xalign (GTK_LABEL (subtitle), 0.0f);
  gtk_label_set_ellipsize (GTK_LABEL (title), PANGO_ELLIPSIZE_END);
  gtk_label_set_ellipsize (GTK_LABEL (subtitle), PANGO_ELLIPSIZE_END);
  gtk_style_context_add_class (gtk_widget_get_style_context (title),
                               "cn-header-title");
  gtk_style_context_add_class (gtk_widget_get_style_context (subtitle),
                               "cn-header-sub");
  gtk_box_pack_start (GTK_BOX (brand_box), title, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (brand_box), subtitle, FALSE, FALSE, 0);
  gtk_widget_set_size_request (brand_box, 300, -1);
  gtk_widget_set_valign (logo, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (brand_box, GTK_ALIGN_CENTER);

  GtkWidget *chips = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_style_context_add_class (gtk_widget_get_style_context (chips),
                               "cn-chip-row");

  GtkWidget *chip_precinct = make_header_chip (
    "PRECINCT: NIGHT CITY (DISTRICT 04)", NULL);
  self->lbl_chip_target = make_header_chip (
    "TARGET: Cyberpunk 2077 (SCANNING…)", NULL);
  self->lbl_chip_packages = make_header_chip ("PACKAGES: 0 DEPLOYED", NULL);
  self->lbl_chip_inactive = make_header_chip ("INACTIVE: 0", NULL);
  self->lbl_chip_violations = make_header_chip ("VIOLATIONS: 0 DETECTED",
                                                "cn-chip-bad");

  gtk_box_pack_start (GTK_BOX (chips), chip_precinct, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (chips), self->lbl_chip_target, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (chips), self->lbl_chip_packages, FALSE, FALSE,
                      0);
  gtk_box_pack_start (GTK_BOX (chips), self->lbl_chip_inactive, FALSE, FALSE,
                      0);
  gtk_box_pack_start (GTK_BOX (chips), self->lbl_chip_violations, FALSE, FALSE,
                      0);

  gtk_widget_set_valign (chips, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (bar, GTK_ALIGN_CENTER);
  gtk_box_pack_start (GTK_BOX (bar), logo, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (bar), brand_box, FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (bar), chips, FALSE, FALSE, 0);
  gtk_header_bar_pack_start (GTK_HEADER_BAR (header), bar);

  self->btn_deploy_launch = gtk_button_new_with_label (
    "[ DEPLOY & LAUNCH GAME ]");
  gtk_widget_set_valign (self->btn_deploy_launch, GTK_ALIGN_CENTER);
  gtk_style_context_add_class (
    gtk_widget_get_style_context (self->btn_deploy_launch), "cn-deploy-cta");
  gtk_widget_set_tooltip_text (self->btn_deploy_launch,
                               "Apply the current load order and launch "
                               "Cyberpunk 2077");
  g_signal_connect (self->btn_deploy_launch, "clicked",
                    G_CALLBACK (on_deploy_and_launch_clicked), self);
  gtk_header_bar_pack_end (GTK_HEADER_BAR (header), self->btn_deploy_launch);

  GtkWidget *settings_button = gtk_button_new_from_icon_name (
    "emblem-system-symbolic", GTK_ICON_SIZE_BUTTON);
  gtk_widget_set_valign (settings_button, GTK_ALIGN_CENTER);
  gtk_style_context_add_class (gtk_widget_get_style_context (settings_button),
                               "cn-header-button");
  gtk_widget_set_tooltip_text (settings_button, "System settings");
  g_signal_connect_swapped (settings_button, "clicked",
                            G_CALLBACK (open_settings_page), self);
  gtk_header_bar_pack_end (GTK_HEADER_BAR (header), settings_button);

  GtkWidget *refresh = gtk_button_new_from_icon_name ("view-refresh-symbolic",
                                                      GTK_ICON_SIZE_BUTTON);
  gtk_widget_set_valign (refresh, GTK_ALIGN_CENTER);
  gtk_style_context_add_class (gtk_widget_get_style_context (refresh),
                               "cn-header-button");
  gtk_widget_set_tooltip_text (refresh, "Rescan Steam, game files and mods");
  g_signal_connect_swapped (refresh, "clicked", G_CALLBACK (refresh_data), self);
  gtk_header_bar_pack_end (GTK_HEADER_BAR (header), refresh);

  return header;
}

static void
cn_window_init (CnWindow *self)
{
  gtk_window_set_default_size (GTK_WINDOW (self), 1360, 840);
  gtk_window_set_title (GTK_WINDOW (self),
                        "NCPD // Night City Package Distributor");
  gchar *window_icon = cn_theme_icon_path ();
  GError *icon_error = NULL;

  if (window_icon == NULL ||
      !gtk_window_set_icon_from_file (GTK_WINDOW (self), window_icon,
                                      &icon_error))
    {
      g_clear_error (&icon_error);
      gtk_window_set_icon_name (GTK_WINDOW (self),
                                "io.github._0pl1v10n.NCPD");
    }

  g_free (window_icon);

  GtkWidget *header = build_tactical_header (self);
  gtk_window_set_titlebar (GTK_WINDOW (self), header);

  /* Load persisted store preferences before the store widgets are built. */
  CnSettings *initial_settings = cn_settings_load ();

  if (initial_settings != NULL)
    {
      guint page_size = initial_settings->store_page_size;

      if (page_size < CN_SETTINGS_MIN_STORE_PAGE_SIZE ||
          page_size > CN_SETTINGS_MAX_STORE_PAGE_SIZE)
        page_size = CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE;

      self->store_page_size = page_size;
      self->store_hide_adult = initial_settings->hide_adult;
      cn_settings_free (initial_settings);
    }
  else
    {
      self->store_page_size = CN_SETTINGS_DEFAULT_STORE_PAGE_SIZE;
      self->store_hide_adult = TRUE;
    }

  self->stack = gtk_stack_new ();
  gtk_stack_set_transition_type (GTK_STACK (self->stack),
                                 GTK_STACK_TRANSITION_TYPE_SLIDE_LEFT_RIGHT);
  gtk_stack_set_transition_duration (GTK_STACK (self->stack), 160);
  g_signal_connect (self->stack, "notify::visible-child",
                    G_CALLBACK (on_stack_visible_child_changed), self);

  GtkWidget *root = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_style_context_add_class (gtk_widget_get_style_context (root),
                               "cn-shell");
  gtk_box_pack_start (GTK_BOX (root), build_sidebar (self), FALSE, FALSE, 0);
  gtk_box_pack_start (GTK_BOX (root), self->stack, TRUE, TRUE, 0);

  GtkWidget *shell = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  gtk_style_context_add_class (gtk_widget_get_style_context (shell),
                               "cn-shell");
  gtk_box_pack_start (GTK_BOX (shell), build_app_update_bar (self), FALSE,
                      FALSE, 0);
  gtk_box_pack_start (GTK_BOX (shell), root, TRUE, TRUE, 0);
  gtk_container_add (GTK_CONTAINER (self), shell);

  gtk_stack_add_titled (GTK_STACK (self->stack), build_registry_page (self),
                        "registry", "Package Registry");
  gtk_stack_add_titled (GTK_STACK (self->stack),
                        make_page_scroll (build_dashboard (self)),
                        "dashboard", "Environment");
  gtk_stack_add_titled (GTK_STACK (self->stack), build_mods (self),
                        "mods", "Load Order");
  gtk_stack_add_titled (GTK_STACK (self->stack), build_store (self),
                        "store", "Nexus Store");
  gtk_stack_add_titled (GTK_STACK (self->stack), build_files (self),
                        "files", "Quarantine");
  gtk_stack_add_titled (GTK_STACK (self->stack),
                        make_page_scroll (build_updates (self)),
                        "updates", "Compatibility Scan");
  gtk_stack_add_titled (GTK_STACK (self->stack),
                        make_page_scroll (build_profiles (self)),
                        "profiles", "Playstyle Profiles");
  gtk_stack_add_titled (GTK_STACK (self->stack), build_downloads (self),
                        "downloads", "Downloads");
  gtk_stack_add_titled (GTK_STACK (self->stack),
                        make_page_scroll (build_settings (self)),
                        "settings", "Settings");
  gtk_stack_add_titled (GTK_STACK (self->stack), build_logs_page (self),
                        "logs", "Precinct Logs");

  gtk_stack_set_visible_child_name (GTK_STACK (self->stack), "registry");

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
