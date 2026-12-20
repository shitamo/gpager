/* tests of the associations */
#include "../src/assoc.h"

static void
test_find (void)
{
   GpAssoc *a = gp_assoc_new ();

   gp_assoc_append (a, "jpg jpeg,PNG", "gimv %f");
   gp_assoc_append (a, "gz", "zcat");
   gp_assoc_append (a, ".tar.gz", "file-roller %f");
   g_assert_cmpstr (gp_assoc_find (a, "写真.JPG"), ==, "gimv %f");
   g_assert_cmpstr (gp_assoc_find (a, "a.png"), ==, "gimv %f");
   g_assert_cmpstr (gp_assoc_find (a, "x.tar.gz"), ==, "file-roller %f");
   g_assert_cmpstr (gp_assoc_find (a, "x.gz"), ==, "zcat");
   g_assert_null (gp_assoc_find (a, "jpg"));          /* the whole name */
   g_assert_null (gp_assoc_find (a, "xjpg"));
   g_assert_null (gp_assoc_find (a, "a.txt"));
   gp_assoc_free (a);
}

static void
test_argv (void)
{
   gchar **argv = gp_command_argv ("mlterm -e vim +%l '%f'", "/tmp/a b.txt", 12, NULL);
   g_assert_cmpstr (argv[3], ==, "+12");
   g_assert_cmpstr (argv[4], ==, "/tmp/a b.txt");
   g_assert_null (argv[5]);
   g_strfreev (argv);
   argv = gp_command_argv ("gimv", "/x.jpg", 1, NULL);
   g_assert_cmpstr (argv[1], ==, "/x.jpg");
   g_strfreev (argv);
}

int
main (int argc, char **argv)
{
   g_test_init (&argc, &argv, NULL);
   g_test_add_func ("/assoc/find", test_find);
   g_test_add_func ("/assoc/argv", test_argv);
   return g_test_run ();
}
