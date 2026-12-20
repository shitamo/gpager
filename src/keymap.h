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

/*
 * Keys to commands: each command has any number of keys (the arrows and
 * the j k of vi, say), in ~/.config/gpager/keys.ini.
 */

#ifndef __GP_KEYMAP_H__
#define __GP_KEYMAP_H__

#include <gtk/gtk.h>

/* where the keys work */
typedef enum {
   GP_KEY_CTX_LIST,     /* the list has the focus */
   GP_KEY_CTX_TEXT,     /* the text has the focus */
   GP_KEY_CTX_ALL,      /* anywhere (but in the search entry, keys without
                           Ctrl or Alt) */
   GP_KEY_N_CTX
} GpKeyContext;

typedef enum {
   /* the list */
   GP_CMD_LIST_UP,
   GP_CMD_LIST_DOWN,
   GP_CMD_LIST_PAGE_UP,
   GP_CMD_LIST_PAGE_DOWN,
   GP_CMD_LIST_TOP,
   GP_CMD_LIST_BOTTOM,
   GP_CMD_LIST_OPEN,
   GP_CMD_LIST_OPEN_PLAIN,
   GP_CMD_LIST_PARENT,
   GP_CMD_LIST_TEXT_PAGE_DOWN,
   GP_CMD_LIST_TEXT_PAGE_UP,
   GP_CMD_LIST_FOCUS_TEXT,
   GP_CMD_LIST_MARK,
   GP_CMD_LIST_MARK_ALL,
   GP_CMD_LIST_EXTRACT,
   GP_CMD_LIST_MENU,
   GP_CMD_LIST_COPY,
   GP_CMD_LIST_MOVE,
   GP_CMD_LIST_RENAME,
   GP_CMD_LIST_TRASH,
   GP_CMD_LIST_DELETE,
   GP_CMD_LIST_MKDIR,
   GP_CMD_LIST_TO_UTF8,
   GP_CMD_LIST_SEARCH,
   GP_CMD_LIST_ATTR,

   /* the text */
   GP_CMD_TEXT_LINE_UP,
   GP_CMD_TEXT_LINE_DOWN,
   GP_CMD_TEXT_PAGE_UP,
   GP_CMD_TEXT_PAGE_DOWN,
   GP_CMD_TEXT_HALF_UP,
   GP_CMD_TEXT_HALF_DOWN,
   GP_CMD_TEXT_TOP,
   GP_CMD_TEXT_BOTTOM,
   GP_CMD_TEXT_SCROLL_LEFT,
   GP_CMD_TEXT_SCROLL_RIGHT,
   GP_CMD_TEXT_NEXT_FILE,
   GP_CMD_TEXT_PREV_FILE,
   GP_CMD_TEXT_FOCUS_LIST,
   GP_CMD_TEXT_SEARCH,

   /* anywhere */
   GP_CMD_FIND,
   GP_CMD_FIND_NEXT,
   GP_CMD_FIND_PREV,
   GP_CMD_PARENT,
   GP_CMD_OPEN,
   GP_CMD_RELOAD,
   GP_CMD_HIDDEN,
   GP_CMD_WRAP,
   GP_CMD_HEX,
   GP_CMD_ANSI,
   GP_CMD_PC98,
   GP_CMD_ENC_NEXT,
   GP_CMD_ENC_AUTO,
   GP_CMD_EDIT,
   GP_CMD_LINE_NUMBERS,
   GP_CMD_MARKDOWN,
   GP_CMD_CSV,
   GP_CMD_TAB_WIDTH,
   GP_CMD_KEYS_HELP,
   GP_CMD_QUIT,

   GP_N_CMD
} GpCommand;

typedef struct _GpKeymap GpKeymap;

/* the keys of keys.ini (the defaults for commands it does not have) */
GpKeymap     *gp_keymap_load        (void);
gboolean      gp_keymap_save        (GpKeymap      *km,
                                     GError       **error);
void          gp_keymap_free        (GpKeymap      *km);
/* a file of the form of keys.ini (NULL: the defaults) */
GpKeymap     *gp_keymap_load_file   (const gchar   *path,
                                     GError       **error);
gboolean      gp_keymap_save_file   (GpKeymap      *km,
                                     const gchar   *path,
                                     GError       **error);

/* the command a key event is bound to in a context, -1 if none */
gint          gp_keymap_lookup      (GpKeymap      *km,
                                     GpKeyContext   ctx,
                                     const gchar   *key);

/* a key event as the name a key is kept as ("<Shift>g", "j", "Page_Down"),
   NULL for a modifier by itself */
gchar        *gp_key_from_event     (guint          keyval,
                                     GdkModifierType state,
                                     GdkModifierType consumed);
/* a name as it is kept ("G" -> "<Shift>g"), NULL if it is not a key */
gchar        *gp_key_normalize      (const gchar   *name);
/* a name for showing ("Shift+G") */
gchar        *gp_key_label          (const gchar   *key);

/* the keys of a command (NULL-terminated, the keymap's) */
const gchar **gp_keymap_get_keys    (GpKeymap      *km,
                                     GpCommand      cmd);
/* "↓, J" for showing */
gchar        *gp_keymap_keys_label  (GpKeymap      *km,
                                     GpCommand      cmd);

/* adds a key to a command, taking it from the commands it would clash
   with: their names (for telling), or NULL */
gchar        *gp_keymap_add         (GpKeymap      *km,
                                     GpCommand      cmd,
                                     const gchar   *key);
void          gp_keymap_remove      (GpKeymap      *km,
                                     GpCommand      cmd,
                                     const gchar   *key);
void          gp_keymap_clear       (GpKeymap      *km,
                                     GpCommand      cmd);
/* the defaults: of a command, or of all (cmd < 0) */
void          gp_keymap_reset       (GpKeymap      *km,
                                     gint           cmd);

/* about the commands */
GpKeyContext  gp_command_context    (GpCommand      cmd);
const gchar  *gp_command_label      (GpCommand      cmd);
const gchar  *gp_context_label      (GpKeyContext   ctx);

#endif /* __GP_KEYMAP_H__ */
