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
#ifndef ASTRA_LOGGING_LOGGING_HPP_
#define ASTRA_LOGGING_LOGGING_HPP_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "astra/logging/kind.hpp"
#include "astra/logging/logger.hpp"
#include "astra/logging/sink.hpp"

namespace astra::logging
{

    /// Enable logging and (re)arm the default configuration: the default level is
    /// Kind::Trace (the zero value) unless set_default_level was called, and, when
    /// no sink was ever registered, records go to a ConsoleSink on stderr.
    ///
    /// The default level is Trace on purpose: a freshly initialized process shows
    /// every kind, and an application that wants a quieter default calls
    /// set_default_level() once. initialize() never discards a level or a sink list
    /// the application already configured.
    ///
    /// Idempotent and callable again after shutdown(); it never discards a sink
    /// list or a per-logger level that the application already configured. Call it
    /// once from process start-up (the process-wide state is a function-local
    /// singleton with a constant initializer, so no C++ initialization-order
    /// dependency exists).
    ///
    /// Logging before initialize() is supported: records take the same default
    /// path (console + Trace) instead of crashing.
    void initialize();

    /// Disable logging: stop and join the backend thread (draining its queue),
    /// flush and drop every sink, and reset the sink list to the built-in default.
    /// Safe to call twice and safe to call without a preceding initialize(); after
    /// it returns, further log calls are dropped instead of touching freed state.
    void shutdown();

    /// Set the level inherited by loggers that have no override. Default Trace.
    /// After an explicit call, a later initialize() keeps this value.
    void set_default_level(Kind kind);

    /// The current default level (Trace before any set_default_level call).
    Kind default_level();

    /// Return the process-wide logger called @p name, creating it on first use.
    /// Repeated calls with the same name return the same instance; the registry is
    /// mutex-protected and loggers are never destroyed, so the reference is stable.
    Logger& get_logger(const std::string& name);

    /// Replace the whole sink list (order == delivery order). The sinks are shared,
    /// so an in-flight dispatch keeps its snapshot alive; a null entry is ignored.
    /// A list that is explicitly set to empty stays empty: the built-in console
    /// fallback is not re-added.
    void set_sinks(std::vector<std::shared_ptr<Sink>> sinks);

    /// Append one sink to the list (ignored when @p sink is null).
    void add_sink(std::shared_ptr<Sink> sink);

    /// Counters since process start, never reset by shutdown().
    struct Statistics
    {
        /// Records that reached the sinks (including the synchronous fallback path of
        /// an asynchronous logger).
        uint64_t written = 0;
        /// Records discarded because the asynchronous queue was full and the kind was
        /// below Warn (the guaranteed-delivery threshold).
        uint64_t dropped = 0;
    };

    /// Snapshot the counters above. Cheap and lock-free.
    Statistics statistics();

    /// Select the dispatch mode. Synchronous (the default): the calling thread
    /// writes to every sink before returning. Asynchronous: records are enqueued on
    /// a bounded ring buffer of @p queue_capacity slots (0 is clamped to 1) drained
    /// by one backend thread; a full queue drops TRACE/DEBUG (counted in
    /// Statistics::dropped) and falls back to a synchronous write for WARN and above.
    ///
    /// Switching modes stops the previous backend thread after draining its queue.
    /// Not safe to call concurrently with flush()/set_async() itself; safe to call
    /// while other threads log.
    void set_async(bool enabled, size_t queue_capacity = 8192);

    /// In synchronous mode, call flush() on every sink.
    /// In asynchronous mode, block until every record enqueued before the call has
    /// been written and the sinks have been flushed.
    void flush();

} // namespace astra::logging

#endif // ASTRA_LOGGING_LOGGING_HPP_
