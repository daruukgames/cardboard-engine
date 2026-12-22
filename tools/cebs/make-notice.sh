#!/bin/sh
# Deprecation notice printed by the retired Makefile build targets.
# The CEBS mention is an OSC 8 hyperlink to the ./cebs launcher when stdout is
# a terminal; elsewhere the message is printed as plain text. Exits non-zero so
# scripts and CI do not mistake the notice for a successful build.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
CEBS="$ROOT/cebs"

link_text=''
if [ -t 1 ] && [ -z "${CEBS_NO_HYPERLINKS:-}" ]; then
    case "${TERM:-dumb}" in
        ''|dumb|linux|cons25|vt100|vt220) ;;
        *)
            esc=$(printf '\033')
            open="${esc}]8;;file://${CEBS}${esc}\\"
            close="${esc}]8;;${esc}\\"
            link_text="${open}CEBS (Cardboard Engine Build System)${close}"
            ;;
    esac
fi
if [ -z "$link_text" ]; then
    link_text='CEBS (Cardboard Engine Build System)'
fi

printf '%s\n' \
    'Hey, DaRuukGames here. Are you trying to compile Cardboard Engine' \
    "manually? Not anymore! You should use ${link_text}," \
    'which is awesome. It lets you build the project without having to mingle' \
    'with make commands.' \
    '' \
    'See you later!'

exit 1
