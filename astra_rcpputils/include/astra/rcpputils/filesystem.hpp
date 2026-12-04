/******************************************************************************
 * Copyright 2026 The Waytous Authors. All Rights Reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * @author  xudaojin
 * @email   xudaojin@waytous.com
 * @date    2026-11-05
 *****************************************************************************/
#ifndef ASTRA_RCPPUTILS_FILESYSTEM_HPP_
#define ASTRA_RCPPUTILS_FILESYSTEM_HPP_

#include <string>

namespace astra::rcpputils
{

    /// Return whether @p path exists. A missing path is not an error.
    ///
    /// @throws std::runtime_error when the path cannot be inspected for a reason
    ///   other than non-existence (for example EACCES); the message is the
    ///   astra_rcutils error state text, which names stat() and the errno text.
    bool path_exists(const std::string& path);

    /// Return whether @p path exists and is a directory.
    ///
    /// @throws std::runtime_error as path_exists does.
    bool is_directory(const std::string& path);

    /// Return whether @p path exists and is a regular file.
    ///
    /// @throws std::runtime_error as path_exists does.
    bool is_file(const std::string& path);

    /// Read the whole content of @p path into @p out.
    ///
    /// Binary safe: the file is copied byte for byte and no text mode translation
    /// happens. @p out is cleared first, so a failure never leaves a partial result.
    ///
    /// @throws std::runtime_error when @p out is null, when open()/read() fails or
    ///   when the file cannot be closed. The message has the form
    ///   "read_text_file: open('/path') failed: No such file or directory (errno=2)",
    ///   so it always carries the errno text and number.
    void read_text_file(const std::string& path, std::string* out);

    /// Replace the whole content of @p path with @p content.
    ///
    /// The file is created when missing and truncated otherwise, with mode 0644 and
    /// without a temporary file or rename.
    ///
    /// @throws std::runtime_error when open()/write()/close() fails; the message has
    ///   the form "write_text_file: open('/path') failed: No such file or directory
    ///   (errno=2)" and carries the errno text and number.
    void write_text_file(const std::string& path, const std::string& content);

    /// Join @p left and @p right with exactly one '/' at the boundary.
    ///
    /// Reuses astra_rcutils_join_path semantics: an empty operand is returned as-is,
    /// a separator present on either side is reused, and paths are not normalized.
    /// Memory comes from the current default astra_rcutils allocator and is released
    /// before returning.
    ///
    /// @throws std::runtime_error when the default allocator fails or the joined
    ///   length overflows; the message is the astra_rcutils error state text.
    std::string path_join(const std::string& left, const std::string& right);

} // namespace astra::rcpputils

#endif // ASTRA_RCPPUTILS_FILESYSTEM_HPP_
