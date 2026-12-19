#!/bin/bash

# Copyright (c) 2026 Alex313031.

# NOTE: For obtaining a MinGW toolchain that can target legacy Windows,
#       see https://github.com/Alex313031/mingw-build

# Abort on errors, unset variables, and failed pipes so a broken build can
# never silently fall through and exit 0.
set -euo pipefail

YEL='\033[1;33m' # Yellow
CYA='\033[1;96m' # Cyan
RED='\033[1;31m' # Red
GRE='\033[1;32m' # Green
c0='\033[0;00m'  # Reset Text
bold='\033[1;37m' # Bold Text

# Error handling
yell() { echo -e "$0: $*" >&2; }
die()  { yell "${RED}$* ${c0}"; exit 1; }

SCRIPTNAME=$(basename "$0")
SCRIPTVER="1.1.1"

export HERE=$( cd -- "$( dirname -- "${BASH_SOURCE[0]}" )" &> /dev/null && pwd )

cd "$HERE" || die "Failed to cd into $HERE"

LOG_FILE="${HERE}/out/build.log"

# The one makefile that builds everything: Scintilla and Lexilla as static
# libraries through their own makefiles, then Notepad++ itself.
MAKEFILE="${HERE}/PowerEditor/gcc/makefile"

# The header the build generates in the source tree, as upstream's does. It
# is in .gitignore.
GENERATED_HEADER="${HERE}/PowerEditor/src/NppLibsVersion.h"

# winwrap supplies the Win32 functions that Windows before 7 does not have,
# by taking over their imports when notepad++.exe is linked. It is fetched
# into third_party/winwrap, which is in .gitignore, and built as a static
# library for each target.
WINWRAP_URL="https://github.com/Alex313031/winwrap.git"
# The commit of winwrap this tree is built against. Roll it by hand.
# winwrap 0.6.0
WINWRAP_REV="47ee6232f4cf96aab1d0f8c20b4f7c36843f23d9"
WINWRAP_PATH="${HERE}/third_party/winwrap"
# What the build calls the winwrap it used: the pinned commit, unless the
# checkout has been modified.
WINWRAP_LABEL="${WINWRAP_REV:0:7}"

# Toolchain prefix and target settings; select_target sets them.
CROSS=""
TARGET_NAME=""
TARGET_TAG=""
# What the makefile calls the CPU, and so names its output directories after.
TARGET_CPU=""

JOB_COUNT=$(getconf _NPROCESSORS_ONLN)

WANT_DEBUG=0
WANT_CLEAN=0
WANT_INCREMENTAL=0
WANT_PACKAGE=0
WANT_ARCH=""
WANT_ALL=0
WANT_WINWRAP=1
VERBOSE=0

CURRENT_STEP=1
TOTAL_STEPS=0

show_help() {
  cat <<EOF
Usage:
  $SCRIPTNAME <x86 | x64 | --all> [options]
  $SCRIPTNAME --clean

A script to cross compile Notepad++ on Linux for Windows using MinGW, with
nothing but the toolchain and make. The architecture (or --all) must come
first; there is no default.

Architectures:
  x86                32 bit, using the i686 toolchain. Package name
                     npp_win32
  x64                64 bit, using the x86_64 toolchain. Package name
                     npp_win64
  --all              Build both targets one after another. --debug,
                     --package and the other options apply to each of them

Options:
  -h, --help         Show this help
  --version          Show script version
  -c, --clean        Remove out/, Release/ and Debug/ and exit
  -i, --incremental  Only rebuild what changed (the default is a full
                     rebuild of the selected target). Each target has its
                     own build directory, so this is safe after building
                     another one
  -d, --debug        Make a debug build (unoptimized, with symbols)
  -p, --package      After building, copy the complete, runnable Notepad++
                     (notepad++.exe and its data files) into
                     Release/<package name>_<Notepad++ version>/, for
                     example Release/npp_win32_8.9.9.1/, or under Debug/
                     with --debug. That one directory is wiped and refilled
                     each time
  --no-winwrap       Do not fetch, build or link winwrap. The result is the
                     same program upstream's makefile builds, and needs
                     Windows 7
  -j, --jobs N       Number of parallel make jobs (default: $JOB_COUNT)
  -v, --verbose      Log build output to the console as well as build.log,
                     and have make show each command it runs

Build output is logged to out/build.log; the previous log is kept as
out/build.log.old.

Each target and build type has its own directory,
out/<Release|Debug>/<win32|win64>/, with the runnable result in its bin/,
the objects and libraries beside it in obj/, and winwrap's in winwrap/.
The one file written into the source tree is the generated
PowerEditor/src/NppLibsVersion.h.

winwrap (https://github.com/Alex313031/winwrap) is fetched into
third_party/winwrap at the commit this script names. A checkout there that
has uncommitted changes is used as it is.

EOF

  exit "${1:-0}"
}

show_version() {
  printf "\n ${bold} %s Version %s ${c0}\n\n" "$SCRIPTNAME" "$SCRIPTVER"
  exit 0
}

log() {
  # Print a message (printf-style: format then args) to the console with
  # color, and append a color-stripped copy to the log file.
  printf "$@"
  printf "$@" | sed -E 's/\x1b\[[0-9;]*m//g' >> "$LOG_FILE"
}

# execute <info_msg> <error_msg> <command...>
# Runs a command with its output sent to the log file (and to the console too
# with --verbose). On failure, shows the end of the log and aborts.
execute() {
  local info_msg="$1"
  local error_msg="$2"
  shift 2

  if [ -n "$info_msg" ]; then
    log "${CYA}(%d/%d): %s${c0}\n" "$CURRENT_STEP" "$TOTAL_STEPS" "$info_msg"
    CURRENT_STEP=$((CURRENT_STEP + 1))
  fi
  printf '+ %s\n' "$*" >> "$LOG_FILE"
  local status=0
  if [ "$VERBOSE" == "1" ]; then
    # Process substitution keeps "$@"'s exit status, unlike a pipe to tee.
    "$@" > >(tee -a "$LOG_FILE") 2>&1 || status=$?
  else
    "$@" >> "$LOG_FILE" 2>&1 || status=$?
  fi
  if [ "$status" -ne 0 ]; then
    if [ "$VERBOSE" != "1" ]; then
      printf "${YEL}Last lines of %s:${c0}\n" "$LOG_FILE" >&2
      tail -n 25 "$LOG_FILE" >&2
    fi
    die "${error_msg:-error}, check $LOG_FILE for details."
  fi
}

# Keep the previous build log around as build.log.old and start a fresh one.
start_log() {
  mkdir -p "${HERE}/out"
  if [ -f "$LOG_FILE" ]; then
    mv -f "$LOG_FILE" "$LOG_FILE.old"
  fi
  printf '%s %s, started %s\n' "$SCRIPTNAME" "$SCRIPTVER" "$(date '+%Y-%m-%d %H:%M:%S')" > "$LOG_FILE"
}

check_toolchain() {
  local tool
  for tool in gcc g++ ar ranlib windres; do
    command -v "${CROSS}-${tool}" >/dev/null || \
      die "${CROSS}-${tool} not found. Add the MinGW cross toolchain's bin/ to PATH"
  done
  command -v make >/dev/null || die "make not found"
  if [ "$WANT_WINWRAP" == "1" ]; then
    command -v git >/dev/null || die "git not found; it is needed to fetch winwrap"
  fi
  printf 'Toolchain: %s\n' "$("${CROSS}-g++" --version | head -n1)" >> "$LOG_FILE"
}

# The Notepad++ version as it is in PowerEditor/src/resource.h, for example
# 8.9.9.1.
npp_version() {
  local version
  version=$(sed -n 's/^#define VERSION_PRODUCT_VALUE L"\([0-9.]*\).*/\1/p' \
      "${HERE}/PowerEditor/src/resource.h" | head -n 1)
  [ -n "$version" ] || die "Cannot read the Notepad++ version from PowerEditor/src/resource.h"
  printf '%s' "$version"
}

# The makefile builds in the directory make is run from, and names what it
# makes there itself: bin.gcc.<cpu>[-debug]/ for the runnable result and the
# same with .build on the end for the objects. Those two are made to be this
# target's bin/ and obj/ by building inside out/<type>/<tag>/ and renaming.
# The names are put back first, so that an incremental build finds them.
MAKE_BIN=""
MAKE_OBJ=""

run_make() {
  local make_args=( -f "$MAKEFILE" "CROSS_COMPILE=${CROSS}-"
                    "NUMBER_OF_PROCESSORS=${JOB_COUNT}" )
  if [ "$WANT_DEBUG" == "1" ]; then
    make_args+=( DEBUG=1 )
  fi
  if [ "$VERBOSE" == "1" ]; then
    make_args+=( VERBOSE=1 )
  fi
  if [ "$WANT_WINWRAP" == "1" ]; then
    make_args+=( "WINWRAP_LIB=${WINWRAP_LIB}" )
  fi

  [ -d "${BUILD_DIR}/bin" ] && mv "${BUILD_DIR}/bin" "${BUILD_DIR}/${MAKE_BIN}"
  [ -d "${BUILD_DIR}/obj" ] && mv "${BUILD_DIR}/obj" "${BUILD_DIR}/${MAKE_OBJ}"
  local status=0
  # windir and WINDIR are what the makefile takes for a build on Windows.
  env -u windir -u WINDIR make -C "$BUILD_DIR" "${make_args[@]}" all || status=$?
  [ -d "${BUILD_DIR}/${MAKE_BIN}" ] && mv "${BUILD_DIR}/${MAKE_BIN}" "${BUILD_DIR}/bin"
  [ -d "${BUILD_DIR}/${MAKE_OBJ}" ] && mv "${BUILD_DIR}/${MAKE_OBJ}" "${BUILD_DIR}/obj"
  return "$status"
}

# Whether third_party/winwrap is a checkout with uncommitted changes. Such a
# checkout is built as it is and never moved, so that winwrap can be worked
# on in place.
winwrap_is_modified() {
  [ -d "${WINWRAP_PATH}/.git" ] && \
      [ -n "$(git -C "$WINWRAP_PATH" status --porcelain 2>/dev/null)" ]
}

# Brings third_party/winwrap to WINWRAP_REV, by cloning it or by moving an
# existing checkout.
fetch_winwrap() {
  local current=""
  if [ -d "${WINWRAP_PATH}/.git" ]; then
    current="$(git -C "$WINWRAP_PATH" rev-parse HEAD 2>/dev/null || true)"
    if [ "$current" == "$WINWRAP_REV" ]; then
      return 0
    fi
  else
    mkdir -p "$WINWRAP_PATH"
    git -C "$WINWRAP_PATH" init -q
    git -C "$WINWRAP_PATH" remote add origin "$WINWRAP_URL"
  fi
  git -C "$WINWRAP_PATH" fetch --depth 1 origin "$WINWRAP_REV"
  git -C "$WINWRAP_PATH" checkout -q --detach FETCH_HEAD
}

# winwrap's own makefile, building into this target's directory instead of
# into the checkout.
build_winwrap() {
  local make_args=( "CROSS=${CROSS}-" "OUTDIR=${WINWRAP_OUT}" "-j${JOB_COUNT}" )
  if [ "$WANT_DEBUG" == "1" ]; then
    make_args+=( DEBUG=1 )
  fi
  make -C "$WINWRAP_PATH" "${make_args[@]}" static
}

# That every function winwrap covers is taken from winwrap and not from a
# system DLL, and that the subsystem version is low enough. It does not show
# that the program starts on an old Windows: a function winwrap has no
# replacement for passes unnoticed.
check_imports() {
  local min_os="5.01"
  if [ "$TARGET_CPU" == "x86_64" ]; then
    min_os="5.02"
  fi
  python3 "${WINWRAP_PATH}/tools/check_imports.py" --min-os "$min_os" \
      "${BUILD_DIR}/bin/notepad++.exe"
}

# For --package: copy the complete, runnable Notepad++ into its own directory
# under Release/ (or Debug/ for --debug).
package_out() {
  local outdir="$1"
  local cpflags="-rf"
  if [ "$VERBOSE" == "1" ]; then
    cpflags+="v"
  fi
  # Start from an empty directory so stale files from older builds can't linger.
  rm -rf "$outdir"
  mkdir -p "$outdir"
  cp $cpflags "${BUILD_DIR}/bin/." "$outdir"/
  cp $cpflags "${HERE}/LICENSE" "$outdir/license.txt"
}

# select_target <x86 | x64>
select_target() {
  case $1 in
    x86)
        CROSS="i686-w64-mingw32"
        TARGET_NAME="Windows x86"
        TARGET_TAG="win32"
        TARGET_CPU="i686"
        ;;
    x64)
        CROSS="x86_64-w64-mingw32"
        TARGET_NAME="Windows x64"
        TARGET_TAG="win64"
        TARGET_CPU="x86_64"
        ;;
  esac
  BUILD_TYPE="Release"
  local suffix=""
  if [ "$WANT_DEBUG" == "1" ]; then
    BUILD_TYPE="Debug"
    suffix="-debug"
  fi
  BUILD_SUBDIR="out/${BUILD_TYPE}/${TARGET_TAG}"
  BUILD_DIR="${HERE}/${BUILD_SUBDIR}"
  MAKE_BIN="bin.gcc.${TARGET_CPU}${suffix}"
  MAKE_OBJ="${MAKE_BIN}.build"
  WINWRAP_OUT="${BUILD_DIR}/winwrap"
  WINWRAP_LIB="${WINWRAP_OUT}/libwinwrap.a"
}

# For --clean: remove every target's build directory and package, and the
# generated header.
clean_all() {
  execute "Removing out/, Release/ and Debug/" "Failed to remove build directories" \
      rm -rf "${HERE}/out/Release" "${HERE}/out/Debug" "${HERE}/Release" "${HERE}/Debug"
  execute "Removing the generated header" "Failed to remove ${GENERATED_HEADER}" \
      rm -f "$GENERATED_HEADER"
}

build_target() {
  local outdir
  outdir="${HERE}/${BUILD_TYPE}/npp_${TARGET_TAG}_$(npp_version)"

  local warnings_before
  warnings_before=$(grep -c 'warning:' "$LOG_FILE" || true)

  log "${GRE}Building Notepad++ %s for %s using %s (%s)...${c0}\n" "$(npp_version)" "$TARGET_NAME" "$CROSS" "$BUILD_TYPE"

  # A full rebuild only removes this target's own build directory.
  if [ "$WANT_INCREMENTAL" != "1" ]; then
    execute "Removing ${BUILD_SUBDIR}/" "Failed to remove ${BUILD_SUBDIR}" rm -rf "$BUILD_DIR"
  fi
  mkdir -p "$BUILD_DIR"

  if [ "$WANT_WINWRAP" == "1" ]; then
    execute "Building winwrap ${WINWRAP_LABEL}" "Failed to build winwrap" build_winwrap
  fi

  execute "Building Scintilla, Lexilla and Notepad++" "Build failed" run_make

  if [ "$WANT_WINWRAP" == "1" ]; then
    if command -v python3 >/dev/null; then
      execute "Checking that notepad++.exe uses winwrap" \
          "notepad++.exe does not take its functions from winwrap" check_imports
    else
      log "${YEL}(%d/%d): python3 not found, so the imports of notepad++.exe were not checked${c0}\n" \
          "$CURRENT_STEP" "$TOTAL_STEPS"
      CURRENT_STEP=$((CURRENT_STEP + 1))
    fi
  fi

  local warnings
  warnings=$(( $(grep -c 'warning:' "$LOG_FILE" || true) - warnings_before ))
  if [ "$WANT_PACKAGE" == "1" ]; then
    execute "Packaging to ${outdir#"$HERE"/}/" "Packaging failed" package_out "$outdir"
  else
    outdir="${BUILD_DIR}/bin"
  fi

  log "${GRE}Done! %s compiler warnings, log at ${CYA}%s${c0}\n" "$warnings" "$LOG_FILE"
  if [ "$WANT_PACKAGE" == "1" ]; then
    log "${GRE}Packaged %s files to ${CYA}%s${c0}\n" "$(find "$outdir" -type f | wc -l)" "$outdir"
  fi
  log "${GRE}Binaries:${c0}\n"
  local f
  for f in "$outdir"/*.exe "$outdir"/*.dll; do
    [ -f "$f" ] || continue
    log "  %-40s %9s bytes\n" "${f#"$HERE"/}" "$(stat -c %s "$f")"
  done
}

# Report a command line mistake, show the usage, and abort.
usage_error() {
  yell "${RED}$*${c0}\n"
  show_help 1
}

# The architecture comes first. Only the options that do not build anything
# may be used without one.
case ${1:-} in
  x86|x64)
      WANT_ARCH="$1"
      shift
      ;;
  --all)
      WANT_ALL=1
      shift
      ;;
  -h|--help|--version|-c|--clean)
      ;;
  "")
      usage_error "No architecture given (x86, x64 or --all)"
      ;;
  *)
      usage_error "The first argument must be x86, x64 or --all, not '$1'"
      ;;
esac

while :; do
  case ${1:-} in
    -h|--help)
        show_help
        ;;
    --version)
        show_version
        ;;
    -c|--clean)
        WANT_CLEAN=1
        ;;
    -i|--incremental)
        WANT_INCREMENTAL=1
        ;;
    -p|--package)
        WANT_PACKAGE=1
        ;;
    --all)
        usage_error "--all takes the place of the architecture, so it must come first and alone"
        ;;
    -d|--debug)
        WANT_DEBUG=1
        ;;
    --no-winwrap)
        WANT_WINWRAP=0
        ;;
    -v|--verbose)
        VERBOSE=1
        ;;
    -j|--jobs)
        [ -n "${2:-}" ] || usage_error "$1 needs a job count"
        JOB_COUNT="$2"
        shift
        ;;
    -j?*)
        JOB_COUNT="${1#-j}"
        ;;
    "")
        # No arguments left. An explicitly empty argument is also an error.
        [ "$#" -eq 0 ] && break
        usage_error "Empty argument"
        ;;
    -?*)
        usage_error "Unknown option '$1'"
        ;;
    *)
        usage_error "Unexpected argument '$1'"
        ;;
  esac
  shift
done

[[ "$JOB_COUNT" =~ ^[1-9][0-9]*$ ]] || usage_error "Invalid job count '$JOB_COUNT'"
if [ "$WANT_CLEAN" == "1" ]; then
  # --clean removes the objects and packages of every architecture, so it
  # takes no build options.
  if [ "$WANT_INCREMENTAL$WANT_PACKAGE$WANT_DEBUG$WANT_ALL$WANT_WINWRAP" != "00001" ] || [ -n "$WANT_ARCH" ]; then
    usage_error "--clean cannot be combined with an architecture or build options"
  fi
elif [ "$WANT_ALL" != "1" ] && [ -z "$WANT_ARCH" ]; then
  usage_error "No architecture given (x86, x64 or --all)"
fi

if [ "$WANT_ALL" == "1" ]; then
  TARGETS=( x86 x64 )
else
  TARGETS=( "$WANT_ARCH" )
fi

start_log

if [ "$WANT_CLEAN" == "1" ]; then
  TOTAL_STEPS=2
  log "${YEL}Cleaning build artifacts...${c0}\n"
  clean_all
  # Nothing went wrong, so the log of the clean itself is not worth keeping.
  rm -rf "${HERE}/out"
  printf "${GRE}Done cleaning.${c0}\n"
  exit 0
fi

# Check every toolchain before building anything, so that --all cannot fail
# on a missing compiler after the first target has already been built.
for target in "${TARGETS[@]}"; do
  select_target "$target"
  check_toolchain
done

STEPS_PER_TARGET=2
if [ "$WANT_INCREMENTAL" == "1" ]; then
  STEPS_PER_TARGET=1
fi
if [ "$WANT_PACKAGE" == "1" ]; then
  STEPS_PER_TARGET=$((STEPS_PER_TARGET + 1))
fi
if [ "$WANT_WINWRAP" == "1" ]; then
  # Building winwrap, and checking the imports afterwards.
  STEPS_PER_TARGET=$((STEPS_PER_TARGET + 2))
fi
TOTAL_STEPS=$(( STEPS_PER_TARGET * ${#TARGETS[@]} ))
if [ "$WANT_WINWRAP" == "1" ]; then
  if winwrap_is_modified; then
    WINWRAP_LABEL="$(git -C "$WINWRAP_PATH" rev-parse --short HEAD 2>/dev/null || echo unknown), modified"
    log "${YEL}third_party/winwrap has uncommitted changes; building it as it is, not the pinned %s${c0}\n" \
        "${WINWRAP_REV:0:7}"
  else
    TOTAL_STEPS=$((TOTAL_STEPS + 1))
    execute "Fetching winwrap ${WINWRAP_REV:0:7}" "Failed to fetch winwrap" fetch_winwrap
  fi
fi

for target in "${TARGETS[@]}"; do
  select_target "$target"
  build_target
done
if [ "${#TARGETS[@]}" -gt 1 ]; then
  log "${GRE}All %d targets built.${c0}\n" "${#TARGETS[@]}"
fi

exit 0
