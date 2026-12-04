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
#ifndef ASTRA_RMW_QOS_HPP_
#define ASTRA_RMW_QOS_HPP_

#include <cstdint>
#include <string>

namespace astra
{
    namespace rmw
    {

        /// Delivery guarantee. A reliable publisher with a best-effort subscription is
        /// a QoS incompatibility the backend reports as kQosIncompatible; it must never
        /// be silently downgraded (docs/00-system-architecture.md §8).
        enum class Reliability
        {
            kReliable,
            kBestEffort,
        };

        /// Whether late joining subscribers receive samples published before they
        /// matched.
        enum class Durability
        {
            kVolatile,
            kTransientLocal,
        };

        /// How many samples a writer/reader keeps.
        enum class History
        {
            /// Keep the newest @c Qos::depth samples, dropping the oldest.
            kKeepLast,
            /// Keep every sample, bounded by the backend resource limits.
            kKeepAll,
        };

        /// How the writer proves it is alive.
        enum class Liveliness
        {
            /// The vendor library asserts liveliness automatically.
            kAutomatic,
            /// The writer asserts liveliness per topic through the backend.
            kManualByTopic,
        };

        /// The six QoS dimensions of the Astra user model, mapped one to one onto the
        /// vendor QoS by each backend (docs/02-wire-protocol.md §6).
        ///
        /// Durations are nanoseconds; 0 means "not set" (deadline: do not detect,
        /// lifespan: unlimited, lease: vendor default). A value is only usable after
        /// IsValid() accepted it.
        struct Qos
        {
            Reliability reliability{Reliability::kReliable};
            Durability durability{Durability::kVolatile};
            History history{History::kKeepLast};
            /// Meaningful when history == kKeepLast; must then be at least 1.
            std::uint32_t depth{10};
            /// Maximum expected interval between two samples; 0 disables detection.
            std::int64_t deadline_ns{0};
            /// How long a sample stays valid after publication; 0 means unlimited.
            std::int64_t lifespan_ns{0};
            Liveliness liveliness{Liveliness::kAutomatic};
            /// Lease duration of the liveliness assertion; 0 means vendor default.
            std::int64_t liveliness_lease_ns{0};
        };

        /// Field-by-field equality; defaults compare equal to a default constructed Qos.
        bool operator==(const Qos& lhs, const Qos& rhs);

        /// True when @p qos can be handed to a backend.
        ///
        /// Rejected (false, with the reason written to @p error when it is non-null):
        ///  - history == kKeepLast with depth == 0 (the vendor QoS has no meaning for a
        ///    zero depth history, and the mapping would silently become kKeepAll);
        ///  - a negative deadline_ns, lifespan_ns or liveliness_lease_ns (durations are
        ///    unsigned concepts; a negative value can only be a caller bug).
        ///
        /// Everything else is accepted, including depth == 0 with kKeepAll.
        bool IsValid(const Qos& qos, std::string* error);

    } // namespace rmw
} // namespace astra

#endif // ASTRA_RMW_QOS_HPP_
