#pragma once

#include "cn-deploy.h"
#include "cn-mods.h"
#include "cn-pack.h"

#include <glib.h>

/* Find the on-disk folder that supplies @mod.
 *
 * Resolution order:
 *   1. local-overlay entries carry an explicit path
 *   2. Nexus mod id from meta.ini
 *   3. normalised folder name == mod key
 *   4. normalised display name == pack display name
 */
CnMod *cn_install_find_folder (CnPackMod *mod, GPtrArray *mods);

/* Build a deployment for the enabled pack mods. @mods is the scanned mods
 * folder. Folders that cannot be matched are reported through @missing
 * (owned strings). A file-level conflict between two mods is reported through
 * @conflicts and stops the plan. */
CnDeployment *cn_install_plan (CnPack *pack,
                               GPtrArray *enabled,
                               GPtrArray *mods,
                               GPtrArray **missing,
                               GPtrArray **conflicts,
                               GError **error);
