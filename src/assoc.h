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
 * Extensions to commands: a file whose name ends in one is opened by its
 * command (~/.config/gpager/assoc.ini).
 */

#ifndef __GP_ASSOC_H__
#define __GP_ASSOC_H__

#include <glib.h>

typedef struct {
   gchar *exts;        /* "jpg jpeg png" (as written: spaces or commas) */
   gchar *command;     /* "gimv %f" */
} GpAssocEntry;

typedef struct {
   GPtrArray *entries;  /* GpAssocEntry, in order */
} GpAssoc;

GpAssoc     *gp_assoc_new      (void);
GpAssoc     *gp_assoc_load     (void);
gboolean     gp_assoc_save     (GpAssoc     *assoc,
                                GError     **error);
void         gp_assoc_free     (GpAssoc     *assoc);
void         gp_assoc_append   (GpAssoc     *assoc,
                                const gchar *exts,
                                const gchar *command);

/* the command for a name (the longest extension that matches: "tar.gz"
   before "gz"), NULL if none */
const gchar *gp_assoc_find     (GpAssoc     *assoc,
                                const gchar *name);

/* "%f" "%%" in a command line to argv (the file at the end if there is no
   %f); NULL and *error if it does not parse */
gchar      **gp_command_argv   (const gchar *command,
                                const gchar *path,
                                gint         line,
                                GError     **error);

#endif /* __GP_ASSOC_H__ */
