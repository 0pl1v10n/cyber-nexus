#pragma once

#include <gio/gio.h>
#include <glib.h>

typedef void (*CnDownloadProgress) (guint64 received,
                                    guint64 total,
                                    gpointer user_data);

/* Download @url to @dest, resuming a partial file with an HTTP Range request.
 * The parent directory is created. @progress may be NULL. */
gboolean cn_download_file (const gchar *url,
                           const gchar *dest,
                           GCancellable *cancellable,
                           CnDownloadProgress progress,
                           gpointer user_data,
                           GError **error);
