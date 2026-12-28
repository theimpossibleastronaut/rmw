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

#ifndef _INC_UTILS_H
#define _INC_UTILS_H

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <glib.h>

#include "trashinfo.h"

#define join_paths(...) g_build_filename(__VA_ARGS__, NULL)

#define LEN_MAX_HUMAN_READABLE_SIZE (sizeof "xxxx.y GiB")
#define LEN_MAX_FILE_DETAILS (LEN_MAX_HUMAN_READABLE_SIZE + sizeof "[] (D)" - 1)

bool is_symlink(const char *path);

int rmw_mkdir(const char *dir);

int make_dir(const char *dir);

int stat_path(const char *pathname, struct stat *st);

int path_status(const char *pathname);

/*!
 * Append a node to the waste list. Takes ownership of the four strings, which
 * must be allocated. removable and no_add are set to false.
 *
 * @param[in] media_root NULL unless the folder is at the top level of a mount
 * @return the new node
 */
st_waste *append_waste(st_waste ** head, char *parent, char *files,
                       char *info, char *media_root, dev_t dev_num,
                       bool is_ficlone);

/*!
 * @return the node for the waste folder at parent, or NULL if not in the list
 */
st_waste *find_waste(st_waste * head, const char *parent);

void dispose_waste(st_waste * node);

void make_size_human_readable(off_t size, char *dest_hr_size);

bool user_verify(void);

char *escape_url(const char *str);

/*!
 * @return an allocated string, or NULL if str has an invalid escape sequence
 */
char *unescape_url(const char *str);

bool isdotdir(const char *dir);

char *resolve_path(const char *file, const char *b);

void trim_char(const int c, char *str);

bool is_dir_f(const char *pathname);

int count_chars(const char c, const char *str);

/*
 * Returns the current user's uid as a decimal string. The returned pointer
 * refers to a process-wide static buffer; do not free.
 */
const char *get_user_uid_str(void);

#endif
