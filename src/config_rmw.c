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

#include <unistd.h>
#include <gio/gunixmounts.h>

#include "ficlone.h"
#include "config_rmw.h"
#include "utils.h"
#include "main.h"

// #include <sys/sysmacros.h> // for major() and minor()

static const int DEFAULT_EXPIRE_AGE = 0;

const char *expire_age_str = "expire_age";

/*!
 * Prints a copy of the default config file to the specified stream.
 *
 * If any changes are made to rmwrc.example, the text here will need to be updated
 * to match
 */
void
print_config(FILE *restrict stream)
{
  fputs(_("\
# rmw works with no configuration. By default it moves each file to the\n\
# trash on the file's own filesystem; for files on your home filesystem\n\
# that is the FreeDesktop trash at $HOME/.local/share/Trash.\n\
#\n\
# Add WASTE lines below only for special cases. Each waste folder goes\n\
# on its own line, and a folder can use the $UID variable.\n"), stream);
  fputs(_("\n\
# Keep rmw's files separate from the desktop trash:\n"), stream);
  fputs("\
# WASTE = $HOME/.local/share/Waste\n", stream);
  fputs(_("\n\
# A folder on a removable device (you must create the directory yourself):\n"), stream);
  fputs("\
# WASTE = /mnt/flash/.Trash-$UID, removable\n", stream);
  fputs(_("\n\
# The 'no-add' attribute means rmw never puts files in this folder when\n\
# you remove them. rmw can still list, restore, and purge what is\n\
# already inside it:\n"), stream);
  fputs("\
# WASTE = /mnt/archive/.Trash-$UID, no-add\n", stream);
  fputs(_("\n\
# How many days should items be allowed to stay in the waste\n\
# directories before they are permanently deleted\n\
#\n\
# use '0' to disable purging (can be overridden by using --purge=N_DAYS)\n\
#\n"), stream);
  fprintf(stream, "\
%s = %d\n", expire_age_str, DEFAULT_EXPIRE_AGE);
  fputs(_("\n\
# purge is allowed to run without the '-f' option. If you'd rather\n\
# require the use of '-f', you may uncomment the line below.\n\
#\n"), stream);
  fputs("\
# force_required\n", stream);
}


/*
 * replace part of a string, adapted from code by Gazl
 * https://www.linuxquestions.org/questions/showthread.php?&p=5794938#post5794938
*/
static char *
strrepl(char *src, const char *str, char *repl)
{
  // The replacement text may make the returned string shorter or
  // longer than src, so just add the length of all three for the
  // mallocation.
  size_t req_len = strlen(src) + strlen(str) + strlen(repl) + 1;
  char *dest = malloc(req_len);
  if (dest == NULL)
    return NULL;

  char *s, *d, *p;

  s = strstr(src, str);
  if (s && *str != '\0')
  {
    d = dest;
    for (p = src; p < s; p++, d++)
      *d = *p;
    for (p = repl; *p != '\0'; p++, d++)
      *d = *p;
    for (p = s + strlen(str); *p != '\0'; p++, d++)
      *d = *p;
    *d = '\0';
  }
  else
    strcpy(dest, src);

  dest = realloc(dest, strlen(dest) + 1);
  if (dest == NULL)
    return NULL;

  return dest;
}


// looks for '$HOME', '$UID', or '~' in a string and replace it with its
// corresponding literal value
//
// TODO: make it compatible with Windows systems.
static unsigned short
realize_str(char *str, const char *homedir, const char *uid)
{
  struct st_vars_to_check
  {
    const char *name;
    const char *value;
  } st_var[] = {
    {"~", homedir},
    {"$HOME", homedir},
    {"$UID", uid},
    {NULL, NULL}
  };

  int i = 0;
  while (st_var[i].name != NULL)
  {
    if (strstr(str, st_var[i].name) != NULL)
    {
      char *dest = strrepl(str, st_var[i].name, (char *) st_var[i].value);
      if (dest == NULL)
        return -1;

      if (snprintf(str, PATH_MAX, "%s", dest) >= PATH_MAX)
      {
        free(dest);
        return -1;
      }

      free(dest);

      /* check the string again, in case str contains something like
       * $HOME/Trash-$UID (which would be rare, if ever, but... */
      i--;
    }

    i++;
  }

  return 0;
}


/*!
 * Create the files or info directory of a waste folder if it doesn't exist.
 * Exits on failure.
 */
static void
make_waste_subdir(const char *dir)
{
  int p_state = path_status(dir);
  if (p_state == ENOENT)
  {
    if (!rmw_mkdir(dir))
      msg_success_mkdir(dir);
    else
    {
      msg_err_mkdir(dir, __func__);
      exit(errno);
    }
  }
  else if (p_state == -1)
    exit(p_state);
}


/*!
 * @return an allocated copy of the mount path if the waste folder is directly
 *   below it, otherwise NULL
 */
static char *
get_media_root(const char *waste_parent)
{
  char *media_root = NULL;
  G_GNUC_BEGIN_IGNORE_DEPRECATIONS
  GUnixMountEntry *entry = g_unix_mount_for(waste_parent, NULL);
  if (entry)
  {
    const char *mount_path = g_unix_mount_get_mount_path(entry);
    gchar *parent_dir = g_path_get_dirname(waste_parent);
    if (strcmp(mount_path, parent_dir) == 0
        && !(media_root = strdup(mount_path)))
      fatal_malloc();
    g_free(parent_dir);
    g_unix_mount_free(entry);
  }
  G_GNUC_END_IGNORE_DEPRECATIONS
  return media_root;
}


/*!
 * This function is called when the "WASTE" option is encountered in the
 * config file. The line is parsed and added to the linked list of WASTE
 * folders.
 */
static void
parse_line_waste(st_config *st_config_data, struct Canfigger *node,
                 const rmw_options *cli_user_options,
                 const char *homedir, const char *uid)
{
  bool removable = 0;
  bool no_add = 0;
  char *attr = NULL;
  canfigger_free_current_attr_str_advance(node->attributes, &attr);
  while (attr)
  {
    if (strcmp("removable", attr) == 0)
      removable = 1;
    else if (strcmp("no-add", attr) == 0)
      no_add = 1;
    else
    {
      diag(DIAG_WARN, "ignoring invalid attribute: '%s'\n", attr);
    }
    canfigger_free_current_attr_str_advance(node->attributes, &attr);
  }

  bufchk_len(strlen(node->value) + 1, PATH_MAX, __func__, __LINE__);
  char tmp_waste_parent_folder[PATH_MAX];
  trim_char('/', node->value);

  sn_check(snprintf(tmp_waste_parent_folder, sizeof tmp_waste_parent_folder,
                    "%s", node->value), sizeof tmp_waste_parent_folder);

  if (realize_str(tmp_waste_parent_folder, homedir, uid) != 0)
  {
    diag(DIAG_ERR, "truncated: %s\n", tmp_waste_parent_folder);
  }

  bool is_attached =
    (path_status(tmp_waste_parent_folder) == EEXIST);
  /* A "no-add" folder that doesn't exist is skipped rather than created:
   * it can never receive files, and purge exits on an unopenable info dir. */
  if ((removable || no_add) && !is_attached)
  {
    if (cli_user_options->list)
      show_folder_line(tmp_waste_parent_folder, removable, is_attached,
                       no_add);
    if (no_add)
      st_config_data->absent_no_add =
        g_slist_prepend(st_config_data->absent_no_add,
                        g_strdup(tmp_waste_parent_folder));

    return;
  }

  char *parent = strdup(tmp_waste_parent_folder);
  if (!parent)
    fatal_malloc();

  if (is_symlink(parent))
  {
    diag(DIAG_WARN, _("symbolic link: %s\n\
 :In the future, rmw will not allow using symbolic links\n\
 :as waste parent folders.\n"), parent);
  }

  char *files = join_paths(parent, "files");
  make_waste_subdir(files);
  char *info = join_paths(parent, lit_info);
  make_waste_subdir(info);

  /* Safe default: get_nearest_waste() matches this against the cwd's device,
     and a real directory never reports device 0, so a node whose lstat below
     fails can never be mis-selected. */
  dev_t dev_num = 0;
  struct stat st;
  if (!lstat(parent, &st))
    dev_num = st.st_dev;
  else
    msg_err_lstat(parent, __func__, __LINE__);

  st_waste *waste = append_waste(&st_config_data->st_waste_folder_props_head,
                                 parent, files, info,
                                 get_media_root(parent), dev_num,
                                 is_ficlone_fs(parent));
  waste->removable = removable;
  waste->no_add = no_add;
}


/*!
 * Get configuration data (parse the config file)
 */
void
parse_config_file(const rmw_options *cli_user_options,
                  st_config *st_config_data, const st_loc *st_location)
{
  struct Canfigger *cfg_node =
    canfigger_parse_file(st_location->config_file, ',');

  if (cfg_node == NULL)
  {
    perror(__func__);
    exit(errno);
  }

  typedef enum
  {
    EXPIRE_AGE,
    WASTE,
    FORCE_REQUIRED,
    PURGE_AFTER,
    INVALID_OPTION
  } cfg_opt_id;

  struct opt
  {
    const char *opt;
    cfg_opt_id id;
  };

  struct opt st_opt[] = {
    {"WASTE", WASTE},
    {expire_age_str, EXPIRE_AGE},
    {"force_required", FORCE_REQUIRED},
    {"purge_after", PURGE_AFTER},
    {NULL, INVALID_OPTION}
  };

  while (cfg_node != NULL)
  {
    int i = 0;
    while (st_opt[i].opt != NULL)
    {
      if (strcasecmp(st_opt[i].opt, cfg_node->key) == 0)
        break;
      i++;
    }

    switch (st_opt[i].id)
    {
    case EXPIRE_AGE:
    case PURGE_AFTER:
      if (cli_user_options->want_purge <= 0)
      {
        st_config_data->expire_age = atoi(cfg_node->value);
        if (i == PURGE_AFTER)
        {
          putchar('\n');
          diag(DIAG_WARN, "\
  The configuration option 'purge_after' will be deprecated.\n\
  Please replace it with '%s' instead.\n\n", expire_age_str);
        }
      }
      else
      {
        st_config_data->expire_age = cli_user_options->want_purge;
      }
      break;
    case FORCE_REQUIRED:
      st_config_data->force_required = 1;
      break;
    case WASTE:
      parse_line_waste(st_config_data, cfg_node,
                       cli_user_options, st_location->home_dir,
                       st_config_data->uid);
      break;
    default:
      diag(DIAG_WARN, _("Unknown or invalid option: '%s'\n"), cfg_node->key);
    }
    canfigger_free_current_key_node_advance(&cfg_node);
  }

  /* An empty waste list is no longer fatal: configuring waste folders is
     optional. When nothing is configured, remove_to_waste() falls back to
     the spec trash for each file's filesystem (the home trash for home-
     filesystem files), creating it on demand. */
  return;
}


void
init_config_data(st_config *x)
{
  x->st_waste_folder_props_head = NULL;
  x->absent_no_add = NULL;
  /*
   * The default value is only used as a last resort,
   * if for some reason unspecified in the config file.
   */
  x->expire_age = DEFAULT_EXPIRE_AGE;
  x->force_required = 0;

  // get the UID
  sn_check(snprintf(x->uid, sizeof x->uid, "%s", get_user_uid_str()),
           sizeof x->uid);
}


void
dispose_config(st_config *x)
{
  dispose_waste(x->st_waste_folder_props_head);
  g_slist_free_full(x->absent_no_add, g_free);
}


bool
is_no_add_folder(const st_config *x, const char *folder)
{
  if (g_slist_find_custom(x->absent_no_add, folder, (GCompareFunc) strcmp))
    return true;

  struct stat st, st_no_add;
  if (stat(folder, &st) != 0)
    return false;

  for (const st_waste *w = x->st_waste_folder_props_head; w != NULL;
       w = w->next_node)
    if (w->no_add && stat(w->parent, &st_no_add) == 0
        && st.st_dev == st_no_add.st_dev && st.st_ino == st_no_add.st_ino)
      return true;

  return false;
}

void
show_folder_line(const char *folder, const bool is_r, const bool is_attached,
                 const bool no_add)
{
  /* Plain -l stays a bare list of paths, fit for piping to du and friends;
   * annotations are shown only under -v. */
  printf("%s", folder);
  if (verbose)
  {
    if (is_r)
    {
      /*
       * These lines are separated to ease translation
       *
       */
      printf(" (");
      printf(_("removable, "));
      /* TRANSLATORS: context - "a mounted device or filesystem is presently attached or mounted" */
      printf("%s)", is_attached == true ? _("attached") : _("detached"));
    }
    if (no_add)
      /* TRANSLATORS: marks a waste folder that never receives new files
       * (configured with the 'no-add' attribute) */
      printf(" (%s)", _("no-add"));
  }

  putchar('\n');
}
