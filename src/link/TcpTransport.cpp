/*
 * TcpTransport.cpp - the RadioSSH protocol over TCP/IP.
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "TcpTransport.h"

namespace {
constexpr int ConnectTimeoutMs = 30000;
}

TcpTransport::TcpTransport(const QString &host, quint16 port, QObject *parent)
    : Transport(parent), m_socket(new QTcpSocket(this))
{
    m_peer = QStringLiteral("%1:%2").arg(host).arg(port);
    setState(State::Connecting);
    wire();
    m_connectTimer.setSingleShot(true);
    connect(&m_connectTimer, &QTimer::timeout, this, [this] {
        m_error = tr("No answer from %1").arg(m_peer);
        m_socket->abort();
        onDisconnected();
    });
    m_connectTimer.start(ConnectTimeoutMs);
    m_socket->connectToHost(host, port);
}

TcpTransport::TcpTransport(QTcpSocket *socket, QObject *parent)
    : Transport(parent), m_socket(socket)
{
    socket->setParent(this);
    m_peer = QStringLiteral("%1:%2").arg(socket->peerAddress().toString()).arg(socket->peerPort());
    m_local = QStringLiteral("%1:%2").arg(socket->localAddress().toString()).arg(socket->localPort());
    setState(State::Open);
    wire();
}

void TcpTransport::wire()
{
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    connect(m_socket, &QTcpSocket::connected, this, &TcpTransport::onConnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &TcpTransport::onReadyRead);
    connect(m_socket, &QTcpSocket::bytesWritten, this, &TcpTransport::onBytesWritten);
    connect(m_socket, &QTcpSocket::disconnected, this, &TcpTransport::onDisconnected);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &TcpTransport::onError);
}

void TcpTransport::onConnected()
{
    m_connectTimer.stop();
    m_local = QStringLiteral("%1:%2").arg(m_socket->localAddress().toString()).arg(m_socket->localPort());
    setState(State::Open);
    emit opened();
}

void TcpTransport::onReadyRead()
{
    const QByteArray data = m_socket->readAll();
    if (data.isEmpty()) return;
    countReceived(data.size());
    emit received(data);
}

void TcpTransport::onBytesWritten()
{
    if (m_socket->bytesToWrite() == 0) {
        emit drained();
        if (state() == State::Closing) m_socket->disconnectFromHost();
    }
}

void TcpTransport::onError()
{
    if (m_socket->error() == QAbstractSocket::RemoteHostClosedError) return;
    m_error = m_socket->errorString();
    if (state() == State::Connecting) {
        m_connectTimer.stop();
        onDisconnected();
    }
}

void TcpTransport::onDisconnected()
{
    if (state() == State::Closed) return;
    setState(State::Closed);
    m_connectTimer.stop();
    emit closed(m_error.isEmpty() ? tr("Disconnected") : m_error);
}

void TcpTransport::send(const QByteArray &data)
{
    if (state() != State::Open || data.isEmpty()) return;
    m_socket->write(data);
    countSent(data.size());
}

void TcpTransport::close()
{
    if (state() == State::Closed || state() == State::Closing) return;
    if (state() == State::Connecting) {
        abort();
        return;
    }
    setState(State::Closing);
    if (m_socket->bytesToWrite() == 0) m_socket->disconnectFromHost();
}

void TcpTransport::abort()
{
    if (state() == State::Closed) return;
    m_socket->abort();
    onDisconnected();
}

qint64 TcpTransport::pendingBytes() const
{
    return m_socket->bytesToWrite();
}


TcpListener::TcpListener(QObject *parent)
    : QObject(parent)
{
    connect(&m_server, &QTcpServer::newConnection, this, [this] {
        while (QTcpSocket *s = m_server.nextPendingConnection()) {
            emit incoming(new TcpTransport(s, this));
        }
    });
}

bool TcpListener::listen(const QString &address, quint16 port, QString *error)
{
    m_server.close();
    QHostAddress addr;
    if (address.isEmpty() || address == QLatin1String("*") || address == QLatin1String("0.0.0.0")) {
        addr = QHostAddress::Any;
    } else if (!addr.setAddress(address)) {
        if (error) *error = tr("Invalid address %1").arg(address);
        return false;
    }
    if (!m_server.listen(addr, port)) {
        if (error) *error = m_server.errorString();
        return false;
    }
    return true;
}

void TcpListener::stop()
{
    m_server.close();
}

QString TcpListener::description() const
{
    if (!m_server.isListening()) return QString();
    return QStringLiteral("%1:%2").arg(m_server.serverAddress().toString()).arg(m_server.serverPort());
}
