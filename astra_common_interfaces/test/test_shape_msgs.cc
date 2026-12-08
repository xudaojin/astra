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

#include <array>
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

#include "geometry_msgs/msg/point.hpp"
#include "shape_msgs/msg/mesh.hpp"
#include "shape_msgs/msg/mesh_triangle.hpp"
#include "shape_msgs/msg/plane.hpp"
#include "shape_msgs/msg/solid_primitive.hpp"

// The nested types of Mesh are the imported geometry_msgs::msg::Point and the own
// shape_msgs::msg::MeshTriangle; the fixed size arrays stay std::array.
static_assert(std::is_same<decltype(shape_msgs::msg::Mesh::triangles),
                           std::vector<shape_msgs::msg::MeshTriangle>>::value,
              "Mesh::triangles must be a sequence of shape_msgs::msg::MeshTriangle");
static_assert(std::is_same<decltype(shape_msgs::msg::Mesh::vertices),
                           std::vector<geometry_msgs::msg::Point>>::value,
              "Mesh::vertices must be a sequence of the imported geometry_msgs::msg::Point");
static_assert(std::is_same<decltype(shape_msgs::msg::MeshTriangle::vertex_indices),
                           std::array<std::uint32_t, 3>>::value,
              "the fixed size array of ROS 2 uint32__3 must stay std::array<uint32_t, 3>");
static_assert(std::is_same<decltype(shape_msgs::msg::Plane::coef), std::array<double, 4>>::value,
              "the fixed size array of ROS 2 double__4 must stay std::array<double, 4>");
static_assert(std::is_same<decltype(shape_msgs::msg::SolidPrimitive::dimensions), std::vector<double>>::value,
              "the bounded sequence sequence<double, 3> stays a sequence");

// The four messages of shape_msgs.
static const char* const kMessageTypes[] = {"shape_msgs::msg::Mesh", "shape_msgs::msg::MeshTriangle",
                                            "shape_msgs::msg::Plane", "shape_msgs::msg::SolidPrimitive"};

TEST(ShapeMsgsMesh, RoundTripsTheSequenceOfTrianglesAndVertices)
{
    shape_msgs::msg::Mesh written;
    written.triangles.resize(2);
    written.triangles[0].vertex_indices = {{0U, 1U, 2U}};
    written.triangles[1].vertex_indices = {{2U, 1U, 3U}};
    written.vertices.resize(4);
    written.vertices[0].x = 0.0;
    written.vertices[1].x = 1.0;
    written.vertices[2].y = 1.0;
    written.vertices[3].z = -2.5;

    const std::vector<std::uint8_t> bytes = serialize(written, shape_msgs::msg::Mesh_descriptor);
    ASSERT_FALSE(bytes.empty());

    shape_msgs::msg::Mesh read;
    ASSERT_TRUE(deserialize(bytes, shape_msgs::msg::Mesh_descriptor, &read));
    ASSERT_EQ(read.triangles.size(), written.triangles.size());
    for (std::size_t index = 0; index < read.triangles.size(); ++index)
    {
        EXPECT_EQ(read.triangles[index].vertex_indices, written.triangles[index].vertex_indices)
            << "triangles[" << index << "]";
    }
    ASSERT_EQ(read.vertices.size(), written.vertices.size());
    for (std::size_t index = 0; index < read.vertices.size(); ++index)
    {
        EXPECT_EQ(read.vertices[index].x, written.vertices[index].x) << "vertices[" << index << "]";
        EXPECT_EQ(read.vertices[index].y, written.vertices[index].y) << "vertices[" << index << "]";
        EXPECT_EQ(read.vertices[index].z, written.vertices[index].z) << "vertices[" << index << "]";
    }
}

TEST(ShapeMsgsPlane, RoundTripsTheFixedSizeArray)
{
    shape_msgs::msg::Plane written;
    written.coef = {{0.0, 0.0, 1.0, -2.5}};

    const std::vector<std::uint8_t> bytes = serialize(written, shape_msgs::msg::Plane_descriptor);
    shape_msgs::msg::Plane read;
    ASSERT_TRUE(deserialize(bytes, shape_msgs::msg::Plane_descriptor, &read));
    EXPECT_EQ(read.coef, written.coef);
}

TEST(ShapeMsgsSolidPrimitive, RoundTripsTheBoundedSequenceAndThePolygon)
{
    shape_msgs::msg::SolidPrimitive written;
    written.type = 1;
    written.dimensions = {1.0, 2.0, 3.0};
    written.polygon.points.resize(2);
    written.polygon.points[0].x = 0.5;
    written.polygon.points[1].y = -0.5;

    const std::vector<std::uint8_t> bytes = serialize(written, shape_msgs::msg::SolidPrimitive_descriptor);
    shape_msgs::msg::SolidPrimitive read;
    ASSERT_TRUE(deserialize(bytes, shape_msgs::msg::SolidPrimitive_descriptor, &read));
    EXPECT_EQ(read.type, written.type);
    EXPECT_EQ(read.dimensions, written.dimensions);
    ASSERT_EQ(read.polygon.points.size(), written.polygon.points.size());
    EXPECT_EQ(read.polygon.points[0].x, written.polygon.points[0].x);
    EXPECT_EQ(read.polygon.points[1].y, written.polygon.points[1].y);
}

TEST(ShapeMsgsMesh, TheDdsDescriptorNamesTheRos2Type)
{
    TypeSupport<shape_msgs::msg::Mesh> mesh(shape_msgs::msg::Mesh_descriptor);
    ASSERT_NE(mesh.DdsDescriptor(), nullptr);
    EXPECT_EQ(mesh.DdsDescriptor(), &shape_msgs::msg::shape_msgs_msg_Mesh_desc);
    EXPECT_STREQ(mesh.DdsDescriptor()->m_typename, "shape_msgs::msg::Mesh");
    EXPECT_STREQ(mesh.TypeName(), "shape_msgs::msg::Mesh");
}

TEST(ShapeMsgsPackage, TheRegistryListsExactlyTheFourTypesOfThisPackage)
{
    const std::string registry = read_text_file(ASTRA_SHAPE_MSGS_REGISTRY);
    ASSERT_FALSE(registry.empty()) << "cannot read " << ASTRA_SHAPE_MSGS_REGISTRY;
    EXPECT_EQ(count_of(registry, "\"shape_msgs::msg::"), sizeof(kMessageTypes) / sizeof(kMessageTypes[0]));
    for (const char* type : kMessageTypes)
    {
        EXPECT_NE(registry.find(std::string("\"") + type + "\""), std::string::npos)
            << "the registry does not describe " << type;
    }
    EXPECT_EQ(count_of(registry, "\"std_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"geometry_msgs::msg::"), 0U);
    EXPECT_EQ(count_of(registry, "\"builtin_interfaces::msg::"), 0U);
}
