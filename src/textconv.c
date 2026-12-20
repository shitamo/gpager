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
 * gp_plausibility () and gp_escape_bytes () are taken from GImageView
 * (japanese.c, charset.c of its GTK4 port).
 */

#include <glib/gi18n.h>
#include <errno.h>
#include <string.h>

#include "textconv.h"

#define SAMPLE_SIZE   (64 * 1024)   /* bytes looked at to guess a charset */
#define BAD_PENALTY   10            /* a byte that did not convert */

static const gchar *labels[GP_N_ENC] = {
   N_("Auto detect"), "UTF-8", "Shift_JIS", "EUC-JP", "ISO-2022-JP",
   "UTF-16LE", "UTF-16BE", "Latin-1",
};

/* the names iconv knows them by, the best first */
static const gchar *iconv_names[GP_N_ENC][3] = {
   { NULL },
   { "UTF-8", NULL },
   { "CP932", "SHIFT_JIS", NULL },
   { "EUC-JP-MS", "EUC-JP", NULL },          /* -MS: NEC special characters */
   { "ISO-2022-JP-3", "ISO-2022-JP", NULL }, /* -3: JIS X 0201 kana too */
   { "UTF-16LE", NULL },
   { "UTF-16BE", NULL },
   { "CP1252", "ISO-8859-1", NULL },
};


const gchar *
gp_encoding_label (GpEncoding enc)
{
   g_return_val_if_fail (enc < GP_N_ENC, "?");
   return _(labels[enc]);
}


static GIConv
open_to_utf8 (GpEncoding enc)
{
   guint i;

   for (i = 0; iconv_names[enc][i]; i++) {
      GIConv cd = g_iconv_open ("UTF-8", iconv_names[enc][i]);
      if (cd != (GIConv) -1) return cd;
   }
   return (GIConv) -1;
}


gchar *
gp_convert_lenient (const guchar *data, gsize len, GpEncoding enc, gsize *n_bad,
                    gsize *out_len)
{
   GString *out = g_string_sized_new (len + len / 2 + 16);
   GIConv cd;
   gchar *in = (gchar *) data, buf[16384], *outp;
   gsize inleft = len, outleft, bad = 0;

   if (enc == GP_ENC_AUTO || enc >= GP_N_ENC) enc = GP_ENC_UTF8;
   cd = open_to_utf8 (enc);
   if (cd == (GIConv) -1) {
      /* no iconv for it: what is ASCII */
      gsize i;
      for (i = 0; i < len; i++) {
         if (data[i] < 0x80) g_string_append_c (out, data[i]);
         else { g_string_append (out, "\xef\xbf\xbd"); bad++; }
      }
      if (n_bad) *n_bad = bad;
      if (out_len) *out_len = out->len;
      return g_string_free (out, FALSE);
   }

   while (inleft > 0) {
      gsize r;

      outp = buf;
      outleft = sizeof (buf);
      r = g_iconv (cd, &in, &inleft, &outp, &outleft);
      g_string_append_len (out, buf, outp - buf);
      if (r != (gsize) -1) continue;
      if (errno == E2BIG) continue;
      /* EILSEQ, EINVAL (ends in the middle of a character): a byte that
         does not convert; the rest goes on */
      g_string_append (out, "\xef\xbf\xbd");
      bad++;
      in++;
      inleft--;
      if ((enc == GP_ENC_UTF16LE || enc == GP_ENC_UTF16BE) && inleft > 0) {
         in++;
         inleft--;
      }
   }
   outp = buf;
   outleft = sizeof (buf);
   g_iconv (cd, NULL, NULL, &outp, &outleft);
   g_string_append_len (out, buf, outp - buf);
   g_iconv_close (cd);

   if (n_bad) *n_bad = bad;
   if (out_len) *out_len = out->len;
   return g_string_free (out, FALSE);
}


/******************************************************************************
 *
 *   how Japanese it looks
 *
 ******************************************************************************/
gint
gp_plausibility (const gchar *utf8, gssize len)
{
   const gchar *p, *end;
   GIConv to_euc;
   gint score = 0;

   if (len < 0) len = strlen (utf8);
   end = utf8 + len;
   to_euc = g_iconv_open ("EUC-JP", "UTF-8");

   for (p = utf8; p < end; p = g_utf8_next_char (p)) {
      gunichar c = g_utf8_get_char (p);

      if (c < 0x80) {
         /* controls but line breaks, tabs, FF, ESC (colors), ^Z (EOF) */
         if (g_ascii_iscntrl (c) && c != '\n' && c != '\r' && c != '\t'
             && c != 0x0c && c != 0x1b && c != 0x1a)
            score -= 2;
         else
            score += 1;
      } else if ((c >= 0x3041 && c <= 0x3096) || (c >= 0x30a1 && c <= 0x30fa)
                 || c == 0x30fc)
      {
         score += 3;                      /* hiragana, katakana */
      } else if (c >= 0xff66 && c <= 0xff9f) {
         score += 1;                      /* half width katakana */
      } else if (c >= 0xff61 && c <= 0xff65) {
         /* half width punctuation: nothing */
      } else if ((c >= 0x3000 && c <= 0x303f) || (c >= 0xff01 && c <= 0xff5e)
                 || (c >= 0x2500 && c <= 0x257f))
      {
         score += 1;          /* punctuation, full width letters, rules */
      } else if (c >= 0x4e00 && c <= 0x9fff) {
         /* kanji: JIS level 1 (EUC-JP 0xb0a1 .. 0xcfd3) or not */
         gchar ubuf[8], ebuf[8], *in = ubuf, *out = ebuf;
         gsize inleft = g_unichar_to_utf8 (c, ubuf), outleft = sizeof (ebuf);
         if (to_euc != (GIConv) -1
             && g_iconv (to_euc, &in, &inleft, &out, &outleft) != (gsize) -1
             && out > ebuf && (guchar) ebuf[0] >= 0xb0 && (guchar) ebuf[0] <= 0xcf)
            score += 2;
      } else if (c >= 0xc0 && c <= 0xff && c != 0xd7 && c != 0xf7) {
         /* accented Latin letters: nothing */
      } else {
         score -= 1;
      }
   }
   if (to_euc != (GIConv) -1) g_iconv_close (to_euc);
   return score;
}


/******************************************************************************
 *
 *   texts
 *
 ******************************************************************************/
/* zeros in every other byte: UTF-16 without a BOM (ASCII and Latin text);
   GP_ENC_AUTO if not */
static GpEncoding
utf16_by_zeros (const guchar *data, gsize len)
{
   gsize i, pairs = MIN (len, 8192) / 2, even = 0, odd = 0;

   if (pairs < 4) return GP_ENC_AUTO;
   for (i = 0; i < pairs; i++) {
      if (!data[2 * i]) even++;
      if (!data[2 * i + 1]) odd++;
   }
   if (odd * 10 > pairs * 4 && even * 20 < pairs) return GP_ENC_UTF16LE;
   if (even * 10 > pairs * 4 && odd * 20 < pairs) return GP_ENC_UTF16BE;
   return GP_ENC_AUTO;
}


/* UTF-16 without a BOM, of any text: it reads in one of them without fault
   and looks like text.  Only when there are NULs (else anything reads as
   UTF-16) */
static GpEncoding
utf16_by_reading (const guchar *data, gsize len)
{
   static const GpEncoding cands[] = { GP_ENC_UTF16LE, GP_ENC_UTF16BE };
   gsize n = MIN (len, 8192) & ~(gsize) 1, i;
   gboolean nul = FALSE;

   for (i = 0; i < n && !nul; i++) nul = !data[i];
   if (!nul || n < 4) return GP_ENC_AUTO;

   for (i = 0; i < G_N_ELEMENTS (cands); i++) {
      gsize bad;
      gchar *text = gp_convert_lenient (data, n, cands[i], &bad, NULL);
      glong chars = g_utf8_strlen (text, -1);
      gint score = gp_plausibility (text, -1);
      g_free (text);
      if (!bad && chars > 0 && score > chars / 2) return cands[i];
   }
   return GP_ENC_AUTO;
}


gboolean
gp_looks_binary (const guchar *data, gsize len)
{
   gsize i, n = MIN (len, 8192), nul = 0, ctrl = 0;

   if (n >= 2 && ((data[0] == 0xff && data[1] == 0xfe)
                  || (data[0] == 0xfe && data[1] == 0xff)))
      return FALSE;
   if (utf16_by_zeros (data, len) != GP_ENC_AUTO) return FALSE;
   if (utf16_by_reading (data, len) != GP_ENC_AUTO) return FALSE;

   for (i = 0; i < n; i++) {
      guchar c = data[i];
      if (c == 0x1a) {
         /* the EOF of MS-DOS, with garbage after it (the rest of the last
            record): near the end of the file, or only ^Z and NULs after it.
            Else a byte of binary data, as likely as any */
         gsize j;
         for (j = i + 1; j < n && (data[j] == 0x1a || !data[j]); j++) ;
         if (len - i <= 512 || j == n) break;
         ctrl++;
         continue;
      }
      if (!c) nul++;
      else if (c < 0x20 && c != '\n' && c != '\r' && c != '\t' && c != 0x0c
               && c != 0x1b && c != 0x08)
         ctrl++;
   }
   if (i == 0) return FALSE;
   /* random bytes (packed data) have one control in nine or so */
   return nul * 100 > i || ctrl * 20 > i;
}


static gboolean
has_jis_escape (const guchar *data, gsize len)
{
   gsize i;

   for (i = 0; i + 2 < len; i++) {
      if (data[i] != 0x1b) continue;
      if (data[i + 1] == '$' && (data[i + 2] == 'B' || data[i + 2] == '@'
                                 || data[i + 2] == '('))
         return TRUE;
      if (data[i + 1] == '(' && data[i + 2] == 'I') return TRUE;
   }
   return FALSE;
}


/* the best of the candidates for these bytes (the first wins ties) */
static GpEncoding
best_of (const guchar *data, gsize len, const GpEncoding *cands, guint n,
         gsize *best_bad)
{
   GpEncoding best = GP_ENC_AUTO;
   gint best_score = G_MININT;
   guint i;

   for (i = 0; i < n; i++) {
      gsize bad;
      gchar *text = gp_convert_lenient (data, len, cands[i], &bad, NULL);
      gint score = gp_plausibility (text, -1) - (gint) (bad * BAD_PENALTY);
      g_free (text);
      if (score > best_score) {
         best_score = score;
         best = cands[i];
         if (best_bad) *best_bad = bad;
      }
   }
   return best;
}


GpEncoding
gp_detect_encoding (const guchar *data, gsize len, gsize *skip)
{
   static const GpEncoding cands[] = {
      GP_ENC_CP932, GP_ENC_EUCJP, GP_ENC_UTF8, GP_ENC_CP1252,
   };
   static const GpEncoding cands_jis[] = {
      GP_ENC_JIS, GP_ENC_CP932, GP_ENC_EUCJP, GP_ENC_UTF8,
   };
   gsize n = MIN (len, SAMPLE_SIZE), i;
   const gchar *end;
   gboolean ascii = TRUE;
   GpEncoding enc;

   if (skip) *skip = 0;

   /* BOM */
   if (len >= 3 && data[0] == 0xef && data[1] == 0xbb && data[2] == 0xbf) {
      if (skip) *skip = 3;
      return GP_ENC_UTF8;
   }
   if (len >= 2 && data[0] == 0xff && data[1] == 0xfe) {
      if (skip) *skip = 2;
      return GP_ENC_UTF16LE;
   }
   if (len >= 2 && data[0] == 0xfe && data[1] == 0xff) {
      if (skip) *skip = 2;
      return GP_ENC_UTF16BE;
   }
   enc = utf16_by_zeros (data, len);
   if (enc == GP_ENC_AUTO) enc = utf16_by_reading (data, len);
   if (enc != GP_ENC_AUTO) return enc;

   for (i = 0; i < n && ascii; i++)
      if (data[i] >= 0x80) ascii = FALSE;
   if (ascii)
      return has_jis_escape (data, n) ? GP_ENC_JIS : GP_ENC_UTF8;

   /* UTF-8 (the sample may end in the middle of a character) */
   if (g_utf8_validate ((const gchar *) data, n, &end)
       || (n < len && (const guchar *) end + 4 > data + n))
      return GP_ENC_UTF8;

   if (has_jis_escape (data, n))
      return best_of (data, n, cands_jis, G_N_ELEMENTS (cands_jis), NULL);
   return best_of (data, n, cands, G_N_ELEMENTS (cands), NULL);
}


/******************************************************************************
 *
 *   names
 *
 ******************************************************************************/
GpEncoding
gp_guess_names (GPtrArray *raw_names)
{
   static const GpEncoding cands[] = { GP_ENC_CP932, GP_ENC_EUCJP, GP_ENC_JIS };
   GString *all = g_string_new (NULL);
   GpEncoding enc = GP_ENC_AUTO;
   gsize bad = 0;
   guint i;

   for (i = 0; i < raw_names->len; i++) {
      const gchar *name = g_ptr_array_index (raw_names, i);
      if (g_utf8_validate (name, -1, NULL)) continue;
      if (all->len) g_string_append_c (all, '\n');
      g_string_append (all, name);
      if (all->len > SAMPLE_SIZE) break;
   }
   if (all->len) {
      enc = best_of ((const guchar *) all->str, all->len, cands,
                     G_N_ELEMENTS (cands), &bad);
      /* one that reads them all, else each is guessed by itself */
      if (bad) enc = GP_ENC_AUTO;
   }
   g_string_free (all, TRUE);
   return enc;
}


/* all of it in enc, or NULL */
static gchar *
convert_strict (const gchar *raw, gsize len, GpEncoding enc)
{
   gsize bad;
   gchar *text;

   if (enc == GP_ENC_UTF8)
      return g_utf8_validate (raw, len, NULL) ? g_strndup (raw, len) : NULL;
   text = gp_convert_lenient ((const guchar *) raw, len, enc, &bad, NULL);
   if (bad || strlen (text) == 0) {
      g_free (text);
      return NULL;
   }
   return text;
}


gchar *
gp_name_to_utf8 (const gchar *raw, gssize len, GpEncoding hint, gboolean forced,
                 GpEncoding *used)
{
   static const GpEncoding cands[] = { GP_ENC_CP932, GP_ENC_EUCJP, GP_ENC_JIS };
   gchar *name = NULL;
   guint i;

   if (used) *used = GP_ENC_AUTO;
   if (len < 0) len = strlen (raw);
   if (len == 0) return g_strdup ("");

   if (forced && hint != GP_ENC_AUTO) {
      name = convert_strict (raw, len, hint);
      if (name) {
         if (used) *used = hint;
         return name;
      }
      return gp_escape_bytes (raw, len);
   }

   if (g_utf8_validate (raw, len, NULL)) {
      if (used) *used = GP_ENC_UTF8;
      return g_strndup (raw, len);
   }
   if (hint != GP_ENC_AUTO && (name = convert_strict (raw, len, hint))) {
      if (used) *used = hint;
      return name;
   }

   /* by itself */
   {
      gint best_score = G_MININT;
      for (i = 0; i < G_N_ELEMENTS (cands); i++) {
         gchar *text = convert_strict (raw, len, cands[i]);
         gint score;
         if (!text) continue;
         score = gp_plausibility (text, -1);
         if (score > best_score) {
            g_free (name);
            name = text;
            best_score = score;
            if (used) *used = cands[i];
         } else {
            g_free (text);
         }
      }
   }
   if (name) return name;
   return gp_escape_bytes (raw, len);
}


gchar *
gp_escape_bytes (const gchar *src, gssize len)
{
   GString *s;
   gssize i;
   gboolean after_high = FALSE;

   if (len < 0) len = strlen (src);

   s = g_string_sized_new (len * 3);
   for (i = 0; i < len; i++) {
      guchar c = src[i];
      /* a backslash after a byte of 0x80 or more may be the second byte
         of a Shift_JIS character, not a separator of a DOS path */
      if (c >= 0x80 || c == 0x7f || c < 0x20 || (c == '\\' && after_high))
         g_string_append_printf (s, "%%%02X", c);
      else
         g_string_append_c (s, c);
      after_high = c >= 0x80;
   }
   return g_string_free (s, FALSE);
}
