cmake_minimum_required(VERSION 3.24)
project(fragment_carwash LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Land executables at the build root so the trusted checks find them at the
# paths they probe (e.g. build/RelWithDebInfo/hello_check.exe). Targets live in
# subdirectories (verify/interop_roundtrip); without this, a multi-config
# generator nests them under build/verify/interop_roundtrip/<config>/ where the
# check's probe list can't see them. Multi-config generators append the
# per-config subdir automatically.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# M1 (hello_check) + M2 (interop spike). No Houdini dependency yet.
add_subdirectory(verify/interop_roundtrip)

# M3+: the CarWashExperimental delegate target gets added here once M2 is
# green. It pulls in the Houdini HDK + USD/Hydra. Kept out until then so the
# feasibility gate stays fast and self-contained.
#
# find_package(Houdini REQUIRED)
# add_subdirectory(src)        # CarWashExternalBuffer, CarWashVulkanAllocator, delegate
# add_subdirectory(src/cop)    # Copernicus HDK ingestion node (NOT COP2_Node)
