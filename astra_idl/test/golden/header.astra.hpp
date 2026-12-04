#ifndef HEADER_ASTRA_HPP_
#define HEADER_ASTRA_HPP_
#include <memory>
#include "astra/typesupport/protobuf_type_support.hpp"
#include "header.pb.h"
namespace astra_generated {
extern const char astra_test_idl_v1_Header_type_name[];
extern const char astra_test_idl_v1_Header_schema_hash[];
::astra::typesupport::TypeSupportPtr astra_test_idl_v1_Header_type_support();
}  // namespace astra_generated
namespace astra { namespace test { namespace idl { namespace v1 {
inline ::astra::typesupport::TypeSupportPtr astra_msg_type_support(Header*) {
  return ::astra_generated::astra_test_idl_v1_Header_type_support();
}
} } } }  // namespace astra::test::idl::v1
#endif  // HEADER_ASTRA_HPP_
