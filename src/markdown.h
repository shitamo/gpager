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
 * Markdown (GitHub's) shown as it would look: headings, emphasis, lists,
 * quotes, code, tables ... in a GtkTextBuffer.
 */

#ifndef __GP_MARKDOWN_H__
#define __GP_MARKDOWN_H__

#include <gtk/gtk.h>

/* the dialects */
typedef enum {
   GP_MD_GFM,              /* GitHub: ~one~ and ~~two~~ are struck through */
   GP_MD_GFM_DOUBLE_TILDE, /* GitHub, but ~~two~~ only (paths of ~/ stay) */
   GP_MD_COMMONMARK,       /* CommonMark: no tables, strikethrough ... */
   GP_MD_N_DIALECTS
} GpMdDialect;

/* "gfm", "gfm-double-tilde", "commonmark" (in the settings) */
const gchar *gp_markdown_dialect_id    (GpMdDialect  dialect);
GpMdDialect  gp_markdown_dialect_by_id (const gchar *id);

/* whether a name is one of a Markdown file (.md, .markdown ...) */
gboolean gp_markdown_name         (const gchar   *name);

/* the text (UTF-8) at the end of the buffer, as it would look */
void     gp_markdown_render       (GtkTextBuffer *buf,
                                   const gchar   *text,
                                   gsize          len,
                                   GpMdDialect    dialect);

/* the colors of its tags, for a dark background or a light one */
void     gp_markdown_update_tags  (GtkTextBuffer *buf,
                                   gboolean       dark);

#endif /* __GP_MARKDOWN_H__ */
