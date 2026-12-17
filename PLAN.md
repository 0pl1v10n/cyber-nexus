# NCPD — Plan

Status: **prototype scaffold + architecture**. This document is the working
plan; update it as milestones land.

---

## 1. Product definition

**NCPD** is a native Linux (C + GTK3) client for a curated Cyberpunk 2077
enhancement pack. It is pack-first, not a generic mod manager with a list bolted
on:

- A public pack manifest defines the curated mods, pinned versions, dependencies,
  optional groups, and tested game builds.
- A playstyle selector chooses between an enhanced single-player pack and the
  three popular multiplayer providers (OPEN//77, NightCoop, CyberMP).
- Game updates are detected and the pack is flagged as likely out of date.
- Users can disable optional mods and groups without breaking required
  dependents.
- A local overlay imports content the user already owns without hosting it.

NCPD is standalone: it does not depend on, wrap, or reuse another mod
manager. It reads existing mod folders only to build the user's local overlay.

Target: Cyberpunk 2077 on Steam/Proton, Linux only in v1.

---

## 2. Scope

### In v1

- Onboarding wizard and main window.
- Curated pack manifest, validation, versioning.
- Nexus OAuth2 (PKCE) + personal API key fallback (development).
- Download pipeline: Premium direct CDN + free-user `nxm://` handoff.
- Secure archive extraction (libarchive) and layout detection.
- Dependency engine: required / optional / recommended, cycles, conflicts.
- Hardlink deployment with journal, verify, undeploy.
- Profiles with clean-state switching.
- Game build tracking and update warnings.
- Pack update lifecycle preserving user choices.
- Local overlay import (`AssetSource`, `local_folder` default).
- Multiplayer provider adapters: OPEN//77 → NightCoop → CyberMP.
- Built-in NCPD tactical theme (near-black navy, cyan accents, yellow CTA, red violation panels) with eased transitions and no wallpaper-derived palettes.
- One-click Play through Steam/Proton, with running-state feedback.
- Built-in anonymous Nexus store browsing plus authenticated one-click installs.
- GitHub release channel for app and curated-pack updates.
- Meson/Ninja native install.

### Deferred

- Full FOMOD wizard for every installer (manifest presets instead).
- REDmod load-order editing.
- Nexus Collections.
- Savegame management.
- Forced dependency auto-install (offer, don't force).
- Windows build, Epic/GOG stores.
- Public redistribution of removed/ported content (see §13).

---

## 3. Platform and stack

| Item | Choice |
|---|---|
| Language | C11 |
| UI | GTK 3.24 |
| Core | GLib / GObject / GIO |
| Build | Meson + Ninja |
| HTTP | libsoup 3 |
| JSON | json-glib |
| Archives | libarchive |
| Database | SQLite |
| Secrets | libsecret |
| App ID | `io.github._0pl1v10n.NCPD` |
| License | GPL-3.0-or-later |
| Steam app | `1091500` |
| Nexus domain | `cyberpunk2077` |
| Nexus game ID | `3333` |

Optional dependencies are detected at configure time and enabled per milestone.

---

## 4. Key decisions

| Topic | Decision |
|---|---|
| Pack scope | Curated pack **plus** custom Nexus mods, clearly marked unsupported |
| Pack size | ~40 mods (not CyberVision scale) |
| Premium | Not required; free NXM handoff is viable at this size |
| Multiplayer | Capability-based adapter; architect all three, ship incrementally |
| Profile switching | Clean-state: undeploy → verify/restore → deploy |
| Pack assets | `AssetSource` abstraction; `local_folder` default; binaries kept out of the public repo |
| Pack hosting | Manifest + metadata in the public repo (tagged URL); `pack_source_url` configurable; assets served separately |
| Deployment | Hardlink staging beside the Steam library, journaled apply/verify/undeploy |
| Theming | Built-in NCPD tactical stylesheet; near-black navy surfaces, cyan accents, yellow CTA, red violation panels, eased transitions, stack slide animation |
| Outfits | Removed TFD ports are **personal-only**, imported locally, never hosted (see §13) |

---

## 5. Architecture

```
main.c
 └─ CnApp (GtkApplication)
     ├─ CnWindow (sidebar + stack)
     ├─ CnTheme (built-in NCPD tactical stylesheet loader)
     └─ services (milestones)
         ├─ Steam    : libraryfolders.vdf, appmanifest, build tracking
         ├─ Pack     : manifest fetch/validate/version
         ├─ Assets   : AssetSource backends + hashing
         ├─ Nexus    : OAuth2 PKCE, API clients, cache
         ├─ Downloads: queue, resume, disk preflight, NXM handoff
         ├─ Installer: libarchive extraction, layout detection, FOMOD presets
         ├─ Deploy   : hardlink staging, journal, verify, undeploy
         ├─ Deps     : required/optional/recommended graph
         ├─ Providers: capability adapters (detect/install/launch/...)
         └─ Updates  : game, pack, mod lifecycle
```

Design rules:

- Services are GObject-based and UI-agnostic.
- Long tasks run on `GTask`/worker threads with progress signals.
- All file writes are journaled before they happen.
- Never invoke external tools silently; provider launchers are explicit.

---

## 6. Paths

| Purpose | Path |
|---|---|
| Config | `~/.config/ncpd/` (`settings.ini`, `selection.json`) |
| Data | `~/.local/share/ncpd/` (`pack.json`, `downloads/`, `assets/`, `backups/`, `logs/`) |
| Mod library | `~/.local/share/ncpd/mods/` (`NCPD_MODS_DIR` overrides) |
| Staging | `<steam-library>/steamapps/ncpd/staging/` |
| Game | `<steam-library>/steamapps/common/Cyberpunk 2077/` |

Staging lives beside the game so hardlinks stay on the same filesystem.

---

## 7. Pack manifest

The manifest is the source of truth for the curated pack. It is fetched from a
configurable URL (`pack_source_url`), validated, and cached. `min_app_version`
blocks updates that need a newer binary.

```json
{
  "schema_version": 1,
  "pack_version": "1.0.0",
  "min_app_version": "0.1.0",
  "game": {
    "steam_app_id": 1091500,
    "nexus_domain": "cyberpunk2077",
    "nexus_game_id": 3333,
    "tested_builds": [
      { "build_id": "27201887", "version": "2.5", "status": "tested" }
    ]
  },
  "groups": [
    { "id": "core", "name": "Core", "optional": false },
    { "id": "body", "name": "Body & Appearance", "optional": true },
    { "id": "outfits", "name": "Outfits", "optional": true }
  ],
  "mods": [
    {
      "key": "archivexl",
      "name": "ArchiveXL",
      "nexus_mod_id": 4198,
      "file_id": 123456,
      "version": "1.21.0",
      "md5": "…",
      "role": "core",
      "default_enabled": true,
      "group": "core",
      "dependencies": {
        "required": ["red4ext"],
        "optional": [],
        "recommended": []
      },
      "conflicts": [],
      "fomod_preset": {},
      "install_hints": {}
    }
  ],
  "assets": [
    {
      "id": "patch_ui_1",
      "name": "Pack UI patch",
      "sha256": "…",
      "size": 12345,
      "target": "…",
      "source": "local"
    }
  ],
  "playstyles": [
    {
      "id": "enhanced",
      "name": "Enhanced",
      "provider": null,
      "enabled_groups": ["core", "body"],
      "enabled_mods": []
    },
    {
      "id": "open77",
      "name": "OPEN//77",
      "provider": "open77",
      "enabled_groups": ["core"],
      "enabled_mods": []
    }
  ],
  "providers": []
}
```

### Mod roles

| Role | Behavior |
|---|---|
| `core` | Always installed, cannot be disabled |
| `default` | Installed by default, can be disabled |
| `optional` | Available but off by default |
| `choice` | One of a mutually exclusive set |

### Local overlay

The user’s own content is a separate `local-pack.json` generated on their
machine. It uses the same manifest shape with `"source": "local"` and is merged
after the public pack. It is never committed, uploaded, or included in the
public update feed.

```json
{
  "schema_version": 1,
  "source": "local",
  "mods": [
    {
      "key": "sky0_1_bunnyapexpredator",
      "name": "Sky0_1 - Bunny - Apex Predator (TFD)",
      "role": "optional",
      "group": "outfits",
      "path": "/home/user/Games/Cyberpunk 2077/mods/Sky0_1_BunnyApexPredator",
      "sha256": "…",
      "personal": true
    }
  ]
}
```

The prototype already scans `meta.ini` (modid, fileid, nexusname, author,
version, nexusurl) and classifies personal-overlay folders; generating
`local-pack.json` entries from that metadata is the next step.

---

## 8. Dependency model

Nexus does **not** expose a structured required/optional flag. Design:

1. **The manifest is authoritative** for `required`, `optional`, `recommended`.
2. **Nexus enriches** the UI with author-declared requirements, external
   requirements, DLC requirements, and reverse dependencies.
3. **Unclassified** author requirements are treated as required-by-author for
   safety until curated.

Toggle rules:

- Disabling a core mod is blocked.
- Disabling a mod with enabled required dependents offers “disable dependents
  too” or “cancel.”
- Disabling a mod with only optional dependents warns.
- Disabling an optional dependency is always allowed.
- Enabling a mod with missing required dependencies offers to enable/install
  them.
- Cycles are rejected at pack-load time.

---

## 9. Game update lifecycle

- **Installed build:** `appmanifest_1091500.acf` → `buildid`.
- **Published build:** `https://api.steamcmd.net/v1/info/1091500` →
  `depots.branches.public.buildid`, with graceful fallback when unavailable.
- **Human version:** mapped through the manifest’s `tested_builds`.

On mismatch:

- Show a compatibility banner.
- Compare against tested builds: `tested`, `untested`, `broken`.
- Offer **Check for pack update**, **Undeploy & play vanilla**, **Continue
  unsupported**.
- Re-verify deployed files; a Steam update may have replaced or removed them.
- Check Nexus for newer files but never auto-install them.
- A pack update is required to change pinned versions.

---

## 10. Pack update lifecycle

- Fetch manifest and compare `pack_version`.
- Show release notes and a change summary.
- Preserve user enable/disable choices and optional group selections.
- Add new required dependencies automatically.
- Enable new default mods unless the user opted out of that group.
- Remove mods deleted from the pack.
- Replace changed files without reinstalling unchanged ones.
- Block updates that require a newer app version.

---

## 11. Multiplayer providers

The three providers are not equivalent. “Full integration” is capability-based,
not the same work for each.

| Provider | Type | Launcher | Directory | Account | Linux | Install |
|---|---|---|---|---|---|---|
| OPEN//77 | Platform | Windows | `GET /api/v1/servers`, `open77://connect?server=<id>` | Required | Server yes; player launcher Windows | Launcher installs/updates client mod |
| CyberMP | Platform | Windows client | Dedicated servers + gamemode SDK; directory TBD | Likely | Client Windows | Launcher installs client |
| NightCoop | RED4ext plugin | None | None (host/join by code in game) | No | Windows only | Unpack archive; ships RED4ext; separate 2.5 / 2.31 zips |

### Adapter interface

```
detect()        is it installed, which version, which Proton prefix
install()       provider-specific, pinned version
update()        update to pinned version
launch()        native or via Proton
account()       sign-in handoff (OPEN//77 yes, NightCoop no)
directory()     server list (OPEN//77 yes, NightCoop no)
connect()       deep link or in-game code
build_check()   exact game build / DLC requirements
uninstall()     remove only files the adapter wrote
```

The UI renders only the capabilities that exist. Every provider ships behind a
feature flag with an “open provider site” fallback.

### Linux constraint

All three are Windows-side. Launchers run through the game’s Proton prefix;
directory data is fetched natively over HTTPS where an API exists; deep links
(`open77://`) register under `HKCU` inside the prefix.

### Rollout

1. OPEN//77 — real API + deep links.
2. NightCoop — simplest (no launcher/browser), per-build archive selection.
3. CyberMP — pending directory confirmation.

---

## 12. Downloads and auth

- OAuth 2.0 + PKCE via `nxm://oauth/callback`; client ID, no secret.
- Tokens stored in libsecret; personal API key only as a development fallback.
- v2 GraphQL for search/browse; v1 REST for details/files/downloads.
- Cache metadata and respect rate limits.
- Premium: direct CDN download with resume.
- Free: browser `nxm://` handoff using `key` and `expires`, with a progress
  tracker and “resume where you left off.”
- Queue: pause/resume/retry, concurrency limits, disk-space preflight, progress
  that survives restarts.

---

## 13. Outfit and pack-asset handling (important)

### Finding

The `Sky0_*` outfit folders are **38 mods, ~3.53 GB**, each containing:

- `archive/pc/mod/*.archive` — the actual meshes/textures (85–174 MB each)
- `*.archive.xl` — ArchiveXL config
- `r6/tweaks/*.yaml` — TweakXL item records (one says “personal-use port”)
- `meta.ini` — Nexus metadata (`modid`, `fileid`, `nexusname`, `author`)

They are **The First Descendant (TFD) outfit ports** by SkylineXXC. The author
received a DMCA takedown and removed them. The underlying assets belong to the
original game publisher, not the author.

### Decision

These cannot be publicly hosted. Public redistribution would invite a takedown
against the project’s repo/release channel and put the whole app at risk.

Handling:

- **Public pack:** Nexus-available mods only. No TFD names, no Sky0 binaries.
- **Local overlay:** the app scans the user’s own folder, hashes it, and imports
  it locally. Nothing is uploaded or committed.
- **Public outfit pack (optional future):** original or open-licensed outfits
  only.

### AssetSource abstraction

Backends: `local_folder` (default), `http_manifest`, `github_release`, later
`s3`. The manifest references assets by logical ID + SHA-256; the source is
resolved from config. Provenance metadata drives the UI:

```json
{
  "id": "outfit_xyz",
  "name": "…",
  "author": "…",
  "source_url": "…",
  "license": "permission-granted | cc-by-4.0 | user-supplied | unknown",
  "redistribution": "allowed | forbidden | unknown",
  "permission_evidence": "…",
  "sha256": "…",
  "target": "…"
}
```

UI badges: *Included with permission*, *Open license*, *External — visit
author*, *Imported from your folder*.

Hosting defaults:

- Manifest + metadata in the public repo, served from a tagged GitHub
  raw/Release URL.
- `pack_source_url` is configurable, so moving to self-hosting is a settings
  change.
- Binaries live behind `AssetSource`, never in the public repo.
- App binaries via GitHub Releases.

---

## 14. Installer and deployment

### Extractor

- libarchive, secure extraction:
  - reject absolute paths and `..` traversal
  - reject or carefully handle symlinks
  - size and file-count limits
- Detect layouts: legacy archive, redscript, CET, RED4ext, REDmod.
- Apply manifest FOMOD presets; fall back to a chooser only for unknown cases.

### Deployment

- Stage files under `<library>/steamapps/ncpd/staging/`.
- Hardlink into the game directory when possible; copy across filesystems.
- Journal every write before it happens.
- Verify by hash/size after deployment.
- Conflict detection between mods and providers.
- Undeploy removes only files recorded in the manifest/journal.
- Never delete files the app did not create.

---

## 15. Profiles and clean-state switching

Profiles are playstyles plus user customizations:

- `Enhanced`
- `OPEN//77`
- `NightCoop`
- `CyberMP`
- `Vanilla`

Switching:

1. Undeploy files written by the current profile.
2. Verify/restore base game files (Steam verify or a pristine backup).
3. Deploy the target profile.
4. Re-run dependency and conflict validation.

This prevents OPEN//77’s client, NightCoop’s bundled RED4ext, and the pack’s
RED4ext from colliding.

---

## 16. Theme and store

### Tactical theme

- `data/style.css` is the single source of truth; there is no wallpaper-derived
  palette and no Matugen dependency.
- Near-black navy surfaces, thin blue-gray borders, cyan accents, a bright yellow
  Deploy & Launch CTA, red violation panels, and green deployed indicators,
  with condensed headings and monospace readouts.
- Short eased transitions on buttons, sidebar rows, entries, and store cards.
- The main `GtkStack` uses a 180 ms left/right slide; card and control states
  are colour transitions rather than abrupt swaps.
- A compact embedded fallback covers the case where the installed stylesheet
  is missing.

### Nexus store

- Browsing uses the anonymous Nexus GraphQL v2 endpoint; no sign-in needed.
- Search, sort (downloads, trending, updated, newest), paging, adult labels,
  installed badges, and direct “View on Nexus” links.
- Installs pick the newest `MAIN` file, then a primary/optional file, then the
  newest file overall.
- Premium users get a direct CDN download with resume; free users get the
  browser `nxm://` handoff and install from Files.
- Uninstall removes only folders inside the NCPD library whose
  `meta.ini` reports the matching Nexus mod id. Deployment must be undone
  first so the journal never references files from a removed mod.
- Non-pack mods are clearly unsupported and are never auto-deployed.

---

## 17. UI

| Page | Purpose |
|---|---|
| Package Registry | Tactical default page: live packages, search/filter chips, status, case-file compatibility report |
| Dashboard | Play hero, game build, pack version, compatibility, deploy state |
| Mods | Grouped list, required/optional badges, toggles, on-disk status, Nexus actions |
| Store | Anonymous Nexus browse/search/sort, Premium one-click install, uninstall |
| Files | Installed mod folders, search, archive install and drag-and-drop |
| Updates | Game, pack, pinned mods, and GitHub app release checks |
| Profiles | Playstyles and user profiles, multiplayer providers |
| Downloads | Queue, progress, retry, disk usage |
| Settings | Account, GitHub update repo, paths, pack source, update checks |
| Precinct Logs | Tail of the rotating action/deployment/store log |

The window uses a branded custom sidebar (not `GtkStackSidebar`) with a
`GtkStack` of pages, and every page is styled through `data/style.css`.

Plus an onboarding wizard:

1. Detect Steam + game + Phantom Liberty.
2. Nexus sign-in (or free mode).
3. Choose playstyle.
4. Choose optional groups.
5. Download Nexus mods + pack assets.
6. Deploy, verify, launch.

Large lists use `GtkTreeView`/virtual models; never render thousands of widgets.

---

## 18. Milestones

| # | Milestone | State |
|---|---|---|
| 0 | Scaffold: Meson, GTK window/pages, config, logging, tactical NCPD theme | **done (prototype)** |
| 1 | Steam detection, library discovery, build tracking | **done (prototype)** |
| 2 | Pack manifest load/validate + DB schema | **partial (loader, validator, merge, seed manifest)** |
| 3 | Asset sources + local overlay import + hashing | **partial (scan, overlay, SHA-256, archive installer)** |
| 4 | Dependency engine + groups + toggle rules | **partial (resolution, dependent checks)** |
| 5 | Nexus auth + token storage + download queue | **partial (OAuth PKCE, tokens, downloads, nxm)** |
| 6 | Installer + layout detection + staging | **partial (safe extraction, FOMOD defaults, meta.ini, install folder)** |
| 7 | Deploy + profiles + clean-state switching + verify | **done (journal, hardlink/copy, verify, undeploy, CLI/GUI switch)** |
| 8 | Update lifecycle + compatibility UX | **partial (game/pack/mod/GitHub checks, update page, dashboard warning)** |
| 9 | Provider adapters: OPEN//77 → NightCoop → CyberMP | **partial (provider table, detection, connect links, GUI cards)** |
| 10 | Nexus store, Play launch, owned mod library | **done (browse/search/install/uninstall, Steam launch, running state)** |
| 11 | Polish, tests, packaging | **done (unit + UI smoke tests, install rules, distro packages, release workflow)** |

---

## 19. Data model (SQLite, planned)

- `pack` — fetched manifest versions and provenance.
- `mods` — key, Nexus IDs, pinned version, hashes, role, group.
- `files` — deployed files and their source/hash.
- `profiles` — playstyle, enabled groups/mods, provider.
- `overlay` — local imports and hashes (never uploaded).
- `downloads` — queue state and resume tokens.
- `updates` — game/pack/mod observations.

---

## 20. Risks

1. **Provider API instability** (alpha/beta): capability flags, pinning, graceful
   fallback, feature flags.
2. **Removed-asset redistribution**: `AssetSource`; public repo stays
   binaries-free; local overlay only.
3. **Proton prefix + deep links**: explicit per-provider testing.
4. **RED4ext version conflicts**: clean-state switching + per-provider pinning.
5. **Steam verify vs deployed mods**: journal, verify, restore.
6. **Free-user download tedium**: acceptable at ~40 mods; track progress.
7. **OAuth client registration**: v2 API is WIP; keep API-key fallback.

---

## 21. Open decisions

- Which Nexus auth client to register long-term, and whether the OAuth callback
  needs a desktop portal.
- Remote asset backend choice (GitHub Releases vs self-hosted) once permission
  status is known.
- Whether to include a small “free lite” profile.
- Exact provider deep-link handling inside the Proton prefix.
- Whether custom Nexus mods get a separate profile or share one.

---

## 22. Repository layout

```
ncpd/
├── PLAN.md
├── README.md
├── meson.build
├── meson_options.txt
├── config.h.in
├── .github/workflows/release.yml
├── .github/workflows/ci.yml
├── packaging/
│   ├── debian/build-deb.sh
│   ├── rpm/ncpd.spec
│   └── arch/PKGBUILD
├── nix/
│   └── module.nix
├── flake.nix
├── pack/
│   └── pack.json
├── src/
│   ├── main.c
│   ├── cn-app.{c,h}
│   ├── cn-window.{c,h}
│   ├── cn-steam.{c,h}
│   ├── cn-mods.{c,h}
│   ├── cn-pack.{c,h}
│   ├── cn-deps.{c,h}
│   ├── cn-overlay.{c,h}
│   ├── cn-nexus.{c,h}
│   ├── cn-store.{c,h}
│   ├── cn-download.{c,h}
│   ├── cn-archive.{c,h}
│   ├── cn-updates.{c,h}
│   ├── cn-settings.{c,h}
│   ├── cn-install.{c,h}
│   ├── cn-deploy.{c,h}
│   ├── cn-provider.{c,h}
│   ├── cn-selection.{c,h}
│   ├── cn-theme.{c,h}
│   └── cn-util.{c,h}
└── data/
    ├── style.css
    ├── io.github._0pl1v10n.NCPD.desktop
    ├── io.github._0pl1v10n.NCPD.metainfo.xml
    └── io.github._0pl1v10n.NCPD.svg
```
