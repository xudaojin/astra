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

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

#include <dds/ddsc/dds_public_impl.h>

#include "astra/typesupport/idl_type_support.hpp"
namespace
{

    using astra::typesupport::TypeDescriptor;
    using astra::typesupport::TypeSupport;

    std::string read_text_file(const std::string& path)
    {
        std::ifstream stream(path);
        std::ostringstream text;
        text << stream.rdbuf();
        return text.str();
    }

    std::size_t count_of(const std::string& text, const std::string& needle)
    {
        std::size_t count = 0;
        for (std::size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size()))
        {
            ++count;
        }
        return count;
    }

    template <typename Message>
    std::vector<std::uint8_t> serialize(const Message& message, const TypeDescriptor& descriptor)
    {
        TypeSupport<Message> support(descriptor);
        std::vector<std::uint8_t> bytes;
        EXPECT_TRUE(support.Serialize(message, &bytes)) << "cannot serialize " << descriptor.full_name;
        return bytes;
    }

    template <typename Message>
    bool deserialize(const std::vector<std::uint8_t>& bytes, const TypeDescriptor& descriptor, Message* message)
    {
        TypeSupport<Message> support(descriptor);
        return support.Deserialize(bytes.data(), bytes.size(), message);
    }

} // namespace

#include "builtin_interfaces/msg/duration.hpp"
#include "geometry_msgs/msg/pose.hpp"
#include "sensor_msgs/msg/compressed_image.hpp"
#include "std_msgs/msg/header.hpp"
#include "visualization_msgs/msg/image_marker.hpp"
#include "visualization_msgs/msg/interactive_marker.hpp"
#include "visualization_msgs/msg/marker.hpp"
#include "visualization_msgs/msg/marker_array.hpp"
#include "visualization_msgs/msg/menu_entry.hpp"
#include "visualization_msgs/msg/mesh_file.hpp"
#include "visualization_msgs/msg/uv_coordinate.hpp"

// The nested types of Marker are the imported geometry_msgs/sensor_msgs/std_msgs ones and
// its own shape types, not copies.
static_assert(std::is_same<decltype(visualization_msgs::msg::Marker::header), std_msgs::msg::Header>::value,
              "Marker::header must be the imported std_msgs::msg::Header");
static_assert(std::is_same<decltype(visualization_msgs::msg::Marker::pose), geometry_msgs::msg::Pose>::value,
              "Marker::pose must be the imported geometry_msgs::msg::Pose");
static_assert(std::is_same<decltype(visualization_msgs::msg::Marker::lifetime),
                           builtin_interfaces::msg::Duration>::value,
              "Marker::lifetime must be the imported builtin_interfaces::msg::Duration");
static_assert(std::is_same<decltype(visualization_msgs::msg::Marker::texture),
                           sensor_msgs::msg::CompressedImage>::value,
              "Marker::texture must be the imported sensor_msgs::msg::CompressedImage");
static_assert(std::is_same<decltype(visualization_msgs::msg::Marker::uv_coordinates),
                           std::vector<visualization_msgs::msg::UVCoordinate>>::value,
              "Marker::uv_coordinates must be a sequence of visualization_msgs::msg::UVCoordinate");

// The twelve messages of visualization_msgs.
static const char* const kMessageTypes[] = {"visualization_msgs::msg::ImageMarker",
                                            "visualization_msgs::msg::InteractiveMarker",
                                            "visualization_msgs::msg::InteractiveMarkerControl",
                                            "visualization_msgs::msg::InteractiveMarkerFeedback",
                                            "visualization_msgs::msg::InteractiveMarkerInit",
                                            "visualization_msgs::msg::InteractiveMarkerPose",
                                            "visualization_msgs::msg::InteractiveMarkerUpdate",
                                            "visualization_msgs::msg::Marker",
                                            "visualization_msgs::msg::MarkerArray",
                                            "visualization_msgs::msg::MenuEntry",
                                            "visualization_msgs::msg::MeshFile",
                                            "visualization_msgs::msg::UVCoordinate"};

TEST(VisualizationMsgsMarker, RoundTripsThePoseTheDurationAndTheOwnNestedTypes)
{
    visualization_msgs::msg::Marker written;
    written.header.stamp.sec = 21;
    written.header.stamp.nanosec = 750U;
    written.header.frame_id = "map";
    written.ns = "robot";
    written.id = 3;
    written.type = 1;
    written.action = 0;
    written.pose.position.x = 1.5;
    written.pose.position.y = -2.5;
    written.pose.orientation.w = 1.0;
    written.scale.x = 2.0;
    written.scale.z = 0.5;
    written.color.r = 0.25F;
    written.color.a = 1.0F;
    written.lifetime.sec = 4;
    written.lifetime.nanosec = 125U;
    written.frame_locked = 1;
    written.points.resize(2);
    written.points[0].x = 0.5;
    written.points[1].z = 3.5;
    written.colors.resize(2);
    written.colors[0].g = 0.75F;
    written.colors[1].b = 0.5F;
    written.texture_resource = "embedded://texture";
    written.texture.format = "png";
    written.texture.data = {0x89U, 0x50U, 0x4eU, 0x47U};
    written.uv_coordinates.resize(2);
    written.uv_coordinates[0].u = 0.0F;
    written.uv_coordinates[0].v = 0.0F;
    written.uv_coordinates[1].u = 1.0F;
    written.uv_coordinates[1].v = 1.0F;
    written.text = "label";
    written.mesh_resource = "package://robot/mesh.dae";
    written.mesh_file.filename = "mesh.dae";
    written.mesh_file.data = {0x3cU, 0x3fU, 0x78U, 0x6dU, 0x6cU};
    written.mesh_use_embedded_materials = 1;

    const std::vector<std::uint8_t> bytes = serialize(written, visualization_msgs::msg::Marker_descriptor);
    ASSERT_FALSE(bytes.empty());

    visualization_msgs::msg::Marker read;
    ASSERT_TRUE(deserialize(bytes, visualization_msgs::msg::Marker_descriptor, &read));
    EXPECT_EQ(read.header.stamp.sec, written.header.stamp.sec);
    EXPECT_EQ(read.header.stamp.nanosec, written.header.stamp.nanosec);
    EXPECT_EQ(read.header.frame_id, written.header.frame_id);
    EXPECT_EQ(read.ns, written.ns);
    EXPECT_EQ(read.id, written.id);
    EXPECT_EQ(read.type, written.type);
    EXPECT_EQ(read.action, written.action);
    EXPECT_EQ(read.pose.position.x, written.pose.position.x);
    EXPECT_EQ(read.pose.position.y, written.pose.position.y);
    EXPECT_EQ(read.pose.orientation.w, written.pose.orientation.w);
    EXPECT_EQ(read.scale.x, written.scale.x);
    EXPECT_EQ(read.scale.z, written.scale.z);
    EXPECT_EQ(read.color.r, written.color.r);
    EXPECT_EQ(read.color.a, written.color.a);
    EXPECT_EQ(read.lifetime.sec, written.lifetime.sec);
    EXPECT_EQ(read.lifetime.nanosec, written.lifetime.nanosec);
    EXPECT_EQ(read.frame_locked, written.frame_locked);
    ASSERT_EQ(read.points.size(), written.points.size());
    EXPECT_EQ(read.points[0].x, written.points[0].x);
    EXPECT_EQ(read.points[1].z, written.points[1].z);
    ASSERT_EQ(read.colors.size(), written.colors.size());
    EXPECT_EQ(read.colors[0].g, written.colors[0].g);
    EXPECT_EQ(read.colors[1].b, written.colors[1].b);
    EXPECT_EQ(read.texture_resource, written.texture_resource);
    EXPECT_EQ(read.texture.format, written.texture.format);
    EXPECT_EQ(read.texture.data, written.texture.data);
    ASSERT_EQ(read.uv_coordinates.size(), written.uv_coordinates.size());
    EXPECT_EQ(read.uv_coordinates[1].u, written.uv_coordinates[1].u);
    EXPECT_EQ(read.uv_coordinates[1].v, written.uv_coordinates[1].v);
    EXPECT_EQ(read.text, written.text);
    EXPECT_EQ(read.mesh_resource, written.mesh_resource);
    EXPECT_EQ(read.mesh_file.filename, written.mesh_file.filename);
    EXPECT_EQ(read.mesh_file.data, written.mesh_file.data);
    EXPECT_EQ(read.mesh_use_embedded_materials, written.mesh_use_embedded_materials);
}

TEST(VisualizationMsgsMarkerArray, RoundTripsASequenceOfMarkers)
{
    visualization_msgs::msg::MarkerArray written;
    written.markers.resize(2);
    written.markers[0].ns = "first";
    written.markers[1].ns = "second";
    written.markers[1].id = 7;

    const std::vector<std::uint8_t> bytes = serialize(written, visualization_msgs::msg::MarkerArray_descriptor);
    visualization_msgs::msg::MarkerArray read;
    ASSERT_TRUE(deserialize(bytes, visualization_msgs::msg::MarkerArray_descriptor, &read));
    ASSERT_EQ(read.markers.size(), written.markers.size());
    EXPECT_EQ(read.markers[0].ns, written.markers[0].ns);
    EXPECT_EQ(read.markers[1].ns, written.markers[1].ns);
    EXPECT_EQ(read.markers[1].id, written.markers[1].id);
}

TEST(VisualizationMsgsMarker, TheDdsDescriptorNamesTheRos2Type)
{
    TypeSupport<visualization_msgs::msg::Marker> marker(visualization_msgs::msg::Marker_descriptor);
    ASSERT_NE(marker.DdsDescriptor(), nullptr);
    EXPECT_EQ(marker.DdsDescriptor(), &visualization_msgs::msg::visualization_msgs_msg_Marker_desc);
    EXPECT_STREQ(marker.DdsDescriptor()->m_typename, "visualization_msgs::msg::Marker");
    EXPECT_STREQ(marker.TypeName(), "visualization_msgs::msg::Marker");
}

TEST(VisualizationMsgsPackage, TheRegistryListsExactlyTheTwelveTypesOfThisPackage)
{
    const std::string registry = read_text_file(ASTRA_VISUALIZATION_MSGS_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_VISUALIZATION_MSGS_REGISTRY;
    EXPECT_EQ(count_of(registry, "\"visualization_msgs::msg::"),
              sizeof(kMessageTypes) / sizeof(kMessageTypes[0]));
    for (const char* type : kMessageTypes)
    {
        EXPECT_NE(registry.find(std::string("\"") + type + "\""), std::string::npos)
            << "the registry does not describe " << type;
    }
    EXPECT_EQ(count_of(registry, "\"std_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"geometry_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"sensor_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"builtin_interfaces::msg::"), 0U);
}
