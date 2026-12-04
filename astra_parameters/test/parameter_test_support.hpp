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
#ifndef ASTRA_PARAMETERS_TEST_PARAMETER_TEST_SUPPORT_HPP_
#define ASTRA_PARAMETERS_TEST_PARAMETER_TEST_SUPPORT_HPP_

// Fixtures shared by the astra_parameters tests that need a writable file.
//
// The directory comes from CMake so the test never guesses about the sandbox or
// the current directory; every file is removed by its destructor.

#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <string>

namespace astra_parameters_test
{

    /// The directory CMake guarantees this test binary may write.
    inline std::string TempDirectory() { return ASTRA_PARAMETERS_TEST_TMPDIR; }

    /// One temporary file with the given contents, deleted when it goes out of scope.
    class TempFile
    {
    public:
        explicit TempFile(const std::string& contents, const std::string& suffix = ".yaml")
        {
            static int counter = 0;
            path_ =
                TempDirectory() + "/parameter_" + std::to_string(::getpid()) + "_" + std::to_string(counter++) + suffix;
            std::ofstream file(path_.c_str(), std::ios::binary | std::ios::trunc);
            file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
        }

        ~TempFile() { std::remove(path_.c_str()); }

        TempFile(const TempFile&) = delete;
        TempFile& operator=(const TempFile&) = delete;

        const std::string& path() const { return path_; }

    private:
        std::string path_;
    };

} // namespace astra_parameters_test

#endif // ASTRA_PARAMETERS_TEST_PARAMETER_TEST_SUPPORT_HPP_
