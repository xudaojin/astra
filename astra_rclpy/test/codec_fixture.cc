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
 * @date    2026-12-08
 *****************************************************************************/
/// The reference codec of the astra_rclpy cross language tests (docs/design/astra_rclpy.md §8).
///
/// It is the C++ half of the anti drift case, in both directions:
///
///   --mode emit --out <dir>      serialize the reference value with
///                                astra::typesupport::TypeSupport<T>::Serialize into
///                                <dir>/payload.bin, and write the values the C++ side
///                                holds into <dir>/cxx.json. The Python codec has to
///                                decode that payload into the same fields.
///   --mode decode --in <bin>     deserialize the bytes the Python codec wrote and write
///      --out <dir>               the values back out into <dir>/cxx.json. The Python
///                                side compares them with what it encoded.
///
/// Both files are read and written by test_cross_language.py; nothing here knows about
/// astra_rcl or the middleware, so a failure of the case can only be a codec difference
/// between the two implementations.
///
/// The value deliberately carries every construct the codec covers: scalars of each
/// width, a string, an enumeration, a nested struct, a fixed size array, a sequence of
/// scalars, a sequence of structs, an @optional member that is present, one that is
/// present as a container and one that is absent.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "astra/rcutils/error_handling.hpp"
#include "astra/typesupport/idl_type_support.hpp"
#include "astra_rclpy_test_Device.hpp"
#include "astra_rclpy_test_Sample.hpp"

namespace
{

    using astra::rclpy::test::Device;
    using astra::rclpy::test::Sample;

    constexpr const char* kTypeName = "astra::rclpy::test::Sample";

    /// The one value both implementations must agree on.
    Sample BuildSample()
    {
        Sample sample;
        sample.text = "frame-7";
        sample.count = 42;
        sample.ratio = 0.5;
        sample.flag = true;
        sample.tag = 200;
        sample.big = 1234567890123LL;
        sample.values = {1.5F, -2.25F, 3.75F};
        Device sda;
        sda.model = "sda";
        sda.cores = 8;
        sda.usage = 0.75F;
        Device nvme;
        nvme.model = "nvme0n1";
        nvme.cores = 4;
        nvme.usage = 0.5F;
        sample.devices = {sda, nvme};
        sample.primary = Device{"cpu", 16, 0.125F};
        sample.color = astra::rclpy::test::Color::GREEN;
        sample.grid = {0.5F, 1.25F};
        sample.note = std::string("unit-test");
        sample.codes = std::vector<std::int32_t>{7, 8, 9};
        // sample.missing stays empty: the absent @optional member of the fixture.
        return sample;
    }

    /// The calling thread's error state message, for a readable failure line.
    const char* LastError()
    {
        const astra_rcutils_error_state_t* state = astra_rcutils_get_error_state();
        return state->message == nullptr ? "" : state->message;
    }

    void AppendString(std::ostringstream& out, const std::string& text)
    {
        out << '"';
        for (const char character : text)
        {
            if (character == '"' || character == '\\')
            {
                out << '\\';
            }
            out << character;
        }
        out << '"';
    }

    /// A double every JSON reader can read back exactly: 17 significant digits.
    void AppendDouble(std::ostringstream& out, double value)
    {
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.17g", value);
        out << buffer;
    }

    void AppendDevice(std::ostringstream& out, const Device& device)
    {
        out << "{\"model\":";
        AppendString(out, device.model);
        out << ",\"cores\":" << device.cores << ",\"usage\":";
        AppendDouble(out, static_cast<double>(device.usage));
        out << '}';
    }

    /// cxx.json: the type name plus the values the C++ codec produced or read.
    std::string JsonOf(const Sample& sample)
    {
        std::ostringstream out;
        out << "{\"type_name\":\"" << kTypeName << "\",\"message\":{";
        out << "\"text\":";
        AppendString(out, sample.text);
        out << ",\"count\":" << sample.count << ",\"ratio\":";
        AppendDouble(out, sample.ratio);
        out << ",\"flag\":" << (sample.flag ? "true" : "false");
        out << ",\"tag\":" << static_cast<unsigned>(sample.tag);
        out << ",\"big\":" << sample.big;
        out << ",\"values\":[";
        for (std::size_t index = 0; index < sample.values.size(); ++index)
        {
            if (index != 0)
            {
                out << ',';
            }
            AppendDouble(out, static_cast<double>(sample.values[index]));
        }
        out << "],\"devices\":[";
        for (std::size_t index = 0; index < sample.devices.size(); ++index)
        {
            if (index != 0)
            {
                out << ',';
            }
            AppendDevice(out, sample.devices[index]);
        }
        out << "],\"primary\":";
        AppendDevice(out, sample.primary);
        out << ",\"color\":" << static_cast<std::int32_t>(sample.color);
        out << ",\"grid\":[";
        for (std::size_t index = 0; index < sample.grid.size(); ++index)
        {
            if (index != 0)
            {
                out << ',';
            }
            AppendDouble(out, static_cast<double>(sample.grid[index]));
        }
        out << "],\"note\":";
        if (sample.note.has_value())
        {
            AppendString(out, *sample.note);
        }
        else
        {
            out << "null";
        }
        out << ",\"codes\":";
        if (sample.codes.has_value())
        {
            out << '[';
            for (std::size_t index = 0; index < sample.codes->size(); ++index)
            {
                if (index != 0)
                {
                    out << ',';
                }
                out << (*sample.codes)[index];
            }
            out << ']';
        }
        else
        {
            out << "null";
        }
        out << ",\"missing\":";
        if (sample.missing.has_value())
        {
            out << *sample.missing;
        }
        else
        {
            out << "null";
        }
        out << "}}\n";
        return out.str();
    }

    bool WriteText(const std::string& path, const std::string& text)
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file)
        {
            std::fprintf(stderr, "codec_fixture: cannot write '%s'\n", path.c_str());
            return false;
        }
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        return file.good();
    }

    bool WriteBinary(const std::string& path, const std::vector<std::uint8_t>& bytes)
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file)
        {
            std::fprintf(stderr, "codec_fixture: cannot write '%s'\n", path.c_str());
            return false;
        }
        if (!bytes.empty())
        {
            file.write(reinterpret_cast<const char*>(bytes.data()),
                       static_cast<std::streamsize>(bytes.size()));
        }
        return file.good();
    }

    bool ReadBinary(const std::string& path, std::vector<std::uint8_t>* bytes)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            std::fprintf(stderr, "codec_fixture: cannot read '%s'\n", path.c_str());
            return false;
        }
        bytes->assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        return true;
    }

    std::string Join(const std::string& directory, const std::string& name)
    {
        if (directory.empty() || directory.back() == '/')
        {
            return directory + name;
        }
        return directory + "/" + name;
    }

    int usage()
    {
        std::fprintf(stderr,
                     "usage: astra_rclpy_codec_fixture --mode emit --out <dir>\n"
                     "       astra_rclpy_codec_fixture --mode decode --in <bytes> --out <dir>\n");
        return 2;
    }

} // namespace

int main(int argc, char** argv)
{
    std::string mode;
    std::string output_dir;
    std::string input_path;
    for (int index = 1; index < argc; ++index)
    {
        const std::string argument = argv[index];
        if ((argument == "--mode" || argument == "--out" || argument == "--in") && index + 1 < argc)
        {
            const std::string value = argv[++index];
            if (argument == "--mode")
            {
                mode = value;
            }
            else if (argument == "--out")
            {
                output_dir = value;
            }
            else
            {
                input_path = value;
            }
            continue;
        }
        std::fprintf(stderr, "codec_fixture: unexpected argument '%s'\n", argument.c_str());
        return usage();
    }
    if (mode != "emit" && mode != "decode")
    {
        return usage();
    }
    if (output_dir.empty() || (mode == "decode" && input_path.empty()))
    {
        return usage();
    }

    const astra::typesupport::TypeSupport<Sample> support;
    if (std::strcmp(support.TypeName(), kTypeName) != 0)
    {
        std::fprintf(stderr, "codec_fixture: the generated type is named '%s', expected '%s'\n",
                     support.TypeName(), kTypeName);
        return 1;
    }

    if (mode == "emit")
    {
        const Sample sample = BuildSample();
        std::vector<std::uint8_t> payload;
        if (!support.Serialize(sample, &payload))
        {
            std::fprintf(stderr, "codec_fixture: serialize failed: %s\n", LastError());
            return 1;
        }
        if (!WriteBinary(Join(output_dir, "payload.bin"), payload) ||
            !WriteText(Join(output_dir, "cxx.json"), JsonOf(sample)))
        {
            return 1;
        }
        std::printf("codec_fixture: emitted %zu bytes of '%s'\n", payload.size(), kTypeName);
        return 0;
    }

    std::vector<std::uint8_t> payload;
    if (!ReadBinary(input_path, &payload))
    {
        return 1;
    }
    Sample sample;
    if (!support.Deserialize(payload.empty() ? nullptr : payload.data(), payload.size(), &sample))
    {
        std::fprintf(stderr, "codec_fixture: deserialize of %zu bytes failed: %s\n", payload.size(),
                     LastError());
        return 1;
    }
    if (!WriteText(Join(output_dir, "cxx.json"), JsonOf(sample)))
    {
        return 1;
    }
    std::printf("codec_fixture: decoded %zu bytes into '%s'\n", payload.size(), kTypeName);
    return 0;
}
