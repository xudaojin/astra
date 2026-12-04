#ifndef NO_PACKAGE_ASTRA_HPP_
#define NO_PACKAGE_ASTRA_HPP_
#include <memory>
#include "astra/typesupport/protobuf_type_support.hpp"
#include "no_package.pb.h"
namespace astra_generated {
extern const char BareCommand_type_name[];
extern const char BareCommand_schema_hash[];
::astra::typesupport::TypeSupportPtr BareCommand_type_support();
}  // namespace astra_generated
inline ::astra::typesupport::TypeSupportPtr astra_msg_type_support(BareCommand*) {
  return ::astra_generated::BareCommand_type_support();
}
#endif  // NO_PACKAGE_ASTRA_HPP_
