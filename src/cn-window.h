#pragma once

#include <gtk/gtk.h>

#define CN_TYPE_WINDOW (cn_window_get_type ())
G_DECLARE_FINAL_TYPE (CnWindow, cn_window, CN, WINDOW, GtkApplicationWindow)

GtkWidget *cn_window_new (GtkApplication *app);

/* Re-read the stored Nexus token and update the Settings account panel. */
void cn_window_refresh_account (GtkWidget *window);

/* Show a modal notice (info, warning, error) from outside the window code. */
void cn_window_show_notice (GtkWidget *window,
                            GtkMessageType type,
                            const gchar *title,
                            const gchar *detail);

/* Handle an nxm:// URL delivered by the browser. OAuth callbacks are handled
 * by the application; this function expects a mod file link such as
 * nxm://cyberpunk2077/mods/107/files/12345. */
void cn_window_handle_nxm (GtkWidget *window, const gchar *url);
