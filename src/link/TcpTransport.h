/*
 * TcpTransport.h - the RadioSSH protocol over TCP/IP.
 *
 * For a HAMNET or a LAN, where an IP path exists between the two stations,
 * and for trying the program without a radio.  The protocol is the same as
 * on AX.25, so is everything above it (and the same rules apply on HAMNET:
 * the clear mode is the one meant for amateur frequencies).
 *
 * This file is part of RadioSSH.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#pragma once

#include "Transport.h"

#include <QHostAddress>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

class TcpTransport : public Transport
{
    Q_OBJECT

public:
    // Outgoing: connects to host:port.
    TcpTransport(const QString &host, quint16 port, QObject *parent = nullptr);
    // Incoming: wraps a socket accepted by TcpListener.
    explicit TcpTransport(QTcpSocket *socket, QObject *parent = nullptr);

    void send(const QByteArray &data) override;
    void close() override;
    void abort() override;
    qint64 pendingBytes() const override;
    QString peerName() const override { return m_peer; }
    QString localName() const override { return m_local; }
    QString kind() const override { return QStringLiteral("TCP"); }

private:
    void wire();
    void onConnected();
    void onReadyRead();
    void onBytesWritten();
    void onDisconnected();
    void onError();

    QTcpSocket *m_socket;
    QString m_peer;
    QString m_local;
    QString m_error;
    QTimer m_connectTimer;
};

class TcpListener : public QObject
{
    Q_OBJECT

public:
    explicit TcpListener(QObject *parent = nullptr);
    bool listen(const QString &address, quint16 port, QString *error = nullptr);
    void stop();
    bool isListening() const { return m_server.isListening(); }
    QString description() const;

signals:
    void incoming(TcpTransport *transport);

private:
    QTcpServer m_server;
};
