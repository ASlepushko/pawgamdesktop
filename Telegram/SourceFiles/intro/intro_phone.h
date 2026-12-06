/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/timer.h"
#include "intro/intro_step.h"
#include "ui/countryinput.h"
#include "ui/effects/radial_animation.h"

class QNetworkAccessManager;
class QNetworkReply;

namespace Ui {
class PhonePartInput;
class CountryCodeInput;
class LinkButton;
class FlatLabel;
} // namespace Ui

namespace Intro {
namespace details {

class PhoneWidget final : public Step {
public:
	PhoneWidget(
		QWidget *parent,
		not_null<Main::Account*> account,
		not_null<Data*> data);

	QString accessibilityName() override;

	void selectCountry(const QString &country);

	void setInnerFocus() override;
	void activate() override;
	void finished() override;
	void cancelled() override;
	void submit() override;
	[[nodiscard]] rpl::producer<QString> nextButtonText() const override;

	bool hasBack() const override {
		return true;
	}

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	void showConfirmation(const QString &phone);
	void resetApprovalScreen();
	void updateApprovalControls();
	void stopApproval();
	void beginApproval(const QString &phone);
	void requestCode(const QString &phone);
	void pollApproval(bool submit);
	void phoneChanged();
	void checkRequest();
	void countryChanged();

	void phoneSubmitDone(const MTPauth_SentCode &result);
	void phoneSubmitFail(const MTP::Error &error);

	QString fullNumber() const;
	void stopCheck();

	void showPhoneError(rpl::producer<QString> text);
	void hidePhoneError();

	bool _changed = false;

	object_ptr<CountryInput> _country;
	object_ptr<Ui::CountryCodeInput> _code;
	object_ptr<Ui::PhonePartInput> _phone;

	object_ptr<Ui::LinkButton> _editNumber;
	rpl::variable<QString> _nextText;
	Ui::InfiniteRadialAnimation _approvalAnimation;
	base::Timer _approvalPollTimer;
	bool _requestingCode = false;
	bool _approvalNeedsSubmit = false;
	QString _confirmationPhone;
	QString _approvalPhone;
	QByteArray _approvalKey;
	QNetworkAccessManager *_approvalNetwork = nullptr;
	QNetworkReply *_approvalReply = nullptr;

	QString _sentPhone;
	mtpRequestId _sentRequest = 0;
	crl::time _codeRequestDeadline = 0;

	base::Timer _checkRequestTimer;

};

} // namespace details
} // namespace Intro
