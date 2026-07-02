cmake_minimum_required(VERSION 3.24)
project(fragment_carwash LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Land executables at the build root so the trusted checks find them at the
# paths they probe (e.g. build/RelWithDebInfo/interop_roundtrip.exe). Multi-
# config generators append the per-config subdir automatically.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# ----------------------------------------------------------------------------
# WHY THE M2 SOURCE LIVES IN src/ AND NOT verify/interop_roundtrip/main.cpp
# ----------------------------------------------------------------------------
# The trust boundary (orchestrator/verify.ts::restoreTrustedVerify) rm -rf's the
# worktree's verify/ and restores it from the pristine snapshot BEFORE the
# Generator runs AND again before every check. verify/interop_roundtrip/main.cpp
# is therefore permanently the shipped TODO(m2) stub — any edit to it is erased
# and never compiled. So the real interop implementation lives OUTSIDE verify/,
# in src/interop/, which survives the restore. This root CMakeLists.txt (also
# outside verify/) is the stable wiring point: it builds interop_roundtrip from
# the src/ implementation while still consuming the immutable hash_contract.h
# from the trusted verify/ tree. The stub's own subdirectory CMakeLists is
# intentionally not used (it would define a colliding interop_roundtrip target).

# M1: zero-dependency contract self-test. Source is trusted/immutable.
add_executable(hello_check verify/interop_roundtrip/hello_check.cpp)
set_target_properties(hello_check PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
if(MSVC)
  target_compile_options(hello_check PRIVATE /W4)
endif()

# M2: the interop spike — the real implementation, kept out of verify/.
add_executable(interop_roundtrip src/interop/interop_roundtrip.cpp)
# hash_contract.h ships in the trusted verify/ tree (restored, always present).
target_include_directories(interop_roundtrip PRIVATE "${CMAKE_SOURCE_DIR}/verify/interop_roundtrip")
find_package(Vulkan REQUIRED)
target_link_libraries(interop_roundtrip PRIVATE Vulkan::Vulkan)

# CUDA is the AI leg (TensorRT). Optional — the self-test skips it cleanly.
include(CheckLanguage)
check_language(CUDA)
if(CMAKE_CUDA_COMPILER)
  enable_language(CUDA)
  find_package(CUDAToolkit)
  if(CUDAToolkit_FOUND)
    target_link_libraries(interop_roundtrip PRIVATE CUDA::cudart)
    target_compile_definitions(interop_roundtrip PRIVATE HAVE_CUDA=1)
  endif()
endif()

if(MSVC)
  target_compile_options(interop_roundtrip PRIVATE /W4 /Zi)
  target_compile_definitions(interop_roundtrip PRIVATE VK_USE_PLATFORM_WIN32_KHR NOMINMAX)
endif()
set_target_properties(interop_roundtrip PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

# M3+: the CarWashExperimental delegate target gets added here once M2 is
# green. It pulls in the Houdini HDK + USD/Hydra. Kept out until then so the
# feasibility gate stays fast and self-contained.
#
# find_package(Houdini REQUIRED)
# add_subdirectory(src)        # CarWashExternalBuffer, CarWashVulkanAllocator, delegate
# add_subdirectory(src/cop)    # Copernicus HDK ingestion node (NOT COP2_Node)
