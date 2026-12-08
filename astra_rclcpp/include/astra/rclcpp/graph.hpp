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
 * @date    2026-12-05
 *****************************************************************************/
#ifndef ASTRA_RCLCPP_GRAPH_HPP_
#define ASTRA_RCLCPP_GRAPH_HPP_

/// The discovery channel: how a consumer (astra_tools) reaches the self-description
/// every node broadcasts (`docs/design/astra_rclcpp.md` §3.10).
///
/// Division of labour, and the reason this channel is not a graph query:
///  - **which topics exist, their types and how many endpoints they have** comes from
///    the rmw layer's DDS builtin view (DCPSPublication / DCPSSubscription /
///    DCPSTopic) — that is what `astra topic list` reads;
///  - **the node behind an endpoint** is missing from that view: a DDS builtin sample
///    carries no node name, no pid and no host. This channel adds exactly that,
///    together with the endpoint list of the node it belongs to.
///
/// This is the ROS 2 split as well: `ros2 topic list` asks the rmw graph, while node
/// names travel on `ros_discovery_info`.
///
/// A consumer subscribes like it does for any other type:
///
/// ```cpp
/// auto subscription = node->create_subscription<astra::graph::msg::NodeState>(
///     astra::rclcpp::kDiscoveryInfoTopic, astra::QoS(100),
///     [](const astra::graph::msg::NodeState& state) { ... });
/// ```
///
/// Protocol (`docs/design/astra_rclcpp.md` §3.10): one sample per node per second, one
/// extra sample as soon as that node's endpoint set grows, and one final
/// `is_alive=false` when the node goes away. A node that sets
/// `ASTRA_GRAPH_DISCOVERY=0` publishes none of this and creates no entity on the topic.

#include <string>

// The generated structs of idl/graph.idl (astra.graph.msg): the C++ types of the
// channel. Two headers, one per struct, so a consumer of NodeState does not have to
// know where the generator put Endpoint.
#include "astra/graph/msg/node_state.hpp"

namespace astra
{
    namespace rclcpp
    {

        /// The topic every node of this process broadcasts its identity on.
        ///
        /// QoS: keep_last(100), reliable, volatile. Use this constant instead of spelling
        /// the string out, so a consumer cannot drift from the producer.
        constexpr const char* kDiscoveryInfoTopic = "/astra/discovery_info";

        /// The same name as a `std::string`, for APIs that take one.
        std::string GraphTopicName();

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_GRAPH_HPP_
