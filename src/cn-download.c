#include "cn-download.h"

#include "config.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <string.h>

#ifdef HAVE_LIBSOUP
#include <libsoup/soup.h>
#endif

static gboolean
ensure_parent (const gchar *path, GError **error)
{
  gchar *directory = g_path_get_dirname (path);
  gboolean ok = g_mkdir_with_parents (directory, 0755) == 0;

  if (!ok)
    g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                 "Cannot create '%s'", directory);

  g_free (directory);
  return ok;
}

static gint64
content_total (SoupMessageHeaders *headers, gint64 offset)
{
  /* Compressed responses report the compressed length, which does not match
   * the decompressed bytes we count. Skip the percentage in that case. */
  const gchar *encoding = soup_message_headers_get_one (headers,
                                                        "Content-Encoding");

  if (encoding != NULL && g_ascii_strcasecmp (encoding, "identity") != 0)
    return 0;

  const gchar *range = soup_message_headers_get_one (headers, "Content-Range");

  if (range != NULL)
    {
      const gchar *slash = strchr (range, '/');

      if (slash != NULL && slash[1] != '*')
        return g_ascii_strtoll (slash + 1, NULL, 10);
    }

  const gchar *length = soup_message_headers_get_one (headers, "Content-Length");

  if (length != NULL)
    return offset + g_ascii_strtoll (length, NULL, 10);

  return 0;
}

gboolean
cn_download_file (const gchar *url,
                  const gchar *dest,
                  GCancellable *cancellable,
                  CnDownloadProgress progress,
                  gpointer user_data,
                  GError **error)
{
  if (url == NULL || dest == NULL)
    {
      g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                           "URL and destination are required");
      return FALSE;
    }

  if (!ensure_parent (dest, error))
    return FALSE;

#ifdef HAVE_LIBSOUP
  SoupSession *session = soup_session_new_with_options (
    "timeout", 60, "user-agent", "CyberNexus/" CN_VERSION, NULL);
  SoupMessage *message = soup_message_new ("GET", url);

  if (message == NULL)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "Invalid URL: %s",
                   url);
      g_object_unref (session);
      return FALSE;
    }

  gint64 offset = 0;

  if (g_file_test (dest, G_FILE_TEST_IS_REGULAR))
    {
      GStatBuf st;

      if (g_stat (dest, &st) == 0)
        offset = st.st_size;
    }

  if (offset > 0)
    {
      gchar *range = g_strdup_printf ("bytes=%" G_GINT64_FORMAT "-", offset);
      soup_message_headers_append (soup_message_get_request_headers (message),
                                   "Range", range);
      g_free (range);
    }

  GInputStream *stream = soup_session_send (session, message, cancellable,
                                            error);

  if (stream == NULL)
    {
      g_object_unref (message);
      g_object_unref (session);
      return FALSE;
    }

  guint status = soup_message_get_status (message);
  gboolean append = offset > 0 && status == 206;

  if (status != 200 && status != 206)
    {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                   "Download failed (HTTP %u)", status);
      g_object_unref (stream);
      g_object_unref (message);
      g_object_unref (session);
      return FALSE;
    }

  gint64 total = content_total (soup_message_get_response_headers (message),
                                append ? offset : 0);
  gint64 received = append ? offset : 0;

  if (!append)
    offset = 0;

  GFile *file = g_file_new_for_path (dest);
  GFileOutputStream *output;

  if (append)
    {
      GFile *parent = g_file_get_parent (file);
      output = g_file_append_to (file, G_FILE_CREATE_NONE, cancellable, error);
      if (parent != NULL)
        g_object_unref (parent);
    }
  else
    {
      output = g_file_replace (file, NULL, FALSE, G_FILE_CREATE_NONE,
                               cancellable, error);
    }

  if (output == NULL)
    {
      g_object_unref (stream);
      g_object_unref (file);
      g_object_unref (message);
      g_object_unref (session);
      return FALSE;
    }

  gboolean ok = TRUE;
  guint8 buffer[64 * 1024];

  for (;;)
    {
      gssize read = g_input_stream_read (stream, buffer, sizeof (buffer),
                                         cancellable, error);

      if (read < 0)
        {
          ok = FALSE;
          break;
        }

      if (read == 0)
        break;

      gsize written = 0;

      if (!g_output_stream_write_all (G_OUTPUT_STREAM (output), buffer,
                                      (gsize) read, &written, cancellable,
                                      error))
        {
          ok = FALSE;
          break;
        }

      received += read;

      if (progress != NULL)
        progress ((guint64) received, (guint64) (total > 0 ? total : 0),
                  user_data);
    }

  if (!g_output_stream_close (G_OUTPUT_STREAM (output), cancellable, error))
    ok = FALSE;

  g_object_unref (output);
  g_object_unref (file);
  g_object_unref (stream);
  g_object_unref (message);
  g_object_unref (session);

  if (!ok)
    {
      /* Leave the partial file in place so the next attempt can resume. */
      return FALSE;
    }

  return TRUE;
#else
  (void) cancellable;
  (void) progress;
  (void) user_data;
  g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                       "Built without libsoup; downloads are unavailable");
  return FALSE;
#endif
}
