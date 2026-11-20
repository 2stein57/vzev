/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include "file_util.h"
#include <fstream>
#include <sstream>
#include <cstring>
#include <zstd.h>

namespace vzev {

bool is_zstd_compressed(const std::string& filename) {
    // Check both .zstd (5 chars) and .zst (4 chars) extensions
    if (filename.size() >= 5 && filename.substr(filename.size() - 5) == ".zstd") {
        return true;
    }
    if (filename.size() >= 4 && filename.substr(filename.size() - 4) == ".zst") {
        return true;
    }
    return false;
}

std::string read_file(const std::string& filename) {
    if (is_zstd_compressed(filename)) {
        // Read compressed file
        std::ifstream f(filename, std::ios::binary);
        if (!f.is_open()) return "";

        // Get file size for buffer allocation
        f.seekg(0, std::ios::end);
        size_t compressed_size = f.tellg();
        f.seekg(0, std::ios::beg);

        if (compressed_size == 0) {
            f.close();
            return "";
        }

        // Read compressed data into buffer
        std::vector<char> compressed_buf(compressed_size);
        f.read(compressed_buf.data(), compressed_size);
        f.close();

        // Decompress using zstd
        size_t const buffer_size = ZSTD_getFrameContentSize(
            compressed_buf.data(), compressed_size);

        // If we can't determine the size, use a large buffer and grow if needed
        if (buffer_size == ZSTD_CONTENTSIZE_UNKNOWN ||
            buffer_size == ZSTD_CONTENTSIZE_ERROR) {
            // Estimate decompress size (rough heuristic: 4x compressed size)
            size_t estimated_size = compressed_size * 4;
            std::vector<char> decompressed_buf(estimated_size);

            while (true) {
                size_t const result = ZSTD_decompress(
                    decompressed_buf.data(), estimated_size,
                    compressed_buf.data(), compressed_size);

                if (ZSTD_isError(result)) {
                    // Try doubling the buffer size
                    estimated_size *= 2;
                    if (estimated_size > compressed_size * 100) {
                        // Too large, give up
                        fprintf(stderr, "ZSTD decompression error: %s\n",
                                ZSTD_getErrorName(result));
                        return "";
                    }
                    decompressed_buf.resize(estimated_size);
                    continue;
                }

                decompressed_buf.resize(result);
                decompressed_buf.push_back('\0'); // null-terminate
                return std::string(decompressed_buf.data());
            }
        }

        // We know the expected decompressed size
        std::vector<char> decompressed_buf(buffer_size + 1); // +1 for null terminator

        size_t const result = ZSTD_decompress(
            decompressed_buf.data(), buffer_size,
            compressed_buf.data(), compressed_size);

        if (ZSTD_isError(result)) {
            fprintf(stderr, "ZSTD decompression error: %s\n",
                    ZSTD_getErrorName(result));
            return "";
        }

        decompressed_buf[buffer_size] = '\0';
        return std::string(decompressed_buf.data());
    } else {
        // Regular file: read as-is
        std::ifstream f(filename);
        if (!f.is_open()) return "";
        std::stringstream buffer;
        buffer << f.rdbuf();
        return buffer.str();
    }
}

} // namespace