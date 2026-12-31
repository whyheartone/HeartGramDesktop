/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "media/player/media_player_volume_controller.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "extera/extera_utils.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "media/player/media_player_dropdown.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/ui_utility.h"
#include "window/window_session_controller.h"

#include "styles/style_media_player.h"

#include <QtGui/QGuiApplication>

namespace Media::Player {
namespace {

[[nodiscard]] bool UsesVoiceLevel(AudioMsgId::Type type) {
	return (type == AudioMsgId::Type::Voice) && Extera::Volume::Separate();
}

[[nodiscard]] float64 CurrentVolume(AudioMsgId::Type type) {
	return UsesVoiceLevel(type)
		? Extera::Volume::Voice()
		: Core::App().settings().songVolume();
}

} // namespace

VolumeController::VolumeController(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	Fn<AudioMsgId::Type()> type)
: RpWidget(parent)
, _type(std::move(type))
, _slider(this, st::mediaPlayerPanelPlayback) {
	_slider->setMoveByWheel(true);
	_slider->setChangeProgressCallback([=](float64 volume) {
		applyVolumeChange(volume);
	});
	_slider->setChangeFinishedCallback([=](float64 volume) {
		if (_voiceLevel) {
			Extera::Volume::SetRememberedVoice(Extera::Volume::Voice());
		} else if (volume > 0) {
			Core::App().settings().setRememberedSongVolume(volume);
		}
	});
	rpl::merge(
		Core::App().settings().songVolumeChanges() | rpl::to_empty,
		Extera::Volume::Changes()
	) | rpl::on_next([=] {
		refresh();
	}, lifetime());
	refresh();

	resize(st::mediaPlayerPanelVolumeWidth, 2 * st::mediaPlayerPanelPlaybackPadding + st::mediaPlayerPanelPlayback.width);
}

void VolumeController::setIsVertical(bool vertical) {
	using Direction = Ui::MediaSlider::Direction;
	_slider->setDirection(vertical ? Direction::Vertical : Direction::Horizontal);
	_slider->setAlwaysDisplayMarker(vertical);
}

void VolumeController::outerWheelEvent(not_null<QWheelEvent*> e) {
	QGuiApplication::sendEvent(_slider.data(), e);
}

void VolumeController::resizeEvent(QResizeEvent *e) {
	_slider->setGeometry(rect());
}

void VolumeController::showEvent(QShowEvent *e) {
	refresh();
}

void VolumeController::refresh() {
	const auto voice = UsesVoiceLevel(_type());
	if (_voiceLevel != voice) {
		// A drag or delayed wheel release belongs to the previous level.
		_slider->cancelChange();
		_voiceLevel = voice;
	}
	if (!_slider->isChanging()) {
		_slider->setValue(CurrentVolume(_type()));
	}
}

void VolumeController::applyVolumeChange(float64 volume) {
	if (_voiceLevel) {
		if (volume != Extera::Volume::Voice()) {
			// The mixer observes the rounded, persisted percentage.
			Extera::Volume::SetVoice(volume);
		}
	} else if (volume != Core::App().settings().songVolume()) {
		mixer()->setSongVolume(volume);
		Core::App().settings().setSongVolume(volume);
		Core::App().saveSettingsDelayed();
	}
}

VolumeController *PrepareVolumeDropdown(
		not_null<Dropdown*> dropdown,
		not_null<Window::SessionController*> controller,
		Fn<AudioMsgId::Type()> type,
		rpl::producer<not_null<QWheelEvent*>> outerWheelEvents) {
	const auto volume = Ui::CreateChild<VolumeController>(
		dropdown.get(),
		controller,
		std::move(type));
	volume->show();
	volume->setIsVertical(true);

	dropdown->sizeValue(
	) | rpl::on_next([=](QSize size) {
		const auto rect = QRect(QPoint(), size);
		const auto inner = rect.marginsRemoved(dropdown->getMargin());
		const auto inset = st::mediaPlayerPanelPlaybackPadding;
		volume->setGeometry(inner.adjusted(0, inset, 0, -inset));
	}, volume->lifetime());

	std::move(
		outerWheelEvents
	) | rpl::on_next([=](not_null<QWheelEvent*> e) {
		volume->outerWheelEvent(e);
	}, volume->lifetime());
	return volume;
}

} // namespace Media::Player
