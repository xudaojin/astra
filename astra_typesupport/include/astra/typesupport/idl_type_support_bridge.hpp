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
 * @date    2026-12-09
 *****************************************************************************/
#ifndef ASTRA_TYPESUPPORT_IDL_TYPE_SUPPORT_BRIDGE_HPP_
#define ASTRA_TYPESUPPORT_IDL_TYPE_SUPPORT_BRIDGE_HPP_

/// The TypeSupportPtr of a generated IDL type, without the IDL codec
/// (`docs/design/astra_typesupport.md` "IDL -> TypeSupportPtr").
///
/// The seam this header exists for: generated code fills one
/// astra::typesupport::IdlTypeSupportOps table per type in a translation unit that only
/// knows the codec, so the runtime cannot take the codec as a dependency. This header is
/// what a translation unit that only knows TypeSupportHandle includes, and the factory
/// below joins the two through a function pointer table -- in this module's own .cc file,
/// which is the only translation unit that sees the ops table at all. The split is a
/// layering choice: since docs/03-decisions.md D23 the codec template
/// (astra::typesupport::TypeSupport&lt;T&gt;) and the runtime interface
/// (astra::typesupport::TypeSupportHandle) carry distinct names, so both headers may be
/// included by one translation unit (asserted by test/test_type_support_handle_tu.cc).
///
/// Nothing here names the codec: a caller needs the generated header of the type -- which
/// declares the astra_idl_type_support_ops() hook -- and not this module's codec header.

#include <string>

#include "astra/idl/idl_type_support_ops.hpp"
#include "astra/typesupport/type_support.hpp"

namespace astra
{
    namespace typesupport
    {

        /// The TypeSupportHandle of one IDL generated type.
        ///
        /// Wraps @p ops (the table the generated &lt;stem&gt;_type_support.cc defines) in an
        /// implementation of this module's TypeSupportHandle: type_name(), schema_hash(),
        /// serialize(), deserialize() and create_message() forward to it, so a host that
        /// only holds a TypeSupportPtr serializes an IDL sample without knowing the type.
        ///
        /// Returns nullptr and sets the calling thread's rcutils error state when @p ops is
        /// incomplete (a null function pointer) or when its schema_hash() is not 32 lowercase
        /// hexadecimal characters (docs/02-wire-protocol.md §5). A generated table always
        /// satisfies both; a hand written one has to say the same thing, because the schema
        /// hash is the only type-mismatch defence of the wire protocol.
        TypeSupportPtr make_idl_type_support(const IdlTypeSupportOps& ops);

    } // namespace typesupport
} // namespace astra

#endif // ASTRA_TYPESUPPORT_IDL_TYPE_SUPPORT_BRIDGE_HPP_
