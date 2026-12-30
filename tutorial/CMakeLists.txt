#
# Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
#
# SPDX-License-Identifier: MIT
#

#---------------------------------------------------------------------------------------------------
# Tutorial
#---------------------------------------------------------------------------------------------------
#
# A small window with one checkbox per setting of the library, pointed at the definitions file
# in tutorial/definitions. Built with -DQSIMPLE_UPDATER_BUILD_TUTORIAL=ON.
#
#---------------------------------------------------------------------------------------------------

add_executable(QSU_Tutorial WIN32 MACOSX_BUNDLE
  src/Window.ui
  src/Window.h
  src/Window.cpp
  src/main.cpp
)

target_link_libraries(QSU_Tutorial PRIVATE QSimpleUpdater)
