#pragma once

#include <glib.h>

/* Read an NCPD_<suffix> environment override, falling back to the legacy
 * CYBER_NEXUS_<suffix> name so existing scripts keep working. Returns a
 * pointer owned by the environment, or NULL. */
const gchar *cn_env_override (const gchar *suffix);

/* Parse a simple INI / key=value file into a hash table of owned strings.
 * Returns NULL when the file cannot be read. Section headers are ignored. */
GHashTable *cn_parse_ini_file (const char *path);

/* Recursively sum the size of regular files below @path. */
guint64 cn_dir_size (const char *path);

/* SHA-256 of a single file, or NULL on error. Caller frees. */
gchar *cn_sha256_file (const char *path);

/* Deterministic SHA-256 over the sorted (relative path, file hash) pairs of a
 * directory tree. Caller frees. */
gchar *cn_sha256_dir (const char *path);
