/* tests of copying, moving and deleting */
#include <glib/gstdio.h>
#include "../src/fileops.h"

static gchar *root;

static void
make (const gchar *rel, const gchar *text)
{
   gchar *path = g_build_filename (root, rel, NULL), *dir = g_path_get_dirname (path);
   g_mkdir_with_parents (dir, 0755);
   g_file_set_contents (path, text, -1, NULL);
   g_free (path);
   g_free (dir);
}

static gchar *
slurp (const gchar *rel)
{
   gchar *path = g_build_filename (root, rel, NULL), *text = NULL;
   g_file_get_contents (path, &text, NULL, NULL);
   g_free (path);
   return text;
}

static gboolean
exists (const gchar *rel)
{
   gchar *path = g_build_filename (root, rel, NULL);
   gboolean e = g_file_test (path, G_FILE_TEST_EXISTS);
   g_free (path);
   return e;
}

static GPtrArray *
paths (const gchar *first, ...)
{
   GPtrArray *a = g_ptr_array_new_with_free_func (g_free);
   va_list args;
   const gchar *rel;

   va_start (args, first);
   for (rel = first; rel; rel = va_arg (args, const gchar *))
      g_ptr_array_add (a, g_build_filename (root, rel, NULL));
   va_end (args);
   return a;
}

static void
test_copy_move_delete (void)
{
   GPtrArray *p;
   GString *failed = g_string_new (NULL);
   gchar *dest = g_build_filename (root, "dest", NULL), *why, *t;
   guint done, skipped;

   make ("src/a.txt", "A");
   make ("src/dir/b.txt", "B");
   make ("src/dir/sub/c.txt", "C");
   make ("dest/a.txt", "old");
   g_mkdir_with_parents (dest, 0755);

   /* copying: a directory with all in it; a file there already is kept */
   p = paths ("src/a.txt", "src/dir", NULL);
   g_assert_cmpuint (gp_fileop_count (p), ==, 3);
   g_assert_cmpuint (gp_fileop_existing (p, dest), ==, 1);
   g_assert_true (gp_fileop_run (GP_FILEOP_COPY, p, dest, FALSE, NULL, NULL, NULL,
                                 &done, &skipped, failed));
   g_assert_cmpuint (done, ==, 2);
   g_assert_cmpuint (skipped, ==, 1);
   g_assert_cmpstr (failed->str, ==, "");
   t = slurp ("dest/a.txt"); g_assert_cmpstr (t, ==, "old"); g_free (t);
   t = slurp ("dest/dir/sub/c.txt"); g_assert_cmpstr (t, ==, "C"); g_free (t);
   /* and over it */
   g_assert_true (gp_fileop_run (GP_FILEOP_COPY, p, dest, TRUE, NULL, NULL, NULL,
                                 &done, &skipped, failed));
   t = slurp ("dest/a.txt"); g_assert_cmpstr (t, ==, "A"); g_free (t);
   g_assert_true (exists ("src/a.txt"));

   /* not into itself, not where it is */
   why = gp_fileop_check (GP_FILEOP_COPY, p, root);
   g_assert_null (why);
   {
      gchar *inside = g_build_filename (root, "src", "dir", "sub", NULL);
      why = gp_fileop_check (GP_FILEOP_COPY, p, inside);
      g_assert_nonnull (why);
      g_free (why);
      g_free (inside);
      inside = g_build_filename (root, "src", NULL);
      why = gp_fileop_check (GP_FILEOP_MOVE, p, inside);
      g_assert_nonnull (why);
      g_free (why);
      g_free (inside);
   }
   g_ptr_array_unref (p);

   /* moving: onto a directory that is there (merged) */
   make ("src/dir/d.txt", "D");
   p = paths ("src/dir", NULL);
   g_assert_true (gp_fileop_run (GP_FILEOP_MOVE, p, dest, FALSE, NULL, NULL, NULL,
                                 &done, &skipped, failed));
   g_assert_cmpstr (failed->str, ==, "");
   t = slurp ("dest/dir/d.txt"); g_assert_cmpstr (t, ==, "D"); g_free (t);
   g_assert_true (exists ("src/dir/b.txt"));      /* kept: there already, no overwrite */
   g_assert_false (exists ("src/dir/d.txt"));
   g_ptr_array_unref (p);

   /* deleting for good */
   p = paths ("dest/dir", NULL);
   g_assert_true (gp_fileop_run (GP_FILEOP_DELETE, p, NULL, FALSE, NULL, NULL, NULL,
                                 &done, &skipped, failed));
   g_assert_cmpstr (failed->str, ==, "");
   g_assert_false (exists ("dest/dir"));
   g_ptr_array_unref (p);

   g_string_free (failed, TRUE);
   g_free (dest);
}

int
main (int argc, char **argv)
{
   int r;
   g_test_init (&argc, &argv, NULL);
   root = g_dir_make_tmp ("gpager-test-XXXXXX", NULL);
   g_test_add_func ("/fileops/copy-move-delete", test_copy_move_delete);
   r = g_test_run ();
   {
      gchar *cmd = g_strdup_printf ("rm -rf '%s'", root);
      g_spawn_command_line_sync (cmd, NULL, NULL, NULL, NULL);
      g_free (cmd);
   }
   return r;
}
