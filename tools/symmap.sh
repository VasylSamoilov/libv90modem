#!/bin/sh
# tools/symmap.sh NM OBJECT [PREFIX [SECOND]]
# (PREFIX v90m unless given; the fax library's is v90mfax. SECOND: the
# prefix of another public API in the same object, its names left as they are
# too)
# The internal symbols of the static library's one relocatable object, as
# an objcopy --redefine-syms map: each global symbol the library defines,
# other than the public API (v90m_* without a second underscore) and the
# compiler's own (__*, .*), is renamed v90m__i_<name>: the library's own
# v90m__* accessors too (v90m__ec becomes v90m__i_v90m__ec). They stay global, which every target's
# relocations allow (making them local does not: i686's PC thunks, MIPS's
# GOT16), and cannot clash with a program's names. Where C names carry a
# leading underscore (32-bit Windows) it stays in front. An NM that fails or
# finds nothing fails the build: an empty map would leave every name as it is.
set -e
nm=$1; obj=$2; p=${3:-v90m}; q=${4:-$p}
syms=$($nm -g --defined-only "$obj")        # its own line: set -e sees nm's status
syms=$(echo "$syms" | awk 'NF >= 3 { print $3 }' | sort -u)
[ -n "$syms" ] || { echo "symmap: $nm names no symbol defined in $obj" >&2; exit 1; }
u=""; echo "$syms" | grep -qx "_${p}_init" && u="_"
echo "$syms" | awk -v u="$u" -v p="$p" -v q="$q" '
    { n = $0 }
    u != "" { if (substr(n, 1, 1) != "_") next; n = substr(n, 2) }
    index(n, p "__i_") == 1 { next }
    index(n, p "_") == 1 && index(n, p "__") != 1 { next }
    index(n, q "_") == 1 && index(n, q "__") != 1 { next }
    n ~ /^_/ || n ~ /^\./ || n ~ /^\$/ { next }
    { print u n " " u p "__i_" n }'
