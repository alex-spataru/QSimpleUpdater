#
# Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
#
# SPDX-License-Identifier: MIT
#

#---------------------------------------------------------------------------------------------------
# Test suites
#---------------------------------------------------------------------------------------------------
#
# Three Qt Test executables run under ctest. None needs the network, a display or a person.
#
# tst_versioning:
#   QSimpleUpdater::compareVersions(), one row per rule. Needs no application object.
#
# tst_updater:
#   The public API from end to end, against a web server, an FTP server and plain files, all on
#   the loopback interface (LoopbackServers). The dialogs are answered by a robot and the desktop
#   is replaced by a recorder, so nothing is ever opened on the machine that runs the suite.
#
# tst_transport:
#   The classes a host cannot reach: the trust rules, the FTP parsers, the share matching, the
#   text of the download dialog. It is built from the library's sources and not linked to the
#   library, because a shared QSimpleUpdater does not export them.
#
# ENVIRONMENT:
#   offscreen keeps the suites from needing a display. QSU_ASSERT_NONFATAL makes a debug build
#   take the recovery path of a failed assertion, which is the path a release build ships. Both
#   are also set by the suites' own main(), for a run outside ctest.
#
# RUNTIME_OUTPUT_DIRECTORY (Windows, shared library):
#   Windows has no rpath: a test only finds QSimpleUpdater.dll when both sit in one directory.
#
#---------------------------------------------------------------------------------------------------

find_package(Qt6 REQUIRED COMPONENTS Test)

add_executable(tst_versioning tst_versioning.cpp)
target_link_libraries(tst_versioning PRIVATE QSimpleUpdater Qt6::Test)

add_executable(tst_updater
  tst_updater.cpp
  LoopbackServers.h
  LoopbackServers.cpp
)
target_link_libraries(tst_updater PRIVATE QSimpleUpdater Qt6::Test)

qt_add_resources(QSU_TEST_RCC ${QSU_LIBRARY_RESOURCES})

add_executable(tst_transport
  tst_transport.cpp
  ${QSU_LIBRARY_SOURCES}
  ${QSU_TEST_RCC}
)
target_include_directories(tst_transport PRIVATE
  ${PROJECT_SOURCE_DIR}/include
  ${PROJECT_SOURCE_DIR}/src
)
target_link_libraries(tst_transport PRIVATE
  Qt6::Core
  Qt6::Gui
  Qt6::Network
  Qt6::Widgets
  Qt6::Test
)

if(QSIMPLE_UPDATER_COVERAGE)
  target_compile_options(tst_transport PRIVATE --coverage -O0 -g)
  target_link_options(tst_transport PRIVATE --coverage)
endif()

if(WIN32 AND QSIMPLE_UPDATER_BUILD_SHARED)
  set_target_properties(tst_versioning tst_updater PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY $<TARGET_FILE_DIR:QSimpleUpdater>
  )
endif()

add_test(NAME tst_versioning COMMAND tst_versioning)
add_test(NAME tst_updater COMMAND tst_updater)
add_test(NAME tst_transport COMMAND tst_transport)

set_tests_properties(tst_versioning tst_updater tst_transport PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QSU_ASSERT_NONFATAL=1"
  TIMEOUT 120
)
