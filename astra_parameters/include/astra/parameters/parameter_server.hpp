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
#ifndef ASTRA_PARAMETERS_PARAMETER_SERVER_HPP_
#define ASTRA_PARAMETERS_PARAMETER_SERVER_HPP_

/// The parameter store of one node: declare / read / set / validate / notify
/// (`docs/design/astra_parameters.md` §3.4).
///
/// Composition, not inheritance: a ParameterServer is constructed *with* an
/// astra::rclcpp::Node and a node never knows about it. Nothing in astra_rcl or
/// astra_rclcpp refers to this module, so a node without a ParameterServer is a
/// complete node. A server created without a node still declares/reads/sets
/// parameters -- only the event publisher needs one.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "astra/parameters/parameter_descriptor.hpp"
#include "astra/parameters/parameter_errors.hpp"
#include "astra/parameters/parameter_value.hpp"
#include "astra/rclcpp/node.hpp"

namespace astra
{
    namespace parameters
    {

        /// The outcome of a set request.
        ///
        /// successful == false means **nothing** was applied; a non-empty reason names
        /// the first rule that rejected it (an undeclared name, a read-only parameter, a
        /// type mismatch, a range violation, or a callback's own reason).
        struct SetResult
        {
            bool successful;
            std::string reason;
        };

        /// One name/value pair of a batch request.
        struct ParameterUpdate
        {
            std::string name;
            ParameterValue value;
        };

        /// A validator called before a set is applied.
        ///
        /// The argument holds the proposed **new values of the updates that would
        /// change something**, in request order: an update to the value a parameter
        /// already has is not a change and is not passed. The signature carries no
        /// names (that is the contract of `docs/design/astra_parameters.md` §3.4), so a
        /// callback validates the values themselves.
        ///
        /// Returning successful == false rejects the whole batch; every parameter of it
        /// keeps its previous value. Throw to reject as well: the exception message
        /// becomes the reason and the batch is not applied.
        using OnSetCallback = std::function<SetResult(const std::vector<ParameterValue>&)>;

        /// The parameter store of one node.
        ///
        /// Thread safety (`docs/design/astra_parameters.md` §3.7):
        /// - get_parameter(), get_parameter_value(), describe_parameters() are const and
        ///   callable from any number of threads, including from inside an on-set
        ///   callback (they see the pre-batch values).
        /// - declare_parameter(), set_parameter(), set_parameters(),
        ///   undeclare_parameter(), load_from_file() and enable_parameter_events() are
        ///   serialized with each other by one mutex, so a batch is atomic and events
        ///   are published in apply order. They must not be re-entered from an on-set
        ///   callback (a non-recursive mutex; doing so deadlocks).
        class ParameterServer
        {
        public:
            using SharedPtr = std::shared_ptr<ParameterServer>;
            using CallbackHandle = std::uint64_t;
            using UpdateList = std::vector<ParameterUpdate>;

            /// Create a server.
            ///
            /// @param node the node parameter events are published through. Null is
            ///        allowed: declare/get/set/load work, enable_parameter_events()
            ///        throws ParameterError when it is called.
            explicit ParameterServer(rclcpp::Node::SharedPtr node = nullptr);
            ~ParameterServer();

            ParameterServer(const ParameterServer&) = delete;
            ParameterServer& operator=(const ParameterServer&) = delete;

            /// Declare @p name with @p default_value and return the stored value.
            ///
            /// The type of the parameter is the type of T; exactly bool, std::int64_t,
            /// double, std::string and the four std::vector forms are supported.
            ///
            /// Throws ParameterAlreadyDeclaredError when @p name is already declared (the
            /// message contains the name), ParameterTypeError when a descriptor's type
            /// differs from T, and ParameterError for an empty name, a range on a
            /// non-numeric type, bounds with min > max, or a default outside the declared
            /// range. A failed declaration changes nothing and publishes no event.
            template <typename T>
            T declare_parameter(const std::string& name, T default_value)
            {
                ParameterDescriptor descriptor;
                descriptor.name = name;
                descriptor.type = ParameterValueType<T>::type;
                return ParameterValueType<T>::To(
                    declare_parameter_value(name, ParameterValueType<T>::From(std::move(default_value)), descriptor));
            }

            /// Declare with a full descriptor. @p descriptor.name is replaced by @p name.
            template <typename T>
            T declare_parameter(const std::string& name, T default_value, const ParameterDescriptor& descriptor)
            {
                return ParameterValueType<T>::To(
                    declare_parameter_value(name, ParameterValueType<T>::From(std::move(default_value)), descriptor));
            }

            /// Declare through a type-erased value; the declared type is value.type().
            ///
            /// The generic form for code that holds a ParameterValue instead of a typed
            /// variable. Same errors as the template form.
            ParameterValue declare_parameter(const std::string& name, const ParameterValue& default_value);

            /// Declare through a value and a descriptor. The descriptor type must match.
            ParameterValue declare_parameter(const std::string& name, const ParameterValue& default_value,
                                             const ParameterDescriptor& descriptor);

            /// Read @p name as T.
            ///
            /// Throws ParameterNotDeclaredError when it is not declared and
            /// ParameterTypeError when the declared type is not T. Both messages contain
            /// the parameter name.
            template <typename T>
            T get_parameter(const std::string& name) const
            {
                const ParameterValue value = get_parameter_value(name);
                try
                {
                    return ParameterValueType<T>::To(value);
                }
                catch (const ParameterTypeError& failure)
                {
                    throw ParameterTypeError("parameter '" + name + "': " + failure.what());
                }
            }

            /// Read @p name as a type-erased value.
            ///
            /// Throws ParameterNotDeclaredError when it is not declared.
            ParameterValue get_parameter_value(const std::string& name) const;

            /// Every declaration, ordered by name.
            std::vector<ParameterDescriptor> describe_parameters() const;

            /// Every declaration whose name starts with @p prefix (empty = all).
            ///
            /// A byte prefix, not a path expression: prefix "/vehicle" selects
            /// "/vehicle/speed" and "/vehicle_mode". Ordered by name.
            std::vector<ParameterDescriptor> describe_parameters(const std::string& prefix) const;

            /// Set one parameter. Equivalent to a one-element set_parameters().
            ///
            /// Rejections (successful == false, value unchanged, no event):
            /// an undeclared name, a read-only parameter, a type mismatch, a value outside
            /// the declared range, or a callback veto. Setting the value a parameter
            /// already has is a successful no-op: no callback runs and no event is
            /// published.
            SetResult set_parameter(const std::string& name, const ParameterValue& value);

            /// Set a batch atomically.
            ///
            /// Every update is validated first; if any is rejected (or any callback
            /// returns successful == false) **none** is applied and the result carries the
            /// first reason. On success all changed parameters are updated under one lock,
            /// then one event lists all of them.
            ///
            /// A duplicate name in one batch is rejected as an invalid request. An empty
            /// batch succeeds and does nothing.
            SetResult set_parameters(const UpdateList& updates);

            /// Register a validator; returns the handle needed to remove it.
            ///
            /// Callbacks run in registration order; the first rejection wins. A null
            /// callback throws ParameterError.
            CallbackHandle add_on_set_parameters_callback(OnSetCallback callback);

            /// Remove the callback registered under @p handle. False when it is unknown.
            bool remove_on_set_parameters_callback(CallbackHandle handle);

            /// Remove @p name. Returns false when it is not declared.
            ///
            /// The erased value is gone and a later get throws ParameterNotDeclaredError;
            /// with events enabled the removal publishes a deleted entry.
            bool undeclare_parameter(const std::string& name);

            /// Start publishing parameter events on @p topic.
            ///
            /// Off by default, and the publisher is created by **this call only**: a
            /// server whose events were never enabled owns no publisher at all. Repeated
            /// calls with the same topic are a no-op; a different topic after enabling
            /// throws ParameterError. Throws ParameterError without a node and RCLError
            /// when the topic is unusable.
            void enable_parameter_events(const std::string& topic = "/parameter_events");

            /// True while this server owns a parameter-event publisher.
            bool has_event_publisher() const;

            /// How many DDS-side subscriptions are matched to the event publisher right
            /// now (0 when events are disabled). A snapshot, for tests and diagnostics;
            /// it is the astra::rclcpp::Publisher count and never blocks on discovery.
            std::size_t matched_event_subscriptions() const;

            /// Apply the YAML subset of `docs/design/astra_parameters.md` §3.8.
            ///
            /// Only already-declared parameters may be updated; unknown names are
            /// reported together and nothing is applied. The whole file is applied as one
            /// atomic batch through the same validation and callbacks as set_parameters().
            /// Returns false and writes a "path:line: message" (syntax) or "path: reason"
            /// (semantic) diagnostic to @p error when the file cannot be applied; @p error
            /// may be null. Unsupported YAML constructs are always errors, never ignored.
            bool load_from_file(const std::string& path, std::string* error);

        private:
            ParameterValue declare_parameter_value(const std::string& name, const ParameterValue& default_value,
                                                   const ParameterDescriptor& descriptor);

            class Impl;
            std::unique_ptr<Impl> impl_;
        };

    } // namespace parameters
} // namespace astra

#endif // ASTRA_PARAMETERS_PARAMETER_SERVER_HPP_
