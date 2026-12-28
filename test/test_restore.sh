#!/bin/sh
# restore.sh: tests rmw's restore features
#
# This script can be used to demonstrate the restore features of rmw to
# new users, and to test for bugs when making code changes
#
set -ve

if [ -e COMMON ]; then
  . ./COMMON
else
  . "${MESON_SOURCE_ROOT}/test/COMMON"
fi

echo "$SEPARATOR"
echo "Initialize"
$RMW_TEST_CMD_STRING

echo "$SEPARATOR"
echo "If the mrl file doesn't exist yet..."
cmp_substr "$($RMW_TEST_CMD_STRING -u)" \
  "no items in the list"

echo "$SEPARATOR"
echo " Creating some files for testing..."
cd "${RMW_FAKE_HOME}"
create_some_files

echo "$SEPARATOR"
echo "Try to restore files that aren't in a Waste/files folder"
cmp_substr "$($RMW_TEST_CMD_STRING -z "${RMW_FAKE_HOME}"/somefiles/* 2>&1 && exit 1)" \
  "not in a Waste directory"

echo "$SEPARATOR"
echo "ReMove files and then restore them by using -u"
$RMW_TEST_CMD_STRING "${RMW_FAKE_HOME}"/somefiles/*
echo "$SEPARATOR"
output=$($RMW_TEST_CMD_STRING -uvv | grep Waste)
echo "$SEPARATOR"
echo "OUTPUT:"
echo "---"
echo "$output"
echo "---"
expected="+'${RMW_FAKE_HOME}/.Waste/files/read_only_file' -> '${RMW_FAKE_HOME}/somefiles/read_only_file'
-${RMW_FAKE_HOME}/.Waste/info/read_only_file.trashinfo
+'${RMW_FAKE_HOME}/.Waste/files/topdir' -> '${RMW_FAKE_HOME}/somefiles/topdir'
-${RMW_FAKE_HOME}/.Waste/info/topdir.trashinfo"
test "$output" = "$expected"

echo "$SEPARATOR"
echo "Show result when no undo file exists..."
output=$(${RMW_TEST_CMD_STRING} -u || true)
test "${output}" = "There are no items in the list - please check back later."

echo "$SEPARATOR"
echo "restore using wildcard pattern, but be in the trash directory"
# shellcheck disable=SC2086
strace_check "renam" $RMW_TEST_CMD_STRING "${RMW_FAKE_HOME}"/somefiles/topdir -v
cd "$PRIMARY_WASTE_DIR"/files
# shellcheck disable=SC2086
strace_check "renam" $RMW_TEST_CMD_STRING -z topd*
test -e "${RMW_FAKE_HOME}"/somefiles/topdir

echo "$SEPARATOR"
echo "Try restoring a file that doesn't exist"
$RMW_TEST_CMD_STRING -z nonexistent_fil* && exit 1

# This test is inaccurate when run with superuser privileges.

#echo "$SEPARATOR"
#echo "What happens when trying to ReMove file inside dir with no write permissions..."
#mkdir "${RMW_FAKE_HOME}"/no_write_perms
#touch "${RMW_FAKE_HOME}"/no_write_perms/test.tmp
#chmod -R -w "${RMW_FAKE_HOME}"/no_write_perms
#$RMW_TEST_CMD_STRING "${RMW_FAKE_HOME}"/no_write_perms
#test_result_want_fail $?

echo "$SEPARATOR"
echo "Symlinks"
ln -s "${RMW_FAKE_HOME}" "${RMW_FAKE_HOME}"/link_test
# broken link
ln -s broken_symlink_test "${RMW_FAKE_HOME}"/link_test2
$RMW_TEST_CMD_STRING "${RMW_FAKE_HOME}"/link_test "${RMW_FAKE_HOME}"/link_test2
test -h "${PRIMARY_WASTE_DIR}/files/link_test"

${RMW_TEST_CMD_STRING} -u
test -h "${RMW_FAKE_HOME}"/link_test2

# test using relative path and dotfiles
cd "${RMW_FAKE_HOME}"
mkdir tmpfoo
for t in "foo" "bar" ".boo" ".far"; do
  touch tmpfoo/$t
  ${RMW_TEST_CMD_STRING} tmpfoo/$t
  cat "${PRIMARY_WASTE_DIR}/info/$t.trashinfo"
  cd "${PRIMARY_WASTE_DIR}"
  ${RMW_TEST_CMD_STRING} -z files/$t
  cd "${RMW_FAKE_HOME}"
  test -f tmpfoo/$t
done

# Now try dotfiles with wildcards
for t in ".boo" ".far"; do
  touch tmpfoo/$t
  ${RMW_TEST_CMD_STRING} tmpfoo/.*
  ${RMW_TEST_CMD_STRING} -z "${PRIMARY_WASTE_DIR}/files/$t"
  test -f tmpfoo/$t
done

# a dot dir
cmp_substr "$(${RMW_TEST_CMD_STRING} -z "${PRIMARY_WASTE_DIR}/files/." && exit 1)" \
  "refusing to process"

# Exercise the real ncurses menu (issue #464: -s crashed at startup when
# built with _FORTIFY_SOURCE=3; sanitizers/valgrind also catch leaks here).
# ncurses needs a terminal, not X, so run -s on a pty via script(1). The
# keys below switch waste dirs (rebuilding the whole menu, including once
# for an empty waste), select the first item, and restore it, so the
# free/rebuild cycle and the menu-driven restore path all run under the
# sanitizers -- and the clean exit lets LeakSanitizer actually report
# (killing the process would skip it). The arrows are the SS3 forms
# (kcuf1/kcub1 in xterm terminfo); CSI forms would read as ESC and quit.
# The pty starts with no size, so set one first. Needs util-linux
# script(1) (-qec, exit-code passthrough); skip where it differs.
if ! grep -q "DISABLE_CURSES" "$MESON_BUILD_ROOT/src/config.h" \
   && script -qec true /dev/null >/dev/null 2>&1; then
  # This may be needed to prevent a failure on OpenBSD:
  # Error opening terminal: unknown.
  export TERM=xterm

  cd "$RMW_FAKE_HOME"
  for file in "foo(1)far" "far side" "clippity-clap"; do
    touch "$file"
    ${RMW_TEST_CMD_STRING} "$file"
  done
  TS="$RMW_FAKE_HOME/menu-typescript"
  printf '\033OC\033OD \n' | script -qec \
    "stty rows 24 cols 80 && LC_ALL=C ${RMW_TEST_CMD_STRING} -s" "$TS" \
    >/dev/null
  # The typescript proves the menu rendered; only the menu prints this
  # footer. The count is not asserted -- earlier steps may leave entries
  # in the waste.
  grep -q "contains [0-9]* file" "$TS"
  # ...and the selected item was really restored ("+'src' -> 'dest'").
  grep -q "' -> '" "$TS"
fi

# Regression test: rmw file/ (trailing slash on regular file) must move it
echo "$SEPARATOR"
echo "Trailing slash on regular file: must be moved and restorable"
cd "${RMW_FAKE_HOME}"
touch trailing_slash_file.txt
${RMW_TEST_CMD_STRING} trailing_slash_file.txt/
test ! -f "${RMW_FAKE_HOME}/trailing_slash_file.txt"
test -f "${PRIMARY_WASTE_DIR}/files/trailing_slash_file.txt"
${RMW_TEST_CMD_STRING} -u
test -f "${RMW_FAKE_HOME}/trailing_slash_file.txt"

# Regression test: rmw dir/ (trailing slash) then restore must not create dir/dir
echo "$SEPARATOR"
echo "Trailing slash: rmw dir/ then restore"
cd "${RMW_FAKE_HOME}"
mkdir -p trailing_slash_test
touch trailing_slash_test/canary
${RMW_TEST_CMD_STRING} trailing_slash_test/
test ! -d trailing_slash_test
test -d "${PRIMARY_WASTE_DIR}/files/trailing_slash_test"
${RMW_TEST_CMD_STRING} -u
test -d "${RMW_FAKE_HOME}/trailing_slash_test"
test -f "${RMW_FAKE_HOME}/trailing_slash_test/canary"
test ! -d "${RMW_FAKE_HOME}/trailing_slash_test/trailing_slash_test"

echo "$SEPARATOR"
echo "A Path longer than PATH_MAX must be refused, not overflow the buffer"
touch "${PRIMARY_WASTE_DIR}/files/long_path"
{
  printf '[Trash Info]\nPath='
  printf '/%07000d\n' 0
  printf 'DeletionDate=2026-01-01T00:00:00\n'
} > "${PRIMARY_WASTE_DIR}/info/long_path.trashinfo"
touch "${RMW_FAKE_HOME}/after_long_path"
${RMW_TEST_CMD_STRING} "${RMW_FAKE_HOME}/after_long_path"
result=0
${RMW_TEST_CMD_STRING} -z "${PRIMARY_WASTE_DIR}/files/long_path" \
  "${PRIMARY_WASTE_DIR}/files/after_long_path" || result=$?
test "$result" -eq 1
test -f "${PRIMARY_WASTE_DIR}/files/long_path"
test -f "${RMW_FAKE_HOME}/after_long_path"

echo "$SEPARATOR"
echo "An invalid % escape in Path must not stop other items from being restored"
touch "${PRIMARY_WASTE_DIR}/files/bad_escape"
printf '[Trash Info]\nPath=/%%zz\nDeletionDate=2026-01-01T00:00:00\n' \
  > "${PRIMARY_WASTE_DIR}/info/bad_escape.trashinfo"
touch "${RMW_FAKE_HOME}/after_bad_escape"
${RMW_TEST_CMD_STRING} "${RMW_FAKE_HOME}/after_bad_escape"
result=0
output="$(${RMW_TEST_CMD_STRING} -z "${PRIMARY_WASTE_DIR}/files/bad_escape" \
  "${PRIMARY_WASTE_DIR}/files/after_bad_escape" 2>&1)" || result=$?
test "$result" -eq 1
cmp_substr "$output" "bad_escape.trashinfo' is incorrect"
test -f "${PRIMARY_WASTE_DIR}/files/bad_escape"
test -f "${RMW_FAKE_HOME}/after_bad_escape"

exit 0
