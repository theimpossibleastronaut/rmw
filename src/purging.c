/*
This file is part of rmw<https://theimpossibleastronaut.github.io/rmw-website/>

Copyright (C) 2012-2023  Andy Alt (arch_stanton5995@proton.me)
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
#include "parse_cli_options.h"
#include "purging.h"
#include "messages.h"
#include "utils.h"
#include "trashinfo.h"


enum
{
  CONTINUE
};

/*!
 * Called in main() to determine whether or not purge() was run today, reads
 * and writes to the 'lastpurge` file. If it hasn't been run today, the
 * current day will be written. If 'lastpurge' doesn't exist, it gets
 * created.
 */
bool
is_time_to_purge(st_time *st_time_var, const char *file)
{
  const int BUF_TIME = 80;

  FILE *fp = fopen(file, "r");
  bool init = (fp);
  if (fp)
  {
    char time_prev[BUF_TIME];

    if (fgets(time_prev, sizeof time_prev, fp) == NULL)
    {
      diag(DIAG_ERR, "while getting line from %s\n", file);
      perror(__func__);
      close_file(&fp, file, __func__);
      exit(EXIT_FAILURE);
    }

    trim_whitespace(time_prev);
    close_file(&fp, file, __func__);

    if ((st_time_var->now - atoll(time_prev)) < SECONDS_IN_A_DAY)
      return false;
  }

  fp = fopen(file, "w");
  if (fp)
  {
    fprintf(fp, "%lld\n", (long long)st_time_var->now);
    close_file(&fp, file, __func__);

    /*
     * if this is the first time the file got created, it's very likely
     * indeed that purge does not need to run. Only return FALSE if the
     * file didn't previously exist.
     */
    return init;
  }

  /*
   * if we can't even write this file to the config directory, something
   * is not right. Make it fatal.
   */
  open_err(file, __func__);
  exit(errno);
}


/*!
 * Get the time a file was rmw'ed by reading the corresponding trashinfo
 * file. Called from purge()
 *
 * @return 0 if the date can't be read
 */
static time_t
get_then_time(const char *tinfo_file)
{
  char *raw_deletion_date =
    validate_and_get_value(tinfo_file, DELETIONDATE_KEY);
  if (raw_deletion_date != NULL)
  {
    struct tm tm_then;
    memset(&tm_then, 0, sizeof(struct tm));
    const char *end =
      strptime(raw_deletion_date, "%Y-%m-%dT%H:%M:%S", &tm_then);
    bool is_valid = end != NULL && *end == '\0';
    free(raw_deletion_date);
    /* Let mktime() work out whether daylight saving time applies */
    tm_then.tm_isdst = -1;
    if (is_valid)
      return mktime(&tm_then);
  }
  diag(DIAG_ERR, "while getting deletion date from %s.\n", tinfo_file);
  return 0;
}


static void
print_header(char *files_dir)
{
  putchar('\n');
  printf("  [%s]\n", files_dir);
  printf("  ");
  char *p = files_dir;
  while (*(p++) != '\0')
    printf("-");
  puts("--");
}

static int
do_file_purge(char *purge_target, const rmw_options *cli_user_options,
              const char *trashinfo_entry_realpath, int *orphan_ctr,
              const char *pt_basename, int *ctr)
{
  int p_state = path_status(purge_target);
  if (p_state == ENOENT)
  {
    if (cli_user_options->want_orphan_chk && cli_user_options->force >= 2)
    {
      int res = 0;
      if (cli_user_options->want_dry_run == false)
      {
        res = remove(trashinfo_entry_realpath);
        if (res != 0)
          msg_err_remove(trashinfo_entry_realpath, __func__);
      }
      if (res == 0)
        printf("removed '%s'\n", trashinfo_entry_realpath);
      (*orphan_ctr)++;
      return CONTINUE;
    }
    else
    {
      printf("While processing %s:\n", trashinfo_entry_realpath);
      puts("You can remove the trashinfo file with '-offg'");
      msg_warn_file_not_found(purge_target);
    }
  }
  else if (p_state == -1)
    exit(p_state);

  bool is_dir = is_dir_f(purge_target);

  int status = 0;
  verbose_printf(1, "removing '%s'\n", purge_target);

  if (!is_dir)
  {
    if (cli_user_options->want_dry_run == false)
      status = remove(purge_target);

    if (status != 0)
    {
      msg_err_remove(purge_target, __func__);
      errno = 0;
    }
  }
  else
  {
    if (cli_user_options->want_dry_run == false)
      status = bsdutils_rm(purge_target, verbose);
  }

  if (status == 0)
  {
    if (cli_user_options->want_dry_run == false)
      status = remove(trashinfo_entry_realpath);

    if (!status)
    {
      (*ctr)++;
      verbose_printf(1, "-%s\n", pt_basename);
    }
    else
      msg_err_remove(trashinfo_entry_realpath, __func__);
  }

  return 0;
}


static char *
get_pt_basename(const char *purge_target)
{
  /*
   * Use g_path_get_basename() instead of POSIX basename() for two reasons:
   *
   * 1. On FreeBSD, basename() is a macro that expands to a _Generic
   *    expression, which triggers -Werror,-Wc11-extensions when building
   *    in C99 mode.
   *
   * 2. POSIX basename() has hazardous semantics: it may return a pointer
   *    into its argument (which must then not be modified or freed until the
   *    result is no longer needed) or a pointer to static storage that is
   *    overwritten on the next call.  g_path_get_basename() always returns
   *    a fresh allocation, making ownership unambiguous.
   *
   * We copy the result into a static buffer here so callers see the same
   * interface they did before.
   */
  static char pt_basename[PATH_MAX];
  gchar *tmp = g_path_get_basename(purge_target);
  sn_check(snprintf(pt_basename, sizeof pt_basename, "%s", tmp),
           sizeof pt_basename);
  g_free(tmp);
  return pt_basename;
}


static void
get_purge_target(char *purge_target, const char *tinfo_d_name,
                 const char *files_dir)
{
  char temp[PATH_MAX];
  sn_check(snprintf(temp, sizeof temp, "%s", tinfo_d_name), sizeof temp);
  truncate_str(temp, len_trashinfo_ext);        /* acquire the (basename - trashinfo extension) */
  char *path = join_paths(files_dir, temp);
  sn_check(snprintf(purge_target, PATH_MAX, "%s", path), PATH_MAX);
  free(path);
  return;
}


/*!
 * Purges files older than x number of days, unless expire_age is set to
 * 0 in the config file.
 */
int
purge(st_config *st_config_data,
      const rmw_options *cli_user_options,
      st_time *st_time_var, int *orphan_ctr)
{
  if (!st_config_data->expire_age)
  {
    /* Only announce the disabled state for an explicit purge request
       (-g/--purge/--empty); stay quiet during an automatic time-based run. */
    if (cli_user_options->want_purge)
      /* TRANSLATORS:  "purging" refers to permanently deleting a file or a
       * directory  */
      printf(_("purging is disabled ('%s' is set to '0')\n\n"), expire_age_str);
    return 0;
  }

  if (cli_user_options->want_empty_trash)
  {
    puts(_("The contents of all waste folders will be deleted -"));
    if (!user_verify())
    {
      puts(_("Action cancelled."));
      return 0;
    }
  }

  putchar('\n');
  if (cli_user_options->want_empty_trash)
    printf(_("Purging all files in waste folders ...\n"));
  else
    printf(_
           ("Purging files based on number of days in the waste folders (%u) ...\n"),
           st_config_data->expire_age);

  int ctr = 0;
  int checked = 0;

  st_waste *waste_curr = st_config_data->st_waste_folder_props_head;
  while (waste_curr != NULL)
  {
    struct dirent *st_trashinfo_dir_entry;
    DIR *trashinfo_dir = opendir(waste_curr->info);
    if (trashinfo_dir == NULL)
    {
      msg_err_open_dir(waste_curr->info, __func__, __LINE__);
      exit(errno);
    }

    if (verbose)
      print_header(waste_curr->files);

    /*
     *  Read each file in <WASTE>/info
     */
    while ((st_trashinfo_dir_entry = readdir(trashinfo_dir)) != NULL)
    {
      if (isdotdir(st_trashinfo_dir_entry->d_name))
        continue;

      char *tmp_str =
        join_paths(waste_curr->info, st_trashinfo_dir_entry->d_name);
      char trashinfo_entry_realpath[strlen(tmp_str) + 1];
      strcpy(trashinfo_entry_realpath, tmp_str);
      free(tmp_str);

      time_t then = get_then_time(trashinfo_entry_realpath);
      if (!cli_user_options->want_empty_trash && !then)
        continue;

      if (checked++ % 100 == 0)
      {
        putchar('.');
        fflush(stdout);
      }

      double days_remaining =
        ((double) then + (SECONDS_IN_A_DAY * st_config_data->expire_age) -
         st_time_var->now) / SECONDS_IN_A_DAY;

      bool want_purge = days_remaining <= 0
        || cli_user_options->want_empty_trash;
      if (want_purge || verbose >= 2)
      {
        char purge_target[PATH_MAX] = { 0 };
        get_purge_target(purge_target, st_trashinfo_dir_entry->d_name,
                         waste_curr->files);
        char *pt_basename = get_pt_basename(purge_target);

        if (want_purge)
        {
          if (do_file_purge(purge_target, cli_user_options,
                            trashinfo_entry_realpath, orphan_ctr, pt_basename,
                            &ctr) == CONTINUE)
            continue;
        }
        else if (verbose >= 2)
        {
          printf(_("'%s' will be purged in %.2f days\n"),
                 pt_basename, days_remaining);
        }
      }
    }

    if (closedir(trashinfo_dir))
      msg_err_close_dir(waste_curr->info, __func__, __LINE__);

    waste_curr = waste_curr->next_node;
  }

  putchar('\n');
  printf(ngettext("%d item purged", "%d items purged", ctr), ctr);
  putchar('\n');

  return 0;
}

short
orphan_maint(st_waste *waste_head, st_time *st_time_var, int *orphan_ctr)
{
  rmw_target st_file_properties;

  st_waste *waste_curr = waste_head;
  while (waste_curr != NULL)
  {
    st_file_properties.dev_num = waste_curr->dev_num;

    struct dirent *entry;
    DIR *files;
    files = opendir(waste_curr->files);
    if (files == NULL)
    {
      msg_err_open_dir(waste_curr->files, __func__, __LINE__);
      exit(errno);
    }

    while ((entry = readdir(files)) != NULL)
    {
      if (isdotdir(entry->d_name))
        continue;

      st_file_properties.base_name = entry->d_name;

      char *tmp_str =
        join_paths(waste_curr->info, st_file_properties.base_name);
      int r = snprintf(st_file_properties.info_dest_name, PATH_MAX, "%s%s",
                       tmp_str, trashinfo_ext);
      sn_check(r, PATH_MAX);

      free(tmp_str);

      if (path_status(st_file_properties.info_dest_name) == EEXIST)
        continue;

      /* destination if restored */
      st_file_properties.real_path =
        join_paths(waste_curr->parent, "orphans",
                   st_file_properties.base_name, NULL);

      if (!create_trashinfo(&st_file_properties, waste_curr, st_time_var))
      {
        /* TRANSLATORS:  "created" refers to a file  */
        printf(_("Created %s\n"), st_file_properties.info_dest_name);
        (*orphan_ctr)++;
      }
      else
        diag(DIAG_ERR, _("while creating %s\n"),
             st_file_properties.info_dest_name);
      free(st_file_properties.real_path);

    }
    if (closedir(files))
      msg_err_close_dir(waste_curr->files, __func__, __LINE__);

    waste_curr = waste_curr->next_node;
  }

  printf("%d %s found\n", *orphan_ctr,
         *orphan_ctr == 1 ? "orphan" : "orphans");

  return 0;
}
