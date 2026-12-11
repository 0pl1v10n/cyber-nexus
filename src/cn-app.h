#pragma once

#include <gtk/gtk.h>

#define CN_TYPE_APP (cn_app_get_type ())
G_DECLARE_FINAL_TYPE (CnApp, cn_app, CN, APP, GtkApplication)

CnApp *cn_app_new (void);
