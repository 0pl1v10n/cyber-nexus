#include "cn-log.h"

#include "config.h"

#include <errno.h>
#include <fcntl.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <signal.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef HAVE_EXECINFO
#include <execinfo.h>
#endif

#define CN_LOG_MAX_BYTES (1024 * 1024)

static gchar *log_path = NULL;
static gint log_fd = -1;
static gboolean log_verbose = FALSE;
static gboolean log_initialised = FALSE;

static void
write_all (gint fd, const gchar *text, gsize length)
{
  gsize written = 0;

  while (written < length)
    {
      gssize result = write (fd, text + written, length - written);

      if (result < 0)
        {
          if (errno == EINTR)
            continue;
          return;
        }

      if (result == 0)
        return;

      written += (gsize) result;
    }
}

static void
write_line (gint fd, const gchar *line)
{
  if (fd < 0 || line == NULL)
    return;

  write_all (fd, line, strlen (line));
  write_all (fd, "\n", 1);
}

static GLogWriterOutput
log_writer (GLogLevelFlags level, const GLogField *fields, gsize n_fields,
            gpointer user_data)
{
  (void) user_data;

  gboolean debug = (level & G_LOG_LEVEL_DEBUG) != 0;

  if (debug && !log_verbose)
    return G_LOG_WRITER_HANDLED;

  gchar *formatted = g_log_writer_format_fields (level, fields, n_fields,
                                                  FALSE);

  if (formatted == NULL)
    return G_LOG_WRITER_HANDLED;

  gsize length = strlen (formatted);

  while (length > 0 && (formatted[length - 1] == '\n' ||
                        formatted[length - 1] == '\r'))
    formatted[--length] = '\0';

  g_printerr ("%s\n", formatted);
  write_line (log_fd, formatted);
  g_free (formatted);

  /* Keep GLib's fatal semantics: g_error()/assertions must still abort. */
  return (level & G_LOG_LEVEL_ERROR) != 0 ? G_LOG_WRITER_UNHANDLED
                                          : G_LOG_WRITER_HANDLED;
}

static void
fatal_signal (gint signal_number)
{
  static const gchar intro[] =
    "\n[Cyber Nexus] FATAL: the process received a terminating signal.\n"
    "[Cyber Nexus] A backtrace follows; share it when reporting the bug.\n";
  static const gchar segv[] = "[Cyber Nexus] Signal: SIGSEGV\n";
  static const gchar abrt[] = "[Cyber Nexus] Signal: SIGABRT\n";
  static const gchar bus[] = "[Cyber Nexus] Signal: SIGBUS\n";
  static const gchar fpe[] = "[Cyber Nexus] Signal: SIGFPE\n";
  static const gchar ill[] = "[Cyber Nexus] Signal: SIGILL\n";

  gint fd = log_fd >= 0 ? log_fd : STDERR_FILENO;
  write_all (fd, intro, sizeof (intro) - 1);

  switch (signal_number)
    {
    case SIGSEGV: write_all (fd, segv, sizeof (segv) - 1); break;
    case SIGABRT: write_all (fd, abrt, sizeof (abrt) - 1); break;
    case SIGBUS:  write_all (fd, bus, sizeof (bus) - 1); break;
    case SIGFPE:  write_all (fd, fpe, sizeof (fpe) - 1); break;
    case SIGILL:  write_all (fd, ill, sizeof (ill) - 1); break;
    default: break;
    }

#ifdef HAVE_EXECINFO
  void *frames[64];
  gint count = backtrace (frames, G_N_ELEMENTS (frames));

  if (count > 0)
    backtrace_symbols_fd (frames, count, fd);
#endif

  write_all (fd, "[Cyber Nexus] End backtrace.\n",
             strlen ("[Cyber Nexus] End backtrace.\n"));

  struct sigaction action;
  memset (&action, 0, sizeof (action));
  action.sa_handler = SIG_DFL;
  sigemptyset (&action.sa_mask);
  sigaction (signal_number, &action, NULL);
  raise (signal_number);
}

static void
install_signal_handlers (void)
{
  const gint signals[] = { SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL };
  struct sigaction action;

  memset (&action, 0, sizeof (action));
  action.sa_handler = fatal_signal;
  sigemptyset (&action.sa_mask);

  for (guint i = 0; i < G_N_ELEMENTS (signals); i++)
    sigaction (signals[i], &action, NULL);
}

static gchar *
default_log_path (void)
{
  const gchar *state = g_getenv ("XDG_STATE_HOME");

  if (state == NULL || *state == '\0')
    {
      const gchar *home = g_get_home_dir ();
      return g_build_filename (home, ".local", "state", "cyber-nexus",
                               "cyber-nexus.log", NULL);
    }

  return g_build_filename (state, "cyber-nexus", "cyber-nexus.log", NULL);
}

static gint
open_log_file (const gchar *path, gboolean rotate)
{
  if (rotate && g_file_test (path, G_FILE_TEST_IS_REGULAR))
    {
      gchar *old = g_strconcat (path, ".old", NULL);
      g_unlink (old);
      g_rename (path, old);
      g_free (old);
    }

  return g_open (path, O_WRONLY | O_CREAT | O_APPEND, 0600);
}

void
cn_log_init (const gchar *requested_path, gboolean verbose)
{
  if (log_initialised)
    return;

  log_initialised = TRUE;
  log_verbose = verbose;

  if (verbose)
    g_setenv ("G_MESSAGES_DEBUG", "all", TRUE);

  const gchar *override = requested_path != NULL && *requested_path != '\0'
                            ? requested_path
                            : g_getenv ("CYBER_NEXUS_LOG_FILE");
  log_path = override != NULL && *override != '\0'
               ? g_strdup (override)
               : default_log_path ();

  gchar *parent = g_path_get_dirname (log_path);

  if (g_mkdir_with_parents (parent, 0700) == 0)
    {
      struct stat status;
      gboolean rotate = g_stat (log_path, &status) == 0 &&
                        status.st_size >= CN_LOG_MAX_BYTES;
      log_fd = open_log_file (log_path, rotate);
    }

  if (log_fd < 0)
    {
      g_printerr ("[Cyber Nexus] Cannot open log file '%s': %s\n", log_path,
                  g_strerror (errno));
      g_free (parent);
      g_free (log_path);
      log_path = NULL;
      return;
    }

  g_free (parent);
  g_log_set_writer_func (log_writer, NULL, NULL);
  install_signal_handlers ();

  g_info ("Cyber Nexus %s started (pid %ld)", CN_VERSION, (long) getpid ());
  g_info ("Log file: %s", log_path);
  g_debug ("Debug logging enabled");
}

void
cn_log_shutdown (void)
{
  if (!log_initialised)
    return;

  log_initialised = FALSE;

  if (log_fd >= 0)
    write_line (log_fd, "[Cyber Nexus] Session ended.");

  if (log_fd >= 0)
    close (log_fd);

  log_fd = -1;
}

const gchar *
cn_log_path (void)
{
  return log_path;
}

gboolean
cn_log_open_file (GError **error)
{
  if (log_path == NULL)
    {
      g_set_error_literal (error, G_FILE_ERROR, G_FILE_ERROR_NOENT,
                           "No log file is configured");
      return FALSE;
    }

  gchar *uri = g_filename_to_uri (log_path, NULL, error);

  if (uri == NULL)
    return FALSE;

  gboolean ok = g_app_info_launch_default_for_uri (uri, NULL, error);
  g_free (uri);
  return ok;
}
