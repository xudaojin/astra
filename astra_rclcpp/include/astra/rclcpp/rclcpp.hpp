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
#ifndef ASTRA_RCLCPP_RCLCPP_HPP_
#define ASTRA_RCLCPP_RCLCPP_HPP_

/// The umbrella header of the C++ client layer
/// (`docs/design/astra_rclcpp.md` §3.1).
///
/// It provides the astra::rclcpp implementation and the thin astra facade the
/// README uses:
///
/// ```cpp
/// #include <astra/rclcpp/rclcpp.hpp>
/// #include "astra/msg/vehicle_state.hpp"   // astra_generate_idl_types(idl/vehicle_state.idl)
///
/// int main(int argc, char** argv) {
///   astra::init(argc, argv);
///   auto node = astra::Node::make_shared("vehicle_node");
///   auto publisher = node->create_publisher<astra::msg::VehicleState>(
///       "/vehicle/state", astra::QoS(10));
///   astra::msg::VehicleState message;
///   message.speed = 30.0;
///   publisher->publish(message);
///   astra::shutdown();
///   return 0;
/// }
/// ```

// ALOG* is the only logging interface of the tree (docs/design/astra_rclcpp.md §3.7):
// the streaming macros are pulled in here so a translation unit that includes this
// umbrella header can log through a node logger without a second include.
#include "astra/logging/alog.hpp"

#include "astra/rclcpp/callback_group.hpp"
#include "astra/rclcpp/context.hpp"
#include "astra/rclcpp/exceptions.hpp"
#include "astra/rclcpp/executor.hpp"
#include "astra/rclcpp/graph.hpp"
#include "astra/rclcpp/intra_process_manager.hpp"
#include "astra/rclcpp/node.hpp"
#include "astra/rclcpp/publisher.hpp"
#include "astra/rclcpp/qos.hpp"
#include "astra/rclcpp/serialized_subscription.hpp"
#include "astra/rclcpp/subscription.hpp"
#include "astra/rclcpp/timer.hpp"
#include "astra/rclcpp/type_support.hpp"

namespace astra
{

    // A thin facade, not a second implementation: every name below is the
    // astra::rclcpp type or function, so the two spellings are interchangeable and
    // an overload added to astra::rclcpp is reachable as astra::<name> as well.
    using rclcpp::CallbackGroup;
    using rclcpp::Context;
    using rclcpp::ContextOptions;
    using rclcpp::ensure_rcl;
    using rclcpp::Executor;
    using rclcpp::GraphTopicName;
    using rclcpp::IntraProcessManager;
    using rclcpp::IntraProcessPolicy;
    using rclcpp::kDiscoveryInfoTopic;
    using rclcpp::MultiThreadedExecutor;
    using rclcpp::Node;
    using rclcpp::Publisher;
    using rclcpp::PublisherOptions;
    using rclcpp::QoS;
    using rclcpp::QosOfferedMatchesRequested;
    using rclcpp::RCLError;
    using rclcpp::resolve_type_support;
    using rclcpp::SingleThreadedExecutor;
    using rclcpp::spin;
    using rclcpp::spin_once;
    using rclcpp::Subscription;
    using rclcpp::SubscriptionOptions;
    using rclcpp::Timer;
    using rclcpp::type_support_of;

    using rclcpp::get_default_context;
    using rclcpp::init;
    using rclcpp::ok;
    using rclcpp::shutdown;

} // namespace astra

#endif // ASTRA_RCLCPP_RCLCPP_HPP_
