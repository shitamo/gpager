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
 * Where the pager is: a directory, or a directory in an archive (in an
 * archive in a directory ...), and what is there.
 */

#ifndef __GP_LOCATION_H__
#define __GP_LOCATION_H__

#include <gio/gio.h>

#include "textconv.h"

/*
 * an item of the list
 */
typedef enum {
   GP_ITEM_PARENT,      /* ".." */
   GP_ITEM_DIR,
   GP_ITEM_FILE,
} GpItemKind;

#define GP_TYPE_ITEM (gp_item_get_type ())
G_DECLARE_FINAL_TYPE (GpItem, gp_item, GP, ITEM, GObject)

struct _GpItem {
   GObject     parent_instance;

   GpItemKind  kind;
   gchar      *name;        /* for showing (UTF-8) */
   gchar      *raw;         /* the name as it is (a directory: its bytes;
                               an archive: the path in it, for showing) */
   guint64     size;
   gint64      mtime;       /* 0: not known */
   GpEncoding  name_enc;    /* the charset the name was read in;
                               GP_ENC_AUTO: shown as %XX */
   gboolean    name_forced; /* name_enc was chosen by the user, not guessed */
   gchar      *name_bytes;  /* the name was not UTF-8: its bytes as %XX
                               (in an archive: of its path), else NULL */
   gboolean    archive;     /* its name says it is an archive */
   gint        member;      /* in an archive: its member, else -1 */
   gboolean    marked;      /* chosen (to extract): property "marked" */
};

void         gp_item_set_marked       (GpItem      *item,
                                       gboolean     marked);


/*
 * the location
 */
typedef struct _GpLocation GpLocation;

GpLocation  *gp_location_new          (const gchar *dir);
void         gp_location_free         (GpLocation  *loc);

/* the items in alphabetical order, directories first, ".." on top */
void         gp_location_list         (GpLocation  *loc,
                                       GListStore  *store,
                                       GpEncoding   name_enc,
                                       gboolean     forced,
                                       gboolean     show_hidden);

/* into a directory or an archive (the item came from gp_location_list ());
   FALSE (and *error) if it cannot be read, or is not an archive */
gboolean     gp_location_enter        (GpLocation  *loc,
                                       GpItem      *item,
                                       GError     **error);
/* up one: FALSE at the top.  *came_from (may be NULL): the name (for
   showing) of where it was */
gboolean     gp_location_up           (GpLocation  *loc,
                                       gchar      **came_from);

/* the contents of a file (at most max bytes: *truncated); a file packed by
   gzip, bzip2, xz ... by itself is unpacked */
GBytes      *gp_location_read         (GpLocation  *loc,
                                       GpItem      *item,
                                       gsize        max,
                                       gboolean    *truncated,
                                       GError     **error);

/* for showing: "/home/foo/old.lzh/DOC/" */
gchar       *gp_location_display_path (GpLocation  *loc);
/* the directory on the file system the location is in (raw bytes) */
const gchar *gp_location_fs_dir       (GpLocation  *loc);
/* in an archive: its format ("ZIP 2.0 (deflation)", "lha" ...), else NULL */
const gchar *gp_location_format       (GpLocation  *loc);
gboolean     gp_location_in_archive   (GpLocation  *loc);

/* whether a name is one of an archive */
gboolean     gp_name_is_archive       (const gchar *name);
/* the name of an archive without its extension ("foo.tar.gz" -> "foo") */
gchar       *gp_archive_stem          (const gchar *name);
/* a path of the file system for showing (each part in its own charset) */
gchar       *gp_display_fs_path       (const gchar *path);


/*
 * extracting: the items chosen (the members of the archive shown, a
 * directory with what is in it; an archive is extracted whole)
 */
typedef struct _GpExtractPlan GpExtractPlan;

/* what goes where (no file is read or written yet but the archives to
   look into); NULL and *error if there is nothing to extract */
GpExtractPlan *gp_extract_plan_new     (GpLocation    *loc,
                                        GPtrArray     *items,
                                        GpEncoding     name_enc,
                                        gboolean       forced,
                                        GError       **error);
void           gp_extract_plan_free    (GpExtractPlan *plan);
/* where to by default: next to the archive, a directory of its name (raw
   bytes) */
const gchar   *gp_extract_plan_dest    (GpExtractPlan *plan);
guint          gp_extract_plan_n_files (GpExtractPlan *plan);
/* the files that are there already */
guint          gp_extract_plan_existing (GpExtractPlan *plan,
                                         const gchar   *dest);

/* called in the thread of the extraction */
typedef void (*GpExtractProgress) (guint done, guint total, const gchar *name,
                                   gpointer data);

/* the extraction (may be run in a thread of its own): FALSE if cancelled;
   files that failed are in *failed ("name: why\n" ...) */
gboolean       gp_extract_plan_run     (GpExtractPlan *plan,
                                        const gchar   *dest,
                                        gboolean       overwrite,
                                        GpExtractProgress progress,
                                        gpointer       data,
                                        GCancellable  *cancellable,
                                        guint         *n_written,
                                        guint         *n_skipped,
                                        GString       *failed);

#endif /* __GP_LOCATION_H__ */
