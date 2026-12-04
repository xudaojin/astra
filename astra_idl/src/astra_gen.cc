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
#include <cstdio>
#include <string>

#include "astra/idl/generator.hpp"

namespace
{

    void print_usage()
    {
        std::fprintf(stderr, "usage: astra_gen <descriptor_set.pb> <out_dir>\n");
        std::fprintf(stderr,
                     "  <descriptor_set.pb>  protoc --descriptor_set_out --include_imports output\n"
                     "  <out_dir>            directory that receives <stem>.astra.hpp/.cc\n");
    }

} // namespace

int main(int argc, char** argv)
{
    if (argc != 3)
    {
        print_usage();
        return 2;
    }
    const std::string descriptor_path = argv[1];
    const std::string output_dir = argv[2];

    const astra::idl::GenerateResult result = astra::idl::generate(descriptor_path, output_dir);
    for (const astra::idl::SkippedFile& skipped : result.skipped)
    {
        std::printf("astra_gen: skip '%s': %s\n", skipped.file_name.c_str(), skipped.reason.c_str());
    }
    for (const std::string& written : result.written)
    {
        std::printf("astra_gen: generated '%s'\n", written.c_str());
    }
    if (!result.ok())
    {
        std::fprintf(stderr, "astra_gen: error: %s\n", result.error.c_str());
        return 1;
    }
    std::printf("astra_gen: %zu file(s) written, %zu file(s) skipped\n", result.written.size(), result.skipped.size());
    return 0;
}
