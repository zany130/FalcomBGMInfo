cmake_minimum_required(VERSION 3.20)
project(FalcomBGMInfoLoaderSmoke LANGUAGES CXX)
add_executable(loader_smoke loader_smoke.cpp)
target_compile_features(loader_smoke PRIVATE cxx_std_17)

add_executable(sky_capture_smoke sky_capture_smoke.cpp)
target_compile_features(sky_capture_smoke PRIVATE cxx_std_17)
target_include_directories(sky_capture_smoke PRIVATE ../src/include)
target_link_libraries(sky_capture_smoke PRIVATE d3d11 dxgi user32)
