#!/bin/sh
# Notepad++ Legacy: what PowerEditor/src/NppLibsVersionH-generator.bat does,
# for a build on a machine that has no cmd to run a batch file with, which is
# a cross build from Linux. Writes PowerEditor/src/NppLibsVersion.h with the
# versions of Scintilla, Lexilla and Boost.Regex, read out of their sources.

here=$(cd -- "$(dirname -- "$0")" && pwd) || exit 1
root=$here/../..
output=$root/PowerEditor/src/NppLibsVersion.h

# version <macro> <file>: the quoted string that <macro> is defined as.
version() {
  found=$(sed -n "s/^#define $1 \(\"[^\"]*\"\).*/\1/p" "$2" | head -n 1)
  echo "${found:-\"N/A\"}"
}

scintilla=$(version VERSION_SCINTILLA "$root/scintilla/win32/ScintRes.rc")
lexilla=$(version VERSION_LEXILLA "$root/lexilla/src/LexillaVersion.rc")
boost=$(version BOOST_LIB_VERSION "$root/boostregex/boost/version.hpp")

echo "Scintilla version detected: $scintilla"
echo "Lexilla version detected: $lexilla"
echo "Boost Regex version detected: $boost"

# Only rewritten when it would change, so that a second make does not find
# the About dialog out of date.
new="// NppLibsVersion.h
// - maintained by NppLibsVersionH-generator.sh
#define NPP_SCINTILLA_VERSION $scintilla
#define NPP_LEXILLA_VERSION $lexilla
#define NPP_BOOST_REGEX_VERSION $boost"
if [ ! -f "$output" ] || [ "$(cat "$output")" != "$new" ]; then
  printf '%s\n' "$new" > "$output"
fi
