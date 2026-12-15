project('cyber-nexus', 'c',
  version: '0.1.3',
  license: 'GPL-3.0-or-later',
  meson_version: '>=0.60.0',
  default_options: [
    'c_std=c11',
    'warning_level=2',
    'buildtype=debugoptimized',
  ])

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
glib_dep    = dependency('glib-2.0', version: '>=2.66')
gobject_dep = dependency('gobject-2.0')
gio_dep     = dependency('gio-2.0')
gtk_dep     = dependency('gtk+-3.0', version: '>=3.24')
json_dep    = dependency('json-glib-1.0')

# Optional dependencies for later milestones. The prototype compiles without
# them; the build enables the relevant code paths as they land.
libsoup_dep    = dependency('libsoup-3.0', required: false)
libarchive_dep = dependency('libarchive', required: false)
sqlite_dep     = dependency('sqlite3', required: false)
libsecret_dep  = dependency('libsecret-1', required: false)

cc = meson.get_compiler('c')

conf = configuration_data()
conf.set('VERSION', meson.project_version())
conf.set('DATADIR', join_paths(get_option('prefix'), get_option('datadir'),
                               'cyber-nexus'))
conf.set('GITHUB_REPO', get_option('github_repo'))
conf.set('HAVE_LIBSOUP', libsoup_dep.found())
conf.set('HAVE_LIBARCHIVE', libarchive_dep.found())
conf.set('HAVE_SQLITE', sqlite_dep.found())
conf.set('HAVE_LIBSECRET', libsecret_dep.found())
conf.set('HAVE_EXECINFO', cc.has_header('execinfo.h'))
configure_file(input: 'config.h.in', output: 'config.h', configuration: conf)

# Fatal-signal backtraces keep function names when installed with symbols.
add_project_link_arguments('-rdynamic', language: 'c')

deps = [glib_dep, gobject_dep, gio_dep, gtk_dep, json_dep]
foreach d : [libsoup_dep, libarchive_dep, sqlite_dep, libsecret_dep]
  if d.found()
    deps += d
  endif
endforeach

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
core_sources = files(
  'src/cn-app.c',
  'src/cn-window.c',
  'src/cn-steam.c',
  'src/cn-mods.c',
  'src/cn-pack.c',
  'src/cn-deps.c',
  'src/cn-selection.c',
  'src/cn-deploy.c',
  'src/cn-install.c',
  'src/cn-log.c',
  'src/cn-overlay.c',
  'src/cn-updates.c',
  'src/cn-settings.c',
  'src/cn-nexus.c',
  'src/cn-download.c',
  'src/cn-archive.c',
  'src/cn-store.c',
  'src/cn-provider.c',
  'src/cn-theme.c',
  'src/cn-util.c',
)

# Everything except main() is a static library so tests can link it directly.
cn_core = static_library('cyber-nexus-core',
  core_sources,
  include_directories: include_directories('src', '.'),
  dependencies: deps,
)

executable('cyber-nexus',
  'src/main.c',
  include_directories: include_directories('src', '.'),
  link_with: cn_core,
  dependencies: deps,
  install: true,
)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
ui_smoke = executable('ui-smoke',
  'tests/ui-smoke.c',
  include_directories: include_directories('src', '.'),
  link_with: cn_core,
  dependencies: deps,
)

test('ui-smoke', ui_smoke,
  env: [
    'XDG_DATA_HOME=' + join_paths(meson.current_build_dir(), 'test-data'),
    'XDG_CONFIG_HOME=' + join_paths(meson.current_build_dir(), 'test-config'),
    'CYBER_NEXUS_MODS_DIR=' + join_paths(meson.current_build_dir(), 'test-mods'),
    'CYBER_NEXUS_PACK_FILE=' + join_paths(meson.project_source_root(), 'pack', 'pack.json'),
    'CYBER_NEXUS_NO_UPDATE_CHECK=1',
    'STEAM_ROOT=' + join_paths(meson.current_build_dir(), 'test-steam'),
  ],
  timeout: 30,
)

unit_tests = executable('unit-tests',
  'tests/unit-tests.c',
  include_directories: include_directories('src', '.'),
  link_with: cn_core,
  dependencies: deps,
)

test('unit-tests', unit_tests, timeout: 60)

# ---------------------------------------------------------------------------
# Data
# ---------------------------------------------------------------------------
datadir = get_option('datadir')

install_data('data/io.github._0pl1v10n.CyberNexus.desktop',
  install_dir: join_paths(datadir, 'applications'))
install_data('data/io.github._0pl1v10n.CyberNexus.metainfo.xml',
  install_dir: join_paths(datadir, 'metainfo'))
install_data('data/style.css',
  install_dir: join_paths(datadir, 'cyber-nexus'))
install_data('data/io.github._0pl1v10n.CyberNexus.svg',
  install_dir: join_paths(datadir, 'icons', 'hicolor', 'scalable', 'apps'))

foreach size : ['16', '32', '48', '64', '128', '256', '512']
  install_data(
    'data/icons/io.github._0pl1v10n.CyberNexus-' + size + '.png',
    rename: 'io.github._0pl1v10n.CyberNexus.png',
    install_dir: join_paths(datadir, 'icons', 'hicolor',
                            size + 'x' + size, 'apps'))
endforeach
install_data('pack/pack.json',
  install_dir: join_paths(datadir, 'cyber-nexus'))
install_data('LICENSE',
  install_dir: join_paths(datadir, 'licenses', 'cyber-nexus'))

summary({
  'Version': meson.project_version(),
  'GTK': gtk_dep.version(),
  'libsoup (optional)': libsoup_dep.found(),
  'libarchive (optional)': libarchive_dep.found(),
  'sqlite (optional)': sqlite_dep.found(),
  'libsecret (optional)': libsecret_dep.found(),
}, section: 'Cyber Nexus')
