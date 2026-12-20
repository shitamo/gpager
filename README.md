# gpager

English | [日本語](README.ja.md)

A file pager. The list of files is on the left and the contents of the chosen file on the right. An archive is entered like a directory, and so is an archive in an archive.

The charset of both the file names and the texts is detected, as they are not written anywhere.

The user interface is in English, and in Japanese when the locale (`LANG`, `LC_MESSAGES` or `LANGUAGE`) is Japanese.

## Features

- Go through directories and archives in the same way (zip, lzh/lha, rar, 7z, tar, tar.gz/bz2/xz/zst, cab, iso, cpio and the others libarchive reads)
- Enter an archive in an archive (an lzh in a zip and so on). It is unpacked in memory, so no temporary file is made
- Unpack `-lh1-` of LHarc 1.x (libarchive cannot read it; the bundled lha-lh1.c does)
- Show a file packed alone with gzip, bzip2, xz and so on (`README.gz`) unpacked
- Charset detection of file names: the names that are not UTF-8 are taken together, in a directory or an archive, and guessed to be Shift_JIS, EUC-JP or ISO-2022-JP. Unreadable bytes are shown like `%8A`. The charset can be fixed in the menu
  - A name with the UTF-8 flag of zip is taken as UTF-8
  - A Shift_JIS second byte that is `\` (as in 表, ソ, 能) is not mistaken for a path separator
- Charset detection of texts: BOM, UTF-16 (also without BOM), UTF-8, Shift_JIS (CP932, with the NEC extensions), EUC-JP, ISO-2022-JP, Latin-1. The drop-down in the header bar changes it by hand
- For texts of the PC-98 days
  - Colors of `ESC [ 3x m` and so on (also 16 to 23 of PC-98) are shown as colors. This can be turned off in the menu
  - Nothing after `^Z` (EOF) is shown
  - PC-98 style black background (the text only)
  - If a font whose kanji are twice as wide as the half-width characters is installed (Noto Sans Mono CJK JP and so on), it is used from the start, so the ruled lines and tables line up
- Dark mode: "Appearance" in the menu: follow the system, light or dark. The colored text gets colors that suit the background
- Open the chosen file in an editor (the v key, the "Editor" button of the header bar, the menu)
  - Set the command in "Editor settings…" of the menu. `%f` is the file name and `%l` the number of the line shown (e.g. `emacs +%l %f`, `mlterm -e vim +%l %f`). If it is empty, the default application for text of the desktop is used
  - A file in an archive is extracted to a temporary file (read only) and opened. Changing it does not change the archive
- Extract ("Extract…" in the right click menu of the list, x in the list, "Extract…" in the menu)
  - The right click menu has open, open in editor, extract, mark / unmark (with the keyboard: the Menu key or Shift+F10). Right clicking a marked row acts on everything marked
  - What is marked in the left column of the list (click, Insert or m to mark and go to the next, Ctrl+A for all) is extracted, or the selected one if nothing is marked
  - In an archive, the selected files are extracted. A directory is extracted with its contents
  - If an archive file is selected (one in the list, or one in an archive), the whole archive is extracted. If several are selected, each goes into a directory named after the archive
  - The destination is asked every time. At first it is "the place of the archive / the name of the archive" (it can be changed, or chosen with "Browse…")
  - File names are written in UTF-8 (also those in Shift_JIS or EUC-JP). The dates are those in the archive. `-lh1-` can be extracted too
  - If a file with the same name exists in the destination, it asks whether to overwrite or to keep it. A progress bar is shown while extracting, and it can be canceled
- Search the names in the list (/ or Ctrl+F in the list). The cursor moves to a matching name as you type
  - ↓ ↑ (or the arrows of the search bar, F3 / Shift+F3) go to the next / previous match. Enter goes back to the list to work from there, Esc closes the bar
  - Case and full-width / half-width are not distinguished (ｼﾌﾄ finds シフト, readme finds ＲＥＡＤＭＥ)
  - With `*` and `?` it is a pattern of the whole name (e.g. `*.txt`, `IMG_????.JPG`)
  - The "Mark all" button marks every match (to copy or extract them and so on)
- CSV / TSV in aligned columns (the "CSV" button of the tool bar, Ctrl+J, the menu)
  - `.csv` `.tsv` `.tab` `.psv` are aligned when opened (this can be turned off in the menu). Toggle "CSV" to see the original text
  - The delimiter is detected (comma, tab, semicolon, vertical bar), or chosen in "CSV delimiter" of the menu (space is possible too)
  - The columns line up by the real width of the glyphs, also with Japanese (full-width) characters. Columns of numbers are right aligned
  - Each column has its color. The first row is shown as a header and stays at the top when scrolling down
  - Long cells are cut at 40 characters (this can be turned off in the menu). Quoted cells and line breaks in cells (shown as ↵) are supported
  - The header, the colors and the cutting can each be switched in the menu
- File operations (right click menu, "File operations" of the menu, keys). The target is what is marked, or the selected one if nothing is marked
  - Copy (c) and move (Shift+M): the destination is asked every time (at first the last one). Directories go with their contents. If the same name exists, it asks whether to overwrite or keep; directories are merged. A progress bar is shown and it can be canceled
  - Move to Trash (Delete): it can be restored from the Trash. For "Delete permanently" (Shift+Delete) the default of the confirmation is "Cancel"
  - Rename (F2), new folder (F7)
  - Convert name to UTF-8: a name in Shift_JIS and so on (shown in italics) is replaced by the UTF-8 name shown
  - Change attributes (a): the modification time and the permissions can be changed
    - The date is given as a day (it can be chosen in a calendar too) and hours:minutes:seconds, and there is a "Now" button. If "Change the modification time" is not checked, the time is left as it is
    - The permissions are read / write / execute of the owner, the group and the others. The octal value (644 and so on) is shown too
    - When several items are changed together, the items that differ among the files are shown as "–", and only the items you touch are applied to all (e.g. add the write permission of the group only)
    - For a symbolic link the time of the link itself is changed and the permissions are not. Items in an archive are not targets
  - Archives are read only (use "Extract" to take files out)
- Open with a command associated with the extension ("File associations…" in the menu)
  - E.g. `jpg jpeg png gif` → `eog %f`, `pdf` → `evince %f`. Any number of extensions separated by spaces, also double ones like `tar.gz` (the longer match wins)
  - Enter in the list (open) opens with the associated command. Shift+Enter opens without it (enter an archive / read the text)
  - A file in an archive is extracted to a temporary file and passed
  - The settings are saved as `extensions=command` in `~/.config/gpager/assoc.ini`
- Show Markdown rendered (Ctrl+M, the "MD" button of the header bar, the menu). Headings, emphasis, strikethrough, lists, task lists, quotes, code, tables, links and so on are supported, the way GitHub writes them
  - Files like .md / .markdown are rendered from the start ("Render Markdown files (.md) automatically" in the menu turns it off). Other files can be rendered with the MD button
  - "Markdown dialect" in the menu chooses how it is read: GitHub (GFM, `~single~` is strikethrough too) / GitHub (strikethrough only with `~~`; two paths starting with `~/` are not spoiled) / CommonMark (no tables, strikethrough, task lists, autolinks or footnotes)
- Line numbers (Ctrl+L, "Show line numbers" in the menu). A wrapped line counts as one
  - The text and background colors of the line numbers can be set in "Line number colors…" of the menu (the theme colors if not set)
- TAB width: 2, 4 or 8 characters (Ctrl+T cycles 8→4→2, "TAB width" in the menu). The width is shown in the status bar
- Binary files are shown as a hex dump (the Hex button switches at any time)
- Search in the text, wrapping of long lines, open by drag and drop

## Keys

One key is bound to one command, and any number of keys can be bound to the same command. By default both the cursor keys and vi style keys (j k h l g G and so on) work.

F1 (or "Key bindings…" in the menu) opens the table of key bindings. One row is one binding (where, key, function).

- Press the key column to open "Key to assign", press the key and then OK
- Choose where and the function in the drop-downs
- "Edit" menu: add an entry / delete the selected entry / reset to the default key bindings / import… / export…
- If keys overlap (in the same place, or with "Anywhere"), it is shown below and OK cannot be pressed until it is fixed
- OK applies, Cancel keeps it as it was

| Where | Function | Default keys |
|---|---|---|
| List | Up / down | ↑ k / ↓ j |
| | Previous / next page | PageUp Ctrl+U / PageDown Ctrl+D |
| | To the top / end | Home g / End G |
| | Open (associated command / enter a directory or archive / go to the text) | Enter → l |
| | Open without the associations | Shift+Enter |
| | To the parent directory (leave an archive) | BackSpace ← h |
| | Turn the text pages | Space / Shift+Space |
| | Move to the text | Tab |
| | Mark / unmark, all | Insert m / Ctrl+A |
| | Search names | / Ctrl+F |
| | Extract | x |
| | Right click menu | Menu Shift+F10 |
| | Copy / move | c / Shift+M |
| | Rename / new folder | F2 / F7 |
| | Change attributes (date and permissions) | a |
| | Move to Trash / delete permanently | Delete / Shift+Delete |
| Text | Up / down one line | ↑ k / ↓ j Enter |
| | Previous / next page | PageUp b Shift+Space Ctrl+B / PageDown Space f |
| | Up / down half a page | u Ctrl+U / d Ctrl+D |
| | To the top / end | Home g < / End G > |
| | Scroll left / right (no wrapping) | H / L |
| | Next / previous file | n / p |
| | Find | / |
| | Back to the list | Esc q BackSpace ← h Tab |
| Anywhere | Find / next / previous | Ctrl+F / F3 Ctrl+G / Shift+F3 Ctrl+Shift+G |
| | To the parent directory | Alt+↑ |
| | Open / reload | Ctrl+O / F5 Ctrl+R |
| | Hidden files / wrapping / hex dump | Ctrl+H / Ctrl+W / Ctrl+X |
| | Next text encoding / back to auto detection | Ctrl+E / Ctrl+Shift+E |
| | Open in editor | v Ctrl+Enter |
| | Line numbers / TAB width | Ctrl+L / Ctrl+T |
| | Rendered Markdown | Ctrl+M |
| | CSV column view | Ctrl+J |
| | Key bindings | F1 |
| | Quit | Ctrl+Q |

The bindings are saved in `~/.config/gpager/keys.ini` as `command=key;key` (e.g. `list.down=Down;j`). They can be edited by hand. Commands that are not in the file get their default keys.

## Usage

```
gpager                  # the current directory
gpager ~/Downloads      # a directory
gpager FOO.LZH          # list the inside of an archive
gpager README.DOC       # show that file
```

The settings are saved in `~/.config/gpager/settings.ini` and the key bindings in `~/.config/gpager/keys.ini`.

## Languages

The messages are translated with gettext (`po/`). The user interface is English, and Japanese when the locale is Japanese, e.g. `LANG=ja_JP.UTF-8` (the locale has to be installed in the system; `LANGUAGE=ja` also works). `LANGUAGE=en gpager` forces English. To add a language, copy `po/gpager.pot` to `po/<lang>.po`, translate it and add `<lang>` to `po/LINGUAS`.

## Build

```
sudo apt install meson gettext libgtk-4-dev libgtksourceview-5-dev libarchive-dev \
     libcmark-gfm-dev libcmark-gfm-extensions-dev
meson setup build
ninja -C build
meson test -C build
```

Debian package:

```
dpkg-buildpackage -us -uc -b
```

GTK 4.12 or later, GtkSourceView 5, libarchive 3.3 or later and cmark-gfm are needed.

## License

GPL-2.0-or-later
