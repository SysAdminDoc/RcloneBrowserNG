# libFuzzer targets for the three parsers that read what the app doesn't
# control: rclone's lsjson listing, rclone's JSON log lines and the saved-task
# files. Built with -DENABLE_FUZZING=ON. Each target takes libFuzzer's usual
# arguments, for example a one-minute run from the seed corpus:
#   fuzz_lsjson -max_total_time=60 <new corpus folder> fuzz/corpus/lsjson
# On Windows, the folder holding clang_rt.asan_dynamic-x86_64.dll (MSVC's
# bin/Hostx64/x64) has to be on PATH, along with Qt's bin folder.

if(MSVC)
  set(RB_FUZZ_COMPILE /fsanitize=fuzzer /fsanitize=address)
  set(RB_FUZZ_LINK "")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  set(RB_FUZZ_COMPILE -fsanitize=fuzzer,address,undefined,float-cast-overflow
                      -fno-sanitize-recover=undefined,float-cast-overflow
                      -fno-omit-frame-pointer)
  set(RB_FUZZ_LINK -fsanitize=fuzzer,address,undefined,float-cast-overflow)
else()
  message(FATAL_ERROR
    "ENABLE_FUZZING needs Clang or MSVC: ${CMAKE_CXX_COMPILER_ID} has no "
    "libFuzzer. Configure with -DCMAKE_CXX_COMPILER=clang++.")
endif()

set(RB_SRC "${CMAKE_SOURCE_DIR}/src")

function(rb_fuzz_target name)
  add_executable(${name} ${ARGN})
  set_target_properties(${name} PROPERTIES AUTOUIC OFF AUTORCC OFF)
  target_include_directories(${name} PRIVATE "${RB_SRC}"
                                             "${CMAKE_CURRENT_SOURCE_DIR}")
  target_compile_options(${name} PRIVATE ${RB_FUZZ_COMPILE})
  target_link_options(${name} PRIVATE ${RB_FUZZ_LINK})
  target_link_libraries(${name} Qt${QT_VERSION_MAJOR}::Core
                        Qt${QT_VERSION_MAJOR}::Widgets
                        Qt${QT_VERSION_MAJOR}::Network)
endfunction()

rb_fuzz_target(fuzz_lsjson
  fuzz_lsjson.cpp
  "${RB_SRC}/lsjson_parser.cpp"
  "${RB_SRC}/remote_path.cpp"
)

rb_fuzz_target(fuzz_job_stats
  fuzz_job_stats.cpp
  "${RB_SRC}/job_stats.cpp"
)

rb_fuzz_target(fuzz_task_store
  fuzz_task_store.cpp
  "${RB_SRC}/job_options_store.cpp"
  "${RB_SRC}/job_options.cpp"
  "${RB_SRC}/rclone_number.cpp"
  "${RB_SRC}/bwlimit_timetable.cpp"
  "${RB_SRC}/utils.cpp"
)
if(WIN32)
  target_link_libraries(fuzz_task_store advapi32)
endif()
