#include "header.astra.hpp"
#include "astra/typesupport/type_registry.hpp"
namespace astra_generated {
const char astra_test_idl_v1_Header_type_name[] = "astra.test.idl.v1.Header";
const char astra_test_idl_v1_Header_schema_hash[] = "4b9e61ec8b4c4d3ea07661802a5cb50b";
::astra::typesupport::TypeSupportPtr astra_test_idl_v1_Header_type_support() {
  static const ::astra::typesupport::TypeSupportPtr instance =
      std::make_shared<::astra::typesupport::ProtobufTypeSupport<::astra::test::idl::v1::Header>>(
          astra_test_idl_v1_Header_type_name, astra_test_idl_v1_Header_schema_hash);
  return instance;
}
}  // namespace astra_generated
namespace {
[[maybe_unused]] const bool astra_test_idl_v1_Header_registered =
    ::astra::typesupport::register_type_support(
        ::astra_generated::astra_test_idl_v1_Header_type_support());
}  // namespace
