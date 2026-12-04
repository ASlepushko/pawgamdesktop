/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>

class QSslSocket;

namespace MTP::details {

[[nodiscard]] bool PawgramRelayRequested();

[[nodiscard]] QByteArray ReadPawgramRelayKey();
[[nodiscard]] QByteArray ReadOrCreatePawgramPendingKey(const QString &phone);
[[nodiscard]] bool SavePawgramRelayKey(const QByteArray &key);

class PawgramRelayHandshake {
public:
	enum class Result {
		Pending,
		Connected,
		Rejected,
	};

	[[nodiscard]] bool start(QSslSocket &socket, const QString &address, int port);
	void encrypted(QSslSocket &socket);
	[[nodiscard]] Result receive(QSslSocket &socket);

private:
	enum class Stage {
		Method,
		Authentication,
		Destination,
	};
	Stage _stage = Stage::Method;
	QByteArray _key;
	QByteArray _destination;
};

} // namespace MTP::details
