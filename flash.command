#!/bin/sh
# macOS Finder opens .command files in Terminal.
exec python3 "$(dirname "$0")/tools/flash_x7p.py" "$@"
