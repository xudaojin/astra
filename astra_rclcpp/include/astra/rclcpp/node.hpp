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
#ifndef ASTRA_RCLCPP_NODE_HPP_
#define ASTRA_RCLCPP_NODE_HPP_

/// Node: the handle a user program creates its entities from
/// (`docs/design/astra_rclcpp.md` §3.2).

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "astra/clock/clock.hpp"
#include "astra/logging/logger.hpp"
#include "astra/rclcpp/callback_group.hpp"
#include "astra/rclcpp/context.hpp"
#include "astra/rclcpp/detail/node_impl.hpp"
#include "astra/rclcpp/publisher.hpp"
#include "astra/rclcpp/qos.hpp"
#include "astra/rclcpp/serialized_subscription.hpp"
#include "astra/rclcpp/subscription.hpp"
#include "astra/rclcpp/timer.hpp"
#include "astra/rclcpp/type_support.hpp"

namespace astra
{
    namespace rclcpp
    {

        /// A named grouping of publishers, subscriptions and timers in one context.
        ///
        /// Creation has two shapes, both of which throw RCLError when the context is
        /// gone, the name is empty or the namespace is malformed: the factory
        /// Node::make_shared(), and derivation from this class
        ///
        /// ```cpp
        /// class VehicleNode : public astra::Node
        /// {
        /// public:
        ///     VehicleNode() : Node("vehicle")
        ///     {
        ///         timer_ = create_wall_timer(std::chrono::seconds(1), [this] { Tick(); });
        ///     }
        ///
        ///     void Tick() { ALOGI << "tick"; }
        /// private:
        ///     astra::Timer::SharedPtr timer_;
        /// };
        ///
        /// auto node = std::make_shared<VehicleNode>();
        /// Node::SharedPtr base = node;   // the type astra::spin() takes
        /// astra::spin(base);
        /// ```
        ///
        /// Without an explicit context the process-wide default one from init() is used,
        /// and a program that never called init() gets ASTRA_RCL_RET_NOT_INITIALIZED.
        /// A node is held by a std::shared_ptr (astra::spin() and Executor::add_node()
        /// take one); the destructor is virtual, so a derived node is destroyed correctly
        /// whatever the pointer type it is released through.
        ///
        /// Lifetime (§3.6): the Node object is a handle. Every publisher, subscription
        /// and timer shares the node state, so dropping the Node
        /// (`node.reset()`) leaves them fully usable; the astra_rcl node is finished
        /// when the last of them dies, or earlier when Context::shutdown()/shutdown()
        /// forces it, after which every entity throws ASTRA_RCL_RET_NOT_INITIALIZED.
        ///
        /// Thread safety: create_*() may be called concurrently with callbacks running,
        /// but not concurrently with the destruction of the last reference to the node.
        ///
        /// Discovery (§3.10): the constructor also starts the node's heartbeat on
        /// /astra/discovery_info (name, namespace, host, pid, backend, domain and this
        /// node's endpoints). It never fails the node: ASTRA_GRAPH_DISCOVERY=0 switches it
        /// off, and a channel that cannot be created is only logged.
        class Node : public std::enable_shared_from_this<Node>
        {
        public:
            using SharedPtr = std::shared_ptr<Node>;

            /// Create a node; @p context null means the default context of init().
            ///
            /// Public so a node can be derived from (the ROS 2 idiom); the factories
            /// Node::make_shared() and std::make_shared<Derived>() both end up here.
            explicit Node(const std::string& name, const std::string& namespace_ = "/",
                          Context::SharedPtr context = nullptr);

            /// The factory of a plain (non-derived) node; same contract as the
            /// constructor above.
            static SharedPtr make_shared(const std::string& name, const std::string& namespace_ = "/",
                                         Context::SharedPtr context = nullptr);

            virtual ~Node();

            Node(const Node&) = delete;
            Node& operator=(const Node&) = delete;

            const std::string& name() const noexcept { return impl_->name(); }
            const std::string& namespace_() const noexcept { return impl_->namespace_(); }
            Context::SharedPtr context() const noexcept { return impl_->context(); }

            /// The logger of this node (`docs/design/astra_rclcpp.md` §3.7).
            ///
            /// Naming rule: the logger name is exactly the node name, so
            /// `get_logger().name() == name()` holds and two nodes created with the same
            /// name share one logger instance (the astra_logging registry is keyed by name
            /// and never destroys an entry). Level: the process default (Kind::Trace, the
            /// zero value) until someone sets one — a program that wants a quieter default
            /// calls astra::logging::set_default_level(astra::logging::Kind::Info), or
            /// get_logger().set_level(...) for this node alone.
            ///
            /// This is a programmatic handle (filtering, per-node levels, the name for API
            /// calls), not the log entry: logging goes through ALOGT..ALOGF, which write to
            /// the default logger, and the rendered line names the process rather than the
            /// logger (`docs/design/astra_logging.md` §4.3).
            ///
            /// The reference is stable for the lifetime of the process and safe to use from
            /// any thread (astra_logging guarantees both).
            astra::logging::Logger& get_logger() const noexcept { return *logger_; }

            /// False once the node was finished (by shutdown() or by its context).
            bool is_valid() const;

            /// Finish the node now: its entities become unusable and its context loses
            /// one live node. Idempotent; called by Context::shutdown().
            void shutdown();

            /// The group entities use when they are created without one.
            CallbackGroup::SharedPtr default_callback_group() const noexcept { return impl_->default_callback_group(); }

            /// The shared state. Internal to astra::rclcpp.
            const std::shared_ptr<detail::NodeImpl>& impl() const noexcept { return impl_; }

            /// Create a publisher on @p topic.
            ///
            /// Throws RCLError when the topic is empty or malformed, the QoS is unusable,
            /// the node is finished, or the message type has no TypeSupportHandle (§3.9).
            template <typename T>
            typename Publisher<T>::SharedPtr create_publisher(const std::string& topic, const QoS& qos,
                                                              const PublisherOptions& options = PublisherOptions())
            {
                const typesupport::TypeSupportPtr type_support = resolve_type_support<T>(options.type_support);
                auto publisher = std::make_shared<Publisher<T>>(impl_, topic, qos, options, type_support);
                impl_->add_publisher(publisher);
                impl_->notify_endpoints_changed();
                return publisher;
            }

            /// Create a publisher with the default QoS at history depth @p depth.
            ///
            /// This is the ROS 2 spelling `create_publisher<T>(topic, 10)`: the integer
            /// cannot reach the QoS overload above, because QoS(std::size_t) is explicit,
            /// so the two overloads never compete for one call.
            template <typename T>
            typename Publisher<T>::SharedPtr create_publisher(const std::string& topic, std::size_t depth,
                                                              const PublisherOptions& options = PublisherOptions())
            {
                return create_publisher<T>(topic, QoS(depth), options);
            }

            /// Create a subscription whose callback takes a shared_ptr to the message.
            ///
            /// This is the callback shape the in-process path is built around: the pointer
            /// the callback receives is the publisher's object when no serialization
            /// happened (§3.3).
            template <typename T>
            typename Subscription<T>::SharedPtr
            create_subscription(const std::string& topic, const QoS& qos,
                                std::function<void(std::shared_ptr<const T>)> callback,
                                const SubscriptionOptions& options = SubscriptionOptions())
            {
                const typesupport::TypeSupportPtr type_support = resolve_type_support<T>(options.type_support);
                auto subscription = std::make_shared<Subscription<T>>(impl_, topic, qos, options, type_support,
                                                                      std::move(callback), nullptr);
                impl_->add_subscription(subscription);
                impl_->notify_endpoints_changed();
                return subscription;
            }

            /// Create a subscription at history depth @p depth; @p callback takes a
            /// shared_ptr, as above.
            ///
            /// The ROS 2 spelling `create_subscription<T>(topic, 10, callback)`; the
            /// integer cannot reach the QoS overload, because QoS(std::size_t) is explicit.
            template <typename T>
            typename Subscription<T>::SharedPtr
            create_subscription(const std::string& topic, std::size_t depth,
                                std::function<void(std::shared_ptr<const T>)> callback,
                                const SubscriptionOptions& options = SubscriptionOptions())
            {
                return create_subscription<T>(topic, QoS(depth), std::move(callback), options);
            }

            /// Create a subscription whose callback takes the message by const reference.
            template <typename T>
            typename Subscription<T>::SharedPtr
            create_subscription(const std::string& topic, const QoS& qos, std::function<void(const T&)> callback,
                                const SubscriptionOptions& options = SubscriptionOptions())
            {
                const typesupport::TypeSupportPtr type_support = resolve_type_support<T>(options.type_support);
                auto subscription = std::make_shared<Subscription<T>>(impl_, topic, qos, options, type_support, nullptr,
                                                                      std::move(callback));
                impl_->add_subscription(subscription);
                impl_->notify_endpoints_changed();
                return subscription;
            }

            /// Create a subscription at history depth @p depth; @p callback takes the
            /// message by const reference, as above.
            template <typename T>
            typename Subscription<T>::SharedPtr
            create_subscription(const std::string& topic, std::size_t depth, std::function<void(const T&)> callback,
                                const SubscriptionOptions& options = SubscriptionOptions())
            {
                return create_subscription<T>(topic, QoS(depth), std::move(callback), options);
            }

            /// Create a reader that hands out the envelope and the payload bytes of a
            /// sample instead of a decoded message (§3.11).
            ///
            /// The counterpart of create_subscription<T>() for a tool that describes a topic
            /// it has no compiled message type for: the reader matches writers by
            /// @p type_name/@p schema_hash (the business identity the discovery graph reports)
            /// and returns what the transport delivered.
            ///
            /// @param capacity samples buffered per writer; 0 derives it from @p qos like the
            ///        typed reader does.
            ///
            /// Throws RCLError: ASTRA_RCL_RET_INVALID_ARGUMENT (empty type name, malformed
            /// schema hash, or a topic/QoS astra_rcl rejects), ASTRA_RCL_RET_NOT_INITIALIZED
            /// (the node is finished), ASTRA_RCL_RET_ERROR (the backend refused the reader).
            SerializedSubscription::SharedPtr create_serialized_subscription(const std::string& topic,
                                                                             const std::string& type_name,
                                                                             const std::string& schema_hash,
                                                                             const QoS& qos,
                                                                             std::size_t capacity = 0);

            /// Create a periodic timer.
            ///
            /// @param clock the time source; null means the steady clock. A simulation
            ///        clock makes the period advance only when the simulation does.
            Timer::SharedPtr create_timer(std::chrono::nanoseconds period, Timer::Callback callback,
                                          std::shared_ptr<clock::Clock> clock = nullptr,
                                          CallbackGroup::SharedPtr group = nullptr);

            /// Create a periodic timer on the steady clock.
            Timer::SharedPtr create_wall_timer(std::chrono::nanoseconds period, Timer::Callback callback,
                                               CallbackGroup::SharedPtr group = nullptr);

        private:
            /// Create the discovery heartbeat, its timer and its first sample (§3.10).
            void StartGraphHeartbeat();

            std::shared_ptr<detail::NodeImpl> impl_;
            /// Owned by the astra_logging registry, never by the node (§3.7).
            astra::logging::Logger* logger_ = nullptr;
            /// The discovery heartbeat; empty when discovery is off (§3.10). Declared last so it
            /// is destroyed first: the tree below it (publisher -> NodeImpl) is still complete.
            std::shared_ptr<detail::GraphHeartbeat> graph_heartbeat_;
        };

    } // namespace rclcpp
} // namespace astra

#endif // ASTRA_RCLCPP_NODE_HPP_
