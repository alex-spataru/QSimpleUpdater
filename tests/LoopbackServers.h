/*
 * Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMessageBox>
#include <QObject>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTimer>

class QDialog;
class QTcpSocket;

/**
 * @brief What the HTTP server answers for one path. A holdAfter that is not negative makes the
 *        server stop after that many bytes of the body and keep the connection open, until
 *        HttpServer::trickle() sends some more and HttpServer::release() the rest: a download
 *        that is caught in mid-flight.
 */
struct HttpResponse {
  int status          = 200;
  qsizetype holdAfter = -1;
  QByteArray body;
  QByteArray authorization;
  QList<QPair<QByteArray, QByteArray>> headers;

  /**
   * @brief Adds a header to the response.
   */
  void addHeader(const QByteArray& name, const QByteArray& value)
  {
    headers.append(qMakePair(name, value));
  }
};

/**
 * @brief One request the HTTP server received.
 */
struct HttpRequest {
  QString path;
  QHash<QByteArray, QByteArray> headers;
};

/**
 * @brief A web server on the loopback interface that serves what a test tells it to, so the
 *        suite needs no network. It answers one request per connection and remembers every
 *        request it saw.
 */
class HttpServer : public QObject {
public:
  explicit HttpServer(QObject* parent = nullptr);

  [[nodiscard]] bool listening() const;
  [[nodiscard]] int hits(const QString& path) const;
  [[nodiscard]] QString url(const QString& path) const;
  [[nodiscard]] QByteArray header(const QString& path, const QByteArray& name) const;

  void release();
  void trickle(qsizetype count);
  void serve(const QString& path, const QByteArray& body);
  void serve(const QString& path, const HttpResponse& response);

private:
  void onConnection();
  void onReadyRead(QTcpSocket* socket);
  void respond(QTcpSocket* socket, const HttpRequest& request);

private:
  QTcpServer m_server;
  QList<HttpRequest> m_requests;
  QHash<QString, HttpResponse> m_routes;
  QHash<QTcpSocket*, QByteArray> m_held;
  QHash<QTcpSocket*, QByteArray> m_buffers;
};

/**
 * @brief An FTP server on the loopback interface that knows just enough of the protocol to
 *        serve files in passive mode. Its switches reproduce the servers a client has to cope
 *        with: no EPSV, no SIZE, a login, a passive reply that names another machine. For a
 *        server that misbehaves, a test replaces the greeting or the answer to any command.
 */
class FtpServer : public QObject {
public:
  explicit FtpServer(QObject* parent = nullptr);

  [[nodiscard]] bool listening() const;
  [[nodiscard]] QStringList commands() const;
  [[nodiscard]] QString url(const QString& path) const;

  void setSizeSupported(bool supported);
  void setGreeting(const QByteArray& greeting);
  void setExtendedPassiveSupported(bool supported);
  void serve(const QString& path, const QByteArray& content);
  void answer(const QByteArray& verb, const QByteArray& text);
  void requireLogin(const QByteArray& user, const QByteArray& password);

private:
  void sendFile();
  void onDataConnection();
  void onControlConnection();
  void onCommand(const QByteArray& line);
  void reply(const QByteArray& text);

private:
  bool m_size;
  bool m_extendedPassive;
  QByteArray m_user;
  QByteArray m_greeting;
  QByteArray m_password;
  QByteArray m_pendingPath;
  QStringList m_commands;
  QTcpServer m_dataServer;
  QTcpServer m_controlServer;
  QTcpSocket* m_data;
  QTcpSocket* m_control;
  QHash<QByteArray, QByteArray> m_files;
  QHash<QByteArray, QByteArray> m_answers;
};

/**
 * @brief Answers the dialogs the library opens, which would otherwise wait for a person. A test
 *        queues the buttons to press, in order; a dialog nobody queued an answer for is
 *        dismissed and counted, and the test fails on that count. A login dialog is filled in,
 *        or cancelled the way a user without an account would.
 */
class DialogRobot : public QObject {
public:
  explicit DialogRobot(QObject* parent = nullptr);

  [[nodiscard]] int logins() const;
  [[nodiscard]] int pending() const;
  [[nodiscard]] int unexpected() const;
  [[nodiscard]] QStringList texts() const;

  void reset();
  void refuseLogin();
  void answer(QMessageBox::StandardButton button);
  void logIn(const QString& user, const QString& password);

private:
  void tick();
  void handleLogin(QDialog* dialog);
  void handleBox(QMessageBox* box);

private:
  int m_logins;
  int m_unexpected;
  bool m_refuseLogin;
  QTimer m_timer;
  QString m_user;
  QString m_password;
  QStringList m_texts;
  QList<QMessageBox::StandardButton> m_answers;
};
