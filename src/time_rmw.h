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

#ifndef _INC_TIME_RMW_H
#define _INC_TIME_RMW_H

/* for strptime()
 * this macro doesn't get defined on some systems, such as Centos or Slackware,
 * so gives the the warning:
 * "implicit declaration of function 'strptime'"
 *
 * -andy5995 2019-07-30 */
#ifndef __USE_XOPEN
#define __USE_XOPEN
#endif
#include <time.h>
#include <dirent.h>

#define LEN_MAX_DELETION_DATE (sizeof "2016-01-01T12:00:00")
#define LEN_MAX_TIME_STR_SUFFIX (sizeof "_000000-000000")
#define LEN_TIME_STR_SUFFIX (LEN_MAX_TIME_STR_SUFFIX - 1)
/* The time string plus an optional "_<unsigned int>" */
#define LEN_MAX_DUP_SUFFIX (LEN_MAX_TIME_STR_SUFFIX + sizeof "_4294967295" - 1)
#define SECONDS_IN_A_DAY (60 * 60 * 24)

/*! Holds variables related to time
 */
typedef struct
{
  time_t now;                   // Largest member, placed first to avoid alignment padding issues.
  char deletion_date[LEN_MAX_DELETION_DATE];    // Grouped char arrays together.
  char t_fmt[LEN_MAX_DELETION_DATE];
  char suffix_added_dup_exists[LEN_MAX_TIME_STR_SUFFIX];
} st_time;


void init_time_vars(st_time * st_time_var);

/*!
 * Get the suffix to try on the nth attempt at finding an unused file name.
 *
 * @param[out] suffix empty if n is 0, the time string if n is 1, otherwise the
 *   time string followed by "_n"
 */
void set_dup_suffix(char suffix[LEN_MAX_DUP_SUFFIX],
                    const st_time * st_time_var, unsigned int n);

#endif
