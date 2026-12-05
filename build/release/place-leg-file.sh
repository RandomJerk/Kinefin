#!/usr/bin/env bash
# SPDX-FileCopyrightText: 2026 Kinefin contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Move the one file a build job uploaded out of the folder its artifact was downloaded into, and into the folder the release scripts read. The folder belongs to one arch, so the file name it may hold is fixed: a missing, extra, nested, renamed or linked file fails the job
set -euo pipefail

usage() {
    cat >&2 <<'EOF'
usage: place-leg-file.sh <download-dir> <file-name> <dest-dir>
  <download-dir> is the folder of one artifact and must hold <file-name>, a regular file, and nothing else at any depth
  moves it to <dest-dir>/<file-name> (created if missing) and refuses to replace a file that is already there
exit: 0 ok, 1 a check failed, 2 bad input
EOF
}

if [[ $# -ne 3 ]]; then
    usage
    exit 2
fi
from=$1
name=$2
to=$3

if [[ ! "$name" =~ ^[A-Za-z0-9][A-Za-z0-9._-]*$ ]]; then
    echo "place-leg-file: $name is not a plain file name" >&2
    exit 2
fi
if [[ ! -d "$from" || -L "$from" ]]; then
    echo "place-leg-file: $from is not a folder" >&2
    exit 1
fi

mapfile -d '' found < <(find "$from" -mindepth 1 -print0)
if [[ ${#found[@]} -ne 1 || "${found[0]}" != "$from/$name" ]]; then
    echo "place-leg-file: $from must hold $name and nothing else, it holds: $(printf '%q ' "${found[@]#"$from"/}")" >&2
    exit 1
fi
if [[ ! -f "$from/$name" || -L "$from/$name" ]]; then
    echo "place-leg-file: $from/$name is not a regular file" >&2
    exit 1
fi
if [[ -e "$to/$name" || -L "$to/$name" ]]; then
    echo "place-leg-file: $to/$name exists already" >&2
    exit 1
fi

mkdir -p "$to"
mv -- "$from/$name" "$to/$name"
