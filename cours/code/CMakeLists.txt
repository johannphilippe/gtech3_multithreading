# =============================================================================
# Exemples du cours Multithreading (GTECH 3, spécialité moteur)
#
# Visual Studio : File > Open > Folder... sur ce dossier (support CMake natif),
#                 choisir la configuration x64-Release.
# Ligne de commande : cmake -S . -B build && cmake --build build --config Release
#
# Les exemples sont en C++20 standard (std::thread, std::jthread, std::atomic...)
# et compilent sous MSVC, GCC et Clang. Les exemples Win32 ne sont compilés que
# sous Windows.
#
# ThreadSanitizer (GCC/Clang uniquement) :
#   cmake -S . -B build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DMT_TSAN=ON
# =============================================================================
cmake_minimum_required(VERSION 3.20)
project(gtech_multithreading_code CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

option(MT_TSAN "Compiler avec ThreadSanitizer (GCC/Clang)" OFF)

find_package(Threads REQUIRED)

if(MSVC)
    add_compile_options(/W4 /utf-8 /EHsc)
else()
    add_compile_options(-Wall -Wextra)
    if(MT_TSAN)
        add_compile_options(-fsanitize=thread -g)
        add_link_options(-fsanitize=thread)
    endif()
endif()

function(example name)
    add_executable(${name} ${ARGN})
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/common)
    target_link_libraries(${name} PRIVATE Threads::Threads)
endfunction()

# --- 1. Théorie --------------------------------------------------------------------
example(data_race        01_theorie/data_race.cpp)
example(store_buffer     01_theorie/store_buffer.cpp)
example(peterson         01_theorie/peterson.cpp)

# --- 2. Créer des threads ----------------------------------------------------------
example(std_thread_basics 02_threads/std_thread_basics.cpp)
example(jthread_stop      02_threads/jthread_stop.cpp)
example(async_future      02_threads/async_future.cpp)
example(thread_local_demo 02_threads/thread_local_demo.cpp)
if(WIN32)
    example(win32_threads 02_threads/win32_threads.cpp)
endif()

# --- 3. Synchronisation par verrous ------------------------------------------------
example(mutex_counter      03_verrous/mutex_counter.cpp)
example(deadlock           03_verrous/deadlock.cpp)
example(condition_variable 03_verrous/condition_variable.cpp)
example(sync_primitives    03_verrous/sync_primitives.cpp)
example(safe_queue_test    03_verrous/safe_queue_test.cpp)
if(WIN32)
    example(win32_sync 03_verrous/win32_sync.cpp)
endif()

# --- 4. Atomiques et lock-free -----------------------------------------------------
example(message_passing  04_atomiques/message_passing.cpp)
example(spinlock         04_atomiques/spinlock.cpp)
example(false_sharing    04_atomiques/false_sharing.cpp)
example(treiber_stack    04_atomiques/treiber_stack.cpp)

# --- 5. Files SPSC / SPMC ----------------------------------------------------------
example(spsc_test        05_files/spsc_test.cpp)
example(spmc_test        05_files/spmc_test.cpp)
example(work_stealing    05_files/work_stealing_test.cpp)
example(triple_buffer    05_files/triple_buffer_test.cpp)
