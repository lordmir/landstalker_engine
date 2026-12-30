#!/bin/sh
# Runs the scenarios (scenarios/*.yaml) on the engine and the reference model, for each archive
# given: snapshots of the scenarios' rooms for the model first (snapshot.py, with the release's ROM
# from the disassembly), into a scratch directory, then scenario_test (given each release's ROM too:
# the model runs its trigger handlers for WaitForCondition, and its room actions, DoCustomRoomActions,
# as each room loads). The archives and ROMs are the user's;
# nothing is written beside them.
#
#   run_scenarios.sh BUILD_DIR DISASM_DIR WORK_DIR RELEASE=ARCHIVE.zip... [LONG=ARCHIVE.zip] [-- ARG...]
#
# DISASM_DIR: the disassembly, with each release's ROM and listing (landstalker_us.bin, .lst...).
# WORK_DIR: where the snapshots and the traces go. RELEASE: US, EUR, DE, FR, JP or BETA; LONG: the
# archive the *-long scenarios name (an archive whose Room022, Room001 and Room005 have 20 entities:
# make_long_archive.py writes one). A scenario whose releases have no archive given fails. ARGs after
# -- go to scenario_test (--model-frozen, or scenario files instead of all of scenarios/).
set -e
if [ $# -lt 4 ]; then
    echo "usage: $0 BUILD_DIR DISASM_DIR WORK_DIR RELEASE=ARCHIVE.zip... [LONG=ARCHIVE.zip] [-- ARG...]" >&2
    exit 2
fi
build=$1
disasm=$2
work=$3
shift 3
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$work/traces"
# The pairs become scenario_test's arguments, each path kept whole: each is shifted off the front of
# the list and put back at its end after --archive (the for loop goes over the list as it was); what
# follows -- is kept as it is, after them
extra=0
for pair in "$@"; do
    shift
    if [ "$extra" = 1 ]; then
        set -- "$@" "$pair"
        continue
    fi
    if [ "$pair" = -- ]; then
        extra=1
        continue
    fi
    name=${pair%%=*}
    archive=${pair#*=}
    set -- "$@" --archive "$pair"
    if [ "$name" != LONG ]; then
        python3 "$here/snapshot.py" "$archive" "$disasm" "$name" "$work/snapshots/$name" "$here"/scenarios/*.yaml
        # The release's ROM, whose trigger handlers the model runs for WaitForCondition
        set -- "$@" --rom "$name=$disasm/landstalker_$(echo "$name" | tr '[:upper:]' '[:lower:]').bin"
    fi
done
# Scenario files among the extra arguments replace the full list
files=
for arg in "$@"; do
    case $arg in
        *.yaml) files=1 ;;
    esac
done
if [ -n "$files" ]; then
    exec "$build/tests/scenario_test" "$@" --snapshots "$work/snapshots" --traces "$work/traces"
fi
exec "$build/tests/scenario_test" "$@" --snapshots "$work/snapshots" --traces "$work/traces" "$here"/scenarios/*.yaml
