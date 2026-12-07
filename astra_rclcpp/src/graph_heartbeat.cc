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
#include "astra/rclcpp/detail/graph_heartbeat.hpp"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <string>
#include <utility>
#include <vector>

#include <unistd.h>

#include "astra/logging/alog.hpp"
#include "astra/rcutils/process.hpp"
#include "astra/rclcpp/exceptions.hpp"
#include "astra/rclcpp/graph.hpp"
#include "astra/rclcpp/subscription.hpp"
#include "astra/rclcpp/type_support.hpp"

namespace astra
{
    namespace rclcpp
    {
        namespace detail
        {
            namespace
            {

                /// How long the bye keeps its writer alive after the write. A reliable
                /// sample that is still queued when the writer dies is dropped, which made
                /// Graph.ShutdownPublishesTheByeExactlyOnce flaky under Fast DDS (docs/03 D20).
                constexpr std::chrono::milliseconds kByeSettle(50);

                /// The host name, read once per heartbeat: it is a syscall, and a consumer
                /// cannot act on a name that changes under a running node anyway.
                std::string ReadHostName()
                {
                    char name[256] = {};
                    if (::gethostname(name, sizeof(name) - 1) != 0)
                    {
                        return std::string();
                    }
                    name[sizeof(name) - 1] = '\0';
                    return std::string(name);
                }

                /// The wire identity of an entity's message type; empty when it has none.
                std::string EndpointTypeName(const typesupport::TypeSupportPtr& type_support)
                {
                    return type_support ? std::string(type_support->type_name()) : std::string();
                }

                /// Extend @p fingerprint by one endpoint. Order-sensitive on purpose: a
                /// different order means a different sample.
                void AppendFingerprint(std::string* fingerprint, bool is_publisher, const std::string& topic,
                                       const std::string& type_name)
                {
                    fingerprint->push_back(is_publisher ? 'P' : 'S');
                    fingerprint->append(topic);
                    fingerprint->push_back('\n');
                    fingerprint->append(type_name);
                    fingerprint->push_back('\n');
                }

            } // namespace

            bool GraphHeartbeat::DiscoveryEnabled()
            {
                const char* value = std::getenv("ASTRA_GRAPH_DISCOVERY");
                // Only the exact "0" switches the channel off: an unset or empty variable is
                // the default (on), and a typo must not silently change what the tools see.
                return value == nullptr || std::strcmp(value, "0") != 0;
            }

            GraphHeartbeat::SharedPtr GraphHeartbeat::Create(const std::shared_ptr<NodeImpl>& node)
            {
                // No override: the ADL hook astra_idl_type_support_ops() of the generated
                // header of idl/graph.idl is the source of truth (§3.9).
                const typesupport::TypeSupportPtr type_support =
                    resolve_type_support<astra::graph::msg::NodeState>(typesupport::TypeSupportPtr());

                // The profile of the channel (§3.10): the newest 100 samples survive a slow
                // reader, delivery is reliable, and nothing is kept for a late subscriber --
                // a heartbeat is only worth anything while it is current.
                QoS qos(100);
                qos.keep_last(100).reliable().durability_volatile();

                SharedPtr heartbeat(new GraphHeartbeat(node));
                // The constructor is the same one Node::create_publisher() uses; it is public
                // so a factory can build a typed publisher without a Node object.
                heartbeat->publisher_ = std::make_shared<Publisher<astra::graph::msg::NodeState>>(
                    node, kDiscoveryInfoTopic, qos, PublisherOptions(), type_support);
                node->add_publisher(heartbeat->publisher_);
                return heartbeat;
            }

            GraphHeartbeat::GraphHeartbeat(std::shared_ptr<NodeImpl> node) :
                node_(std::move(node)), host_(ReadHostName())
            {
            }

            GraphHeartbeat::~GraphHeartbeat() { Stop(); }

            void GraphHeartbeat::AttachTimer(const Timer::SharedPtr& timer)
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                if (!running_)
                {
                    // Stopped before the timer arrived: do not keep a timer that can only
                    // tick into a finished node.
                    if (timer)
                    {
                        timer->cancel();
                    }
                    return;
                }
                timer_ = timer;
            }

            void GraphHeartbeat::PublishPeriodic()
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                if (!running_)
                {
                    return;
                }
                astra::graph::msg::NodeState message;
                const std::string fingerprint = FillLocked(&message, true);
                if (PublishLocked(message))
                {
                    endpoints_fingerprint_ = fingerprint;
                }
            }

            void GraphHeartbeat::PublishIfEndpointsChanged()
            {
                const std::lock_guard<std::mutex> lock(mutex_);
                if (!running_)
                {
                    return;
                }
                astra::graph::msg::NodeState message;
                const std::string fingerprint = FillLocked(&message, true);
                if (fingerprint == endpoints_fingerprint_)
                {
                    return;
                }
                if (PublishLocked(message))
                {
                    endpoints_fingerprint_ = fingerprint;
                }
            }

            void GraphHeartbeat::Stop()
            {
                Timer::SharedPtr timer;
                // A reliable sample still queued in the writer when it is destroyed is lost;
                // give the transport a short, bounded window to push the bye out.
                Publisher<astra::graph::msg::NodeState>::SharedPtr bye_publisher;
                {
                    const std::lock_guard<std::mutex> lock(mutex_);
                    if (!running_)
                    {
                        return;
                    }
                    running_ = false;
                    // The bye leaves while the publisher and the node are still usable: this is
                    // the one sample nobody can produce on the node's behalf later.
                    astra::graph::msg::NodeState message;
                    FillLocked(&message, false);
                    PublishLocked(message);
                    // Keep the publisher alive past the lock: destroying a writer with the bye
                    // still queued drops the sample. Observed with Fast DDS before this settle
                    // (about one run in forty); the budget is bounded and only spent on shutdown.
                    bye_publisher = publisher_;
                    publisher_.reset();
                    timer = std::move(timer_);
                }
                // Outside mutex_: cancel() takes the timer's own lock, and the lock order stays
                // one-directional (heartbeat -> timer) for a tick that is about to start.
                if (timer)
                {
                    timer->cancel();
                }
                if (bye_publisher)
                {
                    std::this_thread::sleep_for(kByeSettle);
                    bye_publisher.reset();
                }
            }

            std::string GraphHeartbeat::FillLocked(astra::graph::msg::NodeState* message, bool is_alive)
            {
                const std::chrono::nanoseconds stamp = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::system_clock::now().time_since_epoch());
                message->name = node_->name();
                message->namespace_ = node_->namespace_();
                message->host = host_;
                message->pid = astra_rcutils_get_pid();
                message->stamp_ns = stamp.count();
                message->is_alive = is_alive;
                const Context::SharedPtr& context = node_->context();
                message->rmw_implementation = context->options().backend_name;
                message->domain = std::to_string(context->domain_id());

                std::string fingerprint;
                for (const std::shared_ptr<PublisherBase>& publisher : node_->publishers())
                {
                    const std::string& topic = publisher->topic_name();
                    // The channel never reports itself: its own publisher exists on every node,
                    // and listing it would make the registry a function of its own cadence.
                    if (topic == kDiscoveryInfoTopic)
                    {
                        continue;
                    }
                    const std::string type_name = EndpointTypeName(publisher->type_support());
                    astra::graph::msg::Endpoint endpoint;
                    endpoint.topic = topic;
                    endpoint.type_name = type_name;
                    endpoint.is_publisher = true;
                    message->endpoints.push_back(std::move(endpoint));
                    AppendFingerprint(&fingerprint, true, topic, type_name);
                }
                for (const std::shared_ptr<SubscriptionBase>& subscription : node_->subscriptions())
                {
                    const std::string& topic = subscription->topic_name();
                    if (topic == kDiscoveryInfoTopic)
                    {
                        continue;
                    }
                    const std::string type_name = EndpointTypeName(subscription->type_support());
                    astra::graph::msg::Endpoint endpoint;
                    endpoint.topic = topic;
                    endpoint.type_name = type_name;
                    endpoint.is_publisher = false;
                    message->endpoints.push_back(std::move(endpoint));
                    AppendFingerprint(&fingerprint, false, topic, type_name);
                }
                return fingerprint;
            }

            bool GraphHeartbeat::PublishLocked(const astra::graph::msg::NodeState& message)
            {
                if (!publisher_ || !publisher_->is_valid())
                {
                    return false;
                }
                try
                {
                    publisher_->publish(message);
                }
                catch (const RCLError& error)
                {
                    // The node was finished underneath us. Not an error for a heartbeat: it is
                    // best effort by contract, and the node is on its way out.
                    ALOGD << "astra_rclcpp: the discovery heartbeat of '" << node_->name()
                          << "' stopped: " << error.what();
                    return false;
                }
                return true;
            }

        } // namespace detail
    } // namespace rclcpp
} // namespace astra
