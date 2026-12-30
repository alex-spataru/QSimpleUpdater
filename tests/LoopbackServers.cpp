/*
 * Copyright (c) 2014-2026 Alex Spataru <alex_spataru@outlook.com>
 *
 * SPDX-License-Identifier: MIT
 */

#include "LoopbackServers.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDialog>
#include <QHostAddress>
#include <QLineEdit>
#include <QTcpSocket>
#include <utility>

static constexpr int kRobotIntervalMs = 10;

//--------------------------------------------------------------------------------------------------
// HTTP server
//--------------------------------------------------------------------------------------------------

/**
 * @brief Returns the reason phrase that goes with a status code the suite uses.
 */
static QByteArray reasonPhrase(const int status)
{
  if (status == 200)
    return "OK";

  if (status == 302)
    return "Found";

  if (status == 401)
    return "Unauthorized";

  return status == 404 ? "Not Found" : "Error";
}

/**
 * @brief Starts listening on a free loopback port.
 */
HttpServer::HttpServer(QObject* parent) : QObject(parent)
{
  connect(&m_server, &QTcpServer::newConnection, this, &HttpServer::onConnection);
  m_server.listen(QHostAddress::LocalHost);
}

/**
 * @brief Returns true when the server got its port.
 */
bool HttpServer::listening() const
{
  return m_server.isListening();
}

/**
 * @brief Returns how often a path was requested.
 */
int HttpServer::hits(const QString& path) const
{
  int count = 0;
  for (const HttpRequest& request : m_requests)
    if (request.path == path)
      ++count;

  return count;
}

/**
 * @brief Returns the URL of a path on this server.
 */
QString HttpServer::url(const QString& path) const
{
  return QStringLiteral("http://127.0.0.1:%1%2").arg(m_server.serverPort()).arg(path);
}

/**
 * @brief Returns a header of the last request for a path, by its lower-case name.
 */
QByteArray HttpServer::header(const QString& path, const QByteArray& name) const
{
  QByteArray value;
  for (const HttpRequest& request : m_requests)
    if (request.path == path)
      value = request.headers.value(name);

  return value;
}

/**
 * @brief Serves a body with status 200 under a path.
 */
void HttpServer::serve(const QString& path, const QByteArray& body)
{
  HttpResponse response;
  response.body = body;
  m_routes.insert(path, response);
}

/**
 * @brief Serves a full response under a path.
 */
void HttpServer::serve(const QString& path, const HttpResponse& response)
{
  m_routes.insert(path, response);
}

/**
 * @brief Sends a few more bytes of every response that is held back, and keeps holding it. A
 *        client that reports progress at intervals only notices bytes that arrive later.
 */
void HttpServer::trickle(const qsizetype count)
{
  for (auto it = m_held.begin(); it != m_held.end(); ++it) {
    it.key()->write(it.value().left(count));
    it.value() = it.value().mid(count);
  }
}

/**
 * @brief Sends the rest of every response that was held back, and ends those connections.
 */
void HttpServer::release()
{
  const QHash<QTcpSocket*, QByteArray> held = m_held;
  m_held.clear();

  for (auto it = held.constBegin(); it != held.constEnd(); ++it) {
    it.key()->write(it.value());
    it.key()->disconnectFromHost();
  }
}

/**
 * @brief Takes every waiting connection and reads its request as it arrives.
 */
void HttpServer::onConnection()
{
  while (m_server.hasPendingConnections()) {
    QTcpSocket* socket = m_server.nextPendingConnection();
    connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
    connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
      m_held.remove(socket);
      m_buffers.remove(socket);
      socket->deleteLater();
    });
  }
}

/**
 * @brief Collects a request until its header block is complete, then parses and answers it.
 */
void HttpServer::onReadyRead(QTcpSocket* socket)
{
  QByteArray& buffer = m_buffers[socket];
  buffer.append(socket->readAll());

  const qsizetype end = buffer.indexOf("\r\n\r\n");
  if (end < 0)
    return;

  const QList<QByteArray> lines = buffer.left(end).split('\n');
  const QList<QByteArray> first = lines.value(0).trimmed().split(' ');

  HttpRequest request;
  request.path = QString::fromUtf8(first.value(1)).section(QLatin1Char('?'), 0, 0);
  for (int i = 1; i < lines.size(); ++i) {
    const QByteArray line = lines.at(i).trimmed();
    const qsizetype colon = line.indexOf(':');
    if (colon > 0)
      request.headers.insert(line.left(colon).toLower(), line.mid(colon + 1).trimmed());
  }

  buffer.clear();
  m_requests.append(request);
  respond(socket, request);
}

/**
 * @brief Writes the response for a request and closes the connection: 404 for an unknown
 *        path, 401 with a Basic challenge when the path wants credentials it did not get.
 */
void HttpServer::respond(QTcpSocket* socket, const HttpRequest& request)
{
  HttpResponse response;
  response.status = 404;
  if (m_routes.contains(request.path))
    response = m_routes.value(request.path);

  const QByteArray expected = "Basic " + response.authorization.toBase64();
  if (!response.authorization.isEmpty() && request.headers.value("authorization") != expected) {
    response        = HttpResponse();
    response.status = 401;
    response.addHeader("WWW-Authenticate", "Basic realm=\"QSimpleUpdater tests\"");
  }

  QByteArray out = "HTTP/1.1 " + QByteArray::number(response.status) + ' '
                 + reasonPhrase(response.status) + "\r\n";
  out += "Content-Length: " + QByteArray::number(response.body.size()) + "\r\n";
  out += "Connection: close\r\n";
  for (const auto& header : std::as_const(response.headers))
    out += header.first + ": " + header.second + "\r\n";

  if (response.holdAfter >= 0) {
    socket->write(out + "\r\n" + response.body.left(response.holdAfter));
    m_held.insert(socket, response.body.mid(response.holdAfter));
    return;
  }

  socket->write(out + "\r\n" + response.body);
  socket->disconnectFromHost();
}

//--------------------------------------------------------------------------------------------------
// FTP server
//--------------------------------------------------------------------------------------------------

/**
 * @brief Starts listening for control and for data connections on free loopback ports.
 */
FtpServer::FtpServer(QObject* parent)
  : QObject(parent)
  , m_size(true)
  , m_extendedPassive(true)
  , m_greeting("220-Loopback FTP\r\n220 Ready\r\n")
  , m_data(nullptr)
  , m_control(nullptr)
{
  connect(&m_dataServer, &QTcpServer::newConnection, this, &FtpServer::onDataConnection);
  connect(&m_controlServer, &QTcpServer::newConnection, this, &FtpServer::onControlConnection);
  m_dataServer.listen(QHostAddress::LocalHost);
  m_controlServer.listen(QHostAddress::LocalHost);
}

/**
 * @brief Returns true when the server got both of its ports.
 */
bool FtpServer::listening() const
{
  return m_controlServer.isListening() && m_dataServer.isListening();
}

/**
 * @brief Returns every command the server received, in order.
 */
QStringList FtpServer::commands() const
{
  return m_commands;
}

/**
 * @brief Returns the URL of a path on this server.
 */
QString FtpServer::url(const QString& path) const
{
  return QStringLiteral("ftp://127.0.0.1:%1%2").arg(m_controlServer.serverPort()).arg(path);
}

/**
 * @brief Sets whether the server answers SIZE.
 */
void FtpServer::setSizeSupported(const bool supported)
{
  m_size = supported;
}

/**
 * @brief Sets whether the server answers EPSV. Without it only PASV works, and its reply names
 *        an address that is not this machine's.
 */
void FtpServer::setExtendedPassiveSupported(const bool supported)
{
  m_extendedPassive = supported;
}

/**
 * @brief Replaces what the server says to a client that connects. The bytes are sent as they
 *        are, line ends included, so a test can send a greeting that never ends.
 */
void FtpServer::setGreeting(const QByteArray& greeting)
{
  m_greeting = greeting;
}

/**
 * @brief Replaces the answer to one command, whatever its argument.
 */
void FtpServer::answer(const QByteArray& verb, const QByteArray& text)
{
  m_answers.insert(verb, text);
}

/**
 * @brief Serves a file under a path.
 */
void FtpServer::serve(const QString& path, const QByteArray& content)
{
  m_files.insert(path.toUtf8(), content);
}

/**
 * @brief Makes the server refuse everyone but this user.
 */
void FtpServer::requireLogin(const QByteArray& user, const QByteArray& password)
{
  m_user     = user;
  m_password = password;
}

/**
 * @brief Greets a client, with a multi-line reply unless a test chose another greeting, and
 *        reads its commands line by line.
 */
void FtpServer::onControlConnection()
{
  m_control = m_controlServer.nextPendingConnection();
  m_data    = nullptr;
  m_pendingPath.clear();

  QTcpSocket* control = m_control;
  connect(control, &QTcpSocket::disconnected, control, &QObject::deleteLater);
  connect(control, &QTcpSocket::readyRead, this, [this, control] {
    while (control == m_control && control->canReadLine())
      onCommand(control->readLine().trimmed());
  });

  m_control->write(m_greeting);
}

/**
 * @brief Takes the data connection of the client and sends the file if RETR came first.
 */
void FtpServer::onDataConnection()
{
  m_data = m_dataServer.nextPendingConnection();
  connect(m_data, &QTcpSocket::disconnected, m_data, &QObject::deleteLater);
  sendFile();
}

/**
 * @brief Writes one reply on the control connection.
 */
void FtpServer::reply(const QByteArray& text)
{
  if (m_control)
    m_control->write(text + "\r\n");
}

/**
 * @brief Answers one command.
 */
void FtpServer::onCommand(const QByteArray& line)
{
  m_commands.append(QString::fromUtf8(line));

  const qsizetype space     = line.indexOf(' ');
  const QByteArray verb     = (space < 0 ? line : line.left(space)).toUpper();
  const QByteArray argument = space < 0 ? QByteArray() : line.mid(space + 1);
  const int port            = m_dataServer.serverPort();

  if (m_answers.contains(verb))
    reply(m_answers.value(verb));
  else if (verb == "USER")
    reply(m_user.isEmpty() ? "230 Welcome" : "331 Password required");
  else if (verb == "PASS")
    reply(argument == m_password ? "230 Welcome" : "530 Login incorrect");
  else if (verb == "TYPE")
    reply("200 Binary");
  else if (verb == "SIZE" && m_size && m_files.contains(argument))
    reply("213 " + QByteArray::number(m_files.value(argument).size()));
  else if (verb == "EPSV" && m_extendedPassive)
    reply("229 Entering Extended Passive Mode (|||" + QByteArray::number(port) + "|)");
  else if (verb == "PASV")
    reply("227 Entering Passive Mode (10,0,0,1," + QByteArray::number(port / 256) + ','
          + QByteArray::number(port % 256) + ')');
  else if (verb == "RETR" && m_files.contains(argument)) {
    m_pendingPath = argument;
    reply("150 Opening data connection");
    sendFile();
  }

  else if (verb == "QUIT")
    reply("221 Bye");
  else
    reply("550 Not available");
}

/**
 * @brief Sends the requested file once both the request and the data connection are there;
 *        they arrive in either order.
 */
void FtpServer::sendFile()
{
  if (!m_data || m_pendingPath.isEmpty())
    return;

  m_data->write(m_files.value(m_pendingPath));
  m_data->disconnectFromHost();
  m_data = nullptr;
  m_pendingPath.clear();
  reply("226 Transfer complete");
}

//--------------------------------------------------------------------------------------------------
// Dialog robot
//--------------------------------------------------------------------------------------------------

/**
 * @brief Starts looking for open dialogs, which it keeps doing inside the event loop a modal
 *        dialog runs.
 */
DialogRobot::DialogRobot(QObject* parent)
  : QObject(parent), m_logins(0), m_unexpected(0), m_refuseLogin(false)
{
  connect(&m_timer, &QTimer::timeout, this, &DialogRobot::tick);
  m_timer.start(kRobotIntervalMs);
}

/**
 * @brief Returns how many login dialogs were filled in.
 */
int DialogRobot::logins() const
{
  return m_logins;
}

/**
 * @brief Returns how many queued answers no dialog asked for.
 */
int DialogRobot::pending() const
{
  return static_cast<int>(m_answers.size());
}

/**
 * @brief Returns how many dialogs opened that the test did not expect.
 */
int DialogRobot::unexpected() const
{
  return m_unexpected;
}

/**
 * @brief Returns the text of every message box that was answered.
 */
QStringList DialogRobot::texts() const
{
  return m_texts;
}

/**
 * @brief Forgets everything, for the next test.
 */
void DialogRobot::reset()
{
  m_logins      = 0;
  m_unexpected  = 0;
  m_refuseLogin = false;
  m_user.clear();
  m_password.clear();
  m_texts.clear();
  m_answers.clear();
}

/**
 * @brief Makes the robot cancel the next login dialog, which is then expected.
 */
void DialogRobot::refuseLogin()
{
  m_refuseLogin = true;
}

/**
 * @brief Queues the button to press in the next message box.
 */
void DialogRobot::answer(const QMessageBox::StandardButton button)
{
  m_answers.append(button);
}

/**
 * @brief Sets what to type into a login dialog. Without it a login dialog is unexpected.
 */
void DialogRobot::logIn(const QString& user, const QString& password)
{
  m_user     = user;
  m_password = password;
}

/**
 * @brief Handles the first visible dialog, one per tick.
 */
void DialogRobot::tick()
{
  const QWidgetList widgets = QApplication::topLevelWidgets();
  for (QWidget* widget : widgets) {
    if (!widget->isVisible())
      continue;

    if (auto* box = qobject_cast<QMessageBox*>(widget)) {
      handleBox(box);
      return;
    }

    if (auto* dialog = qobject_cast<QDialog*>(widget)) {
      handleLogin(dialog);
      return;
    }
  }
}

/**
 * @brief Presses the queued button of a message box, or dismisses a box nobody expected.
 */
void DialogRobot::handleBox(QMessageBox* box)
{
  m_texts.append(box->text() + QLatin1Char('\n') + box->informativeText());

  QAbstractButton* button = m_answers.isEmpty() ? nullptr : box->button(m_answers.takeFirst());
  if (!button) {
    ++m_unexpected;
    box->reject();
    return;
  }

  button->click();
}

/**
 * @brief Types the credentials into a login dialog, cancels it when the test asked for that,
 *        or cancels and counts one nobody expected.
 */
void DialogRobot::handleLogin(QDialog* dialog)
{
  if (m_refuseLogin) {
    ++m_logins;
    dialog->reject();
    return;
  }

  auto* user     = dialog->findChild<QLineEdit*>(QStringLiteral("userLE"));
  auto* password = dialog->findChild<QLineEdit*>(QStringLiteral("passwordLE"));
  if (!user || !password || m_user.isEmpty()) {
    ++m_unexpected;
    dialog->reject();
    return;
  }

  ++m_logins;
  user->setText(m_user);
  password->setText(m_password);
  dialog->accept();
}
