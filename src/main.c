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
 * A pager: a list of files on the left
 * (an archive is gone into like a directory), the text of the one chosen
 * on the right, in the charset it is in.
 */

#include <glib/gi18n.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <locale.h>
#include <stdlib.h>
#include <string.h>

#include <gtk/gtk.h>
#include <gtksourceview/gtksource.h>
#include <glib/gstdio.h>

#include "assoc.h"
#include "fileops.h"
#include "keymap.h"
#include "location.h"
#include "markdown.h"
#include "csv.h"
#include "textconv.h"

#define TEXT_MAX      ((gsize) 16 * 1024 * 1024)  /* bytes shown as text */
#define HEX_MAX       ((gsize) 1024 * 1024)       /* bytes shown as hex */
#define PREVIEW_DELAY 80                          /* ms after the cursor moves */

typedef struct {
   GtkApplicationWindow *win;
   GpLocation           *loc;
   GListStore           *store;
   GtkSingleSelection   *sel;
   GtkWidget            *list;
   GtkWidget            *paned;
   GtkWidget            *path_label;
   GtkWidget            *text;
   GtkTextBuffer        *buf;
   GtkWidget            *enc_dd;
   GtkWidget            *search_bar;
   GtkWidget            *search_entry;
   GtkWidget            *search_count;
   GtkWidget            *list_search_bar;
   GtkWidget            *list_search_entry;
   gboolean              list_search_shift;
   GtkWidget            *list_search_count;
   gboolean              list_search_last; /* F3 goes on in the list */
   GtkWidget            *status_left;
   GtkWidget            *status_right;
   GtkCssProvider       *css;

   /* settings */
   GpEncoding            name_enc;
   gboolean              name_forced;
   gboolean              show_hidden;
   gboolean              ansi;
   gboolean              pc98;
   gchar                *theme;         /* "system", "light", "dark" */
   gchar                *editor;        /* the command, "": the desktop's app */
   guint                 tags_id;
   gboolean              wrap;
   gboolean              hex;
   gboolean              line_numbers;
   gboolean              markdown;      /* the text is shown as Markdown */
   gboolean              md_auto;       /* .md files are, at first */
   GpMdDialect           md_dialect;
   gboolean              setting_md;    /* the toggle is being set (no render) */
   gboolean              csv;           /* the text is shown as a table */
   gboolean              csv_auto;      /* .csv files are, at first */
   gboolean              csv_header;    /* the first row is a header (kept at the top) */
   gboolean              csv_rainbow;   /* columns in colors */
   gboolean              csv_shrink;    /* long cells are cut */
   GpCsvDelim            csv_delim;
   GtkWidget            *hdr_scroll;    /* the header over the table */
   GtkWidget            *hdr_view;
   GtkTextBuffer        *hdr_buf;
   GtkWidget            *text_scroll;
   gboolean              showing_hex;   /* the text is a hex dump */
   gint                  tab_width;
   gchar                *ln_fg;         /* colors of the line numbers, */
   gchar                *ln_bg;         /*   "#rrggbb" or NULL: the theme's */
   gchar                *font;

   /* what is shown */
   GpItem               *cur_item;
   GBytes               *cur_data;
   gboolean              cur_truncated;
   GpEncoding            cur_enc;       /* chosen by the user; AUTO: detect */
   gulong                enc_handler;
   guint                 preview_id;
   gboolean              ready;         /* the window is made */
} Pager;


/* the keys and the associations of all the windows */
static GpKeymap *keymap;
static GpAssoc  *assoc;

static void pager_list    (Pager *p, const gchar *select_name);
static GPtrArray *marked_items (Pager *p);
static void pager_render  (Pager *p);
static void pager_preview (Pager *p);


/******************************************************************************
 *
 *   settings
 *
 ******************************************************************************/
static gchar *
settings_path (void)
{
   return g_build_filename (g_get_user_config_dir (), "gpager", "settings.ini", NULL);
}

static const gchar *name_enc_ids[] = { "auto", "utf8", "cp932", "eucjp", "jis" };
static const GpEncoding name_enc_vals[] = {
   GP_ENC_AUTO, GP_ENC_UTF8, GP_ENC_CP932, GP_ENC_EUCJP, GP_ENC_JIS,
};

static void
settings_load (Pager *p, gint *w, gint *h, gint *pos)
{
   GKeyFile *kf = g_key_file_new ();
   gchar *path = settings_path ();

   p->ansi = TRUE;
   p->wrap = TRUE;
   p->font = NULL;           /* chosen when the window is made */
   p->theme = g_strdup ("system");
   p->tab_width = 8;
   p->md_auto = TRUE;
   p->csv_auto = p->csv_header = p->csv_rainbow = p->csv_shrink = TRUE;
   p->editor = g_strdup ("");
   *w = 1000; *h = 700; *pos = 340;

   if (g_key_file_load_from_file (kf, path, G_KEY_FILE_NONE, NULL)) {
      GError *e = NULL;
      gint v;
      gchar *s;
#define GETB(key, var) do { gboolean b = g_key_file_get_boolean (kf, "pager", key, &e); \
         if (!e) var = b;                                                       \
         g_clear_error (&e); } while (0)
#define GETI(key, var) do { v = g_key_file_get_integer (kf, "pager", key, &e); \
         if (!e && v > 0) var = v;                                            \
         g_clear_error (&e); } while (0)
      GETB ("ansi", p->ansi);
      GETB ("pc98-colors", p->pc98);
      GETB ("wrap", p->wrap);
      GETB ("show-hidden", p->show_hidden);
      GETB ("line-numbers", p->line_numbers);
      GETB ("markdown-auto", p->md_auto);
      GETB ("csv-auto", p->csv_auto);
      GETB ("csv-header", p->csv_header);
      GETB ("csv-rainbow", p->csv_rainbow);
      GETB ("csv-shrink", p->csv_shrink);
      s = g_key_file_get_string (kf, "pager", "csv-delimiter", NULL);
      p->csv_delim = gp_csv_delim_by_id (s);
      g_free (s);
      s = g_key_file_get_string (kf, "pager", "markdown-dialect", NULL);
      p->md_dialect = gp_markdown_dialect_by_id (s);
      g_free (s);
      GETI ("tab-width", p->tab_width);
      GETI ("width", *w);
      GETI ("height", *h);
      GETI ("paned", *pos);
      s = g_key_file_get_string (kf, "pager", "theme", NULL);
      if (s && (!strcmp (s, "light") || !strcmp (s, "dark"))) {
         g_free (p->theme);
         p->theme = s;
      } else {
         g_free (s);
      }
      p->ln_fg = g_key_file_get_string (kf, "pager", "line-number-color", NULL);
      p->ln_bg = g_key_file_get_string (kf, "pager", "line-number-background", NULL);
      if (p->ln_fg && !*p->ln_fg) g_clear_pointer (&p->ln_fg, g_free);
      if (p->ln_bg && !*p->ln_bg) g_clear_pointer (&p->ln_bg, g_free);
      s = g_key_file_get_string (kf, "pager", "editor", NULL);
      if (s) {
         g_free (p->editor);
         p->editor = s;
      }
      s = g_key_file_get_string (kf, "pager", "font", NULL);
      if (s && *s) {
         g_free (p->font);
         p->font = s;
      } else {
         g_free (s);
      }
#undef GETB
#undef GETI
   }
   g_key_file_unref (kf);
   g_free (path);
}

/* a font whose kanji are twice as wide as its ASCII, if there is one:
   the rules and tables of old texts line up */
static gchar *
default_font (GtkWidget *widget)
{
   static const gchar *wanted[] = {
      "Noto Sans Mono CJK JP", "Source Han Code JP", "HackGen Console",
      "Ricty Diminished", "Myrica M", "VL Gothic", "IPAGothic", "TakaoGothic",
   };
   PangoFontMap *map = pango_context_get_font_map (gtk_widget_get_pango_context (widget));
   PangoFontFamily **families = NULL;
   gint n = 0, i, j;
   gchar *font = NULL;

   pango_font_map_list_families (map, &families, &n);
   for (i = 0; i < (gint) G_N_ELEMENTS (wanted) && !font; i++)
      for (j = 0; j < n && !font; j++)
         if (!g_ascii_strcasecmp (pango_font_family_get_name (families[j]), wanted[i]))
            font = g_strdup_printf ("%s 11", wanted[i]);
   g_free (families);
   return font ? font : g_strdup ("Monospace 11");
}

static void
settings_save (Pager *p)
{
   GKeyFile *kf = g_key_file_new ();
   gchar *path = settings_path (), *dir = g_path_get_dirname (path);
   gint w, h;

   gtk_window_get_default_size (GTK_WINDOW (p->win), &w, &h);
   g_key_file_set_boolean (kf, "pager", "ansi", p->ansi);
   g_key_file_set_boolean (kf, "pager", "pc98-colors", p->pc98);
   g_key_file_set_boolean (kf, "pager", "wrap", p->wrap);
   g_key_file_set_boolean (kf, "pager", "show-hidden", p->show_hidden);
   g_key_file_set_boolean (kf, "pager", "line-numbers", p->line_numbers);
   g_key_file_set_boolean (kf, "pager", "markdown-auto", p->md_auto);
   g_key_file_set_boolean (kf, "pager", "csv-auto", p->csv_auto);
   g_key_file_set_boolean (kf, "pager", "csv-header", p->csv_header);
   g_key_file_set_boolean (kf, "pager", "csv-rainbow", p->csv_rainbow);
   g_key_file_set_boolean (kf, "pager", "csv-shrink", p->csv_shrink);
   g_key_file_set_string (kf, "pager", "csv-delimiter", gp_csv_delim_id (p->csv_delim));
   g_key_file_set_string (kf, "pager", "markdown-dialect", gp_markdown_dialect_id (p->md_dialect));
   g_key_file_set_integer (kf, "pager", "tab-width", p->tab_width);
   g_key_file_set_integer (kf, "pager", "width", w);
   g_key_file_set_integer (kf, "pager", "height", h);
   g_key_file_set_integer (kf, "pager", "paned",
                           gtk_paned_get_position (GTK_PANED (p->paned)));
   g_key_file_set_string (kf, "pager", "font", p->font);
   g_key_file_set_string (kf, "pager", "theme", p->theme);
   g_key_file_set_string (kf, "pager", "editor", p->editor);
   g_key_file_set_string (kf, "pager", "line-number-color", p->ln_fg ? p->ln_fg : "");
   g_key_file_set_string (kf, "pager", "line-number-background", p->ln_bg ? p->ln_bg : "");
   g_mkdir_with_parents (dir, 0700);
   g_key_file_save_to_file (kf, path, NULL);
   g_key_file_unref (kf);
   g_free (path);
   g_free (dir);
}


/******************************************************************************
 *
 *   looks
 *
 ******************************************************************************/
static void
apply_font (Pager *p)
{
   PangoFontDescription *desc = pango_font_description_from_string (p->font);
   GString *css = g_string_new ("textview.pager {");
   const gchar *family = pango_font_description_get_family (desc);
   gint size = pango_font_description_get_size (desc);

   if (family) g_string_append_printf (css, " font-family: \"%s\";", family);
   if (size > 0)
      g_string_append_printf (css, " font-size: %g%s;", (double) size / PANGO_SCALE,
                              pango_font_description_get_size_is_absolute (desc) ? "px" : "pt");
   if (pango_font_description_get_weight (desc) != PANGO_WEIGHT_NORMAL)
      g_string_append_printf (css, " font-weight: %d;", pango_font_description_get_weight (desc));
   g_string_append (css, " }\n");
   /* the header of a table is over the text: not transparent */
   g_string_append (css, "textview.csv-pinned, textview.csv-pinned text, scrolledwindow.csv-pinned {"
                    " background-color: @theme_base_color; }\n");
   if (p->pc98)
      g_string_append (css, "textview.pager, textview.pager text, textview.csv-pinned text, scrolledwindow.csv-pinned {"
                       " background-color: #000; color: #e8e8e8; }\n"
                       "textview.pager text selection { background-color: #3060a0; color: #fff; }\n"
                       "textview.pager border, textview.pager gutter {"
                       " background-color: #000; color: #808080; }\n");
   /* the colors chosen for the line numbers: over the others */
   if (p->ln_fg || p->ln_bg) {
      g_string_append (css, "textview.pager border, textview.pager gutter {");
      if (p->ln_fg) g_string_append_printf (css, " color: %s;", p->ln_fg);
      if (p->ln_bg) g_string_append_printf (css, " background-color: %s;", p->ln_bg);
      g_string_append (css, " }\n");
   }
   pango_font_description_free (desc);
   gtk_css_provider_load_from_string (p->css, css->str);
   g_string_free (css, TRUE);
}


/* the colors of ESC [ 3x m: one set for a light background, one for the
   black of the PC-9801 */
static const gchar *colors_light[8] = {
   NULL, "#c01c28", "#26a269", "#a07800", "#1c5fc0", "#a0309a", "#108888", NULL,
};
static const gchar *colors_dark[8] = {
   "#606060", "#ff5050", "#40e040", "#f0f040", "#6080ff", "#ff60ff", "#40f0f0", NULL,
};
static const gchar *bg_light[8] = {
   "#303030", "#f5c0c0", "#c0ecc8", "#f5e8a0", "#c0d4f5", "#ecc0ea", "#bcecec", "#e0e0e0",
};
static const gchar *bg_dark[8] = {
   "#000000", "#a01010", "#108010", "#909010", "#1830a0", "#901090", "#109090", "#c0c0c0",
};

/* the text is on a dark background (PC-98 colors, or a dark theme): its
   own color is light */
static gboolean
text_is_dark (Pager *p)
{
   GdkRGBA c;

   if (p->pc98) return TRUE;
   gtk_widget_get_color (p->text, &c);
   return 0.299 * c.red + 0.587 * c.green + 0.114 * c.blue > 0.5;
}

static void
update_tags (Pager *p)
{
   GtkTextTagTable *table = gtk_text_buffer_get_tag_table (p->buf);
   gboolean dark = text_is_dark (p);
   gint i;

   gp_markdown_update_tags (p->buf, dark);
   if (p->hdr_buf) gp_csv_update_tags (p->hdr_buf, dark);
   gp_csv_update_tags (p->buf, dark);

   for (i = 0; i < 8; i++) {
      gchar name[8];
      GtkTextTag *tag;
      const gchar *c;

      g_snprintf (name, sizeof name, "fg%d", i);
      tag = gtk_text_tag_table_lookup (table, name);
      c = dark ? colors_dark[i] : colors_light[i];
      if (c) g_object_set (tag, "foreground", c, NULL);
      else g_object_set (tag, "foreground-set", FALSE, NULL);

      g_snprintf (name, sizeof name, "bg%d", i);
      tag = gtk_text_tag_table_lookup (table, name);
      g_object_set (tag, "background", dark ? bg_dark[i] : bg_light[i], NULL);
   }
   g_object_set (gtk_text_tag_table_lookup (table, "rev"),
                 "background", dark ? "#e8e8e8" : "#303030",
                 "foreground", dark ? "#000000" : "#ffffff", NULL);
   g_object_set (gtk_text_tag_table_lookup (table, "found"),
                 "background", dark ? "#806000" : "#ffe060",
                 "foreground", dark ? "#ffffff" : "#000000", NULL);
}

/* the colors of the tags, once the new style is in place */
static gboolean
tags_idle (gpointer data)
{
   Pager *p = data;

   p->tags_id = 0;
   update_tags (p);
   return G_SOURCE_REMOVE;
}

static void
queue_update_tags (Pager *p)
{
   if (!p->tags_id) p->tags_id = g_idle_add (tags_idle, p);
}

static void
cb_theme_changed (GObject *settings, GParamSpec *pspec, Pager *p)
{
   queue_update_tags (p);
}


/* GTK 4.20 and later: gtk-interface-color-scheme (GtkInterfaceColorScheme);
   before it: gtk-application-prefer-dark-theme (which 4.20 warns about) */
#define COLOR_SCHEME_PROP   "gtk-interface-color-scheme"
#define COLOR_SCHEME_DARK   2      /* GTK_INTERFACE_COLOR_SCHEME_DARK */
#define COLOR_SCHEME_LIGHT  3      /* GTK_INTERFACE_COLOR_SCHEME_LIGHT */

static const gchar *
theme_property (void)
{
   GtkSettings *settings = gtk_settings_get_default ();

   if (g_object_class_find_property (G_OBJECT_GET_CLASS (settings), COLOR_SCHEME_PROP))
      return COLOR_SCHEME_PROP;
   return "gtk-application-prefer-dark-theme";
}

/* light or dark: the theme's own choice ("system") is what the setting
   was at the start */
static void
apply_theme (Pager *p)
{
   static gboolean got_system = FALSE;
   static gint system_value;     /* the setting at the start, as it was */
   GtkSettings *settings = gtk_settings_get_default ();
   const gchar *prop = theme_property ();
   gboolean scheme = !strcmp (prop, COLOR_SCHEME_PROP);
   gint value;

   if (!got_system) {
      if (scheme) {
         g_object_get (settings, prop, &system_value, NULL);
      } else {
         gboolean dark;
         g_object_get (settings, prop, &dark, NULL);
         system_value = dark;
      }
      got_system = TRUE;
   }

   if (!strcmp (p->theme, "dark"))
      value = scheme ? COLOR_SCHEME_DARK : TRUE;
   else if (!strcmp (p->theme, "light"))
      value = scheme ? COLOR_SCHEME_LIGHT : FALSE;
   else
      value = system_value;

   if (scheme) g_object_set (settings, prop, value, NULL);
   else g_object_set (settings, prop, (gboolean) value, NULL);
   queue_update_tags (p);
}


static void
create_tags (Pager *p)
{
   gint i;

   for (i = 0; i < 8; i++) {
      gchar name[8];
      g_snprintf (name, sizeof name, "fg%d", i);
      gtk_text_buffer_create_tag (p->buf, name, NULL);
      g_snprintf (name, sizeof name, "bg%d", i);
      gtk_text_buffer_create_tag (p->buf, name, NULL);
   }
   gtk_text_buffer_create_tag (p->buf, "rev", NULL);
   gtk_text_buffer_create_tag (p->buf, "bold", "weight", PANGO_WEIGHT_BOLD, NULL);
   gtk_text_buffer_create_tag (p->buf, "under", "underline", PANGO_UNDERLINE_SINGLE, NULL);
   gtk_text_buffer_create_tag (p->buf, "ctrl", "foreground", "#909090",
                               "scale", 0.85, NULL);
   gtk_text_buffer_create_tag (p->buf, "note", "foreground", "#808080",
                               "style", PANGO_STYLE_ITALIC, NULL);
   gtk_text_buffer_create_tag (p->buf, "found", NULL);
   update_tags (p);
}


/******************************************************************************
 *
 *   the text
 *
 ******************************************************************************/
typedef struct {
   gint     fg, bg;      /* 0..7, -1: as it is */
   gboolean bold, under, rev;
} Attr;

typedef struct {
   Pager   *p;
   GString *run;         /* text in attr not yet in the buffer */
   Attr     attr;
   guint    n_crlf, n_lf, n_cr;
} Writer;


static void
writer_insert (Writer *w, const gchar *text, gssize len, const gchar *extra_tag)
{
   GtkTextBuffer *buf = w->p->buf;
   GtkTextIter end, start;
   gint offset;
   Attr *a = &w->attr;
   gint fg = a->fg, bg = a->bg;

   gchar *valid = NULL;

   if (len < 0) len = strlen (text);
   if (len == 0) return;
   /* what GTK takes is UTF-8 only (a last guard) */
   if (!g_utf8_validate (text, len, NULL)) {
      valid = g_utf8_make_valid (text, len);
      text = valid;
      len = strlen (valid);
   }

   gtk_text_buffer_get_end_iter (buf, &end);
   offset = gtk_text_iter_get_offset (&end);
   gtk_text_buffer_insert (buf, &end, text, len);
   gtk_text_buffer_get_iter_at_offset (buf, &start, offset);

   if (extra_tag) gtk_text_buffer_apply_tag_by_name (buf, extra_tag, &start, &end);
   if (a->rev) {
      if (fg < 0 && bg < 0) {
         gtk_text_buffer_apply_tag_by_name (buf, "rev", &start, &end);
         fg = -2;
      } else {
         gint t = fg < 0 ? 7 : fg;
         fg = bg < 0 ? 0 : bg;
         bg = t;
      }
   }
   if (fg >= 0) {
      gchar name[8];
      g_snprintf (name, sizeof name, "fg%d", fg);
      gtk_text_buffer_apply_tag_by_name (buf, name, &start, &end);
   }
   if (bg >= 0) {
      gchar name[8];
      g_snprintf (name, sizeof name, "bg%d", bg);
      gtk_text_buffer_apply_tag_by_name (buf, name, &start, &end);
   }
   if (a->bold) gtk_text_buffer_apply_tag_by_name (buf, "bold", &start, &end);
   if (a->under) gtk_text_buffer_apply_tag_by_name (buf, "under", &start, &end);
   g_free (valid);
}

static void
writer_flush (Writer *w)
{
   if (!w->run->len) return;
   writer_insert (w, w->run->str, w->run->len, NULL);
   g_string_truncate (w->run, 0);
}

/* ESC [ ... m (SGR): the colors of ANSI, and of the PC-9801 (16 .. 23) */
static void
apply_sgr (Attr *a, const gchar *params, gsize len)
{
   /* PC-9801: 16 black 17 red 18 blue 19 magenta 20 green 21 yellow
      22 cyan 23 white; as ANSI numbers */
   static const gint pc98[8] = { 0, 1, 4, 5, 2, 3, 6, 7 };
   gchar *s = g_strndup (params, len), **parts, **q;

   if (!*s) {
      g_free (s);
      s = g_strdup ("0");
   }
   parts = g_strsplit (s, ";", -1);
   for (q = parts; *q; q++) {
      gint n = **q ? atoi (*q) : 0;
      if (n == 0) {
         a->fg = a->bg = -1;
         a->bold = a->under = a->rev = FALSE;
      } else if (n == 1) a->bold = TRUE;
      else if (n == 4) a->under = TRUE;
      else if (n == 7) a->rev = TRUE;
      else if (n == 22) a->bold = FALSE;
      else if (n == 24) a->under = FALSE;
      else if (n == 27) a->rev = FALSE;
      else if (n >= 30 && n <= 37) a->fg = n - 30;
      else if (n == 39) a->fg = -1;
      else if (n >= 40 && n <= 47) a->bg = n - 40;
      else if (n == 49) a->bg = -1;
      else if (n >= 90 && n <= 97) a->fg = n - 90;
      else if (n >= 100 && n <= 107) a->bg = n - 100;
      else if (n >= 16 && n <= 23) a->fg = pc98[n - 16];
   }
   g_strfreev (parts);
   g_free (s);
}


/* text (UTF-8) into the buffer; *eof_rest: bytes after ^Z not shown */
static void
write_text (Writer *w, const gchar *s, gsize len, gsize *eof_rest)
{
   gboolean ansi = w->p->ansi;
   gsize i;

   *eof_rest = 0;
   for (i = 0; i < len; i++) {
      guchar c = s[i];

      if (c >= 0x20 && c != 0x7f) {
         g_string_append_c (w->run, c);
         continue;
      }

      switch (c) {
      case '\n':
         w->n_lf++;
         g_string_append_c (w->run, '\n');
         continue;
      case '\r':
         if (i + 1 < len && s[i + 1] == '\n') {
            w->n_crlf++;
            w->n_lf--;          /* counted with the \n next */
         } else {
            w->n_cr++;
            g_string_append_c (w->run, '\n');
         }
         continue;
      case '\t':
         g_string_append_c (w->run, '\t');
         continue;
      case 0x1a: {
         /* MS-DOS EOF: the rest is garbage, unless it is more text */
         gsize j;
         for (j = i; j < len && (s[j] == 0x1a || s[j] == 0); j++) ;
         *eof_rest = len - j;
         i = len;
         continue;
      }
      case 0x1b:
         if (ansi && i + 1 < len) {
            if (s[i + 1] == '[') {
               gsize j = i + 2;
               /* parameters and intermediates (ASCII) up to the final byte;
                  anything else ends a sequence that is not one */
               while (j < len && (guchar) s[j] >= 0x20 && (guchar) s[j] < 0x40)
                  j++;
               if (j < len && s[j] == 'm') {
                  Attr old = w->attr;
                  apply_sgr (&w->attr, s + i + 2, j - i - 2);
                  if (memcmp (&old, &w->attr, sizeof (Attr))) {
                     Attr now = w->attr;
                     w->attr = old;
                     writer_flush (w);
                     w->attr = now;
                  }
               }
               /* the others (moving the cursor, clearing) mean nothing
                  here.  The final byte goes with it; a byte that is not
                  one (the start of a character) stays */
               if (j < len && (guchar) s[j] >= 0x40 && (guchar) s[j] <= 0x7e)
                  i = j;
               else
                  i = j - 1;
               continue;
            }
            /* ESC ) 3, ESC ( B ...: two characters more; ESC x: one.
               Whole characters (not a byte of one of UTF-8) */
            {
               gint skip = (s[i + 1] == '(' || s[i + 1] == ')' || s[i + 1] == '$') ? 2 : 1;
               const gchar *q = s + i + 1;
               while (skip-- > 0 && q < s + len)
                  q = g_utf8_next_char (q);
               i = MIN ((gsize) (q - s), len) - 1;
            }
            continue;
         }
         break;
      default:
         break;
      }

      /* other controls as ^X */
      {
         gchar caret[3] = { '^', c == 0x7f ? '?' : c + '@', 0 };
         writer_flush (w);
         writer_insert (w, caret, 2, "ctrl");
      }
   }
   writer_flush (w);
}


static gchar *
hex_dump (const guchar *data, gsize len)
{
   GString *s = g_string_sized_new (len * 5);
   gsize i, j;

   for (i = 0; i < len; i += 16) {
      g_string_append_printf (s, "%08" G_GSIZE_MODIFIER "X  ", i);
      for (j = 0; j < 16; j++) {
         if (i + j < len) g_string_append_printf (s, "%02X ", data[i + j]);
         else g_string_append (s, "   ");
         if (j == 7) g_string_append_c (s, ' ');
      }
      g_string_append (s, " |");
      for (j = 0; j < 16 && i + j < len; j++) {
         guchar c = data[i + j];
         g_string_append_c (s, c >= 0x20 && c < 0x7f ? c : '.');
      }
      g_string_append (s, "|\n");
   }
   return g_string_free (s, FALSE);
}


static void
set_message (Pager *p, const gchar *msg)
{
   GtkTextIter end;

   gtk_text_buffer_set_text (p->buf, "", 0);
   gtk_text_buffer_get_end_iter (p->buf, &end);
   gtk_text_buffer_insert_with_tags_by_name (p->buf, &end, msg, -1, "note", NULL);
}


static gchar *
format_size (guint64 size)
{
   gchar *n = g_strdup_printf ("%'" G_GUINT64_FORMAT, size);
   gchar *s = g_strdup_printf (_("%s bytes"), n);
   g_free (n);
   return s;
}


/* the header row stays at the top, once the table is scrolled */
static void
csv_update_pin (Pager *p)
{
   GtkAdjustment *adj;
   gboolean show;

   if (!p->hdr_scroll) return;
   adj = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (p->text_scroll));
   show = p->csv && p->csv_header && gtk_adjustment_get_value (adj) > 6;
   gtk_widget_set_visible (p->hdr_scroll, show);
   if (show) {
      GtkAdjustment *h = gtk_scrolled_window_get_hadjustment (GTK_SCROLLED_WINDOW (p->text_scroll));
      gtk_adjustment_set_value (gtk_scrolled_window_get_hadjustment (GTK_SCROLLED_WINDOW (p->hdr_scroll)),
                                gtk_adjustment_get_value (h));
   }
}

static void
cb_csv_scrolled (GtkAdjustment *adj, Pager *p)
{
   csv_update_pin (p);
}

static void
pager_render (Pager *p)
{
   gsize len, skip = 0, bad = 0, eof_rest = 0;
   const guchar *data;
   GString *status = g_string_new (NULL);
   GpEncoding enc;
   gchar *s;
   GpCsvInfo csv_info = { 0 };
   gboolean csv_done = FALSE;

   gtk_text_buffer_set_text (p->buf, "", 0);
   if (p->hdr_buf) gtk_text_buffer_set_text (p->hdr_buf, "", 0);
   if (!p->cur_data) {
      gtk_label_set_text (GTK_LABEL (p->status_right), "");
      g_string_free (status, TRUE);
      return;
   }
   data = g_bytes_get_data (p->cur_data, &len);

   if (p->hex || (p->cur_enc == GP_ENC_AUTO && gp_looks_binary (data, len))) {
      gchar *dump;
      gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (p->text), GTK_WRAP_NONE);
      gtk_source_view_set_show_line_numbers (GTK_SOURCE_VIEW (p->text), FALSE);
      p->showing_hex = TRUE;
      dump = hex_dump (data, MIN (len, HEX_MAX));
      GtkTextIter end;
      gtk_text_buffer_set_text (p->buf, dump, -1);
      g_free (dump);
      if (len > HEX_MAX) {
         gtk_text_buffer_get_end_iter (p->buf, &end);
         gtk_text_buffer_insert_with_tags_by_name (p->buf, &end,
               _("\n[the rest is not shown]\n"), -1, "note", NULL);
      }
      g_string_append (status, p->hex ? _("Hex dump") : _("Binary (hex dump)"));
   } else {
      Writer w = { p, g_string_new (NULL), { -1, -1, FALSE, FALSE, FALSE }, 0, 0, 0 };
      GpEncoding detected = gp_detect_encoding (data, len, &skip);
      gchar *text;
      gsize text_len;

      gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (p->text),
                                   p->wrap ? GTK_WRAP_WORD_CHAR : GTK_WRAP_NONE);
      gtk_source_view_set_show_line_numbers (GTK_SOURCE_VIEW (p->text),
                                             p->line_numbers && !p->markdown && !p->csv);
      if (p->markdown)
         gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (p->text), GTK_WRAP_WORD_CHAR);
      if (p->csv)
         gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (p->text), GTK_WRAP_NONE);
      p->showing_hex = FALSE;
      enc = p->cur_enc == GP_ENC_AUTO ? detected : p->cur_enc;
      if (p->cur_enc != GP_ENC_AUTO && skip
          && !((enc == GP_ENC_UTF8 && skip == 3)
               || ((enc == GP_ENC_UTF16LE || enc == GP_ENC_UTF16BE) && skip == 2)))
         skip = 0;
      text = gp_convert_lenient (data + skip, len - skip, enc, &bad, &text_len);
      if (p->csv) {
         GpCsvOpts opts = { p->csv_delim, p->csv_header, p->csv_rainbow, p->csv_shrink };
         gsize n;
         for (n = 0; n < text_len && text[n] && text[n] != 0x1a; n++)
            ;
         {
            PangoLayout *lay = gtk_widget_create_pango_layout (p->text, NULL);
            gp_csv_render (p->buf, p->hdr_buf, lay, text, n, &opts, &csv_info);
            g_object_unref (lay);
         }
         csv_done = TRUE;
      } else if (p->markdown) {
         gsize n;
         /* as far as a NUL or ^Z (cmark wants a text) */
         for (n = 0; n < text_len && text[n] && text[n] != 0x1a; n++) ;
         gp_markdown_render (p->buf, text, n, p->md_dialect);
      } else {
         write_text (&w, text, text_len, &eof_rest);
      }
      g_string_free (w.run, TRUE);
      g_free (text);

      g_string_append (status, gp_encoding_label (enc));
      if (p->cur_enc == GP_ENC_AUTO) g_string_append (status, _(" (auto detected)"));
      if (csv_done) {
         g_string_append_printf (status, _("  CSV view (delimiter: %s, %u rows × %u columns)"),
                                 gp_csv_delim_label (csv_info.delim),
                                 csv_info.rows, csv_info.cols);
         if (csv_info.cut_cells) g_string_append (status, _(" long cells cut"));
         if (csv_info.cut_rows) g_string_append (status, _(" too many rows, partly shown"));
      }
      if (p->markdown && !csv_done) {
         static const gchar *names[GP_MD_N_DIALECTS] = {
            "GitHub", N_("GitHub, ~~ only"), "CommonMark",
         };
         g_string_append_printf (status, _("  Markdown view (%s)"), _(names[p->md_dialect]));
      }
      if (skip) g_string_append (status, _(" with BOM"));
      if (w.n_crlf + w.n_lf + w.n_cr) {
         guint kinds = (w.n_crlf > 0) + (w.n_lf > 0) + (w.n_cr > 0);
         g_string_append (status, _("  Newline: "));
         g_string_append (status, kinds > 1 ? _("mixed") : w.n_crlf ? "CRLF" : w.n_lf ? "LF" : "CR");
      }
      if (bad)
         g_string_append_printf (status, _("  Bytes that cannot be converted: %lu"), (gulong) bad);
      if (eof_rest) {
         GtkTextIter end;
         gchar *note = g_strdup_printf (_("\n[%lu bytes after the EOF (^Z) are not shown]\n"),
                                        (gulong) eof_rest);
         gtk_text_buffer_get_end_iter (p->buf, &end);
         gtk_text_buffer_insert_with_tags_by_name (p->buf, &end, note, -1, "note", NULL);
         g_free (note);
      }
      if (p->cur_truncated) {
         GtkTextIter end;
         gtk_text_buffer_get_end_iter (p->buf, &end);
         gtk_text_buffer_insert_with_tags_by_name (p->buf, &end,
               _("\n[too large, only the beginning is shown]\n"), -1, "note", NULL);
      }
   }

   s = format_size (len);
   g_string_append_printf (status, "  %s%s  TAB %d", s, p->cur_truncated ? _(" or more") : "",
                           p->tab_width);
   g_free (s);
   gtk_label_set_text (GTK_LABEL (p->status_right), status->str);
   g_string_free (status, TRUE);

   {
      GtkTextIter start;
      gtk_text_buffer_get_start_iter (p->buf, &start);
      gtk_text_buffer_place_cursor (p->buf, &start);
      gtk_text_view_scroll_to_iter (GTK_TEXT_VIEW (p->text), &start, 0, FALSE, 0, 0);
   }
   csv_update_pin (p);
}


/******************************************************************************
 *
 *   the list
 *
 ******************************************************************************/
static GpItem *
selected_item (Pager *p)
{
   return gtk_single_selection_get_selected_item (p->sel);
}

static void
set_cur_data (Pager *p, GpItem *item, GBytes *data, gboolean truncated)
{
   g_clear_object (&p->cur_item);
   if (p->cur_data) g_bytes_unref (p->cur_data);
   p->cur_item = item ? g_object_ref (item) : NULL;
   p->cur_data = data;
   p->cur_truncated = truncated;

   /* a new file: the charset is detected again; Markdown if it is one */
   p->cur_enc = GP_ENC_AUTO;
   p->markdown = item && p->md_auto && gp_markdown_name (item->name);
   p->csv = item && !p->markdown && p->csv_auto && gp_csv_name (item->name);
   p->setting_md = TRUE;
   g_action_change_state (g_action_map_lookup_action (G_ACTION_MAP (p->win), "markdown"),
                          g_variant_new_boolean (p->markdown));
   g_action_change_state (g_action_map_lookup_action (G_ACTION_MAP (p->win), "csv"),
                          g_variant_new_boolean (p->csv));
   p->setting_md = FALSE;
   g_signal_handler_block (p->enc_dd, p->enc_handler);
   gtk_drop_down_set_selected (GTK_DROP_DOWN (p->enc_dd), 0);
   g_signal_handler_unblock (p->enc_dd, p->enc_handler);
}

static void
update_status_left (Pager *p, GpItem *item)
{
   GString *s = g_string_new (NULL);
   guint n = g_list_model_get_n_items (G_LIST_MODEL (p->store));

   if (n) {
      GpItem *first = g_list_model_get_item (G_LIST_MODEL (p->store), 0);
      if (first->kind == GP_ITEM_PARENT) n--;
      g_object_unref (first);
   }
   g_string_append_printf (s, _("%u entries"), n);
   {
      GPtrArray *marked = marked_items (p);
      if (marked->len) g_string_append_printf (s, _(" (%u marked)"), marked->len);
      g_ptr_array_unref (marked);
   }
   if (gp_location_format (p->loc))
      g_string_append_printf (s, "  [%s]", gp_location_format (p->loc));
   if (item && item->kind != GP_ITEM_PARENT && item->name_bytes) {
      if (item->name_enc == GP_ENC_AUTO)
         g_string_append (s, _("  Name: unreadable bytes are shown as %XX"));
      else
         g_string_append_printf (s, item->name_forced ? _("  Name: converted from %s (specified)")
                                                           : _("  Name: converted from %s (estimated)"),
                                 gp_encoding_label (item->name_enc));
   }
   if (item && item->kind == GP_ITEM_FILE && gp_assoc_find (assoc, item->name))
      g_string_append_printf (s, "  Enter: %s", gp_assoc_find (assoc, item->name));
   gtk_label_set_text (GTK_LABEL (p->status_left), s->str);
   g_string_free (s, TRUE);
}

static void
pager_preview (Pager *p)
{
   GpItem *item = selected_item (p);
   GError *error = NULL;
   GBytes *data;
   gboolean truncated = FALSE;

   update_status_left (p, item);

   if (!item || item->kind != GP_ITEM_FILE) {
      set_cur_data (p, NULL, NULL, FALSE);
      pager_render (p);
      if (item && item->kind == GP_ITEM_DIR)
         set_message (p, _("A directory. Press Enter to go in."));
      else if (item)
         set_message (p, _("Press Enter (or BackSpace) to go up."));
      return;
   }
   if (item == p->cur_item) return;

   if (item->archive) {
      gchar *size = format_size (item->size), *msg;
      set_cur_data (p, item, NULL, FALSE);
      pager_render (p);
      msg = g_strdup_printf (_("An archive (%s).\nPress Enter to list the files in it."), size);
      set_message (p, msg);
      g_free (msg);
      g_free (size);
      return;
   }

   data = gp_location_read (p->loc, item, TEXT_MAX, &truncated, &error);
   if (!data) {
      set_cur_data (p, item, NULL, FALSE);
      pager_render (p);
      set_message (p, error ? error->message : _("Cannot be read"));
      g_clear_error (&error);
      return;
   }
   set_cur_data (p, item, data, truncated);
   pager_render (p);
}

static gboolean
preview_timeout (gpointer data)
{
   Pager *p = data;

   p->preview_id = 0;
   pager_preview (p);
   return G_SOURCE_REMOVE;
}

static void
cb_selection_changed (GObject *object, GParamSpec *pspec, Pager *p)
{
   if (p->preview_id) g_source_remove (p->preview_id);
   p->preview_id = g_timeout_add (PREVIEW_DELAY, preview_timeout, p);
}


static void
select_position (Pager *p, guint pos)
{
   guint n = g_list_model_get_n_items (G_LIST_MODEL (p->store));

   if (!n) return;
   if (pos >= n) pos = n - 1;
   gtk_column_view_scroll_to (GTK_COLUMN_VIEW (p->list), pos, NULL,
                              GTK_LIST_SCROLL_SELECT | GTK_LIST_SCROLL_FOCUS, NULL);
   gtk_single_selection_set_selected (p->sel, pos);
}


/* list the location again; select_name: the item to put the cursor on */
static void
pager_list (Pager *p, const gchar *select_name)
{
   guint i, n, pos = 0;
   gchar *title;

   g_clear_object (&p->cur_item);
   gp_location_list (p->loc, p->store, p->name_enc, p->name_forced, p->show_hidden);

   n = g_list_model_get_n_items (G_LIST_MODEL (p->store));
   for (i = 0; i < n; i++) {
      GpItem *item = g_list_model_get_item (G_LIST_MODEL (p->store), i);
      gboolean match = select_name ? !strcmp (item->name, select_name)
                                   : item->kind != GP_ITEM_PARENT;
      g_object_unref (item);
      if (match) {
         pos = i;
         break;
      }
   }

   title = gp_location_display_path (p->loc);
   gtk_label_set_text (GTK_LABEL (p->path_label), title);
   gtk_widget_set_tooltip_text (p->path_label, title);
   {
      gchar *wt = g_strdup_printf ("%s - gpager", title);
      gtk_window_set_title (GTK_WINDOW (p->win), wt);
      g_free (wt);
   }
   g_free (title);

   select_position (p, pos);
   cb_selection_changed (NULL, NULL, p);
}


static void
show_error (Pager *p, const gchar *msg)
{
   GtkAlertDialog *dlg = gtk_alert_dialog_new ("%s", msg);
   gtk_alert_dialog_show (dlg, GTK_WINDOW (p->win));
   g_object_unref (dlg);
}

static void
pager_up (Pager *p)
{
   gchar *came_from = NULL;

   if (gp_location_up (p->loc, &came_from)) pager_list (p, came_from);
   g_free (came_from);
   gtk_widget_grab_focus (p->list);
}

static void pager_open_with (Pager *p, GpItem *item, const gchar *command);

/* Enter on an item; use_assoc: a file of an associated extension is opened
   by its command */
static void
pager_activate_full (Pager *p, GpItem *item, gboolean use_assoc)
{
   GError *error = NULL;
   const gchar *command;

   if (!item) return;
   if (item->kind == GP_ITEM_PARENT) {
      pager_up (p);
      return;
   }
   if (item->kind == GP_ITEM_DIR) {
      if (gp_location_enter (p->loc, item, &error)) pager_list (p, NULL);
      else show_error (p, error->message);
      g_clear_error (&error);
      return;
   }

   /* a file: by its command, into it if an archive, else read it */
   if (use_assoc && (command = gp_assoc_find (assoc, item->name))) {
      pager_open_with (p, item, command);
      return;
   }
   if (gp_location_enter (p->loc, item, &error)) {
      pager_list (p, NULL);
   } else if (item->archive || !g_error_matches (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED)) {
      show_error (p, error->message);
   } else {
      if (p->preview_id) {
         g_source_remove (p->preview_id);
         p->preview_id = 0;
      }
      pager_preview (p);
      gtk_widget_grab_focus (p->text);
   }
   g_clear_error (&error);
}

static void
pager_activate (Pager *p, GpItem *item)
{
   pager_activate_full (p, item, TRUE);
}

static void
cb_list_activate (GtkColumnView *view, guint position, Pager *p)
{
   GpItem *item = g_list_model_get_item (G_LIST_MODEL (p->store), position);
   pager_activate (p, item);
   if (item) g_object_unref (item);
}


/* the next (or previous) file of the list */
static void
move_file (Pager *p, gint dir)
{
   guint pos = gtk_single_selection_get_selected (p->sel);
   guint n = g_list_model_get_n_items (G_LIST_MODEL (p->store));
   gint i;

   if (pos == GTK_INVALID_LIST_POSITION) return;
   for (i = (gint) pos + dir; i >= 0 && i < (gint) n; i += dir) {
      GpItem *item = g_list_model_get_item (G_LIST_MODEL (p->store), i);
      gboolean file = item->kind == GP_ITEM_FILE && !item->archive;
      g_object_unref (item);
      if (file) {
         select_position (p, i);
         gtk_widget_grab_focus (p->text);
         return;
      }
   }
   gtk_widget_error_bell (p->text);
}


/* the columns */
static void
setup_name (GtkSignalListItemFactory *f, GtkListItem *li, Pager *p)
{
   GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   GtkWidget *label = gtk_label_new (NULL);

   gtk_box_append (GTK_BOX (box), gtk_image_new ());
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_MIDDLE);
   /* at least a few characters of a name, however narrow the list is */
   gtk_label_set_width_chars (GTK_LABEL (label), 8);
   gtk_widget_set_hexpand (label, TRUE);
   gtk_box_append (GTK_BOX (box), label);
   g_object_set_data (G_OBJECT (box), "list-item", li);
   gtk_list_item_set_child (li, box);
}

static void
bind_name (GtkSignalListItemFactory *f, GtkListItem *li, Pager *p)
{
   GpItem *item = gtk_list_item_get_item (li);
   GtkWidget *box = gtk_list_item_get_child (li);
   GtkWidget *image = gtk_widget_get_first_child (box);
   GtkWidget *label = gtk_widget_get_next_sibling (image);
   const gchar *icon;

   switch (item->kind) {
   case GP_ITEM_PARENT: icon = "go-up-symbolic"; break;
   case GP_ITEM_DIR:    icon = "folder-symbolic"; break;
   default:
      icon = item->archive ? "package-x-generic-symbolic" : "text-x-generic-symbolic";
   }
   gtk_image_set_from_icon_name (GTK_IMAGE (image), icon);
   gtk_label_set_text (GTK_LABEL (label), item->name);

   /* a name read in a charset guessed: in italics (the tooltip tells) */
   {
      PangoAttrList *attrs = NULL;
      if (item->name_bytes && item->name_enc != GP_ENC_AUTO) {
         attrs = pango_attr_list_new ();
         pango_attr_list_insert (attrs, pango_attr_style_new (PANGO_STYLE_ITALIC));
      }
      gtk_label_set_attributes (GTK_LABEL (label), attrs);
      if (attrs) pango_attr_list_unref (attrs);
   }

   if (item->kind == GP_ITEM_PARENT) {
      gtk_widget_set_tooltip_text (box, NULL);
   } else if (item->name_bytes) {
      gchar *tip;
      const gchar *what = gp_location_in_archive (p->loc) ? _("path in the archive") : _("file name");
      if (item->name_enc == GP_ENC_AUTO)
         tip = g_strdup_printf (_("%s\n\nThe %s is not UTF-8 and cannot be read, so the unreadable bytes are shown as %%XX.\nOriginal bytes: %s"),
                                item->name, what, item->name_bytes);
      else
         tip = g_strdup_printf (_("%s\n\nThe %s is not UTF-8, so it is shown converted to UTF-8 as %s %s.\nOriginal bytes: %s"),
                                item->name, what, gp_encoding_label (item->name_enc),
                                item->name_forced ? _("(specified in the menu)") : _("(estimated)"),
                                item->name_bytes);
      gtk_widget_set_tooltip_text (box, tip);
      g_free (tip);
   } else {
      gtk_widget_set_tooltip_text (box, item->name);
   }
}

static void
setup_label (GtkSignalListItemFactory *f, GtkListItem *li, gpointer xalign)
{
   GtkWidget *label = gtk_label_new (NULL);
   gtk_label_set_xalign (GTK_LABEL (label), GPOINTER_TO_INT (xalign) ? 1.0 : 0.0);
   gtk_widget_add_css_class (label, "numeric");
   g_object_set_data (G_OBJECT (label), "list-item", li);
   gtk_list_item_set_child (li, label);
}

static void
bind_size (GtkSignalListItemFactory *f, GtkListItem *li, gpointer data)
{
   GpItem *item = gtk_list_item_get_item (li);
   gchar *s = NULL;

   if (item->kind == GP_ITEM_FILE) {
      if (item->size < 10000)
         s = g_strdup_printf ("%" G_GUINT64_FORMAT, item->size);
      else
         s = g_format_size (item->size);
   }
   gtk_label_set_text (GTK_LABEL (gtk_list_item_get_child (li)), s ? s : "");
   g_free (s);
}

static void
bind_date (GtkSignalListItemFactory *f, GtkListItem *li, gpointer data)
{
   GpItem *item = gtk_list_item_get_item (li);
   gchar *s = NULL;

   if (item->mtime > 0) {
      GDateTime *dt = g_date_time_new_from_unix_local (item->mtime);
      if (dt) {
         s = g_date_time_format (dt, "%Y-%m-%d %H:%M");
         g_date_time_unref (dt);
      }
   }
   gtk_label_set_text (GTK_LABEL (gtk_list_item_get_child (li)), s ? s : "");
   g_free (s);
}

static void list_move (Pager *p, gint delta);

/* the column of marks (the files to extract) */
static void
cb_mark_toggled (GtkCheckButton *b, Pager *p)
{
   GpItem *item = g_object_get_data (G_OBJECT (b), "item");

   if (!item) return;
   gp_item_set_marked (item, gtk_check_button_get_active (b));
   update_status_left (p, selected_item (p));
}

static void
cb_item_marked (GpItem *item, GParamSpec *pspec, GtkCheckButton *b)
{
   if (g_object_get_data (G_OBJECT (b), "item") != item) return;
   g_object_set_data (G_OBJECT (b), "item", NULL);
   gtk_check_button_set_active (b, item->marked);
   g_object_set_data (G_OBJECT (b), "item", item);
}

static void
setup_mark (GtkSignalListItemFactory *f, GtkListItem *li, Pager *p)
{
   GtkWidget *b = gtk_check_button_new ();
   gtk_widget_set_focusable (b, FALSE);
   gtk_widget_set_tooltip_text (b, _("Mark (files to extract)"));
   g_signal_connect (b, "toggled", G_CALLBACK (cb_mark_toggled), p);
   g_object_set_data (G_OBJECT (b), "list-item", li);
   gtk_list_item_set_child (li, b);
}

static void
bind_mark (GtkSignalListItemFactory *f, GtkListItem *li, Pager *p)
{
   GpItem *item = gtk_list_item_get_item (li);
   GtkWidget *b = gtk_list_item_get_child (li);

   g_object_set_data (G_OBJECT (b), "item", NULL);
   gtk_check_button_set_active (GTK_CHECK_BUTTON (b), item->marked);
   gtk_widget_set_visible (b, item->kind != GP_ITEM_PARENT);
   g_object_set_data (G_OBJECT (b), "item", item);
   g_signal_connect_object (item, "notify::marked", G_CALLBACK (cb_item_marked), b, 0);
}

static void
unbind_mark (GtkSignalListItemFactory *f, GtkListItem *li, Pager *p)
{
   GpItem *item = gtk_list_item_get_item (li);
   GtkWidget *b = gtk_list_item_get_child (li);

   if (item) g_signal_handlers_disconnect_by_func (item, cb_item_marked, b);
   g_object_set_data (G_OBJECT (b), "item", NULL);
}

/* the items with a mark */
static GPtrArray *
marked_items (Pager *p)
{
   GPtrArray *items = g_ptr_array_new_with_free_func (g_object_unref);
   guint i, n = g_list_model_get_n_items (G_LIST_MODEL (p->store));

   for (i = 0; i < n; i++) {
      GpItem *item = g_list_model_get_item (G_LIST_MODEL (p->store), i);
      if (item->marked) g_ptr_array_add (items, item);
      else g_object_unref (item);
   }
   return items;
}

/* a mark on the item at the cursor, or off; the cursor goes down */
static void
toggle_mark (Pager *p)
{
   GpItem *item = selected_item (p);

   if (!item) return;
   gp_item_set_marked (item, !item->marked);
   update_status_left (p, item);
   list_move (p, 1);
}

/* marks on all, or (if all have one) off all */
static void
toggle_mark_all (Pager *p)
{
   guint i, n = g_list_model_get_n_items (G_LIST_MODEL (p->store));
   gboolean all = TRUE;

   for (i = 0; i < n && all; i++) {
      GpItem *item = g_list_model_get_item (G_LIST_MODEL (p->store), i);
      if (item->kind != GP_ITEM_PARENT && !item->marked) all = FALSE;
      g_object_unref (item);
   }
   for (i = 0; i < n; i++) {
      GpItem *item = g_list_model_get_item (G_LIST_MODEL (p->store), i);
      gp_item_set_marked (item, !all);
      g_object_unref (item);
   }
   update_status_left (p, selected_item (p));
}


static GtkColumnViewColumn *
add_column (Pager *p, const gchar *title, GCallback setup, gpointer setup_data,
            GCallback bind, gpointer bind_data)
{
   GtkListItemFactory *f = gtk_signal_list_item_factory_new ();
   GtkColumnViewColumn *col;

   g_signal_connect (f, "setup", setup, setup_data);
   g_signal_connect (f, "bind", bind, bind_data);
   col = gtk_column_view_column_new (title, f);
   gtk_column_view_append_column (GTK_COLUMN_VIEW (p->list), col);
   g_object_unref (col);
   return col;
}


/******************************************************************************
 *
 *   search
 *
 ******************************************************************************/
#define SEARCH_COUNT_MAX 100000

/* the number of matches and the place of the selected one ("3 / 12") */
static void
search_update_count (Pager *p, const gchar *needle, gboolean found)
{
   GtkTextIter it, ms, me, sel_s, sel_e;
   guint total = 0, idx = 0;
   gboolean has_sel = found && gtk_text_buffer_get_selection_bounds (p->buf, &sel_s, &sel_e);
   gchar *c;

   if (!needle || !*needle) {
      gtk_label_set_text (GTK_LABEL (p->search_count), "");
      return;
   }
   if (!found) {
      gtk_label_set_text (GTK_LABEL (p->search_count), _("none"));
      return;
   }
   gtk_text_buffer_get_start_iter (p->buf, &it);
   while (total < SEARCH_COUNT_MAX
          && gtk_text_iter_forward_search (&it, needle, GTK_TEXT_SEARCH_CASE_INSENSITIVE,
                                           &ms, &me, NULL)) {
      total++;
      if (has_sel && !idx && gtk_text_iter_equal (&ms, &sel_s)) idx = total;
      it = me;
   }
   if (total >= SEARCH_COUNT_MAX) c = g_strdup_printf ("%u / %u+", idx, total);
   else c = g_strdup_printf ("%u / %u", idx, total);
   gtk_label_set_text (GTK_LABEL (p->search_count), c);
   g_free (c);
}

static void
search (Pager *p, gboolean forward, gboolean from_here)
{
   const gchar *needle = gtk_editable_get_text (GTK_EDITABLE (p->search_entry));
   GtkTextIter start, end, from, ms, me;
   gboolean found;

   p->list_search_last = FALSE;
   gtk_text_buffer_get_bounds (p->buf, &start, &end);
   gtk_text_buffer_remove_tag_by_name (p->buf, "found", &start, &end);
   if (!needle || !*needle) {
      search_update_count (p, needle, FALSE);
      return;
   }

   if (gtk_text_buffer_get_selection_bounds (p->buf, &ms, &me))
      from = forward ? (from_here ? ms : me) : ms;
   else
      gtk_text_buffer_get_iter_at_mark (p->buf, &from, gtk_text_buffer_get_insert (p->buf));

   if (forward)
      found = gtk_text_iter_forward_search (&from, needle, GTK_TEXT_SEARCH_CASE_INSENSITIVE,
                                            &ms, &me, NULL)
              || gtk_text_iter_forward_search (&start, needle,
                                               GTK_TEXT_SEARCH_CASE_INSENSITIVE, &ms, &me, NULL);
   else
      found = gtk_text_iter_backward_search (&from, needle, GTK_TEXT_SEARCH_CASE_INSENSITIVE,
                                             &ms, &me, NULL)
              || gtk_text_iter_backward_search (&end, needle,
                                                GTK_TEXT_SEARCH_CASE_INSENSITIVE, &ms, &me, NULL);
   if (!found) {
      gtk_widget_error_bell (p->search_entry);
      search_update_count (p, needle, FALSE);
      return;
   }
   gtk_text_buffer_apply_tag_by_name (p->buf, "found", &ms, &me);
   gtk_text_buffer_select_range (p->buf, &ms, &me);
   search_update_count (p, needle, TRUE);
   gtk_text_view_scroll_to_iter (GTK_TEXT_VIEW (p->text), &ms, 0.1, FALSE, 0, 0);
}

/* the text is another one: the old count is of no use */
static void
cb_buf_changed_count (GtkTextBuffer *b, Pager *p)
{
   if (p->search_count) gtk_label_set_text (GTK_LABEL (p->search_count), "");
}

static void cb_search_changed  (GtkSearchEntry *e, Pager *p) { search (p, TRUE, TRUE); }
static void cb_search_next     (GtkSearchEntry *e, Pager *p) { search (p, TRUE, FALSE); }
static void cb_search_previous (GtkSearchEntry *e, Pager *p) { search (p, FALSE, FALSE); }
static void cb_search_stop     (GtkSearchEntry *e, Pager *p)
{
   gtk_search_bar_set_search_mode (GTK_SEARCH_BAR (p->search_bar), FALSE);
   gtk_widget_grab_focus (p->text);
}


/******************************************************************************
 *
 *   keys
 *
 ******************************************************************************/
/******************************************************************************
 *
 *   actions
 *
 ******************************************************************************/
static void
act_up (GSimpleAction *a, GVariant *v, gpointer data)
{
   pager_up (data);
}

static void
act_reload (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   GpItem *item = selected_item (p);
   gchar *name = item ? g_strdup (item->name) : NULL;

   g_clear_object (&p->cur_item);
   pager_list (p, name);
   g_free (name);
}

static void
act_find (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;

   gtk_search_bar_set_search_mode (GTK_SEARCH_BAR (p->search_bar), TRUE);
   gtk_widget_grab_focus (p->search_entry);
}

static void act_find_next (GSimpleAction *a, GVariant *v, gpointer p) { search (p, TRUE, FALSE); }
static void act_find_prev (GSimpleAction *a, GVariant *v, gpointer p) { search (p, FALSE, FALSE); }

static void
act_focus_toggle (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;

   if (gtk_widget_has_focus (p->text)) gtk_widget_grab_focus (p->list);
   else gtk_widget_grab_focus (p->text);
}


/* toggles */
static void
act_toggle (GSimpleAction *a, GVariant *v, gpointer data)
{
   GVariant *state = g_action_get_state (G_ACTION (a));
   g_action_change_state (G_ACTION (a), g_variant_new_boolean (!g_variant_get_boolean (state)));
   g_variant_unref (state);
}

static void
change_bool (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   const gchar *name = g_action_get_name (G_ACTION (a));
   gboolean on = g_variant_get_boolean (v);

   g_simple_action_set_state (a, v);
   if (!p->ready && strcmp (name, "wrap")) {
      /* the settings put into the toggles at the start */
      if (!strcmp (name, "ansi")) p->ansi = on;
      else if (!strcmp (name, "pc98")) p->pc98 = on;
      else if (!strcmp (name, "hidden")) p->show_hidden = on;
      else if (!strcmp (name, "line-numbers")) p->line_numbers = on;
      else if (!strcmp (name, "md-auto")) p->md_auto = on;
      else if (!strcmp (name, "csv-auto")) p->csv_auto = on;
      else if (!strcmp (name, "csv-header")) p->csv_header = on;
      else if (!strcmp (name, "csv-rainbow")) p->csv_rainbow = on;
      else if (!strcmp (name, "csv-shrink")) p->csv_shrink = on;
      return;
   }
   if (!strcmp (name, "wrap")) {
      p->wrap = on;
      gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (p->text),
                                   on ? GTK_WRAP_WORD_CHAR : GTK_WRAP_NONE);
   } else if (!strcmp (name, "hex")) {
      p->hex = on;
      pager_render (p);
   } else if (!strcmp (name, "ansi")) {
      p->ansi = on;
      pager_render (p);
   } else if (!strcmp (name, "pc98")) {
      p->pc98 = on;
      apply_font (p);
      queue_update_tags (p);
   } else if (!strcmp (name, "hidden")) {
      p->show_hidden = on;
      act_reload (NULL, NULL, p);
   } else if (!strcmp (name, "markdown")) {
      if (p->setting_md) return;
      p->markdown = on;
      if (on && p->csv) {
         p->csv = FALSE;
         p->setting_md = TRUE;
         g_action_change_state (g_action_map_lookup_action (G_ACTION_MAP (p->win), "csv"),
                                g_variant_new_boolean (FALSE));
         p->setting_md = FALSE;
      }
      pager_render (p);
   } else if (!strcmp (name, "csv")) {
      if (p->setting_md) return;
      p->csv = on;
      if (on && p->markdown) {
         p->markdown = FALSE;
         p->setting_md = TRUE;
         g_action_change_state (g_action_map_lookup_action (G_ACTION_MAP (p->win), "markdown"),
                                g_variant_new_boolean (FALSE));
         p->setting_md = FALSE;
      }
      pager_render (p);
   } else if (!strcmp (name, "csv-auto")) {
      p->csv_auto = on;
   } else if (!strcmp (name, "csv-header")) {
      p->csv_header = on;
      if (p->csv) pager_render (p);
   } else if (!strcmp (name, "csv-rainbow")) {
      p->csv_rainbow = on;
      if (p->csv) pager_render (p);
   } else if (!strcmp (name, "csv-shrink")) {
      p->csv_shrink = on;
      if (p->csv) pager_render (p);
   } else if (!strcmp (name, "md-auto")) {
      p->md_auto = on;
   } else if (!strcmp (name, "line-numbers")) {
      p->line_numbers = on;
      /* not of a hex dump */
      gtk_source_view_set_show_line_numbers (GTK_SOURCE_VIEW (p->text),
                                             on && !p->showing_hex);
   }
}

/* the width of a TAB, in characters */
static void
change_tab_width (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   gint w = atoi (g_variant_get_string (v, NULL));

   if (w < 1 || w > 16) return;
   g_simple_action_set_state (a, v);
   p->tab_width = w;
   gtk_source_view_set_tab_width (GTK_SOURCE_VIEW (p->text), w);
   if (p->ready && p->cur_data) pager_render (p);
}

/* 8 -> 4 -> 2 -> 8 */
/* the delimiter of CSV */
static void
change_csv_delim (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;

   g_simple_action_set_state (a, v);
   p->csv_delim = gp_csv_delim_by_id (g_variant_get_string (v, NULL));
   if (p->ready && p->csv) pager_render (p);
}

/* the dialect of Markdown */
static void
change_md_dialect (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;

   g_simple_action_set_state (a, v);
   p->md_dialect = gp_markdown_dialect_by_id (g_variant_get_string (v, NULL));
   if (p->ready && p->markdown) pager_render (p);
}

static void
cycle_tab_width (Pager *p)
{
   gchar s[4];

   g_snprintf (s, sizeof s, "%d", p->tab_width > 4 ? 4 : p->tab_width > 2 ? 2 : 8);
   g_action_change_state (g_action_map_lookup_action (G_ACTION_MAP (p->win), "tab-width"),
                          g_variant_new_string (s));
}

static void
change_name_enc (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   const gchar *id = g_variant_get_string (v, NULL);
   GpItem *item = selected_item (p);
   gint pos = item ? (gint) gtk_single_selection_get_selected (p->sel) : 0;
   guint i;

   g_simple_action_set_state (a, v);
   for (i = 0; i < G_N_ELEMENTS (name_enc_ids); i++) {
      if (!strcmp (id, name_enc_ids[i])) {
         p->name_enc = name_enc_vals[i];
         p->name_forced = p->name_enc != GP_ENC_AUTO;
      }
   }
   /* the names change, the order may: the cursor stays where it is */
   g_clear_object (&p->cur_item);
   gp_location_list (p->loc, p->store, p->name_enc, p->name_forced, p->show_hidden);
   {
      gchar *title = gp_location_display_path (p->loc);
      gtk_label_set_text (GTK_LABEL (p->path_label), title);
      g_free (title);
   }
   select_position (p, pos);
   cb_selection_changed (NULL, NULL, p);
}


static void
change_theme (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;

   g_simple_action_set_state (a, v);
   g_free (p->theme);
   p->theme = g_variant_dup_string (v, NULL);
   if (p->ready) apply_theme (p);
}

static void
cb_font_chosen (GObject *source, GAsyncResult *res, gpointer data)
{
   Pager *p = data;
   PangoFontDescription *desc =
      gtk_font_dialog_choose_font_finish (GTK_FONT_DIALOG (source), res, NULL);

   if (!desc) return;
   g_free (p->font);
   p->font = pango_font_description_to_string (desc);
   pango_font_description_free (desc);
   apply_font (p);
}

static void
act_font (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   GtkFontDialog *dlg = gtk_font_dialog_new ();
   PangoFontDescription *desc = pango_font_description_from_string (p->font);

   gtk_font_dialog_set_title (dlg, _("Font"));
   gtk_font_dialog_choose_font (dlg, GTK_WINDOW (p->win), desc, NULL, cb_font_chosen, p);
   pango_font_description_free (desc);
   g_object_unref (dlg);
}


static void pager_open_path (Pager *p, const gchar *path);

static void
cb_open_chosen (GObject *source, GAsyncResult *res, gpointer data)
{
   Pager *p = data;
   GFile *file = gtk_file_dialog_open_finish (GTK_FILE_DIALOG (source), res, NULL);

   if (!file) return;
   if (g_file_get_path (file)) {
      gchar *path = g_file_get_path (file);
      pager_open_path (p, path);
      g_free (path);
   }
   g_object_unref (file);
}

static void
act_open (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   GtkFileDialog *dlg = gtk_file_dialog_new ();
   GFile *dir = g_file_new_for_path (gp_location_fs_dir (p->loc));

   gtk_file_dialog_set_title (dlg, _("Open"));
   gtk_file_dialog_set_initial_folder (dlg, dir);
   gtk_file_dialog_open (dlg, GTK_WINDOW (p->win), NULL, cb_open_chosen, p);
   g_object_unref (dir);
   g_object_unref (dlg);
}

static void keys_dialog (Pager *p);

static void
act_keys (GSimpleAction *a, GVariant *v, gpointer data)
{
   keys_dialog (data);
}


/******************************************************************************
 *
 *   the editor
 *
 ******************************************************************************/
/* no application id: the desktop file is gpager.desktop and the windows are matched to it by the program name */
#define DESKTOP_ID "gpager.desktop"

/* the line at the top of the text (1 ..) */
static gint
text_top_line (Pager *p)
{
   GdkRectangle rect;
   GtkTextIter iter;

   if (!p->cur_data || p->hex) return 1;
   gint y, height;

   gtk_text_view_get_visible_rect (GTK_TEXT_VIEW (p->text), &rect);
   gtk_text_view_get_line_at_y (GTK_TEXT_VIEW (p->text), &iter, rect.y, NULL);
   /* a line cut at the top: the next one */
   gtk_text_view_get_line_yrange (GTK_TEXT_VIEW (p->text), &iter, &y, &height);
   if (y < rect.y - 2) gtk_text_iter_forward_line (&iter);
   return gtk_text_iter_get_line (&iter) + 1;
}

/* the app of the desktop for texts, not this one */
static GAppInfo *
default_editor_app (void)
{
   GAppInfo *app = g_app_info_get_default_for_type ("text/plain", FALSE);
   GList *list, *l;

   if (app && strcmp (g_app_info_get_id (app) ? g_app_info_get_id (app) : "",
                      DESKTOP_ID))
      return app;
   g_clear_object (&app);
   list = g_app_info_get_recommended_for_type ("text/plain");
   for (l = list; l && !app; l = l->next) {
      const gchar *id = g_app_info_get_id (l->data);
      if (!id || strcmp (id, DESKTOP_ID)) app = g_object_ref (l->data);
   }
   g_list_free_full (list, g_object_unref);
   return app;
}

static gboolean
launch_editor (Pager *p, const gchar *path, gint line, GError **error)
{
   if (!p->editor || !*p->editor) {
      GAppInfo *app = default_editor_app ();
      GFile *file;
      GList list = { NULL, NULL, NULL };
      GdkAppLaunchContext *ctx;
      gboolean ok;

      if (!app) {
         g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                      _("No application to open text was found. Set a command in \"Editor settings…\" of the menu"));
         return FALSE;
      }
      file = g_file_new_for_path (path);
      list.data = file;
      ctx = gdk_display_get_app_launch_context (gtk_widget_get_display (GTK_WIDGET (p->win)));
      ok = g_app_info_launch (app, &list, G_APP_LAUNCH_CONTEXT (ctx), error);
      g_object_unref (ctx);
      g_object_unref (file);
      g_object_unref (app);
      return ok;
   } else {
      gchar **argv = gp_command_argv (p->editor, path, line, error);
      gboolean ok;

      if (!argv) return FALSE;
      ok = g_spawn_async (NULL, argv, NULL,
                          G_SPAWN_SEARCH_PATH | G_SPAWN_STDIN_FROM_DEV_NULL,
                          NULL, NULL, NULL, error);
      g_strfreev (argv);
      return ok;
   }
}

/* a member of an archive in a file of its own (a copy: the archive does
   not change) */
static gchar *
extract_to_temp (Pager *p, GpItem *item, GError **error)
{
   gboolean truncated = FALSE;
   GBytes *data = gp_location_read (p->loc, item, G_MAXSIZE / 2, &truncated, error);
   gchar *dir, *name, *path = NULL;
   gsize len;
   const gchar *bytes;

   if (!data) return NULL;
   dir = g_dir_make_tmp ("gpager-XXXXXX", error);
   if (!dir) {
      g_bytes_unref (data);
      return NULL;
   }
   name = g_strdup (item->name);
   g_strdelimit (name, "/\\", '_');
   path = g_build_filename (dir, name, NULL);
   bytes = g_bytes_get_data (data, &len);
   if (!g_file_set_contents (path, bytes, len, error)) {
      g_clear_pointer (&path, g_free);
   } else {
      g_chmod (path, 0444);      /* a copy: not to be saved over */
   }
   g_bytes_unref (data);
   g_free (name);
   g_free (dir);
   return path;
}

static void
pager_edit (Pager *p)
{
   GpItem *item = selected_item (p);
   GError *error = NULL;
   gchar *path = NULL, *msg;
   gboolean copy = FALSE;
   gint line = text_top_line (p);

   if (!item || item->kind != GP_ITEM_FILE) {
      gtk_widget_error_bell (GTK_WIDGET (p->win));
      return;
   }
   if (item != p->cur_item) line = 1;

   if (gp_location_in_archive (p->loc)) {
      if (item->archive) {
         show_error (p, _("An archive in an archive cannot be opened in an editor."));
         return;
      }
      path = extract_to_temp (p, item, &error);
      copy = TRUE;
   } else {
      path = g_build_filename (gp_location_fs_dir (p->loc), item->raw, NULL);
   }

   if (!path || !launch_editor (p, path, line, &error)) {
      msg = g_strdup_printf (_("Cannot open in the editor: %s"), error ? error->message : "?");
      show_error (p, msg);
      g_free (msg);
   } else {
      msg = copy
         ? g_strdup_printf (_("Extracted %s to a temporary file and opened it in the editor (changes do not go back into the archive)"),
                            item->name)
         : g_strdup_printf (_("Opened %s in the editor (press F5 to reload after changing it)"), item->name);
      gtk_label_set_text (GTK_LABEL (p->status_left), msg);
      g_free (msg);
   }
   g_clear_error (&error);
   g_free (path);
}

/* a file by the command its extension is associated with */
static void
pager_open_with (Pager *p, GpItem *item, const gchar *command)
{
   GError *error = NULL;
   gchar *path = NULL, **argv = NULL, *msg;
   gboolean copy = gp_location_in_archive (p->loc);

   if (copy) path = extract_to_temp (p, item, &error);
   else path = g_build_filename (gp_location_fs_dir (p->loc), item->raw, NULL);

   if (path) argv = gp_command_argv (command, path, 1, &error);
   if (!argv || !g_spawn_async (NULL, argv, NULL,
                                G_SPAWN_SEARCH_PATH | G_SPAWN_STDIN_FROM_DEV_NULL,
                                NULL, NULL, NULL, &error))
   {
      msg = g_strdup_printf (_("Cannot open with \"%s\": %s"), command,
                             error ? error->message : "?");
      show_error (p, msg);
   } else {
      msg = g_strdup_printf (_("Opened %s with \"%s\"%s"), item->name, command,
                             copy ? _(" (extracted from the archive to a temporary file)") : "");
      gtk_label_set_text (GTK_LABEL (p->status_left), msg);
   }
   g_free (msg);
   g_strfreev (argv);
   g_clear_error (&error);
   g_free (path);
}

static void
act_edit (GSimpleAction *a, GVariant *v, gpointer data)
{
   pager_edit (data);
}


/* the settings of the editor */
typedef struct {
   Pager     *p;
   GtkWidget *win;
   GtkWidget *entry;
} EditorDialog;

static void
cb_editor_ok (GtkWidget *w, EditorDialog *e)
{
   g_free (e->p->editor);
   e->p->editor = g_strstrip (g_strdup (gtk_editable_get_text (GTK_EDITABLE (e->entry))));
   settings_save (e->p);
   gtk_window_destroy (GTK_WINDOW (e->win));
}

static void
act_editor_settings (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   EditorDialog *e = g_new0 (EditorDialog, 1);
   GtkWidget *vbox, *hbox, *label, *btn;
   GAppInfo *app = default_editor_app ();
   gchar *text;

   e->p = p;
   e->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (e->win), _("Editor settings"));
   gtk_window_set_transient_for (GTK_WINDOW (e->win), GTK_WINDOW (p->win));
   gtk_window_set_modal (GTK_WINDOW (e->win), TRUE);
   gtk_window_set_default_size (GTK_WINDOW (e->win), 520, -1);
   g_object_set_data_full (G_OBJECT (e->win), "editor-dialog", e, g_free);

   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
   gtk_widget_set_margin_start (vbox, 16);
   gtk_widget_set_margin_end (vbox, 16);
   gtk_widget_set_margin_top (vbox, 16);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (e->win), vbox);

   label = gtk_label_new (_("Editor command:"));
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_box_append (GTK_BOX (vbox), label);
   e->entry = gtk_entry_new ();
   gtk_editable_set_text (GTK_EDITABLE (e->entry), p->editor ? p->editor : "");
   gtk_entry_set_placeholder_text (GTK_ENTRY (e->entry), _("(empty: the default application of the desktop)"));
   g_signal_connect (e->entry, "activate", G_CALLBACK (cb_editor_ok), e);
   gtk_box_append (GTK_BOX (vbox), e->entry);

   text = g_strdup_printf (
      _("%%f is the file name and %%l is the number of the line shown (%%f is added at the end if it is missing).\nExamples:  mousepad %%f      emacs +%%l %%f      gvim +%%l %%f\nAn editor that runs in a terminal is started from the terminal:  mlterm -e vim +%%l %%f\nIf it is empty, the default application for text (now %s) is used.\nA file in an archive is extracted to a temporary file and opened."),
      app ? g_app_info_get_display_name (app) : _("not found"));
   label = gtk_label_new (text);
   g_free (text);
   g_clear_object (&app);
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_label_set_wrap (GTK_LABEL (label), TRUE);
   gtk_label_set_selectable (GTK_LABEL (label), TRUE);
   gtk_widget_add_css_class (label, "dim-label");
   gtk_box_append (GTK_BOX (vbox), label);

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   gtk_widget_set_halign (hbox, GTK_ALIGN_END);
   btn = gtk_button_new_with_label (_("Cancel"));
   g_signal_connect_swapped (btn, "clicked", G_CALLBACK (gtk_window_destroy), e->win);
   gtk_box_append (GTK_BOX (hbox), btn);
   btn = gtk_button_new_with_label ("OK");
   gtk_widget_add_css_class (btn, "suggested-action");
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_editor_ok), e);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);

   gtk_window_present (GTK_WINDOW (e->win));
}


/* the settings of the associations: a row for each */
typedef struct {
   Pager     *p;
   GtkWidget *win;
   GtkWidget *rows;
   GtkWidget *status;
} AssocDialog;

static void
cb_assoc_remove (GtkButton *b, AssocDialog *d)
{
   GtkWidget *row = gtk_widget_get_ancestor (GTK_WIDGET (b), GTK_TYPE_LIST_BOX_ROW);
   if (row) gtk_list_box_remove (GTK_LIST_BOX (d->rows), row);
}

static GtkWidget *
assoc_add_row (AssocDialog *d, const gchar *exts, const gchar *command)
{
   GtkWidget *hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   GtkWidget *ext = gtk_entry_new (), *cmd = gtk_entry_new (), *btn;

   gtk_widget_set_margin_start (hbox, 6);
   gtk_widget_set_margin_end (hbox, 6);
   gtk_widget_set_margin_top (hbox, 3);
   gtk_widget_set_margin_bottom (hbox, 3);
   gtk_editable_set_text (GTK_EDITABLE (ext), exts ? exts : "");
   gtk_editable_set_width_chars (GTK_EDITABLE (ext), 14);
   gtk_editable_set_text (GTK_EDITABLE (cmd), command ? command : "");
   gtk_widget_set_hexpand (cmd, TRUE);
   btn = gtk_button_new_from_icon_name ("list-remove-symbolic");
   gtk_widget_set_tooltip_text (btn, _("Delete this association"));
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_assoc_remove), d);
   gtk_box_append (GTK_BOX (hbox), ext);
   gtk_box_append (GTK_BOX (hbox), cmd);
   gtk_box_append (GTK_BOX (hbox), btn);
   g_object_set_data (G_OBJECT (hbox), "ext", ext);
   g_object_set_data (G_OBJECT (hbox), "cmd", cmd);
   gtk_list_box_append (GTK_LIST_BOX (d->rows), hbox);
   gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (gtk_widget_get_parent (hbox)), FALSE);
   return ext;
}

static void
cb_assoc_add (GtkButton *b, AssocDialog *d)
{
   gtk_widget_grab_focus (assoc_add_row (d, NULL, NULL));
}

static void
cb_assoc_ok (GtkButton *b, AssocDialog *d)
{
   GpAssoc *a = gp_assoc_new ();
   GtkWidget *row;
   GError *error = NULL;

   for (row = gtk_widget_get_first_child (d->rows); row; row = gtk_widget_get_next_sibling (row)) {
      GtkWidget *hbox = GTK_IS_LIST_BOX_ROW (row) ? gtk_list_box_row_get_child (GTK_LIST_BOX_ROW (row)) : NULL;
      const gchar *ext, *cmd;
      if (!hbox || !g_object_get_data (G_OBJECT (hbox), "ext")) continue;
      ext = gtk_editable_get_text (g_object_get_data (G_OBJECT (hbox), "ext"));
      cmd = gtk_editable_get_text (g_object_get_data (G_OBJECT (hbox), "cmd"));
      if (*ext && *cmd) gp_assoc_append (a, ext, cmd);
   }
   if (!gp_assoc_save (a, &error)) {
      gchar *msg = g_strdup_printf (_("Cannot save: %s"), error->message);
      gtk_label_set_text (GTK_LABEL (d->status), msg);
      g_free (msg);
      g_error_free (error);
      gp_assoc_free (a);
      return;
   }
   gp_assoc_free (assoc);
   assoc = a;
   update_status_left (d->p, selected_item (d->p));
   gtk_window_destroy (GTK_WINDOW (d->win));
}

static void
act_assoc_settings (GSimpleAction *act, GVariant *v, gpointer data)
{
   Pager *p = data;
   AssocDialog *d = g_new0 (AssocDialog, 1);
   GtkWidget *vbox, *hbox, *label, *btn, *scroll;
   guint i;

   d->p = p;
   d->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (d->win), _("File associations"));
   gtk_window_set_transient_for (GTK_WINDOW (d->win), GTK_WINDOW (p->win));
   gtk_window_set_modal (GTK_WINDOW (d->win), TRUE);
   gtk_window_set_default_size (GTK_WINDOW (d->win), 640, 460);
   g_object_set_data_full (G_OBJECT (d->win), "assoc-dialog", d, g_free);

   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
   gtk_widget_set_margin_start (vbox, 12);
   gtk_widget_set_margin_end (vbox, 12);
   gtk_widget_set_margin_top (vbox, 12);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (d->win), vbox);

   label = gtk_label_new (_("When a command is associated with an extension, the files with it are opened with the command from the list (with Enter and so on). Shift+Enter opens without the associations.\nAny number of extensions can be written, separated by spaces (also double ones like tar.gz). %f in the command is the file name (for a file in an archive, the temporary file it is extracted to); if there is no %f, the name is added at the end. Case is not distinguished (jpg opens JPG too).\nExample:  extensions \"jpg jpeg png gif\"  command \"eog %f\""));
   gtk_label_set_wrap (GTK_LABEL (label), TRUE);
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_box_append (GTK_BOX (vbox), label);

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   gtk_widget_set_margin_start (hbox, 8);
   label = gtk_label_new (_("Extensions"));
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_widget_set_size_request (label, 150, -1);
   gtk_widget_add_css_class (label, "dim-label");
   gtk_box_append (GTK_BOX (hbox), label);
   label = gtk_label_new (_("Command"));
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_widget_add_css_class (label, "dim-label");
   gtk_box_append (GTK_BOX (hbox), label);
   gtk_box_append (GTK_BOX (vbox), hbox);

   scroll = gtk_scrolled_window_new ();
   gtk_widget_set_vexpand (scroll, TRUE);
   gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
   d->rows = gtk_list_box_new ();
   gtk_list_box_set_selection_mode (GTK_LIST_BOX (d->rows), GTK_SELECTION_NONE);
   gtk_widget_add_css_class (d->rows, "boxed-list");
   gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), d->rows);
   gtk_box_append (GTK_BOX (vbox), scroll);

   for (i = 0; i < assoc->entries->len; i++) {
      GpAssocEntry *e = g_ptr_array_index (assoc->entries, i);
      assoc_add_row (d, e->exts, e->command);
   }

   d->status = gtk_label_new ("");
   gtk_label_set_xalign (GTK_LABEL (d->status), 0);
   gtk_box_append (GTK_BOX (vbox), d->status);

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   btn = gtk_button_new_with_label (_("Add"));
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_assoc_add), d);
   gtk_box_append (GTK_BOX (hbox), btn);
   label = gtk_label_new (NULL);
   gtk_widget_set_hexpand (label, TRUE);
   gtk_box_append (GTK_BOX (hbox), label);
   btn = gtk_button_new_with_label (_("Cancel"));
   g_signal_connect_swapped (btn, "clicked", G_CALLBACK (gtk_window_destroy), d->win);
   gtk_box_append (GTK_BOX (hbox), btn);
   btn = gtk_button_new_with_label ("OK");
   gtk_widget_add_css_class (btn, "suggested-action");
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_assoc_ok), d);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);

   if (assoc->entries->len == 0) assoc_add_row (d, NULL, NULL);
   gtk_window_present (GTK_WINDOW (d->win));
}


/******************************************************************************
 *
 *   the colors of the line numbers
 *
 ******************************************************************************/
typedef struct {
   Pager     *p;
   GtkWidget *win;
   GtkWidget *use[2];      /* check buttons: the color, the background */
   GtkWidget *color[2];    /* GtkColorDialogButton */
   gboolean   setting;     /* the widgets are being set (no callbacks) */
} LineColors;

static gchar *
rgba_hex (const GdkRGBA *c)
{
   return g_strdup_printf ("#%02x%02x%02x", (gint) (c->red * 255 + 0.5),
                           (gint) (c->green * 255 + 0.5), (gint) (c->blue * 255 + 0.5));
}

/* the widgets to the settings, at once */
static void
line_colors_apply (LineColors *d)
{
   gchar **slots[2] = { &d->p->ln_fg, &d->p->ln_bg };
   guint i;

   if (d->setting) return;
   for (i = 0; i < 2; i++) {
      g_clear_pointer (slots[i], g_free);
      gtk_widget_set_sensitive (d->color[i],
                                gtk_check_button_get_active (GTK_CHECK_BUTTON (d->use[i])));
      if (gtk_check_button_get_active (GTK_CHECK_BUTTON (d->use[i])))
         *slots[i] = rgba_hex (gtk_color_dialog_button_get_rgba (GTK_COLOR_DIALOG_BUTTON (d->color[i])));
   }
   apply_font (d->p);
}

static void
cb_line_colors_changed (GObject *obj, GParamSpec *pspec, LineColors *d)
{
   line_colors_apply (d);
}

/* the widgets from the settings (the theme's colors where none is set) */
static void
line_colors_set_widgets (LineColors *d)
{
   const gchar *values[2] = { d->p->ln_fg, d->p->ln_bg };
   GdkRGBA rgba, fg;
   guint i;

   d->setting = TRUE;
   gtk_widget_get_color (d->p->text, &fg);
   for (i = 0; i < 2; i++) {
      gboolean set = values[i] && gdk_rgba_parse (&rgba, values[i]);
      if (!set) {
         /* a guess to start from: dim text, or the opposite of it */
         gboolean dark = 0.299 * fg.red + 0.587 * fg.green + 0.114 * fg.blue > 0.5;
         if (i == 0) gdk_rgba_parse (&rgba, dark ? "#a0a0a0" : "#606060");
         else gdk_rgba_parse (&rgba, dark ? "#303030" : "#e4e4e4");
      }
      gtk_check_button_set_active (GTK_CHECK_BUTTON (d->use[i]), set);
      gtk_color_dialog_button_set_rgba (GTK_COLOR_DIALOG_BUTTON (d->color[i]), &rgba);
      gtk_widget_set_sensitive (d->color[i], set);
   }
   d->setting = FALSE;
}

static void
cb_line_colors_reset (GtkButton *b, LineColors *d)
{
   g_clear_pointer (&d->p->ln_fg, g_free);
   g_clear_pointer (&d->p->ln_bg, g_free);
   apply_font (d->p);
   line_colors_set_widgets (d);
}

static void
cb_line_colors_close (GtkWidget *w, LineColors *d)
{
   settings_save (d->p);
   gtk_window_destroy (GTK_WINDOW (d->win));
}

static gboolean
cb_line_colors_close_request (GtkWindow *win, LineColors *d)
{
   settings_save (d->p);
   return FALSE;
}

static void
act_line_colors (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   LineColors *d = g_new0 (LineColors, 1);
   GtkWidget *vbox, *grid, *hbox, *btn, *label;
   static const gchar *labels[2] = { N_("Set the text color"), N_("Set the background color") };
   guint i;

   d->p = p;
   d->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (d->win), _("Line number colors"));
   gtk_window_set_transient_for (GTK_WINDOW (d->win), GTK_WINDOW (p->win));
   gtk_window_set_resizable (GTK_WINDOW (d->win), FALSE);
   g_object_set_data_full (G_OBJECT (d->win), "line-colors", d, g_free);
   /* closed by its own button or not: the settings are kept */
   g_signal_connect (d->win, "close-request", G_CALLBACK (cb_line_colors_close_request), d);

   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
   gtk_widget_set_margin_start (vbox, 16);
   gtk_widget_set_margin_end (vbox, 16);
   gtk_widget_set_margin_top (vbox, 16);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (d->win), vbox);

   label = gtk_label_new (_("Colors that are not set stay as the theme (or the PC-98 style colors) has them. Changes apply to the text at once."));
   gtk_label_set_wrap (GTK_LABEL (label), TRUE);
   gtk_label_set_max_width_chars (GTK_LABEL (label), 36);
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_box_append (GTK_BOX (vbox), label);

   grid = gtk_grid_new ();
   gtk_grid_set_row_spacing (GTK_GRID (grid), 8);
   gtk_grid_set_column_spacing (GTK_GRID (grid), 12);
   for (i = 0; i < 2; i++) {
      GtkColorDialog *cd = gtk_color_dialog_new ();
      gtk_color_dialog_set_with_alpha (cd, FALSE);
      gtk_color_dialog_set_title (cd, i ? _("Line number background") : _("Line number text"));
      d->use[i] = gtk_check_button_new_with_label (_(labels[i]));
      d->color[i] = gtk_color_dialog_button_new (cd);
      g_signal_connect (d->use[i], "notify::active", G_CALLBACK (cb_line_colors_changed), d);
      g_signal_connect (d->color[i], "notify::rgba", G_CALLBACK (cb_line_colors_changed), d);
      gtk_grid_attach (GTK_GRID (grid), d->use[i], 0, i, 1, 1);
      gtk_grid_attach (GTK_GRID (grid), d->color[i], 1, i, 1, 1);
   }
   gtk_box_append (GTK_BOX (vbox), grid);

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   btn = gtk_button_new_with_label (_("Reset"));
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_line_colors_reset), d);
   gtk_box_append (GTK_BOX (hbox), btn);
   label = gtk_label_new (NULL);
   gtk_widget_set_hexpand (label, TRUE);
   gtk_box_append (GTK_BOX (hbox), label);
   btn = gtk_button_new_with_label (_("Close"));
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_line_colors_close), d);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);

   line_colors_set_widgets (d);

   /* the numbers are to be seen while the colors are chosen */
   if (!p->line_numbers)
      g_action_group_activate_action (G_ACTION_GROUP (p->win), "line-numbers", NULL);
   gtk_window_present (GTK_WINDOW (d->win));
}


/******************************************************************************
 *
 *   extracting
 *
 ******************************************************************************/
typedef struct {
   Pager         *p;
   GpExtractPlan *plan;
   GtkWidget     *win;          /* the dialog of where to, then of progress */
   GtkWidget     *entry;
   gchar         *shown;        /* the entry's text as it was set */
   gchar         *shown_raw;    /*   and the path it stands for */
   gchar         *dest;
   gboolean       overwrite;
   GtkWidget     *label;
   GtkWidget     *bar;
   GCancellable  *cancellable;
   /* the results */
   gboolean       finished;
   guint          written, skipped;
   GString       *failed;
} Extract;

static void
extract_free (Extract *x)
{
   gp_extract_plan_free (x->plan);
   g_free (x->shown);
   g_free (x->shown_raw);
   g_free (x->dest);
   g_clear_object (&x->cancellable);
   if (x->failed) g_string_free (x->failed, TRUE);
   g_free (x);
}

/* the entry shows a path for reading; what it stands for */
static void
extract_set_entry (Extract *x, const gchar *raw)
{
   g_free (x->shown);
   g_free (x->shown_raw);
   x->shown_raw = g_strdup (raw);
   x->shown = gp_display_fs_path (raw);
   gtk_editable_set_text (GTK_EDITABLE (x->entry), x->shown);
}

/* the path typed (raw bytes) */
static gchar *
extract_entry_path (Extract *x)
{
   const gchar *text = gtk_editable_get_text (GTK_EDITABLE (x->entry));
   gchar *path;

   if (!g_strcmp0 (text, x->shown)) return g_strdup (x->shown_raw);
   if (text[0] == '~' && (text[1] == '/' || !text[1]))
      path = g_build_filename (g_get_home_dir (), text + 1, NULL);
   else
      path = g_filename_from_utf8 (text, -1, NULL, NULL, NULL);
   if (path && !g_path_is_absolute (path)) {
      gchar *abs = g_build_filename (gp_location_fs_dir (x->p->loc), path, NULL);
      g_free (path);
      path = abs;
   }
   return path;
}


/* progress, from the thread */
typedef struct {
   Extract *x;
   guint    done, total;
   gchar   *name;
} Progress;

static gboolean
progress_idle (gpointer data)
{
   Progress *pr = data;

   if (pr->x->bar && pr->total) {
      gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (pr->x->bar),
                                     (gdouble) pr->done / pr->total);
      if (pr->name) {
         gchar *t = g_strdup_printf ("%u / %u  %s", pr->done + 1, pr->total, pr->name);
         gtk_label_set_text (GTK_LABEL (pr->x->label), t);
         g_free (t);
      }
   }
   g_free (pr->name);
   g_free (pr);
   return G_SOURCE_REMOVE;
}

static void
extract_progress (guint done, guint total, const gchar *name, gpointer data)
{
   Progress *pr = g_new0 (Progress, 1);
   static gint64 last;
   gint64 now = g_get_monotonic_time ();

   /* not more than 20 times a second (but the last one) */
   if (name && now - last < 50000) return;
   last = now;
   pr->x = data;
   pr->done = done;
   pr->total = total;
   pr->name = g_strdup (name);
   g_idle_add (progress_idle, pr);
}

static void
extract_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
   Extract *x = data;

   x->failed = g_string_new (NULL);
   x->finished = gp_extract_plan_run (x->plan, x->dest, x->overwrite, extract_progress, x,
                                      cancellable, &x->written, &x->skipped, x->failed);
   g_task_return_boolean (task, TRUE);
}

/* after the updates of progress still to come (of a higher priority) */
static gboolean
extract_free_idle (gpointer data)
{
   extract_free (data);
   return G_SOURCE_REMOVE;
}

static void
extract_done (GObject *source, GAsyncResult *res, gpointer data)
{
   Extract *x = data;
   Pager *p = x->p;
   gchar *where = gp_display_fs_path (x->dest), *msg;

   gtk_window_destroy (GTK_WINDOW (x->win));
   x->win = x->bar = x->label = NULL;

   if (!x->finished)
      msg = g_strdup_printf (_("Extraction canceled (%u file(s) already extracted to %s)"), x->written, where);
   else if (x->skipped)
      msg = g_strdup_printf (_("Extracted %u file(s) to %s (%u existing file(s) were kept)"),
                             x->written, where, x->skipped);
   else
      msg = g_strdup_printf (_("Extracted %u file(s) to %s"), x->written, where);
   gtk_label_set_text (GTK_LABEL (p->status_left), msg);
   g_free (msg);

   if (x->failed->len) {
      GtkAlertDialog *dlg = gtk_alert_dialog_new (_("Some files could not be extracted"));
      gtk_alert_dialog_set_detail (dlg, x->failed->str);
      gtk_alert_dialog_show (dlg, GTK_WINDOW (p->win));
      g_object_unref (dlg);
   }

   /* the marks have done their work; a new directory may be in the list */
   if (x->finished) {
      GPtrArray *marked = marked_items (p);
      guint i;
      for (i = 0; i < marked->len; i++) gp_item_set_marked (g_ptr_array_index (marked, i), FALSE);
      g_ptr_array_unref (marked);
   }
   if (!gp_location_in_archive (p->loc)) {
      GpItem *item = selected_item (p);
      gchar *name = item ? g_strdup (item->name) : NULL;
      gchar *status = g_strdup (gtk_label_get_text (GTK_LABEL (p->status_left)));
      pager_list (p, name);
      /* the preview now, not after the message */
      if (p->preview_id) {
         g_source_remove (p->preview_id);
         p->preview_id = 0;
      }
      pager_preview (p);
      gtk_label_set_text (GTK_LABEL (p->status_left), status);
      g_free (status);
      g_free (name);
   }
   g_free (where);
   g_idle_add_full (G_PRIORITY_LOW, extract_free_idle, x, NULL);
}

static void
extract_start (Extract *x)
{
   GtkWidget *vbox, *btn;
   GTask *task;

   /* the dialog of where to becomes one of progress */
   gtk_window_destroy (GTK_WINDOW (x->win));
   x->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (x->win), _("Extracting"));
   gtk_window_set_transient_for (GTK_WINDOW (x->win), GTK_WINDOW (x->p->win));
   gtk_window_set_modal (GTK_WINDOW (x->win), TRUE);
   gtk_window_set_deletable (GTK_WINDOW (x->win), FALSE);
   gtk_window_set_default_size (GTK_WINDOW (x->win), 460, -1);
   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
   gtk_widget_set_margin_start (vbox, 16);
   gtk_widget_set_margin_end (vbox, 16);
   gtk_widget_set_margin_top (vbox, 16);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (x->win), vbox);
   x->label = gtk_label_new ("");
   gtk_label_set_xalign (GTK_LABEL (x->label), 0);
   gtk_label_set_ellipsize (GTK_LABEL (x->label), PANGO_ELLIPSIZE_MIDDLE);
   gtk_box_append (GTK_BOX (vbox), x->label);
   x->bar = gtk_progress_bar_new ();
   gtk_box_append (GTK_BOX (vbox), x->bar);
   btn = gtk_button_new_with_label (_("Cancel"));
   gtk_widget_set_halign (btn, GTK_ALIGN_END);
   x->cancellable = g_cancellable_new ();
   g_signal_connect_swapped (btn, "clicked", G_CALLBACK (g_cancellable_cancel), x->cancellable);
   gtk_box_append (GTK_BOX (vbox), btn);
   gtk_window_present (GTK_WINDOW (x->win));

   task = g_task_new (NULL, x->cancellable, extract_done, x);
   g_task_set_task_data (task, x, NULL);
   g_task_run_in_thread (task, extract_thread);
   g_object_unref (task);
}

static void
cb_extract_existing (GObject *source, GAsyncResult *res, gpointer data)
{
   Extract *x = data;
   gint button = gtk_alert_dialog_choose_finish (GTK_ALERT_DIALOG (source), res, NULL);

   if (button == 1 || button == 2) {
      x->overwrite = button == 2;
      extract_start (x);
   }
   /* else: back to the dialog of where to */
}

static void
cb_extract_ok (GtkWidget *w, Extract *x)
{
   guint existing;

   g_free (x->dest);
   x->dest = extract_entry_path (x);
   if (!x->dest || !*x->dest) {
      gtk_widget_error_bell (x->entry);
      return;
   }
   if (g_file_test (x->dest, G_FILE_TEST_EXISTS) && !g_file_test (x->dest, G_FILE_TEST_IS_DIR)) {
      GtkAlertDialog *dlg = gtk_alert_dialog_new (_("The destination is not a directory"));
      gtk_alert_dialog_show (dlg, GTK_WINDOW (x->win));
      g_object_unref (dlg);
      return;
   }
   existing = gp_extract_plan_existing (x->plan, x->dest);
   if (existing) {
      const gchar *buttons[] = { _("Cancel"), _("Keep existing files"), _("Overwrite"), NULL };
      GtkAlertDialog *dlg = gtk_alert_dialog_new (_("%u file(s) already exist in the destination"), existing);
      gtk_alert_dialog_set_buttons (dlg, buttons);
      gtk_alert_dialog_set_cancel_button (dlg, 0);
      gtk_alert_dialog_set_default_button (dlg, 1);
      gtk_alert_dialog_choose (dlg, GTK_WINDOW (x->win), NULL, cb_extract_existing, x);
      g_object_unref (dlg);
      return;
   }
   extract_start (x);
}

static void
cb_extract_folder_chosen (GObject *source, GAsyncResult *res, gpointer data)
{
   Extract *x = data;
   GFile *dir = gtk_file_dialog_select_folder_finish (GTK_FILE_DIALOG (source), res, NULL);
   gchar *path;

   if (!dir) return;
   path = g_file_get_path (dir);
   if (path) extract_set_entry (x, path);
   g_free (path);
   g_object_unref (dir);
}

static void
cb_extract_browse (GtkButton *b, Extract *x)
{
   GtkFileDialog *dlg = gtk_file_dialog_new ();
   gchar *path = extract_entry_path (x);
   gchar *start = path;
   GFile *folder;

   /* the nearest directory there is */
   while (start && !g_file_test (start, G_FILE_TEST_IS_DIR) && strcmp (start, "/")) {
      gchar *up = g_path_get_dirname (start);
      g_free (start);
      start = up;
   }
   folder = g_file_new_for_path (start ? start : gp_location_fs_dir (x->p->loc));
   gtk_file_dialog_set_title (dlg, _("Extract to"));
   gtk_file_dialog_set_initial_folder (dlg, folder);
   gtk_file_dialog_select_folder (dlg, GTK_WINDOW (x->win), NULL, cb_extract_folder_chosen, x);
   g_object_unref (folder);
   g_object_unref (dlg);
   g_free (start);
}

static gboolean
cb_extract_close (GtkWindow *win, Extract *x)
{
   /* closed before it started */
   if (!x->cancellable) extract_free (x);
   return FALSE;
}

/* the items to extract: those of the marks, or the one at the cursor */
static void pager_extract_items (Pager *p, GPtrArray *items);

static void
pager_extract (Pager *p)
{
   GPtrArray *items = marked_items (p);

   if (!items->len && selected_item (p))
      g_ptr_array_add (items, g_object_ref (selected_item (p)));
   pager_extract_items (p, items);
}

static void
pager_extract_items (Pager *p, GPtrArray *items)
{
   GError *error = NULL;
   GpExtractPlan *plan;
   Extract *x;
   GtkWidget *vbox, *hbox, *label, *btn;
   gchar *text;

   plan = items->len ? gp_extract_plan_new (p->loc, items, p->name_enc, p->name_forced, &error)
                     : NULL;
   g_ptr_array_unref (items);
   if (!plan) {
      show_error (p, error ? error->message : _("There is nothing to extract"));
      g_clear_error (&error);
      return;
   }

   x = g_new0 (Extract, 1);
   x->p = p;
   x->plan = plan;
   x->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (x->win), _("Extract"));
   gtk_window_set_transient_for (GTK_WINDOW (x->win), GTK_WINDOW (p->win));
   gtk_window_set_modal (GTK_WINDOW (x->win), TRUE);
   gtk_window_set_default_size (GTK_WINDOW (x->win), 560, -1);
   g_signal_connect (x->win, "close-request", G_CALLBACK (cb_extract_close), x);

   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
   gtk_widget_set_margin_start (vbox, 16);
   gtk_widget_set_margin_end (vbox, 16);
   gtk_widget_set_margin_top (vbox, 16);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (x->win), vbox);

   text = g_strdup_printf (_("Extract %u file(s). File names are written in UTF-8.\nDestination:"),
                           gp_extract_plan_n_files (plan));
   label = gtk_label_new (text);
   g_free (text);
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_box_append (GTK_BOX (vbox), label);

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   x->entry = gtk_entry_new ();
   gtk_widget_set_hexpand (x->entry, TRUE);
   g_signal_connect (x->entry, "activate", G_CALLBACK (cb_extract_ok), x);
   gtk_box_append (GTK_BOX (hbox), x->entry);
   btn = gtk_button_new_with_label (_("Browse…"));
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_extract_browse), x);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);
   extract_set_entry (x, gp_extract_plan_dest (plan));

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   gtk_widget_set_halign (hbox, GTK_ALIGN_END);
   btn = gtk_button_new_with_label (_("Cancel"));
   g_signal_connect_swapped (btn, "clicked", G_CALLBACK (gtk_window_close), x->win);
   gtk_box_append (GTK_BOX (hbox), btn);
   btn = gtk_button_new_with_label (_("Extract"));
   gtk_widget_add_css_class (btn, "suggested-action");
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_extract_ok), x);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);

   gtk_window_present (GTK_WINDOW (x->win));
   gtk_widget_grab_focus (x->entry);
}

static void
act_extract (GSimpleAction *a, GVariant *v, gpointer data)
{
   pager_extract (data);
}


/******************************************************************************
 *
 *   the menu of the list (a click of the right button)
 *
 ******************************************************************************/
/* the items the menu is for: those of the marks if the one clicked has
   one, else the one clicked */
static GPtrArray *
context_items (Pager *p)
{
   GpItem *item = selected_item (p);
   GPtrArray *items;

   if (item && item->marked) return marked_items (p);
   items = g_ptr_array_new_with_free_func (g_object_unref);
   if (item) g_ptr_array_add (items, g_object_ref (item));
   return items;
}

static void
act_context_extract (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   pager_extract_items (p, context_items (p));
}

static void
act_context_open (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   pager_activate (p, selected_item (p));
}

static void
act_context_open_plain (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   pager_activate_full (p, selected_item (p), FALSE);
}

static void
act_context_mark (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   GpItem *item = selected_item (p);

   if (!item) return;
   gp_item_set_marked (item, !item->marked);
   update_status_left (p, item);
}

static void
cb_context_closed (GtkPopover *popover, gpointer data)
{
   /* after the action it chose (which comes after "closed") */
   g_idle_add_once ((GSourceOnceFunc) gtk_widget_unparent, popover);
}

/* the menu, for the item at the cursor, pointing at (x, y) of the list */
static void
context_menu (Pager *p, gdouble x, gdouble y)
{
   GpItem *item = selected_item (p);
   GMenu *menu, *sec;
   GtkWidget *popover;
   GdkRectangle rect = { (gint) x, (gint) y, 1, 1 };
   gboolean archive = gp_location_in_archive (p->loc);

   if (!item || item->kind == GP_ITEM_PARENT) return;

   menu = g_menu_new ();
   sec = g_menu_new ();
   g_menu_append (sec, item->kind == GP_ITEM_DIR ? _("Open") : _("Open (Enter)"), "win.context-open");
   if (item->kind == GP_ITEM_FILE) {
      if (gp_assoc_find (assoc, item->name))
         g_menu_append (sec, _("Open without the associations"), "win.context-open-plain");
      g_menu_append (sec, _("Open in editor"), "win.edit");
   }
   g_menu_append_section (menu, NULL, G_MENU_MODEL (sec));
   g_object_unref (sec);

   /* extracting: a member or a directory of an archive, or an archive */
   if (archive || (item->kind == GP_ITEM_FILE && item->archive)) {
      gchar *label;
      GPtrArray *items = context_items (p);
      sec = g_menu_new ();
      if (items->len > 1)
         label = g_strdup_printf (_("Extract the %u marked…"), items->len);
      else if (item->kind == GP_ITEM_FILE && item->archive)
         label = g_strdup (_("Extract this whole archive…"));
      else
         label = g_strdup (_("Extract…"));
      g_menu_append (sec, label, "win.context-extract");
      g_menu_append_section (menu, NULL, G_MENU_MODEL (sec));
      g_object_unref (sec);
      g_ptr_array_unref (items);
      g_free (label);
   }

   /* the file operations (not in an archive) */
   if (!archive) {
      static const struct { const gchar *label, *target; } ops[] = {
         { N_("Copy…"),       "copy:menu" },
         { N_("Move…"),         "move:menu" },
         { N_("Rename…"),   "rename:menu" },
         { N_("Trash"),      "trash:menu" },
         { N_("Delete permanently…"),   "delete:menu" },
         { N_("Change attributes…"),   "attr:menu" },
      };
      guint i;
      sec = g_menu_new ();
      for (i = 0; i < G_N_ELEMENTS (ops); i++) {
         GMenuItem *mi = g_menu_item_new (_(ops[i].label), NULL);
         g_menu_item_set_action_and_target_value (mi, "win.file-op",
                                                  g_variant_new_string (ops[i].target));
         g_menu_append_item (sec, mi);
         g_object_unref (mi);
      }
      if (item->name_bytes && item->name_enc != GP_ENC_AUTO) {
         GMenuItem *mi = g_menu_item_new (_("Convert name to UTF-8"), NULL);
         g_menu_item_set_action_and_target_value (mi, "win.file-op",
                                                  g_variant_new_string ("utf8:menu"));
         g_menu_append_item (sec, mi);
         g_object_unref (mi);
      }
      {
         GMenuItem *mi = g_menu_item_new (_("New folder…"), NULL);
         g_menu_item_set_action_and_target_value (mi, "win.file-op",
                                                  g_variant_new_string ("mkdir:menu"));
         g_menu_append_item (sec, mi);
         g_object_unref (mi);
      }
      g_menu_append_section (menu, NULL, G_MENU_MODEL (sec));
      g_object_unref (sec);
   }

   sec = g_menu_new ();
   g_menu_append (sec, item->marked ? _("Unmark") : _("Mark"), "win.context-mark");
   g_menu_append_section (menu, NULL, G_MENU_MODEL (sec));
   g_object_unref (sec);

   /* on the window (the point in its coordinates) */
   {
      graphene_point_t in = GRAPHENE_POINT_INIT ((float) x, (float) y), out;
      if (gtk_widget_compute_point (p->list, GTK_WIDGET (p->win), &in, &out)) {
         rect.x = (gint) out.x;
         rect.y = (gint) out.y;
      }
   }
   popover = gtk_popover_menu_new_from_model (G_MENU_MODEL (menu));
   g_object_unref (menu);
   gtk_widget_set_parent (popover, GTK_WIDGET (p->win));
   gtk_popover_set_has_arrow (GTK_POPOVER (popover), FALSE);
   gtk_widget_set_halign (popover, GTK_ALIGN_START);
   gtk_popover_set_pointing_to (GTK_POPOVER (popover), &rect);
   g_signal_connect (popover, "closed", G_CALLBACK (cb_context_closed), NULL);
   /* after the click (shown in it, the popover is given too little
      height) */
   g_idle_add_once ((GSourceOnceFunc) gtk_popover_popup, popover);
}

/* the right button: the row under it is chosen, then the menu */
static void
cb_list_right_click (GtkGestureClick *g, gint n, gdouble x, gdouble y, Pager *p)
{
   GtkWidget *w = gtk_widget_pick (p->list, x, y, GTK_PICK_DEFAULT);
   GtkListItem *li = NULL;

   for (; w && w != p->list && !li; w = gtk_widget_get_parent (w))
      li = g_object_get_data (G_OBJECT (w), "list-item");
   if (!li || gtk_list_item_get_position (li) == GTK_INVALID_LIST_POSITION) return;

   gtk_gesture_set_state (GTK_GESTURE (g), GTK_EVENT_SEQUENCE_CLAIMED);
   gtk_single_selection_set_selected (p->sel, gtk_list_item_get_position (li));
   gtk_widget_grab_focus (p->list);
   context_menu (p, x, y);
}

/* Shift+click: the files from the cursor to the clicked row are marked
   (the cursor goes to the clicked row) */
static void
cb_list_shift_click (GtkGestureClick *g, gint n, gdouble x, gdouble y, Pager *p)
{
   GdkModifierType st = gtk_event_controller_get_current_event_state (GTK_EVENT_CONTROLLER (g));
   GtkWidget *w;
   GtkListItem *li = NULL;
   guint from, to, i;

   if (!(st & GDK_SHIFT_MASK) || (st & GDK_CONTROL_MASK)) return;
   w = gtk_widget_pick (p->list, x, y, GTK_PICK_DEFAULT);
   for (; w && w != p->list && !li; w = gtk_widget_get_parent (w))
      li = g_object_get_data (G_OBJECT (w), "list-item");
   if (!li || gtk_list_item_get_position (li) == GTK_INVALID_LIST_POSITION) return;

   gtk_gesture_set_state (GTK_GESTURE (g), GTK_EVENT_SEQUENCE_CLAIMED);
   from = gtk_single_selection_get_selected (p->sel);
   to = gtk_list_item_get_position (li);
   if (from == GTK_INVALID_LIST_POSITION) from = to;
   if (from > to) { guint t = from; from = to; to = t; }
   for (i = from; i <= to; i++) {
      GpItem *item = g_list_model_get_item (G_LIST_MODEL (p->sel), i);
      if (item && item->kind != GP_ITEM_PARENT) gp_item_set_marked (item, TRUE);
      if (item) g_object_unref (item);
   }
   gtk_single_selection_set_selected (p->sel, gtk_list_item_get_position (li));
   gtk_widget_grab_focus (p->list);
   update_status_left (p, selected_item (p));
}

/* the key for the menu (Menu, Shift+F10): at the row of the cursor, if it
   can be found, else at the top of the list */
static void
context_menu_key (Pager *p)
{
   graphene_rect_t bounds;
   GtkWidget *row = gtk_root_get_focus (GTK_ROOT (p->win));
   gdouble x = 40, y = 40;

   if (row && gtk_widget_is_ancestor (row, p->list)
       && gtk_widget_compute_bounds (row, p->list, &bounds))
   {
      x = bounds.origin.x + 40;
      y = bounds.origin.y + bounds.size.height;
   }
   context_menu (p, x, y);
}


/******************************************************************************
 *
 *   file operations
 *
 ******************************************************************************/
static gchar *last_dest;      /* where the last copy or move went (raw) */

typedef struct {
   Pager        *p;
   GpFileOp      op;
   GPtrArray    *paths;        /* raw, full */
   gchar        *dest;
   gboolean      overwrite;
   GtkWidget    *win;
   GtkWidget    *entry;
   gchar        *shown, *shown_raw;
   GtkWidget    *label, *bar;
   GCancellable *cancellable;
   gboolean      finished;
   guint         done, skipped;
   GString      *failed;
} FileJob;

static const gchar *op_verbs[] = { N_("Copy"), N_("Move"), N_("Move to Trash"), N_("Delete") };
/* sentences of each operation (a verb cannot be put in a sentence of another language) */
static const gchar *op_progress[] = { N_("Copying"), N_("Moving"), N_("Moving to Trash"), N_("Deleting") };
static const gchar *op_failed[] = {
   N_("Some items could not be copied"), N_("Some items could not be moved"),
   N_("Some items could not be moved to the Trash"), N_("Some items could not be deleted"),
};
static const gchar *op_done[] = {
   N_("Copied %u file(s) to %s"), N_("Moved %u file(s) to %s"),
};
static const gchar *op_ask_one[] = { N_("Copy %s to:"), N_("Move %s to:") };
static const gchar *op_ask_many[] = { N_("Copy %u item(s) to:"), N_("Move %u item(s) to:") };

static void
file_job_free (FileJob *j)
{
   g_ptr_array_unref (j->paths);
   g_free (j->dest);
   g_free (j->shown);
   g_free (j->shown_raw);
   g_clear_object (&j->cancellable);
   if (j->failed) g_string_free (j->failed, TRUE);
   g_free (j);
}

/* the items to work on: of the marks if the one at the cursor has one (or
   from a key, if there are marks), else the one at the cursor */
static GPtrArray *
op_items (Pager *p, gboolean from_menu)
{
   GPtrArray *items = from_menu ? context_items (p) : marked_items (p);
   GpItem *item = selected_item (p);
   guint i;

   if (!items->len && item) g_ptr_array_add (items, g_object_ref (item));
   for (i = items->len; i > 0; i--)
      if (((GpItem *) g_ptr_array_index (items, i - 1))->kind == GP_ITEM_PARENT)
         g_ptr_array_remove_index (items, i - 1);
   return items;
}

static GPtrArray *
item_paths (Pager *p, GPtrArray *items)
{
   GPtrArray *paths = g_ptr_array_new_with_free_func (g_free);
   guint i;

   for (i = 0; i < items->len; i++) {
      GpItem *item = g_ptr_array_index (items, i);
      g_ptr_array_add (paths, g_build_filename (gp_location_fs_dir (p->loc), item->raw, NULL));
   }
   return paths;
}

/* the list again, the cursor where it was, a message in the status */
static void
relist_with (Pager *p, const gchar *select, const gchar *message)
{
   GpItem *item = selected_item (p);
   gchar *name = select ? g_strdup (select) : item ? g_strdup (item->name) : NULL;

   pager_list (p, name);
   if (p->preview_id) {
      g_source_remove (p->preview_id);
      p->preview_id = 0;
   }
   pager_preview (p);
   if (message) gtk_label_set_text (GTK_LABEL (p->status_left), message);
   g_free (name);
}

static gboolean
not_in_archive (Pager *p)
{
   if (!gp_location_in_archive (p->loc)) return TRUE;
   show_error (p, _("Files in an archive cannot be changed. Use \"Extract\" to take them out."));
   return FALSE;
}


/* progress, from the thread */
typedef struct {
   FileJob *j;
   guint    done, total;
   gchar   *name;
} JobProgress;

static gboolean
job_progress_idle (gpointer data)
{
   JobProgress *pr = data;

   if (pr->j->bar && pr->total) {
      gtk_progress_bar_set_fraction (GTK_PROGRESS_BAR (pr->j->bar),
                                     MIN (1.0, (gdouble) pr->done / pr->total));
      if (pr->name) {
         gchar *t = g_strdup_printf ("%u / %u  %s", pr->done, pr->total, pr->name);
         gtk_label_set_text (GTK_LABEL (pr->j->label), t);
         g_free (t);
      }
   }
   g_free (pr->name);
   g_free (pr);
   return G_SOURCE_REMOVE;
}

static void
job_progress (guint done, guint total, const gchar *name, gpointer data)
{
   JobProgress *pr = g_new0 (JobProgress, 1);
   pr->j = data;
   pr->done = done;
   pr->total = total;
   pr->name = g_strdup (name);
   g_idle_add (job_progress_idle, pr);
}

static void
job_thread (GTask *task, gpointer source, gpointer data, GCancellable *cancellable)
{
   FileJob *j = data;

   j->failed = g_string_new (NULL);
   j->finished = gp_fileop_run (j->op, j->paths, j->dest, j->overwrite, job_progress, j,
                                cancellable, &j->done, &j->skipped, j->failed);
   g_task_return_boolean (task, TRUE);
}

static gboolean
job_free_idle (gpointer data)
{
   file_job_free (data);
   return G_SOURCE_REMOVE;
}

static void
job_done (GObject *source, GAsyncResult *res, gpointer data)
{
   FileJob *j = data;
   Pager *p = j->p;
   GString *msg = g_string_new (NULL);

   if (j->win) gtk_window_destroy (GTK_WINDOW (j->win));
   j->win = j->bar = j->label = NULL;

   if (j->op == GP_FILEOP_TRASH)
      g_string_printf (msg, _("Moved %u item(s) to the Trash"), j->paths->len);
   else if (j->op == GP_FILEOP_DELETE)
      g_string_printf (msg, _("Deleted %u item(s)"), j->paths->len);
   else {
      gchar *where = gp_display_fs_path (j->dest);
      g_string_printf (msg, _(op_done[j->op]), j->done, where);
      if (j->skipped)
         g_string_append_printf (msg, _(" (%u existing item(s) were kept)"), j->skipped);
      g_free (where);
   }
   if (!j->finished) g_string_append (msg, _(" — canceled on the way"));

   if (j->failed->len) {
      GtkAlertDialog *dlg = gtk_alert_dialog_new ("%s", _(op_failed[j->op]));
      gtk_alert_dialog_set_detail (dlg, j->failed->str);
      gtk_alert_dialog_show (dlg, GTK_WINDOW (p->win));
      g_object_unref (dlg);
   }
   if (j->dest && j->op <= GP_FILEOP_MOVE) {
      g_free (last_dest);
      last_dest = g_strdup (j->dest);
   }
   relist_with (p, NULL, msg->str);
   g_string_free (msg, TRUE);
   g_idle_add_full (G_PRIORITY_LOW, job_free_idle, j, NULL);
}

static void
job_start (FileJob *j)
{
   GtkWidget *vbox, *btn;
   GTask *task;
   gchar *title = g_strdup (_(op_progress[j->op]));

   if (j->win) gtk_window_destroy (GTK_WINDOW (j->win));
   j->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (j->win), title);
   g_free (title);
   gtk_window_set_transient_for (GTK_WINDOW (j->win), GTK_WINDOW (j->p->win));
   gtk_window_set_modal (GTK_WINDOW (j->win), TRUE);
   gtk_window_set_deletable (GTK_WINDOW (j->win), FALSE);
   gtk_window_set_default_size (GTK_WINDOW (j->win), 460, -1);
   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
   gtk_widget_set_margin_start (vbox, 16);
   gtk_widget_set_margin_end (vbox, 16);
   gtk_widget_set_margin_top (vbox, 16);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (j->win), vbox);
   j->label = gtk_label_new ("");
   gtk_label_set_xalign (GTK_LABEL (j->label), 0);
   gtk_label_set_ellipsize (GTK_LABEL (j->label), PANGO_ELLIPSIZE_MIDDLE);
   gtk_box_append (GTK_BOX (vbox), j->label);
   j->bar = gtk_progress_bar_new ();
   gtk_box_append (GTK_BOX (vbox), j->bar);
   btn = gtk_button_new_with_label (_("Cancel"));
   gtk_widget_set_halign (btn, GTK_ALIGN_END);
   j->cancellable = g_cancellable_new ();
   g_signal_connect_swapped (btn, "clicked", G_CALLBACK (g_cancellable_cancel), j->cancellable);
   gtk_box_append (GTK_BOX (vbox), btn);
   gtk_window_present (GTK_WINDOW (j->win));

   task = g_task_new (NULL, j->cancellable, job_done, j);
   g_task_set_task_data (task, j, NULL);
   g_task_run_in_thread (task, job_thread);
   g_object_unref (task);
}

static void
cb_job_existing (GObject *source, GAsyncResult *res, gpointer data)
{
   FileJob *j = data;
   gint button = gtk_alert_dialog_choose_finish (GTK_ALERT_DIALOG (source), res, NULL);

   if (button == 1 || button == 2) {
      j->overwrite = button == 2;
      job_start (j);
   }
}

static gchar *
job_entry_path (FileJob *j)
{
   const gchar *text = gtk_editable_get_text (GTK_EDITABLE (j->entry));
   gchar *path;

   if (!g_strcmp0 (text, j->shown)) return g_strdup (j->shown_raw);
   if (text[0] == '~' && (text[1] == '/' || !text[1]))
      path = g_build_filename (g_get_home_dir (), text + 1, NULL);
   else
      path = g_filename_from_utf8 (text, -1, NULL, NULL, NULL);
   if (path && !g_path_is_absolute (path)) {
      gchar *abs = g_build_filename (gp_location_fs_dir (j->p->loc), path, NULL);
      g_free (path);
      path = abs;
   }
   return path;
}

static void
cb_job_ok (GtkWidget *w, FileJob *j)
{
   gchar *why;
   guint existing;

   g_free (j->dest);
   j->dest = job_entry_path (j);
   if (!j->dest || !*j->dest) {
      gtk_widget_error_bell (j->entry);
      return;
   }
   if (!g_file_test (j->dest, G_FILE_TEST_IS_DIR)) {
      if (g_file_test (j->dest, G_FILE_TEST_EXISTS) || g_mkdir_with_parents (j->dest, 0755) != 0) {
         GtkAlertDialog *dlg = gtk_alert_dialog_new (_("Cannot create the destination directory"));
         gtk_alert_dialog_show (dlg, GTK_WINDOW (j->win));
         g_object_unref (dlg);
         return;
      }
   }
   why = gp_fileop_check (j->op, j->paths, j->dest);
   if (why) {
      GtkAlertDialog *dlg = gtk_alert_dialog_new ("%s", why);
      gtk_alert_dialog_show (dlg, GTK_WINDOW (j->win));
      g_object_unref (dlg);
      g_free (why);
      return;
   }
   existing = gp_fileop_existing (j->paths, j->dest);
   if (existing) {
      const gchar *buttons[] = { _("Cancel"), _("Keep existing files"), _("Overwrite"), NULL };
      GtkAlertDialog *dlg = gtk_alert_dialog_new (_("%u item(s) already exist in the destination"), existing);
      gtk_alert_dialog_set_detail (dlg, _("Directories are merged. Files with the same name in them are handled the same way."));
      gtk_alert_dialog_set_buttons (dlg, buttons);
      gtk_alert_dialog_set_cancel_button (dlg, 0);
      gtk_alert_dialog_set_default_button (dlg, 1);
      gtk_alert_dialog_choose (dlg, GTK_WINDOW (j->win), NULL, cb_job_existing, j);
      g_object_unref (dlg);
      return;
   }
   job_start (j);
}

static void
job_set_entry (FileJob *j, const gchar *raw)
{
   g_free (j->shown);
   g_free (j->shown_raw);
   j->shown_raw = g_strdup (raw);
   j->shown = gp_display_fs_path (raw);
   gtk_editable_set_text (GTK_EDITABLE (j->entry), j->shown);
}

static void
cb_job_folder_chosen (GObject *source, GAsyncResult *res, gpointer data)
{
   FileJob *j = data;
   GFile *dir = gtk_file_dialog_select_folder_finish (GTK_FILE_DIALOG (source), res, NULL);
   gchar *path;

   if (!dir) return;
   path = g_file_get_path (dir);
   if (path) job_set_entry (j, path);
   g_free (path);
   g_object_unref (dir);
}

static void
cb_job_browse (GtkButton *b, FileJob *j)
{
   GtkFileDialog *dlg = gtk_file_dialog_new ();
   gchar *start = job_entry_path (j);
   GFile *folder;

   while (start && !g_file_test (start, G_FILE_TEST_IS_DIR) && strcmp (start, "/")) {
      gchar *up = g_path_get_dirname (start);
      g_free (start);
      start = up;
   }
   folder = g_file_new_for_path (start ? start : gp_location_fs_dir (j->p->loc));
   gtk_file_dialog_set_title (dlg, _("Destination"));
   gtk_file_dialog_set_initial_folder (dlg, folder);
   gtk_file_dialog_select_folder (dlg, GTK_WINDOW (j->win), NULL, cb_job_folder_chosen, j);
   g_object_unref (folder);
   g_object_unref (dlg);
   g_free (start);
}

static gboolean
cb_job_close (GtkWindow *win, FileJob *j)
{
   if (!j->cancellable) file_job_free (j);   /* closed before it started */
   return FALSE;
}

static FileJob *
file_job_new (Pager *p, GpFileOp op, gboolean from_menu)
{
   GPtrArray *items;
   FileJob *j;

   if (!not_in_archive (p)) return NULL;
   items = op_items (p, from_menu);
   if (!items->len) {
      g_ptr_array_unref (items);
      gtk_widget_error_bell (p->list);
      return NULL;
   }
   j = g_new0 (FileJob, 1);
   j->p = p;
   j->op = op;
   j->paths = item_paths (p, items);
   g_ptr_array_unref (items);
   return j;
}

/* copy, move: where to */
static void
pager_copy_move (Pager *p, GpFileOp op, gboolean from_menu)
{
   FileJob *j = file_job_new (p, op, from_menu);
   GtkWidget *vbox, *hbox, *label, *btn;
   gchar *text;

   if (!j) return;
   j->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (j->win), _(op_verbs[op]));
   gtk_window_set_transient_for (GTK_WINDOW (j->win), GTK_WINDOW (p->win));
   gtk_window_set_modal (GTK_WINDOW (j->win), TRUE);
   gtk_window_set_default_size (GTK_WINDOW (j->win), 560, -1);
   g_signal_connect (j->win, "close-request", G_CALLBACK (cb_job_close), j);

   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
   gtk_widget_set_margin_start (vbox, 16);
   gtk_widget_set_margin_end (vbox, 16);
   gtk_widget_set_margin_top (vbox, 16);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (j->win), vbox);

   if (j->paths->len == 1) {
      gchar *base = g_path_get_basename (g_ptr_array_index (j->paths, 0));
      gchar *name = gp_name_to_utf8 (base, -1, GP_ENC_AUTO, FALSE, NULL);
      text = g_strdup_printf (_(op_ask_one[op]), name);
      g_free (name);
      g_free (base);
   } else {
      text = g_strdup_printf (_(op_ask_many[op]), j->paths->len);
   }
   label = gtk_label_new (text);
   g_free (text);
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_MIDDLE);
   gtk_box_append (GTK_BOX (vbox), label);

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   j->entry = gtk_entry_new ();
   gtk_widget_set_hexpand (j->entry, TRUE);
   g_signal_connect (j->entry, "activate", G_CALLBACK (cb_job_ok), j);
   gtk_box_append (GTK_BOX (hbox), j->entry);
   btn = gtk_button_new_with_label (_("Browse…"));
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_job_browse), j);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);
   job_set_entry (j, last_dest ? last_dest : gp_location_fs_dir (p->loc));

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   gtk_widget_set_halign (hbox, GTK_ALIGN_END);
   btn = gtk_button_new_with_label (_("Cancel"));
   g_signal_connect_swapped (btn, "clicked", G_CALLBACK (gtk_window_close), j->win);
   gtk_box_append (GTK_BOX (hbox), btn);
   btn = gtk_button_new_with_label (_(op_verbs[op]));
   gtk_widget_add_css_class (btn, "suggested-action");
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_job_ok), j);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);

   gtk_window_present (GTK_WINDOW (j->win));
   gtk_widget_grab_focus (j->entry);
}


/* to the trash, or for good: asked first */
static void
cb_delete_confirmed (GObject *source, GAsyncResult *res, gpointer data)
{
   FileJob *j = data;

   if (gtk_alert_dialog_choose_finish (GTK_ALERT_DIALOG (source), res, NULL) == 1)
      job_start (j);
   else
      file_job_free (j);
}

static void
pager_delete (Pager *p, gboolean for_good, gboolean from_menu)
{
   FileJob *j = file_job_new (p, for_good ? GP_FILEOP_DELETE : GP_FILEOP_TRASH, from_menu);
   const gchar *buttons[] = { _("Cancel"), for_good ? _("Delete") : _("Trash"), NULL };
   GtkAlertDialog *dlg;
   gchar *what;

   if (!j) return;
   if (j->paths->len == 1) {
      gchar *base = g_path_get_basename (g_ptr_array_index (j->paths, 0));
      what = gp_name_to_utf8 (base, -1, GP_ENC_AUTO, FALSE, NULL);
      g_free (base);
   } else {
      what = g_strdup_printf (_("%u item(s)"), j->paths->len);
   }
   dlg = for_good ? gtk_alert_dialog_new (_("Delete %s permanently?"), what)
                  : gtk_alert_dialog_new (_("Move %s to the Trash?"), what);
   g_free (what);
   gtk_alert_dialog_set_detail (dlg, for_good
      ? _("It does not go to the Trash and cannot be undone. Directories are deleted with their contents.")
      : _("It can be restored from the Trash."));
   gtk_alert_dialog_set_buttons (dlg, buttons);
   gtk_alert_dialog_set_cancel_button (dlg, 0);
   gtk_alert_dialog_set_default_button (dlg, for_good ? 0 : 1);
   gtk_alert_dialog_choose (dlg, GTK_WINDOW (p->win), NULL, cb_delete_confirmed, j);
   g_object_unref (dlg);
}


/* a name asked for: renaming, a new directory */
typedef struct {
   Pager     *p;
   GtkWidget *win, *entry;
   gchar     *old_raw;      /* renaming: the name as it is; NULL: a new directory */
} NameDialog;

static void
name_dialog_free (NameDialog *n)
{
   g_free (n->old_raw);
   g_free (n);
}

static void
cb_name_ok (GtkWidget *w, NameDialog *n)
{
   const gchar *text = gtk_editable_get_text (GTK_EDITABLE (n->entry));
   gchar *raw = g_filename_from_utf8 (text, -1, NULL, NULL, NULL);
   const gchar *dir = gp_location_fs_dir (n->p->loc);
   gchar *to, *msg = NULL;
   GtkAlertDialog *dlg = NULL;

   if (!raw || !*raw || strchr (raw, '/') || !strcmp (raw, ".") || !strcmp (raw, "..")) {
      dlg = gtk_alert_dialog_new (_("That name cannot be used"));
      gtk_alert_dialog_set_detail (dlg, _("An empty name or a name with / cannot be used."));
   } else {
      to = g_build_filename (dir, raw, NULL);
      if (n->old_raw && !strcmp (n->old_raw, raw)) {
         gtk_window_destroy (GTK_WINDOW (n->win));
         g_free (to);
         g_free (raw);
         return;
      }
      if (g_file_test (to, G_FILE_TEST_EXISTS) || g_file_test (to, G_FILE_TEST_IS_SYMLINK)) {
         dlg = gtk_alert_dialog_new (_("%s already exists"), text);
      } else if (n->old_raw) {
         gchar *from = g_build_filename (dir, n->old_raw, NULL);
         if (g_rename (from, to) != 0)
            dlg = gtk_alert_dialog_new (_("Cannot rename: %s"), g_strerror (errno));
         else
            msg = g_strdup_printf (_("Renamed to %s"), text);
         g_free (from);
      } else {
         if (g_mkdir (to, 0755) != 0)
            dlg = gtk_alert_dialog_new (_("Cannot create the directory: %s"), g_strerror (errno));
         else
            msg = g_strdup_printf (_("Created %s"), text);
      }
      g_free (to);
   }
   if (dlg) {
      gtk_alert_dialog_show (dlg, GTK_WINDOW (n->win));
      g_object_unref (dlg);
   } else {
      Pager *p = n->p;
      gchar *select = g_strdup (text);
      gtk_window_destroy (GTK_WINDOW (n->win));
      relist_with (p, select, msg);
      g_free (select);
   }
   g_free (msg);
   g_free (raw);
}

static void
name_dialog (Pager *p, const gchar *title, const gchar *prompt, const gchar *initial,
             const gchar *old_raw)
{
   NameDialog *n = g_new0 (NameDialog, 1);
   GtkWidget *vbox, *hbox, *label, *btn;

   n->p = p;
   n->old_raw = g_strdup (old_raw);
   n->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (n->win), title);
   gtk_window_set_transient_for (GTK_WINDOW (n->win), GTK_WINDOW (p->win));
   gtk_window_set_modal (GTK_WINDOW (n->win), TRUE);
   gtk_window_set_default_size (GTK_WINDOW (n->win), 480, -1);
   g_object_set_data_full (G_OBJECT (n->win), "name-dialog", n, (GDestroyNotify) name_dialog_free);

   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 10);
   gtk_widget_set_margin_start (vbox, 16);
   gtk_widget_set_margin_end (vbox, 16);
   gtk_widget_set_margin_top (vbox, 16);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (n->win), vbox);
   label = gtk_label_new (prompt);
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_label_set_wrap (GTK_LABEL (label), TRUE);
   gtk_box_append (GTK_BOX (vbox), label);
   n->entry = gtk_entry_new ();
   gtk_editable_set_text (GTK_EDITABLE (n->entry), initial);
   g_signal_connect (n->entry, "activate", G_CALLBACK (cb_name_ok), n);
   gtk_box_append (GTK_BOX (vbox), n->entry);

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   gtk_widget_set_halign (hbox, GTK_ALIGN_END);
   btn = gtk_button_new_with_label (_("Cancel"));
   g_signal_connect_swapped (btn, "clicked", G_CALLBACK (gtk_window_destroy), n->win);
   gtk_box_append (GTK_BOX (hbox), btn);
   btn = gtk_button_new_with_label ("OK");
   gtk_widget_add_css_class (btn, "suggested-action");
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_name_ok), n);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);

   gtk_window_present (GTK_WINDOW (n->win));
   gtk_widget_grab_focus (n->entry);
   /* the name without its extension, to be typed over */
   {
      const gchar *dot = old_raw ? strrchr (initial, '.') : NULL;
      gint end = dot && dot != initial ? (gint) g_utf8_pointer_to_offset (initial, dot) : -1;
      gtk_editable_select_region (GTK_EDITABLE (n->entry), 0, end);
   }
}

static void
pager_rename (Pager *p)
{
   GpItem *item = selected_item (p);
   gchar *prompt;

   if (!not_in_archive (p)) return;
   if (!item || item->kind == GP_ITEM_PARENT) {
      gtk_widget_error_bell (p->list);
      return;
   }
   prompt = item->name_bytes && item->name_enc != GP_ENC_AUTO
      ? g_strdup_printf (_("New name (now %s; after the change it is a UTF-8 name):"),
                         gp_encoding_label (item->name_enc))
      : g_strdup (_("New name:"));
   name_dialog (p, _("Rename"), prompt, item->name, item->raw);
   g_free (prompt);
}

static void
pager_mkdir (Pager *p)
{
   if (!not_in_archive (p)) return;
   name_dialog (p, _("New folder"), _("Name of the directory to create:"), _("New folder"), NULL);
}


/* the names of the items read in a guessed charset, to the UTF-8 shown */
static void
cb_to_utf8_confirmed (GObject *source, GAsyncResult *res, gpointer data)
{
   Pager *p = data;
   GPtrArray *items = g_object_steal_data (source, "items");
   GString *failed = g_string_new (NULL);
   guint i, n = 0;

   if (gtk_alert_dialog_choose_finish (GTK_ALERT_DIALOG (source), res, NULL) == 1) {
      const gchar *dir = gp_location_fs_dir (p->loc);
      for (i = 0; i < items->len; i++) {
         GpItem *item = g_ptr_array_index (items, i);
         gchar *from = g_build_filename (dir, item->raw, NULL);
         gchar *to = g_build_filename (dir, item->name, NULL);
         if (g_file_test (to, G_FILE_TEST_EXISTS))
            g_string_append_printf (failed, _("%s: that name already exists\n"), item->name);
         else if (g_rename (from, to) != 0)
            g_string_append_printf (failed, "%s: %s\n", item->name, g_strerror (errno));
         else
            n++;
         g_free (from);
         g_free (to);
      }
      if (failed->len) {
         GtkAlertDialog *dlg = gtk_alert_dialog_new (_("Some names could not be converted"));
         gtk_alert_dialog_set_detail (dlg, failed->str);
         gtk_alert_dialog_show (dlg, GTK_WINDOW (p->win));
         g_object_unref (dlg);
      }
      {
         gchar *msg = g_strdup_printf (_("Converted %u name(s) to UTF-8"), n);
         relist_with (p, NULL, msg);
         g_free (msg);
      }
   }
   g_string_free (failed, TRUE);
   g_ptr_array_unref (items);
}

static void
pager_to_utf8 (Pager *p, gboolean from_menu)
{
   GPtrArray *items, *names;
   GtkAlertDialog *dlg;
   GString *list = g_string_new (NULL);
   const gchar *buttons[] = { _("Cancel"), _("Convert"), NULL };
   guint i;

   if (!not_in_archive (p)) return;
   items = op_items (p, from_menu);
   names = g_ptr_array_new_with_free_func (g_object_unref);
   for (i = 0; i < items->len; i++) {
      GpItem *item = g_ptr_array_index (items, i);
      if (!item->name_bytes || item->name_enc == GP_ENC_AUTO) continue;
      g_ptr_array_add (names, g_object_ref (item));
      if (names->len <= 10)
         g_string_append_printf (list, "%s  (%s)\n", item->name, gp_encoding_label (item->name_enc));
   }
   g_ptr_array_unref (items);
   if (!names->len) {
      show_error (p, _("There are no names to convert to UTF-8 (names shown in italics can be converted)"));
      g_ptr_array_unref (names);
      g_string_free (list, TRUE);
      return;
   }
   if (names->len > 10) g_string_append_printf (list, _("and %u more\n"), names->len - 10);
   dlg = gtk_alert_dialog_new (_("Rename %u item(s) to the UTF-8 names shown?"), names->len);
   gtk_alert_dialog_set_detail (dlg, list->str);
   gtk_alert_dialog_set_buttons (dlg, buttons);
   gtk_alert_dialog_set_cancel_button (dlg, 0);
   g_object_set_data (G_OBJECT (dlg), "items", names);
   gtk_alert_dialog_choose (dlg, GTK_WINDOW (p->win), NULL, cb_to_utf8_confirmed, p);
   g_object_unref (dlg);
   g_string_free (list, TRUE);
}

/******************************************************************************
 *
 *   attributes: the time and the permissions (in the way of FD)
 *
 ******************************************************************************/
typedef struct {
   Pager      *p;
   GPtrArray  *paths;
   GtkWidget  *win;
   GtkWidget  *date_check;
   GtkWidget  *date_entry;
   GtkWidget  *calendar;
   GtkWidget  *spin[3];          /* hours, minutes, seconds */
   GtkWidget  *perm[9];          /* rwx of the owner, the group, the others */
   GtkWidget  *octal;
   guint       touched;          /* the bits changed by hand */
   gboolean    setting;
} AttrDialog;

static const guint perm_bits[9] = {
   S_IRUSR, S_IWUSR, S_IXUSR, S_IRGRP, S_IWGRP, S_IXGRP, S_IROTH, S_IWOTH, S_IXOTH,
};

static void
attr_free (AttrDialog *d)
{
   g_ptr_array_unref (d->paths);
   g_free (d);
}

static void
attr_update_octal (AttrDialog *d)
{
   gchar text[8];
   guint i;

   for (i = 0; i < 3; i++) {
      guint j, v = 0;
      gboolean mixed = FALSE;
      for (j = 0; j < 3; j++) {
         GtkCheckButton *b = GTK_CHECK_BUTTON (d->perm[i * 3 + j]);
         if (gtk_check_button_get_inconsistent (b)) mixed = TRUE;
         else if (gtk_check_button_get_active (b)) v |= 4 >> j;
      }
      text[i] = mixed ? '?' : '0' + v;
   }
   text[3] = '\0';
   gtk_label_set_text (GTK_LABEL (d->octal), text);
}

static void
cb_attr_perm_toggled (GtkCheckButton *b, AttrDialog *d)
{
   guint i;

   if (d->setting) return;
   for (i = 0; i < 9; i++) {
      if (d->perm[i] != GTK_WIDGET (b)) continue;
      d->touched |= perm_bits[i];
      d->setting = TRUE;
      gtk_check_button_set_inconsistent (b, FALSE);
      d->setting = FALSE;
   }
   attr_update_octal (d);
}

/* the date or the time changed by hand: to be set */
static void
cb_attr_date_changed (GtkWidget *w, AttrDialog *d)
{
   if (!d->setting) gtk_check_button_set_active (GTK_CHECK_BUTTON (d->date_check), TRUE);
}

static void
attr_set_time (AttrDialog *d, GDateTime *dt)
{
   gchar *date = g_date_time_format (dt, "%Y-%m-%d");

   gtk_editable_set_text (GTK_EDITABLE (d->date_entry), date);
   gtk_spin_button_set_value (GTK_SPIN_BUTTON (d->spin[0]), g_date_time_get_hour (dt));
   gtk_spin_button_set_value (GTK_SPIN_BUTTON (d->spin[1]), g_date_time_get_minute (dt));
   gtk_spin_button_set_value (GTK_SPIN_BUTTON (d->spin[2]), g_date_time_get_second (dt));
   g_free (date);
}

static void
cb_attr_now (GtkButton *b, AttrDialog *d)
{
   GDateTime *now = g_date_time_new_now_local ();
   attr_set_time (d, now);
   g_date_time_unref (now);
   gtk_check_button_set_active (GTK_CHECK_BUTTON (d->date_check), TRUE);
}

static void
cb_attr_day (GtkCalendar *cal, AttrDialog *d)
{
   GDateTime *dt = gtk_calendar_get_date (cal);
   gchar *date = g_date_time_format (dt, "%Y-%m-%d");

   gtk_editable_set_text (GTK_EDITABLE (d->date_entry), date);
   g_free (date);
   g_date_time_unref (dt);
}

/* the date of the entry (and the calendar to it, when it opens) */
static GDateTime *
attr_entry_time (AttrDialog *d)
{
   const gchar *text = gtk_editable_get_text (GTK_EDITABLE (d->date_entry));
   gint y, m, dd;

   if (sscanf (text, "%d-%d-%d", &y, &m, &dd) != 3 && sscanf (text, "%d/%d/%d", &y, &m, &dd) != 3)
      return NULL;
   return g_date_time_new_local (y, m, dd,
                                 gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (d->spin[0])),
                                 gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (d->spin[1])),
                                 gtk_spin_button_get_value_as_int (GTK_SPIN_BUTTON (d->spin[2])));
}

static void
cb_attr_calendar_show (GtkWidget *popover, AttrDialog *d)
{
   GDateTime *dt = attr_entry_time (d);
   if (dt) {
      gtk_calendar_select_day (GTK_CALENDAR (d->calendar), dt);
      g_date_time_unref (dt);
   }
}

static void
cb_attr_ok (GtkWidget *w, AttrDialog *d)
{
   gboolean set_time = gtk_check_button_get_active (GTK_CHECK_BUTTON (d->date_check));
   GDateTime *dt = set_time ? attr_entry_time (d) : NULL;
   GString *failed = g_string_new (NULL);
   guint new_bits = 0, i, n = 0;
   Pager *p = d->p;

   if (set_time && !dt) {
      GtkAlertDialog *dlg = gtk_alert_dialog_new (_("The date cannot be read"));
      gtk_alert_dialog_set_detail (dlg, _("Write it like 2026-12-19."));
      gtk_alert_dialog_show (dlg, GTK_WINDOW (d->win));
      g_object_unref (dlg);
      g_string_free (failed, TRUE);
      return;
   }
   for (i = 0; i < 9; i++)
      if (gtk_check_button_get_active (GTK_CHECK_BUTTON (d->perm[i]))) new_bits |= perm_bits[i];

   for (i = 0; i < d->paths->len; i++) {
      const gchar *path = g_ptr_array_index (d->paths, i);
      GStatBuf st;
      gboolean ok = TRUE;
      gchar *base = g_path_get_basename (path);
      gchar *name = gp_name_to_utf8 (base, -1, GP_ENC_AUTO, FALSE, NULL);

      if (g_lstat (path, &st) != 0) {
         g_string_append_printf (failed, "%s: %s\n", name, g_strerror (errno));
         ok = FALSE;
      }
      if (ok && d->touched && !S_ISLNK (st.st_mode)) {
         mode_t mode = (st.st_mode & 07777 & ~d->touched) | (new_bits & d->touched);
         if (g_chmod (path, mode) != 0) {
            g_string_append_printf (failed, "%s: %s\n", name, g_strerror (errno));
            ok = FALSE;
         }
      }
      if (ok && dt) {
         /* the time of change; the time of access stays */
         struct timespec ts[2];
         ts[0].tv_sec = 0;
         ts[0].tv_nsec = UTIME_OMIT;
         ts[1].tv_sec = g_date_time_to_unix (dt);
         ts[1].tv_nsec = 0;
         if (utimensat (AT_FDCWD, path, ts, AT_SYMLINK_NOFOLLOW) != 0) {
            g_string_append_printf (failed, "%s: %s\n", name, g_strerror (errno));
            ok = FALSE;
         }
      }
      if (ok) n++;
      g_free (name);
      g_free (base);
   }
   if (dt) g_date_time_unref (dt);

   gtk_window_destroy (GTK_WINDOW (d->win));
   if (failed->len) {
      GtkAlertDialog *dlg = gtk_alert_dialog_new (_("Some attributes could not be changed"));
      gtk_alert_dialog_set_detail (dlg, failed->str);
      gtk_alert_dialog_show (dlg, GTK_WINDOW (p->win));
      g_object_unref (dlg);
   }
   {
      gchar *msg = g_strdup_printf (_("Changed the attributes of %u item(s)"), n);
      relist_with (p, NULL, msg);
      g_free (msg);
   }
   g_string_free (failed, TRUE);
}

static void
pager_attributes (Pager *p, gboolean from_menu)
{
   static const gchar *who[] = { N_("Owner"), N_("Group"), N_("Others") };
   static const gchar *what[] = { N_("Read"), N_("Write"), N_("Execute") };
   AttrDialog *d;
   GPtrArray *items;
   GtkWidget *vbox, *grid, *hbox, *label, *btn, *popover;
   GStatBuf st;
   guint i, j, n_stat = 0, on[9] = { 0 };
   gint64 mtime = 0;
   gboolean same_time = TRUE;
   gchar *text;

   if (!not_in_archive (p)) return;
   items = op_items (p, from_menu);
   if (!items->len) {
      g_ptr_array_unref (items);
      gtk_widget_error_bell (p->list);
      return;
   }
   d = g_new0 (AttrDialog, 1);
   d->p = p;
   d->paths = item_paths (p, items);
   g_ptr_array_unref (items);

   /* what they are now */
   for (i = 0; i < d->paths->len; i++) {
      if (g_lstat (g_ptr_array_index (d->paths, i), &st) != 0) continue;
      if (n_stat == 0) mtime = st.st_mtime;
      else if (st.st_mtime != mtime) same_time = FALSE;
      if (!S_ISLNK (st.st_mode)) {
         for (j = 0; j < 9; j++) if (st.st_mode & perm_bits[j]) on[j]++;
         n_stat++;
      }
   }

   d->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (d->win), _("Change attributes"));
   gtk_window_set_transient_for (GTK_WINDOW (d->win), GTK_WINDOW (p->win));
   gtk_window_set_modal (GTK_WINDOW (d->win), TRUE);
   gtk_window_set_resizable (GTK_WINDOW (d->win), FALSE);
   g_object_set_data_full (G_OBJECT (d->win), "attr-dialog", d, (GDestroyNotify) attr_free);

   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
   gtk_widget_set_margin_start (vbox, 16);
   gtk_widget_set_margin_end (vbox, 16);
   gtk_widget_set_margin_top (vbox, 16);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (d->win), vbox);

   if (d->paths->len == 1) {
      gchar *base = g_path_get_basename (g_ptr_array_index (d->paths, 0));
      gchar *name = gp_name_to_utf8 (base, -1, GP_ENC_AUTO, FALSE, NULL);
      text = g_strdup_printf (_("Attributes of %s"), name);
      g_free (name);
      g_free (base);
   } else {
      text = g_strdup_printf (_("Attributes of %u item(s) (only the items you change are applied to all)"), d->paths->len);
   }
   label = gtk_label_new (NULL);
   {
      gchar *markup = g_markup_printf_escaped ("<b>%s</b>", text);
      gtk_label_set_markup (GTK_LABEL (label), markup);
      g_free (markup);
   }
   g_free (text);
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_MIDDLE);
   gtk_label_set_max_width_chars (GTK_LABEL (label), 50);
   gtk_box_append (GTK_BOX (vbox), label);

   /* the time */
   d->date_check = gtk_check_button_new_with_label (_("Change the modification time"));
   gtk_box_append (GTK_BOX (vbox), d->date_check);
   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   gtk_widget_set_margin_start (hbox, 24);
   d->date_entry = gtk_entry_new ();
   gtk_editable_set_width_chars (GTK_EDITABLE (d->date_entry), 11);
   gtk_box_append (GTK_BOX (hbox), d->date_entry);
   btn = gtk_menu_button_new ();
   gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (btn), "x-office-calendar-symbolic");
   gtk_widget_set_tooltip_text (btn, _("Choose from a calendar"));
   popover = gtk_popover_new ();
   d->calendar = gtk_calendar_new ();
   gtk_popover_set_child (GTK_POPOVER (popover), d->calendar);
   gtk_menu_button_set_popover (GTK_MENU_BUTTON (btn), popover);
   g_signal_connect (popover, "show", G_CALLBACK (cb_attr_calendar_show), d);
   g_signal_connect (d->calendar, "day-selected", G_CALLBACK (cb_attr_day), d);
   gtk_box_append (GTK_BOX (hbox), btn);
   for (i = 0; i < 3; i++) {
      d->spin[i] = gtk_spin_button_new_with_range (0, i ? 59 : 23, 1);
      gtk_spin_button_set_wrap (GTK_SPIN_BUTTON (d->spin[i]), TRUE);
      gtk_orientable_set_orientation (GTK_ORIENTABLE (d->spin[i]), GTK_ORIENTATION_HORIZONTAL);
      if (i) gtk_box_append (GTK_BOX (hbox), gtk_label_new (":"));
      gtk_box_append (GTK_BOX (hbox), d->spin[i]);
   }
   btn = gtk_button_new_with_label (_("Now"));
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_attr_now), d);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);
   {
      GDateTime *dt = g_date_time_new_from_unix_local (mtime ? mtime : g_get_real_time () / G_USEC_PER_SEC);
      gchar *now = g_date_time_format (dt, "%Y-%m-%d %H:%M:%S");
      d->setting = TRUE;
      attr_set_time (d, dt);
      d->setting = FALSE;
      text = same_time ? g_strdup_printf (_("Now: %s"), now)
                       : g_strdup_printf (_("They differ among the files (the above is from the first, %s)"), now);
      label = gtk_label_new (text);
      gtk_label_set_xalign (GTK_LABEL (label), 0);
      gtk_widget_set_margin_start (label, 24);
      gtk_widget_add_css_class (label, "dim-label");
      gtk_box_append (GTK_BOX (vbox), label);
      g_free (text);
      g_free (now);
      g_date_time_unref (dt);
   }
   g_signal_connect (d->date_entry, "changed", G_CALLBACK (cb_attr_date_changed), d);
   for (i = 0; i < 3; i++)
      g_signal_connect (d->spin[i], "value-changed", G_CALLBACK (cb_attr_date_changed), d);

   /* the permissions */
   label = gtk_label_new (_("Permissions"));
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_widget_set_margin_top (label, 6);
   gtk_box_append (GTK_BOX (vbox), label);
   grid = gtk_grid_new ();
   gtk_widget_set_margin_start (grid, 24);
   gtk_grid_set_column_spacing (GTK_GRID (grid), 18);
   gtk_grid_set_row_spacing (GTK_GRID (grid), 4);
   for (j = 0; j < 3; j++) {
      label = gtk_label_new (_(what[j]));
      gtk_widget_add_css_class (label, "dim-label");
      gtk_grid_attach (GTK_GRID (grid), label, j + 1, 0, 1, 1);
   }
   d->setting = TRUE;
   for (i = 0; i < 3; i++) {
      label = gtk_label_new (_(who[i]));
      gtk_label_set_xalign (GTK_LABEL (label), 0);
      gtk_grid_attach (GTK_GRID (grid), label, 0, i + 1, 1, 1);
      for (j = 0; j < 3; j++) {
         guint k = i * 3 + j;
         GtkWidget *b = gtk_check_button_new ();
         gtk_widget_set_halign (b, GTK_ALIGN_CENTER);
         gtk_check_button_set_active (GTK_CHECK_BUTTON (b), n_stat && on[k] == n_stat);
         gtk_check_button_set_inconsistent (GTK_CHECK_BUTTON (b), on[k] && on[k] < n_stat);
         g_signal_connect (b, "toggled", G_CALLBACK (cb_attr_perm_toggled), d);
         gtk_grid_attach (GTK_GRID (grid), b, j + 1, i + 1, 1, 1);
         d->perm[k] = b;
      }
   }
   d->setting = FALSE;
   d->octal = gtk_label_new ("");
   gtk_widget_add_css_class (d->octal, "numeric");
   gtk_widget_set_margin_start (d->octal, 12);
   gtk_grid_attach (GTK_GRID (grid), d->octal, 4, 1, 1, 3);
   attr_update_octal (d);
   gtk_box_append (GTK_BOX (vbox), grid);
   if (n_stat < d->paths->len) {
      label = gtk_label_new (_("(the permissions of symbolic links are not changed)"));
      gtk_label_set_xalign (GTK_LABEL (label), 0);
      gtk_widget_set_margin_start (label, 24);
      gtk_widget_add_css_class (label, "dim-label");
      gtk_box_append (GTK_BOX (vbox), label);
   }

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   gtk_widget_set_halign (hbox, GTK_ALIGN_END);
   gtk_widget_set_margin_top (hbox, 6);
   btn = gtk_button_new_with_label (_("Cancel"));
   g_signal_connect_swapped (btn, "clicked", G_CALLBACK (gtk_window_destroy), d->win);
   gtk_box_append (GTK_BOX (hbox), btn);
   btn = gtk_button_new_with_label (_("Change"));
   gtk_widget_add_css_class (btn, "suggested-action");
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_attr_ok), d);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);

   gtk_window_present (GTK_WINDOW (d->win));
}


/* "copy", "move", ... ("copy:menu": from the menu of the list) */
static void
act_file_op (GSimpleAction *a, GVariant *v, gpointer data)
{
   Pager *p = data;
   const gchar *what = g_variant_get_string (v, NULL);
   gboolean menu = g_str_has_suffix (what, ":menu");

   if (g_str_has_prefix (what, "copy")) pager_copy_move (p, GP_FILEOP_COPY, menu);
   else if (g_str_has_prefix (what, "move")) pager_copy_move (p, GP_FILEOP_MOVE, menu);
   else if (g_str_has_prefix (what, "trash")) pager_delete (p, FALSE, menu);
   else if (g_str_has_prefix (what, "delete")) pager_delete (p, TRUE, menu);
   else if (g_str_has_prefix (what, "rename")) pager_rename (p);
   else if (g_str_has_prefix (what, "mkdir")) pager_mkdir (p);
   else if (g_str_has_prefix (what, "utf8")) pager_to_utf8 (p, menu);
   else if (g_str_has_prefix (what, "attr")) pager_attributes (p, menu);
}


/******************************************************************************
 *
 *   searching the list (of names)
 *
 ******************************************************************************/
/* a name for comparing: full and half width alike (NFKC), case folded */
static gchar *
name_key (const gchar *name)
{
   gchar *norm = g_utf8_normalize (name, -1, G_NORMALIZE_ALL);
   gchar *key = g_utf8_casefold (norm ? norm : name, -1);
   g_free (norm);
   return key;
}

typedef struct {
   gchar        *needle;     /* a part of a name */
   GPatternSpec *pattern;    /* or a pattern of the whole of it (* ?) */
} NameMatch;

static gboolean
name_match_init (NameMatch *m, const gchar *text)
{
   m->needle = NULL;
   m->pattern = NULL;
   if (!text || !*text) return FALSE;
   m->needle = name_key (text);
   if (strpbrk (text, "*?")) m->pattern = g_pattern_spec_new (m->needle);
   return TRUE;
}

static void
name_match_clear (NameMatch *m)
{
   g_free (m->needle);
   if (m->pattern) g_pattern_spec_free (m->pattern);
}

static gboolean
name_matches (NameMatch *m, GpItem *item)
{
   gchar *key;
   gboolean yes;

   if (item->kind == GP_ITEM_PARENT) return FALSE;
   key = name_key (item->name);
   yes = m->pattern ? g_pattern_spec_match_string (m->pattern, key)
                    : strstr (key, m->needle) != NULL;
   g_free (key);
   return yes;
}

/* the next (dir 1) or previous (-1) name that matches, from the cursor
   (from_here: the cursor's own counts) */
static void
list_search (Pager *p, gint dir, gboolean from_here)
{
   const gchar *text = gtk_editable_get_text (GTK_EDITABLE (p->list_search_entry));
   guint n = g_list_model_get_n_items (G_LIST_MODEL (p->store)), i, count = 0;
   guint pos = gtk_single_selection_get_selected (p->sel);
   gint found = -1;
   NameMatch m;

   p->list_search_last = TRUE;
   if (!name_match_init (&m, text)) {
      gtk_label_set_text (GTK_LABEL (p->list_search_count), "");
      return;
   }
   if (pos == GTK_INVALID_LIST_POSITION) pos = 0;

   for (i = 0; i < n; i++) {
      GpItem *item = g_list_model_get_item (G_LIST_MODEL (p->store), i);
      if (name_matches (&m, item)) count++;
      g_object_unref (item);
   }
   for (i = 0; n && i < n && found < 0; i++) {
      /* round the list from the cursor */
      gint at = (gint) pos + dir * (gint) (from_here ? i : i + 1);
      GpItem *item;
      at = ((at % (gint) n) + (gint) n) % (gint) n;
      item = g_list_model_get_item (G_LIST_MODEL (p->store), at);
      if (name_matches (&m, item)) found = at;
      g_object_unref (item);
   }
   name_match_clear (&m);

   if (found >= 0) {
      gchar *c = g_strdup_printf (_("%u found"), count);
      gtk_label_set_text (GTK_LABEL (p->list_search_count), c);
      g_free (c);
      gtk_widget_remove_css_class (p->list_search_entry, "error");
      if ((guint) found != pos) select_position (p, found);
   } else {
      gtk_label_set_text (GTK_LABEL (p->list_search_count), _("none"));
      gtk_widget_add_css_class (p->list_search_entry, "error");
      gtk_widget_error_bell (p->list_search_entry);
   }
}

/* marks on all the names that match */
static void
list_search_mark (Pager *p)
{
   const gchar *text = gtk_editable_get_text (GTK_EDITABLE (p->list_search_entry));
   guint n = g_list_model_get_n_items (G_LIST_MODEL (p->store)), i, count = 0;
   NameMatch m;

   if (!name_match_init (&m, text)) return;
   for (i = 0; i < n; i++) {
      GpItem *item = g_list_model_get_item (G_LIST_MODEL (p->store), i);
      if (name_matches (&m, item)) {
         gp_item_set_marked (item, TRUE);
         count++;
      }
      g_object_unref (item);
   }
   name_match_clear (&m);
   update_status_left (p, selected_item (p));
   {
      gchar *msg = g_strdup_printf (_("Marked %u item(s)"), count);
      gtk_label_set_text (GTK_LABEL (p->status_left), msg);
      g_free (msg);
   }
}

static void
list_search_open (Pager *p)
{
   gtk_search_bar_set_search_mode (GTK_SEARCH_BAR (p->list_search_bar), TRUE);
   gtk_widget_grab_focus (p->list_search_entry);
   gtk_editable_select_region (GTK_EDITABLE (p->list_search_entry), 0, -1);
   p->list_search_last = TRUE;
}

static void cb_list_search_changed (GtkSearchEntry *e, Pager *p) { list_search (p, 1, TRUE); }
static void cb_list_search_next    (GtkWidget *w, Pager *p) { list_search (p, 1, FALSE); }
static void cb_list_search_prev    (GtkWidget *w, Pager *p) { list_search (p, -1, FALSE); }
static void cb_list_search_mark    (GtkWidget *w, Pager *p) { list_search_mark (p); }

static void
cb_list_search_stop (GtkSearchEntry *e, Pager *p)
{
   gtk_search_bar_set_search_mode (GTK_SEARCH_BAR (p->list_search_bar), FALSE);
   gtk_widget_grab_focus (p->list);
}

/* In the entry the keys are not taken before the input method: this is
   the bubble phase (what the input method used is not seen here), and
   Enter is the "activate" signal.  Only the state of Shift is noted early. */
static gboolean
cb_list_search_shift (GtkEventControllerKey *c, guint keyval, guint keycode,
                      GdkModifierType state, Pager *p)
{
   p->list_search_shift = (state & GDK_SHIFT_MASK) != 0;
   return FALSE;
}

/* in the entry: ↓ ↑ to the next, previous */
static gboolean
cb_list_search_key (GtkEventControllerKey *c, guint keyval, guint keycode,
                    GdkModifierType state, Pager *p)
{
   switch (keyval) {
   case GDK_KEY_Down:
      list_search (p, 1, FALSE);
      return TRUE;
   case GDK_KEY_Up:
      list_search (p, -1, FALSE);
      return TRUE;
   default:
      return FALSE;
   }
}

/* Enter (the input method has not used it): the cursor is on the name, to
   the list to go on from there.  Shift+Enter: the previous match */
static void
cb_list_search_activate (GtkSearchEntry *e, Pager *p)
{
   if (p->list_search_shift) {
      list_search (p, -1, FALSE);
      return;
   }
   gtk_widget_grab_focus (p->list);
}

static GtkWidget *
list_search_bar_new (Pager *p)
{
   GtkWidget *bar = gtk_search_bar_new (), *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   GtkWidget *linked = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0), *b;
   GtkEventController *key;
   static const struct { const gchar *icon, *tip; GCallback cb; } arrows[] = {
      { "go-up-symbolic",   N_("Previous match (↑)"), G_CALLBACK (cb_list_search_prev) },
      { "go-down-symbolic", N_("Next match (↓)"), G_CALLBACK (cb_list_search_next) },
   };
   guint i;

   p->list_search_bar = bar;
   p->list_search_entry = gtk_search_entry_new ();
   gtk_widget_set_hexpand (p->list_search_entry, TRUE);
   gtk_widget_set_tooltip_text (p->list_search_entry,
      _("A part of a name (case and full-width / half-width are not distinguished). * ? make a pattern for the whole name (e.g. *.txt)\n↓ ↑: next / previous match  Enter: to the list  Esc: close"));
   g_signal_connect (p->list_search_entry, "search-changed", G_CALLBACK (cb_list_search_changed), p);
   g_signal_connect (p->list_search_entry, "next-match", G_CALLBACK (cb_list_search_next), p);
   g_signal_connect (p->list_search_entry, "previous-match", G_CALLBACK (cb_list_search_prev), p);
   g_signal_connect (p->list_search_entry, "stop-search", G_CALLBACK (cb_list_search_stop), p);
   g_signal_connect (p->list_search_entry, "activate", G_CALLBACK (cb_list_search_activate), p);
   key = gtk_event_controller_key_new ();
   gtk_event_controller_set_propagation_phase (key, GTK_PHASE_CAPTURE);
   g_signal_connect (key, "key-pressed", G_CALLBACK (cb_list_search_shift), p);
   gtk_widget_add_controller (p->list_search_entry, key);
   key = gtk_event_controller_key_new ();
   g_signal_connect (key, "key-pressed", G_CALLBACK (cb_list_search_key), p);
   gtk_widget_add_controller (p->list_search_entry, key);

   gtk_widget_add_css_class (linked, "linked");
   gtk_box_append (GTK_BOX (linked), p->list_search_entry);
   for (i = 0; i < G_N_ELEMENTS (arrows); i++) {
      b = gtk_button_new_from_icon_name (arrows[i].icon);
      gtk_widget_set_tooltip_text (b, _(arrows[i].tip));
      gtk_widget_set_focusable (b, FALSE);
      g_signal_connect (b, "clicked", arrows[i].cb, p);
      gtk_box_append (GTK_BOX (linked), b);
   }
   gtk_box_append (GTK_BOX (box), linked);

   p->list_search_count = gtk_label_new ("");
   gtk_widget_add_css_class (p->list_search_count, "dim-label");
   gtk_label_set_width_chars (GTK_LABEL (p->list_search_count), 5);
   gtk_box_append (GTK_BOX (box), p->list_search_count);

   b = gtk_button_new_with_label (_("Mark all"));
   gtk_widget_set_tooltip_text (b, _("Mark all matches (to copy, extract and so on)"));
   gtk_widget_set_focusable (b, FALSE);
   g_signal_connect (b, "clicked", G_CALLBACK (cb_list_search_mark), p);
   gtk_box_append (GTK_BOX (box), b);

   gtk_search_bar_set_child (GTK_SEARCH_BAR (bar), box);
   gtk_search_bar_connect_entry (GTK_SEARCH_BAR (bar), GTK_EDITABLE (p->list_search_entry));
   gtk_search_bar_set_show_close_button (GTK_SEARCH_BAR (bar), TRUE);
   return bar;
}


/******************************************************************************
 *
 *   the keys: a key event to a command
 *
 ******************************************************************************/
/* rows of the list in a page */
static guint
list_page_rows (Pager *p)
{
   GtkWidget *scroll = gtk_widget_get_ancestor (p->list, GTK_TYPE_SCROLLED_WINDOW);
   GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scroll));
   guint n = g_list_model_get_n_items (G_LIST_MODEL (p->store));
   gdouble upper = gtk_adjustment_get_upper (adj), page = gtk_adjustment_get_page_size (adj);

   if (!n || upper <= 0) return 10;
   return MAX (1, (guint) (page / (upper / n)) - 1);
}

static void
list_move (Pager *p, gint delta)
{
   guint pos = gtk_single_selection_get_selected (p->sel);
   guint n = g_list_model_get_n_items (G_LIST_MODEL (p->store));
   gint to;

   if (!n) return;
   if (pos == GTK_INVALID_LIST_POSITION) pos = 0;
   to = CLAMP ((gint) pos + delta, 0, (gint) n - 1);
   if ((guint) to == pos) {
      gtk_widget_error_bell (p->list);
      return;
   }
   select_position (p, to);
}

/* the text by lines, pages (scale 1), half pages; horizontally by chars */
static gint
text_line_height (Pager *p)
{
   PangoFontMetrics *m = pango_context_get_metrics (gtk_widget_get_pango_context (p->text),
                                                    NULL, NULL);
   gint fh = pango_font_metrics_get_height (m) / PANGO_SCALE, y, h = 0;
   GtkTextIter iter;

   pango_font_metrics_unref (m);
   /* the height a line takes in the view (the font's, if the first line
      is wrapped into more) */
   gtk_text_buffer_get_start_iter (p->buf, &iter);
   gtk_text_view_get_line_yrange (GTK_TEXT_VIEW (p->text), &iter, &y, &h);
   if (fh <= 0) fh = 16;
   return h > 0 && h < fh * 3 / 2 ? h : fh;
}

static void
text_scroll (Pager *p, gdouble lines, gdouble pages)
{
   GtkAdjustment *adj = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (p->text));
   gdouble v = gtk_adjustment_get_value (adj);

   v += lines * text_line_height (p) + pages * gtk_adjustment_get_page_size (adj) * 0.9;
   gtk_adjustment_set_value (adj, v);
}

static void
text_scroll_to (Pager *p, gboolean end)
{
   GtkAdjustment *adj = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (p->text));
   gtk_adjustment_set_value (adj, end ? gtk_adjustment_get_upper (adj) : 0);
}

static void
text_scroll_h (Pager *p, gint dir)
{
   GtkAdjustment *adj = gtk_scrollable_get_hadjustment (GTK_SCROLLABLE (p->text));
   PangoFontMetrics *m = pango_context_get_metrics (gtk_widget_get_pango_context (p->text),
                                                    NULL, NULL);
   gint w = pango_font_metrics_get_approximate_char_width (m) / PANGO_SCALE;

   pango_font_metrics_unref (m);
   gtk_adjustment_set_value (adj, gtk_adjustment_get_value (adj) + dir * 8 * MAX (w, 4));
}

static void
activate_win (Pager *p, const gchar *action)
{
   g_action_group_activate_action (G_ACTION_GROUP (p->win), action, NULL);
}

static gboolean within (GtkWidget *w, GtkWidget *ancestor);

static void
run_command (Pager *p, GpCommand cmd)
{
   switch (cmd) {
   case GP_CMD_LIST_UP:             list_move (p, -1); break;
   case GP_CMD_LIST_DOWN:           list_move (p, 1); break;
   case GP_CMD_LIST_PAGE_UP:        list_move (p, -(gint) list_page_rows (p)); break;
   case GP_CMD_LIST_PAGE_DOWN:      list_move (p, list_page_rows (p)); break;
   case GP_CMD_LIST_TOP:            list_move (p, G_MININT / 2); break;
   case GP_CMD_LIST_BOTTOM:         list_move (p, G_MAXINT / 2); break;
   case GP_CMD_LIST_OPEN:           pager_activate (p, selected_item (p)); break;
   case GP_CMD_LIST_OPEN_PLAIN:     pager_activate_full (p, selected_item (p), FALSE); break;
   case GP_CMD_LIST_MARK:           toggle_mark (p); break;
   case GP_CMD_LIST_MARK_ALL:       toggle_mark_all (p); break;
   case GP_CMD_LIST_EXTRACT:        pager_extract (p); break;
   case GP_CMD_LIST_MENU:           context_menu_key (p); break;
   case GP_CMD_LIST_COPY:           pager_copy_move (p, GP_FILEOP_COPY, FALSE); break;
   case GP_CMD_LIST_MOVE:           pager_copy_move (p, GP_FILEOP_MOVE, FALSE); break;
   case GP_CMD_LIST_RENAME:         pager_rename (p); break;
   case GP_CMD_LIST_TRASH:          pager_delete (p, FALSE, FALSE); break;
   case GP_CMD_LIST_DELETE:         pager_delete (p, TRUE, FALSE); break;
   case GP_CMD_LIST_MKDIR:          pager_mkdir (p); break;
   case GP_CMD_LIST_TO_UTF8:        pager_to_utf8 (p, FALSE); break;
   case GP_CMD_LIST_ATTR:           pager_attributes (p, FALSE); break;
   case GP_CMD_LIST_PARENT:
   case GP_CMD_PARENT:              pager_up (p); break;
   case GP_CMD_LIST_TEXT_PAGE_DOWN: text_scroll (p, 0, 1); break;
   case GP_CMD_LIST_TEXT_PAGE_UP:   text_scroll (p, 0, -1); break;
   case GP_CMD_LIST_FOCUS_TEXT:     gtk_widget_grab_focus (p->text); break;

   case GP_CMD_TEXT_LINE_UP:        text_scroll (p, -1, 0); break;
   case GP_CMD_TEXT_LINE_DOWN:      text_scroll (p, 1, 0); break;
   case GP_CMD_TEXT_PAGE_UP:        text_scroll (p, 0, -1); break;
   case GP_CMD_TEXT_PAGE_DOWN:      text_scroll (p, 0, 1); break;
   case GP_CMD_TEXT_HALF_UP:        text_scroll (p, 0, -0.5 / 0.9); break;
   case GP_CMD_TEXT_HALF_DOWN:      text_scroll (p, 0, 0.5 / 0.9); break;
   case GP_CMD_TEXT_TOP:            text_scroll_to (p, FALSE); break;
   case GP_CMD_TEXT_BOTTOM:         text_scroll_to (p, TRUE); break;
   case GP_CMD_TEXT_SCROLL_LEFT:    text_scroll_h (p, -1); break;
   case GP_CMD_TEXT_SCROLL_RIGHT:   text_scroll_h (p, 1); break;
   case GP_CMD_TEXT_NEXT_FILE:      move_file (p, 1); break;
   case GP_CMD_TEXT_PREV_FILE:      move_file (p, -1); break;
   case GP_CMD_TEXT_FOCUS_LIST:     gtk_widget_grab_focus (p->list); break;
   case GP_CMD_TEXT_SEARCH:         activate_win (p, "find"); break;
   case GP_CMD_FIND:
      /* the list's search where the list (or its search) is */
      if (within (gtk_root_get_focus (GTK_ROOT (p->win)), gtk_widget_get_parent (p->list_search_bar)))
         list_search_open (p);
      else
         activate_win (p, "find");
      break;
   case GP_CMD_LIST_SEARCH:         list_search_open (p); break;

   case GP_CMD_FIND_NEXT:
      if (p->list_search_last) list_search (p, 1, FALSE);
      else search (p, TRUE, FALSE);
      break;
   case GP_CMD_FIND_PREV:
      if (p->list_search_last) list_search (p, -1, FALSE);
      else search (p, FALSE, FALSE);
      break;
   case GP_CMD_OPEN:                activate_win (p, "open"); break;
   case GP_CMD_RELOAD:              activate_win (p, "reload"); break;
   case GP_CMD_HIDDEN:              activate_win (p, "hidden"); break;
   case GP_CMD_WRAP:                activate_win (p, "wrap"); break;
   case GP_CMD_HEX:                 activate_win (p, "hex"); break;
   case GP_CMD_ANSI:                activate_win (p, "ansi"); break;
   case GP_CMD_PC98:                activate_win (p, "pc98"); break;
   case GP_CMD_ENC_NEXT: {
      guint sel = gtk_drop_down_get_selected (GTK_DROP_DOWN (p->enc_dd));
      gtk_drop_down_set_selected (GTK_DROP_DOWN (p->enc_dd), (sel + 1) % GP_N_ENC);
      break;
   }
   case GP_CMD_ENC_AUTO:
      gtk_drop_down_set_selected (GTK_DROP_DOWN (p->enc_dd), GP_ENC_AUTO);
      break;
   case GP_CMD_EDIT:                pager_edit (p); break;
   case GP_CMD_LINE_NUMBERS:        activate_win (p, "line-numbers"); break;
   case GP_CMD_MARKDOWN:            activate_win (p, "markdown"); break;
   case GP_CMD_CSV:                 activate_win (p, "csv"); break;
   case GP_CMD_TAB_WIDTH:           cycle_tab_width (p); break;
   case GP_CMD_KEYS_HELP:           keys_dialog (p); break;
   case GP_CMD_QUIT:
      g_action_group_activate_action (G_ACTION_GROUP (gtk_window_get_application (GTK_WINDOW (p->win))),
                                      "quit", NULL);
      break;
   case GP_N_CMD:
      break;
   }
}

static gboolean
within (GtkWidget *w, GtkWidget *ancestor)
{
   return w && (w == ancestor || gtk_widget_is_ancestor (w, ancestor));
}

static gboolean
cb_window_key (GtkEventControllerKey *c, guint keyval, guint keycode,
               GdkModifierType state, Pager *p)
{
   GdkEvent *event = gtk_event_controller_get_current_event (GTK_EVENT_CONTROLLER (c));
   GdkModifierType consumed = event ? gdk_key_event_get_consumed_modifiers (event) : 0;
   GtkWidget *focus = gtk_root_get_focus (GTK_ROOT (p->win));
   gboolean in_entry = within (focus, p->search_bar) || GTK_IS_EDITABLE (focus);
   gchar *key = gp_key_from_event (keyval, state, consumed);
   gint cmd = -1;

   if (!key) return FALSE;
   if (within (focus, p->text))
      cmd = gp_keymap_lookup (keymap, GP_KEY_CTX_TEXT, key);
   else if (within (focus, p->list))
      cmd = gp_keymap_lookup (keymap, GP_KEY_CTX_LIST, key);
   /* in an entry, only keys with Ctrl or Alt (the others are typed) */
   if (cmd < 0 && (!in_entry || (state & (GDK_CONTROL_MASK | GDK_ALT_MASK))))
      cmd = gp_keymap_lookup (keymap, GP_KEY_CTX_ALL, key);
   g_free (key);

   if (cmd < 0) return FALSE;
   run_command (p, cmd);
   return TRUE;
}


/******************************************************************************
 *
 *   the keys: the dialog to see and set them (in the way of the key
 *   settings of Mozc: a row for each key, its place and its command)
 *
 ******************************************************************************/
#define GP_TYPE_KEY_ENTRY (gp_key_entry_get_type ())
G_DECLARE_FINAL_TYPE (GpKeyEntry, gp_key_entry, GP, KEY_ENTRY, GObject)

struct _GpKeyEntry {
   GObject       parent_instance;
   GpKeyContext  ctx;
   GpCommand     cmd;
   gchar        *key;            /* NULL: not set yet */
};

G_DEFINE_FINAL_TYPE (GpKeyEntry, gp_key_entry, G_TYPE_OBJECT)

static void
gp_key_entry_finalize (GObject *object)
{
   g_free (GP_KEY_ENTRY (object)->key);
   G_OBJECT_CLASS (gp_key_entry_parent_class)->finalize (object);
}

static void
gp_key_entry_class_init (GpKeyEntryClass *c)
{
   G_OBJECT_CLASS (c)->finalize = gp_key_entry_finalize;
   /* its place, key or command changed: the cells show it again */
   g_signal_new ("changed", G_TYPE_FROM_CLASS (c), G_SIGNAL_RUN_LAST, 0,
                 NULL, NULL, NULL, G_TYPE_NONE, 0);
}
static void gp_key_entry_init (GpKeyEntry *e) { }

static GpKeyEntry *
key_entry_new (GpCommand cmd, const gchar *key)
{
   GpKeyEntry *e = g_object_new (GP_TYPE_KEY_ENTRY, NULL);
   e->cmd = cmd;
   e->ctx = gp_command_context (cmd);
   e->key = g_strdup (key);
   return e;
}


typedef struct {
   Pager              *p;
   GtkWidget          *win;
   GListStore         *store;
   GtkSingleSelection *sel;
   GtkWidget          *view;
   GtkWidget          *status;
   GtkStringList      *ctx_model;
   GtkStringList      *cmd_model[GP_KEY_N_CTX];
   GpCommand          *cmds[GP_KEY_N_CTX];      /* the commands of each place */
   guint               n_cmds[GP_KEY_N_CTX];
} KeysDialog;

static void
keys_dialog_free (KeysDialog *d)
{
   guint i;

   g_object_unref (d->store);
   g_object_unref (d->ctx_model);
   for (i = 0; i < GP_KEY_N_CTX; i++) {
      g_object_unref (d->cmd_model[i]);
      g_free (d->cmds[i]);
   }
   g_free (d);
}

static void
keys_set_status (KeysDialog *d, const gchar *fmt, ...) G_GNUC_PRINTF (2, 3);
static void
keys_set_status (KeysDialog *d, const gchar *fmt, ...)
{
   va_list args;
   gchar *s;

   va_start (args, fmt);
   s = g_strdup_vprintf (fmt, args);
   va_end (args);
   gtk_label_set_text (GTK_LABEL (d->status), s);
   g_free (s);
}

/* the rows from a keymap: by place, command, key */
static void
keys_fill (KeysDialog *d, GpKeymap *km)
{
   GpKeyContext ctx;
   guint i;

   g_list_store_remove_all (d->store);
   for (ctx = 0; ctx < GP_KEY_N_CTX; ctx++) {
      for (i = 0; i < d->n_cmds[ctx]; i++) {
         const gchar **k;
         for (k = gp_keymap_get_keys (km, d->cmds[ctx][i]); *k; k++) {
            GpKeyEntry *e = key_entry_new (d->cmds[ctx][i], *k);
            g_list_store_append (d->store, e);
            g_object_unref (e);
         }
      }
   }
}

/* two rows that would clash: their description, else NULL */
static gchar *
keys_find_clash (KeysDialog *d, GpKeyEntry *only, guint *pos_a, guint *pos_b)
{
   guint n = g_list_model_get_n_items (G_LIST_MODEL (d->store)), a, b;
   gchar *msg = NULL;

   for (a = 0; a < n && !msg; a++) {
      GpKeyEntry *x = g_list_model_get_item (G_LIST_MODEL (d->store), a);
      for (b = a + 1; b < n && !msg && x->key; b++) {
         GpKeyEntry *y = g_list_model_get_item (G_LIST_MODEL (d->store), b);
         if ((!only || only == x || only == y) && y->key && !strcmp (x->key, y->key)
             && (x->ctx == y->ctx || x->ctx == GP_KEY_CTX_ALL || y->ctx == GP_KEY_CTX_ALL)
             && !(x->cmd == y->cmd))
         {
            gchar *label = gp_key_label (x->key);
            msg = g_strdup_printf (_("%s is used by both \"%s: %s\" and \"%s: %s\"."),
                                   label,
                                   gp_context_label (x->ctx), gp_command_label (x->cmd),
                                   gp_context_label (y->ctx), gp_command_label (y->cmd));
            g_free (label);
            if (pos_a) *pos_a = a;
            if (pos_b) *pos_b = b;
         }
         g_object_unref (y);
      }
      g_object_unref (x);
   }
   return msg;
}

/* its place, key or command changed */
static void
row_changed (KeysDialog *d, GpKeyEntry *e)
{
   gchar *clash;

   g_signal_emit_by_name (e, "changed");
   clash = keys_find_clash (d, e, NULL, NULL);
   if (clash) keys_set_status (d, "%s", clash);
   else gtk_label_set_text (GTK_LABEL (d->status), "");
   g_free (clash);
}


/* the dialog to press a key in */
typedef struct {
   KeysDialog *d;
   GpKeyEntry *e;
   GtkWidget  *win;
   GtkWidget  *label;
   GtkWidget  *ok;
   gchar      *key;
} KeyInput;

static void
key_input_free (KeyInput *k)
{
   g_object_unref (k->e);
   g_free (k->key);
   g_free (k);
}

static gboolean
cb_key_input_key (GtkEventControllerKey *c, guint keyval, guint keycode,
                  GdkModifierType state, KeyInput *k)
{
   GdkEvent *event = gtk_event_controller_get_current_event (GTK_EVENT_CONTROLLER (c));
   gchar *key = gp_key_from_event (keyval, state,
                                   event ? gdk_key_event_get_consumed_modifiers (event) : 0);
   gchar *label;

   if (!key) return TRUE;           /* a modifier by itself: wait for the key */
   g_free (k->key);
   k->key = key;
   label = gp_key_label (key);
   gtk_label_set_text (GTK_LABEL (k->label), label);
   g_free (label);
   gtk_widget_set_sensitive (k->ok, TRUE);
   return TRUE;
}

static void
cb_key_input_ok (GtkButton *b, KeyInput *k)
{
   if (k->key) {
      g_free (k->e->key);
      k->e->key = g_strdup (k->key);
      row_changed (k->d, k->e);
   }
   gtk_window_destroy (GTK_WINDOW (k->win));
}

static void
key_input (KeysDialog *d, GpKeyEntry *e)
{
   KeyInput *k = g_new0 (KeyInput, 1);
   GtkWidget *vbox, *hbox, *label, *frame, *btn;
   GtkEventController *key;

   k->d = d;
   k->e = g_object_ref (e);
   k->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (k->win), _("Enter a key"));
   gtk_window_set_transient_for (GTK_WINDOW (k->win), GTK_WINDOW (d->win));
   gtk_window_set_modal (GTK_WINDOW (k->win), TRUE);
   gtk_window_set_resizable (GTK_WINDOW (k->win), FALSE);
   g_object_set_data_full (G_OBJECT (k->win), "key-input", k, (GDestroyNotify) key_input_free);

   /* every key is taken (Escape, Return and Tab too): the buttons are
      for the mouse */
   key = gtk_event_controller_key_new ();
   gtk_event_controller_set_propagation_phase (key, GTK_PHASE_CAPTURE);
   g_signal_connect (key, "key-pressed", G_CALLBACK (cb_key_input_key), k);
   gtk_widget_add_controller (k->win, key);

   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
   gtk_widget_set_margin_start (vbox, 16);
   gtk_widget_set_margin_end (vbox, 16);
   gtk_widget_set_margin_top (vbox, 16);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (k->win), vbox);

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
   gtk_box_append (GTK_BOX (hbox), gtk_label_new (_("Key to assign:")));
   frame = gtk_frame_new (NULL);
   gtk_widget_set_hexpand (frame, TRUE);
   k->label = gtk_label_new (NULL);
   gtk_widget_set_size_request (k->label, 180, -1);
   gtk_widget_set_margin_start (k->label, 8);
   gtk_widget_set_margin_end (k->label, 8);
   gtk_widget_set_margin_top (k->label, 4);
   gtk_widget_set_margin_bottom (k->label, 4);
   gtk_label_set_xalign (GTK_LABEL (k->label), 0);
   if (e->key) {
      gchar *l = gp_key_label (e->key);
      gtk_label_set_text (GTK_LABEL (k->label), l);
      g_free (l);
   }
   gtk_frame_set_child (GTK_FRAME (frame), k->label);
   gtk_box_append (GTK_BOX (hbox), frame);
   gtk_box_append (GTK_BOX (vbox), hbox);

   label = gtk_label_new (_("Press a key. Escape, Enter and Tab are taken as keys too, so press the button to finish."));
   gtk_label_set_wrap (GTK_LABEL (label), TRUE);
   gtk_label_set_max_width_chars (GTK_LABEL (label), 40);
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_widget_add_css_class (label, "dim-label");
   gtk_box_append (GTK_BOX (vbox), label);

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   gtk_widget_set_halign (hbox, GTK_ALIGN_END);
   btn = gtk_button_new_with_label (_("Cancel"));
   gtk_widget_set_focusable (btn, FALSE);
   g_signal_connect_swapped (btn, "clicked", G_CALLBACK (gtk_window_destroy), k->win);
   gtk_box_append (GTK_BOX (hbox), btn);
   k->ok = gtk_button_new_with_label ("OK");
   gtk_widget_set_focusable (k->ok, FALSE);
   gtk_widget_set_sensitive (k->ok, FALSE);
   g_signal_connect (k->ok, "clicked", G_CALLBACK (cb_key_input_ok), k);
   gtk_box_append (GTK_BOX (hbox), k->ok);
   gtk_box_append (GTK_BOX (vbox), hbox);

   gtk_window_present (GTK_WINDOW (k->win));
}


/* the cells: a click on one (a button, a drop down) selects its row too */
static void
cb_cell_pressed (GtkGestureClick *g, gint n, gdouble x, gdouble y, KeysDialog *d)
{
   GtkListItem *li = g_object_get_data (G_OBJECT (gtk_event_controller_get_widget (
                                          GTK_EVENT_CONTROLLER (g))), "list-item");
   guint pos = li ? gtk_list_item_get_position (li) : GTK_INVALID_LIST_POSITION;

   if (pos != GTK_INVALID_LIST_POSITION) gtk_single_selection_set_selected (d->sel, pos);
}

static void
cell_selects_row (KeysDialog *d, GtkListItem *li, GtkWidget *w)
{
   GtkGesture *g = gtk_gesture_click_new ();

   g_object_set_data (G_OBJECT (w), "list-item", li);
   gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (g), GTK_PHASE_CAPTURE);
   g_signal_connect (g, "pressed", G_CALLBACK (cb_cell_pressed), d);
   gtk_widget_add_controller (w, GTK_EVENT_CONTROLLER (g));
}

static void
cb_ctx_changed (GtkDropDown *dd, GParamSpec *pspec, KeysDialog *d)
{
   GpKeyEntry *e = g_object_get_data (G_OBJECT (dd), "entry");
   GpKeyContext ctx = gtk_drop_down_get_selected (GTK_DROP_DOWN (dd));

   if (!e || ctx >= GP_KEY_N_CTX || ctx == e->ctx) return;
   e->ctx = ctx;
   e->cmd = d->cmds[ctx][0];       /* a command of the place */
   row_changed (d, e);
}

static void
cb_cmd_changed (GtkDropDown *dd, GParamSpec *pspec, KeysDialog *d)
{
   GpKeyEntry *e = g_object_get_data (G_OBJECT (dd), "entry");
   guint i = gtk_drop_down_get_selected (GTK_DROP_DOWN (dd));

   if (!e || i >= d->n_cmds[e->ctx] || d->cmds[e->ctx][i] == e->cmd) return;
   e->cmd = d->cmds[e->ctx][i];
   row_changed (d, e);
}

static void
cb_key_clicked (GtkButton *b, KeysDialog *d)
{
   GpKeyEntry *e = g_object_get_data (G_OBJECT (b), "entry");
   if (e) key_input (d, e);
}

typedef void (*BindFunc) (GtkSignalListItemFactory *f, GtkListItem *li, KeysDialog *d);

/* the entry of a cell's row changed: the cell is bound again */
static void
cb_entry_changed (GpKeyEntry *e, GtkListItem *li)
{
   BindFunc bind = g_object_get_data (G_OBJECT (li), "bind");
   KeysDialog *d = g_object_get_data (G_OBJECT (li), "dialog");
   if (bind && gtk_list_item_get_item (li) == (gpointer) e) bind (NULL, li, d);
}

static void
watch_entry (GtkListItem *li, KeysDialog *d, BindFunc bind)
{
   GpKeyEntry *e = gtk_list_item_get_item (li);

   if (g_object_get_data (G_OBJECT (li), "watching") == e) return;
   g_object_set_data (G_OBJECT (li), "bind", bind);
   g_object_set_data (G_OBJECT (li), "dialog", d);
   g_object_set_data (G_OBJECT (li), "watching", e);
   g_signal_connect_object (e, "changed", G_CALLBACK (cb_entry_changed), li, 0);
}

static void
setup_ctx_cell (GtkSignalListItemFactory *f, GtkListItem *li, KeysDialog *d)
{
   GtkWidget *dd = gtk_drop_down_new (G_LIST_MODEL (g_object_ref (d->ctx_model)), NULL);
   g_signal_connect (dd, "notify::selected", G_CALLBACK (cb_ctx_changed), d);
   cell_selects_row (d, li, dd);
   gtk_list_item_set_child (li, dd);
}

static void
bind_ctx_cell (GtkSignalListItemFactory *f, GtkListItem *li, KeysDialog *d)
{
   GpKeyEntry *e = gtk_list_item_get_item (li);
   GtkWidget *dd = gtk_list_item_get_child (li);

   g_object_set_data (G_OBJECT (dd), "entry", NULL);
   gtk_drop_down_set_selected (GTK_DROP_DOWN (dd), e->ctx);
   g_object_set_data (G_OBJECT (dd), "entry", e);
   watch_entry (li, d, bind_ctx_cell);
}

static void
setup_key_cell (GtkSignalListItemFactory *f, GtkListItem *li, KeysDialog *d)
{
   GtkWidget *b = gtk_button_new (), *label = gtk_label_new (NULL);
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_button_set_child (GTK_BUTTON (b), label);
   gtk_widget_add_css_class (b, "flat");
   gtk_widget_set_tooltip_text (b, _("Press to enter a key"));
   g_signal_connect (b, "clicked", G_CALLBACK (cb_key_clicked), d);
   cell_selects_row (d, li, b);
   gtk_list_item_set_child (li, b);
}

static void
bind_key_cell (GtkSignalListItemFactory *f, GtkListItem *li, KeysDialog *d)
{
   GpKeyEntry *e = gtk_list_item_get_item (li);
   GtkWidget *b = gtk_list_item_get_child (li);
   gchar *label = e->key ? gp_key_label (e->key) : g_strdup (_("(not set)"));

   gtk_label_set_text (GTK_LABEL (gtk_button_get_child (GTK_BUTTON (b))), label);
   g_object_set_data (G_OBJECT (b), "entry", e);
   g_free (label);
   watch_entry (li, d, bind_key_cell);
}

static void
setup_cmd_cell (GtkSignalListItemFactory *f, GtkListItem *li, KeysDialog *d)
{
   GtkWidget *dd = gtk_drop_down_new (NULL, NULL);
   g_signal_connect (dd, "notify::selected", G_CALLBACK (cb_cmd_changed), d);
   cell_selects_row (d, li, dd);
   gtk_list_item_set_child (li, dd);
}

static void
bind_cmd_cell (GtkSignalListItemFactory *f, GtkListItem *li, KeysDialog *d)
{
   GpKeyEntry *e = gtk_list_item_get_item (li);
   GtkWidget *dd = gtk_list_item_get_child (li);
   guint i, sel = 0;

   for (i = 0; i < d->n_cmds[e->ctx]; i++)
      if (d->cmds[e->ctx][i] == e->cmd) sel = i;
   g_object_set_data (G_OBJECT (dd), "entry", NULL);
   gtk_drop_down_set_model (GTK_DROP_DOWN (dd), G_LIST_MODEL (d->cmd_model[e->ctx]));
   gtk_drop_down_set_selected (GTK_DROP_DOWN (dd), sel);
   g_object_set_data (G_OBJECT (dd), "entry", e);
   watch_entry (li, d, bind_cmd_cell);
}

static void
unbind_entry (GtkSignalListItemFactory *f, GtkListItem *li, KeysDialog *d)
{
   GpKeyEntry *e = g_object_get_data (G_OBJECT (li), "watching");

   g_object_set_data (G_OBJECT (gtk_list_item_get_child (li)), "entry", NULL);
   if (e) g_signal_handlers_disconnect_by_func (e, cb_entry_changed, li);
   g_object_set_data (G_OBJECT (li), "watching", NULL);
}


/* the edit menu */
static void
act_keys_add (GSimpleAction *a, GVariant *v, gpointer data)
{
   KeysDialog *d = data;
   GpKeyEntry *sel = gtk_single_selection_get_selected_item (d->sel), *e;
   guint pos = gtk_single_selection_get_selected (d->sel), n;

   /* below the selected one, in its place */
   e = key_entry_new (sel ? sel->cmd : d->cmds[GP_KEY_CTX_LIST][0], NULL);
   n = g_list_model_get_n_items (G_LIST_MODEL (d->store));
   pos = pos == GTK_INVALID_LIST_POSITION ? n : pos + 1;
   g_list_store_insert (d->store, pos, e);
   gtk_single_selection_set_selected (d->sel, pos);
   gtk_column_view_scroll_to (GTK_COLUMN_VIEW (d->view), pos, NULL, GTK_LIST_SCROLL_NONE, NULL);
   key_input (d, e);
   g_object_unref (e);
}

static void
act_keys_remove (GSimpleAction *a, GVariant *v, gpointer data)
{
   KeysDialog *d = data;
   guint pos = gtk_single_selection_get_selected (d->sel);
   guint n = g_list_model_get_n_items (G_LIST_MODEL (d->store));

   if (pos == GTK_INVALID_LIST_POSITION) return;
   g_list_store_remove (d->store, pos);
   if (n > 1) gtk_single_selection_set_selected (d->sel, MIN (pos, n - 2));
   gtk_label_set_text (GTK_LABEL (d->status), "");
}

static void
act_keys_defaults (GSimpleAction *a, GVariant *v, gpointer data)
{
   KeysDialog *d = data;
   GpKeymap *km = gp_keymap_load_file (NULL, NULL);

   keys_fill (d, km);
   gp_keymap_free (km);
   keys_set_status (d, _("Reset to the default key bindings (press OK to apply)."));
}

static void
cb_keys_import_chosen (GObject *source, GAsyncResult *res, gpointer data)
{
   KeysDialog *d = data;
   GFile *file = gtk_file_dialog_open_finish (GTK_FILE_DIALOG (source), res, NULL);
   gchar *path;
   GpKeymap *km;
   GError *error = NULL;

   if (!file) return;
   path = g_file_get_path (file);
   km = path ? gp_keymap_load_file (path, &error) : NULL;
   if (km) {
      keys_fill (d, km);
      gp_keymap_free (km);
      keys_set_status (d, _("Imported (press OK to apply)."));
   } else {
      keys_set_status (d, _("Cannot import: %s"), error ? error->message : "?");
   }
   g_clear_error (&error);
   g_free (path);
   g_object_unref (file);
}

static void
act_keys_import (GSimpleAction *a, GVariant *v, gpointer data)
{
   KeysDialog *d = data;
   GtkFileDialog *dlg = gtk_file_dialog_new ();

   gtk_file_dialog_set_title (dlg, _("Import key bindings"));
   gtk_file_dialog_open (dlg, GTK_WINDOW (d->win), NULL, cb_keys_import_chosen, d);
   g_object_unref (dlg);
}

/* the rows as a keymap; NULL (and the status) if two of them clash */
static GpKeymap *
keys_to_keymap (KeysDialog *d)
{
   GpKeymap *km;
   guint n = g_list_model_get_n_items (G_LIST_MODEL (d->store)), i, a, b;
   gchar *clash = keys_find_clash (d, NULL, &a, &b);

   if (clash) {
      keys_set_status (d, _("%s Please change one of them."), clash);
      gtk_single_selection_set_selected (d->sel, b);
      gtk_column_view_scroll_to (GTK_COLUMN_VIEW (d->view), b, NULL, GTK_LIST_SCROLL_NONE, NULL);
      g_free (clash);
      return NULL;
   }
   km = gp_keymap_load_file (NULL, NULL);
   for (i = 0; i < GP_N_CMD; i++) gp_keymap_clear (km, i);
   for (i = 0; i < n; i++) {
      GpKeyEntry *e = g_list_model_get_item (G_LIST_MODEL (d->store), i);
      if (e->key) g_free (gp_keymap_add (km, e->cmd, e->key));
      g_object_unref (e);
   }
   return km;
}

static void
cb_keys_export_chosen (GObject *source, GAsyncResult *res, gpointer data)
{
   KeysDialog *d = data;
   GFile *file = gtk_file_dialog_save_finish (GTK_FILE_DIALOG (source), res, NULL);
   gchar *path;
   GpKeymap *km;
   GError *error = NULL;

   if (!file) return;
   path = g_file_get_path (file);
   km = keys_to_keymap (d);
   if (km && path) {
      if (gp_keymap_save_file (km, path, &error))
         keys_set_status (d, _("Exported."));
      else
         keys_set_status (d, _("Cannot export: %s"), error->message);
   }
   if (km) gp_keymap_free (km);
   g_clear_error (&error);
   g_free (path);
   g_object_unref (file);
}

static void
act_keys_export (GSimpleAction *a, GVariant *v, gpointer data)
{
   KeysDialog *d = data;
   GtkFileDialog *dlg = gtk_file_dialog_new ();

   gtk_file_dialog_set_title (dlg, _("Export key bindings"));
   gtk_file_dialog_set_initial_name (dlg, "gpager-keys.ini");
   gtk_file_dialog_save (dlg, GTK_WINDOW (d->win), NULL, cb_keys_export_chosen, d);
   g_object_unref (dlg);
}

static void
cb_keys_ok (GtkButton *b, KeysDialog *d)
{
   GpKeymap *km = keys_to_keymap (d);
   GError *error = NULL;
   guint i;

   if (!km) return;
   /* into the keymap of all the windows */
   for (i = 0; i < GP_N_CMD; i++) {
      const gchar **k;
      gp_keymap_clear (keymap, i);
      for (k = gp_keymap_get_keys (km, i); *k; k++)
         g_free (gp_keymap_add (keymap, i, *k));
   }
   gp_keymap_free (km);
   if (!gp_keymap_save (keymap, &error)) {
      keys_set_status (d, _("Cannot save: %s"), error->message);
      g_error_free (error);
      return;
   }
   gtk_window_destroy (GTK_WINDOW (d->win));
}

static GtkColumnViewColumn *
keys_column (KeysDialog *d, const gchar *title, GCallback setup, GCallback bind,
             gboolean unbind)
{
   GtkListItemFactory *f = gtk_signal_list_item_factory_new ();
   GtkColumnViewColumn *col;

   g_signal_connect (f, "setup", setup, d);
   g_signal_connect (f, "bind", bind, d);
   if (unbind) g_signal_connect (f, "unbind", G_CALLBACK (unbind_entry), d);
   col = gtk_column_view_column_new (title, f);
   gtk_column_view_append_column (GTK_COLUMN_VIEW (d->view), col);
   g_object_unref (col);
   return col;
}

static void
keys_dialog (Pager *p)
{
   KeysDialog *d = g_new0 (KeysDialog, 1);
   GtkWidget *vbox, *scroll, *hbox, *btn, *label;
   GtkColumnViewColumn *col;
   GSimpleActionGroup *group;
   GMenu *menu, *sec;
   GpKeyContext ctx;
   guint i;
   static const GActionEntry entries[] = {
      { "add",      act_keys_add,      NULL, NULL, NULL },
      { "remove",   act_keys_remove,   NULL, NULL, NULL },
      { "defaults", act_keys_defaults, NULL, NULL, NULL },
      { "import",   act_keys_import,   NULL, NULL, NULL },
      { "export",   act_keys_export,   NULL, NULL, NULL },
   };

   d->p = p;
   d->ctx_model = gtk_string_list_new (NULL);
   for (ctx = 0; ctx < GP_KEY_N_CTX; ctx++) {
      gtk_string_list_append (d->ctx_model, gp_context_label (ctx));
      d->cmd_model[ctx] = gtk_string_list_new (NULL);
      d->cmds[ctx] = g_new (GpCommand, GP_N_CMD);
      for (i = 0; i < GP_N_CMD; i++) {
         if (gp_command_context (i) != ctx) continue;
         d->cmds[ctx][d->n_cmds[ctx]++] = i;
         gtk_string_list_append (d->cmd_model[ctx], gp_command_label (i));
      }
   }

   d->win = gtk_window_new ();
   gtk_window_set_title (GTK_WINDOW (d->win), _("Key bindings"));
   gtk_window_set_transient_for (GTK_WINDOW (d->win), GTK_WINDOW (p->win));
   gtk_window_set_modal (GTK_WINDOW (d->win), TRUE);
   gtk_window_set_default_size (GTK_WINDOW (d->win), 760, 620);
   g_object_set_data_full (G_OBJECT (d->win), "keys-dialog", d,
                           (GDestroyNotify) keys_dialog_free);

   group = g_simple_action_group_new ();
   g_action_map_add_action_entries (G_ACTION_MAP (group), entries, G_N_ELEMENTS (entries), d);
   gtk_widget_insert_action_group (d->win, "keys", G_ACTION_GROUP (group));
   g_object_unref (group);

   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 8);
   gtk_widget_set_margin_start (vbox, 12);
   gtk_widget_set_margin_end (vbox, 12);
   gtk_widget_set_margin_top (vbox, 12);
   gtk_widget_set_margin_bottom (vbox, 12);
   gtk_window_set_child (GTK_WINDOW (d->win), vbox);

   label = gtk_label_new (_("One row is one key binding. \"Where\" is the place where the key works (\"List\" and \"Text\" when the focus is there, \"Anywhere\" always). Press the key column to enter a key."));
   gtk_label_set_wrap (GTK_LABEL (label), TRUE);
   gtk_label_set_xalign (GTK_LABEL (label), 0);
   gtk_box_append (GTK_BOX (vbox), label);

   d->store = g_list_store_new (GP_TYPE_KEY_ENTRY);
   d->sel = gtk_single_selection_new (G_LIST_MODEL (g_object_ref (d->store)));
   d->view = gtk_column_view_new (GTK_SELECTION_MODEL (d->sel));
   gtk_widget_add_css_class (d->view, "gpager-keys");
   {
      /* rows of a table, not of buttons */
      static GtkCssProvider *css;
      if (!css) {
         css = gtk_css_provider_new ();
         gtk_css_provider_load_from_string (css,
            ".gpager-keys button, .gpager-keys dropdown > button "
            "{ min-height: 0; padding-top: 1px; padding-bottom: 1px; }\n"
            ".gpager-keys dropdown > button:not(:hover):not(:checked) "
            "{ background: none; box-shadow: none; border-color: transparent; }\n"
            ".gpager-keys row > cell { padding-top: 1px; padding-bottom: 1px; }\n");
         gtk_style_context_add_provider_for_display (gtk_widget_get_display (GTK_WIDGET (p->win)),
                                                     GTK_STYLE_PROVIDER (css),
                                                     GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
      }
   }
   gtk_column_view_set_show_row_separators (GTK_COLUMN_VIEW (d->view), TRUE);
   gtk_column_view_set_show_column_separators (GTK_COLUMN_VIEW (d->view), TRUE);
   col = keys_column (d, _("Where"), G_CALLBACK (setup_ctx_cell), G_CALLBACK (bind_ctx_cell), TRUE);
   gtk_column_view_column_set_fixed_width (col, 130);
   col = keys_column (d, _("Key"), G_CALLBACK (setup_key_cell), G_CALLBACK (bind_key_cell), TRUE);
   gtk_column_view_column_set_fixed_width (col, 180);
   col = keys_column (d, _("Function"), G_CALLBACK (setup_cmd_cell), G_CALLBACK (bind_cmd_cell), TRUE);
   gtk_column_view_column_set_expand (col, TRUE);

   scroll = gtk_scrolled_window_new ();
   gtk_widget_set_vexpand (scroll, TRUE);
   gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), d->view);
   gtk_box_append (GTK_BOX (vbox), scroll);

   d->status = gtk_label_new ("");
   gtk_label_set_xalign (GTK_LABEL (d->status), 0);
   gtk_label_set_wrap (GTK_LABEL (d->status), TRUE);
   gtk_box_append (GTK_BOX (vbox), d->status);

   /* 編集 ▾ ... キャンセル OK */
   menu = g_menu_new ();
   sec = g_menu_new ();
   g_menu_append (sec, _("Add an entry"), "keys.add");
   g_menu_append (sec, _("Delete the selected entry"), "keys.remove");
   g_menu_append_section (menu, NULL, G_MENU_MODEL (sec));
   g_object_unref (sec);
   sec = g_menu_new ();
   g_menu_append (sec, _("Reset to the default key bindings"), "keys.defaults");
   g_menu_append (sec, _("Import…"), "keys.import");
   g_menu_append (sec, _("Export…"), "keys.export");
   g_menu_append_section (menu, NULL, G_MENU_MODEL (sec));
   g_object_unref (sec);

   hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
   btn = gtk_menu_button_new ();
   gtk_menu_button_set_label (GTK_MENU_BUTTON (btn), _("Edit"));
   gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (btn), G_MENU_MODEL (menu));
   g_object_unref (menu);
   gtk_box_append (GTK_BOX (hbox), btn);
   label = gtk_label_new (NULL);
   gtk_widget_set_hexpand (label, TRUE);
   gtk_box_append (GTK_BOX (hbox), label);
   btn = gtk_button_new_with_label (_("Cancel"));
   g_signal_connect_swapped (btn, "clicked", G_CALLBACK (gtk_window_destroy), d->win);
   gtk_box_append (GTK_BOX (hbox), btn);
   btn = gtk_button_new_with_label ("OK");
   gtk_widget_add_css_class (btn, "suggested-action");
   g_signal_connect (btn, "clicked", G_CALLBACK (cb_keys_ok), d);
   gtk_box_append (GTK_BOX (hbox), btn);
   gtk_box_append (GTK_BOX (vbox), hbox);

   keys_fill (d, keymap);
   gtk_window_present (GTK_WINDOW (d->win));
}


/******************************************************************************
 *
 *   opening
 *
 ******************************************************************************/
static void
pager_open_path (Pager *p, const gchar *path)
{
   gchar *abs = g_canonicalize_filename (path, NULL);

   if (g_file_test (abs, G_FILE_TEST_IS_DIR)) {
      gp_location_free (p->loc);
      p->loc = gp_location_new (abs);
      pager_list (p, NULL);
   } else {
      gchar *dir = g_path_get_dirname (abs), *base = g_path_get_basename (abs);
      guint i, n;

      gp_location_free (p->loc);
      p->loc = gp_location_new (dir);
      pager_list (p, NULL);

      /* the file in the list */
      n = g_list_model_get_n_items (G_LIST_MODEL (p->store));
      for (i = 0; i < n; i++) {
         GpItem *item = g_list_model_get_item (G_LIST_MODEL (p->store), i);
         gboolean match = item->kind == GP_ITEM_FILE && !strcmp (item->raw, base);
         if (match) {
            GError *error = NULL;
            select_position (p, i);
            if (gp_location_enter (p->loc, item, &error)) {
               pager_list (p, NULL);
            } else {
               if (p->preview_id) {
                  g_source_remove (p->preview_id);
                  p->preview_id = 0;
               }
               pager_preview (p);
               gtk_widget_grab_focus (p->text);
            }
            g_clear_error (&error);
            g_object_unref (item);
            break;
         }
         g_object_unref (item);
      }
      g_free (dir);
      g_free (base);
   }
   g_free (abs);
}

static gboolean
cb_drop (GtkDropTarget *target, const GValue *value, double x, double y, Pager *p)
{
   GSList *files;

   if (!G_VALUE_HOLDS (value, GDK_TYPE_FILE_LIST)) return FALSE;
   files = g_value_get_boxed (value);
   if (files && files->data) {
      gchar *path = g_file_get_path (files->data);
      if (path) pager_open_path (p, path);
      g_free (path);
      return TRUE;
   }
   return FALSE;
}


/******************************************************************************
 *
 *   the window
 *
 ******************************************************************************/
static void
cb_enc_changed (GObject *dd, GParamSpec *pspec, Pager *p)
{
   p->cur_enc = (GpEncoding) gtk_drop_down_get_selected (GTK_DROP_DOWN (dd));
   pager_render (p);
}

static gboolean
cb_close_request (GtkWindow *win, Pager *p)
{
   settings_save (p);
   return FALSE;
}

static void
cb_destroy (GtkWidget *widget, Pager *p)
{
   if (p->preview_id) g_source_remove (p->preview_id);
   if (p->tags_id) g_source_remove (p->tags_id);
   g_signal_handlers_disconnect_by_data (gtk_settings_get_default (), p);
   gp_location_free (p->loc);
   g_clear_object (&p->cur_item);
   if (p->cur_data) g_bytes_unref (p->cur_data);
   g_object_unref (p->store);
   g_object_unref (p->css);
   g_free (p->font);
   g_free (p->theme);
   g_free (p->editor);
   g_free (p->ln_fg);
   g_free (p->ln_bg);
   g_free (p);
}

static GMenuModel *
build_menu (void)
{
   GMenu *menu = g_menu_new (), *sec, *names;
   guint i;
   static const gchar *name_labels[] = {
      N_("Auto detect"), "UTF-8", "Shift_JIS", "EUC-JP", "ISO-2022-JP",
   };

   sec = g_menu_new ();
   g_menu_append (sec, _("Open…"), "win.open");
   g_menu_append (sec, _("Reload"), "win.reload");
   g_menu_append (sec, _("Extract…"), "win.extract");
   {
      static const struct { const gchar *label, *target; } ops[] = {
         { N_("Copy…"), "copy" }, { N_("Move…"), "move" }, { N_("Rename…"), "rename" },
         { N_("Trash"), "trash" }, { N_("Delete permanently…"), "delete" },
         { N_("New folder…"), "mkdir" }, { N_("Convert name to UTF-8"), "utf8" },
         { N_("Change attributes (date and permissions)…"), "attr" },
      };
      GMenu *fops = g_menu_new ();
      for (i = 0; i < G_N_ELEMENTS (ops); i++) {
         GMenuItem *mi = g_menu_item_new (_(ops[i].label), NULL);
         g_menu_item_set_action_and_target_value (mi, "win.file-op",
                                                  g_variant_new_string (ops[i].target));
         g_menu_append_item (fops, mi);
         g_object_unref (mi);
      }
      g_menu_append_submenu (sec, _("File operations"), G_MENU_MODEL (fops));
      g_object_unref (fops);
   }
   g_menu_append (sec, _("Open in editor"), "win.edit");
   g_menu_append (sec, _("Editor settings…"), "win.editor-settings");
   g_menu_append (sec, _("File associations…"), "win.assoc-settings");
   g_menu_append_section (menu, NULL, G_MENU_MODEL (sec));
   g_object_unref (sec);

   names = g_menu_new ();
   for (i = 0; i < G_N_ELEMENTS (name_labels); i++) {
      GMenuItem *mi = g_menu_item_new (_(name_labels[i]), NULL);
      g_menu_item_set_action_and_target_value (mi, "win.name-enc",
                                               g_variant_new_string (name_enc_ids[i]));
      g_menu_append_item (names, mi);
      g_object_unref (mi);
   }
   sec = g_menu_new ();
   g_menu_append_submenu (sec, _("File name encoding"), G_MENU_MODEL (names));
   g_object_unref (names);
   g_menu_append (sec, _("Show escape sequences as colors"), "win.ansi");
   {
      static const gchar *ids[] = { "system", "light", "dark" };
      static const gchar *labels[] = { N_("Follow the system"), N_("Light"), N_("Dark") };
      GMenu *themes = g_menu_new ();
      for (i = 0; i < G_N_ELEMENTS (ids); i++) {
         GMenuItem *mi = g_menu_item_new (_(labels[i]), NULL);
         g_menu_item_set_action_and_target_value (mi, "win.theme",
                                                  g_variant_new_string (ids[i]));
         g_menu_append_item (themes, mi);
         g_object_unref (mi);
      }
      g_menu_append_submenu (sec, _("Appearance (dark mode)"), G_MENU_MODEL (themes));
      g_object_unref (themes);
   }
   g_menu_append (sec, _("PC-98 style colors (black text background)"), "win.pc98");
   g_menu_append (sec, _("Show rendered as Markdown"), "win.markdown");
   g_menu_append (sec, _("Render Markdown files (.md) automatically"), "win.md-auto");
   {
      static const gchar *labels[GP_MD_N_DIALECTS] = {
         "GitHub (GFM)",
         N_("GitHub (strikethrough only with ~~)"),
         N_("CommonMark (no extensions)"),
      };
      GMenu *dialects = g_menu_new ();
      for (i = 0; i < GP_MD_N_DIALECTS; i++) {
         GMenuItem *mi = g_menu_item_new (_(labels[i]), NULL);
         g_menu_item_set_action_and_target_value (mi, "win.md-dialect",
                                                  g_variant_new_string (gp_markdown_dialect_id (i)));
         g_menu_append_item (dialects, mi);
         g_object_unref (mi);
      }
      g_menu_append_submenu (sec, _("Markdown dialect"), G_MENU_MODEL (dialects));
      g_object_unref (dialects);
   }
   g_menu_append (sec, _("Show CSV in aligned columns"), "win.csv");
   g_menu_append (sec, _("Align CSV files (.csv .tsv) automatically"), "win.csv-auto");
   {
      GMenu *delims = g_menu_new ();
      for (i = 0; i < GP_CSV_N_DELIMS; i++) {
         GMenuItem *mi = g_menu_item_new (gp_csv_delim_label (i), NULL);
         g_menu_item_set_action_and_target_value (mi, "win.csv-delim",
                                                  g_variant_new_string (gp_csv_delim_id (i)));
         g_menu_append_item (delims, mi);
         g_object_unref (mi);
      }
      g_menu_append_submenu (sec, _("CSV delimiter"), G_MENU_MODEL (delims));
      g_object_unref (delims);
   }
   g_menu_append (sec, _("First CSV row is a header (kept when scrolling)"), "win.csv-header");
   g_menu_append (sec, _("Color the CSV columns"), "win.csv-rainbow");
   g_menu_append (sec, _("Cut long CSV cells"), "win.csv-shrink");
   g_menu_append (sec, _("Show line numbers"), "win.line-numbers");
   g_menu_append (sec, _("Line number colors…"), "win.line-colors");
   {
      static const gchar *widths[] = { "2", "4", "8" };
      GMenu *tabs = g_menu_new ();
      for (i = 0; i < G_N_ELEMENTS (widths); i++) {
         gchar *label = g_strdup_printf (_("%s characters"), widths[i]);
         GMenuItem *mi = g_menu_item_new (label, NULL);
         g_menu_item_set_action_and_target_value (mi, "win.tab-width",
                                                  g_variant_new_string (widths[i]));
         g_menu_append_item (tabs, mi);
         g_object_unref (mi);
         g_free (label);
      }
      g_menu_append_submenu (sec, _("TAB width"), G_MENU_MODEL (tabs));
      g_object_unref (tabs);
   }
   g_menu_append (sec, _("Show hidden files"), "win.hidden");
   g_menu_append (sec, _("Font…"), "win.font");
   g_menu_append_section (menu, NULL, G_MENU_MODEL (sec));
   g_object_unref (sec);

   sec = g_menu_new ();
   g_menu_append (sec, _("Key bindings…"), "win.keys");
   g_menu_append (sec, _("Quit"), "app.quit");
   g_menu_append_section (menu, NULL, G_MENU_MODEL (sec));
   g_object_unref (sec);

   return G_MENU_MODEL (menu);
}

static Pager *
pager_new (GtkApplication *app)
{
   Pager *p = g_new0 (Pager, 1);
   GtkWidget *win, *header, *vbox, *box, *scroll, *right, *btn, *status;
   GtkStringList *encs;
   GtkEventController *key;
   GtkDropTarget *drop;
   GtkColumnViewColumn *col;
   gint w, h, pos, i;
   const GActionEntry entries[] = {
      { "up",        act_up,           NULL, NULL, NULL },
      { "reload",    act_reload,       NULL, NULL, NULL },
      { "find",      act_find,         NULL, NULL, NULL },
      { "find-next", act_find_next,    NULL, NULL, NULL },
      { "find-prev", act_find_prev,    NULL, NULL, NULL },
      { "focus",     act_focus_toggle, NULL, NULL, NULL },
      { "font",      act_font,         NULL, NULL, NULL },
      { "open",      act_open,         NULL, NULL, NULL },
      { "keys",      act_keys,         NULL, NULL, NULL },
      { "edit",      act_edit,         NULL, NULL, NULL },
      { "editor-settings", act_editor_settings, NULL, NULL, NULL },
      { "assoc-settings",  act_assoc_settings,  NULL, NULL, NULL },
      { "extract",   act_extract,      NULL, NULL, NULL },
      { "context-extract",    act_context_extract,    NULL, NULL, NULL },
      { "context-open",       act_context_open,       NULL, NULL, NULL },
      { "context-open-plain", act_context_open_plain, NULL, NULL, NULL },
      { "context-mark",       act_context_mark,       NULL, NULL, NULL },
      { "file-op",            act_file_op,            "s",  NULL, NULL },
      { "wrap",      act_toggle,       NULL, "false", change_bool },
      { "hex",       act_toggle,       NULL, "false", change_bool },
      { "ansi",      act_toggle,       NULL, "false", change_bool },
      { "pc98",      act_toggle,       NULL, "false", change_bool },
      { "line-numbers", act_toggle,    NULL, "false", change_bool },
      { "markdown",  act_toggle,       NULL, "false", change_bool },
      { "md-auto",   act_toggle,       NULL, "false", change_bool },
      { "md-dialect", NULL,            "s",  "'gfm'", change_md_dialect },
      { "csv",       act_toggle,       NULL, "false", change_bool },
      { "csv-auto",  act_toggle,       NULL, "false", change_bool },
      { "csv-header", act_toggle,      NULL, "false", change_bool },
      { "csv-rainbow", act_toggle,     NULL, "false", change_bool },
      { "csv-shrink", act_toggle,      NULL, "false", change_bool },
      { "csv-delim", NULL,             "s",  "'auto'", change_csv_delim },
      { "tab-width", NULL,             "s",  "'8'", change_tab_width },
      { "line-colors", act_line_colors, NULL, NULL, NULL },
      { "hidden",    act_toggle,       NULL, "false", change_bool },
      { "name-enc",  NULL,             "s",  "'auto'", change_name_enc },
      { "theme",     NULL,             "s",  "'system'", change_theme },
   };

   settings_load (p, &w, &h, &pos);

   p->win = GTK_APPLICATION_WINDOW (win = gtk_application_window_new (app));
   gtk_window_set_icon_name (GTK_WINDOW (win), "gpager");
   gtk_window_set_default_size (GTK_WINDOW (win), w, h);
   gtk_window_set_title (GTK_WINDOW (win), "gpager");
   g_action_map_add_action_entries (G_ACTION_MAP (win), entries, G_N_ELEMENTS (entries), p);
   g_signal_connect (win, "close-request", G_CALLBACK (cb_close_request), p);
   g_signal_connect (win, "destroy", G_CALLBACK (cb_destroy), p);

   p->css = gtk_css_provider_new ();
   gtk_style_context_add_provider_for_display (gtk_widget_get_display (win),
                                               GTK_STYLE_PROVIDER (p->css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

   /* header bar: up, where, charset, hex, wrap, menu */
   header = gtk_header_bar_new ();
   gtk_window_set_titlebar (GTK_WINDOW (win), header);

   btn = gtk_button_new_from_icon_name ("go-up-symbolic");
   gtk_actionable_set_action_name (GTK_ACTIONABLE (btn), "win.up");
   gtk_widget_set_tooltip_text (btn, _("Up (BackSpace)"));
   gtk_header_bar_pack_start (GTK_HEADER_BAR (header), btn);

   p->path_label = gtk_label_new ("");
   gtk_label_set_ellipsize (GTK_LABEL (p->path_label), PANGO_ELLIPSIZE_START);
   gtk_label_set_max_width_chars (GTK_LABEL (p->path_label), 60);
   gtk_widget_add_css_class (p->path_label, "title");
   gtk_header_bar_set_title_widget (GTK_HEADER_BAR (header), p->path_label);

   btn = gtk_menu_button_new ();
   gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (btn), "open-menu-symbolic");
   {
      GMenuModel *menu = build_menu ();
      gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (btn), menu);
      g_object_unref (menu);
   }
   gtk_header_bar_pack_end (GTK_HEADER_BAR (header), btn);

   btn = gtk_button_new_with_label (_("Editor"));
   gtk_actionable_set_action_name (GTK_ACTIONABLE (btn), "win.edit");
   {
      gchar *keys = gp_keymap_keys_label (keymap, GP_CMD_EDIT);
      gchar *tip = *keys ? g_strdup_printf (_("Open in editor (%s)"), keys) : g_strdup (_("Open in editor"));
      gtk_widget_set_tooltip_text (btn, tip);
      g_free (tip);
      g_free (keys);
   }
   gtk_header_bar_pack_end (GTK_HEADER_BAR (header), btn);

   btn = gtk_toggle_button_new_with_label ("MD");
   gtk_actionable_set_action_name (GTK_ACTIONABLE (btn), "win.markdown");
   {
      gchar *keys = gp_keymap_keys_label (keymap, GP_CMD_MARKDOWN);
      gchar *tip = *keys ? g_strdup_printf (_("Show rendered as Markdown (%s)"), keys)
                         : g_strdup (_("Show rendered as Markdown"));
      gtk_widget_set_tooltip_text (btn, tip);
      g_free (tip);
      g_free (keys);
   }
   gtk_header_bar_pack_end (GTK_HEADER_BAR (header), btn);

   btn = gtk_toggle_button_new_with_label ("CSV");
   gtk_actionable_set_action_name (GTK_ACTIONABLE (btn), "win.csv");
   {
      gchar *keys = gp_keymap_keys_label (keymap, GP_CMD_CSV);
      gchar *tip = *keys ? g_strdup_printf (_("Show CSV in aligned columns (%s)"), keys)
                         : g_strdup (_("Show CSV in aligned columns"));
      gtk_widget_set_tooltip_text (btn, tip);
      g_free (tip);
      g_free (keys);
   }
   gtk_header_bar_pack_end (GTK_HEADER_BAR (header), btn);

   btn = gtk_toggle_button_new_with_label (_("Hex"));
   gtk_actionable_set_action_name (GTK_ACTIONABLE (btn), "win.hex");
   gtk_widget_set_tooltip_text (btn, _("Hex dump (Ctrl+B)"));
   gtk_header_bar_pack_end (GTK_HEADER_BAR (header), btn);

   btn = gtk_toggle_button_new_with_label (_("Wrap"));
   gtk_actionable_set_action_name (GTK_ACTIONABLE (btn), "win.wrap");
   gtk_widget_set_tooltip_text (btn, _("Wrap long lines (Ctrl+W)"));
   gtk_header_bar_pack_end (GTK_HEADER_BAR (header), btn);

   encs = gtk_string_list_new (NULL);
   for (i = 0; i < GP_N_ENC; i++)
      gtk_string_list_append (encs, gp_encoding_label (i));
   p->enc_dd = gtk_drop_down_new (G_LIST_MODEL (encs), NULL);
   gtk_widget_set_tooltip_text (p->enc_dd, _("Text encoding"));
   p->enc_handler = g_signal_connect (p->enc_dd, "notify::selected",
                                      G_CALLBACK (cb_enc_changed), p);
   gtk_header_bar_pack_end (GTK_HEADER_BAR (header), p->enc_dd);

   /* list | text */
   vbox = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
   gtk_window_set_child (GTK_WINDOW (win), vbox);

   p->paned = gtk_paned_new (GTK_ORIENTATION_HORIZONTAL);
   gtk_widget_set_vexpand (p->paned, TRUE);
   gtk_paned_set_position (GTK_PANED (p->paned), pos);
   gtk_paned_set_shrink_start_child (GTK_PANED (p->paned), FALSE);
   /* the handle takes no focus: Home, End and the arrows would move it
      (the keys are for the list and the text) */
   gtk_widget_set_focusable (p->paned, FALSE);
   gtk_box_append (GTK_BOX (vbox), p->paned);

   p->store = g_list_store_new (GP_TYPE_ITEM);
   p->sel = gtk_single_selection_new (G_LIST_MODEL (g_object_ref (p->store)));
   gtk_single_selection_set_autoselect (p->sel, TRUE);
   g_signal_connect (p->sel, "notify::selected-item", G_CALLBACK (cb_selection_changed), p);
   p->list = gtk_column_view_new (GTK_SELECTION_MODEL (p->sel));
   gtk_column_view_set_show_column_separators (GTK_COLUMN_VIEW (p->list), FALSE);
   g_signal_connect (p->list, "activate", G_CALLBACK (cb_list_activate), p);
   {
      GtkListItemFactory *f = gtk_signal_list_item_factory_new ();
      g_signal_connect (f, "setup", G_CALLBACK (setup_mark), p);
      g_signal_connect (f, "bind", G_CALLBACK (bind_mark), p);
      g_signal_connect (f, "unbind", G_CALLBACK (unbind_mark), p);
      col = gtk_column_view_column_new ("", f);
      gtk_column_view_append_column (GTK_COLUMN_VIEW (p->list), col);
      g_object_unref (col);
   }
   col = add_column (p, _("Name"), G_CALLBACK (setup_name), p, G_CALLBACK (bind_name), p);
   gtk_column_view_column_set_expand (col, TRUE);
   gtk_column_view_column_set_resizable (col, TRUE);
   add_column (p, _("Size"), G_CALLBACK (setup_label), GINT_TO_POINTER (1),
               G_CALLBACK (bind_size), NULL);
   add_column (p, _("Date"), G_CALLBACK (setup_label), GINT_TO_POINTER (0),
               G_CALLBACK (bind_date), NULL);

   {
      GtkGesture *right = gtk_gesture_click_new ();
      gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (right), GDK_BUTTON_SECONDARY);
      gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (right), GTK_PHASE_CAPTURE);
      g_signal_connect (right, "pressed", G_CALLBACK (cb_list_right_click), p);
      gtk_widget_add_controller (p->list, GTK_EVENT_CONTROLLER (right));
      right = gtk_gesture_click_new ();
      gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (right), GDK_BUTTON_PRIMARY);
      gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (right), GTK_PHASE_CAPTURE);
      g_signal_connect (right, "pressed", G_CALLBACK (cb_list_shift_click), p);
      gtk_widget_add_controller (p->list, GTK_EVENT_CONTROLLER (right));
   }
   scroll = gtk_scrolled_window_new ();
   gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), p->list);
   /* not scrolled sideways: the list is never narrower than its columns
      (a few characters of the name, the size, the date) */
   gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroll), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
   gtk_widget_set_vexpand (scroll, TRUE);
   {
      GtkWidget *left = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
      gtk_box_append (GTK_BOX (left), list_search_bar_new (p));
      gtk_box_append (GTK_BOX (left), scroll);
      gtk_paned_set_start_child (GTK_PANED (p->paned), left);
   }

   right = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
   p->search_bar = gtk_search_bar_new ();
   p->search_entry = gtk_search_entry_new ();
   gtk_widget_set_size_request (p->search_entry, 320, -1);
   {
      /* the entry, and buttons for the previous and the next match */
      GtkWidget *sbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
      static const struct { const gchar *icon, *action, *label; GpCommand cmd; } arrows[] = {
         { "go-up-symbolic",   "win.find-prev", N_("Find previous"), GP_CMD_FIND_PREV },
         { "go-down-symbolic", "win.find-next", N_("Find next"), GP_CMD_FIND_NEXT },
      };
      guint a;

      gtk_widget_add_css_class (sbox, "linked");
      gtk_box_append (GTK_BOX (sbox), p->search_entry);
      for (a = 0; a < G_N_ELEMENTS (arrows); a++) {
         GtkWidget *b = gtk_button_new_from_icon_name (arrows[a].icon);
         gchar *keys = gp_keymap_keys_label (keymap, arrows[a].cmd);
         gchar *tip = *keys ? g_strdup_printf ("%s (%s)", _(arrows[a].label), keys)
                            : g_strdup (_(arrows[a].label));
         gtk_actionable_set_action_name (GTK_ACTIONABLE (b), arrows[a].action);
         gtk_widget_set_tooltip_text (b, tip);
         gtk_widget_set_focusable (b, FALSE);
         gtk_box_append (GTK_BOX (sbox), b);
         g_free (tip);
         g_free (keys);
      }
      p->search_count = gtk_label_new ("");
      gtk_widget_add_css_class (p->search_count, "dim-label");
      gtk_label_set_width_chars (GTK_LABEL (p->search_count), 9);
      gtk_widget_set_margin_start (p->search_count, 8);
      gtk_box_append (GTK_BOX (sbox), p->search_count);
      gtk_search_bar_set_child (GTK_SEARCH_BAR (p->search_bar), sbox);
   }
   gtk_search_bar_connect_entry (GTK_SEARCH_BAR (p->search_bar), GTK_EDITABLE (p->search_entry));
   gtk_search_bar_set_show_close_button (GTK_SEARCH_BAR (p->search_bar), TRUE);
   g_signal_connect (p->search_entry, "search-changed", G_CALLBACK (cb_search_changed), p);
   g_signal_connect (p->search_entry, "activate", G_CALLBACK (cb_search_next), p);
   g_signal_connect (p->search_entry, "next-match", G_CALLBACK (cb_search_next), p);
   g_signal_connect (p->search_entry, "previous-match", G_CALLBACK (cb_search_previous), p);
   g_signal_connect (p->search_entry, "stop-search", G_CALLBACK (cb_search_stop), p);
   gtk_box_append (GTK_BOX (right), p->search_bar);

   /* a GtkTextView with line numbers and TAB widths */
   p->text = gtk_source_view_new ();
   gtk_source_buffer_set_highlight_matching_brackets (
      GTK_SOURCE_BUFFER (gtk_text_view_get_buffer (GTK_TEXT_VIEW (p->text))), FALSE);
   gtk_source_buffer_set_style_scheme (
      GTK_SOURCE_BUFFER (gtk_text_view_get_buffer (GTK_TEXT_VIEW (p->text))), NULL);
   gtk_text_buffer_set_enable_undo (gtk_text_view_get_buffer (GTK_TEXT_VIEW (p->text)), FALSE);
   p->buf = gtk_text_view_get_buffer (GTK_TEXT_VIEW (p->text));
   g_signal_connect (p->buf, "changed", G_CALLBACK (cb_buf_changed_count), p);
   gtk_text_view_set_editable (GTK_TEXT_VIEW (p->text), FALSE);
   gtk_text_view_set_cursor_visible (GTK_TEXT_VIEW (p->text), FALSE);
   gtk_text_view_set_monospace (GTK_TEXT_VIEW (p->text), TRUE);
   gtk_text_view_set_left_margin (GTK_TEXT_VIEW (p->text), 8);
   gtk_text_view_set_right_margin (GTK_TEXT_VIEW (p->text), 8);
   gtk_text_view_set_top_margin (GTK_TEXT_VIEW (p->text), 4);
   gtk_widget_add_css_class (p->text, "pager");
   create_tags (p);
   /* the keys: all through the keymap */
   key = gtk_event_controller_key_new ();
   gtk_event_controller_set_propagation_phase (key, GTK_PHASE_CAPTURE);
   g_signal_connect (key, "key-pressed", G_CALLBACK (cb_window_key), p);
   gtk_widget_add_controller (win, key);

   scroll = gtk_scrolled_window_new ();
   gtk_widget_set_vexpand (scroll, TRUE);
   gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroll), p->text);
   p->text_scroll = scroll;
   {
      /* the header row of a table, over the text once it is scrolled */
      GtkWidget *overlay = gtk_overlay_new ();
      GtkAdjustment *adj;

      gtk_widget_set_vexpand (overlay, TRUE);
      gtk_overlay_set_child (GTK_OVERLAY (overlay), scroll);
      p->hdr_view = gtk_text_view_new ();
      p->hdr_buf = gtk_text_view_get_buffer (GTK_TEXT_VIEW (p->hdr_view));
      gtk_text_view_set_editable (GTK_TEXT_VIEW (p->hdr_view), FALSE);
      gtk_text_view_set_cursor_visible (GTK_TEXT_VIEW (p->hdr_view), FALSE);
      gtk_text_view_set_monospace (GTK_TEXT_VIEW (p->hdr_view), TRUE);
      gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (p->hdr_view), GTK_WRAP_NONE);
      gtk_text_view_set_left_margin (GTK_TEXT_VIEW (p->hdr_view), 8);
      gtk_text_view_set_right_margin (GTK_TEXT_VIEW (p->hdr_view), 8);
      gtk_text_view_set_top_margin (GTK_TEXT_VIEW (p->hdr_view), 4);
      gtk_text_view_set_bottom_margin (GTK_TEXT_VIEW (p->hdr_view), 4);
      gtk_widget_add_css_class (p->hdr_view, "pager");
      gtk_widget_add_css_class (p->hdr_view, "csv-pinned");
      p->hdr_scroll = gtk_scrolled_window_new ();
      gtk_widget_add_css_class (p->hdr_scroll, "csv-pinned");
      gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (p->hdr_scroll),
                                      GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
      gtk_scrolled_window_set_propagate_natural_height (GTK_SCROLLED_WINDOW (p->hdr_scroll), TRUE);
      gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (p->hdr_scroll), p->hdr_view);
      gtk_widget_set_valign (p->hdr_scroll, GTK_ALIGN_START);
      gtk_widget_set_can_target (p->hdr_scroll, FALSE);
      gtk_widget_set_visible (p->hdr_scroll, FALSE);
      gtk_overlay_add_overlay (GTK_OVERLAY (overlay), p->hdr_scroll);
      adj = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scroll));
      g_signal_connect (adj, "value-changed", G_CALLBACK (cb_csv_scrolled), p);
      adj = gtk_scrolled_window_get_hadjustment (GTK_SCROLLED_WINDOW (scroll));
      g_signal_connect (adj, "value-changed", G_CALLBACK (cb_csv_scrolled), p);
      gtk_box_append (GTK_BOX (right), overlay);
   }
   gtk_paned_set_end_child (GTK_PANED (p->paned), right);

   /* status bar */
   status = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
   gtk_widget_set_margin_start (status, 8);
   gtk_widget_set_margin_end (status, 8);
   gtk_widget_set_margin_top (status, 3);
   gtk_widget_set_margin_bottom (status, 3);
   p->status_left = gtk_label_new ("");
   gtk_label_set_xalign (GTK_LABEL (p->status_left), 0);
   gtk_label_set_ellipsize (GTK_LABEL (p->status_left), PANGO_ELLIPSIZE_END);
   gtk_widget_set_hexpand (p->status_left, TRUE);
   p->status_right = gtk_label_new ("");
   gtk_label_set_xalign (GTK_LABEL (p->status_right), 1);
   gtk_box_append (GTK_BOX (status), p->status_left);
   gtk_box_append (GTK_BOX (status), p->status_right);
   box = gtk_separator_new (GTK_ORIENTATION_HORIZONTAL);
   gtk_box_append (GTK_BOX (vbox), box);
   gtk_box_append (GTK_BOX (vbox), status);

   /* dropping a file opens it */
   drop = gtk_drop_target_new (GDK_TYPE_FILE_LIST, GDK_ACTION_COPY);
   g_signal_connect (drop, "drop", G_CALLBACK (cb_drop), p);
   gtk_widget_add_controller (win, GTK_EVENT_CONTROLLER (drop));

   /* the settings into the toggles */
#define SET(name, val) g_action_change_state (g_action_map_lookup_action (G_ACTION_MAP (win), name), \
                                              g_variant_new_boolean (val))
   SET ("wrap", p->wrap);
   SET ("ansi", p->ansi);
   SET ("pc98", p->pc98);
   SET ("hidden", p->show_hidden);
   SET ("line-numbers", p->line_numbers);
   SET ("md-auto", p->md_auto);
   SET ("csv-auto", p->csv_auto);
   SET ("csv-header", p->csv_header);
   SET ("csv-rainbow", p->csv_rainbow);
   SET ("csv-shrink", p->csv_shrink);
   g_action_change_state (g_action_map_lookup_action (G_ACTION_MAP (win), "csv-delim"),
                          g_variant_new_string (gp_csv_delim_id (p->csv_delim)));
   g_action_change_state (g_action_map_lookup_action (G_ACTION_MAP (win), "md-dialect"),
                          g_variant_new_string (gp_markdown_dialect_id (p->md_dialect)));
#undef SET
   {
      gchar w[4];
      g_snprintf (w, sizeof w, "%d", CLAMP (p->tab_width, 1, 16));
      g_action_change_state (g_action_map_lookup_action (G_ACTION_MAP (win), "tab-width"),
                             g_variant_new_string (w));
   }
   g_action_change_state (g_action_map_lookup_action (G_ACTION_MAP (win), "theme"),
                          g_variant_new_string (p->theme));
   if (!p->font) p->font = default_font (win);
   apply_font (p);
   update_tags (p);
   {
      gchar *cwd = g_get_current_dir ();
      p->loc = gp_location_new (cwd);
      g_free (cwd);
   }
   p->ready = TRUE;
   apply_theme (p);
   {
      gchar *signal = g_strdup_printf ("notify::%s", theme_property ());
      g_signal_connect (gtk_settings_get_default (), signal, G_CALLBACK (cb_theme_changed), p);
      g_free (signal);
   }
   g_signal_connect (gtk_settings_get_default (), "notify::gtk-theme-name",
                     G_CALLBACK (cb_theme_changed), p);
   g_signal_connect_swapped (win, "map", G_CALLBACK (queue_update_tags), p);

   return p;
}


/******************************************************************************
 *
 *   the application
 *
 ******************************************************************************/
static void
open_window (GtkApplication *app, const gchar *path)
{
   Pager *p = pager_new (app);

   gtk_window_present (GTK_WINDOW (p->win));
   gtk_widget_grab_focus (p->list);
   /* a text file: the focus goes to its text */
   if (path) pager_open_path (p, path);
   else pager_list (p, NULL);
}

static void
cb_activate (GtkApplication *app, gpointer data)
{
   open_window (app, NULL);
}

static void
cb_open (GApplication *app, GFile **files, gint n, const gchar *hint, gpointer data)
{
   gint i;

   for (i = 0; i < n; i++) {
      gchar *path = g_file_get_path (files[i]);
      if (path) open_window (GTK_APPLICATION (app), path);
      g_free (path);
   }
}

static void
act_quit (GSimpleAction *a, GVariant *v, gpointer app)
{
   GList *wins = gtk_application_get_windows (app);

   for (; wins; wins = wins->next) {
      /* close-request saves the settings */
      gtk_window_close (wins->data);
   }
}

static void
cb_startup (GtkApplication *app, gpointer data)
{
   static const GActionEntry app_entries[] = {
      { "quit", act_quit, NULL, NULL, NULL },
   };
   g_action_map_add_action_entries (G_ACTION_MAP (app), app_entries,
                                    G_N_ELEMENTS (app_entries), app);
   /* the keys are the keymap's (keys.ini), not accelerators */
   keymap = gp_keymap_load ();
   assoc = gp_assoc_load ();
}

int
main (int argc, char **argv)
{
   GtkApplication *app;
   int status;

   setlocale (LC_ALL, "");
   bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
   bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
   textdomain (GETTEXT_PACKAGE);
   gtk_source_init ();
   app = gtk_application_new (NULL,
                              G_APPLICATION_HANDLES_OPEN | G_APPLICATION_NON_UNIQUE);
   g_signal_connect (app, "startup", G_CALLBACK (cb_startup), NULL);
   g_signal_connect (app, "activate", G_CALLBACK (cb_activate), NULL);
   g_signal_connect (app, "open", G_CALLBACK (cb_open), NULL);
   status = g_application_run (G_APPLICATION (app), argc, argv);
   g_object_unref (app);
   return status;
}
