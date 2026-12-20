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

#include "assoc.h"

#define GROUP "associations"

static gchar *
assoc_path (void)
{
   return g_build_filename (g_get_user_config_dir (), "gpager", "assoc.ini", NULL);
}

GpAssoc *
gp_assoc_new (void)
{
   GpAssoc *assoc = g_new0 (GpAssoc, 1);
   assoc->entries = g_ptr_array_new ();
   return assoc;
}

void
gp_assoc_append (GpAssoc *assoc, const gchar *exts, const gchar *command)
{
   GpAssocEntry *e = g_new0 (GpAssocEntry, 1);

   e->exts = g_strstrip (g_strdup (exts ? exts : ""));
   e->command = g_strstrip (g_strdup (command ? command : ""));
   g_ptr_array_add (assoc->entries, e);
}

void
gp_assoc_free (GpAssoc *assoc)
{
   guint i;

   if (!assoc) return;
   for (i = 0; i < assoc->entries->len; i++) {
      GpAssocEntry *e = g_ptr_array_index (assoc->entries, i);
      g_free (e->exts);
      g_free (e->command);
      g_free (e);
   }
   g_ptr_array_free (assoc->entries, TRUE);
   g_free (assoc);
}

GpAssoc *
gp_assoc_load (void)
{
   GpAssoc *assoc = gp_assoc_new ();
   GKeyFile *kf = g_key_file_new ();
   gchar *path = assoc_path ();

   if (g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, NULL)) {
      gchar **keys = g_key_file_get_keys (kf, GROUP, NULL, NULL), **k;
      for (k = keys; k && *k; k++) {
         gchar *cmd = g_key_file_get_value (kf, GROUP, *k, NULL);
         if (cmd && *cmd) gp_assoc_append (assoc, *k, cmd);
         g_free (cmd);
      }
      g_strfreev (keys);
   }
   g_key_file_unref (kf);
   g_free (path);
   return assoc;
}

gboolean
gp_assoc_save (GpAssoc *assoc, GError **error)
{
   GKeyFile *kf = g_key_file_new ();
   gchar *path = assoc_path (), *dir = g_path_get_dirname (path);
   gboolean ok;
   guint i;

   g_key_file_set_comment (kf, NULL, NULL,
      _(" gpager file associations. extensions=command (any number of extensions, separated by spaces)\n %f is the file name (for a file in an archive, the temporary file it is extracted to)"), NULL);
   /* a group with no keys is not written: one is made anyway */
   g_key_file_set_value (kf, GROUP, "_", "");
   g_key_file_remove_key (kf, GROUP, "_", NULL);
   for (i = 0; i < assoc->entries->len; i++) {
      GpAssocEntry *e = g_ptr_array_index (assoc->entries, i);
      if (*e->exts && *e->command)
         g_key_file_set_value (kf, GROUP, e->exts, e->command);
   }
   g_mkdir_with_parents (dir, 0700);
   ok = g_key_file_save_to_file (kf, path, error);
   g_key_file_unref (kf);
   g_free (path);
   g_free (dir);
   return ok;
}


const gchar *
gp_assoc_find (GpAssoc *assoc, const gchar *name)
{
   const gchar *best = NULL;
   gsize best_len = 0, len = strlen (name);
   guint i;

   for (i = 0; assoc && i < assoc->entries->len; i++) {
      GpAssocEntry *e = g_ptr_array_index (assoc->entries, i);
      gchar **exts, **x;

      if (!*e->command) continue;
      exts = g_strsplit_set (e->exts, " ,;", -1);
      for (x = exts; *x; x++) {
         const gchar *ext = **x == '.' ? *x + 1 : *x;
         gsize n = strlen (ext);
         /* "foo.EXT": a dot before it, the case does not matter */
         if (!n || n >= len) continue;
         if (name[len - n - 1] != '.') continue;
         if (g_ascii_strcasecmp (name + len - n, ext)) continue;
         if (n > best_len) {
            best = e->command;
            best_len = n;
         }
      }
      g_strfreev (exts);
   }
   return best;
}


gchar **
gp_command_argv (const gchar *command, const gchar *path, gint line, GError **error)
{
   gchar **argv = NULL;
   GPtrArray *args;
   gboolean had_file = FALSE;
   guint i;

   if (!g_shell_parse_argv (command, NULL, &argv, error)) return NULL;
   args = g_ptr_array_new ();
   for (i = 0; argv[i]; i++) {
      GString *s = g_string_new (NULL);
      const gchar *c;
      for (c = argv[i]; *c; c++) {
         if (c[0] == '%' && c[1] == 'f') {
            g_string_append (s, path);
            had_file = TRUE;
            c++;
         } else if (c[0] == '%' && c[1] == 'l') {
            g_string_append_printf (s, "%d", line);
            c++;
         } else if (c[0] == '%' && c[1] == '%') {
            g_string_append_c (s, '%');
            c++;
         } else {
            g_string_append_c (s, *c);
         }
      }
      g_ptr_array_add (args, g_string_free (s, FALSE));
   }
   if (!had_file) g_ptr_array_add (args, g_strdup (path));
   g_ptr_array_add (args, NULL);
   g_strfreev (argv);
   return (gchar **) g_ptr_array_free (args, FALSE);
}
