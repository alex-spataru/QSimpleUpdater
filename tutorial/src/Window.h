/*
 * Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <QMainWindow>

namespace Ui {
class Window;
}

class QSimpleUpdater;

/**
 * @brief The tutorial's window: one control per setting of the library and a button that
 *        checks for updates with them.
 */
class Window : public QMainWindow {
  Q_OBJECT

public:
  explicit Window(QWidget* parent = nullptr);
  ~Window() override;

public slots:
  void resetFields();
  void checkForUpdates();
  void updateChangelog(const QString& url);
  void displayAppcast(const QString& url, const QByteArray& reply);

private:
  Ui::Window* m_ui;
  QSimpleUpdater* m_updater;
};
