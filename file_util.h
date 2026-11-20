/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <string>
#include <vector>

namespace vzev {

/**
 * Read a file into a string, transparently decompressing .zstd/.zst files.
 * If the filename ends with .zstd or .zst, the file is decompressed on the fly.
 * Otherwise, the file is read as-is.
 * Returns empty string on error.
 */
std::string read_file(const std::string& filename);

/**
 * Check if a file is compressed (has .zstd or .zst extension).
 */
bool is_zstd_compressed(const std::string& filename);

} // namespace