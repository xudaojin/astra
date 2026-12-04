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
#include "astra/rcl/detail/state.hpp"

#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>

namespace astra
{
    namespace rcl
    {
        namespace
        {

            constexpr std::uint32_t kMaxDomainId = static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max());

        } // namespace

        ContextState::~ContextState()
        {
            // A context that is destroyed without a successful Close() (a handle that was
            // dropped by its owner) must still release the middleware objects in the safe
            // order: participant first, backend hold second.
            std::unique_ptr<rmw::Participant> participant;
            std::unique_ptr<BackendLease> lease;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                alive_ = false;
                participant = std::move(participant_);
                lease = std::move(lease_);
            }
            participant.reset();
            lease.reset();
        }

        astra_rcl_ret_t ContextState::Open(const astra_rcl_init_options_t* options)
        {
            std::string backend_name = ASTRA_RCL_DEFAULT_BACKEND_NAME;
            std::string library_path;
            std::uint32_t domain_id = 0;
            if (options != nullptr)
            {
                if (options->backend_name != nullptr && options->backend_name[0] != '\0')
                {
                    backend_name = options->backend_name;
                }
                if (options->backend_library_path != nullptr)
                {
                    library_path = options->backend_library_path;
                }
                domain_id = options->domain_id;
            }
            if (domain_id > kMaxDomainId)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT, "init_context: domain id %u is outside [0, %u]",
                                 domain_id, kMaxDomainId);
            }

            const std::string domain = std::to_string(domain_id);
            std::string load_error;
            std::unique_ptr<BackendLease> lease;
            const astra_rcl_ret_t acquired =
                BackendSupply::Instance().Acquire(backend_name, library_path, domain, &load_error, &lease);
            if (acquired != ASTRA_RCL_RET_OK)
            {
                return SetError(acquired, "init_context: " + load_error);
            }

            rmw::Result created = rmw::Result::Ok();
            std::unique_ptr<rmw::Participant> participant;
            try
            {
                created = lease->backend()->CreateParticipant(&participant);
            }
            catch (const std::exception& failure)
            {
                created = rmw::Result::Error(rmw::ErrorCode::kBackendFailure, failure.what());
            }
            if (!created)
            {
                // Give the backend hold back before reporting: the context never came up.
                lease.reset();
                return FromRmwResult(created, "init_context");
            }

            backend_name_ = std::move(backend_name);
            backend_library_path_ = std::move(library_path);
            domain_ = domain;
            lease_ = std::move(lease);
            participant_ = std::move(participant);
            alive_ = true;
            return ASTRA_RCL_RET_OK;
        }

        astra_rcl_ret_t ContextState::Close()
        {
            std::unique_ptr<rmw::Participant> participant;
            std::unique_ptr<BackendLease> lease;
            std::size_t live_nodes = 0;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (!alive_)
                {
                    return ASTRA_RCL_RET_OK;
                }
                if (live_nodes_ > 0)
                {
                    live_nodes = live_nodes_;
                }
                else
                {
                    alive_ = false;
                    participant = std::move(participant_);
                    lease = std::move(lease_);
                }
            }
            if (live_nodes > 0)
            {
                return SetErrorf(ASTRA_RCL_RET_INVALID_STATE,
                                 "shutdown_context: %zu node(s) created by this context are still alive; "
                                 "finish them first (the context was left initialized)",
                                 live_nodes);
            }
            // Destructors run without the context lock: a participant teardown may emit a
            // backend diagnostic, which comes back through the LogSink.
            participant.reset();
            lease.reset();
            return ASTRA_RCL_RET_OK;
        }

        rmw::Participant* ContextState::participant() noexcept
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return alive_ ? participant_.get() : nullptr;
        }

        astra_rcl_ret_t ContextState::AddNode(const char* name)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!alive_ || (participant_ == nullptr))
            {
                return SetErrorf(ASTRA_RCL_RET_NOT_INITIALIZED, "node_init: the context is not initialized (node '%s')",
                                 name == nullptr ? "" : name);
            }
            ++live_nodes_;
            return ASTRA_RCL_RET_OK;
        }

        void ContextState::RemoveNode() noexcept
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (live_nodes_ > 0)
            {
                --live_nodes_;
            }
        }

    } // namespace rcl
} // namespace astra

extern "C" {

astra_rcl_ret_t astra_rcl_init_options_init(astra_rcl_init_options_t* options)
{
    return astra::rcl::Guarded("init_options_init",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (options == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "init_options_init: options is null");
                                   }
                                   options->backend_name = ASTRA_RCL_DEFAULT_BACKEND_NAME;
                                   options->backend_library_path = nullptr;
                                   options->domain_id = 0;
                                   return ASTRA_RCL_RET_OK;
                               });
}

astra_rcl_ret_t astra_rcl_init_options_fini(astra_rcl_init_options_t* options)
{
    return astra::rcl::Guarded("init_options_fini",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (options == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "init_options_fini: options is null");
                                   }
                                   options->backend_name = nullptr;
                                   options->backend_library_path = nullptr;
                                   options->domain_id = 0;
                                   return ASTRA_RCL_RET_OK;
                               });
}

astra_rcl_ret_t astra_rcl_init_context(astra_rcl_context_t* context, const astra_rcl_init_options_t* options)
{
    return astra::rcl::Guarded("init_context",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (context == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "init_context: context is null");
                                   }
                                   if (context->impl != nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_ALREADY_INITIALIZED,
                                                                    "init_context: the context is already initialized");
                                   }
                                   auto state = std::make_unique<astra::rcl::ContextState>();
                                   const astra_rcl_ret_t opened = state->Open(options);
                                   if (opened != ASTRA_RCL_RET_OK)
                                   {
                                       return opened;
                                   }
                                   context->impl = state.release();
                                   return ASTRA_RCL_RET_OK;
                               });
}

astra_rcl_ret_t astra_rcl_shutdown_context(astra_rcl_context_t* context)
{
    return astra::rcl::Guarded("shutdown_context",
                               [&]() -> astra_rcl_ret_t
                               {
                                   if (context == nullptr)
                                   {
                                       return astra::rcl::SetErrorf(ASTRA_RCL_RET_INVALID_ARGUMENT,
                                                                    "shutdown_context: context is null");
                                   }
                                   auto* state = astra::rcl::StateOf<astra::rcl::ContextState>(context->impl);
                                   if (state == nullptr)
                                   {
                                       // Idempotent: shutting down a context that is not initialized is a no-op.
                                       return ASTRA_RCL_RET_OK;
                                   }
                                   const astra_rcl_ret_t closed = state->Close();
                                   if (closed != ASTRA_RCL_RET_OK)
                                   {
                                       // The handle stays initialized, so the caller can finish the nodes first.
                                       return closed;
                                   }
                                   context->impl = nullptr;
                                   state->Release();
                                   return ASTRA_RCL_RET_OK;
                               });
}

bool astra_rcl_context_is_valid(const astra_rcl_context_t* context)
{
    return astra::rcl::GuardedBool("context_is_valid",
                                   [&]() { return context != nullptr && context->impl != nullptr; });
}

} // extern "C"
