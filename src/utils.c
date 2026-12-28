/*
This file is part of rmw<https://theimpossibleastronaut.github.io/rmw-website/>

Copyright (C) 2012-2025  Andy Alt (arch_stanton5995@proton.me)
Other authors: https://github.com/theimpossibleastronaut/rmw/blob/master/AUTHORS.md

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#ifndef INC_GLOBALS_H
#define INC_GLOBALS_H
#include "globals.h"
#endif

#include <gio/gio.h>

#include "ficlone.h"
#include "utils.h"
#include "messages.h"

bool
is_symlink(const char *path)
{
  struct stat st;
  return stat_path(path, &st) == EEXIST && S_ISLNK(st.st_mode);
}



/**
 * rmw_mkdir()
 *
 * Check for the existence of a dir, and create it if not found.
 * Also creates parent directories.
 */
int
rmw_mkdir(const char *dir)
{
  if (!dir)
    return -1;
  if (path_status(dir) == EEXIST)
    return -1;
  return g_mkdir_with_parents(dir, 0777);
}


/*!
 * lstat() a pathname, optionally returning the stat buffer.
 *
 * @param[in]  pathname the path to check
 * @param[out] st if non-NULL, filled with the lstat result on success
 * @return EEXIST if the pathname exists (symlinks are not followed, so a
 *   symlink — even a dangling one — counts as existing), ENOENT if it does
 *   not exist, or -1 on any other error.
 */
int
stat_path(const char *pathname, struct stat *st)
{
  if (!pathname)
    return -1;

  struct stat scratch;
  if (lstat(pathname, st ? st : &scratch) == 0)
    return EEXIST;

  if (errno == ENOENT)
    return ENOENT;

  diag(DIAG_ERR, "lstat %s: %s\n", pathname, strerror(errno));
  return -1;
}


/*!
 * Determine whether a file or directory exists. Thin wrapper around
 * stat_path() for callers that need only the existence state.
 */
int
path_status(const char *pathname)
{
  return stat_path(pathname, NULL);
}

const char *
get_user_uid_str(void)
{
  static char buf[11];          /* uid_t fits in 10 decimal digits + NUL */
  static bool ready = false;
  if (!ready)
  {
    sn_check(snprintf(buf, sizeof buf, "%u", (unsigned) getuid()),
             sizeof buf);
    ready = true;
  }
  return buf;
}


st_waste *
append_waste(st_waste **head, char *parent, char *files, char *info,
             char *media_root, dev_t dev_num, bool is_ficlone)
{
  st_waste *node = malloc(sizeof *node);
  if (!node)
    fatal_malloc();

  node->parent = parent;
  node->files = files;
  node->info = info;
  node->len_files = strlen(files);
  node->len_info = strlen(info);
  node->media_root = media_root;
  node->dev_num = dev_num;
  node->is_ficlone_fs = is_ficlone;
  node->removable = false;
  node->no_add = false;
  node->prev_node = NULL;
  node->next_node = NULL;

  st_waste **link = head;
  while (*link != NULL)
  {
    node->prev_node = *link;
    link = &(*link)->next_node;
  }
  *link = node;

  return node;
}


st_waste *
find_waste(st_waste *head, const char *parent)
{
  while (head != NULL && strcmp(head->parent, parent) != 0)
    head = head->next_node;
  return head;
}


void
dispose_waste(st_waste *node)
{
  if (node != NULL)
  {
    dispose_waste(node->next_node);
    free(node->parent);
    free(node->files);
    free(node->info);
    free(node->media_root);

    free(node);
  }
  return;
}

void
make_size_human_readable(const off_t size, char *buf)
{
  /* Store only the first letter; we add "iB" later during snprintf(). */
  const char prefix[] = { 'K', 'M', 'G', 'T', 'P', 'E', 'Z', 'Y' };

  short power = -1;
  off_t remainder = 0;
  off_t hr_size = size;

  while (hr_size >= 1024)
  {
    remainder = hr_size % 1024;
    hr_size /= 1024;
    power++;
  }

  // Doing some casting here because after the division above, 'hr_size'
  // and 'remainder' should not be any more than 4 digits
  if (power >= 0)
    sn_check(snprintf
             (buf, LEN_MAX_HUMAN_READABLE_SIZE, "%d.%d %ciB",
              (short) hr_size, (short) remainder * 10 / 1024,
              prefix[power]), LEN_MAX_HUMAN_READABLE_SIZE);
  else
    sn_check(snprintf
             (buf, LEN_MAX_HUMAN_READABLE_SIZE, "%d B",
              (short) hr_size), LEN_MAX_HUMAN_READABLE_SIZE);

  return;
}

/*!
 * Prompt user for confirmation.
 * @return true if 'y' or 'Y' was entered, false otherwise"
 */
bool
user_verify(void)
{
  fputs(_("Continue? (y/n): "), stdout);
  int answer = getchar();
  bool want_continue = (answer == (int) 'Y') || (answer == (int) 'y');
  int char_count = 0;

  /* Check if there's any more chars */
  while (answer != '\n' && answer != EOF)
  {
    char_count++;
    if (char_count > 1024)
    {
      fputs("Too many chars in stdin!!\n", stderr);
      exit(EXIT_FAILURE);
    }
    answer = getchar();
  }

  return (want_continue && (char_count <= 1));
}


/*!
 * Convert str into a URL valid string, escaping when necessary.
 * "/" is treated as unreserved per RFC2396 for this application.
 * returns an allocated string which must be freed later
 */
char *
escape_url(const char *str)
{
  char *result = (char *) g_uri_escape_string(str, "/", FALSE);
  if (!result)
    fatal_malloc();
  return result;
}


/**
 * Convert a URL valid string into a regular string, unescaping any '%'s
 * that appear.
 * returns an allocated string which must be freed later
 */
char *
unescape_url(const char *str)
{
  char *result = (char *) g_uri_unescape_string(str, NULL);
  if (!result)
    fatal_malloc();
  return result;
}


/*
 * name: isdotdir
 * Checks for . and .. directories
 */
bool
isdotdir(const char *dir)
{
  return (strcmp(dir, ".") == 0 || strcmp(dir, "..") == 0);
}


/*
 * name: resolve_path()
 *
 * Gets the absolute path + filename
 *
 * realpath() by itself doesn't give the desired result if basename is
 * a dangling  * symlink; this function is designed to do that.
 *
 */
char *
resolve_path(const char *file, const char *b)
{
  int req_len = strlen(file) + 1;
  bufchk_len(req_len, PATH_MAX, __func__, __LINE__);
  char tmp[req_len];
  strcpy(tmp, file);

  /* g_path_get_dirname("foo/") returns "foo", not "." — strip trailing slash
     so it behaves like POSIX dirname */
  size_t tlen = strlen(tmp);
  if (tlen > 1 && tmp[tlen - 1] == '/')
    tmp[tlen - 1] = '\0';

  gchar *dir = g_path_get_dirname(tmp);
  char *orig_dirname = realpath(dir, NULL);
  g_free(dir);
  if (orig_dirname == NULL)
  {
    diag(DIAG_ERR, "realpath(): %s\n", strerror(errno));
    return NULL;
  }

  char *abspath = join_paths(orig_dirname, b);
  free(orig_dirname);
  return abspath;
}


/*!
 * Trim a trailing character of a string
 * @param[in] c The character to erase
 * @param[out] str The string to alter
 * @return void
 */
void
trim_char(const int c, char *str)
{
  char *p = str;
  if (*p == '\0')
    return;

  while (*p != '\0')
    p++;

  p--;

  while (*p == c)
  {
    *p = '\0';
    if (p == str)
      return;
    p--;
  }
}



bool
is_dir_f(const char *pathname)
{
  // O_FOLLOW is needed, otherwise the a symlink to a directory
  // would be detected as a directory, which we don't want
  int fd = open(pathname, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
  if (fd != -1)
  {
    if (close(fd) != 0)
      perror("close:");
    return true;
  }
  return false;
}

int
count_chars(const char c, const char *str)
{
  int i = 0, n = 0;
  while (str[i])
  {
    if (str[i++] == c)
      n++;
  }
  return n;
}


///////////////////////////////////////////////////////////////////////
#ifdef TEST_LIB

#include "test.h"
#include "purging.h"


static void
test_isdotdir(void)
{
  assert(isdotdir(".") == true);
  assert(isdotdir("..") == true);
  assert(isdotdir(".t") == false);
  assert(isdotdir("...") == false);
  assert(isdotdir("t.") == false);
  assert(isdotdir(".. ") == false);

  return;
}


static void
test_rmw_mkdir(const char *h)
{
  const char *subdirs = "foo/bar/21/42";
  char *dir = join_paths(h, subdirs);
  if (path_status(dir) == EEXIST)
    assert(bsdutils_rm(dir, verbose) == 0);
  assert(rmw_mkdir(dir) == 0);
  assert(dir);
  printf("%s\n", dir);
  assert(path_status(dir) == EEXIST);
  assert(bsdutils_rm(dir, verbose) == 0);
  free(dir);

  return;
}


static void
test_make_size_human_readable(void)
{
  struct expected
  {
    const off_t file_size;
    const char *out;
  } const data[] = {
    {256, "256 B"},
    {1024, "1.0 KiB"},
    {12000, "11.7 KiB"},
    {32000000000, "29.8 GiB"},
    {62000000000000, "56.3 TiB"},
    {82000300000000000, "72.8 PiB"},
  };

  int data_size = ARRAY_SIZE(data);
  int i = 0;
  while (i < data_size)
  {
    char hr[LEN_MAX_HUMAN_READABLE_SIZE];
    make_size_human_readable(data[i].file_size, hr);
    fprintf(stderr, "hr_size: %s\nExpected: %s\n\n", hr, data[i].out);
    assert(strcmp(hr, data[i].out) == 0);
    i++;
  }

  assert(i == data_size);

  return;
}


void
test_join_paths(void)
{
  char *path = join_paths("home", "foo//", "bar");
  assert(path != NULL);
  assert(strcmp(path, "home/foo/bar") == 0);
  free(path);

  path = join_paths("/home/foo", "bar", "world");
  assert(path != NULL);
  assert(strcmp(path, "/home/foo/bar/world") == 0);
  free(path);

  return;
}

void
test_trim_char(void)
{
  char foo[] = "Hello Worldd";
  trim_char('d', foo);
  assert(strcmp(foo, "Hello Worl") == 0);
  strcpy(foo, "name /");
  trim_char('/', foo);
  assert(strcmp(foo, "name ") == 0);
  *foo = '\0';
  trim_char('/', foo);
  assert(*foo == '\0');
  strcpy(foo, "ccc");
  trim_char('c', foo);
  assert(*foo == '\0');
  /* a lone "/" (or all slashes) collapses to "" -- the root-arg case */
  strcpy(foo, "/");
  trim_char('/', foo);
  assert(*foo == '\0');
  strcpy(foo, "//");
  trim_char('/', foo);
  assert(*foo == '\0');
  return;
}


static void
test_is_dir_f(const char *const homedir)
{
  assert(is_dir_f("."));
  char *foobar = join_paths(homedir, "foobar");
  FILE *fp = fopen(foobar, "w");
  assert(fp != NULL);
  assert(fclose(fp) != EOF);

  assert(!is_dir_f(foobar));
  char *snafu = join_paths(homedir, "snafu");
  assert(symlink(foobar, snafu) == 0);
  assert(!is_dir_f(snafu));
  assert(bsdutils_rm(foobar, false) == 0);
  free(foobar);
  assert(bsdutils_rm(snafu, false) == 0);
  free(snafu);

  char *home_link = join_paths(homedir, "home_link");
  assert(symlink(homedir, home_link) == 0);
  assert(is_dir_f(home_link) == false);
  assert(bsdutils_rm(home_link, false) == 0);
  free(home_link);

  return;
}


static void
test_path_status(const char *const homedir)
{
  char *foobar = join_paths(homedir, "foobar");
  FILE *fp = fopen(foobar, "w");
  assert(fp != NULL);
  assert(fclose(fp) != EOF);
  assert(path_status(foobar) == EEXIST);

  char *snafu = join_paths(homedir, "snafu");
  assert(symlink(foobar, snafu) == 0);
  assert(path_status(snafu) == EEXIST);
  assert(remove(foobar) == 0);
  free(foobar);
  assert(remove(snafu) == 0);
  free(snafu);

  char *home_link = join_paths(homedir, "home_1234");
  assert(path_status(homedir) == EEXIST);
  if (path_status(home_link) == EEXIST)
    assert(remove(home_link) == 0);
  assert(symlink(homedir, home_link) == 0);
  assert(path_status(home_link) == EEXIST);
  assert(remove(home_link) == 0);
  free(home_link);

  const char *dlink = "dangling_link";
  if (path_status(dlink) == EEXIST)
    assert(remove(dlink) == 0);
  assert(symlink("dangler", dlink) == 0);
  assert(path_status(dlink) == EEXIST);
  assert(remove(dlink) == 0);

  return;
}


static void
test_count_chars(void)
{
  int n = 0;
  char *greet = "/hello/world";
  n = count_chars('/', greet);
  assert(n == 2);
  n = count_chars('l', greet);
  assert(n == 3);
  n = count_chars(' ', greet);
  assert(n == 0);
  return;
}


int
main(void)
{
  char tmp[PATH_MAX];
  int r = snprintf(tmp, PATH_MAX, "%s/%s", RMW_FAKE_HOME, "test_utils_dir");
  assert(r < PATH_MAX);
  const char *HOMEDIR = tmp;

  test_isdotdir();
  test_rmw_mkdir(HOMEDIR);
  test_make_size_human_readable();
  test_join_paths();
  test_trim_char();
  test_path_status(HOMEDIR);
  test_is_dir_f(HOMEDIR);

  char *str = "reserved    = ; | / | ? | : | @ | & | = | + | $ \n\t\v  \f\r";
  char *escaped_path = escape_url(str);
  fprintf(stderr, "'%s'\n", escaped_path);
  assert(!strcmp
         (escaped_path,
          "reserved%20%20%20%20%3D%20%3B%20%7C%20/%20%7C%20%3F%20%7C%20%3A%20%7C%20%40%20%7C%20%26%20%7C%20%3D%20%7C%20%2B%20%7C%20%24%20%0A%09%0B%20%20%0C%0D"));

  char *unescaped_path = unescape_url(escaped_path);
  fprintf(stderr, "'%s'\n", unescaped_path);
  assert(!strcmp(unescaped_path, str));

  free(unescaped_path);
  free(escaped_path);

  test_count_chars();
  return 0;
}
#endif
