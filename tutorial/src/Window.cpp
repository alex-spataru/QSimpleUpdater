/*
 * Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
 *
 * SPDX-License-Identifier: MIT
 */

#include "Window.h"

#include <QSimpleUpdater.h>

#include <QApplication>

#include "ui_Window.h"

static const QString kDefinitionsUrl = QStringLiteral(
  "https://raw.githubusercontent.com/alex-spataru/QSimpleUpdater/master/tutorial/definitions/"
  "updates.json");

//--------------------------------------------------------------------------------------------------
// Constructor & destructor
//--------------------------------------------------------------------------------------------------

/**
 * @brief Builds the window and listens to the two signals the tutorial shows: the end of a
 *        check, and the raw definitions when the application reads them itself.
 */
Window::Window(QWidget* parent)
  : QMainWindow(parent), m_ui(new Ui::Window), m_updater(QSimpleUpdater::getInstance())
{
  m_ui->setupUi(this);
  setWindowTitle(QCoreApplication::applicationName());

  connect(m_updater, &QSimpleUpdater::checkingFinished, this, &Window::updateChangelog);
  connect(m_updater, &QSimpleUpdater::appcastDownloaded, this, &Window::displayAppcast);
  connect(m_ui->resetButton, &QPushButton::clicked, this, &Window::resetFields);
  connect(m_ui->closeButton, &QPushButton::clicked, this, &Window::close);
  connect(m_ui->checkButton, &QPushButton::clicked, this, &Window::checkForUpdates);

  setMinimumSize(minimumSizeHint());
  resize(minimumSizeHint());
  resetFields();
}

/**
 * @brief Frees the form, which is not a QObject and so has no parent to do it.
 */
Window::~Window()
{
  delete m_ui;
}

//--------------------------------------------------------------------------------------------------
// Controls
//--------------------------------------------------------------------------------------------------

/**
 * @brief Puts every control back to the library's defaults, with an installed version old
 *        enough that there is always an update to find.
 */
void Window::resetFields()
{
  m_ui->installedVersion->setText(QStringLiteral("0.1"));
  m_ui->customAppcast->setChecked(false);
  m_ui->enableDownloader->setChecked(true);
  m_ui->showAllNotifcations->setChecked(false);
  m_ui->showUpdateNotifications->setChecked(true);
  m_ui->mandatoryUpdate->setChecked(false);
}

/**
 * @brief Copies the controls into the updater and checks. This is all an application has to
 *        write: a few setters, each with the URL, then checkForUpdates().
 */
void Window::checkForUpdates()
{
  m_updater->setModuleVersion(kDefinitionsUrl, m_ui->installedVersion->text());
  m_updater->setNotifyOnFinish(kDefinitionsUrl, m_ui->showAllNotifcations->isChecked());
  m_updater->setNotifyOnUpdate(kDefinitionsUrl, m_ui->showUpdateNotifications->isChecked());
  m_updater->setUseCustomAppcast(kDefinitionsUrl, m_ui->customAppcast->isChecked());
  m_updater->setDownloaderEnabled(kDefinitionsUrl, m_ui->enableDownloader->isChecked());
  m_updater->setMandatoryUpdate(kDefinitionsUrl, m_ui->mandatoryUpdate->isChecked());
  m_updater->checkForUpdates(kDefinitionsUrl);
}

//--------------------------------------------------------------------------------------------------
// Results
//--------------------------------------------------------------------------------------------------

/**
 * @brief Shows the changelog once a check is over.
 */
void Window::updateChangelog(const QString& url)
{
  if (url == kDefinitionsUrl)
    m_ui->changelogText->setText(m_updater->getChangelog(url));
}

/**
 * @brief Shows the definitions as they were downloaded, which is what an application gets
 *        when it asked to read them itself.
 */
void Window::displayAppcast(const QString& url, const QByteArray& reply)
{
  if (url != kDefinitionsUrl)
    return;

  const QString text =
    QStringLiteral("This is the downloaded appcast: <p><pre>")
    + QString::fromUtf8(reply).toHtmlEscaped()
    + QStringLiteral("</pre></p><p>To keep more information in the appcast, or to use another "
                     "format, call <b>QSimpleUpdater::setUseCustomAppcast()</b>. Your code then "
                     "reads the appcast and the library leaves it alone.</p>");

  m_ui->changelogText->setText(text);
}
