#pragma once

#include <glib.h>

/* One file that Cyber Nexus will place in the game directory. */
typedef struct
{
  gchar *relative; /* path below the game root */
  gchar *source;   /* absolute source file */
  gchar *sha256;
  gint64 size;
  gboolean own;    /* TRUE when this deployment created the game file */
} CnDeployFile;

typedef struct
{
  GPtrArray *files; /* CnDeployFile * */
} CnDeployment;

/* <library>/steamapps/cyber-nexus for a normal Steam install, or a
 * game-local directory when the path is not a Steam layout. */
gchar *cn_deploy_staging_root (const gchar *game_path);
gchar *cn_deploy_journal_path (const gchar *game_path);

CnDeployment *cn_deployment_new (void);
void cn_deployment_free (CnDeployment *deployment);

/* Add every regular file below @source_root. Existing metadata (meta.ini),
 * hidden version-control data, and symlinks are skipped. Returns FALSE on a
 * conflicting relative path with a different hash. */
gboolean cn_deployment_add_tree (CnDeployment *deployment,
                                 const gchar *source_root,
                                 GError **error);

/* Write the journal, then hardlink (or copy across filesystems) through the
 * staging directory into the game. Refuses to overwrite files the journal
 * does not own. */
gboolean cn_deployment_apply (CnDeployment *deployment,
                              const gchar *game_path,
                              GError **error);

/* Compare every journalled file against the game directory. @failures is an
 * owned array of human-readable strings when non-NULL. */
gboolean cn_deployment_verify (const gchar *game_path,
                               GPtrArray **failures,
                               GError **error);

/* Remove only files listed in the journal, prune empty directories, and
 * delete the journal. */
gboolean cn_deployment_undeploy (const gchar *game_path, GError **error);

/* Merge one mod folder into the game's deployment journal without disturbing
 * files already deployed from other mods. Files that are already deployed with
 * identical content are skipped; conflicting journalled paths and unmanaged
 * game files are refused. @added and @skipped (optional) report file counts. */
gboolean cn_deployment_import_mod (const gchar *game_path,
                                   const gchar *source_root,
                                   guint *added,
                                   guint *skipped,
                                   GError **error);

/* Remove journalled files whose source lives inside @source_root (used when a
 * single mod is uninstalled while the game is deployed). Rewrites the journal,
 * deleting it when no files remain. */
gboolean cn_deployment_remove_source (const gchar *game_path,
                                      const gchar *source_root,
                                      GError **error);
