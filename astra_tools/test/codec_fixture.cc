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
 * @date    2026-12-07
 *****************************************************************************/
/// The reference sample of the astra_tools codec tests (docs/design/astra_tools.md section 6).
///
/// It is the C++ half of the anti drift case: one value of an IDL generated type
/// is serialized with astra::typesupport::TypeSupport<T>::Serialize, deserialized
/// again with the same codec, and both files are written into a directory:
///
///   payload.bin    the XCDR1 bytes the Python decoder has to read
///   expected.json  the values the C++ decoder got back out of those bytes
///
/// The Python side (test_codec_consistency.py) decodes the very same file with the
/// type registry instead of the generated type and compares the values. Two real
/// implementations, one payload: a change of either side that the other does not
/// make shows up as a failing CTest instead of a silently wrong echo.
///
/// It deliberately carries every construct the codec covers: scalars of each
/// width, a string, an enum, a nested struct, a fixed size array, a sequence of
/// scalars, a sequence of structs, and an @optional member that is present in one
/// member and absent in the other.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "astra/typesupport/idl_type_support.hpp"
#include "astra_tools_test_Device.hpp"
#include "astra_tools_test_Sample.hpp"

namespace
{

    using astra::tools::test::Device;
    using astra::tools::test::Sample;

    constexpr const char* kTypeName = "astra::tools::test::Sample";

    /// The one value both sides must agree on.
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
        sample.color = astra::tools::test::Color::GREEN;
        sample.grid = {0.5F, 1.25F};
        sample.note = std::string("unit-test");
        sample.codes = std::vector<std::int32_t>{7, 8, 9};
        // sample.missing stays empty: the absent @optional member of the fixture.
        return sample;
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

    /// A double JavaScript can read back: 17 significant digits round trip exactly.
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

    /// expected.json: the type name plus the values the C++ decoder produced.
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

    bool WriteBytes(const std::string& path, const std::vector<std::uint8_t>& bytes)
    {
        std::ofstream file(path, std::ios::binary | std::ios::trunc);
        if (!file)
        {
            std::fprintf(stderr, "codec_fixture: cannot write '%s'\n", path.c_str());
            return false;
        }
        file.write(reinterpret_cast<const char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
        return file.good();
    }

} // namespace

int main(int argc, char** argv)
{
    std::string directory = ".";
    for (int index = 1; index + 1 < argc; ++index)
    {
        if (std::strcmp(argv[index], "--emit") == 0)
        {
            directory = argv[index + 1];
        }
    }

    const Sample sample = BuildSample();
    astra::typesupport::TypeSupport<Sample> type_support;
    std::vector<std::uint8_t> payload;
    if (!type_support.Serialize(sample, &payload))
    {
        std::fprintf(stderr, "codec_fixture: cannot serialize %s\n", kTypeName);
        return 1;
    }
    Sample decoded;
    if (!type_support.Deserialize(payload.data(), payload.size(), &decoded))
    {
        std::fprintf(stderr, "codec_fixture: cannot deserialize %s\n", kTypeName);
        return 1;
    }
    if (!WriteBytes(directory + "/payload.bin", payload) ||
        !WriteText(directory + "/expected.json", JsonOf(decoded)))
    {
        return 1;
    }
    std::printf("emitted %zu bytes of %s into %s\n", payload.size(), kTypeName, directory.c_str());
    return 0;
}
