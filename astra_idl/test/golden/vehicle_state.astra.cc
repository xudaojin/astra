#include "vehicle_state.astra.hpp"
#include "astra/typesupport/type_registry.hpp"
namespace astra_generated {
const char astra_test_idl_v1_VehicleState_type_name[] = "astra.test.idl.v1.VehicleState";
const char astra_test_idl_v1_VehicleState_schema_hash[] = "6150430f1b0eb20e0d6178940edbe328";
::astra::typesupport::TypeSupportPtr astra_test_idl_v1_VehicleState_type_support() {
  static const ::astra::typesupport::TypeSupportPtr instance =
      std::make_shared<::astra::typesupport::ProtobufTypeSupport<::astra::test::idl::v1::VehicleState>>(
          astra_test_idl_v1_VehicleState_type_name, astra_test_idl_v1_VehicleState_schema_hash);
  return instance;
}
const char astra_test_idl_v1_VehicleState_Wheel_type_name[] = "astra.test.idl.v1.VehicleState.Wheel";
const char astra_test_idl_v1_VehicleState_Wheel_schema_hash[] = "6150430f1b0eb20e0d6178940edbe328";
::astra::typesupport::TypeSupportPtr astra_test_idl_v1_VehicleState_Wheel_type_support() {
  static const ::astra::typesupport::TypeSupportPtr instance =
      std::make_shared<::astra::typesupport::ProtobufTypeSupport<::astra::test::idl::v1::VehicleState::Wheel>>(
          astra_test_idl_v1_VehicleState_Wheel_type_name, astra_test_idl_v1_VehicleState_Wheel_schema_hash);
  return instance;
}
}  // namespace astra_generated
namespace {
[[maybe_unused]] const bool astra_test_idl_v1_VehicleState_registered =
    ::astra::typesupport::register_type_support(
        ::astra_generated::astra_test_idl_v1_VehicleState_type_support());
[[maybe_unused]] const bool astra_test_idl_v1_VehicleState_Wheel_registered =
    ::astra::typesupport::register_type_support(
        ::astra_generated::astra_test_idl_v1_VehicleState_Wheel_type_support());
}  // namespace
