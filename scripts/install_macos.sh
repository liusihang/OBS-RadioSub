#!/bin/bash
set -euo pipefail

if [[ "$(uname -s)" != Darwin ]]; then
    echo "This installer is for macOS." >&2
    exit 1
fi
if pgrep -ix obs >/dev/null; then
    echo "Quit OBS Studio before installing OBS RadioSub." >&2
    exit 1
fi

here="$(cd -- "$(dirname -- "$0")" && pwd -P)"
bundle="$here/obs-radiosub.plugin"
if [[ ! -x "$bundle/Contents/MacOS/obs-radiosub" ||
      ! -x "$bundle/Contents/Resources/worker/obs-radiosub-worker" ||
      ! -d "$bundle/Contents/Resources/worker/_internal" ||
      ! -f "$bundle/Contents/Resources/engine.json" ]]; then
    echo "Extract the complete macOS ZIP and run the installer next to obs-radiosub.plugin." >&2
    exit 1
fi

# A native build must match the running OBS process, including OBS under Rosetta.
actual="$(file -b "$bundle/Contents/MacOS/obs-radiosub")"
# sysctl detects Apple Silicon even when this shell runs under Rosetta.
if [[ "$(sysctl -n hw.optional.arm64 2>/dev/null || true)" != 1 && "$actual" != *x86_64* ]]; then
    echo "Download the macos-x86_64 package for this Intel Mac." >&2
    exit 1
fi
codesign --verify --deep --strict "$bundle"

config="$HOME/Library/Application Support/obs-studio"
plugins="$config/plugins"
target="$plugins/obs-radiosub.plugin"
mkdir -p "$plugins"
if [[ -L "$target" || ( -e "$target" && ! -d "$target" ) ]]; then
    echo "Move the existing item at $target before installing." >&2
    exit 1
fi

stage="$(mktemp -d "$config/.obs-radiosub-stage.XXXXXX")"
trap 'rm -rf "$stage"' EXIT
ditto "$bundle" "$stage/obs-radiosub.plugin"
backup=""
if [[ -d "$target" ]]; then
    backups="$config/obs-radiosub-backups"
    mkdir -p "$backups"
    backup="$(mktemp -d "$backups/$(date -u '+%Y%m%dT%H%M%SZ').XXXXXX")/obs-radiosub.plugin"
    mv "$target" "$backup"
fi
if ! mv "$stage/obs-radiosub.plugin" "$target"; then
    if [[ -n "$backup" && ! -e "$target" ]]; then
        mv "$backup" "$target"
    fi
    exit 1
fi

echo "Installed: $target"
if [[ -n "$backup" ]]; then
    echo "Previous installation: $backup"
fi
