cmake_minimum_required(VERSION 3.16)

# 项目名/版本；这是 ivltest 的 C++ 重写版（性能换掉 Python+Numba 的预热与单线程瓶颈）
project(ivlsim
    VERSION 1.0.0
    DESCRIPTION "IVL league Monte-Carlo ranking predictor (C++ rewrite of ivl_merged.py)"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# 三个可执行文件，无第三方依赖（RNG、报告、两个面板都自己实现，避免拉库）
#   ivlsim   : 蒙特卡洛模拟 + HTML 报告
#   ivltable : 生成"选择对局"的网页面板，产出 remaining_matches.txt
#   ivlscore : 生成"编辑当前积分"的网页面板，产出 now_score.json
add_executable(ivlsim src/main.cpp)
add_executable(ivltable src/ivltable.cpp)
add_executable(ivlscore src/ivlscore.cpp)

foreach(tgt ivlsim ivltable ivlscore)
    if(MSVC)
        target_compile_options(${tgt} PRIVATE /utf-8 /W4 /EHsc)
        target_compile_options(${tgt} PRIVATE "$<$<CONFIG:Release>:/O2>")
    else()
        target_compile_options(${tgt} PRIVATE -O2 -Wall -Wextra -fno-math-errno)
    endif()

    # 热点循环对向量化敏感；默认按本机 CPU 允许的最高指令集编译（AMD Zen 4 支持 AVX-512）
    # 若需分发到老机器，用 -DIVLSIM_NATIVE=OFF 关掉即可退化为可移植构建。
    option(IVLSIM_NATIVE "Build with -march=native (AVX-512 on Zen4)" ON)
    if(IVLSIM_NATIVE)
        if(MSVC)
            target_compile_options(${tgt} PRIVATE /arch:AVX2)
        else()
            include(CheckCXXCompilerFlag)
            check_cxx_compiler_flag("-march=native" HAS_MARCH_NATIVE)
            if(HAS_MARCH_NATIVE)
                target_compile_options(${tgt} PRIVATE -march=native)
            endif()
        endif()
    endif()

    find_package(Threads REQUIRED)
    target_link_libraries(${tgt} PRIVATE Threads::Threads)
endforeach()

# 提示：CMake 的 MSVC generator 需要在 VS 开发者环境下运行（见同目录 build.bat）
message(STATUS "ivlsim ${PROJECT_VERSION} | compiler=${CMAKE_CXX_COMPILER_ID} | build_type=${CMAKE_BUILD_TYPE}")
