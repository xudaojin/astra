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
#ifndef ASTRA_RCL_SRC_STATE_HPP_
#define ASTRA_RCL_SRC_STATE_HPP_

// Internal state machine of astra_rcl (docs/design/astra_rcl.md §4).
//
// Nothing in this header is installed or exported: the public surface is the C
// ABI in include/astra/rcl only, and every object here is reached through an
// opaque void* that the C handle carries.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <vector>

#include "astra/rcl/context.hpp"
#include "astra/rcl/guard_condition.hpp"
#include "astra/rcl/node.hpp"
#include "astra/rcl/publisher.hpp"
#include "astra/rcl/sample.hpp"
#include "astra/rcl/subscription.hpp"
#include "astra/rcl/timer.hpp"
#include "astra/rcl/type_support.hpp"
#include "astra/rcl/types.hpp"
#include "astra/rcl/wait_set.hpp"
#include "astra/rcutils/allocator.hpp"
#include "astra/rmw/backend.hpp"
#include "astra/rmw/guard_condition.hpp"
#include "astra/rmw/participant.hpp"
#include "astra/rmw/publisher.hpp"
#include "astra/rmw/qos.hpp"
#include "astra/rmw/subscription.hpp"
#include "astra/rmw/types.hpp"
#include "astra/rmw/wait_set.hpp"

namespace astra
{
    namespace rcl
    {

        /// Record the calling thread's error state as "astra_rcl: " + @p message and
        /// return @p code. Never throws (it also runs from catch handlers).
        astra_rcl_ret_t SetError(astra_rcl_ret_t code, const std::string& message) noexcept;

        /// printf form of SetError(), for the paths that must not allocate.
        astra_rcl_ret_t SetErrorf(astra_rcl_ret_t code, const char* format, ...) noexcept;

        /// Run one C ABI body with a total exception barrier.
        ///
        /// Every extern "C" function of this module is a two line wrapper around
        /// Guarded*(), so no exception can reach a C caller (docs/00 §4) and a failure
        /// always carries a locatable message instead of an abort.
        template <typename Function>
        astra_rcl_ret_t Guarded(const char* where, Function&& function) noexcept
        {
            try
            {
                return function();
            }
            catch (const std::bad_alloc&)
            {
                return SetErrorf(ASTRA_RCL_RET_BAD_ALLOC, "%s: out of memory", where);
            }
            catch (const std::exception& error)
            {
                return SetErrorf(ASTRA_RCL_RET_ERROR, "%s: %s", where, error.what());
            }
            catch (...)
            {
                return SetErrorf(ASTRA_RCL_RET_ERROR, "%s: unknown exception", where);
            }
        }

        template <typename Function>
        bool GuardedBool(const char* where, Function&& function) noexcept
        {
            try
            {
                return function();
            }
            catch (const std::exception& error)
            {
                static_cast<void>(SetErrorf(ASTRA_RCL_RET_ERROR, "%s: %s", where, error.what()));
                return false;
            }
            catch (...)
            {
                static_cast<void>(SetErrorf(ASTRA_RCL_RET_ERROR, "%s: unknown exception", where));
                return false;
            }
        }

        template <typename Value, typename Function>
        Value GuardedValue(const char* where, Value fallback, Function&& function) noexcept
        {
            try
            {
                return static_cast<Value>(function());
            }
            catch (const std::exception& error)
            {
                static_cast<void>(SetErrorf(ASTRA_RCL_RET_ERROR, "%s: %s", where, error.what()));
                return fallback;
            }
            catch (...)
            {
                static_cast<void>(SetErrorf(ASTRA_RCL_RET_ERROR, "%s: unknown exception", where));
                return fallback;
            }
        }

        template <typename Function>
        const char* GuardedString(const char* where, Function&& function) noexcept
        {
            try
            {
                return function();
            }
            catch (const std::exception& error)
            {
                static_cast<void>(SetErrorf(ASTRA_RCL_RET_ERROR, "%s: %s", where, error.what()));
                return nullptr;
            }
            catch (...)
            {
                static_cast<void>(SetErrorf(ASTRA_RCL_RET_ERROR, "%s: unknown exception", where));
                return nullptr;
            }
        }

        /// Base of every runtime object: an intrusive reference count plus the
        /// idempotent Close() that releases the middleware entity.
        ///
        /// Ownership (docs/design/astra_rcl.md §4.1):
        ///  - each C handle owns exactly one reference, created by init and dropped by
        ///    fini, so "use after fini" is a null handle instead of a dangling pointer;
        ///  - a child object retains its parent (publisher -> node -> context) so the
        ///    parent cannot disappear under it;
        ///  - a parent keeps a raw pointer to each child and drops it when either side
        ///    is closed. That direction carries no reference, which is what keeps the
        ///    graph acyclic.
        class RefCounted
        {
        public:
            RefCounted() = default;
            virtual ~RefCounted() = default;

            RefCounted(const RefCounted&) = delete;
            RefCounted& operator=(const RefCounted&) = delete;

            /// Release the entity this object stands for. Idempotent, never throws, and
            /// safe to call from the parent's Close().
            virtual astra_rcl_ret_t Close() = 0;

            void Retain() noexcept { references_.fetch_add(1, std::memory_order_relaxed); }

            void Release() noexcept
            {
                if (references_.fetch_sub(1, std::memory_order_acq_rel) == 1)
                {
                    delete this;
                }
            }

        private:
            std::atomic<int> references_{1};
        };

        /// The state behind a C handle, or null when the handle is not initialized.
        template <typename State>
        State* StateOf(const void* impl) noexcept
        {
            return static_cast<State*>(const_cast<void*>(impl));
        }

        /// A validated copy of a message type description.
        struct TypeSpec
        {
            std::string type_name;
            std::string schema_hash;
            /// Only the callbacks are kept; the caller's strings and impl field were copied.
            astra_rcl_message_type_support_t vtable{};
        };

        /// Validate @p description and copy it into @p out.
        astra_rcl_ret_t CaptureTypeSupport(const astra_rcl_message_type_support_t* description, const char* where,
                                           TypeSpec* out);

        /// Normalize @p topic_name to a single leading '/' and validate its length.
        astra_rcl_ret_t NormalizeTopicName(const char* topic_name, const char* where, std::string* out);

        /// Validate @p qos and convert it to the middleware value.
        astra_rcl_ret_t ToRmwQos(const astra_rcl_qos_t* qos, const char* where, rmw::Qos* out);

        /// Map one backend failure class onto the C ABI return code.
        astra_rcl_ret_t RmwCodeToRet(rmw::ErrorCode code) noexcept;

        /// Map a backend failure onto the C ABI, keeping the code name and the backend
        /// message in the error state.
        astra_rcl_ret_t FromRmwResult(const rmw::Result& result, const char* where);

        astra_rcutils_allocator_t ToRcutilsAllocator(const astra_rcl_allocator_t& allocator) noexcept;
        astra_rcl_allocator_t ToRclAllocator(const astra_rcutils_allocator_t& allocator) noexcept;

        /// One context's hold on the process-wide backend, initialized for one domain
        /// (docs/design/astra_rcl.md §4.2). The destructor gives the hold back; the last
        /// hold of a backend shuts it down.
        class BackendLease
        {
        public:
            BackendLease() = delete;
            BackendLease(std::string name, rmw::Backend* backend, std::string domain);
            ~BackendLease();

            BackendLease(const BackendLease&) = delete;
            BackendLease& operator=(const BackendLease&) = delete;

            rmw::Backend* backend() const noexcept { return backend_; }
            const std::string& name() const noexcept { return name_; }
            const std::string& domain() const noexcept { return domain_; }

        private:
            std::string name_;
            rmw::Backend* backend_;
            std::string domain_;
        };

        /// The process-wide backend supply: loads a plugin library, initializes the
        /// backend for the first context and shuts it down when the last one goes away.
        class BackendSupply
        {
        public:
            static BackendSupply& Instance();

            BackendSupply(const BackendSupply&) = delete;
            BackendSupply& operator=(const BackendSupply&) = delete;

            /// Resolve, load and initialize the backend named @p name.
            ///
            /// On failure @p error holds the diagnosis, including every path that was
            /// tried with the loader message of that path.
            astra_rcl_ret_t Acquire(const std::string& name, const std::string& library_path, const std::string& domain,
                                    std::string* error, std::unique_ptr<BackendLease>* out);

            /// Drop one hold; the last one shuts the backend down.
            void Release(const std::string& name) noexcept;

        private:
            /// One backend this process holds. The object is stable for the process
            /// lifetime because its name string is what the LogSink carries.
            struct Entry
            {
                std::string name;
                rmw::Backend* backend{nullptr};
                std::string domain;
                int holds{0};
            };

            BackendSupply() = default;
            ~BackendSupply();

            void ShutdownAll() noexcept;

            std::mutex mutex_;
            std::vector<std::unique_ptr<Entry>> entries_;
        };

        /// The LogSink bridge required by docs/03 D2: every backend diagnostic is
        /// forwarded into astra_logging.
        ///
        /// @p user_data is the `const std::string*` that BackendSupply keeps alive for the
        /// process lifetime (the backend name), so a shut-down context cannot leave a
        /// dangling sink behind.
        /// @p level is the backend's own 0..3 scale, mapped onto astra_logging kinds here.
        void ForwardBackendLog(void* user_data, int level, const char* message) noexcept;

        /// The context: the backend hold plus the one participant of this context.
        class ContextState : public RefCounted
        {
        public:
            ContextState() = default;
            ~ContextState() override;

            /// Initialize everything; on failure nothing is left behind.
            astra_rcl_ret_t Open(const astra_rcl_init_options_t* options);

            astra_rcl_ret_t Close() override;

            /// The participant, or null when the context is closed.
            rmw::Participant* participant() noexcept;

            /// Register a node; a live node makes Close() fail.
            astra_rcl_ret_t AddNode(const char* name);
            void RemoveNode() noexcept;

            const std::string& backend_name() const noexcept { return backend_name_; }

        private:
            std::mutex mutex_;
            bool alive_{false};
            std::size_t live_nodes_{0};
            std::string backend_name_;
            std::string backend_library_path_;
            std::string domain_;
            std::unique_ptr<BackendLease> lease_;
            std::unique_ptr<rmw::Participant> participant_;
        };

        /// A node: identity plus the publishers and subscriptions created from it.
        class NodeState : public RefCounted
        {
        public:
            NodeState(ContextState* context, std::string name, std::string namespace_);
            ~NodeState() override;

            astra_rcl_ret_t Close() override;

            /// The participant, or null when the node or its context is gone.
            rmw::Participant* participant() noexcept;

            /// Register @p child as owned by this node; false when the node is closed.
            /// The node keeps a raw pointer, the child keeps this node alive.
            bool AddChild(RefCounted* child) noexcept;

            void RemoveChild(RefCounted* child) noexcept;

            const char* name() const noexcept { return name_.c_str(); }
            const char* namespace_path() const noexcept { return namespace_.c_str(); }
            bool alive() const noexcept;

        private:
            std::mutex mutex_;
            ContextState* context_;
            std::string name_;
            std::string namespace_;
            std::vector<RefCounted*> children_;
            bool alive_{true};
        };

        /// A publisher: the middleware writer plus the type description it was built with.
        class PublisherState : public RefCounted
        {
        public:
            PublisherState(NodeState* node, std::unique_ptr<rmw::Publisher> publisher, std::string topic,
                           TypeSpec type_spec, rmw::Qos qos);
            ~PublisherState() override;

            astra_rcl_ret_t Publish(const void* message);

            /// Publish bytes that are already serialized (astra_rcl_publish_serialized).
            astra_rcl_ret_t PublishSerialized(const void* bytes, std::size_t size);

            astra_rcl_ret_t Close() override;
            const char* topic_name() const noexcept { return topic_.c_str(); }

            /// Matched remote subscriptions as the middleware reports them; 0 when the
            /// publisher is closed.
            std::size_t matched_subscriptions() const;

        private:
            /// Stamp @p bytes with this publisher's type identity and hand them to the
            /// backend. The caller holds mutex_ and has checked that publisher_ is live;
            /// this is the one place both publish paths share, so the envelope, the
            /// sequence number and the stamp cannot drift between them.
            astra_rcl_ret_t Deliver(const std::uint8_t* bytes, std::size_t size, const char* where);

            mutable std::mutex mutex_;
            NodeState* node_;
            std::unique_ptr<rmw::Publisher> publisher_;
            std::string topic_;
            TypeSpec type_spec_;
            rmw::Qos qos_;
            std::int64_t sequence_{0};
        };

        /// A subscription: the middleware reader plus the type description it accepts.
        class SubscriptionState : public RefCounted
        {
        public:
            SubscriptionState(NodeState* node, std::unique_ptr<rmw::Subscription> subscription, std::string topic,
                              TypeSpec type_spec, rmw::Qos qos);
            ~SubscriptionState() override;

            astra_rcl_ret_t Take(void* message, bool* taken);

            /// Take one sample without deserializing it (astra/rcl/sample.hpp), so a
            /// caller that has no message type still sees the envelope and the payload.
            astra_rcl_ret_t TakeSerialized(astra_rcl_sample_t* sample, bool* taken);

            astra_rcl_ret_t Close() override;
            const char* topic_name() const noexcept { return topic_.c_str(); }

            /// The middleware reader, or null when the subscription is closed. Only the
            /// wait set registration uses it, and it does not keep it.
            rmw::Subscription* rmw_subscription() const noexcept;

            /// The participant the reader lives in, or null when the node is gone.
            rmw::Participant* participant() noexcept;

        private:
            /// One guarded take: wait for the backend, then apply the rcl half of the type
            /// guard. @p incoming is filled only when *@p taken is true.
            astra_rcl_ret_t TakeEnvelope(rmw::SerializedMessage* incoming, bool* taken);

            mutable std::mutex mutex_;
            NodeState* node_;
            std::unique_ptr<rmw::Subscription> subscription_;
            std::string topic_;
            TypeSpec type_spec_;
            rmw::Qos qos_;
        };

        /// A guard condition: an rcl level edge plus the middleware wake source it
        /// acquires when a wait set first registers it (docs/design/astra_rcl.md §4.4).
        class GuardState : public RefCounted
        {
        public:
            GuardState(astra_rcl_guard_trigger_fn trigger_fn, void* user_data);
            ~GuardState() override;

            astra_rcl_ret_t Trigger();
            astra_rcl_ret_t Close() override;

            /// Bind to @p participant (creating the middleware guard) and replay a trigger
            /// raised before the binding. ASTRA_RCL_RET_INVALID_ARGUMENT when another
            /// context already owns it.
            astra_rcl_ret_t Bind(rmw::Participant* participant);

            /// The middleware wake source, or null before the first binding.
            rmw::GuardCondition* rmw_guard() const noexcept;

            /// Consume the pending edge, if any.
            void ConsumePending() noexcept;

            bool pending() const noexcept { return pending_.load(std::memory_order_acquire); }
            bool closed() const noexcept;

        private:
            astra_rcl_guard_trigger_fn trigger_fn_;
            void* user_data_;
            std::atomic<bool> pending_{false};
            mutable std::mutex mutex_;
            rmw::Participant* participant_{nullptr};
            std::unique_ptr<rmw::GuardCondition> guard_;
            bool alive_{true};
        };

        /// A wait set: the middleware wait set plus the entities registered in it.
        ///
        /// The middleware wait set is created at Open() from the participant of the context
        /// the caller passed to astra_rcl_wait_set_init(), so a wait set that watches only
        /// guard conditions works without a subscription (docs/design/astra_rcl.md §4.3).
        class WaitSetState : public RefCounted
        {
        public:
            WaitSetState(ContextState* context, std::size_t max_subscriptions, std::size_t max_guard_conditions);
            ~WaitSetState() override;

            /// Create the middleware wait set. ASTRA_RCL_RET_NOT_INITIALIZED when the context
            /// is already shut down, the backend code otherwise.
            astra_rcl_ret_t Open();

            astra_rcl_ret_t Clear();
            astra_rcl_ret_t AddSubscription(SubscriptionState* subscription, bool* added);
            astra_rcl_ret_t AddGuardCondition(GuardState* guard_condition, bool* added);
            astra_rcl_ret_t Wait(std::int64_t timeout_ns, std::size_t* ready_count);
            astra_rcl_ret_t Close() override;

        private:
            /// Create the middleware wait set if it is not there yet (after init or a clear).
            /// The caller holds mutex_.
            astra_rcl_ret_t EnsureWaitSet();

            std::mutex mutex_;
            std::size_t max_subscriptions_;
            std::size_t max_guard_conditions_;
            ContextState* context_;
            std::unique_ptr<rmw::WaitSet> wait_set_;
            std::vector<SubscriptionState*> subscriptions_;
            std::vector<GuardState*> guard_conditions_;
            bool alive_{true};
        };

        /// A timer: a period, a deadline and a clock source.
        class TimerState : public RefCounted
        {
        public:
            TimerState(astra_rcl_clock_ns_fn now_ns, void* clock_user_data, std::int64_t period_ns,
                       astra_rcl_timer_callback_t callback, void* user_data);
            ~TimerState() override;

            /// Read the clock source into @p now. False with the error state set on failure.
            bool Now(std::int64_t* now) const;

            bool is_ready() const;
            std::int64_t time_until_next() const;
            astra_rcl_ret_t Call();
            astra_rcl_ret_t Reset();
            astra_rcl_ret_t Close() override;

        private:
            mutable std::mutex mutex_;
            astra_rcl_clock_ns_fn now_ns_;
            void* clock_user_data_;
            std::int64_t period_ns_;
            astra_rcl_timer_callback_t callback_;
            void* user_data_;
            std::int64_t next_call_ns_{0};
            std::int64_t last_call_ns_{0};
            bool alive_{true};
        };

    } // namespace rcl
} // namespace astra

#endif // ASTRA_RCL_SRC_STATE_HPP_