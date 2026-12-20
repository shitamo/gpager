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

#include <cmark-gfm.h>
#include <cmark-gfm-core-extensions.h>

#include "markdown.h"

#define INDENT_PX   24     /* a level of lists and quotes */
#define MAX_DEPTH   12

typedef struct {
   GtkTextBuffer *buf;
   GPtrArray     *inline_tags;   /* GtkTextTag: emphasis, links ... in force */
   gint           depth;         /* of lists and quotes: the left margin */
   gint           quote;         /* in a quote (how deep) */
   gboolean       tight;         /* in an item of a tight list */
} Md;


static const gchar *dialect_ids[GP_MD_N_DIALECTS] = {
   "gfm", "gfm-double-tilde", "commonmark",
};

const gchar *
gp_markdown_dialect_id (GpMdDialect dialect)
{
   return dialect < GP_MD_N_DIALECTS ? dialect_ids[dialect] : dialect_ids[0];
}

GpMdDialect
gp_markdown_dialect_by_id (const gchar *id)
{
   guint i;

   for (i = 0; id && i < GP_MD_N_DIALECTS; i++)
      if (!strcmp (id, dialect_ids[i])) return i;
   return GP_MD_GFM;
}


gboolean
gp_markdown_name (const gchar *name)
{
   static const gchar *exts[] = { ".md", ".markdown", ".mkd", ".mdown", ".mkdn", ".mdwn" };
   gsize len = strlen (name);
   guint i;

   for (i = 0; i < G_N_ELEMENTS (exts); i++) {
      gsize n = strlen (exts[i]);
      if (len > n && !g_ascii_strcasecmp (name + len - n, exts[i])) return TRUE;
   }
   return FALSE;
}


/******************************************************************************
 *
 *   tags
 *
 ******************************************************************************/
static GtkTextTag *
tag (GtkTextBuffer *buf, const gchar *name)
{
   GtkTextTagTable *table = gtk_text_buffer_get_tag_table (buf);
   GtkTextTag *t = gtk_text_tag_table_lookup (table, name);

   if (t) return t;
   t = gtk_text_buffer_create_tag (buf, name, NULL);

   if (g_str_has_prefix (name, "md-h") && name[4] >= '1' && name[4] <= '6' && !name[5]) {
      static const gdouble scales[] = { 1.8, 1.5, 1.3, 1.15, 1.05, 1.0 };
      gint level = name[4] - '1';
      g_object_set (t, "weight", PANGO_WEIGHT_BOLD, "scale", scales[level],
                    "pixels-above-lines", level < 2 ? 10 : 6,
                    "pixels-below-lines", level < 2 ? 6 : 2, NULL);
   } else if (!strcmp (name, "md-em")) {
      g_object_set (t, "style", PANGO_STYLE_ITALIC, NULL);
   } else if (!strcmp (name, "md-strong")) {
      g_object_set (t, "weight", PANGO_WEIGHT_BOLD, NULL);
   } else if (!strcmp (name, "md-strike")) {
      g_object_set (t, "strikethrough", TRUE, NULL);
   } else if (!strcmp (name, "md-link")) {
      g_object_set (t, "underline", PANGO_UNDERLINE_SINGLE, NULL);
   } else if (!strcmp (name, "md-codeblock")) {
      g_object_set (t, "left-margin", 20, "right-margin", 8, "wrap-mode", GTK_WRAP_NONE, NULL);
   } else if (!strcmp (name, "md-table")) {
      g_object_set (t, "wrap-mode", GTK_WRAP_NONE, NULL);
   } else if (!strcmp (name, "md-table-head")) {
      g_object_set (t, "weight", PANGO_WEIGHT_BOLD, NULL);
   } else if (g_str_has_prefix (name, "md-depth")) {
      gint d = atoi (name + 8);
      g_object_set (t, "left-margin", 8 + d * INDENT_PX, NULL);
   }
   return t;
}

/* the colors (once the tags are there) */
void
gp_markdown_update_tags (GtkTextBuffer *buf, gboolean dark)
{
   static const struct { const gchar *name, *prop, *light, *dark; } colors[] = {
      { "md-code",      "background",           "#ececec", "#383838" },
      { "md-code",      "foreground",           "#a02040", "#ff9090" },
      { "md-codeblock", "paragraph-background", "#f2f2f2", "#2c2c2c" },
      { "md-link",      "foreground",           "#1a5fb4", "#78aeed" },
      { "md-quote",     "foreground",           "#6a6a6a", "#a8a8a8" },
      { "md-rule",      "foreground",           "#a0a0a0", "#707070" },
      { "md-html",      "foreground",           "#8a8a8a", "#909090" },
      { "md-marker",    "foreground",           "#1a5fb4", "#78aeed" },
   };
   guint i;

   for (i = 0; i < G_N_ELEMENTS (colors); i++) {
      GtkTextTag *t = tag (buf, colors[i].name);
      const gchar *c = dark ? colors[i].dark : colors[i].light;
      if (c) g_object_set (t, colors[i].prop, c, NULL);
   }
}


/******************************************************************************
 *
 *   writing
 *
 ******************************************************************************/
static void
put (Md *m, const gchar *text, gssize len, const gchar *extra)
{
   GtkTextIter end, start;
   gint offset;
   guint i;

   if (len < 0) len = strlen (text);
   if (!len) return;

   gtk_text_buffer_get_end_iter (m->buf, &end);
   offset = gtk_text_iter_get_offset (&end);
   gtk_text_buffer_insert (m->buf, &end, text, len);
   gtk_text_buffer_get_iter_at_offset (m->buf, &start, offset);

   if (m->depth > 0) {
      gchar name[16];
      g_snprintf (name, sizeof name, "md-depth%d", MIN (m->depth, MAX_DEPTH));
      gtk_text_buffer_apply_tag (m->buf, tag (m->buf, name), &start, &end);
   }
   if (m->quote) gtk_text_buffer_apply_tag (m->buf, tag (m->buf, "md-quote"), &start, &end);
   for (i = 0; i < m->inline_tags->len; i++)
      gtk_text_buffer_apply_tag (m->buf, g_ptr_array_index (m->inline_tags, i), &start, &end);
   if (extra) gtk_text_buffer_apply_tag (m->buf, tag (m->buf, extra), &start, &end);
}

/* the last character in the buffer */
static gunichar
last_char (Md *m)
{
   GtkTextIter end;

   gtk_text_buffer_get_end_iter (m->buf, &end);
   if (!gtk_text_iter_backward_char (&end)) return 0;
   return gtk_text_iter_get_char (&end);
}

/* the buffer ends a line, with a blank one after it if blank */
static void
end_block (Md *m, gboolean blank)
{
   GtkTextIter end;
   gint newlines = 0;

   gtk_text_buffer_get_end_iter (m->buf, &end);
   if (gtk_text_iter_is_start (&end)) return;
   /* the newlines there are already */
   while (newlines < 2 && gtk_text_iter_backward_char (&end)
          && gtk_text_iter_get_char (&end) == '\n')
      newlines++;
   if (gtk_text_iter_is_start (&end) && gtk_text_iter_get_char (&end) == '\n') return;
   {
      gint want = blank ? 2 : 1;
      GtkTextIter e;
      gtk_text_buffer_get_end_iter (m->buf, &e);
      while (newlines < want) {
         gtk_text_buffer_insert (m->buf, &e, "\n", 1);
         newlines++;
      }
   }
}

/* the width of text in a fixed width font: kanji and kana take two */
static gsize
text_width (const gchar *s)
{
   gsize w = 0;

   for (; *s; s = g_utf8_next_char (s))
      w += g_unichar_iswide (g_utf8_get_char (s)) ? 2 : 1;
   return w;
}


/******************************************************************************
 *
 *   inlines
 *
 ******************************************************************************/
static void render_block (Md *m, cmark_node *node);
static void plain_text   (cmark_node *node, GString *out);

static void
render_inlines (Md *m, cmark_node *parent)
{
   cmark_node *n;

   for (n = cmark_node_first_child (parent); n; n = cmark_node_next (n)) {
      cmark_node_type type = cmark_node_get_type (n);
      const gchar *ts = cmark_node_get_type_string (n);
      GtkTextTag *t = NULL;

      switch (type) {
      case CMARK_NODE_TEXT:
         put (m, cmark_node_get_literal (n), -1, NULL);
         continue;
      case CMARK_NODE_SOFTBREAK: {
         /* a line break in a paragraph: a space, but not in Japanese */
         gunichar c = last_char (m);
         cmark_node *next = cmark_node_next (n);
         const gchar *lit = next && cmark_node_get_type (next) == CMARK_NODE_TEXT
                            ? cmark_node_get_literal (next) : NULL;
         gunichar d = lit && *lit ? g_utf8_get_char (lit) : 0;
         if (!(g_unichar_iswide (c) || g_unichar_iswide (d))) put (m, " ", 1, NULL);
         continue;
      }
      case CMARK_NODE_LINEBREAK:
         put (m, "\n", 1, NULL);
         continue;
      case CMARK_NODE_CODE:
         put (m, cmark_node_get_literal (n), -1, "md-code");
         continue;
      case CMARK_NODE_HTML_INLINE:
         put (m, cmark_node_get_literal (n), -1, "md-html");
         continue;
      case CMARK_NODE_IMAGE: {
         GString *t = g_string_new (NULL);
         gchar *alt;
         plain_text (n, t);
         alt = g_strstrip (g_string_free (t, FALSE));
         put (m, _("[image: "), -1, "md-html");
         put (m, *alt ? alt : (cmark_node_get_url (n) ? cmark_node_get_url (n) : ""), -1, "md-html");
         put (m, "]", -1, "md-html");
         g_free (alt);
         continue;
      }
      case CMARK_NODE_FOOTNOTE_REFERENCE: {
         gchar *s = g_strdup_printf ("[^%s]", cmark_node_get_literal (n)
                                               ? cmark_node_get_literal (n) : "");
         put (m, s, -1, "md-link");
         g_free (s);
         continue;
      }
      case CMARK_NODE_EMPH:   t = tag (m->buf, "md-em"); break;
      case CMARK_NODE_STRONG: t = tag (m->buf, "md-strong"); break;
      case CMARK_NODE_LINK:   t = tag (m->buf, "md-link"); break;
      default:
         if (ts && !strcmp (ts, "strikethrough")) t = tag (m->buf, "md-strike");
         break;
      }
      if (t) g_ptr_array_add (m->inline_tags, t);
      render_inlines (m, n);
      if (t) g_ptr_array_remove_index (m->inline_tags, m->inline_tags->len - 1);
   }
}


/******************************************************************************
 *
 *   blocks
 *
 ******************************************************************************/
static void
render_children (Md *m, cmark_node *node)
{
   cmark_node *n;
   for (n = cmark_node_first_child (node); n; n = cmark_node_next (n))
      render_block (m, n);
}

/* the text in a node (of a cell of a table, the alt of an image) */
static void
plain_text (cmark_node *node, GString *out)
{
   cmark_node *n;

   for (n = cmark_node_first_child (node); n; n = cmark_node_next (n)) {
      switch (cmark_node_get_type (n)) {
      case CMARK_NODE_TEXT:
      case CMARK_NODE_CODE:
      case CMARK_NODE_HTML_INLINE:
         g_string_append (out, cmark_node_get_literal (n));
         break;
      case CMARK_NODE_SOFTBREAK:
      case CMARK_NODE_LINEBREAK:
         g_string_append_c (out, ' ');
         break;
      default:
         plain_text (n, out);
         break;
      }
   }
}

/* a table: in columns, of | and - (the box drawing characters are of
   two widths in some fonts) */
static void
render_table (Md *m, cmark_node *table)
{
   guint ncols = cmark_gfm_extensions_get_table_columns (table), r, c;
   uint8_t *align = cmark_gfm_extensions_get_table_alignments (table);
   GPtrArray *rows = g_ptr_array_new_with_free_func ((GDestroyNotify) g_strfreev);
   gsize *widths;
   cmark_node *row, *cell;
   GArray *head = g_array_new (FALSE, FALSE, sizeof (gboolean));

   if (!ncols) ncols = 1;
   widths = g_new0 (gsize, ncols);
   for (row = cmark_node_first_child (table); row; row = cmark_node_next (row)) {
      gchar **cells = g_new0 (gchar *, ncols + 1);
      gboolean is_head = !g_strcmp0 (cmark_node_get_type_string (row), "table_header");
      for (c = 0, cell = cmark_node_first_child (row); cell && c < ncols;
           cell = cmark_node_next (cell), c++)
      {
         GString *t = g_string_new (NULL);
         plain_text (cell, t);
         cells[c] = g_strstrip (g_string_free (t, FALSE));
         widths[c] = MAX (widths[c], text_width (cells[c]));
      }
      for (; c < ncols; c++) cells[c] = g_strdup ("");
      g_ptr_array_add (rows, cells);
      g_array_append_val (head, is_head);
   }

   for (r = 0; r < rows->len; r++) {
      gchar **cells = g_ptr_array_index (rows, r);
      gboolean is_head = g_array_index (head, gboolean, r);
      put (m, "|", 1, "md-table");
      for (c = 0; c < ncols; c++) {
         gsize pad = widths[c] - text_width (cells[c]);
         gsize left = align && align[c] == 'r' ? pad : align && align[c] == 'c' ? pad / 2 : 0;
         gchar *sl = g_strnfill (left + 1, ' '), *sr = g_strnfill (pad - left + 1, ' ');
         put (m, sl, -1, "md-table");
         put (m, cells[c], -1, is_head ? "md-table-head" : "md-table");
         put (m, sr, -1, "md-table");
         put (m, "|", 1, "md-table");
         g_free (sl);
         g_free (sr);
      }
      put (m, "\n", 1, "md-table");
      if (is_head) {
         put (m, "|", 1, "md-table");
         for (c = 0; c < ncols; c++) {
            gchar *dash = g_strnfill (widths[c] + 2, '-');
            put (m, dash, -1, "md-table");
            put (m, "|", 1, "md-table");
            g_free (dash);
         }
         put (m, "\n", 1, "md-table");
      }
   }
   g_ptr_array_unref (rows);
   g_array_unref (head);
   g_free (widths);
   end_block (m, TRUE);
}

static void
render_list (Md *m, cmark_node *list)
{
   static const gchar *bullets[] = { "• ", "◦ ", "▪ " };
   gboolean ordered = cmark_node_get_list_type (list) == CMARK_ORDERED_LIST;
   gint number = cmark_node_get_list_start (list);
   gboolean tight = cmark_node_get_list_tight (list), was_tight = m->tight;
   gint level = m->depth;
   cmark_node *item;

   m->depth++;
   for (item = cmark_node_first_child (list); item; item = cmark_node_next (item), number++) {
      gchar *marker;
      cmark_node *first;

      if (!g_strcmp0 (cmark_node_get_type_string (item), "tasklist"))
         marker = g_strdup (cmark_gfm_extensions_get_tasklist_item_checked (item) ? "☑ " : "☐ ");
      else if (ordered)
         marker = g_strdup_printf ("%d%s ", number,
                                   cmark_node_get_list_delim (list) == CMARK_PAREN_DELIM ? ")" : ".");
      else
         marker = g_strdup (bullets[level % G_N_ELEMENTS (bullets)]);

      end_block (m, FALSE);
      put (m, marker, -1, "md-marker");
      g_free (marker);

      m->tight = tight;
      /* the first paragraph on the line of the marker */
      first = cmark_node_first_child (item);
      for (; first; first = cmark_node_next (first)) {
         if (first == cmark_node_first_child (item)
             && cmark_node_get_type (first) == CMARK_NODE_PARAGRAPH)
         {
            render_inlines (m, first);
            end_block (m, !tight);
         } else {
            render_block (m, first);
         }
      }
      end_block (m, !tight);
   }
   m->depth--;
   m->tight = was_tight;
   end_block (m, m->depth == 0);
}

static void
render_block (Md *m, cmark_node *node)
{
   cmark_node_type type = cmark_node_get_type (node);
   const gchar *ts = cmark_node_get_type_string (node);

   switch (type) {
   case CMARK_NODE_DOCUMENT:
      render_children (m, node);
      break;

   case CMARK_NODE_PARAGRAPH:
      end_block (m, FALSE);
      render_inlines (m, node);
      end_block (m, !m->tight);
      break;

   case CMARK_NODE_HEADING: {
      gchar name[8];
      GtkTextTag *t;
      g_snprintf (name, sizeof name, "md-h%d", CLAMP (cmark_node_get_heading_level (node), 1, 6));
      t = tag (m->buf, name);
      end_block (m, TRUE);
      g_ptr_array_add (m->inline_tags, t);
      render_inlines (m, node);
      g_ptr_array_remove_index (m->inline_tags, m->inline_tags->len - 1);
      put (m, "\n", 1, NULL);
      if (cmark_node_get_heading_level (node) <= 2) {
         /* a rule under it, as on GitHub */
         put (m, "────────────────────────────────────────", -1, "md-rule");
         put (m, "\n", 1, NULL);
      } else {
         end_block (m, TRUE);
      }
      break;
   }

   case CMARK_NODE_THEMATIC_BREAK:
      end_block (m, TRUE);
      put (m, "────────────────────────────────────────", -1, "md-rule");
      end_block (m, TRUE);
      break;

   case CMARK_NODE_CODE_BLOCK: {
      const gchar *code = cmark_node_get_literal (node);
      gsize len = code ? strlen (code) : 0;
      end_block (m, FALSE);
      while (len && code[len - 1] == '\n') len--;
      put (m, code ? code : "", len, "md-codeblock");
      put (m, "\n", 1, "md-codeblock");
      end_block (m, !m->tight);
      break;
   }

   case CMARK_NODE_HTML_BLOCK:
      end_block (m, FALSE);
      put (m, cmark_node_get_literal (node), -1, "md-html");
      end_block (m, TRUE);
      break;

   case CMARK_NODE_BLOCK_QUOTE:
      end_block (m, FALSE);
      m->depth++;
      m->quote++;
      render_children (m, node);
      m->quote--;
      m->depth--;
      end_block (m, TRUE);
      break;

   case CMARK_NODE_LIST:
      render_list (m, node);
      break;

   case CMARK_NODE_ITEM:
      render_children (m, node);
      break;

   case CMARK_NODE_FOOTNOTE_DEFINITION: {
      gchar *s = g_strdup_printf ("[^%s]: ", cmark_node_get_literal (node)
                                             ? cmark_node_get_literal (node) : "");
      end_block (m, FALSE);
      put (m, s, -1, "md-link");
      g_free (s);
      m->tight = TRUE;
      render_children (m, node);
      m->tight = FALSE;
      end_block (m, TRUE);
      break;
   }

   default:
      if (ts && !strcmp (ts, "table")) {
         end_block (m, FALSE);
         render_table (m, node);
      } else {
         render_children (m, node);
      }
      break;
   }
}


void
gp_markdown_render (GtkTextBuffer *buf, const gchar *text, gsize len, GpMdDialect dialect)
{
   static const gchar *exts[] = { "table", "strikethrough", "tasklist", "autolink" };
   cmark_parser *parser;
   cmark_node *doc;
   Md m = { buf, g_ptr_array_new (), 0, 0, FALSE };
   gint options = CMARK_OPT_DEFAULT;
   guint i;

   cmark_gfm_core_extensions_ensure_registered ();
   if (dialect != GP_MD_COMMONMARK) options |= CMARK_OPT_FOOTNOTES;
   if (dialect == GP_MD_GFM_DOUBLE_TILDE) options |= CMARK_OPT_STRIKETHROUGH_DOUBLE_TILDE;
   parser = cmark_parser_new (options);
   /* CommonMark: none of GitHub's extensions */
   for (i = 0; dialect != GP_MD_COMMONMARK && i < G_N_ELEMENTS (exts); i++) {
      cmark_syntax_extension *ext = cmark_find_syntax_extension (exts[i]);
      if (ext) cmark_parser_attach_syntax_extension (parser, ext);
   }
   cmark_parser_feed (parser, text, len);
   doc = cmark_parser_finish (parser);

   render_block (&m, doc);

   cmark_node_free (doc);
   cmark_parser_free (parser);
   g_ptr_array_free (m.inline_tags, TRUE);
}
