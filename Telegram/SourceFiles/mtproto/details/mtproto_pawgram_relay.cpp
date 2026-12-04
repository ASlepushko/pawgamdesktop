/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mtproto/details/mtproto_pawgram_relay.h"

#include <QtCore/QFile>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QSslCertificate>
#include <QtNetwork/QSslConfiguration>
#include <QtNetwork/QSslSocket>

#include <algorithm>

namespace MTP::details {
namespace {

constexpr auto kRelayHost = "104.156.149.194";
constexpr auto kRelayPort = 19443;

} // namespace

bool PawgramRelayRequested() {
	return qEnvironmentVariableIsSet("PAWGRAM_RELAY_KEY_FILE");
}

bool PawgramRelayHandshake::start(
		QSslSocket &socket,
		const QString &address,
		int port) {
	QFile keyFile(qEnvironmentVariable("PAWGRAM_RELAY_KEY_FILE"));
	if (!keyFile.open(QIODevice::ReadOnly) || keyFile.size() > 80) {
		return false;
	}
	_key = keyFile.read(80).trimmed();
	if (_key.size() != 64 || !std::all_of(_key.begin(), _key.end(), [](char c) {
			return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
		})) {
		return false;
	}

	const auto host = QHostAddress(address);
	if (port <= 0 || port > 65535 || host.isNull()) {
		return false;
	}
	_destination = QByteArray("\5\1\0", 3);
	if (host.protocol() == QAbstractSocket::IPv4Protocol) {
		_destination.append(char(1));
		const auto ip = host.toIPv4Address();
		for (auto shift = 24; shift >= 0; shift -= 8) {
			_destination.append(char(ip >> shift));
		}
	} else if (host.protocol() == QAbstractSocket::IPv6Protocol) {
		_destination.append(char(4));
		const auto ip = host.toIPv6Address();
		_destination.append(reinterpret_cast<const char*>(ip.c), 16);
	} else {
		return false;
	}
	_destination.append(char(port >> 8));
	_destination.append(char(port));

	const auto ca = QSslCertificate::fromPath(
		QStringLiteral(":/gui/pawgram_route_ca.pem"));
	if (ca.size() != 1) {
		return false;
	}
	auto tls = QSslConfiguration::defaultConfiguration();
	tls.setCaCertificates(ca);
	tls.setProtocol(QSsl::TlsV1_2OrLater);
	tls.setPeerVerifyMode(QSslSocket::VerifyPeer);
	socket.setProxy(QNetworkProxy::NoProxy);
	socket.setSslConfiguration(tls);
	socket.connectToHostEncrypted(QString::fromLatin1(kRelayHost), kRelayPort);
	return true;
}

void PawgramRelayHandshake::encrypted(QSslSocket &socket) {
	socket.write(QByteArray("\5\1\2", 3));
}

PawgramRelayHandshake::Result PawgramRelayHandshake::receive(
		QSslSocket &socket) {
	using Result = PawgramRelayHandshake::Result;
	if (_stage == Stage::Method && socket.bytesAvailable() >= 2) {
		if (socket.read(2) != QByteArray("\5\2", 2)) {
			return Result::Rejected;
		}
		_stage = Stage::Authentication;
		const auto auth = QByteArray("\1\7pawgram\100", 10) + _key;
		socket.write(auth);
		_key.clear();
	}
	if (_stage == Stage::Authentication && socket.bytesAvailable() >= 2) {
		if (socket.read(2) != QByteArray("\1\0", 2)) {
			return Result::Rejected;
		}
		_stage = Stage::Destination;
		socket.write(_destination);
	}
	if (_stage == Stage::Destination && socket.bytesAvailable() >= 10) {
		return (socket.read(10).startsWith(QByteArray("\5\0\0\1", 4)))
			? Result::Connected
			: Result::Rejected;
	}
	return Result::Pending;
}

} // namespace MTP::details
