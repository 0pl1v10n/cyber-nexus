# NCPD

A native Linux (C + GTK3) client for a curated Cyberpunk 2077 mod pack, with
Steam/Proton detection, game-build tracking, dependency handling, a built-in
Nexus store, and a playstyle selector for multiplayer providers.

## Status

This is an early but working prototype. It currently:

- Detects the Steam library and the Cyberpunk 2077 install (`appmanifest_1091500.acf`)
- Reads and displays the installed Steam `buildid`
- Owns its managed mod library (`<Steam library>/ncpd-mods` or
  `~/.local/share/ncpd/mods`; `NCPD_MODS_DIR` or Settings
  overrides it) and shows name/author/version/source/size for every mod
- Scans the whole Cyberpunk Steam directory read-only (REDmod `mods`, CET,
  RED4EXT plugins, `archive/pc/mod`, `r6/tweaks`, `r6/scripts`, `r6/input`,
  `r6/audioware`, and loose top-level mod DLLs) plus Amethyst's staging and
  config folders without modifying them
- Marks user-supplied personal-overlay folders (default prefix `Sky0_`) separately
- Loads and validates the pack manifest (`pack/pack.json`): schema, groups,
  unknown dependencies, and dependency cycles
- Resolves a playstyle to the required-dependency closure
- Writes a local overlay manifest (`local-pack.json`) with SHA-256 hashes of
  the user's own mod folders
- Uses the built-in NCPD tactical theme: near-black navy surfaces, thin
  blue-gray borders, cyan accents, a yellow Deploy & Launch CTA, red violation
  panels, condensed/monospace readouts, eased transitions, and slide/fade stack
  navigation
- Launches Cyberpunk 2077 through Steam/Proton from a prominent Play button and
  reports when the game process is running
- Records a dependency-safe user selection (`selection.json`) with optional
  group and per-mod toggles, and offers “disable dependents too”
- Builds a deployment plan from the enabled mods and the scanned folders
- Deploys with a journaled hardlink staging area, verifies hashes, and
  undeploys only files it created
- Merges the local overlay into the public pack for display and deployment
- Installs mod archives safely (zip/7z/rar/tar), rejecting traversal, links,
  and device nodes, with FOMOD defaults and `meta.ini` metadata
- Gates the Nexus store behind sign-in (OAuth or a personal API key, shown
  with the green “NEXUS · SIGNED IN” pill) and browses unlimited pages of
  Nexus-style thumbnail cards with search, sort (downloads, trending, updated,
  newest), category, and hide-18+ filters, Previous/Next paging, and a
  configurable page size; each page replaces and unloads the previous one
- Installs the newest main file from the Nexus store in one click, downloads
  it with resume, installs it into the library, and imports it directly into
  Cyberpunk through the conflict-checked deployment journal; free accounts use
  Nexus's browser `nxm://` handoff, which NCPD resolves, downloads,
  installs, and imports on a worker thread
- Uninstalls store mods by matching `meta.ini` mod id, removing their
  journalled game files first when deployed and never touching unmanaged files
- Signs in to Nexus with OAuth 2.0 + PKCE, stores tokens in libsecret, and
  downloads files with HTTP Range resume
- Adds a header Settings button and Settings page for Nexus account settings,
  mod library / downloads / Amethyst paths, store page size and hide-18+
  default, and automatic update checks
- Checks the installed build against Steam's public build, pinned mod versions
  on Nexus, the curated pack source, and GitHub releases for NCPD
  itself, with an automatic app-update check at startup and a reminder when a
  newer release exists; on user confirmation NCPD downloads the matching
  release asset, verifies it against the release `SHA256SUMS`, installs it
  through `pkexec` with progress and error/cancel feedback, and offers to
  restart
- Shows the tactical NCPD UI: a top status bar with the NCPD badge, live
  precinct/target/deployment/violation chips and a Deploy & Launch button, a
  case-file sidebar, and a Package Registry built from the live pack, game,
  journal, and conflict state with search, dynamic filter chips, per-package
  toggles, and a compatibility case file with a Cairo schematic, conflict
  report, and directory/load-order actions
- Includes a Precinct Logs page showing the rotating diagnostic log, plus a
  dashboard, Mods page with per-mod on-disk status and a Nexus right-click
  menu, a searchable Files page with drag-and-drop archive import, playstyle
  switching, provider cards with connect links, and update panels
- Writes a rotating diagnostic log with every UI action, network/store
  request, deployment step, and fatal-signal backtrace

Not implemented yet: full provider launch/install flows (the adapters, detection,
and connect links exist) and server browsing.

## Tests

```sh
meson test -C build
```

`unit-tests` covers the pack loader/validator, dependency resolution,
provider table, overlay hashing, selection persistence, version compare,
self-update asset selection, SHA256SUMS parsing and checksum verification,
pack-mod to folder matching, settings round-trips, deployment import/remove,
store search filter JSON and files.json parsing, and source scanning. `ui-smoke` builds the real window, asserts that
its widget tree is mapped (catching the GTK3 “presented but empty” class of
bug), and can render a page to a PNG for visual inspection:

```sh
CN_SMOKE_PAGE=store CN_SMOKE_IMAGE=/tmp/ui.png ./build/ui-smoke
```

## Build

```sh
meson setup build
meson compile -C build
./build/ncpd
```

Dependencies: `gtk+-3.0`, `glib-2.0`, `gio-2.0`, `json-glib-1.0`, and Meson/Ninja.
`libsoup-3.0`, `libarchive`, `sqlite3`, and `libsecret` are detected at
configure time; with libsoup and libarchive present, Nexus downloads and
archive installs are enabled.

## Install

Prebuilt packages are published on the
[releases page](https://github.com/0pl1v10n/ncpd/releases). Each release
also attaches `pack.json`, which the Updates page uses as the curated pack
source.

Every package installs the `nxm://` scheme handler, so Nexus Mods “Mod manager
download” buttons and the OAuth callback reach NCPD. The installed pack
manifest lives at `/usr/share/ncpd/pack.json`; a user copy in
`~/.local/share/ncpd/pack.json` takes precedence.

### Debian / Ubuntu

```sh
sudo apt install ./ncpd_*_amd64.deb
```

The package is built on Ubuntu 22.04 and runs on Debian 12/13 and Ubuntu
22.04/24.04. The `Depends` line handles the `t64` library transition.

### Fedora

```sh
sudo dnf install ./ncpd-*.rpm
```

The RPM is built for the current Fedora release.

### Arch Linux

Download `PKGBUILD` from the release into an empty directory and run:

```sh
makepkg -si
```

The release build fills in the source checksum. The PKGBUILD in the repository
uses `SKIP` until a matching release exists.

### NixOS / Nix

Run without installing:

```sh
nix run github:0pl1v10n/ncpd
```

Install into a profile:

```sh
nix profile install github:0pl1v10n/ncpd
```

For NixOS, add the flake as an input and enable the module:

```nix
{
  inputs.ncpd.url = "github:0pl1v10n/ncpd";

  outputs = { self, nixpkgs, ncpd, ... }: {
    nixosConfigurations.host = nixpkgs.lib.nixosSystem {
      modules = [
        ncpd.nixosModules.default
        { programs.ncpd.enable = true; }
      ];
    };
  };
}
```

### Generic tarball

```sh
sudo tar --no-same-owner -C / -xzf ncpd-*-linux-x86_64.tar.gz
sudo update-desktop-database -q /usr/share/applications
sudo gtk-update-icon-cache -f -t /usr/share/icons/hicolor
```

The tarball has no package metadata, so install the GTK3, GLib, JSON-GLib,
libsoup3, libarchive, libsecret, sqlite, desktop-file-utils,
gtk-update-icon-cache, and hicolor-icon-theme runtime packages for your
distribution, plus polkit for in-app self-updates.

### From source

```sh
meson setup build --prefix=/usr
meson compile -C build
sudo meson install -C build
sudo update-desktop-database -q /usr/share/applications
sudo gtk-update-icon-cache -f -t /usr/share/icons/hicolor
```

## Updates

Settings stores a GitHub `owner/name` repository (default from the Meson
`github_repo` option). The **Updates** page can then:

- check the latest GitHub release and open its download page
- download the matching `.deb`, `.rpm`, Arch zip, or generic tarball on user
  confirmation, verify its SHA-256 digest against `SHA256SUMS`, install it via
  `pkexec` (cancelling authentication leaves the system unchanged), refresh
  desktop/icon caches for the generic tarball, and offer a restart. NixOS/Nix
  installs are managed by the flake, so the app directs those users to update
  the flake input instead of extracting a tarball over the Nix store
- fetch `pack.json` from
  `https://github.com/<repo>/releases/latest/download/pack.json`
- check pinned Nexus mod versions

Tagging a release (`git tag v0.2.1 && git push --tags`) runs
`.github/workflows/release.yml`, which builds and tests the app, then publishes
a `.deb`, an `.rpm`, an Arch package plus `PKGBUILD`/`SRCINFO`, a Nix flake
source archive, a generic install-tree tarball, a source archive, and
`pack.json`. Adding a mod to `pack/pack.json` and publishing a new release is
enough for installed copies to see the pack update. Pushes to `main` and pull
requests run `.github/workflows/ci.yml`, which performs the same build and test
pass.

## Command line

The GUI is the default. These commands are available for development and
scripting:

```sh
./build/ncpd --dump
./build/ncpd --validate-pack [file]
./build/ncpd --resolve <playstyle> [--pack <file>]
./build/ncpd --overlay [file] [--no-hash]
./build/ncpd --deploy [--dry-run] [--playstyle <id>]
./build/ncpd --switch <playstyle>
./build/ncpd --verify
./build/ncpd --undeploy
./build/ncpd --check-updates
./build/ncpd --download <url> --dest <file>
./build/ncpd --install-archive <file> [--name <folder>]
./build/ncpd --oauth-url [--open]
./build/ncpd --whoami
```

| Command | Purpose |
|---|---|
| `--dump` | Print Steam, game, mods, and pack status |
| `--validate-pack [file]` | Validate a manifest; exits non-zero on errors |
| `--resolve <playstyle>` | Print the enabled mod closure for a playstyle |
| `--overlay [file]` | Write `local-pack.json` from personal mods (hashes by default) |
| `--deploy` | Build and apply a hardlink deployment for the active selection |
| `--switch <id>` | Undeploy, then apply another playstyle cleanly and save it |
| `--verify` | Compare deployed files against the journal |
| `--undeploy` | Remove journalled files only |
| `--check-updates` | Compare installed/public builds and pack tested builds |
| `--download` | Resumable download to a destination file |
| `--install-archive` | Extract and install a mod archive into the mods folder |

`--overlay` defaults to `~/.local/share/ncpd/local-pack.json`. The file is
local-only: it is never uploaded, committed, or sent to a pack server.

## Configuration

Environment variables:

| Variable | Purpose |
|---|---|
| `NCPD_MODS_DIR` | Explicit mod library path (default `~/.local/share/ncpd/mods`) |
| `NCPD_LOCAL_PREFIXES` | Comma-separated folder prefixes treated as a personal overlay (default `Sky0_`) |
| `NCPD_PACK_FILE` | Explicit pack manifest path |
| `NCPD_STYLE_FILE` | Explicit stylesheet path (development) |
| `NCPD_LOG_FILE` | Explicit diagnostic log path (default `$XDG_STATE_HOME/ncpd/ncpd.log`) |
| `NCPD_NO_UPDATE_CHECK` | Disable automatic app-update checks |
| `NCPD_SETTINGS_FILE` | Explicit settings INI path (development/tests) |
| `NCPD_ICON_FILE` | Explicit PNG app logo path (development) |
| `STEAM_ROOT` | Override Steam root detection |

Every `NCPD_*` variable also accepts its legacy `CYBER_NEXUS_*` name, so
existing scripts and desktop entries keep working after the rename. Settings,
selection, pack, and mod-library paths from the old Cyber Nexus install are
imported automatically when the new locations are empty.

Settings (`~/.config/ncpd/settings.ini`, editable in the app's Settings
page) hold the Nexus OAuth client id and optional API key, the pack source URL,
the GitHub update repository, optional mod library / downloads / Amethyst
paths, the store page size, the hide-18+ default, and the automatic update
check toggle. Nexus tokens are stored in the system keyring when available.

## Layout

```
meson.build
meson_options.txt
config.h.in
pack/
  pack.json     curated pack manifest
src/
  main.c        entry point, CLI commands, GUI launch
  cn-app.c      GtkApplication
  cn-window.c   window, sidebar, pages, store UI
  cn-steam.c    Steam library/appmanifest detection, game launch
  cn-mods.c     mod library scan + meta.ini parsing
  cn-pack.c     manifest parsing, validation, lookup
  cn-deps.c     playstyle resolution + dependent checks
  cn-overlay.c  local overlay manifest generation + hashing
  cn-nexus.c    OAuth, v1 API, v2 GraphQL catalogue
  cn-store.c    Nexus store search, install, uninstall
  cn-download.c resumable HTTP downloads
  cn-archive.c  safe archive extraction and mod install
  cn-updates.c  Steam, Nexus, pack, and GitHub release checks
  cn-settings.c settings file
  cn-theme.c    NCPD tactical stylesheet loading
  cn-util.c     INI parsing, directory size, SHA-256
data/
  style.css
  *.desktop, *.metainfo.xml, *.svg
packaging/
  debian/build-deb.sh   .deb builder
  rpm/ncpd.spec  Fedora/RHEL spec
  arch/PKGBUILD         Arch package recipe
nix/module.nix          NixOS module
flake.nix               Nix package + module output
.github/workflows/release.yml
.github/workflows/ci.yml
PLAN.md         full architecture and roadmap
```
