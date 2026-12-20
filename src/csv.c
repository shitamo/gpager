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

#include "csv.h"

#include <glib/gi18n.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ROWS    50000   /* rows shown */
#define SHRINK_W    40      /* the width of a cell, when they are cut */
#define LONG_W      400     /* ... and when they are not */
#define N_RAINBOW   8
#define SEP         " │ "
#define SEP_W       3

static const gchar delim_chars[GP_CSV_N_DELIMS] = { 0, ',', '\t', ';', '|', ' ' };
static const gchar *delim_ids[GP_CSV_N_DELIMS] = {
   "auto", "comma", "tab", "semicolon", "pipe", "space",
};
static const gchar *delim_labels[GP_CSV_N_DELIMS] = {
   N_("Auto"), N_("Comma (,)"), N_("Tab"), N_("Semicolon (;)"), N_("Vertical bar (|)"), N_("Space"),
};

const gchar *
gp_csv_delim_id (GpCsvDelim d)
{
   return d < GP_CSV_N_DELIMS ? delim_ids[d] : delim_ids[0];
}

GpCsvDelim
gp_csv_delim_by_id (const gchar *id)
{
   guint i;

   for (i = 0; id && i < GP_CSV_N_DELIMS; i++)
      if (!strcmp (id, delim_ids[i])) return i;
   return GP_CSV_AUTO;
}

const gchar *
gp_csv_delim_label (GpCsvDelim d)
{
   return _(d < GP_CSV_N_DELIMS ? delim_labels[d] : delim_labels[0]);
}

gboolean
gp_csv_name (const gchar *name)
{
   static const gchar *exts[] = { ".csv", ".tsv", ".tab", ".psv" };
   gsize len = strlen (name), i;

   for (i = 0; i < G_N_ELEMENTS (exts); i++) {
      gsize n = strlen (exts[i]);
      if (len > n && !g_ascii_strcasecmp (name + len - n, exts[i])) return TRUE;
   }
   return FALSE;
}


/******************************************************************************
 *
 *   parsing
 *
 ******************************************************************************/
/* the delimiter that cuts the first lines into the same number of fields */
static gchar
sniff_delimiter (const gchar *text, gsize len)
{
   static const gchar cands[] = { ',', '\t', ';', '|' };
   gint best = -1;
   gchar best_c = ',';
   guint c;

   for (c = 0; c < G_N_ELEMENTS (cands); c++) {
      guint counts[32] = { 0 }, lines = 0, cur = 0;
      gsize i;
      gboolean in_quote = FALSE;
      guint mode = 0, mode_n = 0, k;
      gint score;

      for (i = 0; i < len && lines < 32; i++) {
         if (text[i] == '"') in_quote = !in_quote;
         else if (in_quote) continue;
         else if (text[i] == cands[c]) cur++;
         else if (text[i] == '\n') { counts[lines++] = cur; cur = 0; }
      }
      if (cur && lines < 32) counts[lines++] = cur;
      for (k = 0; k < lines; k++) {
         guint j, n = 0;
         for (j = 0; j < lines; j++) if (counts[j] == counts[k]) n++;
         if (counts[k] && n > mode_n) { mode_n = n; mode = counts[k]; }
      }
      score = mode_n * 1000 + (mode_n ? mode : 0);
      if (score > best) { best = score; best_c = cands[c]; }
   }
   return best > 0 ? best_c : ',';
}

/* the records: an array of arrays of cells (g_free) */
static GPtrArray *
parse (const gchar *text, gsize len, gchar delim, gboolean *cut_rows)
{
   GPtrArray *rows = g_ptr_array_new_with_free_func ((GDestroyNotify) g_ptr_array_unref);
   gsize i = 0;

   *cut_rows = FALSE;
   while (i < len) {
      GPtrArray *row = g_ptr_array_new_with_free_func (g_free);
      gboolean eol = FALSE;

      if (rows->len >= MAX_ROWS) { *cut_rows = TRUE; g_ptr_array_unref (row); break; }
      while (!eol) {
         GString *cell = g_string_new (NULL);
         gboolean quoted = FALSE;

         if (i < len && text[i] == '"') {
            quoted = TRUE;
            i++;
            while (i < len) {
               if (text[i] == '"') {
                  if (i + 1 < len && text[i + 1] == '"') { g_string_append_c (cell, '"'); i += 2; }
                  else { i++; break; }
               } else {
                  g_string_append_c (cell, text[i++]);
               }
            }
         }
         while (i < len && text[i] != delim && text[i] != '\n' && text[i] != '\r')
            g_string_append_c (cell, text[i++]);
         (void) quoted;
         g_ptr_array_add (row, g_string_free (cell, FALSE));
         if (i >= len) { eol = TRUE; }
         else if (text[i] == delim) {
            i++;
            if (i >= len) {            /* the last, empty cell */
               g_ptr_array_add (row, g_strdup (""));
               eol = TRUE;
            }
         } else {
            if (text[i] == '\r' && i + 1 < len && text[i + 1] == '\n') i++;
            i++;
            eol = TRUE;
         }
      }
      g_ptr_array_add (rows, row);
   }
   return rows;
}


/******************************************************************************
 *
 *   widths
 *
 ******************************************************************************/
static gint
char_width (gunichar c)
{
   if (g_unichar_iszerowidth (c)) return 0;
   return g_unichar_iswide (c) ? 2 : 1;
}

/* what is shown of a cell: newlines and controls turned into signs.
   cut at `max' cells (with an ellipsis) */
static gchar *
cell_text (const gchar *s, gint max, gint *width, gboolean *cut)
{
   GString *out = g_string_new (NULL);
   gint w = 0;
   const gchar *p;

   if (!g_utf8_validate (s, -1, NULL)) {
      gchar *v = g_utf8_make_valid (s, -1);
      gchar *r = cell_text (v, max, width, cut);
      g_free (v);
      g_string_free (out, TRUE);
      return r;
   }
   for (p = s; *p; p = g_utf8_next_char (p)) {
      gunichar c = g_utf8_get_char (p);
      gint cw;

      if (c == '\n') c = 0x21b5;            /* ↵ */
      else if (c == '\r') continue;
      else if (c == '\t') c = ' ';
      else if (c < 0x20 || c == 0x7f) continue;
      cw = char_width (c);
      if (w + cw > max) {
         /* an ellipsis, in place of the rest */
         while (w + 1 > max && out->len) {
            gchar *last = g_utf8_prev_char (out->str + out->len);
            w -= char_width (g_utf8_get_char (last));
            g_string_truncate (out, last - out->str);
         }
         g_string_append_unichar (out, 0x2026);
         w += 1;
         *cut = TRUE;
         break;
      }
      g_string_append_unichar (out, c);
      w += cw;
   }
   *width = w;
   return g_string_free (out, FALSE);
}

static gboolean
is_number (const gchar *s)
{
   GString *t = g_string_new (NULL);
   gchar *end;
   gboolean ok;
   gsize n;

   for (; *s; s++) if (*s != ',' && *s != ' ') g_string_append_c (t, *s);
   n = t->len;
   if (n && t->str[n - 1] == '%') g_string_truncate (t, n - 1);
   if (!t->len) { g_string_free (t, TRUE); return FALSE; }
   g_ascii_strtod (t->str, &end);
   ok = *end == '\0' && end != t->str;
   g_string_free (t, TRUE);
   return ok;
}


/******************************************************************************
 *
 *   tags
 *
 ******************************************************************************/
static gboolean last_dark;

static void
set_tag_colors (GtkTextBuffer *buf, gboolean dark)
{
   static const gchar *light[N_RAINBOW] = {
      "#1c71d8", "#c64600", "#26a269", "#a51d2d", "#813d9c", "#865e3c", "#0e7c86", "#986a00",
   };
   static const gchar *dk[N_RAINBOW] = {
      "#78aeed", "#ffa348", "#8ff0a4", "#f66151", "#dc8add", "#cdab8f", "#5bc8d0", "#f8e45c",
   };
   GtkTextTagTable *table = gtk_text_buffer_get_tag_table (buf);
   gint i;

   for (i = 0; i < N_RAINBOW; i++) {
      gchar name[16];
      GtkTextTag *t;
      g_snprintf (name, sizeof name, "csv-c%d", i);
      t = gtk_text_tag_table_lookup (table, name);
      if (t) g_object_set (t, "foreground", dark ? dk[i] : light[i], NULL);
   }
   {
      GtkTextTag *t = gtk_text_tag_table_lookup (table, "csv-sep");
      if (t) g_object_set (t, "foreground", dark ? "#707070" : "#a0a0a0", NULL);
      t = gtk_text_tag_table_lookup (table, "csv-head");
      if (t) g_object_set (t, "paragraph-background", dark ? "#34343e" : "#e2e2ea", NULL);
   }
}

static void
ensure_tags (GtkTextBuffer *buf)
{
   GtkTextTagTable *table = gtk_text_buffer_get_tag_table (buf);
   gint i;

   if (gtk_text_tag_table_lookup (table, "csv-sep")) return;
   for (i = 0; i < N_RAINBOW; i++) {
      gchar name[16];
      g_snprintf (name, sizeof name, "csv-c%d", i);
      gtk_text_buffer_create_tag (buf, name, NULL);
   }
   gtk_text_buffer_create_tag (buf, "csv-tabs", NULL);
   gtk_text_buffer_create_tag (buf, "csv-sep", NULL);
   /* last: wins over the colors of the columns */
   gtk_text_buffer_create_tag (buf, "csv-head", "weight", PANGO_WEIGHT_BOLD, NULL);
   set_tag_colors (buf, last_dark);
}

void
gp_csv_update_tags (GtkTextBuffer *buf, gboolean dark)
{
   last_dark = dark;
   ensure_tags (buf);
   set_tag_colors (buf, dark);
}


/******************************************************************************
 *
 *   rendering
 *
 *   The columns are lined up with the tab stops of Pango (in pixels, from
 *   the real widths of the glyphs), not with spaces: the width of Japanese
 *   characters is not twice that of the others in many fonts.
 *
 ******************************************************************************/
typedef struct {
   guint line, start, len;       /* in characters (of the line) */
   gint  col;                    /* -1: a separator */
   gboolean head;
} Seg;

typedef struct {
   PangoLayout *layout;
   GHashTable  *cache;           /* gunichar -> width (Pango units) */
} Meter;

static gint
char_units (Meter *m, gunichar c)
{
   gpointer v;
   gchar buf[8];
   PangoRectangle r;
   gint n;

   if (g_hash_table_lookup_extended (m->cache, GUINT_TO_POINTER (c), NULL, &v))
      return GPOINTER_TO_INT (v);
   n = g_unichar_to_utf8 (c, buf);
   pango_layout_set_text (m->layout, buf, n);
   pango_layout_get_extents (m->layout, NULL, &r);
   g_hash_table_insert (m->cache, GUINT_TO_POINTER (c), GINT_TO_POINTER (r.width));
   return r.width;
}

static gint
text_units (Meter *m, const gchar *t)
{
   gint w = 0;
   for (; *t; t = g_utf8_next_char (t)) w += char_units (m, g_utf8_get_char (t));
   return w;
}

typedef struct {
   guint     ncols;
   gint     *w;                 /* the width of the columns */
   gint     *x;                 /* where they begin */
   gboolean *right;
   gint      space, bar;        /* the widths of " " and "│" */
   gint      total;
} Layout;

static PangoTabArray *
make_tabs (const Layout *l, gboolean with_end)
{
   guint n = 0, c;
   PangoTabArray *tabs = pango_tab_array_new (l->ncols * 2 + 2, FALSE);

   for (c = 0; c < l->ncols; c++) {
      if (c) pango_tab_array_set_tab (tabs, n++, PANGO_TAB_LEFT, l->x[c] - l->space - l->bar);
      if (l->right[c]) pango_tab_array_set_tab (tabs, n++, PANGO_TAB_RIGHT, l->x[c] + l->w[c]);
      else if (c) pango_tab_array_set_tab (tabs, n++, PANGO_TAB_LEFT, l->x[c]);
   }
   if (with_end) pango_tab_array_set_tab (tabs, n++, PANGO_TAB_LEFT, l->total + l->space);
   pango_tab_array_resize (tabs, MAX (n, 1));
   return tabs;
}

/* rows [from, to) into the buffer (replacing it).  When `to_end', a tab
   at the end makes the line as wide as the table. */
static void
emit (GtkTextBuffer *buf, GPtrArray *rows, guint from, guint to, const Layout *l,
      const GpCsvOpts *opts, gint max_w, gboolean to_end, gboolean *cut_cells)
{
   GString *out = g_string_new (NULL);
   GArray *segs = g_array_new (FALSE, FALSE, sizeof (Seg));
   GtkTextTag *tabtag;
   PangoTabArray *tabs;
   GtkTextIter a, b;
   guint r, c;

   for (r = from; r < to; r++) {
      GPtrArray *row = g_ptr_array_index (rows, r);
      guint chars = 0;
      gboolean head = opts->header && r == 0;
      gboolean blank = row->len == 1 && !*(const gchar *) g_ptr_array_index (row, 0);

      if (!blank) {
         guint ncell = to_end ? l->ncols : row->len;
         for (c = 0; c < ncell; c++) {
            gint w = 0;
            gchar *t = c < row->len ? cell_text (g_ptr_array_index (row, c), max_w, &w, cut_cells)
                                    : g_strdup ("");
            guint n = g_utf8_strlen (t, -1);

            if (c) {
               Seg s;
               g_string_append (out, "\t");
               chars++;
               s.line = r - from; s.start = chars; s.len = 1; s.col = -1; s.head = head;
               g_array_append_val (segs, s);
               g_string_append (out, "│\t");
               chars += 2;
            } else if (l->right[0]) {
               g_string_append_c (out, '\t');
               chars++;
            }
            if (n) {
               Seg s = { r - from, chars, n, c, head };
               g_array_append_val (segs, s);
            }
            g_string_append (out, t);
            chars += n;
            g_free (t);
         }
         if (to_end) g_string_append_c (out, '\t');
      }
      if (r + 1 < to) g_string_append_c (out, '\n');
   }

   gtk_text_buffer_set_text (buf, out->str, out->len);

   /* the tab stops, for the whole text */
   tabtag = gtk_text_tag_table_lookup (gtk_text_buffer_get_tag_table (buf), "csv-tabs");
   tabs = make_tabs (l, to_end);
   g_object_set (tabtag, "tabs", tabs, NULL);
   pango_tab_array_free (tabs);
   gtk_text_buffer_get_bounds (buf, &a, &b);
   gtk_text_buffer_apply_tag (buf, tabtag, &a, &b);

   for (guint i = 0; i < segs->len; i++) {
      Seg *s = &g_array_index (segs, Seg, i);
      gchar name[16];

      gtk_text_buffer_get_iter_at_line_offset (buf, &a, s->line, s->start);
      b = a;
      gtk_text_iter_forward_chars (&b, s->len);
      if (s->col < 0) {
         gtk_text_buffer_apply_tag_by_name (buf, "csv-sep", &a, &b);
      } else if (opts->rainbow) {
         g_snprintf (name, sizeof name, "csv-c%d", s->col % N_RAINBOW);
         gtk_text_buffer_apply_tag_by_name (buf, name, &a, &b);
      }
   }
   /* the header: over the whole line */
   if (opts->header && from == 0 && to > from) {
      gtk_text_buffer_get_iter_at_line (buf, &a, 0);
      b = a;
      gtk_text_iter_forward_to_line_end (&b);
      gtk_text_buffer_apply_tag_by_name (buf, "csv-head", &a, &b);
   }
   g_array_free (segs, TRUE);
   g_string_free (out, TRUE);
}

void
gp_csv_render (GtkTextBuffer *buf, GtkTextBuffer *header_buf, PangoLayout *layout,
               const gchar *text, gsize len, const GpCsvOpts *opts, GpCsvInfo *info)
{
   GpCsvDelim delim = opts->delim;
   GPtrArray *rows;
   Meter meter = { layout, g_hash_table_new (g_direct_hash, g_direct_equal) };
   Layout l = { 0 };
   gboolean *numeric_seen, *not_numeric;
   guint ncols = 0, r, c, body_from;
   gint max_w = opts->shrink ? SHRINK_W : LONG_W;
   gboolean cut_rows = FALSE, cut_cells = FALSE;

   if (delim == GP_CSV_AUTO) {
      gchar d = sniff_delimiter (text, MIN (len, 20000));
      for (delim = GP_CSV_COMMA; delim < GP_CSV_N_DELIMS; delim++)
         if (delim_chars[delim] == d) break;
   }
   ensure_tags (buf);
   if (header_buf) ensure_tags (header_buf);
   rows = parse (text, len, delim_chars[delim], &cut_rows);

   for (r = 0; r < rows->len; r++) {
      GPtrArray *row = g_ptr_array_index (rows, r);
      if (row->len > ncols) ncols = row->len;
   }
   l.ncols = MAX (ncols, 1);
   l.w = g_new0 (gint, l.ncols);
   l.x = g_new0 (gint, l.ncols);
   l.right = g_new0 (gboolean, l.ncols);
   numeric_seen = g_new0 (gboolean, l.ncols);
   not_numeric = g_new0 (gboolean, l.ncols);
   l.space = char_units (&meter, ' ');
   l.bar = char_units (&meter, 0x2502);
   body_from = opts->header ? 1 : 0;
   for (r = 0; r < rows->len; r++) {
      GPtrArray *row = g_ptr_array_index (rows, r);
      for (c = 0; c < row->len; c++) {
         const gchar *s = g_ptr_array_index (row, c);
         gint w = 0, u;
         gboolean dummy = FALSE;
         gchar *t = cell_text (s, max_w, &w, &dummy);
         u = text_units (&meter, t);
         if (u > l.w[c]) l.w[c] = u;
         g_free (t);
         if (r >= body_from && *s) {
            if (is_number (s)) numeric_seen[c] = TRUE;
            else not_numeric[c] = TRUE;
         }
      }
   }
   for (c = 0; c < l.ncols; c++) {
      l.right[c] = numeric_seen[c] && !not_numeric[c];
      /* what the bold header takes more */
      l.w[c] += l.w[c] / 40;
      l.x[c] = c ? l.x[c - 1] + l.w[c - 1] + 2 * l.space + l.bar : 0;
   }
   l.total = l.x[l.ncols - 1] + l.w[l.ncols - 1];

   emit (buf, rows, 0, rows->len, &l, opts, max_w, FALSE, &cut_cells);
   if (header_buf) {
      if (opts->header && rows->len)
         emit (header_buf, rows, 0, 1, &l, opts, max_w, TRUE, &cut_cells);
      else
         gtk_text_buffer_set_text (header_buf, "", 0);
   }

   if (info) {
      info->rows = rows->len;
      info->cols = ncols;
      info->delim = delim;
      info->cut_rows = cut_rows;
      info->cut_cells = cut_cells;
   }
   g_free (l.w);
   g_free (l.x);
   g_free (l.right);
   g_free (numeric_seen);
   g_free (not_numeric);
   g_hash_table_unref (meter.cache);
   g_ptr_array_unref (rows);
}
