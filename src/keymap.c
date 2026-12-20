/* -*- Mode: C; tab-width: 3; indent-tabs-mode: nil; c-basic-offset: 3 -*- */

/*
 * gpager - a file pager
 * Copyright (C) 2026 shitamo
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include <glib/gi18n.h>
#include <string.h>

#include <glib/gstdio.h>

#include "keymap.h"

#define GROUP  "keys"

typedef struct {
   const gchar  *id;          /* in keys.ini */
   GpKeyContext  ctx;
   const gchar  *label;
   const gchar  *defaults;    /* ";" between keys */
} Command;

static const Command commands[GP_N_CMD] = {
   [GP_CMD_LIST_UP]             = { "list.up",             GP_KEY_CTX_LIST, N_("Up"), "Up;k" },
   [GP_CMD_LIST_DOWN]           = { "list.down",           GP_KEY_CTX_LIST, N_("Down"), "Down;j" },
   [GP_CMD_LIST_PAGE_UP]        = { "list.page-up",        GP_KEY_CTX_LIST, N_("Previous page"), "Page_Up;<Control>u" },
   [GP_CMD_LIST_PAGE_DOWN]      = { "list.page-down",      GP_KEY_CTX_LIST, N_("Next page"), "Page_Down;<Control>d" },
   [GP_CMD_LIST_TOP]            = { "list.top",            GP_KEY_CTX_LIST, N_("To the top"), "Home;g" },
   [GP_CMD_LIST_BOTTOM]         = { "list.bottom",         GP_KEY_CTX_LIST, N_("To the end"), "End;<Shift>g" },
   [GP_CMD_LIST_OPEN]           = { "list.open",           GP_KEY_CTX_LIST, N_("Open (enter a directory or archive / go to the text)"), "Return;KP_Enter;Right;l" },
   [GP_CMD_LIST_OPEN_PLAIN]     = { "list.open-plain",     GP_KEY_CTX_LIST, N_("Open without the associations (enter an archive / go to the text)"), "<Shift>Return" },
   [GP_CMD_LIST_PARENT]         = { "list.parent",         GP_KEY_CTX_LIST, N_("To the parent directory (leave an archive)"), "BackSpace;Left;h" },
   [GP_CMD_LIST_TEXT_PAGE_DOWN] = { "list.text-page-down", GP_KEY_CTX_LIST, N_("Text: next page"), "space" },
   [GP_CMD_LIST_TEXT_PAGE_UP]   = { "list.text-page-up",   GP_KEY_CTX_LIST, N_("Text: previous page"), "<Shift>space" },
   [GP_CMD_LIST_FOCUS_TEXT]     = { "list.focus-text",     GP_KEY_CTX_LIST, N_("Move to the text"), "Tab" },

   [GP_CMD_LIST_MARK]           = { "list.mark",           GP_KEY_CTX_LIST, N_("Mark / unmark (and go to the next)"), "Insert;m" },
   [GP_CMD_LIST_MARK_ALL]       = { "list.mark-all",       GP_KEY_CTX_LIST, N_("Mark / unmark all"), "<Control>a" },
   [GP_CMD_LIST_EXTRACT]        = { "list.extract",        GP_KEY_CTX_LIST, N_("Extract (the marked ones, or the selected one)"), "x" },

   [GP_CMD_LIST_MENU]           = { "list.menu",           GP_KEY_CTX_LIST, N_("Menu (same as right click)"), "Menu;<Shift>F10" },

   [GP_CMD_LIST_COPY]           = { "list.copy",           GP_KEY_CTX_LIST, N_("Copy"), "c" },
   [GP_CMD_LIST_MOVE]           = { "list.move",           GP_KEY_CTX_LIST, N_("Move"), "<Shift>m" },
   [GP_CMD_LIST_RENAME]         = { "list.rename",         GP_KEY_CTX_LIST, N_("Rename"), "F2" },
   [GP_CMD_LIST_TRASH]          = { "list.trash",          GP_KEY_CTX_LIST, N_("Trash"), "Delete" },
   [GP_CMD_LIST_DELETE]         = { "list.delete",         GP_KEY_CTX_LIST, N_("Delete permanently"), "<Shift>Delete" },
   [GP_CMD_LIST_MKDIR]          = { "list.mkdir",          GP_KEY_CTX_LIST, N_("New folder"), "F7" },
   [GP_CMD_LIST_TO_UTF8]        = { "list.to-utf8",        GP_KEY_CTX_LIST, N_("Convert name to UTF-8"), "" },

   [GP_CMD_LIST_SEARCH]         = { "list.search",         GP_KEY_CTX_LIST, N_("Search names"), "slash" },

   [GP_CMD_LIST_ATTR]           = { "list.attributes",     GP_KEY_CTX_LIST, N_("Change attributes (date and permissions)"), "a" },

   [GP_CMD_TEXT_LINE_UP]        = { "text.line-up",        GP_KEY_CTX_TEXT, N_("Up one line"), "Up;k" },
   [GP_CMD_TEXT_LINE_DOWN]      = { "text.line-down",      GP_KEY_CTX_TEXT, N_("Down one line"), "Down;j;Return" },
   [GP_CMD_TEXT_PAGE_UP]        = { "text.page-up",        GP_KEY_CTX_TEXT, N_("Previous page"), "Page_Up;b;<Shift>space;<Control>b" },
   [GP_CMD_TEXT_PAGE_DOWN]      = { "text.page-down",      GP_KEY_CTX_TEXT, N_("Next page"), "Page_Down;space;f" },
   [GP_CMD_TEXT_HALF_UP]        = { "text.half-up",        GP_KEY_CTX_TEXT, N_("Up half a page"), "u;<Control>u" },
   [GP_CMD_TEXT_HALF_DOWN]      = { "text.half-down",      GP_KEY_CTX_TEXT, N_("Down half a page"), "d;<Control>d" },
   [GP_CMD_TEXT_TOP]            = { "text.top",            GP_KEY_CTX_TEXT, N_("To the top"), "Home;g;less" },
   [GP_CMD_TEXT_BOTTOM]         = { "text.bottom",         GP_KEY_CTX_TEXT, N_("To the end"), "End;<Shift>g;greater" },
   [GP_CMD_TEXT_SCROLL_LEFT]    = { "text.scroll-left",    GP_KEY_CTX_TEXT, N_("Scroll left (no wrapping)"), "<Shift>h" },
   [GP_CMD_TEXT_SCROLL_RIGHT]   = { "text.scroll-right",   GP_KEY_CTX_TEXT, N_("Scroll right (no wrapping)"), "<Shift>l" },
   [GP_CMD_TEXT_NEXT_FILE]      = { "text.next-file",      GP_KEY_CTX_TEXT, N_("Next file"), "n" },
   [GP_CMD_TEXT_PREV_FILE]      = { "text.prev-file",      GP_KEY_CTX_TEXT, N_("Previous file"), "p" },
   [GP_CMD_TEXT_FOCUS_LIST]     = { "text.focus-list",     GP_KEY_CTX_TEXT, N_("Back to the list"), "Escape;q;BackSpace;Left;h;Tab" },
   [GP_CMD_TEXT_SEARCH]         = { "text.search",         GP_KEY_CTX_TEXT, N_("Find"), "slash" },

   [GP_CMD_FIND]                = { "find",                GP_KEY_CTX_ALL,  N_("Find (names in the list, text in the text)"), "<Control>f" },
   [GP_CMD_FIND_NEXT]           = { "find-next",           GP_KEY_CTX_ALL,  N_("Find next"), "F3;<Control>g" },
   [GP_CMD_FIND_PREV]           = { "find-prev",           GP_KEY_CTX_ALL,  N_("Find previous"), "<Shift>F3;<Control><Shift>g" },
   [GP_CMD_PARENT]              = { "parent",              GP_KEY_CTX_ALL,  N_("To the parent directory"), "<Alt>Up" },
   [GP_CMD_OPEN]                = { "open",                GP_KEY_CTX_ALL,  N_("Open file…"), "<Control>o" },
   [GP_CMD_RELOAD]              = { "reload",              GP_KEY_CTX_ALL,  N_("Reload"), "F5;<Control>r" },
   [GP_CMD_HIDDEN]              = { "hidden",              GP_KEY_CTX_ALL,  N_("Toggle hidden files"), "<Control>h" },
   [GP_CMD_WRAP]                = { "wrap",                GP_KEY_CTX_ALL,  N_("Toggle line wrapping"), "<Control>w" },
   [GP_CMD_HEX]                 = { "hex",                 GP_KEY_CTX_ALL,  N_("Toggle hex dump"), "<Control>x" },
   [GP_CMD_ANSI]                = { "ansi",                GP_KEY_CTX_ALL,  N_("Toggle escape sequence colors"), "" },
   [GP_CMD_PC98]                = { "pc98",                GP_KEY_CTX_ALL,  N_("Toggle PC-98 style colors"), "" },
   [GP_CMD_ENC_NEXT]            = { "encoding-next",       GP_KEY_CTX_ALL,  N_("Next text encoding"), "<Control>e" },
   [GP_CMD_ENC_AUTO]            = { "encoding-auto",       GP_KEY_CTX_ALL,  N_("Text encoding: back to auto detection"), "<Control><Shift>e" },
   [GP_CMD_EDIT]                = { "edit",                GP_KEY_CTX_ALL,  N_("Open in editor"), "v;<Control>Return" },
   [GP_CMD_LINE_NUMBERS]        = { "line-numbers",        GP_KEY_CTX_ALL,  N_("Toggle line numbers"), "<Control>l" },
   [GP_CMD_MARKDOWN]            = { "markdown",            GP_KEY_CTX_ALL,  N_("Toggle rendered Markdown"), "<Control>m" },
   [GP_CMD_CSV]                 = { "csv",                 GP_KEY_CTX_ALL,  N_("Toggle CSV column view"), "<Control>j" },
   [GP_CMD_TAB_WIDTH]           = { "tab-width",           GP_KEY_CTX_ALL,  N_("Cycle TAB width (8→4→2)"), "<Control>t" },
   [GP_CMD_KEYS_HELP]           = { "keys",                GP_KEY_CTX_ALL,  N_("Key bindings (list and settings)"), "F1" },
   [GP_CMD_QUIT]                = { "quit",                GP_KEY_CTX_ALL,  N_("Quit"), "<Control>q" },
};

static const gchar *ctx_labels[GP_KEY_N_CTX] = {
   N_("List"), N_("Text"), N_("Anywhere"),
};

struct _GpKeymap {
   GPtrArray *keys[GP_N_CMD];    /* gchar *, normalized, NULL-terminated */
};


GpKeyContext
gp_command_context (GpCommand cmd)
{
   g_return_val_if_fail (cmd < GP_N_CMD, GP_KEY_CTX_ALL);
   return commands[cmd].ctx;
}

const gchar *
gp_command_label (GpCommand cmd)
{
   g_return_val_if_fail (cmd < GP_N_CMD, "?");
   return _(commands[cmd].label);
}

const gchar *
gp_context_label (GpKeyContext ctx)
{
   g_return_val_if_fail (ctx < GP_KEY_N_CTX, "?");
   return _(ctx_labels[ctx]);
}


/******************************************************************************
 *
 *   names of keys
 *
 ******************************************************************************/
#define MODS (GDK_CONTROL_MASK | GDK_SHIFT_MASK | GDK_ALT_MASK | GDK_SUPER_MASK \
              | GDK_META_MASK | GDK_HYPER_MASK)

/* one form for each key: an upper case letter is Shift and the letter,
   Shift+Tab is Shift and Tab */
static gchar *
key_name (guint keyval, GdkModifierType mods)
{
   guint lower = gdk_keyval_to_lower (keyval);

   mods &= MODS;
   if (lower != keyval) {
      keyval = lower;
      mods |= GDK_SHIFT_MASK;
   }
   if (keyval == GDK_KEY_ISO_Left_Tab) {
      keyval = GDK_KEY_Tab;
      mods |= GDK_SHIFT_MASK;
   }
   if (!keyval) return NULL;
   return gtk_accelerator_name (keyval, mods);
}

static gboolean
is_modifier (guint keyval)
{
   switch (keyval) {
   case GDK_KEY_Shift_L: case GDK_KEY_Shift_R:
   case GDK_KEY_Control_L: case GDK_KEY_Control_R:
   case GDK_KEY_Alt_L: case GDK_KEY_Alt_R:
   case GDK_KEY_Meta_L: case GDK_KEY_Meta_R:
   case GDK_KEY_Super_L: case GDK_KEY_Super_R:
   case GDK_KEY_Hyper_L: case GDK_KEY_Hyper_R:
   case GDK_KEY_ISO_Level3_Shift: case GDK_KEY_ISO_Level5_Shift:
   case GDK_KEY_Caps_Lock: case GDK_KEY_Shift_Lock: case GDK_KEY_Num_Lock:
      return TRUE;
   default:
      return FALSE;
   }
}

gchar *
gp_key_from_event (guint keyval, GdkModifierType state, GdkModifierType consumed)
{
   if (is_modifier (keyval)) return NULL;
   /* a Shift that made the key (? of Shift+/) is in the key already;
      a Shift that made a capital letter is kept (key_name ()) */
   if (gdk_keyval_to_lower (keyval) == keyval && keyval != GDK_KEY_ISO_Left_Tab)
      state &= ~consumed;
   return key_name (keyval, state);
}

gchar *
gp_key_normalize (const gchar *name)
{
   guint keyval = 0;
   GdkModifierType mods = 0;

   if (!name || !*name) return NULL;
   if (!gtk_accelerator_parse (name, &keyval, &mods) || !keyval) return NULL;
   /* "J" (GTK takes it as j): Shift+J, as it is typed */
   {
      const gchar *base = strrchr (name, '>');
      base = base ? base + 1 : name;
      if (base[0] && !base[1] && g_ascii_isupper (base[0])) mods |= GDK_SHIFT_MASK;
   }
   return key_name (keyval, mods);
}

gchar *
gp_key_label (const gchar *key)
{
   guint keyval = 0;
   GdkModifierType mods = 0;
   gchar *label;

   if (!gtk_accelerator_parse (key, &keyval, &mods)) return g_strdup (key);
   /* a letter by itself: as it is typed (j, not J) */
   if (!mods && keyval < 0x80 && g_ascii_isalpha (keyval))
      return g_strdup_printf ("%c", (gchar) keyval);
   label = gtk_accelerator_get_label (keyval, mods);
   return label;
}


/******************************************************************************
 *
 *   the keymap
 *
 ******************************************************************************/
static GPtrArray *
keys_new (void)
{
   GPtrArray *a = g_ptr_array_new_with_free_func (g_free);
   g_ptr_array_add (a, NULL);
   return a;
}

static gboolean
keys_has (GPtrArray *a, const gchar *key)
{
   guint i;
   for (i = 0; i + 1 < a->len; i++)
      if (!strcmp (g_ptr_array_index (a, i), key)) return TRUE;
   return FALSE;
}

static void
keys_append (GPtrArray *a, const gchar *key)
{
   if (keys_has (a, key)) return;
   g_ptr_array_insert (a, a->len - 1, g_strdup (key));
}

static void
keys_set (GpKeymap *km, GpCommand cmd, const gchar *list)
{
   gchar **names = g_strsplit (list ? list : "", ";", -1), **n;

   if (km->keys[cmd]) g_ptr_array_unref (km->keys[cmd]);
   km->keys[cmd] = keys_new ();
   for (n = names; *n; n++) {
      gchar *key = gp_key_normalize (g_strstrip (*n));
      if (key) keys_append (km->keys[cmd], key);
      else if (**n) g_warning ("keys.ini: %s: not a key: %s", commands[cmd].id, *n);
      g_free (key);
   }
   g_strfreev (names);
}

static gchar *
keys_path (void)
{
   return g_build_filename (g_get_user_config_dir (), "gpager", "keys.ini", NULL);
}

GpKeymap *
gp_keymap_load_file (const gchar *path, GError **error)
{
   GpKeymap *km;
   GKeyFile *kf = g_key_file_new ();
   gboolean loaded = FALSE;
   guint i;

   if (path) {
      GError *e = NULL;
      loaded = g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, &e);
      if (!loaded && !g_error_matches (e, G_FILE_ERROR, G_FILE_ERROR_NOENT)) {
         g_propagate_error (error, e);
         g_key_file_unref (kf);
         return NULL;
      }
      g_clear_error (&e);
      if (loaded && !g_key_file_has_group (kf, GROUP)) {
         g_set_error (error, G_KEY_FILE_ERROR, G_KEY_FILE_ERROR_GROUP_NOT_FOUND,
                      _("There is no [%s]"), GROUP);
         g_key_file_unref (kf);
         return NULL;
      }
   }

   km = g_new0 (GpKeymap, 1);
   for (i = 0; i < GP_N_CMD; i++) {
      gchar *value = loaded ? g_key_file_get_value (kf, GROUP, commands[i].id, NULL) : NULL;
      /* not in the file (a command newer than it): the default */
      keys_set (km, i, value ? value : commands[i].defaults);
      g_free (value);
   }
   g_key_file_unref (kf);
   return km;
}

GpKeymap *
gp_keymap_load (void)
{
   gchar *path = keys_path ();
   GpKeymap *km = gp_keymap_load_file (path, NULL);

   if (!km) km = gp_keymap_load_file (NULL, NULL);    /* a broken file */
   g_free (path);
   return km;
}

gboolean
gp_keymap_save_file (GpKeymap *km, const gchar *path, GError **error)
{
   GKeyFile *kf = g_key_file_new ();
   gchar *dir = g_path_get_dirname (path);
   gboolean ok;
   guint i;

   g_key_file_set_comment (kf, NULL, NULL,
      _(" gpager key bindings. command=key;key;... (empty: no key)\n Key names are written the GTK way: j  <Shift>g  <Control>f  Page_Down  space  F3"),
      NULL);
   for (i = 0; i < GP_N_CMD; i++) {
      gchar *value = g_strjoinv (";", (gchar **) km->keys[i]->pdata);
      g_key_file_set_value (kf, GROUP, commands[i].id, value);
      g_key_file_set_comment (kf, GROUP, commands[i].id, _(commands[i].label), NULL);
      g_free (value);
   }
   g_mkdir_with_parents (dir, 0700);
   ok = g_key_file_save_to_file (kf, path, error);
   g_key_file_unref (kf);
   g_free (dir);
   return ok;
}

gboolean
gp_keymap_save (GpKeymap *km, GError **error)
{
   gchar *path = keys_path ();
   gboolean ok = gp_keymap_save_file (km, path, error);
   g_free (path);
   return ok;
}

void
gp_keymap_free (GpKeymap *km)
{
   guint i;

   if (!km) return;
   for (i = 0; i < GP_N_CMD; i++)
      if (km->keys[i]) g_ptr_array_unref (km->keys[i]);
   g_free (km);
}

gint
gp_keymap_lookup (GpKeymap *km, GpKeyContext ctx, const gchar *key)
{
   guint i;

   if (!key) return -1;
   for (i = 0; i < GP_N_CMD; i++)
      if (commands[i].ctx == ctx && keys_has (km->keys[i], key)) return i;
   return -1;
}

const gchar **
gp_keymap_get_keys (GpKeymap *km, GpCommand cmd)
{
   return (const gchar **) km->keys[cmd]->pdata;
}

gchar *
gp_keymap_keys_label (GpKeymap *km, GpCommand cmd)
{
   GString *s = g_string_new (NULL);
   const gchar **k;

   for (k = gp_keymap_get_keys (km, cmd); *k; k++) {
      gchar *label = gp_key_label (*k);
      if (s->len) g_string_append (s, ", ");
      g_string_append (s, label);
      g_free (label);
   }
   return g_string_free (s, FALSE);
}

/* the contexts a key in ctx clashes with: the same, and "anywhere" with
   all of them */
static gboolean
clashes (GpKeyContext a, GpKeyContext b)
{
   return a == b || a == GP_KEY_CTX_ALL || b == GP_KEY_CTX_ALL;
}

gchar *
gp_keymap_add (GpKeymap *km, GpCommand cmd, const gchar *key)
{
   GString *taken = g_string_new (NULL);
   guint i;

   for (i = 0; i < GP_N_CMD; i++) {
      if (i == cmd || !clashes (commands[i].ctx, commands[cmd].ctx)) continue;
      if (!keys_has (km->keys[i], key)) continue;
      gp_keymap_remove (km, i, key);
      if (taken->len) g_string_append (taken, _(", "));
      g_string_append_printf (taken, "%s: %s", _(ctx_labels[commands[i].ctx]), _(commands[i].label));
   }
   keys_append (km->keys[cmd], key);
   return g_string_free (taken, taken->len == 0);
}

void
gp_keymap_remove (GpKeymap *km, GpCommand cmd, const gchar *key)
{
   GPtrArray *a = km->keys[cmd];
   guint i;

   for (i = 0; i + 1 < a->len; i++) {
      if (!strcmp (g_ptr_array_index (a, i), key)) {
         g_ptr_array_remove_index (a, i);
         return;
      }
   }
}

void
gp_keymap_clear (GpKeymap *km, GpCommand cmd)
{
   keys_set (km, cmd, "");
}

void
gp_keymap_reset (GpKeymap *km, gint cmd)
{
   guint i;

   if (cmd >= 0) {
      /* its default keys, taken from the others */
      gchar **names = g_strsplit (commands[cmd].defaults, ";", -1), **n;
      gp_keymap_clear (km, cmd);
      for (n = names; *n; n++) {
         gchar *key = gp_key_normalize (*n);
         if (key) g_free (gp_keymap_add (km, cmd, key));
         g_free (key);
      }
      g_strfreev (names);
      return;
   }
   for (i = 0; i < GP_N_CMD; i++)
      keys_set (km, i, commands[i].defaults);
}
