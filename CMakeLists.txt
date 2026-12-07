cmake_minimum_required(VERSION 3.24)
project(fragment_carwash LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# M1 (hello_check) + M2 (interop spike). No Houdini dependency yet.
if(WIN32)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
    option(FRAGMENT_REQUIRE_CUDA "Require the CUDA import leg of the Windows transport" OFF)
    add_subdirectory(src/interop)
    add_executable(hello_check verify/interop_roundtrip/hello_check.cpp)
    add_executable(interop_roundtrip src/interop/interop_roundtrip.cpp)
    target_include_directories(interop_roundtrip PRIVATE verify/interop_roundtrip)
    target_link_libraries(interop_roundtrip PRIVATE fragmentFrameTransport)
else()
    add_subdirectory(verify/interop_roundtrip)
endif()

# M3+: the CarWashExperimental delegate target gets added here once M2 is
# green. It pulls in the Houdini HDK + USD/Hydra. Kept out until then so the
# feasibility gate stays fast and self-contained.
#
# find_package(Houdini REQUIRED)
# add_subdirectory(src)        # CarWashExternalBuffer, CarWashVulkanAllocator, delegate
# add_subdirectory(src/cop)    # Copernicus HDK ingestion node (NOT COP2_Node)
