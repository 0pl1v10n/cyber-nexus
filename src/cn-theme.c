#include "cn-theme.h"

#include "cn-util.h"
#include "config.h"

#include <gtk/gtk.h>
#include <glib/gstdio.h>

/* Compact fallback used only when the installed/source stylesheet cannot be
 * found. The full theme lives in data/style.css. */
static const gchar *FALLBACK_CSS =
  "@define-color cn_bg #070c12;\n"
  "@define-color cn_bg_alt #0b121a;\n"
  "@define-color cn_sidebar #0b1118;\n"
  "@define-color cn_panel #0e151d;\n"
  "@define-color cn_card #111922;\n"
  "@define-color cn_card_hi #15212d;\n"
  "@define-color cn_fg #e8f0f7;\n"
  "@define-color cn_dim #9db0c2;\n"
  "@define-color cn_faint #6f8599;\n"
  "@define-color cn_accent #3b82f6;\n"
  "@define-color cn_accent_hi #7cc4ff;\n"
  "@define-color cn_border #1e2c3a;\n"
  "@define-color cn_border_hi #2d4155;\n"
  "@define-color cn_success #4ade9c;\n"
  "@define-color cn_warning #f2c230;\n"
  "@define-color cn_error #ff5f6d;\n"
  "window { background-color: @cn_bg; color: @cn_fg;\n"
  "  font-family: \"Fira Sans Condensed\", \"DejaVu Sans Condensed\", \"Cantarell\", sans-serif;\n"
  "  font-size: 12px; }\n"
  "headerbar { background-image: none; background-color: @cn_bg_alt; color: @cn_fg;\n"
  "  border: none; border-bottom: 1px solid @cn_border; box-shadow: none;\n"
  "  min-height: 66px; padding: 0 8px; }\n"
  ".cn-header-title { font-size: 13px; font-weight: 800; color: #f4f8fc; }\n"
  ".cn-header-sub { font-family: \"DejaVu Sans Mono\", monospace; font-size: 7px;\n"
  "  color: #7e97ad; }\n"
  ".cn-chip { background-color: #101a24; border: 1px solid #26394c;\n"
  "  border-radius: 2px; color: #bfd0df; font-size: 8px; font-weight: 700;\n"
  "  padding: 3px 6px; }\n"
  ".cn-chip-bad { background-color: #38131b; border-color: #7b2a36; color: #ff6b78; }\n"
  ".cn-chip-muted { background-color: #0e161f; border-color: #1e2c3a; color: #7f93a7; }\n"
  "button.cn-deploy-cta { background-image: none; background-color: #f5c22e;\n"
  "  border: 1px solid #ffd75e; border-radius: 3px; color: #0a0f15;\n"
  "  font-size: 10px; font-weight: 800; padding: 8px 13px; min-height: 0; }\n"
  "button.cn-deploy-cta:hover { background-color: #ffd54a; color: #0a0f15; }\n"
  "button.cn-header-button { background-image: none; background-color: #101a24;\n"
  "  border: 1px solid #26394c; border-radius: 2px; color: #b9cbd9;\n"
  "  padding: 5px; min-height: 0; min-width: 0; }\n"
  ".cn-sidebar { background-color: @cn_sidebar; border-right: 1px solid @cn_border; }\n"
  ".cn-sidebar list { background-color: transparent; }\n"
  ".cn-sidebar row { background-color: transparent; border: none; padding: 0;\n"
  "  margin: 0; color: @cn_dim; }\n"
  "list.cn-nav-list row.cn-nav-header { padding: 12px 14px 6px 14px; }\n"
  ".cn-nav-header { font-size: 10px; font-weight: 800; letter-spacing: 0.7px;\n"
  "  color: #9fb2c4; }\n"
  "list.cn-nav-list row.cn-nav-row { background-color: #0e1620;\n"
  "  border: 1px solid #223243; border-radius: 3px; margin: 3px 10px;\n"
  "  padding: 8px 9px; color: #b6c8d8; }\n"
  "list.cn-nav-list row.cn-nav-row:hover { background-color: #122030;\n"
  "  border-color: #36536e; color: #e8f0f7; }\n"
  "list.cn-nav-list row.cn-nav-row:selected { background-color: #163f68;\n"
  "  border-color: #3b82f6; color: #f2f8ff; box-shadow: inset 2px 0 #60a5fa; }\n"
  ".cn-nav-marker { color: #56718a; font-size: 10px; }\n"
  ".cn-nav-label { font-size: 12px; font-weight: 700; }\n"
  ".cn-core-card { background-color: #0d151e; border: 1px solid #223243;\n"
  "  border-radius: 3px; padding: 9px 10px; }\n"
  ".cn-core-title { font-size: 9px; font-weight: 800; color: #9fb2c4; }\n"
  ".cn-core-modules { font-family: \"DejaVu Sans Mono\", monospace; font-size: 8px;\n"
  "  color: #8fa9bf; }\n"
  ".cn-logo { background-color: #163f68; border: 1px solid #3b82f6;\n"
  "  border-radius: 3px; color: #ffffff; padding: 7px; }\n"
  ".cn-brand-logo { border-radius: 3px; }\n"
  ".cn-brand { font-size: 14px; font-weight: 800; color: @cn_fg; }\n"
  ".cn-brand-sub { font-family: \"DejaVu Sans Mono\", monospace; font-size: 8px;\n"
  "  color: @cn_faint; }\n"
  ".cn-page { padding: 16px 18px 18px 18px; }\n"
  ".cn-page-title { font-size: 16px; font-weight: 800; color: @cn_fg; }\n"
  ".cn-section-title { font-size: 9px; font-weight: 800; color: #93a8bc; }\n"
  ".dim-label { color: @cn_dim; }\n"
  ".cn-card { background-color: @cn_card; border: 1px solid @cn_border;\n"
  "  border-radius: 3px; padding: 13px 15px; }\n"
  ".cn-hero { background-image: linear-gradient(115deg, alpha(#3b82f6, 0.16),\n"
  "  alpha(#3b82f6, 0.02) 55%); border-color: #2c4a68; }\n"
  ".cn-hero-title { font-size: 20px; font-weight: 800; }\n"
  ".cn-stat-label { font-size: 9px; font-weight: 800; color: @cn_faint; }\n"
  ".cn-stat-value { font-family: \"DejaVu Sans Mono\", monospace; font-size: 14px;\n"
  "  font-weight: 700; }\n"
  ".cn-notice { font-size: 12px; }\n"
  ".cn-update-bar { background-color: #2a2410; border-bottom: 1px solid #6b5718; }\n"
  ".cn-update-bar label { color: #f5e4a8; }\n"
  ".cn-row-title { font-size: 13px; font-weight: 700; }\n"
  ".cn-pill { border: 1px solid transparent; border-radius: 2px;\n"
  "  padding: 2px 7px; font-size: 8px; font-weight: 800; }\n"
  ".cn-pill-ok { background-color: #0f2f24; border-color: #1f6b4f; color: #4ade9c; }\n"
  ".cn-pill-warn { background-color: #342b10; border-color: #7a621a; color: #f2c230; }\n"
  ".cn-pill-bad { background-color: #45161f; border-color: #8a2c38; color: #ff7b86; }\n"
  ".cn-pill-info { background-color: #112b44; border-color: #2c5d8a; color: #7cc4ff; }\n"
  ".cn-pill-muted { background-color: #141d27; border-color: #2a3a4a; color: #8ea2b6; }\n"
  "button { background-image: none; background-color: #131e29;\n"
  "  border: 1px solid @cn_border_hi; color: @cn_fg; border-radius: 3px;\n"
  "  padding: 6px 12px; min-height: 0; box-shadow: none; }\n"
  "button:hover { background-color: #1a2a3a; border-color: #41607d; }\n"
  "button:disabled { color: alpha(@cn_dim, 0.45); background-color: alpha(@cn_bg_alt, 0.6); }\n"
  "button.suggested-action { background-image: none; background-color: #2563eb;\n"
  "  border: 1px solid #4b8df8; color: #f5f9ff; font-weight: 700; }\n"
  "button.suggested-action:hover { background-color: #3b82f6; }\n"
  "button.cn-play-button { background-image: none; background-color: #16a36a;\n"
  "  border: 1px solid #37d393; color: #f2fff9; font-weight: 700; padding: 8px 22px; }\n"
  "button.cn-play-button:hover { background-color: #1cc07e; }\n"
  "entry { background-color: #0a1118; border: 1px solid #24374a;\n"
  "  border-radius: 3px; padding: 8px 10px; color: @cn_fg; }\n"
  "entry:focus { border-color: #3b82f6; }\n"
  "treeview.view { background-color: @cn_panel; color: @cn_fg; }\n"
  "treeview.view:selected { background-color: #16324f; }\n"
  "treeview.view header button { background-image: none; background-color: #0b131b;\n"
  "  color: #8ea4b8; border: none; border-bottom: 1px solid @cn_border;\n"
  "  border-radius: 0; padding: 7px 9px; font-size: 9px; font-weight: 800; }\n"
  "scrolledwindow.cn-frame { border: 1px solid @cn_border; border-radius: 3px;\n"
  "  background-color: @cn_panel; }\n"
  "list row { border-bottom: 1px solid alpha(@cn_border, 0.55); }\n"
  "list row:selected { background-color: alpha(@cn_accent, 0.10); }\n"
  "scrollbar { background-color: transparent; border: none; }\n"
  "scrollbar slider { background-color: #2a3e52; border-radius: 2px;\n"
  "  min-width: 6px; min-height: 6px; }\n"
  ".cn-registry-layout { padding: 14px 16px 16px 16px; }\n"
  ".cn-panel { background-color: @cn_panel; border: 1px solid @cn_border;\n"
  "  border-radius: 4px; padding: 12px 14px; }\n"
  ".cn-panel-title { font-size: 13px; font-weight: 800; color: @cn_fg; }\n"
  ".cn-registry-search { min-height: 30px; padding: 6px 10px; font-size: 11px; }\n"
  ".cn-filter-chip { background-color: #0f1923; border: 1px solid #26394c;\n"
  "  border-radius: 2px; color: #aebfce; font-size: 8px; font-weight: 800;\n"
  "  padding: 3px 7px; min-height: 0; }\n"
  ".cn-filter-chip.cn-filter-chip-active { background-color: #143a5e;\n"
  "  border-color: #3b82f6; color: #eaf4ff; }\n"
  ".cn-filter-chip.cn-filter-chip-violation { border-color: #6e2632; color: #ff8a94; }\n"
  ".cn-filter-chip.cn-filter-chip-violation.cn-filter-chip-active {\n"
  "  background-color: #4a1821; border-color: #ef4444; color: #ffd7db; }\n"
  ".cn-registry-table { background-color: #0b1219; border: 1px solid @cn_border;\n"
  "  border-radius: 3px; }\n"
  ".cn-table-header { background-color: #0c141c; border-bottom: 1px solid @cn_border;\n"
  "  padding: 7px 10px; }\n"
  ".cn-table-head { font-size: 8px; font-weight: 800; color: #8fa5b9; }\n"
  "list.cn-registry-list { background-color: transparent; }\n"
  "list.cn-registry-list row.cn-registry-row { background-color: transparent;\n"
  "  border: none; border-bottom: 1px solid #16212c;\n"
  "  border-left: 2px solid transparent; border-radius: 0; padding: 9px 9px; }\n"
  "list.cn-registry-list row.cn-registry-row:hover { background-color: #101b27; }\n"
  "list.cn-registry-list row.cn-registry-row:selected { background-color: #132131;\n"
  "  border-left-color: #3b82f6; }\n"
  "list.cn-registry-list row.cn-registry-conflict { background-color: #231218;\n"
  "  border-bottom-color: #3a1c24; }\n"
  "list.cn-registry-list row.cn-registry-conflict:selected { background-color: #30171f;\n"
  "  border-left-color: #ef4444; }\n"
  ".cn-registry-name { font-size: 12px; font-weight: 700; color: #eaf1f8; }\n"
  ".cn-registry-class { font-size: 10px; color: #9fb3c6; }\n"
  ".cn-registry-ok-line { font-size: 9px; color: #4ade9c; }\n"
  ".cn-registry-conflict-line { font-size: 9px; color: #ff7b86; }\n"
  ".cn-registry-update-line { font-size: 9px; color: #f2c230; }\n"
  ".cn-registry-dim-line { font-size: 9px; color: #71869a; }\n"
  ".cn-mono { font-family: \"DejaVu Sans Mono\", monospace; font-size: 9px;\n"
  "  color: #a9bbcc; }\n"
  "button.cn-row-button { background-color: #111c27; border: 1px solid #2e4459;\n"
  "  border-radius: 2px; color: #d7e4f0; font-size: 8px; font-weight: 800;\n"
  "  padding: 3px 7px; min-height: 0; }\n"
  "button.cn-row-button:hover { background-color: #19314a; border-color: #3b82f6; }\n"
  ".cn-registry-action-state { font-size: 7px; font-weight: 700; color: #7f93a7; }\n"
  ".cn-registry-empty { font-size: 10px; color: #71869a; padding: 20px; }\n"
  ".cn-case-file { background-color: #101923; border: 1px solid #223140;\n"
  "  border-radius: 3px; padding: 10px; }\n"
  ".cn-case-name { font-size: 12px; font-weight: 800; color: #f2f7fc; }\n"
  ".cn-case-meta { font-size: 9px; color: #8ea3b7; }\n"
  ".cn-case-neutral-card, .cn-violation-card, .cn-case-ok-card {\n"
  "  border: 1px solid #223140; border-radius: 3px; padding: 9px 10px; }\n"
  ".cn-case-neutral-card { background-color: #101923; }\n"
  ".cn-violation-card { background-color: #2a1219; border-color: #6e2632;\n"
  "  box-shadow: inset 3px 0 #ef4444; }\n"
  ".cn-violation-card .cn-case-report-title { color: #ff6b78; }\n"
  ".cn-case-ok-card { background-color: #0f241d; border-color: #1d5b44;\n"
  "  box-shadow: inset 3px 0 #34d399; }\n"
  ".cn-case-ok-card .cn-case-report-title { color: #5ee6ad; }\n"
  ".cn-case-report-title { font-size: 10px; font-weight: 800; color: #ff6b78; }\n"
  ".cn-case-report-desc { font-size: 9px; color: #c3d2df; }\n"
  ".cn-case-report-files { font-family: \"DejaVu Sans Mono\", monospace;\n"
  "  font-size: 8px; color: #d7e4f0; }\n"
  ".cn-case-actions button { padding: 7px 9px; font-size: 9px; font-weight: 800; }\n"
  ".cn-case-actions button.cn-case-button { background-color: #101a24;\n"
  "  border-color: #2a3b4d; color: #d7e4f0; }\n"
  ".cn-case-actions button.cn-case-button:hover { background-color: #172839;\n"
  "  border-color: #3b82f6; }\n"
  ".cn-case-footer { border-top: 1px solid #1b2937; padding-top: 7px;\n"
  "  margin-top: 4px; font-family: \"DejaVu Sans Mono\", monospace; font-size: 8px;\n"
  "  color: #8ea3b7; }\n"
  ".cn-log-view { font-family: \"DejaVu Sans Mono\", monospace; font-size: 10px;\n"
  "  background-color: #0a1017; color: #b7cadb; }\n"
  ".cn-store-grid { background-color: transparent; padding: 2px; }\n"
  ".cn-store-grid flowboxchild { padding: 4px; background: transparent; }\n"
  ".cn-store-card { background-color: @cn_card; border: 1px solid @cn_border;\n"
  "  border-radius: 4px; padding: 0; min-width: 260px; }\n"
  ".cn-store-grid flowboxchild:hover .cn-store-card { background-color: @cn_card_hi;\n"
  "  border: 1px solid #3b82f6; }\n"
  ".cn-store-thumb { background-color: #0a1017; border-radius: 3px 3px 0 0;\n"
  "  min-height: 158px; color: @cn_faint; }\n"
  ".cn-store-name { font-size: 13px; font-weight: 700; color: @cn_fg; }\n"
  ".cn-store-meta { font-size: 10px; color: @cn_faint; }\n"
  ".cn-store-summary { font-size: 11px; color: @cn_dim; }\n"
  ".cn-store-age { background-color: #45161f; color: #ff7b86; border-radius: 2px;\n"
  "  padding: 1px 5px; font-size: 8px; font-weight: 800; }\n"
  "switch { background-color: #1a2634; border: 1px solid #2e4257;\n"
  "  border-radius: 999px; color: transparent; min-width: 32px; min-height: 16px;\n"
  "  padding: 0; }\n"
  "switch:checked { background-color: #2563eb; border-color: #60a5fa; }\n"
  "switch slider { background-color: #dbeafe; border: 1px solid #1e3a5f;\n"
  "  border-radius: 999px; min-width: 12px; min-height: 12px; margin: 1px; }\n"
  "progressbar trough { background-color: @cn_bg_alt; border-radius: 2px;\n"
  "  min-height: 5px; }\n"
  "progressbar progress { background-image: none; background-color: @cn_accent;\n"
  "  border-radius: 2px; min-height: 5px; }\n";

/* Locate the stylesheet: explicit override, the source tree when running from
 * a checkout, then the installed data directory. */
static gchar *
find_stylesheet (void)
{
  const gchar *env = cn_env_override ("STYLE_FILE");

  if (env != NULL && *env != '\0')
    return g_strdup (env);

  if (g_file_test ("data/style.css", G_FILE_TEST_IS_REGULAR))
    return g_strdup ("data/style.css");

  gchar *installed = g_build_filename (CN_DATADIR, "style.css", NULL);

  if (g_file_test (installed, G_FILE_TEST_IS_REGULAR))
    return installed;

  g_free (installed);
  return NULL;
}

static GtkCssProvider *theme_provider = NULL;

#define CN_ICON_NAME "io.github._0pl1v10n.NCPD"

static gboolean
existing_file (const gchar *path)
{
  return path != NULL && g_file_test (path, G_FILE_TEST_IS_REGULAR);
}

gchar *
cn_theme_icon_path (void)
{
  const gchar *env = cn_env_override ("ICON_FILE");

  if (existing_file (env))
    return g_strdup (env);

  gchar *source = g_build_filename ("data", "icons",
                                    CN_ICON_NAME "-128.png", NULL);

  if (existing_file (source))
    return source;

  g_free (source);

  gchar *share = g_path_get_dirname (CN_DATADIR);
  gchar *installed = g_build_filename (share, "icons", "hicolor", "128x128",
                                       "apps", CN_ICON_NAME ".png", NULL);

  g_free (share);

  if (existing_file (installed))
    return installed;

  g_free (installed);

  /* Running from a build directory: resolve <repo>/data/icons via /proc. */
  gchar *exe = g_file_read_link ("/proc/self/exe", NULL);

  if (exe != NULL)
    {
      gchar *bindir = g_path_get_dirname (exe);
      gchar *builddir = g_path_get_dirname (bindir);
      gchar *candidate = g_build_filename (builddir, "data", "icons",
                                           CN_ICON_NAME "-128.png", NULL);

      g_free (builddir);
      g_free (bindir);
      g_free (exe);

      if (existing_file (candidate))
        return candidate;

      g_free (candidate);
    }

  return NULL;
}

void
cn_theme_init (void)
{
  GdkScreen *screen = gdk_screen_get_default ();

  if (screen == NULL)
    {
      g_warning ("No GDK screen; theme disabled");
      return;
    }

  theme_provider = gtk_css_provider_new ();

  gchar *stylesheet = find_stylesheet ();
  GError *css_error = NULL;

  if (stylesheet != NULL)
    gtk_css_provider_load_from_path (theme_provider, stylesheet, &css_error);
  else
    gtk_css_provider_load_from_data (theme_provider, FALLBACK_CSS, -1,
                                    &css_error);

  if (css_error != NULL)
    {
      g_warning ("Failed to load stylesheet: %s", css_error->message);
      g_clear_error (&css_error);
      gtk_css_provider_load_from_data (theme_provider, FALLBACK_CSS, -1, NULL);
    }

  g_free (stylesheet);

  gtk_style_context_add_provider_for_screen (
    screen, GTK_STYLE_PROVIDER (theme_provider),
    GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

void
cn_theme_shutdown (void)
{
  g_clear_object (&theme_provider);
}
