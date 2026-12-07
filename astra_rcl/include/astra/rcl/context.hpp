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
#ifndef ASTRA_RCL_CONTEXT_HPP_
#define ASTRA_RCL_CONTEXT_HPP_

/// The process-wide runtime context: backend selection, domain and the rmw
/// participant every entity of the process is created from
/// (docs/design/astra_rcl.md §3.4).

#include "astra/rcl/types.hpp"

#ifdef __cplusplus
extern "C" {
#endif

/// The stable name rcl loads when no backend is named explicitly.
// Fast DDS is the default middleware (docs/03 D20). Cyclone DDS stays fully
// supported and selectable by name; nothing else in rcl depends on the choice.
#define ASTRA_RCL_DEFAULT_BACKEND_NAME "fastrtps"

/// The environment variable that holds the directory of the backend .so files.
#define ASTRA_RCL_BACKEND_LIBRARY_DIR_ENV "ASTRA_RMW_LIBRARY_DIR"

/// Initialization parameters of astra_rcl_init_context().
///
/// Zero-initializing the struct and then calling astra_rcl_init_options_init()
/// gives the documented defaults; every field is copied at init, so nothing
/// needs to outlive the call.
struct astra_rcl_init_options_t
{
    /// Backend plugin name, used as the astra::rmw::BackendRegistry key
    /// ("fastrtps"). Null or empty means ASTRA_RCL_DEFAULT_BACKEND_NAME.
    const char* backend_name;
    /// Explicit plugin library path. When non-null and non-empty it is the ONLY
    /// path tried; when null or empty rcl falls back to
    /// $ASTRA_RCL_BACKEND_LIBRARY_DIR_ENV/libastra_rmw_<backend_name>_cpp.so and
    /// finally to a bare dlopen of libastra_rmw_<backend_name>_cpp.so.
    const char* backend_library_path;
    /// DDS domain id, in [0, 2147483647]. 0 is the default.
    uint32_t domain_id;
};
typedef struct astra_rcl_init_options_t astra_rcl_init_options_t;

/// Fill @p options with the defaults: no explicit library path, backend
/// "cyclonedds", domain 0. Error: null @p options.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_init_options_init(astra_rcl_init_options_t* options);

/// Clear @p options back to the zero value. Idempotent; the strings are borrowed
/// and are never freed by rcl.
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_init_options_fini(astra_rcl_init_options_t* options);

/// The runtime handle. Treat every field as private: the only legal way to
/// create, use and release it is the API of this module.
///
/// A zero-initialized handle is the "not initialized" value. Ownership of the
/// underlying context belongs to the caller: init allocates it, shutdown
/// releases it, and the handle must not be copied.
struct astra_rcl_context_t
{
    void* impl;
};
typedef struct astra_rcl_context_t astra_rcl_context_t;

/// Load the backend, install the LogSink bridge to astra_logging, initialize the
/// backend in BackendOptions::domain and create the participant every node
/// derives from.
///
/// Preconditions: @p context is zero-initialized (or was shut down) and
/// @p options is either null (all defaults) or initialized.
/// Postconditions on success: the backend is initialized, one participant exists
/// and the LogSink of every later backend diagnostic points into astra_logging.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p context), ASTRA_RCL_RET_
/// ALREADY_INITIALIZED, ASTRA_RCL_RET_NOT_FOUND (no backend could be loaded; the
/// error state lists every attempted path with the loader message),
/// ASTRA_RCL_RET_INVALID_STATE (the backend is already initialized in this
/// process with another domain), ASTRA_RCL_RET_BAD_ALLOC, ASTRA_RCL_RET_ERROR
/// (the backend refused Init or CreateParticipant; the error state carries the
/// astra_rmw code and message).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_init_context(astra_rcl_context_t* context,
                                                        const astra_rcl_init_options_t* options);

/// Release the participant and shut the backend down once the last context of
/// the process lets go of it. Idempotent: a second call and a call on a
/// zero-initialized handle are ASTRA_RCL_RET_OK.
///
/// Errors: ASTRA_RCL_RET_INVALID_ARGUMENT (null @p context),
/// ASTRA_RCL_RET_INVALID_STATE (a node is still alive; nothing is released and
/// the handle stays initialized, so the caller can finish the nodes first).
ASTRA_RCL_EXPORT astra_rcl_ret_t astra_rcl_shutdown_context(astra_rcl_context_t* context);

/// True while @p context is initialized. A null pointer is false.
ASTRA_RCL_EXPORT bool astra_rcl_context_is_valid(const astra_rcl_context_t* context);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* ASTRA_RCL_CONTEXT_HPP_ */
