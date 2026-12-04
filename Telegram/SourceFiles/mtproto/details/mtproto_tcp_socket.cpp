/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mtproto/details/mtproto_tcp_socket.h"

#include "base/invoke_queued.h"

#include <QtCore/QtEndian>

namespace MTP::details {

TcpSocket::TcpSocket(not_null<QThread*> thread, const QNetworkProxy &proxy)
: AbstractSocket(thread) {
	_socket.moveToThread(thread);
	_socket.setProxy(proxy);
	const auto wrap = [&](auto handler) {
		return [=](auto &&...args) {
			InvokeQueued(this, [=] { handler(args...); });
		};
	};
	using Error = QAbstractSocket::SocketError;
	connect(
		&_socket,
		&QTcpSocket::connected,
		wrap([=] {
			if (!_useRelay) {
				_connected.fire({});
			}
		}));
	connect(
		&_socket,
		&QSslSocket::encrypted,
		wrap([=] {
			if (_useRelay) {
				_relay.encrypted(_socket);
			}
		}));
	connect(
		&_socket,
		&QTcpSocket::disconnected,
		wrap([=] { _disconnected.fire({}); }));
	connect(
		&_socket,
		&QTcpSocket::readyRead,
		wrap([=] { handleReadyRead(); }));
	connect(
		&_socket,
		&QAbstractSocket::errorOccurred,
		wrap([=](Error e) { handleError(e); }));
}

void TcpSocket::connectToHost(const QString &address, int port) {
	if (!_useRelay) {
		_socket.connectToHost(address, port);
	} else if (!_relay.start(_socket, address, port)) {
		InvokeQueued(this, [=] {
			logError(QAbstractSocket::ProxyAuthenticationRequiredError,
				QStringLiteral("Pawgram relay configuration is invalid"));
			_error.fire({});
		});
	}
}

void TcpSocket::handleReadyRead() {
	if (!_useRelay || _relayConnected) {
		_readyRead.fire({});
		return;
	}
	using Result = PawgramRelayHandshake::Result;
	switch (_relay.receive(_socket)) {
	case Result::Pending:
		return;
	case Result::Rejected:
		_socket.abort();
		logError(QAbstractSocket::ProxyAuthenticationRequiredError,
			QStringLiteral("Pawgram relay rejected the connection"));
		_error.fire({});
		return;
	case Result::Connected:
		_relayConnected = true;
		if (_socket.bytesAvailable()) {
			InvokeQueued(this, [=] { handleReadyRead(); });
		}
		_connected.fire({});
		return;
	}
}

bool TcpSocket::isGoodStartNonce(bytes::const_span nonce) {
	Expects(nonce.size() >= 2 * sizeof(uint32));

	const auto bytes = nonce.data();
	const auto zero = gsl::to_integer<uchar>(nonce.front());
	const auto first = qFromUnaligned<uint32>(bytes);
	const auto second = qFromUnaligned<uint32>(bytes + sizeof(uint32));
	const auto reserved01 = 0x000000EFU;
	const auto reserved11 = 0x44414548U;
	const auto reserved12 = 0x54534F50U;
	const auto reserved13 = 0x20544547U;
	const auto reserved14 = 0xEEEEEEEEU;
	const auto reserved15 = 0xDDDDDDDDU;
	const auto reserved16 = 0x02010316U;
	const auto reserved21 = 0x00000000U;
	return (zero != reserved01)
		&& (first != reserved11)
		&& (first != reserved12)
		&& (first != reserved13)
		&& (first != reserved14)
		&& (first != reserved15)
		&& (first != reserved16)
		&& (second != reserved21);
}

void TcpSocket::timedOut() {
}

bool TcpSocket::isConnected() {
	return (!_useRelay || _relayConnected)
		&& (_socket.state() == QAbstractSocket::ConnectedState);
}

bool TcpSocket::hasBytesAvailable() {
	return _socket.bytesAvailable() > 0;
}

int64 TcpSocket::read(bytes::span buffer) {
	return _socket.read(
		reinterpret_cast<char*>(buffer.data()),
		buffer.size());
}

void TcpSocket::write(bytes::const_span prefix, bytes::const_span buffer) {
	Expects(!buffer.empty());

	if (!prefix.empty()) {
		_socket.write(
			reinterpret_cast<const char*>(prefix.data()),
			prefix.size());
	}
	_socket.write(
		reinterpret_cast<const char*>(buffer.data()),
		buffer.size());
}

int32 TcpSocket::debugState() {
	return _socket.state();
}

QString TcpSocket::debugPostfix() const {
	return QString();
}

void TcpSocket::handleError(int errorCode) {
	logError(errorCode, _socket.errorString());
	_error.fire({});
}

} // namespace MTP::details
