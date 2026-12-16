#include "cn-theme.h"

#include "config.h"

#include <gtk/gtk.h>
#include <glib/gstdio.h>

/* Compact fallback used only when the installed/source stylesheet cannot be
 * found. The full theme lives in data/style.css. */
static const gchar *FALLBACK_CSS =
  "@define-color cn_bg #0e1015;\n"
  "@define-color cn_bg_alt #12141b;\n"
  "@define-color cn_sidebar #101218;\n"
  "@define-color cn_card #171a22;\n"
  "@define-color cn_fg #e9ecf3;\n"
  "@define-color cn_dim #9aa3b4;\n"
  "@define-color cn_faint #6f788a;\n"
  "@define-color cn_accent #8b9dff;\n"
  "@define-color cn_border #262b36;\n"
  "@define-color cn_success #62d69b;\n"
  "@define-color cn_warning #e6b86c;\n"
  "@define-color cn_error #f27c86;\n"
  "window { background-color: @cn_bg; color: @cn_fg;\n"
  "  font-family: \"Inter\", \"Cantarell\", \"Noto Sans\", sans-serif;\n"
  "  font-size: 14px; }\n"
  "headerbar { background-image: linear-gradient(to bottom, #14171f, #101219);\n"
  "  color: @cn_fg; border-bottom: 1px solid @cn_border; min-height: 54px; }\n"
  ".cn-header-title { font-size: 15px; font-weight: 700; }\n"
  ".cn-header-sub { font-size: 11px; color: @cn_faint; }\n"
  ".cn-sidebar { background-color: @cn_sidebar;\n"
  "  border-right: 1px solid @cn_border; }\n"
  ".cn-sidebar list { background-color: transparent; }\n"
  ".cn-sidebar row { padding: 10px 12px; border-radius: 10px;\n"
  "  margin: 2px 12px; border: 1px solid transparent; color: @cn_dim; }\n"
  ".cn-sidebar row:hover { background-color: alpha(@cn_fg, 0.045);\n"
  "  color: @cn_fg; }\n"
  ".cn-sidebar row:selected { background-color: alpha(@cn_accent, 0.13);\n"
  "  border-color: alpha(@cn_accent, 0.22); box-shadow: inset 3px 0 @cn_accent;\n"
  "  color: #a8b6ff; }\n"
  ".cn-logo { background-image: linear-gradient(145deg, #95a6ff, #6378ee);\n"
  "  border-radius: 11px; color: #ffffff; padding: 7px; }\n"
  ".cn-brand-logo { border-radius: 10px; }\n"
  ".cn-brand { font-size: 17px; font-weight: 700; color: @cn_fg; }\n"
  ".cn-brand-sub { font-size: 11px; color: @cn_faint; }\n"
  ".cn-page { padding: 26px 30px 30px 30px; }\n"
  ".cn-page-title { font-size: 24px; font-weight: 700; }\n"
  ".cn-section-title { font-size: 10px; font-weight: 700; color: @cn_faint; }\n"
  ".dim-label { color: @cn_dim; }\n"
  ".cn-card { background-color: @cn_card; border: 1px solid @cn_border;\n"
  "  border-radius: 14px; padding: 18px 20px;\n"
  "  box-shadow: 0 1px 2px alpha(#000000, 0.22); }\n"
  ".cn-store-grid { background-color: transparent; padding: 2px; }\n"
  ".cn-store-grid flowboxchild { padding: 4px; background: transparent;\n"
  "  transition: padding 140ms ease; }\n"
  ".cn-store-grid flowboxchild:hover { padding: 0; }\n"
  ".cn-store-card { background-color: @cn_card;\n"
  "  border: 1px solid @cn_border; border-radius: 14px;\n"
  "  padding: 0; min-width: 260px;\n"
  "  outline: 1px solid transparent; outline-offset: 1px;\n"
  "  transition: background-color 140ms ease, border-color 140ms ease,\n"
  "    box-shadow 140ms ease, outline-color 140ms ease; }\n"
  ".cn-store-grid flowboxchild:hover .cn-store-card {\n"
  "  background-color: @cn_card_hi; border: 2px solid @cn_accent;\n"
  "  outline-color: alpha(@cn_accent, 0.35);\n"
  "  box-shadow: 0 6px 18px alpha(#000000, 0.28); }\n"
  ".cn-store-thumb { background-color: #0b0d12; color: @cn_faint;\n"
  "  border-radius: 12px 12px 0 0; min-height: 158px; }\n"
  ".cn-store-name { font-size: 15px; font-weight: 600; color: @cn_fg; }\n"
  ".cn-store-meta { font-size: 12px; color: @cn_faint; }\n"
  ".cn-store-summary { font-size: 13px; color: @cn_dim; }\n"
  ".cn-hero { background-image: linear-gradient(118deg,\n"
  "  alpha(@cn_accent, 0.15), alpha(@cn_accent, 0.02) 52%);\n"
  "  border-color: #303849; }\n"
  ".cn-hero-title { font-size: 20px; font-weight: 700; }\n"
  ".cn-stat-label { font-size: 10px; font-weight: 700; color: @cn_faint; }\n"
  ".cn-stat-value { font-size: 18px; font-weight: 600; }\n"
  ".cn-notice { font-size: 13px; }\n"
  ".cn-update-bar { background-color: alpha(@cn_accent, 0.10);\n"
  "  border-bottom: 1px solid @cn_border; }\n"
  ".cn-update-bar label { color: @cn_fg; }\n"
  ".cn-row-title { font-size: 14px; font-weight: 600; }\n"
  ".cn-pill { border-radius: 999px; padding: 2px 10px; font-size: 10px;\n"
  "  font-weight: 700; }\n"
  ".cn-pill-ok { background-color: alpha(@cn_success, 0.14);\n"
  "  color: @cn_success; }\n"
  ".cn-pill-warn { background-color: alpha(@cn_warning, 0.14);\n"
  "  color: @cn_warning; }\n"
  ".cn-pill-bad { background-color: alpha(@cn_error, 0.14);\n"
  "  color: @cn_error; }\n"
  ".cn-pill-info { background-color: alpha(@cn_accent, 0.14);\n"
  "  color: #a8b6ff; }\n"
  ".cn-pill-muted { background-color: alpha(@cn_fg, 0.06);\n"
  "  color: @cn_dim; }\n"
  "button { background-image: linear-gradient(to bottom, #1c2029, #171a22);\n"
  "  border: 1px solid @cn_border; color: @cn_fg; border-radius: 9px;\n"
  "  padding: 7px 15px; }\n"
  "button:hover { background-image: linear-gradient(to bottom, #232834, #1b1f28);\n"
  "  border-color: #363e4d; }\n"
  "button.suggested-action { background-image: linear-gradient(135deg,\n"
  "  #98a7ff, #7184f3); border-color: #93a3ff; color: #0c1020;\n"
  "  font-weight: 700; }\n"
  "button.cn-play-button { background-image: linear-gradient(135deg,\n"
  "  #6bdfa5, #43c484); border-color: #76e3ad; color: #08130d;\n"
  "  font-weight: 700; padding: 9px 24px; }\n"
  "entry { background-color: #0b0d12; border: 1px solid @cn_border;\n"
  "  border-radius: 10px; padding: 9px 12px; color: @cn_fg; }\n"
  "entry:focus { border-color: alpha(@cn_accent, 0.75); }\n"
  "treeview.view { background-color: @cn_card; color: @cn_fg; }\n"
  "treeview.view:selected { background-color: alpha(@cn_accent, 0.18); }\n"
  "treeview.view header button { background-image: none;\n"
  "  background-color: @cn_bg_alt; color: @cn_faint; border: none;\n"
  "  border-bottom: 1px solid @cn_border; border-radius: 0;\n"
  "  font-size: 11px; font-weight: 700; }\n"
  "scrolledwindow.cn-frame { border: 1px solid @cn_border;\n"
  "  border-radius: 14px; }\n"
  "progressbar trough { background-color: @cn_bg_alt; border-radius: 999px;\n"
  "  min-height: 7px; }\n"
  "progressbar progress { background-color: @cn_accent;\n"
  "  border-radius: 999px; min-height: 7px; }\n";

/* Locate the stylesheet: explicit override, the source tree when running from
 * a checkout, then the installed data directory. */
static gchar *
find_stylesheet (void)
{
  const gchar *env = g_getenv ("CYBER_NEXUS_STYLE_FILE");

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

#define CN_ICON_NAME "io.github._0pl1v10n.CyberNexus"

static gboolean
existing_file (const gchar *path)
{
  return path != NULL && g_file_test (path, G_FILE_TEST_IS_REGULAR);
}

gchar *
cn_theme_icon_path (void)
{
  const gchar *env = g_getenv ("CYBER_NEXUS_ICON_FILE");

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
