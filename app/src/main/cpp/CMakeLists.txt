cmake_minimum_required(VERSION 3.22.1)
project("native_engine")
add_library(native-lib SHARED 
    src/main/cpp/engine/main.cpp 
    src/main/cpp/vulkan/vulkan_core.cpp 
    src/main/cpp/audio/sfx_engine.cpp)
find_library(log-lib log)
find_library(vulkan-lib vulkan)
target_link_libraries(native-lib ${log-lib} ${vulkan-lib} android)