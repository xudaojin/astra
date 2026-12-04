#ifndef VEHICLE_STATE_ASTRA_HPP_
#define VEHICLE_STATE_ASTRA_HPP_
#include <memory>
#include "astra/typesupport/protobuf_type_support.hpp"
#include "vehicle_state.pb.h"
namespace astra_generated {
extern const char astra_test_idl_v1_VehicleState_type_name[];
extern const char astra_test_idl_v1_VehicleState_schema_hash[];
::astra::typesupport::TypeSupportPtr astra_test_idl_v1_VehicleState_type_support();
extern const char astra_test_idl_v1_VehicleState_Wheel_type_name[];
extern const char astra_test_idl_v1_VehicleState_Wheel_schema_hash[];
::astra::typesupport::TypeSupportPtr astra_test_idl_v1_VehicleState_Wheel_type_support();
}  // namespace astra_generated
namespace astra { namespace test { namespace idl { namespace v1 {
inline ::astra::typesupport::TypeSupportPtr astra_msg_type_support(VehicleState*) {
  return ::astra_generated::astra_test_idl_v1_VehicleState_type_support();
}
} } } }  // namespace astra::test::idl::v1
namespace astra { namespace test { namespace idl { namespace v1 {
inline ::astra::typesupport::TypeSupportPtr astra_msg_type_support(VehicleState::Wheel*) {
  return ::astra_generated::astra_test_idl_v1_VehicleState_Wheel_type_support();
}
} } } }  // namespace astra::test::idl::v1
#endif  // VEHICLE_STATE_ASTRA_HPP_
