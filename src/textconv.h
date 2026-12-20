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
 * Character sets of texts and names whose charset nobody wrote down:
 * Shift_JIS of the PC-9801 and MS-DOS days, EUC-JP of UNIX, ISO-2022-JP
 * of mail and news, UTF-16 of Windows, UTF-8 of today.
 */

#ifndef __GP_TEXTCONV_H__
#define __GP_TEXTCONV_H__

#include <glib.h>

typedef enum {
   GP_ENC_AUTO,
   GP_ENC_UTF8,
   GP_ENC_CP932,      /* Shift_JIS as the PC-9801 and Windows wrote it */
   GP_ENC_EUCJP,
   GP_ENC_JIS,        /* ISO-2022-JP */
   GP_ENC_UTF16LE,
   GP_ENC_UTF16BE,
   GP_ENC_CP1252,     /* Latin-1 (Windows) */
   GP_N_ENC
} GpEncoding;

/* "Shift_JIS", ... (GP_ENC_AUTO: "自動判定") */
const gchar *gp_encoding_label  (GpEncoding enc);

/* data that is not text (many NULs or controls, not UTF-16) */
gboolean     gp_looks_binary    (const guchar *data, gsize len);

/* the charset of a text; *skip: bytes of a BOM to skip */
GpEncoding   gp_detect_encoding (const guchar *data, gsize len, gsize *skip);

/* data in enc to UTF-8; what does not convert becomes U+FFFD (never NULL).
   *n_bad (may be NULL): how many bytes did not convert; *out_len (may be
   NULL): its length (it may hold NULs) */
gchar       *gp_convert_lenient (const guchar *data, gsize len,
                                 GpEncoding enc, gsize *n_bad,
                                 gsize *out_len);

/* how much text looks like Japanese (or plain ASCII): larger is better */
gint         gp_plausibility    (const gchar *utf8, gssize len);


/*
 * names (of files, of members of archives)
 */

/* one charset for all the names that are not UTF-8 (they come from the same
   machine): GP_ENC_AUTO if none of them decodes */
GpEncoding   gp_guess_names     (GPtrArray *raw_names);

/* a name in UTF-8 for showing; never NULL.  hint: the charset of its
   group (gp_guess_names ()), forced: the user chose hint (no guessing).
   *used (may be NULL): the charset it was read in, GP_ENC_AUTO when the
   bytes are shown as %XX */
gchar       *gp_name_to_utf8    (const gchar *raw, gssize len,
                                 GpEncoding hint, gboolean forced,
                                 GpEncoding *used);

/* bytes that cannot be shown as %XX */
gchar       *gp_escape_bytes    (const gchar *raw, gssize len);

#endif /* __GP_TEXTCONV_H__ */
