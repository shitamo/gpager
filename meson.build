project('gpager', 'c',
  version : '0.1.0',
  license : 'GPL-2.0-or-later',
  meson_version : '>= 0.60',
  default_options : ['warning_level=2', 'c_std=gnu11'])

gtk = dependency('gtk4', version : '>= 4.12')
libarchive = dependency('libarchive', version : '>= 3.3')
sourceview = dependency('gtksourceview-5')
cmark = dependency('libcmark-gfm')
cmark_ext = meson.get_compiler('c').find_library('cmark-gfm-extensions')

add_project_arguments('-DGETTEXT_PACKAGE="gpager"',
                      '-DLOCALEDIR="' + get_option('prefix') / get_option('localedir') + '"',
                      language : 'c')
add_project_arguments('-Wno-unused-parameter', '-Wno-missing-field-initializers',
                      language : 'c')

executable('gpager',
  'src/main.c', 'src/location.c', 'src/keymap.c', 'src/assoc.c', 'src/markdown.c', 'src/csv.c', 'src/fileops.c', 'src/textconv.c', 'src/lha-lh1.c',
  dependencies : [gtk, sourceview, libarchive, cmark, cmark_ext],
  install : true)

install_data('data/gpager.desktop',
  install_dir : get_option('datadir') / 'applications')
install_data('data/icons/gpager.svg',
  install_dir : get_option('datadir') / 'icons' / 'hicolor' / 'scalable' / 'apps')
install_man('data/gpager.1')
install_man('data/ja/gpager.1', locale : 'ja')

subdir('po')

test_exe = executable('test-textconv',
  'tests/test-textconv.c', 'src/textconv.c',
  dependencies : [dependency('glib-2.0')],
  install : false)
test('textconv', test_exe)

test_keymap = executable('test-keymap',
  'tests/test-keymap.c', 'src/keymap.c',
  dependencies : [gtk],
  install : false)
test('keymap', test_keymap)

test_assoc = executable('test-assoc',
  'tests/test-assoc.c', 'src/assoc.c',
  dependencies : [dependency('glib-2.0')],
  install : false)
test('assoc', test_assoc)

test_fileops = executable('test-fileops',
  'tests/test-fileops.c', 'src/fileops.c', 'src/textconv.c',
  dependencies : [dependency('gio-2.0')],
  install : false)
test('fileops', test_fileops)
