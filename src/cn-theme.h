#pragma once

#include <glib.h>

/* Load the Cyber Nexus stylesheet. Safe to call once after GTK startup. */
void cn_theme_init (void);
void cn_theme_shutdown (void);

/* Absolute path to the installed or source-tree PNG app logo, or NULL. */
gchar *cn_theme_icon_path (void);
