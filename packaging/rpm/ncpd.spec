%global debug_package %{nil}

Name:           ncpd
Version:        0.2.0
Release:        1%{?dist}
Summary:        Curated Cyberpunk 2077 mod pack manager
License:        GPL-3.0-or-later
URL:            https://github.com/0pl1v10n/ncpd
Source0:        %{name}-%{version}.tar.gz

BuildRequires:  meson
BuildRequires:  ninja-build
BuildRequires:  gcc
BuildRequires:  pkgconfig(glib-2.0)
BuildRequires:  pkgconfig(gobject-2.0)
BuildRequires:  pkgconfig(gio-2.0)
BuildRequires:  pkgconfig(gtk+-3.0)
BuildRequires:  pkgconfig(json-glib-1.0)
BuildRequires:  pkgconfig(libsoup-3.0)
BuildRequires:  pkgconfig(libarchive)
BuildRequires:  pkgconfig(libsecret-1)
BuildRequires:  pkgconfig(sqlite3)

Requires:       desktop-file-utils
Requires:       hicolor-icon-theme

%description
NCPD is a native GTK3 manager for a curated Cyberpunk 2077 mod pack.
It detects Steam/Proton installations, tracks the installed game build,
validates dependencies, deploys and undeploys mods with a journal, and browses
the Nexus Mods catalogue. Free Nexus accounts use the browser nxm:// handoff;
Premium accounts can install directly.

%prep
%autosetup -n %{name}-%{version}

%build
%meson -Dgithub_repo=0pl1v10n/ncpd
%meson_build

%install
%meson_install

%files
%license %{_datadir}/licenses/%{name}/LICENSE
%{_bindir}/%{name}
%{_datadir}/applications/io.github._0pl1v10n.NCPD.desktop
%{_datadir}/metainfo/io.github._0pl1v10n.NCPD.metainfo.xml
%{_datadir}/ncpd/
%{_datadir}/icons/hicolor/*/apps/io.github._0pl1v10n.NCPD.*

%changelog
* Thu Dec 17 2026 0pl1v10n <0pl1v10n@users.noreply.github.com> - 0.2.0-1
- Rename the project, binary, app id, data directory, and repository to NCPD,
  migrating legacy Cyber Nexus settings, selection, pack, and mod libraries.
- Overhaul the UI into the NCPD tactical layout with a top status bar, case-file
  sidebar, Package Registry with live deployment status, compatibility report,
  and Precinct Logs.
- Add Cairo schematic and live deployment metrics to the case file.
- Keep the existing Steam/Proton launch, Nexus store, archives, profiles, and
  update checks.

* Thu Dec 17 2026 0pl1v10n <0pl1v10n@users.noreply.github.com> - 0.1.4-1
- Add page-by-page Nexus store browsing with page size, search, sort,
  category, and hide-adult filters.
- Fix Nexus file list parsing for wrapped files.json responses.
- Download, install, and import store mods directly into Cyberpunk with
  safe journal conflict checks; free accounts use the nxm:// handoff.
- Remove journalled game files when uninstalling a deployed store mod.
- Scan the full Cyberpunk install and Amethyst staging/config folders.
- Add a Settings header button and expanded Settings for paths, store page
  size, hide-adult default, and automatic update checks.
- Show the new app logo in the sidebar and window icon.
- Log UI actions and add tests for store parsing, settings, deployment
  import/remove, and source scanning.

* Tue Dec 15 2026 0pl1v10n <0pl1v10n@users.noreply.github.com> - 0.1.3-1
- Add hover borders and a subtle lift to store cards.
- Use the new NCPD icon in the hicolor icon theme.
- Add persistent logs, terminal diagnostics, and fatal-signal backtraces.
- Add log-file, verbose, and version command-line options.

* Tue Dec 15 2026 0pl1v10n <0pl1v10n@users.noreply.github.com> - 0.1.2-1
- Treat a saved Nexus API key as signed in and gate the store behind sign-in.
- Redesign the Nexus store as a thumbnail grid.
- Package the Arch release as a zip containing PKGBUILD, .SRCINFO, and the package.

* Sun Dec 13 2026 0pl1v10n <0pl1v10n@users.noreply.github.com> - 0.1.1-1
- Check for NCPD updates automatically at startup and show a reminder.
- Generate release notes with the changes since the previous tag.

* Sun Dec 13 2026 0pl1v10n <0pl1v10n@users.noreply.github.com> - 0.1.0-1
- Initial package.
