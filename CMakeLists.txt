cmake_minimum_required(VERSION 3.24)
project(fragment_carwash LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# M1 (hello_check) + M2 (interop spike). No Houdini dependency yet.
add_subdirectory(verify/interop_roundtrip)

# M3+: the CarWashExperimental delegate target gets added here once M2 is
# green. It pulls in the Houdini HDK + USD/Hydra. Kept out until then so the
# feasibility gate stays fast and self-contained.
#
# find_package(Houdini REQUIRED)
# add_subdirectory(src)        # CarWashExternalBuffer, CarWashVulkanAllocator, delegate
# add_subdirectory(src/cop)    # Copernicus HDK ingestion node (NOT COP2_Node)
