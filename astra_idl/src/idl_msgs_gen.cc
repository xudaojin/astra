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
#include <vector>

#include "astra/idl/idl_generator.hpp"

namespace
{

    void print_usage()
    {
        std::fprintf(stderr, "usage: idl_msgs_gen -o <out_dir> [-I <dir>]... [--python-out <dir>]\n"
                             "                   [--python-module <name>] <file.idl>...\n");
        std::fprintf(stderr,
                     "  -o <out_dir>           directory that receives one header per type at the path of the\n"
                     "                         type's IDL name (<pkg>/msg/<snake_case>.hpp), <stem>_types.cc\n"
                     "                         and the type registry of docs/09-type-registry.md\n"
                     "                         (types/index.json + JSON per type)\n"
                     "  -I <dir>               directory searched for #include; the input's own directory is\n"
                     "                         implicit\n"
                     "  --python-out <dir>     also write the Python message classes of docs/design/\n"
                     "                         astra_rclpy.md: one module, one class per type\n"
                     "  --python-module <name> module (and file) name of that projection; default: the stem of\n"
                     "                         the first .idl. '__init__' turns the output directory into a\n"
                     "                         Python package directory (share/astra/python/<pkg>/msg/__init__.py)\n");
    }

} // namespace

int main(int argc, char** argv)
{
    std::string output_dir;
    std::string python_output_dir;
    std::string python_module_name;
    std::vector<std::string> include_dirs;
    std::vector<std::string> idl_files;

    for (int index = 1; index < argc; ++index)
    {
        const std::string argument = argv[index];
        if (argument == "-o" || argument == "-I" || argument == "--python-out" || argument == "--python-module")
        {
            if (index + 1 >= argc)
            {
                std::fprintf(stderr, "idl_msgs_gen: error: '%s' needs a value\n", argument.c_str());
                print_usage();
                return 2;
            }
            if (argument == "-o")
            {
                output_dir = argv[++index];
            }
            else if (argument == "--python-out")
            {
                python_output_dir = argv[++index];
            }
            else if (argument == "--python-module")
            {
                python_module_name = argv[++index];
            }
            else
            {
                include_dirs.push_back(argv[++index]);
            }
            continue;
        }
        if (argument.size() > 2 && argument.compare(0, 2, "-I") == 0)
        {
            include_dirs.push_back(argument.substr(2));
            continue;
        }
        if (argument == "-h" || argument == "--help")
        {
            print_usage();
            return 0;
        }
        if (!argument.empty() && argument.front() == '-')
        {
            std::fprintf(stderr, "idl_msgs_gen: error: unknown option '%s'\n", argument.c_str());
            print_usage();
            return 2;
        }
        idl_files.push_back(argument);
    }

    if (output_dir.empty() || idl_files.empty())
    {
        print_usage();
        return 2;
    }

    const astra::idl::GenerateIdlResult result =
        astra::idl::generate_idl(idl_files, include_dirs, output_dir, python_output_dir, python_module_name);
    for (const std::string& written : result.written)
    {
        std::printf("idl_msgs_gen: generated '%s'\n", written.c_str());
    }
    if (!result.ok())
    {
        std::fprintf(stderr, "idl_msgs_gen: error: %s\n", result.error.c_str());
        return 1;
    }
    std::printf("idl_msgs_gen: %zu file(s) written for %zu type(s)\n", result.written.size(),
                result.type_names.size());
    return 0;
}
