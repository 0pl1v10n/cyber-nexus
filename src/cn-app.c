#include "cn-app.h"

#include "cn-log.h"
#include "cn-nexus.h"
#include "cn-theme.h"
#include "cn-window.h"

struct _CnApp
{
  GtkApplication parent;
};

G_DEFINE_TYPE (CnApp, cn_app, GTK_TYPE_APPLICATION)

static GtkWindow *
ensure_window (GApplication *application)
{
  GtkWindow *window = gtk_application_get_active_window (
    GTK_APPLICATION (application));

  if (window == NULL)
    window = GTK_WINDOW (cn_window_new (GTK_APPLICATION (application)));

  gtk_window_present (window);
  return window;
}

static void
cn_app_activate (GApplication *application)
{
  ensure_window (application);
}

static gboolean
is_oauth_callback (const gchar *url)
{
  return g_str_has_prefix (url, "nxm://oauth/callback") ||
         g_str_has_prefix (url, "nxm://oauth/callback/");
}

static void
handle_oauth_callback (GApplication *application, const gchar *url)
{
  GError *error = NULL;
  CnNexusUser *user = cn_nexus_finish_oauth (url, &error);
  GtkWindow *window = ensure_window (application);

  if (window != NULL)
    cn_window_refresh_account (GTK_WIDGET (window));

  if (user == NULL)
    {
      g_warning ("Nexus OAuth callback failed: %s",
                 error != NULL ? error->message : "unknown error");
      cn_window_show_notice (GTK_WIDGET (window), GTK_MESSAGE_ERROR,
                             "Nexus sign-in failed",
                             error != NULL ? error->message
                                           : "Unknown OAuth error");
      g_clear_error (&error);
      return;
    }

  g_info ("Nexus OAuth sign-in completed for %s", user->name != NULL
                                                    ? user->name : "a user");

  gchar *detail = g_strdup_printf (
    "Signed in as %s (%s account).", user->name,
    user->premium ? "Premium" : "free");

  cn_window_show_notice (GTK_WIDGET (window), GTK_MESSAGE_INFO,
                         "Nexus connected", detail);

  g_free (detail);
  cn_nexus_user_free (user);
}

static int
cn_app_command_line (GApplication *application,
                     GApplicationCommandLine *command_line)
{
  gint argc = 0;
  gchar **argv = g_application_command_line_get_arguments (command_line,
                                                           &argc);
  const gchar *nxm = NULL;

  for (gint i = 1; i < argc; i++)
    {
      if (g_str_has_prefix (argv[i], "nxm://"))
        {
          nxm = argv[i];
          break;
        }
    }

  if (nxm == NULL)
    {
      g_application_activate (application);
      g_strfreev (argv);
      g_application_command_line_set_exit_status (command_line, 0);
      return 0;
    }

  g_info ("Handling an nxm:// request (%s)",
          is_oauth_callback (nxm) ? "OAuth callback" : "mod link");

  if (is_oauth_callback (nxm))
    {
      handle_oauth_callback (application, nxm);
    }
  else
    {
      GtkWindow *window = ensure_window (application);
      cn_window_handle_nxm (GTK_WIDGET (window), nxm);
    }

  g_strfreev (argv);
  g_application_command_line_set_exit_status (command_line, 0);
  return 0;
}

static void
cn_app_startup (GApplication *application)
{
  G_APPLICATION_CLASS (cn_app_parent_class)->startup (application);

  /* The theme provider needs an initialized GTK display, which the parent
   * startup has just created. */
  cn_theme_init ();
  g_info ("GTK application started with display %s",
          g_getenv ("DISPLAY") != NULL ? g_getenv ("DISPLAY") : "unknown");
}

static void
cn_app_shutdown (GApplication *application)
{
  g_info ("GTK application is shutting down");
  cn_theme_shutdown ();

  G_APPLICATION_CLASS (cn_app_parent_class)->shutdown (application);
}

static void
cn_app_init (CnApp *self)
{
  (void) self;
}

static void
cn_app_class_init (CnAppClass *klass)
{
  GApplicationClass *application_class = G_APPLICATION_CLASS (klass);

  application_class->activate = cn_app_activate;
  application_class->command_line = cn_app_command_line;
  application_class->startup = cn_app_startup;
  application_class->shutdown = cn_app_shutdown;
}

CnApp *
cn_app_new (void)
{
  return g_object_new (CN_TYPE_APP,
                       "application-id", "io.github._0pl1v10n.CyberNexus",
                       "flags", G_APPLICATION_HANDLES_COMMAND_LINE,
                       NULL);
}
