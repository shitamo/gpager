/* tests of the charset detection */
#include <string.h>
#include "../src/textconv.h"

static const gchar *sample =
   "MIEL はパソコン通信の頃によく使われたページャーです。\n"
   "書庫の中のテキストを、文字コードを気にせずに読めました。\n"
   "漢字・ひらがな・カタカナ、それに ｶﾀｶﾅ も入っています。\n";

static void
check_text (const gchar *charset, GpEncoding want)
{
   gsize len, skip, bad;
   gchar *bytes = g_convert (sample, -1, charset, "UTF-8", NULL, &len, NULL);
   GpEncoding got;
   gchar *back;

   g_assert_nonnull (bytes);
   got = gp_detect_encoding ((guchar *) bytes, len, &skip);
   g_test_message ("%s: %s", charset, gp_encoding_label (got));
   g_assert_cmpint (got, ==, want);
   back = gp_convert_lenient ((guchar *) bytes + skip, len - skip, got, &bad, NULL);
   g_assert_cmpuint (bad, ==, 0);
   g_assert_cmpstr (back, ==, sample);
   g_assert_false (gp_looks_binary ((guchar *) bytes, len));
   g_free (back);
   g_free (bytes);
}

static void test_sjis  (void) { check_text ("CP932", GP_ENC_CP932); }
static void test_euc   (void) { check_text ("EUC-JP", GP_ENC_EUCJP); }
static void test_jis   (void) { check_text ("ISO-2022-JP-3", GP_ENC_JIS); }
static void test_utf8  (void) { check_text ("UTF-8", GP_ENC_UTF8); }
static void test_utf16 (void) { check_text ("UTF-16LE", GP_ENC_UTF16LE); }

/* a short text of kanji only (the hard case of EUC-JP) */
static void
test_euc_kanji (void)
{
   gsize len;
   gchar *bytes = g_convert ("漢字変換説明書\n", -1, "EUC-JP", "UTF-8", NULL, &len, NULL);
   g_assert_cmpint (gp_detect_encoding ((guchar *) bytes, len, NULL), ==, GP_ENC_EUCJP);
   g_free (bytes);
}

static void
test_names (void)
{
   GPtrArray *raws = g_ptr_array_new_with_free_func (g_free);
   const gchar *names[] = { "説明書.TXT", "読んでね.DOC", "ﾃｽﾄ.BAT", "表示.c" };
   guint i;
   GpEncoding used;
   gchar *s;

   for (i = 0; i < G_N_ELEMENTS (names); i++)
      g_ptr_array_add (raws, g_convert (names[i], -1, "CP932", "UTF-8", NULL, NULL, NULL));
   g_assert_cmpint (gp_guess_names (raws), ==, GP_ENC_CP932);
   for (i = 0; i < G_N_ELEMENTS (names); i++) {
      s = gp_name_to_utf8 (g_ptr_array_index (raws, i), -1, GP_ENC_CP932, FALSE, &used);
      g_assert_cmpstr (s, ==, names[i]);
      g_free (s);
   }
   /* one by itself (EUC-JP) */
   {
      gchar *euc = g_convert ("日本語のファイル名.txt", -1, "EUC-JP", "UTF-8", NULL, NULL, NULL);
      s = gp_name_to_utf8 (euc, -1, GP_ENC_AUTO, FALSE, &used);
      g_assert_cmpstr (s, ==, "日本語のファイル名.txt");
      g_assert_cmpint (used, ==, GP_ENC_EUCJP);
      g_free (s);
      g_free (euc);
   }
   /* not readable */
   s = gp_name_to_utf8 ("\xff\xfe\x80.bin", -1, GP_ENC_AUTO, FALSE, &used);
   g_assert_cmpstr (s, ==, "%FF%FE%80.bin");
   g_free (s);
   g_ptr_array_unref (raws);
}

static void
test_binary (void)
{
   guchar data[256];
   guint i;
   for (i = 0; i < sizeof data; i++) data[i] = i;
   g_assert_true (gp_looks_binary (data, sizeof data));
}

int
main (int argc, char **argv)
{
   g_test_init (&argc, &argv, NULL);
   g_test_add_func ("/text/sjis", test_sjis);
   g_test_add_func ("/text/euc", test_euc);
   g_test_add_func ("/text/euc-kanji", test_euc_kanji);
   g_test_add_func ("/text/jis", test_jis);
   g_test_add_func ("/text/utf8", test_utf8);
   g_test_add_func ("/text/utf16", test_utf16);
   g_test_add_func ("/names", test_names);
   g_test_add_func ("/binary", test_binary);
   return g_test_run ();
}
