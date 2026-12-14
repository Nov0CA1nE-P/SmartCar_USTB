# 包含交叉编译工具链设置
include(cross.cmake)

cmake_minimum_required(VERSION 3.5)
project(project VERSION 0.1.0 LANGUAGES C CXX)

# CMake versions before 3.8 do not know the C++17 target property value.
if(CMAKE_VERSION VERSION_LESS "3.8")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -std=gnu++17")
else()
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()
# Keep finite-value guards intact; do not enable fast-math.
# LS2K0300 has no LSX/LASX, so keep the toolchain's baseline ISA.
set(RELEASE_FLAGS "-O3 -flto -ffunction-sections -fdata-sections -fvisibility=hidden -fno-math-errno -fno-trapping-math")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${RELEASE_FLAGS} -pthread -Wall")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${RELEASE_FLAGS} -pthread -Wall")
# Use the executable linker flags for CMake 3.5 compatibility.
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -flto -Wl,--gc-sections")
set(CMAKE_BUILD_TYPE "Release")
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE NEVER)

find_package(OpenCV REQUIRED COMPONENTS
    core
    imgproc
    videoio
    imgcodecs
)
message(STATUS "OpenCV found in: ${OpenCV_DIR}")
message(STATUS "OpenCV libraries: ${OpenCV_LIBS}")
message(STATUS "OpenCV includes: ${OpenCV_INCLUDE_DIRS}")

include_directories(${OpenCV_INCLUDE_DIRS})
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/driver/inc)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/app/inc)
include_directories(/home/smartcar/boost)

include_directories(${CMAKE_CURRENT_SOURCE_DIR}/ZF/zf_common)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/ZF/zf_components)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/ZF/zf_device)
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/ZF/zf_driver)

# ncnn 头文件与库（龙邱 lqncnn）
set(NCNN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/ZF/zf_components/lqncnn/ncnn_install)
include_directories(${NCNN_DIR}/include)
include_directories(${NCNN_DIR}/include/ncnn)
link_directories(${NCNN_DIR}/lib)

aux_source_directory(driver/src SRC)
aux_source_directory(app/src SRC)

# Voltage ADC uses the ZF file helpers; PeriodicTimer uses Pit_timer.
# PWM, GPIO, encoder and camera are implemented in driver/src.
set(ZF_SRC
    ZF/zf_driver/zf_driver_adc.cpp
    ZF/zf_driver/zf_driver_file.cpp
    ZF/zf_driver/zf_driver_pit.cpp
)

add_executable(${PROJECT_NAME} ${SRC} ${ZF_SRC})
target_link_libraries(${PROJECT_NAME}
    ${OpenCV_LIBS}
    ncnn
    pthread
    m
)
