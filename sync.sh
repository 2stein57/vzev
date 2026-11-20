/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#!/bin/bash
# Sync only new XML files that don't already exist (either as .xml or .zst compressed)

set -e

# REMOTE_HOST="your-server.example.com"
# REMOTE_PATH="/home/vzev/"
# LOCAL_DATA_DIR="./data/"

# Example usage:
# REMOTE_HOST="your-server.example.com" LOCAL_DATA_DIR="./data/" ./sync.sh

if [ -z "$REMOTE_HOST" ] || [ -z "$LOCAL_DATA_DIR" ]; then
    echo "Please set REMOTE_HOST and LOCAL_DATA_DIR environment variables"
    echo "Example: REMOTE_HOST=your-server.example.com LOCAL_DATA_DIR=./data/ $0"
    exit 1
fi

REMOTE_PATH="${REMOTE_PATH:-/home/vzev/}"

# Create temp file for rsync filter rules
TEMP_FILTER=$(mktemp) || exit 1

# Generate filter rules from local files (including subdirectories)
# For each .xml or .zst file, record the relative path to exclude from remote sync
cd "$LOCAL_DATA_DIR"
find . -type f \( -name "*.xml" -o -name "*.zst" -o -name "*.zstd" \) | while read -r local_file; do
    # Remove leading ./ and .zst/.zstd extension
    filename="${local_file#./}"
    xml_name="${filename%.zst}"
    xml_name="${xml_name%.zstd}"
    echo "$xml_name"
done > "$TEMP_FILTER"

# Execute rsync - only download files not in the exclude list
# Use --chmod to ensure files are readable (remote files may be root-only rw-------)
rsync -rv --chmod=u+rw,go+r --exclude-from="$TEMP_FILTER" "$REMOTE_HOST:$REMOTE_PATH" "$LOCAL_DATA_DIR"

# Cleanup
rm -f "$TEMP_FILTER"