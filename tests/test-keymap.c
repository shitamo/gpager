/* tests of the key names and the default keys */
#include <string.h>
#include "../src/keymap.h"

static void
test_normalize (void)
{
   static const struct { const gchar *in, *out; } cases[] = {
      { "j", "j" }, { "J", "<Shift>j" }, { "<Shift>g", "<Shift>g" },
      { "<Shift>G", "<Shift>g" }, { "<Ctrl>F", "<Shift><Control>f" },
      { "<Control>f", "<Control>f" }, { "Page_Down", "Page_Down" },
      { "space", "space" }, { "<Shift>ISO_Left_Tab", "<Shift>Tab" },
   };
   guint i;

   for (i = 0; i < G_N_ELEMENTS (cases); i++) {
      gchar *k = gp_key_normalize (cases[i].in);
      g_assert_cmpstr (k, ==, cases[i].out);
      g_free (k);
   }
   g_assert_null (gp_key_normalize ("not-a-key"));
}

static void
test_event (void)
{
   gchar *k;

   /* G (Shift+g): Shift is kept */
   k = gp_key_from_event (GDK_KEY_G, GDK_SHIFT_MASK, GDK_SHIFT_MASK);
   g_assert_cmpstr (k, ==, "<Shift>g");
   g_free (k);
   /* ? (Shift+/ on a keyboard): the Shift made the key */
   k = gp_key_from_event (GDK_KEY_question, GDK_SHIFT_MASK, GDK_SHIFT_MASK);
   g_assert_cmpstr (k, ==, "question");
   g_free (k);
   /* Shift+Tab */
   k = gp_key_from_event (GDK_KEY_ISO_Left_Tab, GDK_SHIFT_MASK, GDK_SHIFT_MASK);
   g_assert_cmpstr (k, ==, "<Shift>Tab");
   g_free (k);
   /* Shift+space: not consumed */
   k = gp_key_from_event (GDK_KEY_space, GDK_SHIFT_MASK, 0);
   g_assert_cmpstr (k, ==, "<Shift>space");
   g_free (k);
   g_assert_null (gp_key_from_event (GDK_KEY_Shift_L, 0, 0));
}

/* no key of the defaults is in two commands that clash */
static void
test_defaults (void)
{
   GpKeymap *km;
   guint a, b;

   g_setenv ("XDG_CONFIG_HOME", "/nonexistent", TRUE);
   km = gp_keymap_load ();
   for (a = 0; a < GP_N_CMD; a++) {
      const gchar **ka;
      for (ka = gp_keymap_get_keys (km, a); *ka; ka++) {
         for (b = a + 1; b < GP_N_CMD; b++) {
            GpKeyContext ca = gp_command_context (a), cb = gp_command_context (b);
            const gchar **kb;
            if (ca != cb && ca != GP_KEY_CTX_ALL && cb != GP_KEY_CTX_ALL) continue;
            for (kb = gp_keymap_get_keys (km, b); *kb; kb++)
               if (!strcmp (*ka, *kb))
                  g_error ("%s: %s and %s", *ka, gp_command_label (a), gp_command_label (b));
         }
      }
   }
   /* j moves down in both */
   g_assert_cmpint (gp_keymap_lookup (km, GP_KEY_CTX_LIST, "j"), ==, GP_CMD_LIST_DOWN);
   g_assert_cmpint (gp_keymap_lookup (km, GP_KEY_CTX_TEXT, "j"), ==, GP_CMD_TEXT_LINE_DOWN);
   g_assert_cmpint (gp_keymap_lookup (km, GP_KEY_CTX_LIST, "Down"), ==, GP_CMD_LIST_DOWN);

   /* adding takes the key from the one it clashes with */
   {
      gchar *taken = gp_keymap_add (km, GP_CMD_LIST_UP, "j");
      g_assert_nonnull (taken);
      g_free (taken);
      g_assert_cmpint (gp_keymap_lookup (km, GP_KEY_CTX_LIST, "j"), ==, GP_CMD_LIST_UP);
      g_assert_cmpint (gp_keymap_lookup (km, GP_KEY_CTX_TEXT, "j"), ==, GP_CMD_TEXT_LINE_DOWN);
      gp_keymap_reset (km, GP_CMD_LIST_DOWN);
      g_assert_cmpint (gp_keymap_lookup (km, GP_KEY_CTX_LIST, "j"), ==, GP_CMD_LIST_DOWN);
   }
   gp_keymap_free (km);
}

int
main (int argc, char **argv)
{
   g_test_init (&argc, &argv, NULL);
   g_test_add_func ("/keys/normalize", test_normalize);
   g_test_add_func ("/keys/event", test_event);
   g_test_add_func ("/keys/defaults", test_defaults);
   return g_test_run ();
}
