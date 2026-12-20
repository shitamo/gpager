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
 * CSV / TSV shown in aligned columns (like the column mode of ov).
 */

#ifndef __GP_CSV_H__
#define __GP_CSV_H__

#include <gtk/gtk.h>

typedef enum {
   GP_CSV_AUTO,
   GP_CSV_COMMA,
   GP_CSV_TAB,
   GP_CSV_SEMICOLON,
   GP_CSV_PIPE,
   GP_CSV_SPACE,
   GP_CSV_N_DELIMS
} GpCsvDelim;

typedef struct {
   GpCsvDelim delim;
   gboolean   header;     /* the first row is a header */
   gboolean   rainbow;    /* the columns in colors */
   gboolean   shrink;     /* long cells are cut (the width is limited) */
} GpCsvOpts;

typedef struct {
   guint      rows;       /* the records (the header too) */
   guint      cols;       /* of the widest one */
   GpCsvDelim delim;      /* used (never AUTO) */
   gboolean   cut_rows;   /* too many rows: the rest is not shown */
   gboolean   cut_cells;  /* some cells are cut */
} GpCsvInfo;

/* "auto", "comma", "tab", "semicolon", "pipe", "space" (in the settings) */
const gchar *gp_csv_delim_id      (GpCsvDelim  delim);
GpCsvDelim   gp_csv_delim_by_id   (const gchar *id);
const gchar *gp_csv_delim_label   (GpCsvDelim  delim);

/* whether a name is one of a CSV file (.csv, .tsv ...) */
gboolean gp_csv_name              (const gchar *name);

/* the text (UTF-8) as a table at the end of the buffer (`layout': made by the
   text view, to measure the glyphs).  `header_buf'
   (may be NULL) gets the header row alone, as wide as the table */
void     gp_csv_render            (GtkTextBuffer    *buf,
                                   GtkTextBuffer    *header_buf,
                                   PangoLayout      *layout,
                                   const gchar      *text,
                                   gsize             len,
                                   const GpCsvOpts  *opts,
                                   GpCsvInfo        *info);

/* the colors of its tags, for a dark background or a light one */
void     gp_csv_update_tags       (GtkTextBuffer *buf,
                                   gboolean       dark);

#endif /* __GP_CSV_H__ */
