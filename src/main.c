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

#include "globals.h"
#include "main.h"
#include "utils.h"
#include "restore.h"
#include "config_rmw.h"
#include "purging.h"
#include "strings_rmw.h"
#include "messages.h"
#include "ficlone.h"
#include "trashinfo.h"
#include "topdir_trash.h"


static char *home_trash_dir_for(const char *home_dir);


/*!
 * Split the contents of the mrl file into items. Each one ends with a null
 * byte, or with a newline if rmw 0.10.0 or earlier wrote the file.
 *
 * @param[in,out] contents the returned array points into it
 */
static GPtrArray *
split_mrl(char *contents, const gsize len)
{
  if (memchr(contents, '\0', len) == NULL)
    g_strdelimit(contents, "\n", '\0');

  GPtrArray *items = g_ptr_array_new();
  for (char *item = contents; item < contents + len;
       item += strlen(item) + 1)
    if (*item != '\0')
      g_ptr_array_add(items, item);

  return items;
}


static int
process_mrl(st_waste *waste_head,
            st_time *st_time_var,
            const char *mrl_file, rmw_options *cli_user_options)
{
  enum
  {
    MRL_IS_EMPTY = 10,
  };
  char *contents = NULL;
  gsize len = 0;

  GError *error = NULL;
  if (!g_file_get_contents(mrl_file, &contents, &len, &error))
  {
    if (g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT))
    {
      g_error_free(error);
      puts(_("There are no items in the list - please check back later.\n"));
      return MRL_IS_EMPTY;
    }
    diag(DIAG_ERR, "%s\n", error->message);
    g_error_free(error);
    return -1;
  }

  /* Older versions wrote this instead of deleting the file */
  if (strcmp(contents, "[Empty]\n") == 0)
    len = 0;

  GPtrArray *items = split_mrl(contents, len);
  int res = 0;

  if (cli_user_options->most_recent_list)
  {
    for (guint i = 0; i < items->len; i++)
      puts(g_ptr_array_index(items, i));
    if (cli_user_options->want_undo)
      puts(_
           ("Skipping --undo-last because --most-recent-list was requested"));
  }
  else
  {
    GString *failed = g_string_new(NULL);
    if (undo_last_rmw(st_time_var, cli_user_options, items, waste_head,
                      failed) != 0)
      res = EXIT_FAILURE;

    if (cli_user_options->want_dry_run == false)
    {
      if (failed->len == 0)
      {
        if (unlink(mrl_file) != 0)
          diag(DIAG_ERR, "unlink: %s\n%s in %s\n", mrl_file,
               strerror(errno), __func__);
      }
      else if (!g_file_set_contents(mrl_file, failed->str, failed->len,
                                    &error))
      {
        diag(DIAG_ERR, "%s\n", error->message);
        g_error_free(error);
      }
    }
    g_string_free(failed, TRUE);
  }

  g_ptr_array_free(items, TRUE);
  g_free(contents);
  return res;
}


/*!
 * When a file has been successfully rmw'ed, add the filename to
 * a linked list.
 */
static st_removed *
add_removal(st_removed *removals, const char *file)
{
  if (removals == NULL)
  {
    st_removed *temp_node = (st_removed *) malloc(sizeof(st_removed));
    if (!temp_node)
      fatal_malloc();
    removals = temp_node;
  }
  else
  {
    if (!(removals->next_node = (st_removed *) malloc(sizeof(st_removed))))
      fatal_malloc();
    removals = removals->next_node;
  }
  removals->next_node = NULL;
  bufchk_len(strlen(file) + 1, sizeof removals->file, __func__, __LINE__);
  strcpy(removals->file, file);
  return removals;
}


/*!
 * Create a new undo_file (lastrmw)
 */
static void
create_undo_file(st_removed *removals_head, const char *mrl_file)
{
  FILE *fp = fopen(mrl_file, "w");
  if (fp)
  {
    st_removed *st_removals_list = removals_head;
    while (st_removals_list != NULL)
    {
      fprintf(fp, "%s%c", st_removals_list->file, '\0');
      st_removals_list = st_removals_list->next_node;
    }
    close_file(&fp, mrl_file, __func__);
  }
  else
    open_err(mrl_file, __func__);

  return;
}


/*!
 * recursively remove all nodes of an object of type @ref st_removed
 */
static void
dispose_removed(st_removed *node)
{
  if (node != NULL)
  {
    dispose_removed(node->next_node);
    free(node);
  }

  return;
}


static void
list_waste_folders(st_waste *waste_head)
{
  // Directories that are not on attached medium are not included in
  // the waste linked list, so we can just assign true here.
  const bool is_attached = true;

  st_waste *waste_curr = waste_head;
  while (waste_curr != NULL)
  {
    show_folder_line(waste_curr->parent, waste_curr->removable, is_attached,
                     waste_curr->no_add);
    waste_curr = waste_curr->next_node;
  }

  return;
}

/*!
 * Find a name that is unused in both waste->files and waste->info, and claim
 * it by creating the .trashinfo (only the name is chosen for a dry run).
 *
 * @return 0 on success, otherwise the error from create_trashinfo()
 */
static int
claim_waste_name(rmw_target *target, st_waste *waste, st_time *st_time_var,
                 const bool want_dry_run)
{
  char *files_path = join_paths(waste->files, target->base_name);
  char *info_path = join_paths(waste->info, target->base_name);
  char suffix[LEN_MAX_DUP_SUFFIX];
  unsigned int n = 0;
  int result;

  do
  {
    set_dup_suffix(suffix, st_time_var, n++);
    sn_check(snprintf(target->waste_dest_name, sizeof target->waste_dest_name,
                      "%s%s", files_path, suffix),
             sizeof target->waste_dest_name);
    sn_check(snprintf(target->info_dest_name, sizeof target->info_dest_name,
                      "%s%s%s", info_path, suffix, trashinfo_ext),
             sizeof target->info_dest_name);

    if (path_status(target->waste_dest_name) == EEXIST)
      result = EEXIST;
    else if (want_dry_run)
      result = path_status(target->info_dest_name) == EEXIST ? EEXIST : 0;
    else
      result = create_trashinfo(target, waste, st_time_var);
  }
  while (result == EEXIST);

  free(files_path);
  free(info_path);
  return result;
}

/*!
 * Remove the .trashinfo made by claim_waste_name() after a failed move. It is
 * kept if the move left a copy in the waste folder, as ficlone_move() does
 * when a directory was copied but the original could not be fully removed.
 */
static void
release_waste_name(const rmw_target *target)
{
  if (path_status(target->waste_dest_name) == ENOENT
      && unlink(target->info_dest_name) != 0)
    diag(DIAG_ERR, "unlink: %s\n", strerror(errno));
}

typedef enum
{
  TARGET_OK,
  TARGET_SKIP,
  TARGET_ERROR
} target_status;

/*!
 * Check whether real_path is a waste folder, or is inside one.
 */
static bool
is_within_waste(const st_waste *waste, const char *real_path)
{
  return strncmp(waste->parent, real_path, strlen(waste->parent)) == 0;
}

static void
msg_warn_within_waste(const char *cli_arg)
{
  diag(DIAG_WARN,
       _("%s resides within a waste folder and has been ignored\n"), cli_arg);
}

/*!
 * Check that a command-line argument is something rmw may remove, and fill in
 * the target. Prints the reason if it isn't.
 *
 * @param[out] path the argument without trailing slashes (size PATH_MAX);
 *   target->base_name points into it
 * @param[out] target real_path must be freed if TARGET_OK is returned
 */
static target_status
init_target(const char *cli_arg, char *path, rmw_target *target,
            const st_waste *waste_head, const char *home_dir,
            const bool want_top_level_bypass)
{
  if (*cli_arg == '\0')
  {
    puts("skipping empty string");
    return TARGET_SKIP;
  }

  if (snprintf(path, PATH_MAX, "%s", cli_arg) >= PATH_MAX)
  {
    msg_err_path_too_long(cli_arg);
    return TARGET_ERROR;
  }
  trim_char('/', path);

  /* an argument that's all slashes (e.g. "/", "//") trims to nothing:
     that's the root directory */
  if (*path == '\0')
  {
    puts(_("\n\
Your single slash has been ignored. You walk to the market\n\
in the town square and purchase a Spear of Destiny. You walk to\n\
the edge of the forest and find your enemy. You attack, causing\n\
damage of 5000 hp. You feel satisfied.\n"));
    return TARGET_SKIP;
  }

  const char *last_slash = strrchr(path, '/');
  target->base_name = last_slash != NULL ? last_slash + 1 : path;
  if (isdotdir(target->base_name))
  {
    printf("refusing to ReMove '.' or '..' directory: skipping '%s'\n",
           cli_arg);
    return TARGET_SKIP;
  }

  struct stat st;
  int p_state = stat_path(path, &st);
  if (p_state != EEXIST)
  {
    if (p_state == ENOENT)
      msg_warn_file_not_found(cli_arg);
    return TARGET_SKIP;
  }

  target->dev_num = st.st_dev;
  target->real_path = resolve_path(path, target->base_name);
  if (target->real_path == NULL)
    return TARGET_ERROR;

  if (strcmp(target->real_path, home_dir) == 0)
  {
    puts(_("Skipping requested ReMoval of your HOME directory"));
    free(target->real_path);
    return TARGET_SKIP;
  }

  if (!want_top_level_bypass && count_chars('/', target->real_path) == 1)
  {
    printf(_("Skipping requested ReMoval of %s\n"), target->real_path);
    free(target->real_path);
    return TARGET_SKIP;
  }

  for (const st_waste *w = waste_head; w != NULL; w = w->next_node)
  {
    if (is_within_waste(w, target->real_path))
    {
      msg_warn_within_waste(cli_arg);
      free(target->real_path);
      return TARGET_SKIP;
    }
  }

  return TARGET_OK;
}

typedef enum
{
  MOVE_OK,
  MOVE_UNREACHABLE,             /* can't be moved to this waste folder */
  MOVE_FAILED,                  /* another waste folder wouldn't help; the
                                   error has been reported */
  MOVE_NO_TRASHINFO             /* the error has been reported */
} move_status;

/*!
 * A purge of dangling .trashinfo files (-off) in another process can remove
 * this one while the move is still in progress. Put it back if so.
 */
static void
ensure_trashinfo(rmw_target *target, st_waste *waste, st_time *st_time_var)
{
  if (path_status(target->info_dest_name) == ENOENT)
    create_trashinfo(target, waste, st_time_var);
}

/*!
 * Move a target to one waste folder, along with its .trashinfo.
 */
static move_status
move_to_waste(const char *cli_arg, const char *path, rmw_target *target,
              st_waste *waste, st_time *st_time_var, const bool want_dry_run)
{
  const bool same_dev = waste->dev_num == target->dev_num;
  const bool can_reflink = is_ficlone_fs(path);

  /* "no-add" folders are never a removal destination */
  if (waste->no_add
      || !(same_dev || (waste->is_ficlone_fs && can_reflink))
      || get_trashinfo_path(target, waste) == NULL)
    return MOVE_UNREACHABLE;

  if (claim_waste_name(target, waste, st_time_var, want_dry_run) != 0)
    return MOVE_NO_TRASHINFO;

  if (want_dry_run)
    return MOVE_OK;

  if (same_dev)
  {
    if (rename(path, target->waste_dest_name) == 0)
    {
      ensure_trashinfo(target, waste, st_time_var);
      return MOVE_OK;
    }

    if (errno != EXDEV)
    {
      msg_err_rename(cli_arg, target->waste_dest_name);
      release_waste_name(target);
      return MOVE_FAILED;
    }
  }

  /* On another device, or on the same device but a different mount (e.g. a
     bind mount), which rename can't cross. A reflink may work. */
  if (can_reflink && ficlone_move(path, target->waste_dest_name) == 0)
  {
    ensure_trashinfo(target, waste, st_time_var);
    return MOVE_OK;
  }

  release_waste_name(target);
  return MOVE_UNREACHABLE;
}

/*!
 * Add the spec trash for the target's filesystem to the waste list, creating
 * the directories if needed:
 *   - home filesystem  -> the home trash ($XDG_DATA_HOME/Trash), which uses
 *     absolute paths (no media_root)
 *   - other filesystem -> the $topdir trash for its mount
 *
 * @return the new node, or NULL if there is no such trash, it is already in
 *   the list (so it has been tried), or it is a "no-add" folder
 */
static st_waste *
add_fallback_waste(st_config *st_config_data, const rmw_target *target,
                   const char *home_dir)
{
  st_waste **waste_head = &st_config_data->st_waste_folder_props_head;
  char *mount = NULL;
  char *trash;
  struct stat st;
  if (lstat(home_dir, &st) == 0 && target->dev_num == st.st_dev)
    trash = home_trash_dir_for(home_dir);
  else
    trash = find_topdir_trash(target->real_path, get_user_uid_str(), &mount);
  if (trash == NULL)
    return NULL;

  char *files = join_paths(trash, "files");
  char *info = join_paths(trash, "info");

  if (find_waste(*waste_head, trash) != NULL
      || is_no_add_folder(st_config_data, trash)
      || (path_status(files) == ENOENT && rmw_mkdir(files) != 0)
      || (path_status(info) == ENOENT && rmw_mkdir(info) != 0)
      || lstat(trash, &st) != 0)
  {
    free(trash);
    free(files);
    free(info);
    free(mount);
    return NULL;
  }

  verbose_printf(1, "fallback trash: %s\n", trash);
  return append_waste(waste_head, trash, files, info, mount, st.st_dev,
                      is_ficlone_fs(trash));
}

static int
remove_to_waste(const int argc,
                char *const argv[],
                st_config *st_config_data,
                st_time *st_time_var,
                const st_loc *st_location,
                const rmw_options *cli_user_options)
{
  st_removed *confirmed_removals_list = NULL;
  st_removed *confirmed_removals_list_head = NULL;
  const bool want_dry_run = cli_user_options->want_dry_run;

  int n_err = 0;
  int removed_files_ctr = 0;
  for (int file_arg = optind; file_arg < argc; file_arg++)
  {
    const char *cli_arg = argv[file_arg];
    char path[PATH_MAX];
    rmw_target target;

    target_status t_status =
      init_target(cli_arg, path, &target,
                  st_config_data->st_waste_folder_props_head,
                  st_location->home_dir,
                  cli_user_options->want_top_level_bypass);
    if (t_status == TARGET_ERROR)
      n_err++;
    if (t_status != TARGET_OK)
      continue;

    move_status m_status = MOVE_UNREACHABLE;
    bool trashinfo_failed = false;
    for (st_waste *w = st_config_data->st_waste_folder_props_head;
         w != NULL && m_status != MOVE_OK && m_status != MOVE_FAILED;
         w = w->next_node)
    {
      m_status =
        move_to_waste(cli_arg, path, &target, w, st_time_var, want_dry_run);
      trashinfo_failed |= m_status == MOVE_NO_TRASHINFO;
    }

    if (m_status != MOVE_OK && m_status != MOVE_FAILED)
    {
      st_waste *fallback =
        add_fallback_waste(st_config_data, &target, st_location->home_dir);
      if (fallback != NULL)
      {
        /* init_target() couldn't check this one */
        if (is_within_waste(fallback, target.real_path))
        {
          msg_warn_within_waste(cli_arg);
          free(target.real_path);
          continue;
        }
        m_status = move_to_waste(cli_arg, path, &target, fallback,
                                 st_time_var, want_dry_run);
        trashinfo_failed |= m_status == MOVE_NO_TRASHINFO;
      }
    }
    free(target.real_path);

    if (m_status != MOVE_OK)
    {
      printf(_(" :'%s' not ReMoved:\n"), cli_arg);
      if (trashinfo_failed || m_status == MOVE_FAILED)
        n_err++;
      else
        printf(_
               ("No WASTE folder defined in '%s' that resides on the same filesystem.\n"),
               st_location->config_file);
      continue;
    }

    verbose_printf(1, "'%s' -> '%s'\n", cli_arg, target.waste_dest_name);
    removed_files_ctr++;
    if (!want_dry_run)
    {
      confirmed_removals_list =
        add_removal(confirmed_removals_list, target.waste_dest_name);
      if (confirmed_removals_list_head == NULL)
        confirmed_removals_list_head = confirmed_removals_list;
    }
  }

  if (confirmed_removals_list_head != NULL)
  {
    create_undo_file(confirmed_removals_list_head, st_location->mrl_file);
    dispose_removed(confirmed_removals_list_head);
  }

  printf(ngettext
         ("%d item was removed to the waste folder",
          "%d items were removed to the waste folder", removed_files_ctr),
         removed_files_ctr);
  putchar('\n');

  return n_err;
}


/* Returns a newly-malloc'd path to $XDG_DATA_HOME/Trash (or
 * $home_dir/.local/share/Trash if XDG_DATA_HOME is unset). */
static char *
home_trash_dir_for(const char *home_dir)
{
  const char *xdg_data = getenv("XDG_DATA_HOME");
  if (xdg_data != NULL && *xdg_data != '\0')
    return join_paths(xdg_data, "Trash");
  char *xdg_default = join_paths(home_dir, ".local/share");
  char *trash = join_paths(xdg_default, "Trash");
  free(xdg_default);
  return trash;
}


/* After parse_config_file(), augment the in-memory waste list with any
 * spec-compliant topdir trash directories that already exist on disk.
 * This lets restore/list/purge/orphan_maint discover trashes that were
 * created by the remove_to_waste() fallback in earlier invocations
 * (i.e. trash dirs not listed in rmwrc). */
static void
discover_existing_topdir_trashes(st_config *st_config_data,
                                 const st_loc *st_location)
{
  char *home_trash_dir = home_trash_dir_for(st_location->home_dir);

  struct stat st;
  dev_t home_dev = 0;
  if (lstat(st_location->home_dir, &st) == 0)
    home_dev = st.st_dev;

  st_mount_trash *mts =
    build_mount_trash_list(st_config_data->uid, home_trash_dir, home_dev);

  for (st_mount_trash *n = mts; n != NULL; n = n->next)
  {
    if (path_status(n->trash_dir) != EEXIST)
      continue;
    if (path_status(n->files_dir) != EEXIST)
      continue;
    if (path_status(n->info_dir) != EEXIST)
      continue;

    if (find_waste(st_config_data->st_waste_folder_props_head, n->trash_dir)
        || is_no_add_folder(st_config_data, n->trash_dir))
      continue;

    struct stat tst;
    if (lstat(n->trash_dir, &tst) != 0)
      continue;

    char *parent = strdup(n->trash_dir);
    char *files = strdup(n->files_dir);
    char *info = strdup(n->info_dir);
    char *media_root = n->mount_path != NULL ? strdup(n->mount_path) : NULL;
    if (!parent || !files || !info || (n->mount_path != NULL && !media_root))
      fatal_malloc();
    append_waste(&st_config_data->st_waste_folder_props_head, parent, files,
                 info, media_root, tst.st_dev, n->is_ficlone_fs);

    verbose_printf(2, "discovered topdir trash: %s\n", n->trash_dir);
  }

  free_mount_trash_list(mts);
  free(home_trash_dir);
}


/* With -l -v: show spec $topdir locations on eligible mounts that aren't in
 * the waste list yet — where a trash dir would be created on demand. */
static void
list_candidate_topdirs(const st_config *st_config_data,
                       const st_loc *st_location)
{
  char *home_trash_dir = home_trash_dir_for(st_location->home_dir);

  struct stat st;
  dev_t home_dev = 0;
  if (lstat(st_location->home_dir, &st) == 0)
    home_dev = st.st_dev;

  st_mount_trash *mts =
    build_mount_trash_list(st_config_data->uid, home_trash_dir, home_dev);

  bool have_header = false;
  for (st_mount_trash *n = mts; n != NULL; n = n->next)
  {
    if (find_waste(st_config_data->st_waste_folder_props_head, n->trash_dir)
        || is_no_add_folder(st_config_data, n->trash_dir))
      continue;

    if (!have_header)
    {
      printf(_("\nCandidate trash locations (created when needed):\n"));
      have_header = true;
    }
    printf("  %s\n", n->trash_dir);
  }

  free_mount_trash_list(mts);
  free(home_trash_dir);
}


static const st_loc *
get_locations(const char *alt_config_file)
{
  const char mrl_file_basename[] = "mrl";
  const char purge_time_file_basename[] = "purge-time";

  static st_loc x;

  const char *enable_test = getenv(ENV_RMW_FAKE_HOME);
  if (enable_test != NULL)
  {
    static char s_xdg_data[PATH_MAX];
    static char s_xdg_config[PATH_MAX];
    sn_check(snprintf(s_xdg_data, sizeof s_xdg_data,
                      "%s/.local/share", enable_test), sizeof s_xdg_data);
    sn_check(snprintf(s_xdg_config, sizeof s_xdg_config,
                      "%s/.config", enable_test), sizeof s_xdg_config);
    setenv("HOME", enable_test, 1);
    setenv("XDG_DATA_HOME", s_xdg_data, 1);
    setenv("XDG_CONFIG_HOME", s_xdg_config, 1);
  }

  x.home_dir = getenv("HOME");
  if (x.home_dir == NULL)
    return NULL;

  if (enable_test)
    verbose_printf(2, "%s:%s\n", ENV_RMW_FAKE_HOME, enable_test);
  verbose_printf(2, "home_dir: %s\n", x.home_dir);

  static char s_data_dir[PATH_MAX];
  char *tmp = canfigger_data_dir(PACKAGE_STRING);
  if (!tmp)
    return NULL;
  sn_check(snprintf(s_data_dir, sizeof s_data_dir, "%s", tmp),
           sizeof s_data_dir);
  free(tmp);
  x.data_dir = s_data_dir;

  verbose_printf(2, "data_dir: %s\n", x.data_dir);

  char *default_config_file = canfigger_config_file("rmwrc");
  if (!default_config_file)
    return NULL;

  gchar *config_dir = g_path_get_dirname(default_config_file);

  verbose_printf(2, "config_dir: %s\n", config_dir);

  int p_state = path_status(config_dir);
  if (p_state == ENOENT)
  {
    if (!rmw_mkdir(config_dir))
      msg_success_mkdir(config_dir);
    else
    {
      msg_err_mkdir(config_dir, __func__);
      exit(errno);
    }
  }
  else if (p_state == -1)
    exit(p_state);

  g_free(config_dir);

  static char s_config_file[PATH_MAX];

  if (alt_config_file == NULL)
  {
    sn_check(snprintf
             (s_config_file, sizeof s_config_file, "%s", default_config_file),
             sizeof s_config_file);
    x.config_file = s_config_file;
  }
  else
    x.config_file = alt_config_file;

  free(default_config_file);

  verbose_printf(2, "config_file: %s\n", x.config_file);

  if ((p_state = path_status(x.config_file)) == ENOENT)
  {
    FILE *fp = fopen(x.config_file, "w");
    if (fp)
    {
      puts(_("Creating default configuration file:"));
      printf("  %s\n\n", x.config_file);

      print_config(fp);
      close_file(&fp, x.config_file, __func__);

      /* First-run notice: rmw now works with no configuration, so tell the
       * user where files go by default and how to keep them separate. Shown
       * only on the run that creates the config. */
      puts(_("\
rmw moves each file to the trash on its own filesystem. Files on your\n\
home filesystem go to ~/.local/share/Trash, the same trash your desktop\n\
uses. To keep rmw's files in a separate folder instead, uncomment\n\
'WASTE = $HOME/.local/share/Waste' in the configuration file above.\n"));
    }
    else
    {
      open_err(x.config_file, __func__);
      puts(_("Unable to read or write a configuration file."));
      exit(errno);
    }
  }
  else if (p_state == -1)
    exit(p_state);

  static char s_mrl_file[PATH_MAX];
  char *m_tmp_str = join_paths(x.data_dir, mrl_file_basename);
  sn_check(snprintf(s_mrl_file, sizeof s_mrl_file, "%s", m_tmp_str),
           sizeof s_mrl_file);

  free(m_tmp_str);
  x.mrl_file = s_mrl_file;

  static char s_purge_time_file[PATH_MAX];
  m_tmp_str = join_paths(x.data_dir, purge_time_file_basename);
  sn_check(snprintf
           (s_purge_time_file, sizeof s_purge_time_file, "%s", m_tmp_str),
           sizeof s_purge_time_file);

  free(m_tmp_str);
  x.purge_time_file = s_purge_time_file;

  verbose_printf(2, "mrl_file: %s\n", x.mrl_file);
  verbose_printf(2, "purge_time_file: %s\n", x.purge_time_file);

  return &x;
}


int
main(const int argc, char *const argv[])
{
#ifdef ENABLE_NLS
  static char *locale_dir;
  locale_dir = getenv("RMW_LOCALEDIR");
  if (!locale_dir)
    locale_dir = LOCALEDIR;

  setlocale(LC_ALL, "");
  bindtextdomain(PACKAGE_STRING, locale_dir);
  textdomain(PACKAGE_STRING);
#endif

  rmw_options cli_user_options;
  init_rmw_options(&cli_user_options);
  parse_cli_options(argc, argv, &cli_user_options);

  verbose_printf(2, "PATH_MAX = %d\n", PATH_MAX);

#ifdef HAVE_FICLONE
  verbose_printf(2, "ficlone support: true\n");
#else
  verbose_printf(2, "ficlone support: false\n");
#endif

  const st_loc *st_location = get_locations(cli_user_options.alt_config_file);
  if (st_location == NULL)
  {
    diag(DIAG_ERR, "%s", _("while getting the path to your home directory\n"));
    return 1;
  }

  int p_state = 0;
  if ((p_state = path_status(st_location->data_dir)) == -1)
    exit(p_state);

  bool init_data_dir = (p_state == ENOENT);

  if (init_data_dir)
  {
    if (!rmw_mkdir(st_location->data_dir))
    {
      msg_success_mkdir(st_location->data_dir);
    }
    else
    {
      msg_err_mkdir(st_location->data_dir, __func__);
      printf(_("\
unable to create config and data directory\n\
Please check your configuration file and permissions\
\n\
\n"));
      printf(_("Unable to continue. Exiting...\n"));
      return errno;
    }
  }

  st_config st_config_data;
  init_config_data(&st_config_data);
  parse_config_file(&cli_user_options, &st_config_data, st_location);
  /* Discovery scans real mount points, so tests suppress it. RMW_DISCOVERY
   * (on/off) is authoritative when set; otherwise fall back to the deprecated
   * RMW_FAKE_HOME (implies off) / RMW_CHECK_DISCOVERY (forces on) pair. */
  bool run_discovery;
  const char *discovery_env = getenv(ENV_RMW_DISCOVERY);
  if (discovery_env != NULL)
    run_discovery = strcmp(discovery_env, "off") != 0;
  else
    run_discovery = getenv(ENV_RMW_FAKE_HOME) == NULL
      || getenv(ENV_RMW_CHECK_DISCOVERY) != NULL;

  /* Only commands that act on every trash need the full mount scan; probing
   * all mounts can stall while an idle USB drive resumes (issue #574). A plain
   * removal skips it: remove_to_waste()'s per-file fallback probes only the
   * mount the file lives on (already awake). An explicit --purge scans, but the
   * automatic time-based purge that piggybacks on a removal deliberately does
   * not, so removals never wake another drive. */
  bool command_needs_discovery = cli_user_options.list
    || cli_user_options.want_restore
    || cli_user_options.want_selection_menu
    || cli_user_options.most_recent_list
    || cli_user_options.want_undo
    || cli_user_options.want_orphan_chk
    || cli_user_options.want_purge;

  /* A reflink-capable source can be routed cross-mount into a pre-existing
     trash on a sibling reflink filesystem, which only the full scan can find.
     So a plain removal still probes when any file being removed lives on such
     a filesystem; a removal from a non-reflink fs skips the scan (issue #574
     -- avoids waking an idle drive for the common home-trash case). */
  if (run_discovery && !command_needs_discovery)
  {
    for (int i = optind; i < argc; i++)
      if (is_ficlone_fs(argv[i]))
      {
        command_needs_discovery = true;
        break;
      }
  }

  if (run_discovery && command_needs_discovery)
    discover_existing_topdir_trashes(&st_config_data, st_location);

  if (cli_user_options.list)
  {
    list_waste_folders(st_config_data.st_waste_folder_props_head);
    /* gated like discovery above, so tests don't see host mounts */
    if (verbose && run_discovery)
      list_candidate_topdirs(&st_config_data, st_location);
    dispose_config(&st_config_data);
    return 0;
  }

  st_time st_time_var;
  init_time_vars(&st_time_var);

  int orphan_ctr = 0;
  /* The automatic time-based purge can't do anything when purging is
     disabled (expire_age = 0), so don't even read/update the purge-time file
     then. An explicit -g/--purge/--empty (want_purge) still runs. */
  if (cli_user_options.want_purge
      || (st_config_data.expire_age
          && is_time_to_purge(&st_time_var, st_location->purge_time_file)))
  {
    if (!st_config_data.force_required || cli_user_options.force)
      purge(&st_config_data, &cli_user_options, &st_time_var, &orphan_ctr);
    else
      printf(_("purge has been skipped: use -f or --force\n"));
  }

  if (cli_user_options.want_orphan_chk)
  {
    orphan_maint(st_config_data.st_waste_folder_props_head, &st_time_var,
                 &orphan_ctr);
    dispose_config(&st_config_data);
    return 0;
  }

  if (cli_user_options.want_selection_menu)
  {
    int r =
      restore_select(st_config_data.st_waste_folder_props_head, &st_time_var,
                     &cli_user_options);
    dispose_config(&st_config_data);
    return r != 0 ? EXIT_FAILURE : 0;
  }

  if (cli_user_options.most_recent_list || cli_user_options.want_undo)
  {
    int res =
      process_mrl(st_config_data.st_waste_folder_props_head, &st_time_var,
                  st_location->mrl_file, &cli_user_options);
    dispose_config(&st_config_data);
    return res;
  }

  if (cli_user_options.want_restore)
  {
    int r = 0;
    /* subtract 1 from optind otherwise the first file in the list isn't
     * restored
     */
    int file_arg = 0;
    for (file_arg = optind - 1; file_arg < argc; file_arg++)
    {
      if (restore(argv[file_arg], &st_time_var, &cli_user_options,
                  st_config_data.st_waste_folder_props_head) != 0)
        r++;
    }

    dispose_config(&st_config_data);

    /* The count itself could wrap around to an exit status of 0 */
    return r != 0 ? EXIT_FAILURE : 0;
  }

  if (optind < argc)
  {
    int result = remove_to_waste(argc,
                                 argv,
                                 &st_config_data,
                                 &st_time_var,
                                 st_location,
                                 &cli_user_options);

    if (result)
    {
      dispose_config(&st_config_data);
      /* Don't need to print any messages here. Any warnings or errors
       * should have been sent to stdout when they happened */
      return EXIT_FAILURE;
    }
  }
  else if (!cli_user_options.want_purge &&
           !cli_user_options.want_empty_trash && !init_data_dir)
  {
    printf(_("Insufficient command line arguments given;\n\
Enter '%s -h' for more information\n"), argv[0]);
  }

  dispose_config(&st_config_data);

  return 0;
}
