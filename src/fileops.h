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
 * Copying, moving and deleting files (and directories, with what is in
 * them), in a thread of their own if need be.
 */

#ifndef __GP_FILEOPS_H__
#define __GP_FILEOPS_H__

#include <gio/gio.h>

typedef enum {
   GP_FILEOP_COPY,
   GP_FILEOP_MOVE,
   GP_FILEOP_TRASH,      /* to the trash (it can be undone) */
   GP_FILEOP_DELETE,     /* for good */
} GpFileOp;

/* called in the thread of the operation; name NULL: the end */
typedef void (*GpFileOpProgress) (guint done, guint total, const gchar *name,
                                  gpointer data);

/* the files (not directories) in paths, all the way down */
guint     gp_fileop_count     (GPtrArray     *paths);

/* the paths whose name is in dir already */
guint     gp_fileop_existing  (GPtrArray     *paths,
                               const gchar   *dir);

/* why the paths cannot go to dir (into itself, to where they are), or
   NULL */
gchar    *gp_fileop_check     (GpFileOp       op,
                               GPtrArray     *paths,
                               const gchar   *dir);

/* the operation on the paths (raw bytes); dir: where to (copy, move).
   FALSE if cancelled; what failed is in *failed ("name: why\n" ...) */
gboolean  gp_fileop_run       (GpFileOp       op,
                               GPtrArray     *paths,
                               const gchar   *dir,
                               gboolean       overwrite,
                               GpFileOpProgress progress,
                               gpointer       data,
                               GCancellable  *cancellable,
                               guint         *n_done,
                               guint         *n_skipped,
                               GString       *failed);

#endif /* __GP_FILEOPS_H__ */
