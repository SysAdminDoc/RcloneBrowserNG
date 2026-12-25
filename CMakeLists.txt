cmake_minimum_required(VERSION 3.16)

project(rclone-browser)
include(CTest)

option(RCLONE_BROWSER_CLANG_TIDY
  "Run clang-tidy with the rules in .clang-tidy on the app sources while building" OFF)
# On for development and release builds. Packagers building an old tag with a
# newer compiler or Qt turn it off so a new warning doesn't stop the package.
option(RCLONE_BROWSER_WARNINGS_AS_ERRORS
  "Stop the build on any compiler warning" ON)

if(WIN32)
  cmake_policy(SET CMP0020 NEW)
endif()

# Source builds floor at 6.4, which is what the README badge claims and what
# the oldest distro the project supports ships (Ubuntu 24.04 LTS: 6.4.2).
# Release packaging is stricter and separately enforced by
# scripts/validate_qt_version.py; see SECURITY.md.
set(RCLONE_BROWSER_QT_MINIMUM 6.4)
find_package(QT ${RCLONE_BROWSER_QT_MINIMUM} NAMES Qt6 REQUIRED COMPONENTS Core Widgets)
find_package(Qt${QT_VERSION_MAJOR} ${RCLONE_BROWSER_QT_MINIMUM} REQUIRED COMPONENTS Core Widgets Network)
# Only the tests use Qt Test, so a Qt without it still builds the app.
if(BUILD_TESTING)
  find_package(Qt${QT_VERSION_MAJOR} ${RCLONE_BROWSER_QT_MINIMUM} QUIET COMPONENTS Test)
  if(NOT TARGET Qt${QT_VERSION_MAJOR}::Test)
    message(FATAL_ERROR
      "The tests need the Qt Test component (Qt${QT_VERSION_MAJOR}Test), and "
      "this Qt doesn't have it. Install it, or configure with "
      "-DBUILD_TESTING=OFF to build only the app.")
  endif()
endif()
if(Qt${QT_VERSION_MAJOR}_VERSION VERSION_LESS RCLONE_BROWSER_QT_MINIMUM)
  message(FATAL_ERROR
    "Qt ${Qt${QT_VERSION_MAJOR}_VERSION} is too old. Rclone Browser NG needs "
    "Qt ${RCLONE_BROWSER_QT_MINIMUM} or newer; point CMAKE_PREFIX_PATH at a "
    "newer Qt.")
endif()

if(WIN32)
  set_property(GLOBAL PROPERTY USE_FOLDERS OFF)

  add_definitions("-D_UNICODE -DUNICODE -D_SCL_SECURE_NO_DEPRECATE -D_CRT_SECURE_NO_DEPRECATE")

  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} /MP")
  set(CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS} /GF /Gy /GS /GR- /GL /guard:cf")

  set(CMAKE_EXE_LINKER_FLAGS "/INCREMENTAL:NO /NXCOMPAT /DYNAMICBASE")
  set(CMAKE_EXE_LINKER_FLAGS_DEBUG "/DEBUG")
  set(CMAKE_EXE_LINKER_FLAGS_RELEASE "/LTCG /OPT:ICF /OPT:REF /CETCOMPAT /guard:cf")
endif()

# Memory and undefined-behavior checks for local runs of the app and tests.
# MSVC has AddressSanitizer only. On Windows, the folder holding
# clang_rt.asan_dynamic-x86_64.dll (MSVC's bin/Hostx64/x64) has to be on PATH
# to run what this builds.
option(ENABLE_SANITIZERS
  "Build with AddressSanitizer, and UndefinedBehaviorSanitizer on GCC and Clang" OFF)
# The libFuzzer targets in fuzz/. They need Clang or MSVC.
option(ENABLE_FUZZING "Build the libFuzzer targets for the parsers" OFF)
if(ENABLE_SANITIZERS)
  if(MSVC)
    # Symbols, so a report names the line it stopped on.
    add_compile_options(/fsanitize=address /Zi)
    add_link_options(/DEBUG)
  else()
    # float-cast-overflow isn't part of "undefined", and a huge size or
    # duration cast to an integer is the mistake the parsers have made.
    add_compile_options(-fsanitize=address,undefined,float-cast-overflow
                        -fno-sanitize-recover=undefined,float-cast-overflow
                        -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined,float-cast-overflow)
  endif()
endif()

file(READ "VERSION" RCLONE_BROWSER_VERSION)
string(STRIP "${RCLONE_BROWSER_VERSION}" RCLONE_BROWSER_VERSION)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${rclone-browser_BINARY_DIR}/build")

add_subdirectory(src)
if(ENABLE_FUZZING)
  add_subdirectory(fuzz)
endif()

if(BUILD_TESTING)
  set(CMAKE_AUTOMOC ON)

  add_executable(export_list_writer_test
    tests/export_list_writer_test.cpp
    src/export_list_writer.cpp
  )
  target_include_directories(export_list_writer_test PRIVATE src)
  target_link_libraries(export_list_writer_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME export_list_writer_test COMMAND export_list_writer_test)

  add_executable(vfs_upload_state_test
    tests/vfs_upload_state_test.cpp
    src/vfs_upload_state.cpp
  )
  target_include_directories(vfs_upload_state_test PRIVATE src)
  target_link_libraries(vfs_upload_state_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME vfs_upload_state_test COMMAND vfs_upload_state_test)

  add_executable(remote_path_test
    tests/remote_path_test.cpp
    src/remote_path.cpp
  )
  target_include_directories(remote_path_test PRIVATE src)
  target_link_libraries(remote_path_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME remote_path_test COMMAND remote_path_test)

  add_executable(app_log_test
    tests/app_log_test.cpp
    src/app_log.cpp
    src/rclone_capabilities.cpp
    src/utils.cpp
  )
  target_include_directories(app_log_test PRIVATE src)
  target_compile_definitions(app_log_test PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(app_log_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(app_log_test advapi32)
  endif()
  add_test(NAME app_log_test COMMAND app_log_test)
  set_tests_properties(app_log_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(rclone_security_floor_test
    tests/rclone_security_floor_test.cpp
    src/rclone_security_floor.cpp
    src/utils.cpp
  )
  target_include_directories(rclone_security_floor_test PRIVATE src)
  target_link_libraries(rclone_security_floor_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(rclone_security_floor_test advapi32)
  endif()
  add_test(NAME rclone_security_floor_test COMMAND rclone_security_floor_test)

  add_executable(winfsp_floor_test
    tests/winfsp_floor_test.cpp
    src/winfsp_floor.cpp
    src/winfsp_installer.cpp
    src/rclone_installer.cpp
    src/big_uint.cpp
    src/pgp_clearsign.cpp
    src/rclone_security_floor.cpp
    src/utils.cpp
  )
  target_include_directories(winfsp_floor_test PRIVATE src)
  target_link_libraries(winfsp_floor_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(winfsp_floor_test advapi32 wintrust crypt32)
  endif()
  add_test(NAME winfsp_floor_test COMMAND winfsp_floor_test)
  set_tests_properties(winfsp_floor_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(drive_client_id_test
    tests/drive_client_id_test.cpp
    src/drive_client_id.cpp
  )
  target_include_directories(drive_client_id_test PRIVATE src)
  target_link_libraries(drive_client_id_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME drive_client_id_test COMMAND drive_client_id_test)

  add_executable(selection_arguments_test
    tests/selection_arguments_test.cpp
    src/selection_arguments.cpp
  )
  target_include_directories(selection_arguments_test PRIVATE src)
  target_link_libraries(selection_arguments_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME selection_arguments_test COMMAND selection_arguments_test)

  add_executable(shell_quote_test
    tests/shell_quote_test.cpp
    src/shell_quote.cpp
  )
  target_include_directories(shell_quote_test PRIVATE src)
  target_link_libraries(shell_quote_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME shell_quote_test COMMAND shell_quote_test)

  add_executable(sleep_inhibitor_test
    tests/sleep_inhibitor_test.cpp
    src/sleep_inhibitor.cpp
  )
  target_include_directories(sleep_inhibitor_test PRIVATE src)
  target_link_libraries(sleep_inhibitor_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME sleep_inhibitor_test COMMAND sleep_inhibitor_test)

  add_executable(login_item_test
    tests/login_item_test.cpp
    src/login_item.cpp
  )
  target_include_directories(login_item_test PRIVATE src)
  target_link_libraries(login_item_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME login_item_test COMMAND login_item_test)

  add_executable(instance_message_test tests/instance_message_test.cpp)
  target_include_directories(instance_message_test PRIVATE src)
  target_link_libraries(instance_message_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME instance_message_test COMMAND instance_message_test)

  add_executable(exit_code_test
    tests/exit_code_test.cpp
    src/rclone_exit_code.cpp
  )
  target_include_directories(exit_code_test PRIVATE src)
  target_link_libraries(exit_code_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME exit_code_test COMMAND exit_code_test)

  add_executable(filter_pattern_test
    tests/filter_pattern_test.cpp
    src/filter_pattern.cpp
  )
  target_include_directories(filter_pattern_test PRIVATE src tests)
  target_link_libraries(filter_pattern_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME filter_pattern_test COMMAND filter_pattern_test)

  add_executable(bwlimit_timetable_test
    tests/bwlimit_timetable_test.cpp
    src/bwlimit_timetable.cpp
    src/rclone_number.cpp
  )
  target_include_directories(bwlimit_timetable_test PRIVATE src tests)
  target_link_libraries(bwlimit_timetable_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME bwlimit_timetable_test COMMAND bwlimit_timetable_test)

  add_executable(rclone_number_test
    tests/rclone_number_test.cpp
    src/rclone_number.cpp
  )
  target_include_directories(rclone_number_test PRIVATE src tests)
  target_link_libraries(rclone_number_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME rclone_number_test COMMAND rclone_number_test)

  add_executable(rc_sync_request_test
    tests/rc_sync_request_test.cpp
    src/rc_sync_request.cpp
    src/rclone_number.cpp
  )
  target_include_directories(rc_sync_request_test PRIVATE src)
  target_link_libraries(rc_sync_request_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME rc_sync_request_test COMMAND rc_sync_request_test)

  add_executable(rc_delete_batch_test
    tests/rc_delete_batch_test.cpp
    src/rc_delete_batch.cpp
    src/rc_sync_request.cpp
    src/rclone_number.cpp
  )
  target_include_directories(rc_delete_batch_test PRIVATE src)
  target_link_libraries(rc_delete_batch_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME rc_delete_batch_test COMMAND rc_delete_batch_test)

  add_executable(sync_preview_test
    tests/sync_preview_test.cpp
    src/sync_preview.cpp
    src/rclone_number.cpp
  )
  target_include_directories(sync_preview_test PRIVATE src)
  target_link_libraries(sync_preview_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME sync_preview_test COMMAND sync_preview_test)

  add_executable(bisync_conflicts_test
    tests/bisync_conflicts_test.cpp
    src/bisync_conflicts.cpp
  )
  target_include_directories(bisync_conflicts_test PRIVATE src tests)
  target_link_libraries(bisync_conflicts_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME bisync_conflicts_test COMMAND bisync_conflicts_test)

  add_executable(run_report_test
    tests/run_report_test.cpp
    src/run_report.cpp
    src/rc_sync_request.cpp
    src/rclone_number.cpp
    src/job_history.cpp
    src/rclone_capabilities.cpp
    src/utils.cpp
  )
  target_include_directories(run_report_test PRIVATE src tests)
  target_compile_definitions(run_report_test PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(run_report_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(run_report_test advapi32)
  endif()
  add_test(NAME run_report_test COMMAND run_report_test)

  add_executable(remote_list_parser_test
    tests/remote_list_parser_test.cpp
    src/remote_list_parser.cpp
  )
  target_include_directories(remote_list_parser_test PRIVATE src)
  target_link_libraries(remote_list_parser_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME remote_list_parser_test COMMAND remote_list_parser_test)

  add_executable(remote_provider_test
    tests/remote_provider_test.cpp
    src/remote_provider.cpp
  )
  target_include_directories(remote_provider_test PRIVATE src)
  target_link_libraries(remote_provider_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME remote_provider_test COMMAND remote_provider_test)

  add_executable(provider_form_test
    tests/provider_form_test.cpp
    src/provider_form.cpp
    src/remote_provider.cpp
    src/shell_quote.cpp
    src/interface_polish.cpp
  )
  target_include_directories(provider_form_test PRIVATE src)
  target_link_libraries(provider_form_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME provider_form_test COMMAND provider_form_test)
  set_tests_properties(provider_form_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(job_options_store_test
    tests/job_options_store_test.cpp
    src/job_options_store.cpp
    src/job_options.cpp
    src/rclone_number.cpp
    src/bwlimit_timetable.cpp
    src/utils.cpp
  )
  target_include_directories(job_options_store_test PRIVATE src)
  target_link_libraries(job_options_store_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(job_options_store_test advapi32)
  endif()
  add_test(NAME job_options_store_test COMMAND job_options_store_test)

  add_executable(identity_migration_test
    tests/identity_migration_test.cpp
    src/identity_migration.cpp
    src/job_options_store.cpp
    src/job_options.cpp
    src/rclone_number.cpp
    src/bwlimit_timetable.cpp
    src/utils.cpp
  )
  target_include_directories(identity_migration_test PRIVATE src)
  target_link_libraries(identity_migration_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(identity_migration_test advapi32)
  endif()
  add_test(NAME identity_migration_test COMMAND identity_migration_test)

  # Runs the built RcloneBrowserPassword.exe the way rclone does, which only
  # exists on Windows.
  if(WIN32)
    add_executable(password_helper_test
      tests/password_helper_test.cpp
      src/utils.cpp
    )
    target_include_directories(password_helper_test PRIVATE src)
    target_compile_definitions(password_helper_test PRIVATE
      PASSWORD_HELPER_EXE="$<TARGET_FILE:RcloneBrowserPassword>")
    add_dependencies(password_helper_test RcloneBrowserPassword)
    target_link_libraries(password_helper_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test advapi32)
    add_test(NAME password_helper_test COMMAND password_helper_test)
  endif()

  add_executable(job_history_test
    tests/job_history_test.cpp
    src/job_history.cpp
    src/rclone_capabilities.cpp
    src/utils.cpp
  )
  target_include_directories(job_history_test PRIVATE src)
  target_compile_definitions(job_history_test PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(job_history_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(job_history_test advapi32)
  endif()
  add_test(NAME job_history_test COMMAND job_history_test)

  add_executable(folder_compare_test
    tests/folder_compare_test.cpp
    src/folder_compare.cpp
    src/run_report.cpp
    src/rc_sync_request.cpp
    src/rclone_number.cpp
    src/interface_polish.cpp
    src/utils.cpp
  )
  target_include_directories(folder_compare_test PRIVATE src)
  target_link_libraries(folder_compare_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(folder_compare_test advapi32)
  endif()
  add_test(NAME folder_compare_test COMMAND folder_compare_test)

  add_executable(interface_polish_test
    tests/interface_polish_test.cpp
    src/interface_polish.cpp
  )
  target_include_directories(interface_polish_test PRIVATE src)
  target_link_libraries(interface_polish_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME interface_polish_test COMMAND interface_polish_test)

  add_executable(combine_remote_test
    tests/combine_remote_test.cpp
    src/combine_remote.cpp
    src/combine_remote_dialog.cpp
    src/interface_polish.cpp
  )
  target_include_directories(combine_remote_test PRIVATE src tests)
  target_link_libraries(combine_remote_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME combine_remote_test COMMAND combine_remote_test)

  add_executable(mount_backend_test
    tests/mount_backend_test.cpp
    src/mount_backend.cpp
    src/mount_health.cpp
    src/mount_options.cpp
    src/utils.cpp
  )
  target_include_directories(mount_backend_test PRIVATE src)
  target_link_libraries(mount_backend_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME mount_backend_test COMMAND mount_backend_test)

  # Links the shipped decoders. This target used to compile only its own copy
  # of both parsers, so a regression in src/ could not turn it red.
  add_executable(parsing_regression_test
    tests/parsing_regression_test.cpp
    tests/parsing_regression_test.h
    src/lsjson_parser.cpp
    src/job_stats.cpp
    src/remote_path.cpp
  )
  target_include_directories(parsing_regression_test PRIVATE src)
  target_link_libraries(parsing_regression_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME parsing_regression_test COMMAND parsing_regression_test)

  # Stands in for an rclone that's slow to serve, or never does.
  add_executable(sleepy_stub tests/sleepy_stub.cpp)
  set_target_properties(sleepy_stub PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)

  add_executable(rc_route_test
    tests/rc_route_test.cpp
    src/rclone_exit_code.cpp
    src/rclone_rc_engine.cpp
    src/shared_bandwidth.cpp
    src/bwlimit_timetable.cpp
    src/rc_certificate.cpp
    src/rc_sync_request.cpp
    src/run_report.cpp
    src/rclone_number.cpp
    src/rc_delete_batch.cpp
    src/rc_job_result.cpp
    src/job_stats.cpp
    src/rclone_capabilities.cpp
    src/utils.cpp
  )
  add_dependencies(rc_route_test sleepy_stub)
  target_include_directories(rc_route_test PRIVATE src tests)
  target_compile_definitions(rc_route_test PRIVATE
    SLEEPY_STUB_PATH="$<TARGET_FILE:sleepy_stub>"
    RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(rc_route_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(rc_route_test advapi32)
  endif()
  add_test(NAME rc_route_test COMMAND rc_route_test)
  set_tests_properties(rc_route_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)

  add_executable(rc_job_widget_test
    tests/rc_job_widget_test.cpp
    src/rc_job_widget.cpp
    src/bisync_conflicts.cpp
    src/run_report.cpp
    src/run_report_dialog.cpp
    src/shell_quote.cpp
    src/job_widget.ui
    src/adaptive_bandwidth.cpp
    src/adaptive_bandwidth_driver.cpp
    src/app_log.cpp
    src/interface_polish.cpp
    src/job_history.cpp
    src/rclone_exit_code.cpp
    src/rclone_rc_engine.cpp
    src/rc_certificate.cpp
    src/rc_sync_request.cpp
    src/rclone_number.cpp
    src/rc_delete_batch.cpp
    src/rc_job_result.cpp
    src/job_stats.cpp
    src/rclone_capabilities.cpp
    src/utils.cpp
  )
  set_target_properties(rc_job_widget_test PROPERTIES AUTOUIC ON)
  target_include_directories(rc_job_widget_test PRIVATE src tests)
  target_compile_definitions(rc_job_widget_test PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(rc_job_widget_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(rc_job_widget_test advapi32 iphlpapi)
  endif()
  add_test(NAME rc_job_widget_test COMMAND rc_job_widget_test)
  set_tests_properties(rc_job_widget_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)

  add_executable(async_helpers_test
    tests/async_helpers_test.cpp
    src/rclone_rc_engine.cpp
    src/rc_certificate.cpp
    src/rc_sync_request.cpp
    src/run_report.cpp
    src/rclone_number.cpp
    src/rc_delete_batch.cpp
    src/rclone_capabilities.cpp
    src/schedule_manager.cpp
    src/utils.cpp
  )
  add_dependencies(async_helpers_test sleepy_stub)
  target_compile_definitions(async_helpers_test PRIVATE
    SLEEPY_STUB_PATH="$<TARGET_FILE:sleepy_stub>"
    RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_include_directories(async_helpers_test PRIVATE src)
  target_link_libraries(async_helpers_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(async_helpers_test advapi32)
  endif()
  add_test(NAME async_helpers_test COMMAND async_helpers_test)
  set_tests_properties(async_helpers_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)

  add_executable(run_conditions_test
    tests/run_conditions_test.cpp
    src/run_conditions.cpp
  )
  target_include_directories(run_conditions_test PRIVATE src)
  target_link_libraries(run_conditions_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME run_conditions_test COMMAND run_conditions_test)

  # Starts the built app with --run-task, the way a system scheduler does.
  if(WIN32)
    set(RCLONE_BROWSER_APP_TARGET RcloneBrowser)
  else()
    set(RCLONE_BROWSER_APP_TARGET rclone-browser)
  endif()
  add_executable(scheduled_run_test tests/scheduled_run_test.cpp)
  target_link_libraries(scheduled_run_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  target_compile_definitions(scheduled_run_test PRIVATE RCLONE_BROWSER_APP="$<TARGET_FILE:${RCLONE_BROWSER_APP_TARGET}>")
  add_dependencies(scheduled_run_test ${RCLONE_BROWSER_APP_TARGET})
  add_test(NAME scheduled_run_test COMMAND scheduled_run_test)

  add_executable(adaptive_bandwidth_test
    tests/adaptive_bandwidth_test.cpp
    src/adaptive_bandwidth.cpp
    src/adaptive_bandwidth_driver.cpp
    src/app_log.cpp
    src/rclone_rc_engine.cpp
    src/rc_certificate.cpp
    src/rc_sync_request.cpp
    src/run_report.cpp
    src/rclone_number.cpp
    src/rc_delete_batch.cpp
    src/rclone_capabilities.cpp
    src/utils.cpp
  )
  target_include_directories(adaptive_bandwidth_test PRIVATE src tests)
  target_compile_definitions(adaptive_bandwidth_test PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(adaptive_bandwidth_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(adaptive_bandwidth_test advapi32 iphlpapi)
  endif()
  add_test(NAME adaptive_bandwidth_test COMMAND adaptive_bandwidth_test)
  set_tests_properties(adaptive_bandwidth_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)

  add_executable(schedule_golden_test
    tests/schedule_golden_test.cpp
    src/schedule_manager.cpp
  )
  target_include_directories(schedule_golden_test PRIVATE src)
  target_link_libraries(schedule_golden_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME schedule_golden_test COMMAND schedule_golden_test)

  add_executable(staged_transfer_test
    tests/staged_transfer_test.cpp
    src/staged_transfer.cpp
    src/job_options_store.cpp
    src/job_options.cpp
    src/rclone_number.cpp
    src/bwlimit_timetable.cpp
    src/utils.cpp
  )
  target_include_directories(staged_transfer_test PRIVATE src)
  target_link_libraries(staged_transfer_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(staged_transfer_test advapi32)
  endif()
  add_test(NAME staged_transfer_test COMMAND staged_transfer_test)

  add_executable(vss_snapshot_test
    tests/vss_snapshot_test.cpp
    src/vss_snapshot.cpp
  )
  target_include_directories(vss_snapshot_test PRIVATE src)
  target_link_libraries(vss_snapshot_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(vss_snapshot_test advapi32 wbemuuid ole32 oleaut32)
  endif()
  add_test(NAME vss_snapshot_test COMMAND vss_snapshot_test)

  add_executable(pgp_clearsign_test
    tests/pgp_clearsign_test.cpp
    src/big_uint.cpp
    src/pgp_clearsign.cpp
  )
  target_include_directories(pgp_clearsign_test PRIVATE src tests)
  target_link_libraries(pgp_clearsign_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  add_test(NAME pgp_clearsign_test COMMAND pgp_clearsign_test)

  add_executable(rclone_installer_test
    tests/rclone_installer_test.cpp
    src/rclone_installer.cpp
    src/big_uint.cpp
    src/pgp_clearsign.cpp
    src/rclone_security_floor.cpp
    src/utils.cpp
  )
  target_include_directories(rclone_installer_test PRIVATE src tests)
  target_link_libraries(rclone_installer_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(rclone_installer_test advapi32)
  endif()
  add_test(NAME rclone_installer_test COMMAND rclone_installer_test)
  set_tests_properties(rclone_installer_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(app_update_test
    tests/app_update_test.cpp
    src/app_update.cpp
    src/rclone_installer.cpp
    src/big_uint.cpp
    src/pgp_clearsign.cpp
    src/rclone_security_floor.cpp
    src/utils.cpp
  )
  target_include_directories(app_update_test PRIVATE src tests)
  target_link_libraries(app_update_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(app_update_test advapi32)
  endif()
  add_test(NAME app_update_test COMMAND app_update_test)
  set_tests_properties(app_update_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(remote_daemon_test
    tests/remote_daemon_test.cpp
    src/remote_daemon.cpp
    src/remote_preview.cpp
    src/sync_preview.cpp
    src/dry_run_check.cpp
    src/rc_certificate.cpp
    src/remote_list_parser.cpp
    src/job_options_store.cpp
    src/job_options.cpp
    src/rclone_number.cpp
    src/bwlimit_timetable.cpp
    src/rclone_rc_engine.cpp
    src/rc_sync_request.cpp
    src/run_report.cpp
    src/rc_delete_batch.cpp
    src/rclone_capabilities.cpp
    src/utils.cpp
    src/item_model.cpp
    src/icon_cache.cpp
    src/lsjson_parser.cpp
    src/remote_path.cpp
    src/selection_arguments.cpp
  )
  target_include_directories(remote_daemon_test PRIVATE src tests)
  target_compile_definitions(remote_daemon_test PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(remote_daemon_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(remote_daemon_test advapi32)
  elseif(APPLE)
    # icon_cache.cpp asks osx_helper.mm for file type icons on macOS.
    target_sources(remote_daemon_test PRIVATE src/osx_helper.mm)
    find_library(REMOTE_DAEMON_COCOA_LIBRARY Cocoa REQUIRED)
    target_link_libraries(remote_daemon_test ${REMOTE_DAEMON_COCOA_LIBRARY})
  endif()
  add_test(NAME remote_daemon_test COMMAND remote_daemon_test)
  set_tests_properties(remote_daemon_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 300)

  add_executable(backend_features_test
    tests/backend_features_test.cpp
    src/rclone_capabilities.cpp
    src/utils.cpp
  )
  target_include_directories(backend_features_test PRIVATE src)
  target_compile_definitions(backend_features_test PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(backend_features_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(backend_features_test advapi32)
  endif()
  add_test(NAME backend_features_test COMMAND backend_features_test)

  add_executable(dryrun_contract_test
    tests/dryrun_contract_test.cpp
    src/job_options.cpp
    src/rclone_number.cpp
    src/bwlimit_timetable.cpp
    src/job_options_store.cpp
    src/utils.cpp
  )
  target_include_directories(dryrun_contract_test PRIVATE src)
  target_link_libraries(dryrun_contract_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(dryrun_contract_test advapi32)
  endif()
  add_test(NAME dryrun_contract_test COMMAND dryrun_contract_test)

  add_executable(rc_auth_regression_test
    tests/rc_auth_regression_test.cpp
    src/utils.cpp
  )
  target_include_directories(rc_auth_regression_test PRIVATE src)
  # It reads the sources, so it gets their path rather than guessing from
  # wherever ctest runs it.
  target_compile_definitions(rc_auth_regression_test PRIVATE
    RB_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_link_libraries(rc_auth_regression_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(rc_auth_regression_test advapi32)
  endif()
  add_test(NAME rc_auth_regression_test COMMAND rc_auth_regression_test)

  add_executable(serve_args_test
    tests/serve_args_test.cpp
    src/serve_args.cpp
    src/stream_widget.cpp
    src/stream_widget.ui
    src/interface_polish.cpp
    src/utils.cpp
  )
  set_target_properties(serve_args_test PROPERTIES AUTOUIC ON)
  target_include_directories(serve_args_test PRIVATE src)
  target_link_libraries(serve_args_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(serve_args_test advapi32)
  endif()
  add_test(NAME serve_args_test COMMAND serve_args_test)
  set_tests_properties(serve_args_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  add_executable(preferences_layout_test
    tests/preferences_layout_test.cpp
    src/preferences_dialog.cpp
    src/login_item.cpp
    src/rclone_installer.cpp
    src/big_uint.cpp
    src/pgp_clearsign.cpp
    src/rclone_security_floor.cpp
    src/app_log.cpp
    src/filter_pattern.cpp
    src/rclone_capabilities.cpp
    src/preferences_dialog.ui
    src/interface_polish.cpp
    src/mount_options.cpp
    src/utils.cpp
    src/remote_daemon.cpp
    src/rc_sync_request.cpp
    src/rc_certificate.cpp
    src/remote_list_parser.cpp
    src/job_options_store.cpp
    src/job_options.cpp
    src/rclone_number.cpp
    src/bwlimit_timetable.cpp
  )
  # AUTOUIC is enabled directory-scoped in src/; this target compiles the
  # dialog out-of-tree, so it needs uic for preferences_dialog.ui itself.
  set_target_properties(preferences_layout_test PROPERTIES AUTOUIC ON)
  target_include_directories(preferences_layout_test PRIVATE src tests)
  target_compile_definitions(preferences_layout_test PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(preferences_layout_test Qt${QT_VERSION_MAJOR}::Core Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(preferences_layout_test advapi32)
  endif()
  add_test(NAME preferences_layout_test COMMAND preferences_layout_test)

  set(ACCESSIBILITY_SMOKE_SOURCES
    src/pch.cpp
    src/main_window.cpp
    src/remote_widget.cpp
    src/transfer_dialog.cpp
    src/interface_polish.cpp
    src/export_dialog.cpp
    src/export_list_writer.cpp
    src/folder_compare.cpp
    src/bisync_conflicts.cpp
    src/bisync_conflict_dialog.cpp
    src/run_report.cpp
    src/run_report_dialog.cpp
    src/remote_provider.cpp
    src/provider_form.cpp
    src/mount_backend.cpp
    src/mount_health.cpp
    src/mount_options.cpp
    src/rclone_rc_engine.cpp
    src/shared_bandwidth.cpp
    src/rc_certificate.cpp
    src/app_log.cpp
    src/filter_pattern.cpp
    src/bwlimit_timetable.cpp
    src/job_stats.cpp
    src/rc_sync_request.cpp
    src/rc_delete_batch.cpp
    src/lsjson_parser.cpp
    src/rclone_capabilities.cpp
    src/rclone_exit_code.cpp
    src/task_notify.cpp
    src/rclone_security_floor.cpp
    src/winfsp_floor.cpp
    src/winfsp_installer.cpp
    src/app_update.cpp
    src/drive_client_id.cpp
    src/rc_job_result.cpp
    src/rc_job_widget.cpp
    src/adaptive_bandwidth.cpp
    src/adaptive_bandwidth_driver.cpp
    src/remote_list_parser.cpp
    src/remote_path.cpp
    src/selection_arguments.cpp
    src/serve_args.cpp
    src/sync_preview.cpp
    src/dry_run_check.cpp
    src/vfs_upload_state.cpp
    src/progress_dialog.cpp
    src/job_widget.cpp
    src/mount_widget.cpp
    src/shell_quote.cpp
    src/stream_widget.cpp
    src/queue_finished_action.cpp
    src/sleep_inhibitor.cpp
    src/login_item.cpp
    src/preferences_dialog.cpp
    src/icon_cache.cpp
    src/job_history.cpp
    src/item_model.cpp
    src/utils.cpp
    src/job_options.cpp
    src/rclone_number.cpp
    src/job_options_store.cpp
    src/list_of_job_options.cpp
    src/schedule_manager.cpp
    src/schedule_dialog.cpp
    src/run_conditions.cpp
    src/staged_transfer.cpp
    src/vss_snapshot.cpp
    src/rclone_installer.cpp
    src/big_uint.cpp
    src/pgp_clearsign.cpp
    src/remote_daemon.cpp
    src/remote_preview.cpp
    src/cross_remote_search.cpp
    src/combine_remote.cpp
    src/combine_remote_dialog.cpp
    src/main_window.ui
    src/remote_widget.ui
    src/transfer_dialog.ui
    src/export_dialog.ui
    src/progress_dialog.ui
    src/job_widget.ui
    src/mount_widget.ui
    src/stream_widget.ui
    src/preferences_dialog.ui
    src/resources.qrc
  )
  if(APPLE)
    list(APPEND ACCESSIBILITY_SMOKE_SOURCES src/osx_helper.mm)
  endif()
  # The app's sources compiled once for the four targets below, which used to
  # compile every one of them again each. The resources stay with the targets
  # that run AUTORCC.
  set(RB_UI_OBJECT_SOURCES ${ACCESSIBILITY_SMOKE_SOURCES})
  list(REMOVE_ITEM RB_UI_OBJECT_SOURCES src/resources.qrc)
  add_library(rb_ui_objects OBJECT ${RB_UI_OBJECT_SOURCES})
  set_target_properties(rb_ui_objects PROPERTIES AUTOUIC ON
    AUTOGEN_BUILD_DIR ${CMAKE_CURRENT_BINARY_DIR}/rb_ui_objects_autogen)
  get_property(RB_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
  if(RB_MULTI_CONFIG)
    set(RB_UI_HEADERS ${CMAKE_CURRENT_BINARY_DIR}/rb_ui_objects_autogen/include_$<CONFIG>)
  else()
    set(RB_UI_HEADERS ${CMAKE_CURRENT_BINARY_DIR}/rb_ui_objects_autogen/include)
  endif()
  # The ui_*.h headers the app's own headers include come from here.
  target_include_directories(rb_ui_objects PUBLIC src INTERFACE ${RB_UI_HEADERS})
  target_compile_definitions(rb_ui_objects PUBLIC RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(rb_ui_objects PUBLIC Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network)
  # The targets that link rb_ui_objects take its ui_*.h and run no uic of their
  # own. A build tree from before they did still holds their old AUTOUIC copies,
  # which sit ahead of rb_ui_objects' on the include path, so a test compiled
  # against an older dialog than the one constructed (a stack overrun).
  foreach(rb_ui_user accessibility_smoke_test ui_gallery layout_regression_test remotes_list_test)
    file(GLOB rb_stale_ui "${CMAKE_CURRENT_BINARY_DIR}/${rb_ui_user}_autogen/include*/ui_*.h")
    if(rb_stale_ui)
      file(REMOVE ${rb_stale_ui})
    endif()
  endforeach()

  add_executable(accessibility_smoke_test
    tests/accessibility_smoke_test.cpp
  )
  target_link_libraries(accessibility_smoke_test rb_ui_objects)
  set_target_properties(accessibility_smoke_test PROPERTIES AUTOUIC OFF)
  target_include_directories(accessibility_smoke_test PRIVATE src)
  add_executable(rclone_stub tests/rclone_stub.cpp)
  set_target_properties(rclone_stub PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
  add_dependencies(accessibility_smoke_test rclone_stub)
  target_compile_definitions(accessibility_smoke_test PRIVATE
    RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}"
    RCLONE_STUB_PATH="$<TARGET_FILE:rclone_stub>")
  target_link_libraries(accessibility_smoke_test Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(accessibility_smoke_test version advapi32 iphlpapi wbemuuid ole32 oleaut32 wintrust crypt32)
  elseif(APPLE)
    find_library(ACCESSIBILITY_COCOA_LIBRARY Cocoa REQUIRED)
    target_link_libraries(accessibility_smoke_test ${ACCESSIBILITY_COCOA_LIBRARY})
  endif()
  add_test(NAME accessibility_smoke_test COMMAND accessibility_smoke_test)
  set_tests_properties(accessibility_smoke_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  # Renders every screen offscreen to PNGs for design review and the README
  # screenshots. A tool, so it has no add_test.
  add_executable(ui_gallery
    tests/ui_gallery.cpp
    src/resources.qrc
  )
  target_link_libraries(ui_gallery rb_ui_objects)
  # AUTORCC so the remote icons in resources.qrc show up in the captures
  set_target_properties(ui_gallery PROPERTIES AUTOUIC OFF AUTORCC ON)
  target_include_directories(ui_gallery PRIVATE src tests)
  target_compile_definitions(ui_gallery PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(ui_gallery Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network)
  if(WIN32)
    target_link_libraries(ui_gallery version advapi32 iphlpapi wbemuuid ole32 oleaut32 wintrust crypt32)
  elseif(APPLE)
    target_link_libraries(ui_gallery ${ACCESSIBILITY_COCOA_LIBRARY})
  endif()

  add_executable(layout_regression_test
    tests/layout_regression_test.cpp
  )
  target_link_libraries(layout_regression_test rb_ui_objects)
  set_target_properties(layout_regression_test PROPERTIES AUTOUIC OFF)
  target_include_directories(layout_regression_test PRIVATE src tests)
  target_compile_definitions(layout_regression_test PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(layout_regression_test Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(layout_regression_test version advapi32 iphlpapi wbemuuid ole32 oleaut32 wintrust crypt32)
  elseif(APPLE)
    find_library(LAYOUT_REGRESSION_COCOA_LIBRARY Cocoa REQUIRED)
    target_link_libraries(layout_regression_test ${LAYOUT_REGRESSION_COCOA_LIBRARY})
  endif()
  add_test(NAME layout_regression_test COMMAND layout_regression_test)
  set_tests_properties(layout_regression_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  # The progress window's Cancel test runs it from the same folder.
  add_dependencies(layout_regression_test sleepy_stub)

  add_executable(remotes_list_test
    tests/remotes_list_test.cpp
    src/resources.qrc
  )
  target_link_libraries(remotes_list_test rb_ui_objects)
  # AUTORCC so the remote icons in resources.qrc exist under test
  set_target_properties(remotes_list_test PROPERTIES AUTOUIC OFF AUTORCC ON)
  target_include_directories(remotes_list_test PRIVATE src tests)
  target_compile_definitions(remotes_list_test PRIVATE RCLONE_BROWSER_VERSION="${RCLONE_BROWSER_VERSION}")
  target_link_libraries(remotes_list_test Qt${QT_VERSION_MAJOR}::Widgets Qt${QT_VERSION_MAJOR}::Network Qt${QT_VERSION_MAJOR}::Test)
  if(WIN32)
    target_link_libraries(remotes_list_test version advapi32 iphlpapi wbemuuid ole32 oleaut32 wintrust crypt32)
  elseif(APPLE)
    find_library(REMOTES_LIST_COCOA_LIBRARY Cocoa REQUIRED)
    target_link_libraries(remotes_list_test ${REMOTES_LIST_COCOA_LIBRARY})
  endif()
  add_test(NAME remotes_list_test COMMAND remotes_list_test)
  set_tests_properties(remotes_list_test PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 600)

  # --version has to answer on a server with no display, and from a package
  # that only bundles the platform plugin it shows windows with. A platform
  # that doesn't exist stands in for both.
  add_test(NAME app_version_without_display
    COMMAND $<TARGET_FILE:${RCLONE_BROWSER_APP_TARGET}> --version)
  set_tests_properties(app_version_without_display PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=no-such-platform"
    PASS_REGULAR_EXPRESSION "^Rclone Browser NG ${RCLONE_BROWSER_VERSION}"
    TIMEOUT 30)
endif()
