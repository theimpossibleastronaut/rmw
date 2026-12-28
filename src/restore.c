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

#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "parse_cli_options.h"
#include "ficlone.h"
#include "restore.h"
#include "utils.h"
#include "messages.h"

#define MENU_KEY_ENTER '\n'
#define MENU_KEY_ESC 27

static void
get_waste_parent(char *waste_parent, const char *src)
{
  gchar *src_dirname = g_path_get_dirname(src);
  char *one_dir_level = "/..";
  char *waste_parent_rel_path = join_paths(src_dirname, one_dir_level);
  g_free(src_dirname);
  char *tmp = realpath(waste_parent_rel_path, NULL);
  free(waste_parent_rel_path);

  if (tmp == NULL)
    diag_fatal(errno, "realpath: %s\n", strerror(errno));

  sn_check(strlen(tmp) + 1, PATH_MAX);
  strcpy(waste_parent, tmp);
  free(tmp);

  return;
}

static int
move_back(const char *src, const char *dest, bool want_dry_run)
{
  if (want_dry_run)
    return 0;

  if (rename(src, dest) == 0)
    return 0;

  int save_errno = errno;

  if (save_errno == EXDEV)
  {
    if (ficlone_move(src, dest) == 0)
    {
      errno = 0;
      return 0;
    }
    return -1;
  }

  errno = save_errno;
  return -1;
}


static bool
has_dotdot_component(const char *path)
{
  gchar **components = g_strsplit(path, "/", -1);
  bool found = g_strv_contains((const gchar * const *) components, "..");
  g_strfreev(components);
  return found;
}


int
restore(const char *src, st_time *st_time_var,
        const rmw_options *cli_user_options, st_waste *waste_head)
{
  int p_state = path_status(src);
  if (p_state == EEXIST)
  {
    bufchk_len(strlen(src) + 1, PATH_MAX, __func__, __LINE__);
    char waste_parent[PATH_MAX] = { 0 };
    get_waste_parent(waste_parent, src);

    st_waste *waste_curr = waste_head;
    bool waste_match = false;
    while (waste_curr != NULL)
    {
      if (strcmp(waste_curr->parent, waste_parent) == 0)
      {
        waste_match = true;
        break;
      }
      waste_curr = waste_curr->next_node;
    }

    if (!waste_match)
    {
      diag(DIAG_ERR, "'%s' is not in a Waste directory.\n", src);
      return -1;
    }

    gchar *src_basename = g_path_get_basename(src);
    if (isdotdir(src_basename))
    {
      printf("refusing to process '.' or '..' directory: skipping '%s'",
             src_basename);
      g_free(src_basename);
      return -1;
    }

    char src_tinfo[PATH_MAX];
    char *tmp_str = join_paths(waste_parent, lit_info, src_basename);
    g_free(src_basename);
    int r = snprintf(src_tinfo, PATH_MAX, "%s%s", tmp_str, trashinfo_ext);
    free(tmp_str);
    tmp_str = NULL;
    if (r >= PATH_MAX)
    {
      msg_err_path_too_long(src);
      return -1;
    }

    char *_dest = validate_and_get_value(src_tinfo, PATH_KEY);
    if (_dest == NULL)
      return -1;

    /* If the path in the Path key is relative, determine which waste folder in which the file
     * being restored resides, get the dirname of that waste folder and prepend it
     * to dest (thereby making the entire path absolute for restoration.
     */
    if (*_dest != '/')
    {
      /* The trash spec forbids this; it could lead out of the media root */
      if (has_dotdot_component(_dest))
      {
        display_dot_trashinfo_error(src_tinfo);
        free(_dest);
        return -1;
      }

      gchar *media_root = g_path_get_dirname(waste_parent);
      char *_tmp_str = join_paths(media_root, _dest);
      g_free(media_root);
      free(_dest);
      _dest = _tmp_str;
    }

    char dest[PATH_MAX];
    r = snprintf(dest, sizeof dest, "%s", _dest);
    free(_dest);
    if (r >= PATH_MAX)
    {
      msg_err_path_too_long(src);
      return -1;
    }

    /* Check for duplicate filename
     */
    if (path_status(dest) == EEXIST)
    {
      const size_t len_dest = strlen(dest);
      char dup_suffix[LEN_MAX_DUP_SUFFIX];
      unsigned int n = 1;
      do
      {
        set_dup_suffix(dup_suffix, st_time_var, n++);
        if (len_dest + strlen(dup_suffix) >= sizeof dest)
        {
          msg_err_path_too_long(src);
          return -1;
        }
        strcpy(dest + len_dest, dup_suffix);
      }
      while (path_status(dest) == EEXIST);

      verbose_printf(1, _("\
Duplicate filename at destination - appending time string...\n"));
    }

    static char parent_dir[PATH_MAX];

    strcpy(parent_dir, dest);

    gchar *_dest_bn = g_path_get_basename(dest);
    truncate_str(parent_dir, strlen(_dest_bn));
    g_free(_dest_bn);

    if (cli_user_options->want_dry_run == false)
    {
      int p_state_parent = path_status(parent_dir);
      if (p_state_parent == ENOENT)
      {
        if (!rmw_mkdir(parent_dir))
        {
          msg_success_mkdir(parent_dir);
        }
        else
        {
          msg_err_mkdir(parent_dir, __func__);
          return -1;
        }
      }
      else if (p_state_parent == -1)
        return p_state_parent;
    }

    int res = move_back(src, dest, cli_user_options->want_dry_run);


    if (!res)
    {
      printf("+'%s' -> '%s'\n", src, dest);

      int result = 0;
      if (cli_user_options->want_dry_run == false)
        result = remove(src_tinfo);

      if (result != 0)
        diag(DIAG_ERR, _("while removing .trashinfo file: '%s'\n"), src_tinfo);
      else
        verbose_printf(2, "-%s\n", src_tinfo);
    }
    else
    {
      msg_err_rename(src, dest);
      return res;
    }
  }
  else
  {
    if (p_state == ENOENT)
    {
      diag(DIAG_WARN, "'%s': %s\n", src, strerror(ENOENT));
      return ENOENT;
    }
    else
      return p_state;
  }

  return 0;
}


#if !defined DISABLE_CURSES
// creates a string containing the human readable size of the file and a
// 'D'(directory) or 'L'(link) (For regular files, only the size is displayed).
//
// example: '[4096 Kib] (D)'
//
static char *
create_file_details_str(const off_t size, const mode_t mode)
{
  char hr_size[LEN_MAX_HUMAN_READABLE_SIZE];
  make_size_human_readable(size, hr_size);

  char *file_details = malloc(LEN_MAX_FILE_DETAILS);
  if (!file_details)
    fatal_malloc();
  sn_check(snprintf
           (file_details, LEN_MAX_FILE_DETAILS, "[%s]", hr_size),
           LEN_MAX_FILE_DETAILS);

  if (S_ISDIR(mode))
    strcat(file_details, " (D)");
  else if (S_ISLNK(mode))
    strcat(file_details, " (L)");

  return file_details;
}


// A binary search based function to find the position
// where item should be inserted in a[low..high]
// Adapted from https://www.geeksforgeeks.org/c-program-for-binary-insertion-sort/
static int
binary_search(ITEM **a, ITEM *item, int low, int high)
{
  if (high <= low)
    return (strcasecmp(item_name(item), item_name(a[low])) >
            0) ? (low + 1) : low;

  int mid = (low + high) / 2;

  int r = strcasecmp(item_name(item), item_name(a[mid]));
  if (r == 0)
    return mid + 1;

  if (r > 0)
    return binary_search(a, item, mid + 1, high);
  return binary_search(a, item, low, mid - 1);
}

static void
insertion_sort(ITEM **a, const int n)
{
  ITEM *selected;
  int i, loc, j;

  for (i = 1; i < n; ++i)
  {
    j = i - 1;
    selected = a[i];

    // find location where selected should be inserted
    loc = binary_search(a, selected, 0, j);

    // Move all elements after location to create space
    while (j >= loc)
    {
      a[j + 1] = a[j];
      j--;
    }
    a[j + 1] = selected;
  }
  return;
}
#endif


/*
 * Returns the waste node on the same filesystem as dir (matched by device
 * number, dir_dev), best fitting dir. Among the same-device wastes it picks
 * the one sharing the longest path-component prefix with dir. Returns NULL if
 * no waste is on dir's filesystem.
 *
 * Device matching, not string prefix alone, is what issue #532 asked for
 * ("the trash of the current filesystem"): a $topdir trash on another mount
 * has a different st_dev and is excluded even when its path shares a prefix,
 * and the home trash is chosen from anywhere on the home filesystem even
 * though its own path sits below the current directory.
 *
 * A waste nested below dir serves a subdirectory, not where we are, so any
 * non-nested same-device waste beats it regardless of score; nested wastes
 * are chosen only when nothing else is on dir's filesystem. Within a tier,
 * ties keep the first node in list order, which preserves rmw's "configured
 * waste preferred over auto-discovered" rule: config entries precede the
 * discovered nodes, and the discovered home trash precedes discovered topdirs.
 */
static st_waste *
get_nearest_waste(st_waste *waste_head, const char *dir, dev_t dir_dev)
{
  st_waste *best = NULL;
  size_t best_score = 0;
  bool best_nested = true;

  for (st_waste * curr = waste_head; curr != NULL; curr = curr->next_node)
  {
    if (curr->dev_num != dir_dev)
      continue;

    const char *p = curr->parent;
    size_t i = 0;
    size_t last_sep = 0;

    while (p[i] && dir[i] && p[i] == dir[i])
    {
      if (dir[i] == '/')
        last_sep = i;
      i++;
    }

    /* Nested: dir is a proper ancestor of the waste's parent. */
    bool nested = (dir[i] == '\0' && p[i] == '/');

    /* Full credit only when the waste's directory contains dir (its parent is
       an ancestor of, or equal to, dir); otherwise credit the shared prefix
       up to the last path separator. */
    size_t score;
    if (p[i] == '\0' && (dir[i] == '/' || dir[i] == '\0'))
      score = i;
    else
      score = last_sep;

    if (best == NULL
        || (!nested && best_nested)
        || (nested == best_nested && score > best_score))
    {
      best_score = score;
      best_nested = nested;
      best = curr;
    }
  }

  return best;
}


/*
 * Non-interactive fallback for restore_select() when stdout is not a terminal
 * (piped or redirected, e.g. under the test suite). The ncurses menu cannot
 * run there, so print the active waste's path followed by its entries, sorted,
 * instead. This makes the "-s starts on the current filesystem's trash"
 * behavior scriptable and testable. See issue #532.
 */
static int
dump_active_waste(const st_waste *waste)
{
  printf("%s\n", waste->parent);

  struct dirent **namelist = NULL;
  int n = scandir(waste->files, &namelist, NULL, alphasort);
  if (n < 0)
  {
    /* the message call writes to stderr, which may change errno */
    int err = errno;
    msg_err_open_dir(waste->files, __func__, __LINE__);
    return err;
  }

  for (int i = 0; i < n; i++)
  {
    if (!isdotdir(namelist[i]->d_name))
      printf("%s\n", namelist[i]->d_name);
    free(namelist[i]);
  }
  free(namelist);

  return 0;
}


/*!
 * Displays a list of files that can be restored, user can select multiple
 * files using a curses-bases interface.
 *
 * If rmw isn't built with ncurses wide-character support enabled, a user
 * may experience this minor
 * @bug <a href="https://github.com/theimpossibleastronaut/rmw/issues/205">In some cases, not all files are displayed when using '-s'</a>
 */
int
restore_select(st_waste *waste_head, st_time *st_time_var,
               const rmw_options *cli_user_options)
{
  char cwdbuf[PATH_MAX];
  st_waste *waste_curr = NULL;
  if (getcwd(cwdbuf, sizeof cwdbuf) != NULL)
  {
    struct stat cwd_st;
    if (stat(cwdbuf, &cwd_st) == 0)
      waste_curr = get_nearest_waste(waste_head, cwdbuf, cwd_st.st_dev);
    else
      diag(DIAG_ERR, "stat: %s: %s\n", cwdbuf, strerror(errno));
  }
  else
    diag(DIAG_ERR, "getcwd: %s\n", strerror(errno));
  if (waste_curr == NULL)
    waste_curr = waste_head;
  /* Possible with an empty config when discovery is off or finds nothing;
     both the dump and the menu need a waste to browse. */
  if (waste_curr == NULL)
  {
    puts(_("No waste folders are available."));
    return 0;
  }

  /* Not a terminal (piped/redirected): the ncurses menu can't run, so dump
     the active waste non-interactively instead. This path works in every
     build, so -s stays scriptable even without curses. */
  if (!isatty(STDOUT_FILENO))
    return dump_active_waste(waste_curr);

#if defined DISABLE_CURSES
  (void) st_time_var;
  (void) cli_user_options;
  printf("This rmw was built without menu support\n");
  return 0;
#else
  const int start_line_bottom = 7;
  const int min_lines_required = start_line_bottom + 3;
  int c = 0;
  int restore_err_ctr = 0;
  initscr();
  do
  {
    int n_choices = 0;

    DIR *waste_dir = opendir(waste_curr->files);
    if (waste_dir == NULL)
    {
      /* we don't want errno to be changed because it's used in msg_error_open_dir()
       * but afaik, endwin() doesn't change errno */
      endwin();
      msg_err_open_dir(waste_curr->files, __func__, __LINE__);
      exit(errno);
    }

    if (LINES < min_lines_required)
    {
      endwin();
      printf(_
             (_
              ("Your terminal only has %d lines. A minimum of %d lines is required.\n")),
             LINES, min_lines_required);
      dispose_waste(waste_head);
      exit(EXIT_FAILURE);
    }
    cbreak();
    noecho();
    keypad(stdscr, TRUE);
    clear();
    mvprintw(0, 0, _("Reading %s..."), waste_curr->files);
    refresh();

    struct dirent *entry = NULL;
    // First, get the number of directory entries...
    while ((entry = readdir(waste_dir)) != NULL)
    {
      if (isdotdir(entry->d_name))
        continue;

      n_choices++;
    }

    // Now that we have the number of directory entries, we can
    // allocate memory for all the choices (using n_choices)
    // https://tldp.org/HOWTO/NCURSES-Programming-HOWTO/menus.html
    //
    // Why is the '+1' needed here? (rmw segfaults without it)
    ITEM **my_items = (ITEM **) calloc(n_choices + 1, sizeof(ITEM *));
    if (!my_items)
      fatal_malloc();
    const int n_counted = n_choices;

    rewinddir(waste_dir);
    n_choices = 0;

    while ((entry = readdir(waste_dir)) != NULL)
    {
      if (isdotdir(entry->d_name))
        continue;

      /* the directory can gain entries between the two passes */
      if (n_choices == n_counted)
        break;

      char *tmp_path = join_paths(waste_curr->files, entry->d_name);
      // this is used to get the size and mode of the file
      struct stat st;
      if (lstat(tmp_path, &st))
        msg_err_lstat(tmp_path, __func__, __LINE__);
      free(tmp_path);

      char *m_dir_entry = malloc(strlen(entry->d_name) + 1);
      if (!m_dir_entry)
        fatal_malloc();
      strcpy(m_dir_entry, entry->d_name);

      char *file_details = create_file_details_str(st.st_size, st.st_mode);

      my_items[n_choices] = new_item(m_dir_entry, file_details);
      if (my_items[n_choices] == NULL)
      {
        endwin();
        diag(DIAG_ERR, "new_item: %s\n%s\n", strerror(errno), m_dir_entry);
        if (closedir(waste_dir))
          diag(DIAG_ERR, "closedir: %s\n", strerror(errno));
        free(my_items);
        dispose_waste(waste_head);
        exit(EXIT_FAILURE);
      }

      n_choices++;
    }

    if (closedir(waste_dir))
      msg_err_close_dir(waste_curr->files, __func__, __LINE__);

    insertion_sort(my_items, n_choices);
    clear();
    MENU *my_menu = new_menu((ITEM **) my_items);
    set_menu_format(my_menu, LINES - start_line_bottom - 1, 1);
    menu_opts_off(my_menu, O_ONEVALUE);

    mvprintw(LINES - start_line_bottom, 0, "== %s ==", waste_curr->files);
    mvprintw(LINES - (start_line_bottom - 1), 0,
             ngettext("== contains %d file ==", "== contains %d files ==",
                      n_choices), n_choices);

    /* TRANSLATORS: I believe the words between the < and > can be translated
     */
    mvprintw(LINES - (start_line_bottom - 3), 0,
             _("<CURSOR-RIGHT / CURSOR-LEFT> - switch waste folders"));
    mvprintw(LINES - (start_line_bottom - 4), 0, _("\
<SPACE> - select or unselect an item. / <ENTER> - restore selected items"));
    mvprintw(LINES - (start_line_bottom - 5), 0, _("q, x, or <ESC> - quit"));
    post_menu(my_menu);
    refresh();

    do
    {
      c = getch();
      switch (c)
      {
      case KEY_DOWN:
        menu_driver(my_menu, REQ_DOWN_ITEM);
        break;
      case KEY_UP:
        menu_driver(my_menu, REQ_UP_ITEM);
        break;
      case KEY_LEFT:
        if (waste_curr->prev_node != NULL)
          waste_curr = waste_curr->prev_node;
        else
          c = 0;
        break;
      case KEY_RIGHT:
        if (waste_curr->next_node != NULL)
          waste_curr = waste_curr->next_node;
        else
          c = 0;
        break;
      case KEY_NPAGE:
        menu_driver(my_menu, REQ_SCR_DPAGE);
        break;
      case KEY_PPAGE:
        menu_driver(my_menu, REQ_SCR_UPAGE);
        break;
      case ' ':
        menu_driver(my_menu, REQ_TOGGLE_ITEM);
        break;
      }
    }

    while (c != KEY_RIGHT && c != KEY_LEFT && c != MENU_KEY_ENTER
           && c != MENU_KEY_ESC && c != 'q' && c != 'x');
    // using 'q' to exit will be deprecated some day

    if (c == MENU_KEY_ENTER)
    {
      endwin();
      putchar('\n');
      ITEM **items;
      items = menu_items(my_menu);

      int i;
      for (i = 0; i < item_count(my_menu); ++i)
      {
        if (item_value(items[i]) == TRUE)
        {
          char *recover_file =
            join_paths(waste_curr->files, item_name(items[i]));
          if (restore(recover_file, st_time_var, cli_user_options, waste_head)
              != 0)
            restore_err_ctr++;
          free(recover_file);
        }
      }
    }

    // Some demo menu code at
    // https://github.com/ThomasDickey/ncurses-snapshots/blob/master/test/demo_menus.c
    //
    // The menu must be unposted and freed before freeing items, otherwise valgrind reports
    // substantial memory leak
    unpost_menu(my_menu);
    free_menu(my_menu);

    int i;
    for (i = 0; i < n_choices; i++)
    {
      free((void *) item_name(my_items[i]));
      free((void *) item_description(my_items[i]));
      free_item(my_items[i]);
    }

    free(my_items);

  }
  while (c != MENU_KEY_ESC && c != 'q' && c != 'x' && c != MENU_KEY_ENTER);

  if (c != MENU_KEY_ENTER)
    endwin();

  return restore_err_ctr;
#endif
}

/*!
 * Restores files from the mrl
 * @param[in] items the paths of the items in the waste folders
 * @param[out] failed the items that couldn't be restored, each followed by a
 *   null byte
 */
int
undo_last_rmw(st_time *st_time_var, const
              rmw_options *cli_user_options, const GPtrArray *items, st_waste
              *waste_head, GString *failed)
{
  int r = 0;
  for (guint i = 0; i < items->len; i++)
  {
    const char *item = g_ptr_array_index(items, i);
    if (restore(item, st_time_var, cli_user_options, waste_head) != 0)
    {
      r++;
      g_string_append_len(failed, item, strlen(item) + 1);
    }
  }

  return r;
}

///////////////////////////////////////////////////////////////////////
#ifdef TEST_LIB

#include "test.h"

#define BUF_SIZE 80

#if !defined DISABLE_CURSES
static void
test_create_file_details_str(void)
{
  struct expected
  {
    char *name;
    off_t size;
    mode_t mode;
    char *out;
  } const data[] = {
    {"foo", 1204, S_IFDIR, "[1.1 KiB] (D)"},
    {"bar", 10000, S_IFLNK, "[9.7 KiB] (L)"},
    {"Hello", 28000000000000, S_IFREG, "[25.4 TiB]"},
    {"World On A String", 4096, S_IFDIR, "[4.0 KiB] (D)"},
  };

  int data_size = ARRAY_SIZE(data);
  int i = 0;
  while (i < data_size)
  {
    char *file_details = create_file_details_str(data[i].size, data[i].mode);
    fprintf(stderr, "file_details: %s\nExpected: %s\n\n", file_details,
            data[i].out);
    assert(strcmp(file_details, data[i].out) == 0);
    free(file_details);
    i++;
  }

  assert(i == data_size);

  return;
}
#endif

static void
test_get_nearest_waste(void)
{
  /* get_nearest_waste() only reads ->parent, ->dev_num, and ->next_node and
     does no filesystem I/O, so the paths below are pure fixtures -- they need
     not exist on disk. Devices: HOME = home filesystem, SUB = a separately-
     mounted subvolume, FLASH = a removable mount. The list is in realistic
     order: configured wastes first, then the discovered nodes (home trash
     before topdirs). "cfg" and "work" sit on the home fs; "child" and "flash"
     are discovered topdirs on their own mounts. "cfg" is a no-add configured
     trash (still a valid restore start). */
  enum { DEV_HOME = 1, DEV_SUB = 2, DEV_FLASH = 3, DEV_NONE = 4 };
  st_waste cfg = { 0 };
  st_waste work = { 0 };
  st_waste home = { 0 };
  st_waste child = { 0 };
  st_waste flash = { 0 };
  cfg.parent = "/home/u/.config-trash";
  cfg.dev_num = DEV_HOME;
  cfg.no_add = true;
  work.parent = "/home/u/work";
  work.dev_num = DEV_HOME;
  home.parent = "/home/u/.local/share/Trash";
  home.dev_num = DEV_HOME;
  child.parent = "/mnt/sub/.Trash-1000";
  child.dev_num = DEV_SUB;
  flash.parent = "/mnt/flash/.Trash-1000";
  flash.dev_num = DEV_FLASH;

  cfg.next_node = &work;
  work.next_node = &home;
  home.next_node = &child;
  child.next_node = &flash;
  st_waste *head = &cfg;

  /* From the home dir: every home-fs waste is nested below cwd, so they tie
     and list order decides -- the configured trash wins over the discovered
     home trash (config preferred over auto-discovered). */
  assert(get_nearest_waste(head, "/home/u", DEV_HOME) == &cfg);

  /* Deeper into the home tree: still a home-fs tie, still the earliest one. */
  assert(get_nearest_waste(head, "/home/u/src", DEV_HOME) == &cfg);

  /* Device match wins even with no shared path prefix at all: a home-fs cwd
     outside every waste's path still selects the earliest home-fs waste
     (the case the old prefix-only code returned NULL for). */
  assert(get_nearest_waste(head, "/opt/foo", DEV_HOME) == &cfg);

  /* From inside a WASTE's own directory, that waste's longer path prefix beats
     the earlier-listed cfg: containment outranks list order. */
  assert(get_nearest_waste(head, "/home/u/work/proj", DEV_HOME) == &work);

  /* Inside the subvolume mount: the device match selects its topdir trash,
     even though home-fs wastes are listed first (they're another filesystem). */
  assert(get_nearest_waste(head, "/mnt/sub/proj", DEV_SUB) == &child);

  /* On the flash mount, its trash is nearest by device. */
  assert(get_nearest_waste(head, "/mnt/flash/docs", DEV_FLASH) == &flash);

  /* A directory on a filesystem with no waste: no match. */
  assert(get_nearest_waste(head, "/var/tmp", DEV_NONE) == NULL);

  /* A same-device waste nested below the cwd loses to a non-nested one even
     when listed first: it serves a subdirectory, not where we are. */
  st_waste below = { 0 };
  st_waste home2 = { 0 };
  below.parent = "/home/u/src/proj/.waste";
  below.dev_num = DEV_HOME;
  home2.parent = "/home/u/.local/share/Trash";
  home2.dev_num = DEV_HOME;
  below.next_node = &home2;
  assert(get_nearest_waste(&below, "/home/u/src", DEV_HOME) == &home2);

  /* ...but when every same-device waste is nested, the first one wins. */
  assert(get_nearest_waste(&below, "/home/u", DEV_HOME) == &below);

  return;
}

int
main(void)
{
#if !defined DISABLE_CURSES
  test_create_file_details_str();
#endif
  test_get_nearest_waste();
  return 0;
}
#endif
