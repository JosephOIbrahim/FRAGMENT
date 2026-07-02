# interop_roundtrip/CMakeLists.txt

# M1: zero-dependency contract check — always builds.
add_executable(hello_check hello_check.cpp)
set_target_properties(hello_check PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

# M2: the interop spike — needs Vulkan.
add_executable(interop_roundtrip main.cpp)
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
  target_compile_options(hello_check PRIVATE /W4)
  target_compile_definitions(interop_roundtrip PRIVATE VK_USE_PLATFORM_WIN32_KHR NOMINMAX)
endif()
set_target_properties(interop_roundtrip PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
