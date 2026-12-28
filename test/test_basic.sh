#!/bin/sh
set -ve

if [ -e COMMON ]; then
  . ./COMMON
else
  . "${MESON_SOURCE_ROOT}/test/COMMON"
fi

echo "== On first run, directories should get created"
$RMW_TEST_CMD_STRING

echo "$SEPARATOR"
echo "List the waste folders..."
echo "rmw should display folders on removable devices that are not mounted"
echo "$SEPARATOR"
output="$($RMW_TEST_CMD_STRING -l)"
echo "${output}"
expected="/mnt/fs/Trash-$(id -u)
/mnt/sda10000/example_waste
${MESON_BUILD_ROOT}/test/rmw-tests-home/test_basic.sh_dir/.Waste
${MESON_BUILD_ROOT}/test/rmw-tests-home/test_basic.sh_dir/.local/share/Waste-2
${MESON_BUILD_ROOT}/test/rmw-tests-home/test_basic.sh_dir/.local/share/Waste-3"
test "${output}" = "${expected}"

echo "$SEPARATOR"

cd "${RMW_FAKE_HOME}"
# Make some temporary files
mkdir tmp-files
cd "${RMW_FAKE_HOME}"/tmp-files

printf "\n\n == creating temporary files to be deleted\n"
for file in 1 2 3; do
  touch $file
done
cd "${RMW_FAKE_HOME}"/..

printf "\n\n == rmw should be able to operate on multiple files\n"
# shellcheck disable=SC2086
strace_check "renam" $RMW_TEST_CMD_STRING --verbose "${RMW_FAKE_HOME}"/tmp-files/*

test -f "${PRIMARY_WASTE_DIR}/files/1"
test -f "${PRIMARY_WASTE_DIR}/files/2"
test -f "${PRIMARY_WASTE_DIR}/files/3"
test -f "${PRIMARY_WASTE_DIR}/info/1.trashinfo"
test -f "${PRIMARY_WASTE_DIR}/info/2.trashinfo"
test -f "${PRIMARY_WASTE_DIR}/info/3.trashinfo"

echo "$SEPARATOR"
echo "rmw should append a time_string to duplicate files..."
cd "${RMW_FAKE_HOME}"/tmp-files
for file in 1 2 3; do
  touch $file
done
$RMW_TEST_CMD_STRING 1 2 3

printf "\n\n == Show contents of the files and info directories\n"

test -n "$(ls -A "$PRIMARY_WASTE_DIR"/files)"
test -n "$(ls -A "$PRIMARY_WASTE_DIR"/info)"

# shellcheck disable=SC2012
output="$(ls -A "$PRIMARY_WASTE_DIR"/files | wc -l | sed 's/ //g')"
test "$output" = "6"

echo "$SEPARATOR"
echo "  == rmw should refuse to move a waste folder or a file that resides within a waste folder"
output="$($RMW_TEST_CMD_STRING "$PRIMARY_WASTE_DIR"/info 2>&1 || true)"
expected=" :warning: ${PRIMARY_WASTE_DIR}/info resides within a waste folder and has been ignored
0 items were removed to the waste folder"
test "${output}" = "${expected}"

# If the file gets removed (which it shouldn't), then the test that follows it will fail
$RMW_TEST_CMD_STRING "$PRIMARY_WASTE_DIR"/info/1.trashinfo || true

printf "\n\n == Display contents of 1.trashinfo \n"
cat "$PRIMARY_WASTE_DIR"/info/1.trashinfo

echo "$SEPARATOR"
echo "  == Test -m option"
output=$($RMW_TEST_CMD_STRING --verbose -m)
cmp_substr "$output" ".Waste/files/1_"
cmp_substr "$output" ".Waste/files/2_"
cmp_substr "$output" ".Waste/files/3_"

echo "$SEPARATOR"
echo "  == test undo/restore feature"

# shellcheck disable=SC2086
strace_check "renam" $RMW_TEST_CMD_STRING --verbose -u
$RMW_TEST_CMD_STRING --verbose -z "$PRIMARY_WASTE_DIR"/files/1
$RMW_TEST_CMD_STRING --verbose -z "$PRIMARY_WASTE_DIR"/files/2
$RMW_TEST_CMD_STRING --verbose -z "$PRIMARY_WASTE_DIR"/files/3

printf "\n\n == test that the files are restored to their previous locations\n"

test -f "${RMW_FAKE_HOME}"/tmp-files/1
test -f "${RMW_FAKE_HOME}"/tmp-files/2
test -f "${RMW_FAKE_HOME}"/tmp-files/3

printf "\n\n == test that the .trashinfo files have been removed\n"

test ! -f "$PRIMARY_WASTE_DIR"/info/1.trashinfo
test ! -f "$PRIMARY_WASTE_DIR"/info/2.trashinfo
test ! -f "$PRIMARY_WASTE_DIR"/info/3.trashinfo

# Ignore dot directories
mkdir tmpdot
touch "tmpdot/.hello world"
touch "tmpdot/.hello earth"

output="$($RMW_TEST_CMD_STRING tmpdot/.*)"
cmp_substr "$output" "2 items were removed to the waste folder"

expected="0 orphans found"
output="$($RMW_TEST_CMD_STRING -o)"
test "${output}" = "${expected}"

cmp_substr "$($RMW_ALT_TEST_CMD_STRING -l 2>&1)" \
  "invalid_or_unknown_option"

cmp_substr "$($RMW_TEST_CMD_STRING '')" \
  "skipping"

output=$($RMW_TEST_CMD_STRING "${RMW_FAKE_HOME}")
cmp_substr "$output" "Skipping"

echo "$SEPARATOR"
echo "  == items sharing a basename must each get a unique name (#588)"
dup_dir="${RMW_FAKE_HOME}/dups"
for i in 1 2 3 4; do
  mkdir -p "$dup_dir/$i/dupdir"
  echo "content-$i" > "$dup_dir/$i/dupfile"
  echo "content-$i" > "$dup_dir/$i/dupdir/f"
done
$RMW_TEST_CMD_STRING "$dup_dir"/*/dupfile
$RMW_TEST_CMD_STRING "$dup_dir"/*/dupdir

# Separate invocations, most of them within the same second
for i in 5 6 7 8; do
  mkdir -p "$dup_dir/$i"
  echo "content-$i" > "$dup_dir/$i/dupfile"
  $RMW_TEST_CMD_STRING "$dup_dir/$i/dupfile"
done

for i in 1 2 3 4 5 6 7 8; do
  waste_file="$(grep -lx "content-$i" "$PRIMARY_WASTE_DIR"/files/dupfile*)"
  grep -q "^Path=.*/dups/$i/dupfile$" \
    "$PRIMARY_WASTE_DIR/info/$(basename "$waste_file").trashinfo"
done
for i in 1 2 3 4; do
  waste_file="$(grep -lx "content-$i" "$PRIMARY_WASTE_DIR"/files/dupdir*/f)"
  grep -q "^Path=.*/dups/$i/dupdir$" \
    "$PRIMARY_WASTE_DIR/info/$(basename "$(dirname "$waste_file")").trashinfo"
done

echo "  == simultaneous runs must not claim the same name"
for i in 1 2 3 4 5 6 7 8; do
  echo "parallel-$i" > "$dup_dir/$i/parallel"
done
for i in 1 2 3 4 5 6 7 8; do
  $RMW_TEST_CMD_STRING "$dup_dir/$i/parallel" &
done
wait
for i in 1 2 3 4 5 6 7 8; do
  waste_file="$(grep -lx "parallel-$i" "$PRIMARY_WASTE_DIR"/files/parallel*)"
  grep -q "^Path=.*/dups/$i/parallel$" \
    "$PRIMARY_WASTE_DIR/info/$(basename "$waste_file").trashinfo"
done

echo "  == a file stays put if its .trashinfo can't be created"
# Valid as a file name, but too long once .trashinfo is appended
long_name="$(printf '%0250d' 0)"
touch "$dup_dir/$long_name"
if output="$($RMW_TEST_CMD_STRING "$dup_dir/$long_name" 2>&1)"; then
  exit 1
fi
if cmp_substr "$output" "No WASTE folder defined"; then
  exit 1
fi
test -f "$dup_dir/$long_name"
test ! -e "$PRIMARY_WASTE_DIR/files/$long_name"

echo "  == an over-long argument must not end the run"
touch "$dup_dir/before" "$dup_dir/after"
if $RMW_TEST_CMD_STRING "$dup_dir/before" "$(printf '%05000d' 0)" \
  "$dup_dir/after"; then
  exit 1
fi
test ! -e "$dup_dir/after"
$RMW_TEST_CMD_STRING -u
test -f "$dup_dir/before"
test -f "$dup_dir/after"

echo "  == a trailing space is part of the file name"
echo "no space" > "$dup_dir/space"
echo "one space" > "$dup_dir/space "
$RMW_TEST_CMD_STRING "$dup_dir/space "
test "$(cat "$dup_dir/space")" = "no space"
test "$(cat "$PRIMARY_WASTE_DIR/files/space ")" = "one space"
$RMW_TEST_CMD_STRING -u
test "$(cat "$dup_dir/space ")" = "one space"

echo "  == undo restores a name that contains a newline"
newline_name="$(printf 'new\nline')"
touch "$dup_dir/$newline_name" "$dup_dir/after_newline"
$RMW_TEST_CMD_STRING "$dup_dir/$newline_name" "$dup_dir/after_newline"
test "$($RMW_TEST_CMD_STRING -m)" = "$PRIMARY_WASTE_DIR/files/$newline_name
$PRIMARY_WASTE_DIR/files/after_newline"
$RMW_TEST_CMD_STRING -u
test -f "$dup_dir/$newline_name"
test -f "$dup_dir/after_newline"

echo "  == undo reads a list written by rmw 0.10.0 or earlier"
touch "$dup_dir/old_1" "$dup_dir/old_2"
$RMW_TEST_CMD_STRING "$dup_dir/old_1" "$dup_dir/old_2"
printf '%s\n' "$PRIMARY_WASTE_DIR/files/old_1" \
  "$PRIMARY_WASTE_DIR/files/old_2" > "$XDG_DATA_HOME/rmw/mrl"
$RMW_TEST_CMD_STRING -u
test -f "$dup_dir/old_1"
test -f "$dup_dir/old_2"

# root ignores the directory permissions
if [ "$(id -u)" -ne 0 ]; then
  echo "  == a failed move must not leave a .trashinfo or end the run"
  mkdir "$dup_dir/read_only"
  touch "$dup_dir/read_only/unmovable"
  chmod a-w "$dup_dir/read_only"
  touch "$dup_dir/before" "$dup_dir/after"
  if $RMW_TEST_CMD_STRING "$dup_dir/before" "$dup_dir/read_only/unmovable" \
    "$dup_dir/after"; then
    exit 1
  fi
  chmod u+w "$dup_dir/read_only"
  test -f "$dup_dir/read_only/unmovable"
  test ! -e "$PRIMARY_WASTE_DIR/info/unmovable.trashinfo"
  test ! -e "$dup_dir/after"
  # Both of the others were recorded for undo
  $RMW_TEST_CMD_STRING -u
  test -f "$dup_dir/before"
  test -f "$dup_dir/after"

  echo "  == a failed restore must not end the run"
  mkdir "$dup_dir/before_dir"
  touch "$dup_dir/before_dir/first" "$dup_dir/second"
  $RMW_TEST_CMD_STRING "$dup_dir/before_dir/first" "$dup_dir/second"
  chmod a-w "$dup_dir/before_dir"
  if $RMW_TEST_CMD_STRING -u; then
    exit 1
  fi
  chmod u+w "$dup_dir/before_dir"
  test -f "$PRIMARY_WASTE_DIR/files/first"
  test -f "$dup_dir/second"
  # Only the failed item is still listed for undo
  test "$($RMW_TEST_CMD_STRING -m)" = "$PRIMARY_WASTE_DIR/files/first"
  $RMW_TEST_CMD_STRING -u
  test -f "$dup_dir/before_dir/first"

  echo "  == 256 failures must not wrap around to exit status 0"
  mkdir "$dup_dir/many"
  i=0
  while [ "$i" -lt 256 ]; do
    touch "$dup_dir/many/$i"
    i=$((i + 1))
  done
  chmod a-w "$dup_dir/many"
  result=0
  $RMW_TEST_CMD_STRING "$dup_dir"/many/* > /dev/null 2>&1 || result=$?
  chmod u+w "$dup_dir/many"
  test "$result" -eq 1
fi

echo "  == restoring several items to one path must not overwrite any"
for i in 1 2 3 4; do
  echo "restore-$i" > "$dup_dir/same"
  $RMW_TEST_CMD_STRING "$dup_dir/same"
done
$RMW_TEST_CMD_STRING -z "$PRIMARY_WASTE_DIR"/files/same*
for i in 1 2 3 4; do
  grep -qx "restore-$i" "$dup_dir"/same*
done

echo "  == a leftover .trashinfo must not be overwritten"
echo "keep" > "$PRIMARY_WASTE_DIR/info/leftover.trashinfo"
touch "$dup_dir/leftover"
$RMW_TEST_CMD_STRING "$dup_dir/leftover"
test "$(cat "$PRIMARY_WASTE_DIR/info/leftover.trashinfo")" = "keep"

echo "Basic tests passed"
exit 0
