/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "mtproto/details/mtproto_abstract_socket.h"
#include "mtproto/details/mtproto_pawgram_relay.h"

#include <QtNetwork/QSslSocket>

namespace MTP::details {

class TcpSocket final : public AbstractSocket {
public:
	TcpSocket(not_null<QThread*> thread, const QNetworkProxy &proxy);

	void connectToHost(const QString &address, int port) override;
	bool isGoodStartNonce(bytes::const_span nonce) override;
	void timedOut() override;
	bool isConnected() override;
	bool hasBytesAvailable() override;
	int64 read(bytes::span buffer) override;
	void write(bytes::const_span prefix, bytes::const_span buffer) override;

	int32 debugState() override;
	QString debugPostfix() const override;

private:
	void handleError(int errorCode);
	void handleReadyRead();

	QSslSocket _socket;
	PawgramRelayHandshake _relay;
	const bool _useRelay = PawgramRelayRequested();
	bool _relayConnected = false;

};

} // namespace MTP::details
