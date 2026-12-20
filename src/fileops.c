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

#include "fileops.h"
#include "textconv.h"

#define ATTRS "standard::type,standard::name"

typedef struct {
   gboolean          overwrite;
   GpFileOpProgress  progress;
   gpointer          data;
   GCancellable     *cancellable;
   guint             total, done, skipped;
   GString          *failed;
   gint64            last;        /* of progress */
} Op;


/* a path for messages: its name in UTF-8 */
static gchar *
shown (GFile *file)
{
   gchar *path = g_file_get_path (file), *base = g_path_get_basename (path ? path : "?");
   gchar *name = gp_name_to_utf8 (base, -1, GP_ENC_AUTO, FALSE, NULL);

   g_free (path);
   g_free (base);
   return name;
}

static void
fail (Op *op, GFile *file, GError *error)
{
   gchar *name = shown (file);
   g_string_append_printf (op->failed, "%s: %s\n", name, error ? error->message : "?");
   g_free (name);
}

static void
step (Op *op, GFile *file)
{
   gint64 now = g_get_monotonic_time ();

   op->done++;
   /* not more than 20 times a second */
   if (op->progress && now - op->last > 50000) {
      gchar *name = shown (file);
      op->last = now;
      op->progress (op->done, op->total, name, op->data);
      g_free (name);
   }
}

static GFileType
type_of (GFile *file)
{
   return g_file_query_file_type (file, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL);
}


/******************************************************************************
 *
 *   counting
 *
 ******************************************************************************/
static guint
count_file (GFile *file)
{
   GFileEnumerator *e;
   GFileInfo *info;
   guint n = 0;

   if (type_of (file) != G_FILE_TYPE_DIRECTORY) return 1;
   e = g_file_enumerate_children (file, ATTRS, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, NULL, NULL);
   if (!e) return 0;
   while ((info = g_file_enumerator_next_file (e, NULL, NULL))) {
      GFile *child = g_file_enumerator_get_child (e, info);
      n += count_file (child);
      g_object_unref (child);
      g_object_unref (info);
   }
   g_object_unref (e);
   return n;
}

guint
gp_fileop_count (GPtrArray *paths)
{
   guint i, n = 0;

   for (i = 0; i < paths->len; i++) {
      GFile *f = g_file_new_for_path (g_ptr_array_index (paths, i));
      n += count_file (f);
      g_object_unref (f);
   }
   return n;
}

guint
gp_fileop_existing (GPtrArray *paths, const gchar *dir)
{
   guint i, n = 0;

   for (i = 0; i < paths->len; i++) {
      gchar *base = g_path_get_basename (g_ptr_array_index (paths, i));
      gchar *to = g_build_filename (dir, base, NULL);
      if (g_file_test (to, G_FILE_TEST_EXISTS) || g_file_test (to, G_FILE_TEST_IS_SYMLINK)) n++;
      g_free (to);
      g_free (base);
   }
   return n;
}

gchar *
gp_fileop_check (GpFileOp op, GPtrArray *paths, const gchar *dir)
{
   gchar *real_dir = g_canonicalize_filename (dir, NULL);
   gchar *why = NULL;
   guint i;

   for (i = 0; i < paths->len && !why; i++) {
      const gchar *path = g_ptr_array_index (paths, i);
      gchar *parent = g_path_get_dirname (path);
      gsize len = strlen (path);
      gchar *name = NULL;

      if (!strcmp (parent, real_dir)) {
         gchar *base = g_path_get_basename (path);
         name = gp_name_to_utf8 (base, -1, GP_ENC_AUTO, FALSE, NULL);
         why = g_strdup_printf (_("%s is already in the destination (it is the same place)"), name);
         g_free (base);
      } else if (!strncmp (real_dir, path, len) && (real_dir[len] == '/' || !real_dir[len])) {
         gchar *base = g_path_get_basename (path);
         name = gp_name_to_utf8 (base, -1, GP_ENC_AUTO, FALSE, NULL);
         why = g_strdup_printf (op == GP_FILEOP_MOVE ? _("Cannot move %s into itself")
                                                     : _("Cannot copy %s into itself"), name);
         g_free (base);
      }
      g_free (name);
      g_free (parent);
   }
   g_free (real_dir);
   return why;
}


/******************************************************************************
 *
 *   the operations
 *
 ******************************************************************************/
static gboolean copy_file (Op *op, GFile *src, GFile *dst);

/* a directory: into dst (made if not there; merged if it is) */
static gboolean
copy_dir (Op *op, GFile *src, GFile *dst)
{
   GFileEnumerator *e;
   GFileInfo *info;
   GError *error = NULL;
   gboolean ok = TRUE;

   if (!g_file_make_directory (dst, op->cancellable, &error)) {
      if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_EXISTS)
          || type_of (dst) != G_FILE_TYPE_DIRECTORY)
      {
         if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) ok = FALSE;
         else fail (op, dst, error);
         g_error_free (error);
         return ok;
      }
      g_clear_error (&error);
   }

   e = g_file_enumerate_children (src, ATTRS, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                  op->cancellable, &error);
   if (!e) {
      fail (op, src, error);
      g_clear_error (&error);
      return TRUE;
   }
   while (ok && (info = g_file_enumerator_next_file (e, op->cancellable, NULL))) {
      GFile *child = g_file_enumerator_get_child (e, info);
      GFile *to = g_file_get_child (dst, g_file_info_get_name (info));
      ok = copy_file (op, child, to);
      g_object_unref (to);
      g_object_unref (child);
      g_object_unref (info);
   }
   g_object_unref (e);
   /* the times (and modes) of the directory, now that it is full */
   if (ok) g_file_copy_attributes (src, dst, G_FILE_COPY_ALL_METADATA | G_FILE_COPY_NOFOLLOW_SYMLINKS,
                                   NULL, NULL);
   return ok && !g_cancellable_is_cancelled (op->cancellable);
}

/* FALSE: cancelled */
static gboolean
copy_file (Op *op, GFile *src, GFile *dst)
{
   GError *error = NULL;
   GFileCopyFlags flags = G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA;

   if (g_cancellable_is_cancelled (op->cancellable)) return FALSE;
   if (type_of (src) == G_FILE_TYPE_DIRECTORY) return copy_dir (op, src, dst);

   if (type_of (dst) != G_FILE_TYPE_UNKNOWN) {
      if (!op->overwrite) {
         op->skipped++;
         step (op, src);
         return TRUE;
      }
      flags |= G_FILE_COPY_OVERWRITE;
   }
   if (!g_file_copy (src, dst, flags, op->cancellable, NULL, NULL, &error)) {
      if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
         g_error_free (error);
         return FALSE;
      }
      fail (op, src, error);
      g_error_free (error);
   }
   step (op, src);
   return TRUE;
}

/* all of it, for good; FALSE: cancelled */
static gboolean
delete_file (Op *op, GFile *file)
{
   GError *error = NULL;
   gboolean ok = TRUE;

   if (g_cancellable_is_cancelled (op->cancellable)) return FALSE;
   if (type_of (file) == G_FILE_TYPE_DIRECTORY) {
      GFileEnumerator *e = g_file_enumerate_children (file, ATTRS,
                                                      G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                                      op->cancellable, NULL);
      GFileInfo *info;
      while (e && ok && (info = g_file_enumerator_next_file (e, op->cancellable, NULL))) {
         GFile *child = g_file_enumerator_get_child (e, info);
         ok = delete_file (op, child);
         g_object_unref (child);
         g_object_unref (info);
      }
      if (e) g_object_unref (e);
      if (!ok) return FALSE;
   }
   if (!g_file_delete (file, op->cancellable, &error)) {
      fail (op, file, error);
      g_error_free (error);
   }
   return TRUE;
}

static gboolean move_file (Op *op, GFile *src, GFile *dst);

/* a directory onto one that is there: what is in it, one by one */
static gboolean
merge_dir (Op *op, GFile *src, GFile *dst)
{
   GFileEnumerator *e = g_file_enumerate_children (src, ATTRS, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                                   op->cancellable, NULL);
   GFileInfo *info;
   gboolean ok = TRUE;

   while (e && ok && (info = g_file_enumerator_next_file (e, op->cancellable, NULL))) {
      GFile *child = g_file_enumerator_get_child (e, info);
      GFile *to = g_file_get_child (dst, g_file_info_get_name (info));
      ok = move_file (op, child, to);
      g_object_unref (to);
      g_object_unref (child);
      g_object_unref (info);
   }
   if (e) g_object_unref (e);
   /* empty now, unless something was left there */
   if (ok) g_file_delete (src, NULL, NULL);
   return ok;
}

static gboolean
move_file (Op *op, GFile *src, GFile *dst)
{
   GError *error = NULL;
   GFileType st = type_of (src), dt = type_of (dst);
   guint n;

   if (g_cancellable_is_cancelled (op->cancellable)) return FALSE;

   if (dt != G_FILE_TYPE_UNKNOWN) {
      if (st == G_FILE_TYPE_DIRECTORY && dt == G_FILE_TYPE_DIRECTORY)
         return merge_dir (op, src, dst);
      if (!op->overwrite) {
         op->skipped += count_file (src);
         step (op, src);
         return TRUE;
      }
   }

   n = st == G_FILE_TYPE_DIRECTORY ? count_file (src) : 1;
   if (g_file_move (src, dst, G_FILE_COPY_NOFOLLOW_SYMLINKS | G_FILE_COPY_ALL_METADATA
                    | (dt != G_FILE_TYPE_UNKNOWN ? G_FILE_COPY_OVERWRITE : 0),
                    op->cancellable, NULL, NULL, &error))
   {
      /* at once (a rename): all of it done */
      op->done += n > 0 ? n - 1 : 0;
      step (op, src);
      return TRUE;
   }
   if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
      g_error_free (error);
      return FALSE;
   }
   if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_WOULD_RECURSE)
       || g_error_matches (error, G_IO_ERROR, G_IO_ERROR_WOULD_MERGE))
   {
      /* a directory to another file system: copied, then deleted (if all
         of it was copied) */
      guint failed = op->failed->len;
      g_clear_error (&error);
      if (!copy_file (op, src, dst)) return FALSE;
      if (op->failed->len == failed) delete_file (op, src);
      return TRUE;
   }
   fail (op, src, error);
   g_error_free (error);
   step (op, src);
   return TRUE;
}


gboolean
gp_fileop_run (GpFileOp kind, GPtrArray *paths, const gchar *dir, gboolean overwrite,
               GpFileOpProgress progress, gpointer data, GCancellable *cancellable,
               guint *n_done, guint *n_skipped, GString *failed)
{
   Op op = { overwrite, progress, data, cancellable, 0, 0, 0, failed, 0 };
   gboolean ok = TRUE;
   guint i;

   op.total = (kind == GP_FILEOP_TRASH) ? paths->len : gp_fileop_count (paths);

   for (i = 0; i < paths->len && ok; i++) {
      GFile *src = g_file_new_for_path (g_ptr_array_index (paths, i));
      GError *error = NULL;

      switch (kind) {
      case GP_FILEOP_COPY:
      case GP_FILEOP_MOVE: {
         gchar *base = g_file_get_basename (src);
         gchar *to_path = g_build_filename (dir, base, NULL);
         GFile *dst = g_file_new_for_path (to_path);
         ok = kind == GP_FILEOP_COPY ? copy_file (&op, src, dst) : move_file (&op, src, dst);
         g_object_unref (dst);
         g_free (to_path);
         g_free (base);
         break;
      }
      case GP_FILEOP_TRASH:
         if (!g_file_trash (src, cancellable, &error)) {
            if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) ok = FALSE;
            else fail (&op, src, error);
            g_error_free (error);
         }
         step (&op, src);
         break;
      case GP_FILEOP_DELETE: {
         guint n = count_file (src);
         ok = delete_file (&op, src);
         op.done += n > 0 ? n - 1 : 0;
         step (&op, src);
         break;
      }
      }
      g_object_unref (src);
   }

   if (progress) progress (op.done, op.total, NULL, data);
   *n_done = op.done - op.skipped;
   *n_skipped = op.skipped;
   return ok;
}
