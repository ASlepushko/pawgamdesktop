/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "mtproto/details/mtproto_pawgram_relay.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRandomGenerator>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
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

QString CredentialPath(const QString &name) {
	const auto data = QStandardPaths::writableLocation(
		QStandardPaths::AppLocalDataLocation);
	return data.isEmpty() ? QString() : (data + '/' + name);
}

QByteArray ReadPrivateFile(const QString &path) {
	QFile file(path);
	return (file.open(QIODevice::ReadOnly) && file.size() <= 128)
		? file.read(128).trimmed()
		: QByteArray();
}

bool IsRelayKey(const QByteArray &key) {
	return key.size() == 64 && std::all_of(key.cbegin(), key.cend(), [](char c) {
		return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
	});
}

bool SavePrivateFile(const QString &name, const QByteArray &data) {
	const auto path = CredentialPath(name);
	if (path.isEmpty()) {
		return false;
	}
	const auto directory = QFileInfo(path).absolutePath();
	if (!QDir().mkpath(directory)) {
		return false;
	}
	QSaveFile file(path);
	return file.open(QIODevice::WriteOnly)
		&& file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
		&& file.write(data) == data.size()
		&& file.commit();
}

} // namespace

bool PawgramRelayRequested() {
	return true;
}

QByteArray ReadPawgramRelayKey() {
	const auto override = qEnvironmentVariable("PAWGRAM_RELAY_KEY_FILE");
	const auto key = ReadPrivateFile(override.isEmpty()
		? CredentialPath(QStringLiteral("relay.key"))
		: override);
	return IsRelayKey(key) ? key : QByteArray();
}

QByteArray ReadOrCreatePawgramPendingKey(const QString &phone) {
	const auto name = QStringLiteral("relay-pending");
	const auto prefix = phone.toLatin1() + '\n';
	const auto pending = ReadPrivateFile(CredentialPath(name));
	if (pending.startsWith(prefix)) {
		const auto key = pending.mid(prefix.size());
		if (IsRelayKey(key)) {
			return key;
		}
	}
	QByteArray random;
	for (auto i = 0; i != 8; ++i) {
		const auto word = QRandomGenerator::system()->generate();
		random.append(reinterpret_cast<const char*>(&word), sizeof(word));
	}
	const auto key = random.toHex();
	return SavePrivateFile(name, prefix + key) ? key : QByteArray();
}

bool SavePawgramRelayKey(const QByteArray &key) {
	if (!IsRelayKey(key) || !SavePrivateFile(QStringLiteral("relay.key"), key)) {
		return false;
	}
	QFile::remove(CredentialPath(QStringLiteral("relay-pending")));
	return true;
}

bool PawgramRelayHandshake::start(
		QSslSocket &socket,
		const QString &address,
		int port) {
	_key = ReadPawgramRelayKey();
	if (_key.isEmpty()) {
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
