/* -*- Mode: C; tab-width: 3; indent-tabs-mode: nil; c-basic-offset: 3 -*- */

/*
 * gpager - a file pager
 * Copyright (C) 2026 shitamo
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * The handling of LHA names and of -lh1- follows the libarchive archiver
 * of GImageView (plugins/archiver/libarchive-ext.c of its GTK4 port).
 */

#include <glib/gi18n.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include <glib/gstdio.h>
#include <archive.h>
#include <archive_entry.h>

#include "lha-lh1.h"
#include "location.h"

#define MAX_ARCHIVE   ((gsize) 2 * 1024 * 1024 * 1024)  /* an archive in one */


/******************************************************************************
 *
 *   GpItem
 *
 ******************************************************************************/
G_DEFINE_FINAL_TYPE (GpItem, gp_item, G_TYPE_OBJECT)

static void
gp_item_finalize (GObject *object)
{
   GpItem *item = GP_ITEM (object);

   g_free (item->name);
   g_free (item->raw);
   g_free (item->name_bytes);
   G_OBJECT_CLASS (gp_item_parent_class)->finalize (object);
}

enum { PROP_0, PROP_MARKED };

static void
gp_item_get_property (GObject *object, guint id, GValue *value, GParamSpec *pspec)
{
   if (id == PROP_MARKED) g_value_set_boolean (value, GP_ITEM (object)->marked);
   else G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
gp_item_set_property (GObject *object, guint id, const GValue *value, GParamSpec *pspec)
{
   if (id == PROP_MARKED) GP_ITEM (object)->marked = g_value_get_boolean (value);
   else G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
gp_item_class_init (GpItemClass *class)
{
   GObjectClass *oc = G_OBJECT_CLASS (class);

   oc->finalize = gp_item_finalize;
   oc->get_property = gp_item_get_property;
   oc->set_property = gp_item_set_property;
   g_object_class_install_property (oc, PROP_MARKED,
      g_param_spec_boolean ("marked", NULL, NULL, FALSE,
                            G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY));
}

void
gp_item_set_marked (GpItem *item, gboolean marked)
{
   if (item->kind == GP_ITEM_PARENT) marked = FALSE;
   if (!item->marked == !marked) return;
   item->marked = marked;
   g_object_notify (G_OBJECT (item), "marked");
}

static void
gp_item_init (GpItem *item)
{
   item->member = -1;
}

static GpItem *
item_new (GpItemKind kind, gchar *name, gchar *raw)
{
   GpItem *item = g_object_new (GP_TYPE_ITEM, NULL);

   item->kind = kind;
   item->name = name;
   item->raw = raw;
   return item;
}


/******************************************************************************
 *
 *   names of archives
 *
 ******************************************************************************/
static const gchar *archive_exts[] = {
   ".zip", ".lzh", ".lha", ".lzs", ".rar", ".7z", ".tar", ".tgz", ".tbz",
   ".tbz2", ".txz", ".tzst", ".tlz", ".taz", ".cab", ".iso", ".cpio",
   ".jar", ".cbz", ".cbr", ".cb7", ".cbt", ".arj", ".xar", ".rpm", ".deb",
   ".ar", ".a", ".warc", ".pak",
   ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tar.lz", ".tar.Z",
   ".tar.lzma", ".tar.lz4",
};

gchar *
gp_archive_stem (const gchar *name)
{
   gsize len = strlen (name), best = 0;
   guint i;

   for (i = 0; i < G_N_ELEMENTS (archive_exts); i++) {
      gsize n = strlen (archive_exts[i]);
      if (len > n && n > best && !g_ascii_strcasecmp (name + len - n, archive_exts[i]))
         best = n;
   }
   if (!best) {
      const gchar *dot = strrchr (name, '.');
      if (dot && dot != name) best = len - (dot - name);
   }
   return g_strndup (name, len - best);
}

gboolean
gp_name_is_archive (const gchar *name)
{
   gsize len = strlen (name);
   guint i;

   for (i = 0; i < G_N_ELEMENTS (archive_exts); i++) {
      gsize n = strlen (archive_exts[i]);
      if (len > n && !g_ascii_strcasecmp (name + len - n, archive_exts[i]))
         return TRUE;
   }
   return FALSE;
}


/******************************************************************************
 *
 *   reading archives (in memory)
 *
 ******************************************************************************/
typedef struct {
   gchar     *raw;          /* the name as it is in the header */
   gboolean   utf8;         /* raw is known to be UTF-8 (a Unicode name) */
   gboolean   dir;
   guint64    size;
   gint64     mtime;
   guint      perm;
   gint       entry;        /* its place in the archive */
} Member;

static void
member_free (Member *m)
{
   g_free (m->raw);
   g_free (m);
}


static struct archive *
open_mem (GBytes *data, gboolean latin1, gboolean raw_format)
{
   struct archive *a = archive_read_new ();
   gsize len;
   gconstpointer buf = g_bytes_get_data (data, &len);

   archive_read_support_filter_all (a);
   if (raw_format) {
      archive_read_support_format_raw (a);
   } else {
      archive_read_support_format_all (a);
   }
   if (latin1) {
      archive_read_set_format_option (a, "lha", "hdrcharset", "ISO-8859-1");
      archive_read_set_format_option (a, "zip", "hdrcharset", "ISO-8859-1");
   }
   if (archive_read_open_memory (a, buf, len) != ARCHIVE_OK) {
      archive_read_free (a);
      return NULL;
   }
   return a;
}


/* the bytes are an archive (not a text that one of the formats takes):
   its format (ARCHIVE_FORMAT_BASE_MASK), else 0 */
static int
is_archive (GBytes *data)
{
   struct archive *a = open_mem (data, FALSE, FALSE);
   struct archive_entry *entry;
   int yes = 0;
   int ret;

   if (!a) return 0;
   ret = archive_read_next_header (a, &entry);
   if (ret == ARCHIVE_OK || ret == ARCHIVE_WARN) {
      int fmt = archive_format (a) & ARCHIVE_FORMAT_BASE_MASK;
      if (fmt != ARCHIVE_FORMAT_MTREE && fmt != ARCHIVE_FORMAT_RAW
          && fmt != ARCHIVE_FORMAT_EMPTY)
         yes = fmt;
   } else if (ret == ARCHIVE_FATAL
              && (archive_format (a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_LHA)
   {
      yes = ARCHIVE_FORMAT_LHA;   /* names not in the system's charset (below) */
   }
   archive_read_free (a);
   return yes;
}


/* an LHA archive whose names are not in the charset of the system (the
   MS-DOS days: Shift_JIS, or EUC-JP of UNIX): libarchive fails on them
   (with no message) unless it is told their charset.  It is told
   Latin-1, which takes any byte, and the bytes are got back from it. */
static gboolean
lha_needs_raw_names (GBytes *data)
{
   struct archive *a = open_mem (data, FALSE, FALSE);
   struct archive_entry *entry;
   gboolean raw = FALSE;
   int ret;

   if (!a) return FALSE;
   while ((ret = archive_read_next_header (a, &entry)) == ARCHIVE_OK
          || ret == ARCHIVE_WARN)
   {
      if ((archive_format (a) & ARCHIVE_FORMAT_BASE_MASK) != ARCHIVE_FORMAT_LHA)
         break;
   }
   if (ret == ARCHIVE_FATAL
       && (archive_format (a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_LHA)
      raw = TRUE;
   archive_read_free (a);
   return raw;
}


/* the name of the entry as its bytes; *utf8: they are UTF-8 for sure */
static gchar *
entry_raw_name (struct archive_entry *entry, gboolean latin1, gboolean *utf8)
{
   const char *name;

   *utf8 = FALSE;
   if (latin1) {
      gchar *bytes;
      name = archive_entry_pathname (entry);
      if (!name) return NULL;
      bytes = g_convert (name, -1, "ISO-8859-1", "UTF-8", NULL, NULL, NULL);
      if (bytes) return bytes;
      *utf8 = TRUE;           /* not from the header: a Unicode name */
      return g_strdup (name);
   }

   name = archive_entry_pathname_utf8 (entry);
   if (name && g_utf8_validate (name, -1, NULL)) {
      /* a Unicode name, or bytes that are UTF-8 anyway */
      const char *mbs = archive_entry_pathname (entry);
      *utf8 = !mbs || strcmp (mbs, name);
      return g_strdup (name);
   }
   name = archive_entry_pathname (entry);
   return name ? g_strdup (name) : NULL;
}


/* the members of an archive; NULL if it cannot be read at all */
static GPtrArray *
read_members (GBytes *data, gboolean latin1, gchar **format, GError **error)
{
   struct archive *a = open_mem (data, latin1, FALSE);
   struct archive_entry *entry;
   GPtrArray *members;
   gint n = 0;
   int ret;

   if (!a) {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                   _("This archive cannot be read"));
      return NULL;
   }

   members = g_ptr_array_new_with_free_func ((GDestroyNotify) member_free);
   while ((ret = archive_read_next_header (a, &entry)) == ARCHIVE_OK
          || ret == ARCHIVE_WARN)
   {
      mode_t type = archive_entry_filetype (entry);
      Member *m;
      gboolean utf8;
      gchar *raw;

      if (!*format && archive_format_name (a))
         *format = g_strdup (archive_format_name (a));
      n++;
      if (type != AE_IFREG && type != AE_IFDIR) continue;
      raw = entry_raw_name (entry, latin1, &utf8);
      if (!raw || !*raw) {
         g_free (raw);
         continue;
      }
      m = g_new0 (Member, 1);
      m->raw = raw;
      m->utf8 = utf8;
      m->dir = type == AE_IFDIR;
      m->size = archive_entry_size_is_set (entry) ? archive_entry_size (entry) : 0;
      m->mtime = archive_entry_mtime_is_set (entry) ? archive_entry_mtime (entry) : 0;
      m->perm = archive_entry_perm (entry) & 07777;
      m->entry = n - 1;
      g_ptr_array_add (members, m);
   }
   if (ret != ARCHIVE_EOF && members->len == 0) {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, _("Cannot read the archive: %s"),
                   archive_error_string (a) ? archive_error_string (a) : "?");
      g_ptr_array_unref (members);
      members = NULL;
   } else if (ret != ARCHIVE_EOF) {
      g_warning ("libarchive: %s", archive_error_string (a) ? archive_error_string (a) : "?");
   }
   archive_read_free (a);
   return members;
}


/* the data of the n-th entry (at most max bytes) */
static GBytes *
read_entry (GBytes *data, gboolean latin1, gint n, gsize max,
            gboolean *truncated, GError **error)
{
   struct archive *a = open_mem (data, latin1, FALSE);
   struct archive_entry *entry;
   GBytes *result = NULL;
   gint i = 0;
   int ret;

   *truncated = FALSE;
   if (!a) {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, _("Cannot read the archive"));
      return NULL;
   }

   while ((ret = archive_read_next_header (a, &entry)) == ARCHIVE_OK
          || ret == ARCHIVE_WARN)
   {
      if (i++ < n) continue;

      if (archive_entry_is_encrypted (entry)) {
         g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                      _("Encrypted, cannot be read"));
         break;
      }

      /* -lh1- of LHarc 1.x, which libarchive does not unpack */
      if ((archive_format (a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_LHA) {
         gsize len;
         const guchar *buf = g_bytes_get_data (data, &len);
         GimvLhaMember m;
         la_int64_t pos = archive_read_header_position (a);

         if (pos >= 0 && gimv_lha_member (buf, len, pos, &m)
             && !strcmp (m.method, "-lh1-"))
         {
            guchar *out;
            if (m.original > MAX_ARCHIVE) {
               g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, _("Too large"));
               break;
            }
            out = g_try_malloc (MAX (m.original, 1));
            if (!out) {
               g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, _("Out of memory"));
               break;
            }
            if (!gimv_lh1_decode (buf + m.data, m.packed, out, m.original)) {
               g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                            _("The -lh1- data ends too early"));
               g_free (out);
               break;
            }
            if (m.has_crc && gimv_lha_crc16 (out, m.original) != m.crc)
               g_warning ("lha: CRC error");
            if (m.original > max) {
               *truncated = TRUE;
               result = g_bytes_new_take (g_realloc (out, MAX (max, 1)), max);
            } else {
               result = g_bytes_new_take (out, m.original);
            }
            break;
         }
      }

      {
         GByteArray *buf = g_byte_array_new ();
         guchar chunk[65536];
         la_ssize_t r;

         while ((r = archive_read_data (a, chunk, sizeof (chunk))) > 0) {
            if (buf->len + (gsize) r > max) {
               g_byte_array_append (buf, chunk, max - buf->len);
               *truncated = TRUE;
               break;
            }
            g_byte_array_append (buf, chunk, r);
         }
         if (r < 0) {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, _("Cannot extract: %s"),
                         archive_error_string (a) ? archive_error_string (a) : "?");
            g_byte_array_unref (buf);
         } else {
            result = g_byte_array_free_to_bytes (buf);
         }
      }
      break;
   }
   if (!result && error && !*error)
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, _("Not found in the archive"));

   archive_read_free (a);
   return result;
}


/* compressors (not uuencode: a text with uuencoded lines stays a text) */
static gboolean
packed_by (int filter)
{
   switch (filter) {
   case ARCHIVE_FILTER_GZIP:  case ARCHIVE_FILTER_BZIP2:
   case ARCHIVE_FILTER_XZ:    case ARCHIVE_FILTER_LZMA:
   case ARCHIVE_FILTER_ZSTD:  case ARCHIVE_FILTER_COMPRESS:
   case ARCHIVE_FILTER_LZIP:  case ARCHIVE_FILTER_LZ4:
   case ARCHIVE_FILTER_LZOP:
      return TRUE;
   default:
      return FALSE;
   }
}


/* the magic numbers of those */
static gboolean
looks_packed (GBytes *data)
{
   gsize len;
   const guchar *p = g_bytes_get_data (data, &len);

   if (len < 4) return FALSE;
   return (p[0] == 0x1f && (p[1] == 0x8b || p[1] == 0x9d))
          || !memcmp (p, "BZh", 3) || (len >= 6 && !memcmp (p, "\xfd" "7zXZ", 5))
          || !memcmp (p, "\x28\xb5\x2f\xfd", 4) || !memcmp (p, "LZIP", 4)
          || !memcmp (p, "\x04\x22\x4d\x18", 4) || !memcmp (p, "\x89LZO", 4)
          || (p[0] == 0x5d && p[1] == 0x00 && p[2] == 0x00);
}


/* a file packed by gzip, bzip2, xz ... by itself: unpacked; else NULL */
static GBytes *
unpack_single (GBytes *data, gsize max, gboolean *truncated)
{
   struct archive *a;
   struct archive_entry *entry;
   GByteArray *buf;
   guchar chunk[65536];
   la_ssize_t r;

   if (g_bytes_get_size (data) < 4) return NULL;
   a = open_mem (data, FALSE, TRUE);
   if (!a) return NULL;
   if (archive_read_next_header (a, &entry) != ARCHIVE_OK
       || !packed_by (archive_filter_code (a, 0)))
   {
      archive_read_free (a);
      return NULL;
   }
   buf = g_byte_array_new ();
   while ((r = archive_read_data (a, chunk, sizeof (chunk))) > 0) {
      if (buf->len + (gsize) r > max) {
         g_byte_array_append (buf, chunk, max - buf->len);
         *truncated = TRUE;
         break;
      }
      g_byte_array_append (buf, chunk, r);
   }
   archive_read_free (a);
   if (r < 0 && buf->len == 0) {
      g_byte_array_unref (buf);
      return NULL;
   }
   return g_byte_array_free_to_bytes (buf);
}


/******************************************************************************
 *
 *   the location
 *
 ******************************************************************************/
typedef struct {
   /* the file system: the directory (raw bytes) */
   gchar      *dir;

   /* an archive */
   GBytes     *data;
   gchar      *title;       /* its name, for showing */
   gchar      *format;
   gboolean    latin1;
   GPtrArray  *members;
   gchar     **paths;       /* the names of members, for showing, cleaned */
   GpEncoding *used;        /* the charsets they were read in */
   gchar      *subdir;      /* where in it: "" or "a/b" (for showing) */
} Level;

struct _GpLocation {
   GPtrArray *levels;       /* Level: the first one is the file system */
};

static void
level_free (Level *l)
{
   g_free (l->dir);
   if (l->data) g_bytes_unref (l->data);
   g_free (l->title);
   g_free (l->format);
   if (l->members) g_ptr_array_unref (l->members);
   g_strfreev (l->paths);
   g_free (l->used);
   g_free (l->subdir);
   g_free (l);
}

static Level *
top (GpLocation *loc)
{
   return g_ptr_array_index (loc->levels, loc->levels->len - 1);
}


GpLocation *
gp_location_new (const gchar *dir)
{
   GpLocation *loc = g_new0 (GpLocation, 1);
   Level *l = g_new0 (Level, 1);

   l->dir = g_canonicalize_filename (dir, NULL);
   loc->levels = g_ptr_array_new_with_free_func ((GDestroyNotify) level_free);
   g_ptr_array_add (loc->levels, l);
   return loc;
}

void
gp_location_free (GpLocation *loc)
{
   if (!loc) return;
   g_ptr_array_unref (loc->levels);
   g_free (loc);
}

gboolean
gp_location_in_archive (GpLocation *loc)
{
   return loc->levels->len > 1;
}

const gchar *
gp_location_fs_dir (GpLocation *loc)
{
   Level *l = g_ptr_array_index (loc->levels, 0);
   return l->dir;
}

const gchar *
gp_location_format (GpLocation *loc)
{
   return gp_location_in_archive (loc) ? top (loc)->format : NULL;
}


/* a path of the file system for showing: each part decoded by itself */
gchar *
gp_display_fs_path (const gchar *path)
{
   gchar **parts = g_strsplit (path, "/", -1), *result;
   guint i;

   for (i = 0; parts[i]; i++) {
      gchar *s = gp_name_to_utf8 (parts[i], -1, GP_ENC_AUTO, FALSE, NULL);
      g_free (parts[i]);
      parts[i] = s;
   }
   result = g_strjoinv ("/", parts);
   g_strfreev (parts);
   return result;
}


gchar *
gp_location_display_path (GpLocation *loc)
{
   GString *s = g_string_new (NULL);
   guint i;

   for (i = 0; i < loc->levels->len; i++) {
      Level *l = g_ptr_array_index (loc->levels, i);
      if (i == 0) {
         gchar *d = gp_display_fs_path (l->dir);
         g_string_append (s, d);
         g_free (d);
      } else {
         g_string_append (s, l->title);
         if (*l->subdir) {
            g_string_append_c (s, '/');
            g_string_append (s, l->subdir);
         }
      }
      if (s->len == 0 || s->str[s->len - 1] != '/') g_string_append_c (s, '/');
   }
   return g_string_free (s, FALSE);
}


static gint
compare_items (gconstpointer a, gconstpointer b, gpointer data)
{
   GpItem *x = (GpItem *) a, *y = (GpItem *) b;
   gchar *kx, *ky;
   gint r;

   if (x->kind != y->kind) return x->kind - y->kind;
   kx = g_utf8_collate_key_for_filename (x->name, -1);
   ky = g_utf8_collate_key_for_filename (y->name, -1);
   r = strcmp (kx, ky);
   g_free (kx);
   g_free (ky);
   return r;
}


/* the name of an archive's member for showing: "/" separators (MS-DOS
   used "\"), no "./" or "/" in front, no ".." */
static gchar *
clean_path (gchar *path)
{
   gchar **parts, **p, *result;
   GPtrArray *keep = g_ptr_array_new ();

   g_strdelimit (path, "\\", '/');
   parts = g_strsplit (path, "/", -1);
   g_free (path);
   for (p = parts; *p; p++) {
      if (!**p || !strcmp (*p, ".") || !strcmp (*p, "..")) continue;
      g_ptr_array_add (keep, *p);
   }
   g_ptr_array_add (keep, NULL);
   result = g_strjoinv ("/", (gchar **) keep->pdata);
   g_ptr_array_free (keep, TRUE);
   g_strfreev (parts);
   return result;
}


/* how the name was read; bytes: the name as it is */
static void
set_name_enc (GpItem *item, GpEncoding used, gboolean forced, const gchar *bytes)
{
   /* a name of ASCII (in an archive, in a path that is not) is as it is */
   if (used != GP_ENC_AUTO && g_str_is_ascii (item->name)) {
      item->name_enc = GP_ENC_UTF8;
      return;
   }
   item->name_enc = used;
   item->name_forced = forced && used != GP_ENC_AUTO;
   if (used != GP_ENC_UTF8 || (forced && !g_utf8_validate (bytes, -1, NULL)))
      item->name_bytes = gp_escape_bytes (bytes, -1);
}


/* the names of the members for showing (l->paths, l->used), in one charset
   for all of them */
static void
decode_paths (Level *l, GpEncoding name_enc, gboolean forced)
{
   GPtrArray *raws = g_ptr_array_new ();
   GpEncoding hint = name_enc;
   guint i;

   if (!forced) {
      for (i = 0; i < l->members->len; i++) {
         Member *m = g_ptr_array_index (l->members, i);
         if (!m->utf8) g_ptr_array_add (raws, m->raw);
      }
      hint = gp_guess_names (raws);
   }
   g_ptr_array_free (raws, TRUE);

   g_strfreev (l->paths);
   g_free (l->used);
   l->paths = g_new0 (gchar *, l->members->len + 1);
   l->used = g_new0 (GpEncoding, l->members->len + 1);

   for (i = 0; i < l->members->len; i++) {
      Member *m = g_ptr_array_index (l->members, i);
      GpEncoding used = GP_ENC_UTF8;
      gchar *path;

      if (m->utf8 && !(forced && name_enc != GP_ENC_UTF8))
         path = g_strdup (m->raw);
      else
         path = gp_name_to_utf8 (m->raw, -1, hint, forced, &used);
      l->paths[i] = clean_path (path);
      l->used[i] = used;
   }
}


static void
list_archive (Level *l, GListStore *store, GpEncoding name_enc, gboolean forced)
{
   GHashTable *dirs = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
   gsize prefix_len = strlen (l->subdir);
   guint i;

   decode_paths (l, name_enc, forced);

   for (i = 0; i < l->members->len; i++) {
      Member *m = g_ptr_array_index (l->members, i);
      GpEncoding used = l->used[i];
      gchar *path = l->paths[i], *rest, *slash;

      if (!*path) continue;

      /* in the directory shown? */
      if (prefix_len) {
         if (strncmp (path, l->subdir, prefix_len) || path[prefix_len] != '/')
            continue;
         rest = path + prefix_len + 1;
      } else {
         rest = path;
      }
      if (!*rest) continue;

      slash = strchr (rest, '/');
      if (slash || m->dir) {
         gchar *name = slash ? g_strndup (rest, slash - rest) : g_strdup (rest);
         GpItem *item;
         if (g_hash_table_contains (dirs, name)) {
            g_free (name);
            continue;
         }
         g_hash_table_add (dirs, g_strdup (name));
         item = item_new (GP_ITEM_DIR, name, g_strndup (path, (slash ? slash : rest + strlen (rest)) - path));
         set_name_enc (item, used, forced, m->raw);
         if (!slash) item->mtime = m->mtime;
         g_list_store_insert_sorted (store, item, compare_items, NULL);
         g_object_unref (item);
      } else {
         GpItem *item = item_new (GP_ITEM_FILE, g_strdup (rest), g_strdup (path));
         item->size = m->size;
         item->mtime = m->mtime;
         set_name_enc (item, used, forced, m->raw);
         item->archive = gp_name_is_archive (rest);
         item->member = i;
         g_list_store_insert_sorted (store, item, compare_items, NULL);
         g_object_unref (item);
      }
   }
   g_hash_table_destroy (dirs);
}


static void
list_dir (Level *l, GListStore *store, GpEncoding name_enc, gboolean forced,
          gboolean show_hidden)
{
   GDir *dir = g_dir_open (l->dir, 0, NULL);
   GPtrArray *names = g_ptr_array_new_with_free_func (g_free);
   GpEncoding hint = name_enc;
   const gchar *name;
   guint i;

   if (!dir) return;
   while ((name = g_dir_read_name (dir))) {
      if (!show_hidden && name[0] == '.') continue;
      g_ptr_array_add (names, g_strdup (name));
   }
   g_dir_close (dir);

   if (!forced) hint = gp_guess_names (names);

   for (i = 0; i < names->len; i++) {
      const gchar *raw = g_ptr_array_index (names, i);
      gchar *path = g_build_filename (l->dir, raw, NULL);
      GStatBuf st;
      GpItem *item;
      GpEncoding used;
      gchar *shown = gp_name_to_utf8 (raw, -1, hint, forced, &used);

      if (g_stat (path, &st) == 0 && S_ISDIR (st.st_mode)) {
         item = item_new (GP_ITEM_DIR, shown, g_strdup (raw));
         item->mtime = st.st_mtime;
      } else {
         item = item_new (GP_ITEM_FILE, shown, g_strdup (raw));
         if (g_stat (path, &st) == 0) {
            item->size = st.st_size;
            item->mtime = st.st_mtime;
         }
         item->archive = gp_name_is_archive (raw);
      }
      set_name_enc (item, used, forced, raw);
      g_list_store_insert_sorted (store, item, compare_items, NULL);
      g_object_unref (item);
      g_free (path);
   }
   g_ptr_array_unref (names);
}


void
gp_location_list (GpLocation *loc, GListStore *store, GpEncoding name_enc,
                  gboolean forced, gboolean show_hidden)
{
   Level *l = top (loc);

   g_list_store_remove_all (store);

   if (l->data)
      list_archive (l, store, name_enc, forced);
   else
      list_dir (l, store, name_enc, forced, show_hidden);

   if (gp_location_in_archive (loc) || strcmp (l->dir, "/")) {
      GpItem *up = item_new (GP_ITEM_PARENT, g_strdup (".."), g_strdup (".."));
      g_list_store_insert (store, 0, up);
      g_object_unref (up);
   }
}


/* the whole of a file of the file system (mapped, not read) */
static GBytes *
map_file (const gchar *path, GError **error)
{
   GMappedFile *map = g_mapped_file_new (path, FALSE, error);
   GBytes *bytes;

   if (!map) return NULL;
   bytes = g_mapped_file_get_bytes (map);
   g_mapped_file_unref (map);
   return bytes;
}


static GBytes *
item_data (GpLocation *loc, GpItem *item, gsize max, gboolean *truncated,
           GError **error)
{
   Level *l = top (loc);

   *truncated = FALSE;
   if (l->data) {
      Member *m;
      g_return_val_if_fail (item->member >= 0 && (guint) item->member < l->members->len, NULL);
      m = g_ptr_array_index (l->members, item->member);
      return read_entry (l->data, l->latin1, m->entry, max, truncated, error);
   } else {
      gchar *path = g_build_filename (l->dir, item->raw, NULL);
      GBytes *bytes = map_file (path, error);
      g_free (path);
      if (bytes && g_bytes_get_size (bytes) > max) {
         GBytes *part = g_bytes_new_from_bytes (bytes, 0, max);
         g_bytes_unref (bytes);
         *truncated = TRUE;
         return part;
      }
      return bytes;
   }
}


/* a level of an archive (of the format is_archive () said) */
static Level *
level_open (GBytes *data, const gchar *title, int format, GError **error)
{
   Level *nl;

   nl = g_new0 (Level, 1);
   nl->data = g_bytes_ref (data);
   nl->title = g_strdup (title);
   nl->subdir = g_strdup ("");
   /* ZIP: libarchive reads names without the UTF-8 flag as CP437; they
      are read as Latin-1 to get their bytes back */
   nl->latin1 = format == ARCHIVE_FORMAT_ZIP || lha_needs_raw_names (data);
   nl->members = read_members (data, nl->latin1, &nl->format, error);
   if (!nl->members) {
      level_free (nl);
      return NULL;
   }
   if (format == ARCHIVE_FORMAT_ZIP) {
      /* names with the UTF-8 flag are UTF-8 whatever it is told: those
         read alike both ways */
      gchar *fmt = NULL;
      GPtrArray *plain = read_members (data, FALSE, &fmt, NULL);
      guint i;
      for (i = 0; plain && plain->len == nl->members->len && i < plain->len; i++) {
         Member *m = g_ptr_array_index (nl->members, i);
         Member *u = g_ptr_array_index (plain, i);
         gchar *as_latin1;
         if (m->utf8) continue;
         as_latin1 = g_convert (m->raw, -1, "UTF-8", "ISO-8859-1", NULL, NULL, NULL);
         if (as_latin1 && !strcmp (as_latin1, u->raw)) {
            g_free (m->raw);
            m->raw = g_strdup (u->raw);
            m->utf8 = TRUE;
         }
         g_free (as_latin1);
      }
      if (plain) g_ptr_array_unref (plain);
      g_free (fmt);
   }
   return nl;
}


gboolean
gp_location_enter (GpLocation *loc, GpItem *item, GError **error)
{
   Level *l = top (loc), *nl;
   GBytes *data;
   gboolean truncated;
   int format;

   if (item->kind == GP_ITEM_PARENT) {
      if (!gp_location_up (loc, NULL)) {
         g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, _("There is nothing above this"));
         return FALSE;
      }
      return TRUE;
   }

   if (item->kind == GP_ITEM_DIR) {
      if (l->data) {
         g_free (l->subdir);
         l->subdir = g_strdup (item->raw);
      } else {
         gchar *path = g_build_filename (l->dir, item->raw, NULL);
         if (g_access (path, R_OK | X_OK) != 0) {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                         _("Cannot open the directory"));
            g_free (path);
            return FALSE;
         }
         g_free (l->dir);
         l->dir = path;
      }
      return TRUE;
   }

   /* an archive? */
   data = item_data (loc, item, MAX_ARCHIVE, &truncated, error);
   if (!data) return FALSE;
   if (truncated || !(format = is_archive (data))) {
      g_bytes_unref (data);
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED, _("Not an archive"));
      return FALSE;
   }

   nl = level_open (data, item->name, format, error);
   g_bytes_unref (data);
   if (!nl) return FALSE;
   g_ptr_array_add (loc->levels, nl);
   return TRUE;
}


gboolean
gp_location_up (GpLocation *loc, gchar **came_from)
{
   Level *l = top (loc);

   if (came_from) *came_from = NULL;

   if (l->data) {
      if (*l->subdir) {
         gchar *slash = strrchr (l->subdir, '/');
         if (came_from) *came_from = g_strdup (slash ? slash + 1 : l->subdir);
         if (slash) *slash = '\0';
         else l->subdir[0] = '\0';
      } else {
         if (came_from) *came_from = g_strdup (l->title);
         g_ptr_array_remove_index (loc->levels, loc->levels->len - 1);
      }
      return TRUE;
   }

   if (!strcmp (l->dir, "/")) return FALSE;
   {
      gchar *base = g_path_get_basename (l->dir);
      gchar *parent = g_path_get_dirname (l->dir);
      if (came_from) *came_from = gp_name_to_utf8 (base, -1, GP_ENC_AUTO, FALSE, NULL);
      g_free (base);
      g_free (l->dir);
      l->dir = parent;
   }
   return TRUE;
}


GBytes *
gp_location_read (GpLocation *loc, GpItem *item, gsize max, gboolean *truncated,
                  GError **error)
{
   GBytes *data, *unpacked;
   gboolean t = FALSE;

   g_return_val_if_fail (item->kind == GP_ITEM_FILE, NULL);

   *truncated = FALSE;
   data = item_data (loc, item, max, &t, error);
   if (!data) return NULL;
   if (looks_packed (data)) {
      /* all of it to unpack (then max of what it unpacks to) */
      if (t) {
         GBytes *all = item_data (loc, item, MAX_ARCHIVE, &t, NULL);
         if (all) {
            g_bytes_unref (data);
            data = all;
         }
      }
      unpacked = unpack_single (data, max, truncated);
      if (unpacked) {
         g_bytes_unref (data);
         return unpacked;
      }
   }
   *truncated = t;
   return data;
}


/******************************************************************************
 *
 *   extracting
 *
 ******************************************************************************/
typedef struct {
   gint      entry;       /* its place in the archive */
   gchar    *rel;         /* where to, under the destination (UTF-8) */
   gboolean  dir;
   gint64    mtime;
   guint     perm;
} PlanEntry;

typedef struct {
   GBytes    *data;       /* the archive */
   gboolean   latin1;
   GArray    *entries;    /* PlanEntry, by entry */
} PlanSource;

struct _GpExtractPlan {
   GPtrArray *sources;
   gchar     *dest;
   guint      n_files;
};

static void
plan_source_free (PlanSource *src)
{
   guint i;

   for (i = 0; i < src->entries->len; i++)
      g_free (g_array_index (src->entries, PlanEntry, i).rel);
   g_array_unref (src->entries);
   g_bytes_unref (src->data);
   g_free (src);
}

void
gp_extract_plan_free (GpExtractPlan *plan)
{
   if (!plan) return;
   g_ptr_array_unref (plan->sources);
   g_free (plan->dest);
   g_free (plan);
}

const gchar *gp_extract_plan_dest    (GpExtractPlan *plan) { return plan->dest; }
guint        gp_extract_plan_n_files (GpExtractPlan *plan) { return plan->n_files; }

static PlanSource *
plan_source (GpExtractPlan *plan, Level *l)
{
   guint i;
   PlanSource *src;

   for (i = 0; i < plan->sources->len; i++) {
      src = g_ptr_array_index (plan->sources, i);
      if (src->data == l->data) return src;
   }
   src = g_new0 (PlanSource, 1);
   src->data = g_bytes_ref (l->data);
   src->latin1 = l->latin1;
   src->entries = g_array_new (FALSE, FALSE, sizeof (PlanEntry));
   g_ptr_array_add (plan->sources, src);
   return src;
}

static void
plan_add (GpExtractPlan *plan, Level *l, guint i, const gchar *rel)
{
   Member *m = g_ptr_array_index (l->members, i);
   PlanSource *src = plan_source (plan, l);
   PlanEntry e = { m->entry, g_strdup (rel), m->dir, m->mtime, m->perm };

   if (!*rel) {
      g_free (e.rel);
      return;
   }
   g_array_append_val (src->entries, e);
   if (!m->dir) plan->n_files++;
}

/* all of an archive (a level of it), under prefix */
static void
plan_add_all (GpExtractPlan *plan, Level *l, const gchar *prefix)
{
   guint i;

   for (i = 0; i < l->members->len; i++) {
      gchar *rel = *prefix ? g_build_filename (prefix, l->paths[i], NULL)
                           : g_strdup (l->paths[i]);
      if (*l->paths[i]) plan_add (plan, l, i, rel);
      g_free (rel);
   }
}

static gint
compare_entries (gconstpointer a, gconstpointer b)
{
   return ((const PlanEntry *) a)->entry - ((const PlanEntry *) b)->entry;
}

/* an item that is an archive, opened (NULL if it is not one) */
static Level *
open_item_archive (GpLocation *loc, GpItem *item, GpEncoding name_enc, gboolean forced)
{
   gboolean truncated = FALSE;
   GBytes *data = item_data (loc, item, MAX_ARCHIVE, &truncated, NULL);
   Level *l = NULL;
   int format;

   if (!data) return NULL;
   if (!truncated && (format = is_archive (data)))
      l = level_open (data, item->name, format, NULL);
   g_bytes_unref (data);
   if (l) decode_paths (l, name_enc, forced);
   return l;
}

GpExtractPlan *
gp_extract_plan_new (GpLocation *loc, GPtrArray *items, GpEncoding name_enc,
                     gboolean forced, GError **error)
{
   GpExtractPlan *plan = g_new0 (GpExtractPlan, 1);
   Level *l = top (loc);
   gsize sub_len = l->data ? strlen (l->subdir) : 0;
   guint n_items = 0, i, j;
   GpItem *only_archive = NULL;

   plan->sources = g_ptr_array_new_with_free_func ((GDestroyNotify) plan_source_free);
   for (i = 0; i < items->len; i++)
      if (((GpItem *) g_ptr_array_index (items, i))->kind != GP_ITEM_PARENT) n_items++;

   for (i = 0; i < items->len; i++) {
      GpItem *item = g_ptr_array_index (items, i);

      if (item->kind == GP_ITEM_PARENT) continue;

      /* a directory in the archive: what is in it, as it is */
      if (item->kind == GP_ITEM_DIR && l->data) {
         gsize len = strlen (item->raw);
         for (j = 0; j < l->members->len; j++) {
            const gchar *path = l->paths[j];
            if (strncmp (path, item->raw, len) || (path[len] && path[len] != '/')) continue;
            plan_add (plan, l, j, path + (sub_len ? sub_len + 1 : 0));
         }
         continue;
      }
      if (item->kind != GP_ITEM_FILE) continue;   /* a directory of the disk */

      /* an archive: all of it (in a directory of its name, if more than
         one thing is extracted) */
      if (item->archive || !l->data) {
         Level *a = open_item_archive (loc, item, name_enc, forced);
         if (a) {
            gchar *stem = gp_archive_stem (item->name);
            plan_add_all (plan, a, n_items > 1 ? stem : "");
            if (n_items == 1) only_archive = item;
            g_free (stem);
            level_free (a);
            continue;
         }
         if (!l->data) continue;           /* not an archive, on the disk */
      }

      /* a member */
      plan_add (plan, l, item->member, l->paths[item->member] + (sub_len ? sub_len + 1 : 0));
   }

   for (i = 0; i < plan->sources->len; i++) {
      PlanSource *src = g_ptr_array_index (plan->sources, i);
      g_array_sort (src->entries, compare_entries);
   }

   if (!plan->n_files) {
      g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                   l->data ? _("There are no files to extract")
                           : _("No archive in the selection (select an archive file)"));
      gp_extract_plan_free (plan);
      return NULL;
   }

   /* where to: next to the archive on the disk, a directory of its name */
   {
      const gchar *fs = gp_location_fs_dir (loc);
      gchar *stem = NULL;
      if (only_archive)
         stem = gp_archive_stem (l->data ? only_archive->name : only_archive->raw);
      else if (l->data)
         stem = gp_archive_stem (l->title);
      plan->dest = stem ? g_build_filename (fs, stem, NULL) : g_strdup (fs);
      g_free (stem);
   }
   return plan;
}

guint
gp_extract_plan_existing (GpExtractPlan *plan, const gchar *dest)
{
   guint i, j, n = 0;

   for (i = 0; i < plan->sources->len; i++) {
      PlanSource *src = g_ptr_array_index (plan->sources, i);
      for (j = 0; j < src->entries->len; j++) {
         PlanEntry *e = &g_array_index (src->entries, PlanEntry, j);
         gchar *path;
         if (e->dir) continue;
         path = g_build_filename (dest, e->rel, NULL);
         if (g_file_test (path, G_FILE_TEST_EXISTS)) n++;
         g_free (path);
      }
   }
   return n;
}


/* the data of the entry the archive is at, into a file */
static gboolean
write_entry (struct archive *a, GBytes *data, const gchar *path, guint perm,
             GCancellable *cancellable, GError **error)
{
   int fd = g_open (path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
   gboolean ok = TRUE;

   if (fd < 0) {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno), "%s", g_strerror (errno));
      return FALSE;
   }

   /* -lh1-: libarchive does not unpack it */
   if ((archive_format (a) & ARCHIVE_FORMAT_BASE_MASK) == ARCHIVE_FORMAT_LHA) {
      gsize len;
      const guchar *buf = g_bytes_get_data (data, &len);
      GimvLhaMember m;
      la_int64_t pos = archive_read_header_position (a);

      if (pos >= 0 && gimv_lha_member (buf, len, pos, &m) && !strcmp (m.method, "-lh1-")) {
         guchar *out = g_try_malloc (MAX (m.original, 1));
         if (!out || !gimv_lh1_decode (buf + m.data, m.packed, out, m.original)) {
            g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, _("Cannot extract -lh1-"));
            ok = FALSE;
         } else if (write (fd, out, m.original) != (gssize) m.original) {
            g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno), "%s", g_strerror (errno));
            ok = FALSE;
         }
         g_free (out);
         close (fd);
         if (ok && perm) g_chmod (path, (perm & 0755) | 0600);
         return ok;
      }
   }

   for (;;) {
      guchar chunk[65536];
      la_ssize_t r = archive_read_data (a, chunk, sizeof (chunk));
      if (r == 0) break;
      if (r < 0) {
         g_set_error (error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s",
                      archive_error_string (a) ? archive_error_string (a) : _("Cannot extract"));
         ok = FALSE;
         break;
      }
      if (write (fd, chunk, r) != r) {
         g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno), "%s", g_strerror (errno));
         ok = FALSE;
         break;
      }
      if (g_cancellable_set_error_if_cancelled (cancellable, error)) {
         ok = FALSE;
         break;
      }
   }
   close (fd);
   if (ok && perm) g_chmod (path, (perm & 0755) | 0600);
   return ok;
}

static void
set_mtime (const gchar *path, gint64 mtime)
{
   struct timeval tv[2];

   if (mtime <= 0) return;
   tv[0].tv_sec = tv[1].tv_sec = mtime;
   tv[0].tv_usec = tv[1].tv_usec = 0;
   utimes (path, tv);
}

gboolean
gp_extract_plan_run (GpExtractPlan *plan, const gchar *dest, gboolean overwrite,
                     GpExtractProgress progress, gpointer data,
                     GCancellable *cancellable, guint *n_written, guint *n_skipped,
                     GString *failed)
{
   guint done = 0, i;
   GPtrArray *dirs = g_ptr_array_new_with_free_func (g_free);    /* their times last */
   GArray *dir_times = g_array_new (FALSE, FALSE, sizeof (gint64));

   *n_written = *n_skipped = 0;
   if (g_mkdir_with_parents (dest, 0755) != 0) {
      g_string_append_printf (failed, "%s: %s\n", dest, g_strerror (errno));
      g_ptr_array_unref (dirs);
      g_array_unref (dir_times);
      return TRUE;
   }

   for (i = 0; i < plan->sources->len; i++) {
      PlanSource *src = g_ptr_array_index (plan->sources, i);
      struct archive *a = open_mem (src->data, src->latin1, FALSE);
      struct archive_entry *entry;
      guint next = 0;
      gint n = 0;
      int ret;

      if (!a) {
         g_string_append (failed, _("Cannot open the archive\n"));
         continue;
      }
      while (next < src->entries->len
             && ((ret = archive_read_next_header (a, &entry)) == ARCHIVE_OK || ret == ARCHIVE_WARN))
      {
         gint here = n++;

         while (next < src->entries->len
                && g_array_index (src->entries, PlanEntry, next).entry == here)
         {
            PlanEntry *e = &g_array_index (src->entries, PlanEntry, next++);
            gchar *path = g_build_filename (dest, e->rel, NULL);
            gchar *parent = g_path_get_dirname (path);
            GError *error = NULL;

            if (g_cancellable_is_cancelled (cancellable)) {
               g_free (path);
               g_free (parent);
               archive_read_free (a);
               g_ptr_array_unref (dirs);
               g_array_unref (dir_times);
               return FALSE;
            }

            if (e->dir) {
               g_mkdir_with_parents (path, 0755);
               g_ptr_array_add (dirs, g_strdup (path));
               g_array_append_val (dir_times, e->mtime);
            } else {
               if (progress) progress (done, plan->n_files, e->rel, data);
               done++;
               g_mkdir_with_parents (parent, 0755);
               if (!overwrite && g_file_test (path, G_FILE_TEST_EXISTS)) {
                  (*n_skipped)++;
               } else if (archive_entry_is_encrypted (entry)) {
                  g_string_append_printf (failed, _("%s: encrypted, cannot be extracted\n"), e->rel);
               } else if (write_entry (a, src->data, path, e->perm, cancellable, &error)) {
                  set_mtime (path, e->mtime);
                  (*n_written)++;
               } else if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
                  g_unlink (path);            /* not half of it */
                  g_clear_error (&error);
                  g_free (path);
                  g_free (parent);
                  archive_read_free (a);
                  g_ptr_array_unref (dirs);
                  g_array_unref (dir_times);
                  return FALSE;
               } else {
                  g_string_append_printf (failed, "%s: %s\n", e->rel, error->message);
               }
               g_clear_error (&error);
            }
            g_free (path);
            g_free (parent);
         }
      }
      if (next < src->entries->len && ret != ARCHIVE_EOF && ret != ARCHIVE_OK)
         g_string_append_printf (failed, _("Cannot read the archive to the end: %s\n"),
                                 archive_error_string (a) ? archive_error_string (a) : "?");
      archive_read_free (a);
   }

   /* the times of the directories, now that nothing more goes into them */
   for (i = 0; i < dirs->len; i++)
      set_mtime (g_ptr_array_index (dirs, i), g_array_index (dir_times, gint64, i));
   g_ptr_array_unref (dirs);
   g_array_unref (dir_times);
   if (progress) progress (done, plan->n_files, NULL, data);
   return TRUE;
}
