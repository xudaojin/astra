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
#include "astra/parameters/parameter_server.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "astra/logging/log_record.hpp"
#include "astra/logging/logger.hpp"
#include "astra/logging/logging.hpp"
#include "astra/parameters/detail/parameter_file.hpp"
#include "astra/rclcpp/exceptions.hpp"
#include "astra/rclcpp/qos.hpp"
#include "astra/parameters/v1/parameter_event.hpp"

namespace astra
{
    namespace parameters
    {
        namespace
        {

            /// One declaration plus its current value; the pair is only mutated as a unit.
            struct Entry
            {
                ParameterDescriptor descriptor;
                ParameterValue value;
            };

            void ValidateName(const std::string& name)
            {
                if (name.empty())
                {
                    throw ParameterError("a parameter name must not be empty");
                }
            }

            bool IsNumeric(ParameterType type)
            {
                switch (type)
                {
                case ParameterType::kInt64:
                case ParameterType::kDouble:
                case ParameterType::kInt64Array:
                case ParameterType::kDoubleArray:
                    return true;
                case ParameterType::kBool:
                case ParameterType::kString:
                case ParameterType::kBoolArray:
                case ParameterType::kStringArray:
                    return false;
                }
                return false;
            }

            std::string IntegerRange(const ParameterDescriptor& descriptor)
            {
                return "[" + std::to_string(descriptor.integer_min) + ", " + std::to_string(descriptor.integer_max) +
                    "]";
            }

            std::string DoubleRange(const ParameterDescriptor& descriptor)
            {
                return "[" + ParameterValue(descriptor.double_min).to_string() + ", " +
                    ParameterValue(descriptor.double_max).to_string() + "]";
            }

            /// True when @p value satisfies the descriptor's bounds.
            ///
            /// Bounds are inclusive and element-wise for an array. NaN is outside every
            /// range (a comparison with NaN is false), which is the only sensible answer for
            /// a value that cannot be ordered.
            bool ValueInRange(const ParameterValue& value, const ParameterDescriptor& descriptor, std::string* reason)
            {
                if (!descriptor.has_range)
                {
                    return true;
                }
                switch (descriptor.type)
                {
                case ParameterType::kInt64:
                case ParameterType::kInt64Array:
                    {
                        const auto check = [&descriptor, reason](std::int64_t number, std::size_t index, bool indexed)
                        {
                            if (number >= descriptor.integer_min && number <= descriptor.integer_max)
                            {
                                return true;
                            }
                            *reason = (indexed ? "element " + std::to_string(index) + " (" : std::string("value ")) +
                                std::to_string(number) + (indexed ? ")" : "") + " is outside the declared range " +
                                IntegerRange(descriptor);
                            return false;
                        };
                        if (descriptor.type == ParameterType::kInt64)
                        {
                            return check(value.as_int64(), 0, false);
                        }
                        const auto& numbers = value.as_int64_array();
                        for (std::size_t index = 0; index < numbers.size(); ++index)
                        {
                            if (!check(numbers[index], index, true))
                            {
                                return false;
                            }
                        }
                        return true;
                    }
                case ParameterType::kDouble:
                case ParameterType::kDoubleArray:
                    {
                        const auto check = [&descriptor, reason](double number, std::size_t index, bool indexed)
                        {
                            if (number >= descriptor.double_min && number <= descriptor.double_max)
                            {
                                return true;
                            }
                            *reason = (indexed ? "element " + std::to_string(index) + " (" : std::string("value ")) +
                                ParameterValue(number).to_string() + (indexed ? ")" : "") +
                                " is outside the declared range " + DoubleRange(descriptor);
                            return false;
                        };
                        if (descriptor.type == ParameterType::kDouble)
                        {
                            return check(value.as_double(), 0, false);
                        }
                        const auto& numbers = value.as_double_array();
                        for (std::size_t index = 0; index < numbers.size(); ++index)
                        {
                            if (!check(numbers[index], index, true))
                            {
                                return false;
                            }
                        }
                        return true;
                    }
                case ParameterType::kBool:
                case ParameterType::kString:
                case ParameterType::kBoolArray:
                case ParameterType::kStringArray:
                    // Rejected when the declaration is validated; never reached for a stored one.
                    return true;
                }
                return true;
            }

            /// Validate everything a declaration promises before it touches the store.
            void ValidateDescriptor(const std::string& name, const ParameterDescriptor& descriptor,
                                    const ParameterValue& default_value)
            {
                if (descriptor.type != default_value.type())
                {
                    throw ParameterTypeError("parameter '" + name + "': the descriptor declares " +
                                             to_string(descriptor.type) + " but the default value is " +
                                             to_string(default_value.type()));
                }
                if (!descriptor.has_range)
                {
                    return;
                }
                if (!IsNumeric(descriptor.type))
                {
                    throw ParameterError("parameter '" + name +
                                         "': has_range is only supported for int64, double, int64_array and "
                                         "double_array, not " +
                                         to_string(descriptor.type));
                }
                if (descriptor.type == ParameterType::kInt64 || descriptor.type == ParameterType::kInt64Array)
                {
                    if (descriptor.integer_min > descriptor.integer_max)
                    {
                        throw ParameterError("parameter '" + name + "': integer_min " +
                                             std::to_string(descriptor.integer_min) + " is greater than integer_max " +
                                             std::to_string(descriptor.integer_max));
                    }
                }
                else if (!(descriptor.double_min <= descriptor.double_max))
                {
                    throw ParameterError(
                        "parameter '" + name + "': double_min " + ParameterValue(descriptor.double_min).to_string() +
                        " is greater than double_max " + ParameterValue(descriptor.double_max).to_string());
                }
                std::string reason;
                if (!ValueInRange(default_value, descriptor, &reason))
                {
                    throw ParameterError("parameter '" + name +
                                         "': the default value is outside the declared "
                                         "range: " +
                                         reason);
                }
            }

            /// The wire mapping of one value: a scalar fills the one-element sequence of its
            /// kind. bool_values is sequence<boolean>, so a bool is stored as itself and CDR
            /// writes it as one octet (docs/design/astra_parameters.md §3.5.1).
            v1::ParameterValue MakeEventValue(const ParameterValue& value)
            {
                v1::ParameterValue event;
                switch (value.type())
                {
                case ParameterType::kBool:
                    event.type = v1::ParameterType::PARAMETER_TYPE_BOOL;
                    event.bool_values.push_back(value.as_bool());
                    break;
                case ParameterType::kInt64:
                    event.type = v1::ParameterType::PARAMETER_TYPE_INT64;
                    event.int64_values.push_back(value.as_int64());
                    break;
                case ParameterType::kDouble:
                    event.type = v1::ParameterType::PARAMETER_TYPE_DOUBLE;
                    event.double_values.push_back(value.as_double());
                    break;
                case ParameterType::kString:
                    event.type = v1::ParameterType::PARAMETER_TYPE_STRING;
                    event.string_values.push_back(value.as_string());
                    break;
                case ParameterType::kBoolArray:
                    event.type = v1::ParameterType::PARAMETER_TYPE_BOOL_ARRAY;
                    for (const bool item : value.as_bool_array())
                    {
                        event.bool_values.push_back(item);
                    }
                    break;
                case ParameterType::kInt64Array:
                    event.type = v1::ParameterType::PARAMETER_TYPE_INT64_ARRAY;
                    for (const std::int64_t item : value.as_int64_array())
                    {
                        event.int64_values.push_back(item);
                    }
                    break;
                case ParameterType::kDoubleArray:
                    event.type = v1::ParameterType::PARAMETER_TYPE_DOUBLE_ARRAY;
                    for (const double item : value.as_double_array())
                    {
                        event.double_values.push_back(item);
                    }
                    break;
                case ParameterType::kStringArray:
                    event.type = v1::ParameterType::PARAMETER_TYPE_STRING_ARRAY;
                    for (const std::string& item : value.as_string_array())
                    {
                        event.string_values.push_back(item);
                    }
                    break;
                }
                return event;
            }

            /// A failed event publication is a warning, never a rollback: the parameter did
            /// change, so reporting the set as failed would be a lie (docs/design §5.4).
            void LogEventFailure(const std::string& message)
            {
                astra::logging::LogRecord record;
                record.kind = astra::logging::Kind::Warn;
                record.logger_name = "astra.parameters";
                record.file = __FILE__;
                record.line = __LINE__;
                record.message = message;
                astra::logging::get_logger("astra.parameters").log(record);
            }

        } // namespace

        class ParameterServer::Impl
        {
        public:
            explicit Impl(rclcpp::Node::SharedPtr node) : node_(std::move(node)) {}

            Impl(const Impl&) = delete;
            Impl& operator=(const Impl&) = delete;

            ParameterValue Declare(const std::string& name, const ParameterValue& default_value,
                                   const ParameterDescriptor& descriptor)
            {
                ValidateName(name);
                ValidateDescriptor(name, descriptor, default_value);
                {
                    const std::lock_guard<std::mutex> serialized(set_mutex_);
                    {
                        const std::lock_guard<std::mutex> lock(store_mutex_);
                        if (parameters_.find(name) != parameters_.end())
                        {
                            throw ParameterAlreadyDeclaredError(name);
                        }
                        Entry entry;
                        entry.descriptor = descriptor;
                        entry.descriptor.name = name;
                        entry.value = default_value;
                        parameters_.emplace(name, std::move(entry));
                    }
                    v1::ParameterEvent event;
                    v1::NewParameter item;
                    item.name = name;
                    item.value = MakeEventValue(default_value);
                    event.new_parameters.push_back(std::move(item));
                    Publish(event);
                }
                return default_value;
            }

            ParameterValue Get(const std::string& name) const
            {
                const std::lock_guard<std::mutex> lock(store_mutex_);
                const auto found = parameters_.find(name);
                if (found == parameters_.end())
                {
                    throw ParameterNotDeclaredError(name);
                }
                return found->second.value;
            }

            std::vector<ParameterDescriptor> Describe(const std::string& prefix) const
            {
                std::vector<ParameterDescriptor> descriptors;
                const std::lock_guard<std::mutex> lock(store_mutex_);
                descriptors.reserve(parameters_.size());
                for (const auto& item : parameters_)
                {
                    if (item.first.compare(0, prefix.size(), prefix) == 0)
                    {
                        descriptors.push_back(item.second.descriptor);
                    }
                }
                return descriptors;
            }

            SetResult Set(const UpdateList& updates)
            {
                std::vector<std::pair<std::string, ParameterValue>> changed;
                {
                    const std::lock_guard<std::mutex> serialized(set_mutex_);
                    const SetResult result = ApplyLocked(updates, &changed);
                    if (!result.successful || changed.empty())
                    {
                        return result;
                    }
                    v1::ParameterEvent event;
                    for (const auto& item : changed)
                    {
                        v1::ChangedParameter entry;
                        entry.name = item.first;
                        entry.value = MakeEventValue(item.second);
                        event.changed_parameters.push_back(std::move(entry));
                    }
                    Publish(event);
                }
                return SetResult{true, std::string()};
            }

            CallbackHandle AddCallback(OnSetCallback callback)
            {
                if (!callback)
                {
                    throw ParameterError("an on-set-parameters callback must not be empty");
                }
                const std::lock_guard<std::mutex> lock(callbacks_mutex_);
                const CallbackHandle handle = next_callback_handle_++;
                callbacks_.emplace_back(handle, std::move(callback));
                return handle;
            }

            bool RemoveCallback(CallbackHandle handle)
            {
                const std::lock_guard<std::mutex> lock(callbacks_mutex_);
                const auto found = std::find_if(callbacks_.begin(), callbacks_.end(),
                                                [handle](const std::pair<CallbackHandle, OnSetCallback>& item)
                                                { return item.first == handle; });
                if (found == callbacks_.end())
                {
                    return false;
                }
                callbacks_.erase(found);
                return true;
            }

            bool Undeclare(const std::string& name)
            {
                const std::lock_guard<std::mutex> serialized(set_mutex_);
                {
                    const std::lock_guard<std::mutex> lock(store_mutex_);
                    if (parameters_.erase(name) == 0)
                    {
                        return false;
                    }
                }
                v1::ParameterEvent event;
                v1::DeletedParameter item;
                item.name = name;
                event.deleted_parameters.push_back(std::move(item));
                Publish(event);
                return true;
            }

            void EnableEvents(const std::string& topic)
            {
                if (!node_)
                {
                    throw ParameterError("parameter events need a node: this ParameterServer was created without one");
                }
                if (topic.empty())
                {
                    throw ParameterError("the parameter events topic must not be empty");
                }
                const std::lock_guard<std::mutex> lock(event_mutex_);
                if (publisher_)
                {
                    if (topic == topic_)
                    {
                        return;
                    }
                    throw ParameterError("parameter events are already enabled on '" + topic_ + "'");
                }
                publisher_ = node_->create_publisher<v1::ParameterEvent>(topic, rclcpp::QoS(100));
                topic_ = topic;
            }

            bool HasEventPublisher() const
            {
                const std::lock_guard<std::mutex> lock(event_mutex_);
                return publisher_ != nullptr;
            }

            std::size_t MatchedEventSubscriptions() const
            {
                std::shared_ptr<rclcpp::Publisher<v1::ParameterEvent>> publisher;
                {
                    const std::lock_guard<std::mutex> lock(event_mutex_);
                    publisher = publisher_;
                }
                if (!publisher)
                {
                    return 0;
                }
                return publisher->matched_subscriptions();
            }

            bool LoadFromFile(const std::string& path, std::string* error)
            {
                std::vector<ParameterUpdate> updates;
                std::string parse_error;
                if (!detail::ParseParameterFile(path, &updates, &parse_error))
                {
                    if (error != nullptr)
                    {
                        *error = parse_error;
                    }
                    return false;
                }

                const std::lock_guard<std::mutex> serialized(set_mutex_);
                std::vector<std::string> unknown;
                {
                    const std::lock_guard<std::mutex> lock(store_mutex_);
                    for (const ParameterUpdate& update : updates)
                    {
                        if (parameters_.find(update.name) == parameters_.end())
                        {
                            unknown.push_back(update.name);
                        }
                    }
                }
                if (!unknown.empty())
                {
                    std::string message = path + ": parameters are not declared: ";
                    for (std::size_t index = 0; index < unknown.size(); ++index)
                    {
                        if (index != 0)
                        {
                            message += ", ";
                        }
                        message += unknown[index];
                    }
                    message += " (declare them before loading a file)";
                    if (error != nullptr)
                    {
                        *error = message;
                    }
                    return false;
                }

                std::vector<std::pair<std::string, ParameterValue>> changed;
                const SetResult result = ApplyLocked(updates, &changed);
                if (!result.successful)
                {
                    if (error != nullptr)
                    {
                        *error = path + ": " + result.reason;
                    }
                    return false;
                }
                if (!changed.empty())
                {
                    v1::ParameterEvent event;
                    for (const auto& item : changed)
                    {
                        v1::ChangedParameter entry;
                        entry.name = item.first;
                        entry.value = MakeEventValue(item.second);
                        event.changed_parameters.push_back(std::move(entry));
                    }
                    Publish(event);
                }
                if (error != nullptr)
                {
                    error->clear();
                }
                return true;
            }

        private:
            /// Validate a whole batch and apply it if every rule passes.
            ///
            /// The caller holds set_mutex_, so no other mutation can interleave: the
            /// validation snapshot, the callback call and the apply are one operation.
            /// store_mutex_ is released across the callbacks on purpose, so a callback can
            /// still read parameters (it sees the pre-batch values).
            SetResult ApplyLocked(const UpdateList& updates,
                                  std::vector<std::pair<std::string, ParameterValue>>* changed)
            {
                changed->clear();
                if (updates.empty())
                {
                    return SetResult{true, std::string()};
                }

                {
                    const std::lock_guard<std::mutex> lock(store_mutex_);
                    std::set<std::string> seen;
                    for (const ParameterUpdate& update : updates)
                    {
                        if (update.name.empty())
                        {
                            return SetResult{false, "a parameter name must not be empty"};
                        }
                        if (!seen.insert(update.name).second)
                        {
                            return SetResult{false,
                                             "parameter '" + update.name + "' appears more than once in the request"};
                        }
                        const auto found = parameters_.find(update.name);
                        if (found == parameters_.end())
                        {
                            return SetResult{false, "parameter '" + update.name + "' is not declared"};
                        }
                        const Entry& entry = found->second;
                        if (entry.descriptor.read_only)
                        {
                            return SetResult{false, "parameter '" + update.name + "' is read-only"};
                        }
                        if (entry.descriptor.type != update.value.type())
                        {
                            return SetResult{false,
                                             "parameter '" + update.name + "' is declared as " +
                                                 to_string(entry.descriptor.type) + " but the proposed value is " +
                                                 to_string(update.value.type())};
                        }
                        std::string reason;
                        if (!ValueInRange(update.value, entry.descriptor, &reason))
                        {
                            return SetResult{false, "parameter '" + update.name + "': " + reason};
                        }
                        if (!(entry.value == update.value))
                        {
                            changed->push_back(std::make_pair(update.name, update.value));
                        }
                    }
                }

                if (changed->empty())
                {
                    return SetResult{true, std::string()};
                }

                std::vector<ParameterValue> proposed;
                proposed.reserve(changed->size());
                for (const auto& item : *changed)
                {
                    proposed.push_back(item.second);
                }

                std::vector<OnSetCallback> callbacks;
                {
                    const std::lock_guard<std::mutex> lock(callbacks_mutex_);
                    callbacks.reserve(callbacks_.size());
                    for (const auto& item : callbacks_)
                    {
                        callbacks.push_back(item.second);
                    }
                }
                for (const OnSetCallback& callback : callbacks)
                {
                    SetResult result{true, std::string()};
                    try
                    {
                        result = callback(proposed);
                    }
                    catch (const std::exception& failure)
                    {
                        return SetResult{false, std::string("an on-set callback threw: ") + failure.what()};
                    }
                    catch (...)
                    {
                        return SetResult{false, "an on-set callback threw a non-standard exception"};
                    }
                    if (!result.successful)
                    {
                        return SetResult{
                            false, result.reason.empty() ? "rejected by an on-set-parameters callback" : result.reason};
                    }
                }

                {
                    const std::lock_guard<std::mutex> lock(store_mutex_);
                    for (const auto& item : *changed)
                    {
                        const auto found = parameters_.find(item.first);
                        if (found != parameters_.end())
                        {
                            found->second.value = item.second;
                        }
                    }
                }
                return SetResult{true, std::string()};
            }

            /// Publish one event when a publisher exists; never throws.
            void Publish(const v1::ParameterEvent& event)
            {
                std::shared_ptr<rclcpp::Publisher<v1::ParameterEvent>> publisher;
                {
                    const std::lock_guard<std::mutex> lock(event_mutex_);
                    publisher = publisher_;
                }
                if (!publisher)
                {
                    return;
                }
                try
                {
                    publisher->publish(event);
                }
                catch (const std::exception& failure)
                {
                    LogEventFailure(std::string("astra_parameters: publishing the parameter event failed: ") +
                                    failure.what());
                }
                catch (...)
                {
                    LogEventFailure("astra_parameters: publishing the parameter event failed");
                }
            }

            rclcpp::Node::SharedPtr node_;

            // Lock order: set_mutex_ -> store_mutex_ / callbacks_mutex_ / event_mutex_.
            // Never the other way round. get/describe take store_mutex_ only, so they stay
            // usable from a callback and from unrelated threads.
            mutable std::mutex set_mutex_;
            mutable std::mutex store_mutex_;
            mutable std::mutex callbacks_mutex_;
            mutable std::mutex event_mutex_;

            std::map<std::string, Entry> parameters_;
            std::vector<std::pair<CallbackHandle, OnSetCallback>> callbacks_;
            CallbackHandle next_callback_handle_ = 1;

            std::shared_ptr<rclcpp::Publisher<v1::ParameterEvent>> publisher_;
            std::string topic_;
        };

        ParameterServer::ParameterServer(rclcpp::Node::SharedPtr node) : impl_(std::make_unique<Impl>(std::move(node)))
        {
        }

        ParameterServer::~ParameterServer() = default;

        ParameterValue ParameterServer::declare_parameter_value(const std::string& name,
                                                                const ParameterValue& default_value,
                                                                const ParameterDescriptor& descriptor)
        {
            return impl_->Declare(name, default_value, descriptor);
        }

        ParameterValue ParameterServer::declare_parameter(const std::string& name, const ParameterValue& default_value)
        {
            ParameterDescriptor descriptor;
            descriptor.name = name;
            descriptor.type = default_value.type();
            return impl_->Declare(name, default_value, descriptor);
        }

        ParameterValue ParameterServer::declare_parameter(const std::string& name, const ParameterValue& default_value,
                                                          const ParameterDescriptor& descriptor)
        {
            return impl_->Declare(name, default_value, descriptor);
        }

        ParameterValue ParameterServer::get_parameter_value(const std::string& name) const { return impl_->Get(name); }

        std::vector<ParameterDescriptor> ParameterServer::describe_parameters() const
        {
            return impl_->Describe(std::string());
        }

        std::vector<ParameterDescriptor> ParameterServer::describe_parameters(const std::string& prefix) const
        {
            return impl_->Describe(prefix);
        }

        SetResult ParameterServer::set_parameter(const std::string& name, const ParameterValue& value)
        {
            UpdateList updates;
            updates.push_back(ParameterUpdate{name, value});
            return impl_->Set(updates);
        }

        SetResult ParameterServer::set_parameters(const UpdateList& updates) { return impl_->Set(updates); }

        ParameterServer::CallbackHandle ParameterServer::add_on_set_parameters_callback(OnSetCallback callback)
        {
            return impl_->AddCallback(std::move(callback));
        }

        bool ParameterServer::remove_on_set_parameters_callback(CallbackHandle handle)
        {
            return impl_->RemoveCallback(handle);
        }

        bool ParameterServer::undeclare_parameter(const std::string& name) { return impl_->Undeclare(name); }

        void ParameterServer::enable_parameter_events(const std::string& topic) { impl_->EnableEvents(topic); }

        bool ParameterServer::has_event_publisher() const { return impl_->HasEventPublisher(); }

        std::size_t ParameterServer::matched_event_subscriptions() const { return impl_->MatchedEventSubscriptions(); }

        bool ParameterServer::load_from_file(const std::string& path, std::string* error)
        {
            return impl_->LoadFromFile(path, error);
        }

    } // namespace parameters
} // namespace astra
