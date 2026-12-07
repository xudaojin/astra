# cyclone_dds-config.cmake: the installed CMake package of the vendored Cyclone DDS.
#
# This file is installed verbatim (astra_cyclonedds/cmake/), never generated, and
# contains no absolute paths, so it is relocatable and identical in both places it
# is installed to (the Astra cmake dir and <libdir>/cmake/cyclone_dds).
#
# What it does, and why it is only a forwarding layer: what Astra installs next to
# this file is the *upstream* Cyclone DDS project's own CMake package
# (<libdir>/cmake/CycloneDDS), exported by the nested build. Re-exporting that
# target set under a second name would mean a second export file to keep in sync
# with upstream; forwarding to it cannot drift.
#
# Usage: find_package(cyclone_dds REQUIRED)
#   cyclone_dds::cyclone_dds   headers + library, the target an Astra module links
#   cyclone_dds::ddsc          the same library under the upstream-compatible name
#   cyclone_dds::idlc          the IDL compiler (build time only)

include(CMakeFindDependencyMacro)
find_dependency(CycloneDDS CONFIG)

# The exported targets of a config package are not GLOBAL, so they cannot be
# aliased from here: they are wrapped instead. The wrappers are only created in the
# directory that calls find_package, which is exactly the visibility an imported
# target from a config file has to begin with.
if (NOT TARGET cyclone_dds::ddsc)
    add_library(cyclone_dds::ddsc INTERFACE IMPORTED)
    set_target_properties(cyclone_dds::ddsc PROPERTIES
        INTERFACE_LINK_LIBRARIES CycloneDDS::ddsc)
endif ()

if (NOT TARGET cyclone_dds::cyclone_dds)
    add_library(cyclone_dds::cyclone_dds INTERFACE IMPORTED)
    set_target_properties(cyclone_dds::cyclone_dds PROPERTIES
        INTERFACE_LINK_LIBRARIES cyclone_dds::ddsc)
endif ()

if (NOT TARGET cyclone_dds::idlc AND TARGET CycloneDDS::idlc)
    # The location of an exported executable lives in IMPORTED_LOCATION_<CONFIG>;
    # a plain IMPORTED_LOCATION only exists for a single-config export.
    get_target_property(_cyclone_dds_idlc CycloneDDS::idlc IMPORTED_LOCATION)
    if (NOT _cyclone_dds_idlc)
        get_target_property(_cyclone_dds_configs CycloneDDS::idlc IMPORTED_CONFIGURATIONS)
        foreach (_cyclone_dds_config IN LISTS _cyclone_dds_configs)
            get_target_property(_cyclone_dds_idlc CycloneDDS::idlc
                IMPORTED_LOCATION_${_cyclone_dds_config})
            if (_cyclone_dds_idlc)
                break()
            endif ()
        endforeach ()
        unset(_cyclone_dds_configs)
        unset(_cyclone_dds_config)
    endif ()
    if (NOT _cyclone_dds_idlc)
        message(FATAL_ERROR
            "cyclone_dds: CycloneDDS::idlc was imported without a location")
    endif ()
    add_executable(cyclone_dds::idlc IMPORTED)
    set_target_properties(cyclone_dds::idlc PROPERTIES
        IMPORTED_LOCATION "${_cyclone_dds_idlc}")
    unset(_cyclone_dds_idlc)
endif ()

# Informational only; find_package() fills the first one in from the version file.
set(cyclone_dds_VERSION "${CycloneDDS_VERSION}")
set(cyclone_dds_CYCLONEDDS_VERSION "${CycloneDDS_VERSION}")
