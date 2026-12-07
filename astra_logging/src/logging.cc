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
#include "astra/logging/logging.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "astra/logging/detail/format.hpp"
#include "astra/logging/detail/state.hpp"
#include "astra/logging/log_record.hpp"
#include "astra/logging/kind.hpp"
#include "astra/logging/logger.hpp"
#include "astra/logging/sink.hpp"

namespace astra::logging
{
    namespace
    {

        constexpr size_t kMinimumQueueCapacity = 1;

        /// Process-wide logging state.
        ///
        /// Every mutable field is either an atomic or guarded by the mutex named in its
        /// comment, so the dispatch path never holds a lock while a sink runs.
        struct State
        {
            // --- configuration -------------------------------------------------------
            /// False after shutdown(); checked first on every dispatch.
            std::atomic<bool> enabled{true};
            /// Numeric Kind inherited by loggers without an override: the zero value,
            /// Kind::Trace, so a freshly initialized process shows every kind.
            std::atomic<int> default_level{static_cast<int>(Kind::Trace)};
            /// True once the application called set_default_level(); initialize() then
            /// leaves that choice alone instead of re-arming the Trace default.
            std::atomic<bool> default_level_explicit{false};

            /// Guards `sinks` and `auto_console`.
            std::mutex sinks_mutex;
            /// Delivery order == vector order. Copies are snapshots for one dispatch.
            std::vector<std::shared_ptr<Sink>> sinks;
            /// Install a ConsoleSink when the list is empty (true until an application
            /// registers sinks explicitly).
            bool auto_console{true};

            // --- statistics ----------------------------------------------------------
            std::atomic<uint64_t> written{0};
            std::atomic<uint64_t> dropped{0};

            // --- asynchronous backend -------------------------------------------------
            /// True while a backend thread owns `ring`.
            std::atomic<bool> async{false};
            /// Guards every field below and the ring slots.
            std::mutex async_mutex;
            std::condition_variable not_empty;
            std::condition_variable drained;
            /// Bounded ring buffer: ring_capacity slots, ring_head + ring_count indices.
            std::vector<LogRecord> ring;
            size_t ring_capacity{0};
            size_t ring_head{0};
            size_t ring_count{0};
            bool stop{false};
            bool flush_requested{false};
            bool flush_done{true};
            std::thread worker;
        };

        /// The one and only state. Intentionally leaked: a static destructor that logs
        /// (or a sink destroyed later than this object) must still find live state, and
        /// a joinable std::thread member must not be destroyed at exit. See the design
        /// document, §4.5.
        State& state()
        {
            static State* instance = new State();
            return *instance;
        }

        std::vector<std::shared_ptr<Sink>> snapshot_sinks(State& s)
        {
            std::lock_guard<std::mutex> lock(s.sinks_mutex);
            if (s.sinks.empty() && s.auto_console)
            {
                s.sinks.push_back(std::make_shared<ConsoleSink>());
            }
            return s.sinks;
        }

        void flush_sinks(State& s)
        {
            std::vector<std::shared_ptr<Sink>> sinks;
            {
                std::lock_guard<std::mutex> lock(s.sinks_mutex);
                sinks = s.sinks;
            }
            for (const std::shared_ptr<Sink>& sink : sinks)
            {
                sink->flush();
            }
        }

        /// Write one record to every sink of the current snapshot and count it.
        /// No lock is held while a sink runs.
        void write_to_sinks(State& s, const LogRecord& record)
        {
            const std::vector<std::shared_ptr<Sink>> sinks = snapshot_sinks(s);
            for (const std::shared_ptr<Sink>& sink : sinks)
            {
                if (sink)
                {
                    sink->write(record);
                }
            }
            s.written.fetch_add(1, std::memory_order_relaxed);
        }

        /// Push one record onto the bounded ring. False when the queue is full or the
        /// backend is stopping (the caller decides between drop and synchronous write).
        bool enqueue(State& s, const LogRecord& record)
        {
            bool pushed = false;
            {
                std::lock_guard<std::mutex> lock(s.async_mutex);
                if (!s.stop && s.ring_capacity > 0 && s.ring_count < s.ring_capacity)
                {
                    const size_t tail = (s.ring_head + s.ring_count) % s.ring_capacity;
                    s.ring[tail] = record;
                    ++s.ring_count;
                    pushed = true;
                }
            }
            if (pushed)
            {
                s.not_empty.notify_one();
            }
            return pushed;
        }

        /// The single consumer: writes records in FIFO order, serves flush() and exits
        /// only after the ring has been drained.
        void worker_loop(State& s)
        {
            while (true)
            {
                LogRecord record;
                bool have_record = false;
                bool serve_flush = false;
                {
                    std::unique_lock<std::mutex> lock(s.async_mutex);
                    s.not_empty.wait(lock, [&s] { return s.ring_count > 0 || s.stop || s.flush_requested; });
                    if (s.ring_count > 0)
                    {
                        record = std::move(s.ring[s.ring_head]);
                        s.ring[s.ring_head] = LogRecord{};
                        s.ring_head = (s.ring_head + 1) % s.ring_capacity;
                        --s.ring_count;
                        have_record = true;
                    }
                    else if (s.flush_requested)
                    {
                        s.flush_requested = false;
                        serve_flush = true;
                    }
                    else
                    {
                        return; // stop requested and the ring is empty
                    }
                }
                if (have_record)
                {
                    write_to_sinks(s, record);
                }
                else if (serve_flush)
                {
                    flush_sinks(s);
                    std::lock_guard<std::mutex> lock(s.async_mutex);
                    s.flush_done = true;
                    s.drained.notify_all();
                }
            }
        }

        /// Stop the backend thread after draining its queue; no-op in synchronous mode.
        void stop_worker(State& s)
        {
            s.async.store(false, std::memory_order_release);
            {
                std::lock_guard<std::mutex> lock(s.async_mutex);
                s.stop = true;
                s.flush_requested = false;
            }
            s.not_empty.notify_all();
            if (s.worker.joinable())
            {
                s.worker.join();
            }
            {
                std::lock_guard<std::mutex> lock(s.async_mutex);
                s.ring.clear();
                s.ring_capacity = 0;
                s.ring_head = 0;
                s.ring_count = 0;
                s.stop = false;
                s.flush_done = true;
            }
        }

    } // namespace

    namespace detail
    {

        LoggerRegistry& LoggerRegistry::instance()
        {
            // Leaked for the same reason as State: logger names must stay readable from
            // static destructors.
            static LoggerRegistry* registry = new LoggerRegistry();
            return *registry;
        }

        Logger& LoggerRegistry::get_or_create(const std::string& name)
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto existing = loggers_.find(name);
            if (existing != loggers_.end())
            {
                return *existing->second;
            }
            // new + unique_ptr: the private Logger constructor is reachable from this
            // friend, but not from std::make_unique.
            std::unique_ptr<Logger> logger(new Logger(name));
            Logger& reference = *logger;
            loggers_.emplace(name, std::move(logger));
            return reference;
        }

        Kind effective_default_level() { return default_level(); }

        void dispatch(const LogRecord& record)
        {
            State& s = state();
            if (!s.enabled.load(std::memory_order_acquire))
            {
                return;
            }
            if (s.async.load(std::memory_order_acquire))
            {
                if (enqueue(s, record))
                {
                    return;
                }
                if (!s.enabled.load(std::memory_order_relaxed))
                {
                    return;
                }
                if (static_cast<int>(record.kind) < static_cast<int>(Kind::Warn))
                {
                    s.dropped.fetch_add(1, std::memory_order_relaxed);
                    return;
                }
                // WARN and above are never dropped: degrade to a synchronous write.
            }
            write_to_sinks(s, record);
        }

    } // namespace detail

    void initialize()
    {
        State& s = state();
        {
            std::lock_guard<std::mutex> lock(s.sinks_mutex);
            if (s.sinks.empty())
            {
                s.auto_console = true;
            }
        }
        // The default level is decided here, at initialization: Trace (0) unless the
        // application already chose one, which is never discarded.
        if (!s.default_level_explicit.load(std::memory_order_relaxed))
        {
            s.default_level.store(static_cast<int>(Kind::Trace), std::memory_order_relaxed);
        }
        s.enabled.store(true, std::memory_order_release);
        // Settle the ProgressName component here, at start-up: the process name is then
        // resolved exactly once instead of on (and never again after) the first line.
        detail::process_name();
    }

    void shutdown()
    {
        State& s = state();
        s.enabled.store(false, std::memory_order_release);
        stop_worker(s);
        flush_sinks(s);
        {
            std::lock_guard<std::mutex> lock(s.sinks_mutex);
            s.sinks.clear();
            s.auto_console = true;
        }
    }

    void set_default_level(Kind kind)
    {
        State& s = state();
        s.default_level.store(static_cast<int>(kind), std::memory_order_relaxed);
        s.default_level_explicit.store(true, std::memory_order_relaxed);
    }

    Kind default_level() { return static_cast<Kind>(state().default_level.load(std::memory_order_relaxed)); }

    Logger& get_logger(const std::string& name) { return detail::LoggerRegistry::instance().get_or_create(name); }

    void set_sinks(std::vector<std::shared_ptr<Sink>> sinks)
    {
        State& s = state();
        std::lock_guard<std::mutex> lock(s.sinks_mutex);
        s.sinks = std::move(sinks);
        s.auto_console = false;
    }

    void add_sink(std::shared_ptr<Sink> sink)
    {
        if (!sink)
        {
            return;
        }
        State& s = state();
        std::lock_guard<std::mutex> lock(s.sinks_mutex);
        s.sinks.push_back(std::move(sink));
        s.auto_console = false;
    }

    Statistics statistics()
    {
        State& s = state();
        Statistics result;
        result.written = s.written.load(std::memory_order_relaxed);
        result.dropped = s.dropped.load(std::memory_order_relaxed);
        return result;
    }

    void set_async(bool enabled, size_t queue_capacity)
    {
        State& s = state();
        if (!enabled)
        {
            stop_worker(s);
            return;
        }
        const size_t capacity = queue_capacity < kMinimumQueueCapacity ? kMinimumQueueCapacity : queue_capacity;
        stop_worker(s);
        {
            std::lock_guard<std::mutex> lock(s.async_mutex);
            s.ring.assign(capacity, LogRecord{});
            s.ring_capacity = capacity;
            s.ring_head = 0;
            s.ring_count = 0;
            s.stop = false;
            s.flush_requested = false;
            s.flush_done = false;
        }
        s.async.store(true, std::memory_order_release);
        s.worker = std::thread(worker_loop, std::ref(s));
    }

    void flush()
    {
        State& s = state();
        if (s.async.load(std::memory_order_acquire))
        {
            std::unique_lock<std::mutex> lock(s.async_mutex);
            if (s.ring_capacity > 0)
            {
                s.flush_done = false;
                s.flush_requested = true;
                s.not_empty.notify_all();
                s.drained.wait(lock, [&s] { return s.flush_done; });
                return;
            }
        }
        flush_sinks(s);
    }

} // namespace astra::logging
