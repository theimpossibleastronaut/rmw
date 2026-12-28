/*
This file is part of rmw<https://theimpossibleastronaut.github.io/rmw-website/>

Copyright (C) 2012-2021  Andy Alt (arch_stanton5995@proton.me)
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

#include <fcntl.h>
#include <stdint.h>

#include "trashinfo.h"
#include "utils.h"
#include "messages.h"

const size_t LEN_MAX_TRASHINFO_PATH_LINE =
  sizeof "Path=" + LEN_MAX_ESCAPED_PATH - 1;

const struct trashinfo_template trashinfo_template =
  { "[Trash Info]", "Path=", "DeletionDate=" };


const char *
get_trashinfo_path(const rmw_target *target, const st_waste *waste)
{
  const char *path = target->real_path;
  if (waste->media_root == NULL || waste->dev_num != target->dev_num)
    return path;

  /* The root directory is the only media_root that ends with a slash */
  if (strcmp(waste->media_root, "/") == 0)
    return path + 1;

  size_t len = strlen(waste->media_root);
  if (strncmp(path, waste->media_root, len) != 0
      || (path[len] != '/' && path[len] != '\0'))
    return NULL;

  return path[len] == '/' ? path + len + 1 : path + len;
}


int
create_trashinfo(rmw_target *st_f_props, st_waste *waste_curr,
                 st_time *st_time_var)
{
  const char *final_info_dest = st_f_props->info_dest_name;
  const char *path = get_trashinfo_path(st_f_props, waste_curr);
  if (path == NULL)
    diag_fatal(EXIT_FAILURE, "'%s' is not under media root '%s'\n",
               st_f_props->real_path, waste_curr->media_root);

  /* O_EXCL makes creating the .trashinfo an atomic claim on the name */
  int fd = open(final_info_dest, O_WRONLY | O_CREAT | O_EXCL, 0666);
  if (fd == -1 && errno == EEXIST)
    return EEXIST;

  FILE *fp = fd == -1 ? NULL : fdopen(fd, "w");
  if (fp != NULL)
  {
    /* Worst case scenario: whole path is escaped, so 3 chars per
     * actual character
     **/
    char *escaped_path = escape_url(path);

    fprintf(fp, "%s\n%s%s\n%s%s\n", trashinfo_template.header,
            trashinfo_template.path_key, escaped_path,
            trashinfo_template.deletion_date_key,
            st_time_var->deletion_date);

    free(escaped_path);

    int close_result = close_file(&fp, final_info_dest, __func__);
    if (close_result != 0)
    {
      /* fclose reported a write error, so the .trashinfo on disk is
         incomplete; remove it rather than leave a corrupt entry behind */
      if (unlink(final_info_dest) != 0)
        diag(DIAG_ERR, "unlink: %s\n", strerror(errno));
    }
    return close_result;
  }
  else
  {
    int err = errno;
    open_err(final_info_dest, __func__);
    return err;
  }
}


char *
validate_and_get_value(const char *file, ti_key key)
{
  const uint8_t LEN_DELETION_DATE_KEY_WITH_VALUE = 32;
  struct
  {
    bool header_ok;
    bool path_ok;
    bool date_ok;
  } ti_status = { false, false, false };

  FILE *fp = fopen(file, "r");
  if (fp != NULL)
  {
    char *key_value = NULL;
    uint8_t line_n = 0;

    char fp_line[LEN_MAX_TRASHINFO_PATH_LINE];
    while (fgets(fp_line, LEN_MAX_TRASHINFO_PATH_LINE, fp) != NULL
           && line_n < TI_LINE_MAX)
    {
      trim_whitespace(fp_line);
      char *val_ptr;
      switch (line_n)
      {
      case TI_HEADER:
        ti_status.header_ok =
          (strcmp(fp_line, trashinfo_template.header) == 0);
        break;
      case PATH_KEY:
        ti_status.path_ok =
          (strncmp
           (fp_line, trashinfo_template.path_key,
            strlen(trashinfo_template.path_key)) == 0);
        if (ti_status.path_ok && key == PATH_KEY)
        {
          val_ptr = strchr(fp_line, '=');
          if (val_ptr)
          {
            val_ptr++;          /* move past the '=' sign */
            char *unescaped_path = unescape_url(val_ptr);
            if (!unescaped_path)
              fatal_malloc();
            key_value = unescaped_path;
          }
        }
        break;
      case DELETIONDATE_KEY:
        ti_status.date_ok =
          (strncmp(fp_line, trashinfo_template.deletion_date_key,
                   strlen(trashinfo_template.deletion_date_key)) == 0)
          && strlen(fp_line) == LEN_DELETION_DATE_KEY_WITH_VALUE;
        if (ti_status.date_ok && key == DELETIONDATE_KEY)
        {
          val_ptr = strchr(fp_line, '=');
          if (val_ptr)
          {
            val_ptr++;
            key_value = strdup(val_ptr);
            if (!key_value)
              fatal_malloc();
          }
        }
        break;
      }
      line_n++;
    }
    close_file(&fp, file, __func__);

    if (ti_status.header_ok && ti_status.path_ok && ti_status.date_ok
        && key_value)
      return key_value;

    free(key_value);
    display_dot_trashinfo_error(file);
    return NULL;
  }
  open_err(file, __func__);
  return NULL;
}
