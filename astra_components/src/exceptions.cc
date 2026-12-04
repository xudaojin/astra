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
#include "astra/components/exceptions.hpp"

namespace astra::components
{

    const char* to_string(ComponentErrorCode code) noexcept
    {
        switch (code)
        {
        case ComponentErrorCode::kInvalidArgument:
            return "kInvalidArgument";
        case ComponentErrorCode::kInvalidTransition:
            return "kInvalidTransition";
        case ComponentErrorCode::kInvalidState:
            return "kInvalidState";
        case ComponentErrorCode::kAlreadyRegistered:
            return "kAlreadyRegistered";
        case ComponentErrorCode::kNotFound:
            return "kNotFound";
        case ComponentErrorCode::kNullComponent:
            return "kNullComponent";
        case ComponentErrorCode::kComponentAlreadyLoaded:
            return "kComponentAlreadyLoaded";
        case ComponentErrorCode::kLibraryLoadFailed:
            return "kLibraryLoadFailed";
        case ComponentErrorCode::kMissingSymbol:
            return "kMissingSymbol";
        case ComponentErrorCode::kAbiMismatch:
            return "kAbiMismatch";
        case ComponentErrorCode::kRegistrationFailed:
            return "kRegistrationFailed";
        case ComponentErrorCode::kInvalidPlugin:
            return "kInvalidPlugin";
        case ComponentErrorCode::kCallbackFailed:
            return "kCallbackFailed";
        }
        return "kUnknown";
    }

    ComponentError::ComponentError(ComponentErrorCode code, const std::string& what) :
        std::runtime_error(what), code_(code)
    {
    }

} // namespace astra::components
