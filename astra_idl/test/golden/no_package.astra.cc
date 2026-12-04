#include "no_package.astra.hpp"
#include "astra/typesupport/type_registry.hpp"
namespace astra_generated {
const char BareCommand_type_name[] = "BareCommand";
const char BareCommand_schema_hash[] = "18d13f5c2fcfee8d47ba9a5371ed7d53";
::astra::typesupport::TypeSupportPtr BareCommand_type_support() {
  static const ::astra::typesupport::TypeSupportPtr instance =
      std::make_shared<::astra::typesupport::ProtobufTypeSupport<::BareCommand>>(
          BareCommand_type_name, BareCommand_schema_hash);
  return instance;
}
}  // namespace astra_generated
namespace {
[[maybe_unused]] const bool BareCommand_registered =
    ::astra::typesupport::register_type_support(
        ::astra_generated::BareCommand_type_support());
}  // namespace
