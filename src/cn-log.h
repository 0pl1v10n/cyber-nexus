#pragma once

#include <glib.h>

/* Persistent, terminal-visible logging plus fatal-signal diagnostics.
 *
 * Call cn_log_init() once at the very start of main(). GLib messages
 * (g_info/g_warning/g_error/...) are mirrored to stderr and to a rotating
 * log file. The log path is exposed so the GUI can offer to open it. */
void cn_log_init (const gchar *log_file, gboolean verbose);
void cn_log_shutdown (void);

const gchar *cn_log_path (void);
gboolean cn_log_open_file (GError **error);
