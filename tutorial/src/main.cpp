/*
 * Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
 *
 * SPDX-License-Identifier: MIT
 */

#include <QApplication>

#include "Window.h"

/**
 * @brief Names the application and its version, which the library reads as the installed
 *        version unless told otherwise, and shows the window.
 */
int main(int argc, char** argv)
{
  QApplication app(argc, argv);
  QCoreApplication::setApplicationVersion(QStringLiteral("1.0"));
  QCoreApplication::setApplicationName(QStringLiteral("Bob's Badass App"));

  Window window;
  window.show();

  return QCoreApplication::exec();
}
