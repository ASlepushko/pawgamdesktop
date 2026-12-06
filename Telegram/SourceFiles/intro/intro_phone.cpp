/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "intro/intro_phone.h"

#include "boxes/abstract_box.h"
#include "boxes/phone_banned_box.h"
#include "core/application.h"
#include "countries/countries_instance.h" // Countries::Groups
#include "data/data_user.h"
#include "intro/intro_code.h"
#include "intro/intro_email.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_app_config.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/details/mtproto_pawgram_relay.h"
#include "ui/boxes/confirm_box.h"
#include "ui/painter.h"
#include "ui/widgets/fields/special_fields.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/fade_wrap.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include "styles/style_intro.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QNetworkReply>

namespace Intro {
namespace details {
namespace {

[[nodiscard]] bool AllowPhoneAttempt(const QString &phone) {
	const auto digits = ranges::count_if(
		phone,
		[](QChar ch) { return ch.isNumber(); });
	return (digits > 1);
}

[[nodiscard]] QString DigitsOnly(QString value) {
	static const auto RegExp = QRegularExpression("[^0-9]");
	return value.replace(RegExp, QString());
}

} // namespace

PhoneWidget::PhoneWidget(
	QWidget *parent,
	not_null<Main::Account*> account,
	not_null<Data*> data)
: Step(parent, account, data)
, _country(
	this,
	getData()->controller->uiShow(),
	st::introCountry)
, _code(this, st::introCountryCode)
, _phone(
	this,
	st::introPhone,
	[](const QString &s) { return Countries::Groups(s); })
, _editNumber(this, tr::lng_pawgram_approval_edit(tr::now))
, _nextText(tr::lng_intro_next(tr::now))
, _approvalAnimation([=] { update(); }, st::introApprovalRing)
, _approvalPollTimer([=] { pollApproval(_approvalNeedsSubmit); })
, _checkRequestTimer([=] { checkRequest(); }) {
	_editNumber->setClickedCallback([=] {
		cancelled();
		resetApprovalScreen();
		_phone->setFocus();
	});
	_editNumber->hide();
	_code->setAccessibleName(tr::lng_country_code(tr::now));
	_phone->setAccessibleName(tr::lng_phone_number(tr::now));
	_phone->frontBackspaceEvent(
	) | rpl::on_next([=](not_null<QKeyEvent*> e) {
		_code->startErasing(e);
	}, _code->lifetime());

	_country->codeChanged(
	) | rpl::on_next([=](const QString &code) {
		_code->codeSelected(code);
		_phone->chooseCode(code);
	}, _country->lifetime());
	_code->codeChanged(
	) | rpl::on_next([=](const QString &code) {
		_country->onChooseCode(code);
		_phone->chooseCode(code);
	}, _code->lifetime());
	_code->addedToNumber(
	) | rpl::on_next([=](const QString &added) {
		_phone->addedToNumber(added);
	}, _phone->lifetime());
	_code->spacePressed() | rpl::on_next([=] {
		submit();
	}, _code->lifetime());
	connect(_phone, &Ui::PhonePartInput::changed, [=] { phoneChanged(); });
	connect(_code, &Ui::CountryCodeInput::changed, [=] { phoneChanged(); });

	setTitleText(tr::lng_phone_title());
	setDescriptionText(tr::lng_phone_desc());
	getData()->updated.events(
	) | rpl::on_next([=] {
		countryChanged();
	}, lifetime());
	setErrorCentered(true);

	if (!_country->chooseCountry(getData()->country)) {
		_country->chooseCountry(u"US"_q);
	}
	_changed = false;
}

QString PhoneWidget::accessibilityName() {
	return tr::lng_phone_title(tr::now);
}

rpl::producer<QString> PhoneWidget::nextButtonText() const {
	return _nextText.value();
}

void PhoneWidget::paintEvent(QPaintEvent *e) {
	Step::paintEvent(e);
	if ((!_requestingCode && _approvalPhone.isEmpty()) || animating()) {
		return;
	}
	auto p = QPainter(this);
	const auto size = st::introApprovalRing.size;
	const auto position = QPoint(
		(width() - size.width()) / 2,
		contentTop() + st::introStepFieldTop);
	const auto center = QRect(position, size).center();
	const auto clockRadius = size.width() / 4;
	auto hq = PainterHighQualityEnabler(p);
	p.setPen(QPen(st::introApprovalRing.color, st::introApprovalRing.thickness));
	p.drawEllipse(center, clockRadius, clockRadius);
	p.drawLine(center, center - QPoint(0, clockRadius / 2));
	p.drawLine(center, center + QPoint(clockRadius / 2, 0));
	if (!anim::Disabled()) {
		_approvalAnimation.draw(p, position, width());
	}
}

void PhoneWidget::resizeEvent(QResizeEvent *e) {
	Step::resizeEvent(e);
	_country->moveToLeft(contentLeft(), contentTop() + st::introStepFieldTop);
	auto phoneTop = _country->y() + _country->height() + st::introPhoneTop;
	_code->moveToLeft(contentLeft(), phoneTop);
	_phone->moveToLeft(contentLeft() + _country->width() - st::introPhone.width, phoneTop);
	updateApprovalControls();
}

void PhoneWidget::showPhoneError(rpl::producer<QString> text) {
	_phone->showError();
	showError(std::move(text));
}

void PhoneWidget::hidePhoneError() {
	hideError();
}

void PhoneWidget::countryChanged() {
	if (!_changed) {
		selectCountry(getData()->country);
	}
}

void PhoneWidget::phoneChanged() {
	_changed = true;
	hidePhoneError();
}

void PhoneWidget::submit() {
	if (_sentRequest || !_approvalPhone.isEmpty() || isHidden()) {
		return;
	}
	if (!_confirmationPhone.isEmpty()) {
		beginApproval(base::take(_confirmationPhone));
		return;
	}

	{
		const auto hasCodeButWaitingPhone = _code->hasFocus()
			&& (_code->getLastText().size() > 1)
			&& _phone->getLastText().isEmpty();
		if (hasCodeButWaitingPhone) {
			_phone->hideError();
			_phone->setFocus();
			return;
		}
	}
	const auto phone = fullNumber();
	if (!AllowPhoneAttempt(phone)) {
		showPhoneError(tr::lng_bad_phone());
		_phone->setFocus();
		return;
	}

	cancelNearestDcRequest();

	// Check if such account is authorized already.
	const auto phoneDigits = DigitsOnly(phone);
	for (const auto &[index, existing] : Core::App().domain().accounts()) {
		const auto raw = existing.get();
		if (const auto session = raw->maybeSession()) {
			if (raw->mtp().environment() == account().mtp().environment()
				&& DigitsOnly(session->user()->phone()) == phoneDigits) {
				crl::on_main(raw, [=] {
					Core::App().domain().activate(raw);
				});
				return;
			}
		}
	}

	hidePhoneError();

	if (MTP::details::ReadPawgramRelayKey().isEmpty()) {
		const auto number = u"+"_q + phoneDigits;
		static const auto pattern = QRegularExpression(u"^\\+[1-9][0-9]{6,14}$"_q);
		if (!pattern.match(number).hasMatch()) {
			showPhoneError(tr::lng_bad_phone());
			return;
		}
		showConfirmation(number);
		return;
	}

	requestCode(phone);
}

void PhoneWidget::requestCode(const QString &phone) {
	_requestingCode = true;
	setTitleText(tr::lng_pawgram_request_code_title());
	setDescriptionText(tr::lng_pawgram_request_code_description());
	_nextText = QString();
	updateApprovalControls();
	_approvalAnimation.start();
	update();
	_codeRequestDeadline = crl::now() + 60000;
	_checkRequestTimer.callEach(1000);

	_sentPhone = phone;
	api().instance().setUserPhone(_sentPhone);
	_sentRequest = api().request(MTPauth_SendCode(
		MTP_string(_sentPhone),
		MTP_int(ApiId),
		MTP_string(ApiHash),
		MTP_codeSettings(
			MTP_flags(0),
			MTPVector<MTPbytes>(),
			MTPstring(),
			MTPBool())
	)).done([=](const MTPauth_SentCode &result) {
		phoneSubmitDone(result);
	}).fail([=](const MTP::Error &error) {
		phoneSubmitFail(error);
	}).handleFloodErrors().send();
}

void PhoneWidget::showConfirmation(const QString &phone) {
	_confirmationPhone = phone;
	setTitleText(tr::lng_pawgram_approval_confirm_title());
	setDescriptionText(tr::lng_pawgram_approval_consent(lt_phone, rpl::single(phone)));
	_nextText = tr::lng_pawgram_approval_send(tr::now);
	updateApprovalControls();
	_editNumber->setFocus();
}

void PhoneWidget::resetApprovalScreen() {
	_requestingCode = false;
	_approvalAnimation.stop(anim::type::instant);
	setTitleText(tr::lng_phone_title());
	setDescriptionText(tr::lng_phone_desc());
	_nextText = tr::lng_intro_next(tr::now);
	updateApprovalControls();
	update();
}

void PhoneWidget::updateApprovalControls() {
	const auto editing = !_requestingCode
		&& _confirmationPhone.isEmpty()
		&& _approvalPhone.isEmpty();
	_country->setVisible(editing);
	_code->setVisible(editing);
	_phone->setVisible(editing);
	_editNumber->setVisible(!editing);
	_editNumber->moveToLeft(
		(width() - _editNumber->width()) / 2,
		contentTop() + st::introApprovalEditTop);
}

void PhoneWidget::stopApproval() {
	_confirmationPhone.clear();
	_approvalPhone.clear();
	_approvalKey.clear();
	_approvalPollTimer.cancel();
	_approvalAnimation.stop(anim::type::instant);
	if (const auto reply = base::take(_approvalReply)) {
		reply->abort();
	}
}

void PhoneWidget::beginApproval(const QString &phone) {
	if (phone != u"+"_q + DigitsOnly(fullNumber()) || !_approvalPhone.isEmpty()) {
		resetApprovalScreen();
		return;
	}
	_approvalKey = MTP::details::ReadOrCreatePawgramPendingKey(phone);
	if (_approvalKey.isEmpty()) {
		resetApprovalScreen();
		showError(tr::lng_pawgram_approval_storage());
		return;
	}
	_approvalPhone = phone;
	if (!_approvalNetwork) {
		_approvalNetwork = new QNetworkAccessManager(this);
		_approvalNetwork->setProxy(QNetworkProxy::NoProxy);
	}
	setTitleText(tr::lng_pawgram_approval_wait_title());
	setDescriptionText(tr::lng_pawgram_approval_wait(lt_phone, rpl::single(phone)));
	_nextText = QString();
	updateApprovalControls();
	_approvalAnimation.start();
	update();
	pollApproval(true);
}

void PhoneWidget::pollApproval(bool submitRequest) {
	if (_approvalPhone.isEmpty() || _approvalReply) {
		return;
	}
	const auto endpoint = submitRequest ? u"request"_q : u"status"_q;
	QNetworkRequest request(QUrl(
		u"https://paw.pawsoft.ru/telegram/api/enroll/"_q + endpoint));
	request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_q);
	request.setAttribute(
		QNetworkRequest::RedirectPolicyAttribute,
		QNetworkRequest::ManualRedirectPolicy);
	request.setTransferTimeout(7000);
	auto payload = QJsonObject{
		{ u"digest"_q, QString::fromLatin1(QCryptographicHash::hash(
			_approvalKey,
			QCryptographicHash::Sha256).toHex()) },
	};
	if (submitRequest) {
		payload.insert(u"phone"_q, _approvalPhone);
	}
	const auto reply = _approvalReply = _approvalNetwork->post(
		request,
		QJsonDocument(payload).toJson(QJsonDocument::Compact));
	connect(reply, &QNetworkReply::finished, this, [=] {
		reply->deleteLater();
		if (_approvalReply != reply) {
			return;
		}
		_approvalReply = nullptr;
		const auto state = (reply->error() == QNetworkReply::NoError
				&& reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200)
			? QJsonDocument::fromJson(reply->read(512)).object().value(u"state"_q).toString()
			: QString();
		if (state == u"approved"_q) {
			const auto confirmedPhone = _approvalPhone;
			const auto key = base::take(_approvalKey);
			stopApproval();
			if (!MTP::details::SavePawgramRelayKey(key)) {
				resetApprovalScreen();
				showError(tr::lng_pawgram_approval_storage());
				return;
			}
			account().mtp().restart();
			requestCode(confirmedPhone);
		} else if (state == u"revoked"_q || state == u"expired"_q) {
			stopApproval();
			resetApprovalScreen();
			showError(tr::lng_pawgram_approval_closed());
		} else {
			const auto waiting = (state == u"pending"_q);
			setDescriptionText(waiting
				? tr::lng_pawgram_approval_wait(lt_phone, rpl::single(_approvalPhone))
				: tr::lng_pawgram_approval_retry(lt_phone, rpl::single(_approvalPhone)));
			_approvalNeedsSubmit = !waiting && (submitRequest || state == u"not_found"_q);
			_approvalPollTimer.callOnce(8000);
		}
	});
}

void PhoneWidget::stopCheck() {
	_checkRequestTimer.cancel();
}

void PhoneWidget::checkRequest() {
	if (!_sentRequest || crl::now() < _codeRequestDeadline) {
		return;
	}
	api().request(base::take(_sentRequest)).cancel();
	stopCheck();
	resetApprovalScreen();
	showPhoneError(tr::lng_pawgram_request_code_timeout());
}

void PhoneWidget::phoneSubmitDone(const MTPauth_SentCode &result) {
	stopCheck();
	_sentRequest = 0;

	result.match([&](const MTPDauth_sentCode &data) {
		fillSentCodeData(data);
		getData()->phone = DigitsOnly(_sentPhone);
		getData()->phoneHash = qba(data.vphone_code_hash());
		if (getData()->emailStatus == EmailStatus::SetupRequired) {
			return goNext<EmailWidget>();
		}
		const auto next = data.vnext_type();
		if (next && next->type() == mtpc_auth_codeTypeCall) {
			getData()->callStatus = CallStatus::Waiting;
			getData()->callTimeout = data.vtimeout().value_or(60);
		} else {
			getData()->callStatus = CallStatus::Disabled;
			getData()->callTimeout = 0;
		}
		goNext<CodeWidget>();
	}, [&](const MTPDauth_sentCodeSuccess &data) {
		finish(data.vauthorization());
	}, [&](const MTPDauth_sentCodePaymentRequired &) {
		resetApprovalScreen();
		showPhoneError(tr::lng_pawgram_code_unavailable());
		LOG(("API Error: Unexpected auth.sentCodePaymentRequired "
			"(PhoneWidget::phoneSubmitDone)."));
	});
}

void PhoneWidget::phoneSubmitFail(const MTP::Error &error) {
	stopCheck();
	_sentRequest = 0;
	resetApprovalScreen();
	const auto &err = error.type();
	if (err == u"API_ID_PUBLISHED_FLOOD"_q || err == u"API_ID_INVALID"_q) {
		showPhoneError(tr::lng_pawgram_api_rejected());
		return;
	}
	if (MTP::IsFloodError(error)) {
		showPhoneError(tr::lng_flood_error());
		return;
	}
	if (err == u"PHONE_NUMBER_FLOOD"_q) {
		Ui::show(Ui::MakeInformBox(tr::lng_error_phone_flood()));
	} else if (err == u"PHONE_NUMBER_INVALID"_q) { // show error
		showPhoneError(tr::lng_bad_phone());
	} else if (err == u"PHONE_NUMBER_BANNED"_q) {
		Ui::ShowPhoneBannedError(getData()->controller, _sentPhone);
	} else if (!MTP::IgnoreError(error)) {
		showPhoneError(rpl::single(err));
	}
}

QString PhoneWidget::fullNumber() const {
	return _code->getLastText() + _phone->getLastText();
}

void PhoneWidget::selectCountry(const QString &country) {
	_country->chooseCountry(country);
}

void PhoneWidget::setInnerFocus() {
	_phone->setFocusFast();
}

void PhoneWidget::activate() {
	Step::activate();
	showChildren();
	updateApprovalControls();
	setInnerFocus();
}

void PhoneWidget::finished() {
	Step::finished();
	_checkRequestTimer.cancel();
	apiClear();

	cancelled();
}

void PhoneWidget::cancelled() {
	_requestingCode = false;
	stopCheck();
	stopApproval();
	api().request(base::take(_sentRequest)).cancel();
}

} // namespace details
} // namespace Intro
