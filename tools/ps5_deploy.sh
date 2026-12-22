#!/bin/sh
# Cardboard Engine - one-command PS5 deploy loop.
# Builds the relocatable app object, packages it with the native app
# boilerplate, uploads the folder over FTP (default) or SCP, optionally launches
# it and compares a console capture against a desktop reference frame.
#
# Required: PS5_OPENGL_PREFIX and PS5_PACKAGE_CMD (or PS5_SKIP_BUILD=1 with an
# existing build/ps5/cardboard_demo.o).
# Packaging: PS5_PACKAGE_CMD runs in the repository root with CE_APP_OBJECT set
# to the built object and must produce an application folder in PS5_PACKAGE_DIR
# containing eboot.bin and param.json. PS5_PACKAGE_DIR may instead point at an
# already packaged folder.
# Upload: PS5_HOST, optional PS5_USER (default anonymous), PS5_PORT (2121),
# PS5_TRANSPORT (ftp or ssh), PS5_REMOTE_DIR (default
# /data/homebrew/$PS5_TITLE_ID), PS5_TITLE_ID (default PPSA99006).
# Optional: PS5_LAUNCH_CMD (executed locally), PS5_CAPTURE_CMD (writes a frame
# to $PS5_CAPTURE_PATH on this host), PS5_REFERENCE_CAPTURE + PS5_DIFF_REPORT.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"

die() {
    printf 'ps5-deploy: %s\n' "$*" >&2
    exit 1
}

say() {
    printf '[ps5-deploy] %s\n' "$*"
}

: "${PS5_PACKAGE_DIR:=$ROOT/build/ps5/package}"
: "${PS5_TITLE_ID:=PPSA99006}"
: "${PS5_REMOTE_DIR:=/data/homebrew/$PS5_TITLE_ID}"
: "${PS5_PORT:=2121}"
: "${PS5_USER:=anonymous}"
: "${PS5_TRANSPORT:=ftp}"

if [ "${PS5_SKIP_BUILD:-0}" != "1" ]; then
    [ -n "${PS5_OPENGL_PREFIX:-}" ] || die "PS5_OPENGL_PREFIX is not set"
    say "building PS5 app object"
    make -f Makefile.ps5 PS5_OPENGL_PREFIX="$PS5_OPENGL_PREFIX" \
        PS5_PAYLOAD_SDK="${PS5_PAYLOAD_SDK:-/opt/ps5-payload-sdk}"
fi

APP_OBJECT="$ROOT/build/ps5/cardboard_demo.o"
[ -f "$APP_OBJECT" ] || die "missing $APP_OBJECT; run 'make -f Makefile.ps5 PS5_OPENGL_PREFIX=...' first"

if [ -n "${PS5_PACKAGE_CMD:-}" ]; then
    say "packaging with native app boilerplate"
    CE_APP_OBJECT="$APP_OBJECT" PS5_APP_OBJECT="$APP_OBJECT" \
        PS5_PACKAGE_DIR="$PS5_PACKAGE_DIR" PS5_TITLE_ID="$PS5_TITLE_ID" \
        sh -c "$PS5_PACKAGE_CMD"
fi

[ -f "$PS5_PACKAGE_DIR/eboot.bin" ] || \
    die "package folder '$PS5_PACKAGE_DIR' has no eboot.bin (set PS5_PACKAGE_CMD or PS5_PACKAGE_DIR)"
[ -f "$PS5_PACKAGE_DIR/param.json" ] || \
    die "package folder '$PS5_PACKAGE_DIR' has no param.json"

if [ -n "${PS5_LAUNCH_CMD:-}" ]; then
    say "running launch hook"
    sh -c "$PS5_LAUNCH_CMD"
fi

[ -n "${PS5_HOST:-}" ] || die "PS5_HOST is not set (console IP or hostname)"
say "uploading $PS5_PACKAGE_DIR to $PS5_HOST:$PS5_REMOTE_DIR ($PS5_TRANSPORT)"
if [ "$PS5_TRANSPORT" = "ssh" ]; then
    command -v scp >/dev/null 2>&1 || die "scp is required for PS5_TRANSPORT=ssh"
    scp -P "${PS5_PORT_SSH:-22}" -r "$PS5_PACKAGE_DIR" \
        "$PS5_USER@$PS5_HOST:$PS5_REMOTE_DIR"
else
    if command -v lftp >/dev/null 2>&1; then
        printf 'set ftp:ssl-allow no\nmirror -R -e "%s" "%s"\nquit\n' \
            "$PS5_PACKAGE_DIR" "$PS5_REMOTE_DIR" | \
            lftp -u "$PS5_USER,${PS5_PASSWORD:-}" -p "$PS5_PORT" "$PS5_HOST"
    elif command -v curl >/dev/null 2>&1; then
        (cd "$PS5_PACKAGE_DIR" && find . -type f | while IFS= read -r file; do
            remote="$PS5_REMOTE_DIR/${file#./}"
            mkdir_cmd=";type=i"
            curl --fail --silent --show-error --ftp-create-dirs \
                -u "$PS5_USER:${PS5_PASSWORD:-}" \
                -T "$file" "ftp://$PS5_HOST:$PS5_PORT$remote$mkdir_cmd" || exit 1
        done)
    else
        die "install lftp or curl for FTP upload, or set PS5_TRANSPORT=ssh"
    fi
fi

if [ -n "${PS5_CAPTURE_CMD:-}" ]; then
    : "${PS5_CAPTURE_PATH:=$ROOT/build/ps5/console_capture.png}"
    say "capturing console frame to $PS5_CAPTURE_PATH"
    sh -c "$PS5_CAPTURE_CMD"
    [ -f "$PS5_CAPTURE_PATH" ] || die "PS5_CAPTURE_CMD did not create $PS5_CAPTURE_PATH"
    if [ -n "${PS5_REFERENCE_CAPTURE:-}" ]; then
        say "diffing against desktop reference $PS5_REFERENCE_CAPTURE"
        make -s image-diff
        REPORT_ARGS=""
        [ -z "${PS5_DIFF_REPORT:-}" ] || REPORT_ARGS="$PS5_DIFF_REPORT"
        ./build/cardboard_image_diff "$PS5_REFERENCE_CAPTURE" "$PS5_CAPTURE_PATH" \
            $REPORT_ARGS
    fi
fi

say "done"
