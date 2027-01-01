/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "media/player/media_player_widget.h"

#include "core/application.h"
#include "core/core_settings.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/shadow.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/dropdown_menu.h"
#include "ui/widgets/menu/menu_action.h"
#include "ui/wrap/fade_wrap.h"
#include "ui/effects/ripple_animation.h"
#include "ui/text/format_values.h"
#include "ui/text/format_song_document_name.h"
#include "ui/effects/animation_value.h"

#include <QtGui/QPaintEvent>
#include "extera/extera_player_box.h"
#include "ui/painter.h"
#include <QtGui/QLinearGradient>
#include <utility>
#include "lang/lang_keys.h"
#include "media/audio/media_audio.h"
#include "media/view/media_view_playback_progress.h"
#include "media/player/media_player_button.h"
#include "media/player/media_player_instance.h"
#include "media/player/media_player_dropdown.h"
#include "media/player/media_player_volume_controller.h"
#include "data/data_document.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "history/history_item.h"
#include "history/history_item_helpers.h"
#include "main/main_session.h"
#include "window/window_session_controller.h"

#include "styles/style_media_player.h"

// AyuGram includes
#include "extera/extera_config.h"
#include "extera/extera_utils.h"

namespace Media {
namespace Player {

struct Widget::MiniStyleOverrides {
	style::LabelSimple time = st::mediaPlayerTime;
	style::FilledSlider slider = st::mediaPlayerPlayback;
	style::owned_color timeColor{ QColor(Qt::transparent) };
	style::owned_color activeColor{ QColor(Qt::transparent) };
	style::owned_color trackColor{ QColor(Qt::transparent) };
};

Widget::Widget(
	QWidget *parent,
	not_null<Ui::RpWidget*> dropdownsParent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _orderMenuParent(dropdownsParent)
, _nameLabel(this, st::mediaPlayerName)
, _rightControls(this, object_ptr<Ui::RpWidget>(this))
, _miniStyleOverrides(std::make_unique<MiniStyleOverrides>())
, _timeLabel(rightControls(), _miniStyleOverrides->time)
, _playPause(this, st::mediaPlayerPlayButton)
, _volumeToggle(rightControls(), st::mediaPlayerVolumeToggle)
, _repeatToggle(rightControls(), st::mediaPlayerRepeatButton)
, _orderToggle(rightControls(), st::mediaPlayerOrderButton)
, _speedToggle(rightControls(), st::mediaPlayerSpeedButton)
, _close(this, st::mediaPlayerClose)
, _shadow(this)
, _playbackSlider(this, _miniStyleOverrides->slider)
, _volume(std::in_place, dropdownsParent.get())
, _playbackProgress(std::make_unique<View::PlaybackProgress>())
, _orderController(
	std::make_unique<OrderController>(
		_orderToggle.data(),
		dropdownsParent,
		[=](bool over) { markOver(over); },
		Core::App().settings().playerOrderModeValue(),
		[=](OrderMode value) { saveOrder(value); }))
, _speedController(
	std::make_unique<SpeedController>(
		_speedToggle.data(),
		_speedToggle->st(),
		dropdownsParent,
		[=](bool over) { markOver(over); },
		[=](bool lastNonDefault) { return speedLookup(lastNonDefault); },
		[=](float64 speed) { saveSpeed(speed); })) {
	_speedController->setMusicCheck([=] { return _type == AudioMsgId::Type::Song; });
	_speedController->setApplySpeed([=](float64 speed) {
		instance()->setPlaybackSpeed(_type, speed);
	});
	_speedController->realtimeValue(
	) | rpl::on_next([=](float64 speed) {
		_speedToggle->setSpeed(speed);
		_speedToggle->setAccessibleName(tr::lng_mediaview_playback_speed(
			tr::now,
			lt_speed,
			QString::number(base::SafeRound(speed * 20) / 20.) + "x"));
	}, _speedToggle->lifetime());
	_speedToggle->finishAnimating();

	setAttribute(Qt::WA_OpaquePaintEvent);
	setMouseTracking(true);
	resize(width(), st::mediaPlayerHeight + st::lineWidth);

	setupRightControls();

	_ringAnimation.init([=](crl::time now) {
		if (!isVisible() || window()->isMinimized() || anim::Disabled()
			|| Extera::Bool(u"weak_device_mode"_q)) {
			return false;
		}
		const auto dt = std::clamp((now - _waveLast) / 1000., 0., 0.05);
		_waveLast = now;
		_wavePhase = std::fmod(
			_wavePhase + dt * 7. / 11. * 2. * M_PI,
			2. * M_PI * 1000.);
		update(ringRect());
		return _ringMode && (_ringPlaying || _waveFactor.animating());
	});

	Extera::Config::Instance().boolChanges(
		u"player_md3"_q
	) | rpl::on_next([=](bool) {
		updateControlsGeometry();
		updateLabelsGeometry();
		updateMiniPalette();
	}, lifetime());
	Extera::Config::Instance().boolChanges(
		u"player_cover_color"_q
	) | rpl::on_next([=](bool) { refreshMiniCover(); }, lifetime());

	Extera::Config::Instance().changes(
	) | rpl::on_next([=](const QString &key) {
		if (key == u"player_mini_ring"_q || key == u"player_md3"_q) {
			syncProgressMode();
		}
		if (key == u"player_lyrics"_q && _type == AudioMsgId::Type::Song) {
			const auto current = instance()->current(_type);
			if (current.audio() && current.audio() == _lastSongId.audio()) {
				_lyrics.clear();
				_lyricIndex = -2;
				showMiniText();
				requestLyrics(current.audio());
			}
		} else if ((key == u"player_mini_lyrics_animation"_q
				|| key == u"am_reduce_motion"_q
				|| key == u"weak_device_mode"_q)
			&& _lyricAnimation.animating()) {
			_lyricAnimation.stop();
			_nameLabel->setOpacity(1.);
			_lyricOffset = 0;
			moveMiniText();
		}
	}, lifetime());

	_volumeToggle->setAccessibleName(tr::lng_ringtones_box_volume(tr::now));
	_repeatToggle->setAccessibleName(tr::lng_schedule_repeat_label(tr::now));
	_orderToggle->setAccessibleName(tr::lng_sr_playback_order(tr::now));
	_close->setAccessibleName(tr::lng_sr_player_close(tr::now));

	_nameLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
	_timeLabel->setAttribute(Qt::WA_TransparentForMouseEvents);

	_playbackProgress->setInLoadingStateChangedCallback([=](bool loading) {
		_playbackSlider->setDisabled(loading);
	});
	_playbackProgress->setValueChangedCallback([=](float64 value, float64) {
		_ringValue = value;
		if (!_ringMode) {
			_playbackSlider->setValue(value);
		} else if (!_ringAnimation.animating()) {
			update(ringRect());
		}
	});
	_playbackSlider->setChangeProgressCallback([=](float64 value) {
		if (_type != AudioMsgId::Type::Song && _type != AudioMsgId::Type::Voice) {
			return;
		}
		_playbackProgress->setValue(value, false);
		handleSeekProgress(value);
	});
	_playbackSlider->setChangeFinishedCallback([=](float64 value) {
		if (_type != AudioMsgId::Type::Song && _type != AudioMsgId::Type::Voice) {
			return;
		}
		_playbackProgress->setValue(value, false);
		handleSeekFinished(value);
	});
	_playPause->setClickedCallback([=] {
		instance()->playPauseCancelClicked(_type);
	});

	updateVolumeToggleIcon();
	_volumeToggle->setClickedCallback([=] {
		if (_type == AudioMsgId::Type::Voice && Extera::Volume::Separate()) {
			const auto current = Extera::Volume::Voice();
			Extera::Volume::SetRememberedVoice(current);
			const auto volume = (current > 0)
				? 0.
				: Extera::Volume::RememberedVoice();
			Extera::Volume::SetVoice(volume);
			return;
		}
		auto &settings = Core::App().settings();
		const auto current = settings.songVolume();
		if (current > 0.) {
			settings.setRememberedSongVolume(current);
		}
		const auto volume = (current > 0.) ? 0. : settings.rememberedSongVolume();
		mixer()->setSongVolume(volume);
		settings.setSongVolume(volume);
		Core::App().saveSettingsDelayed();
	});
	rpl::merge(
		Core::App().settings().songVolumeChanges() | rpl::to_empty,
		Extera::Volume::Changes()
	) | rpl::on_next([=] {
		updateVolumeToggleIcon();
	}, lifetime());

	Core::App().settings().playerRepeatModeValue(
	) | rpl::on_next([=] {
		updateRepeatToggleIcon();
	}, lifetime());

	_repeatToggle->setClickedCallback([=] {
		auto &settings = Core::App().settings();
		settings.setPlayerRepeatMode([&] {
			switch (settings.playerRepeatMode()) {
			case RepeatMode::None: return RepeatMode::One;
			case RepeatMode::One: return RepeatMode::All;
			case RepeatMode::All: return RepeatMode::None;
			}
			Unexpected("Repeat mode in Settings.");
		}());
		Core::App().saveSettingsDelayed();
	});

	_speedController->saved(
	) | rpl::on_next([=] {
		instance()->setPlaybackSpeed(_type, std::nullopt);
	}, lifetime());

	rpl::merge(
		Core::App().settings().voicePlaybackSpeedChanges() | rpl::map([] {
			return AudioMsgId::Type::Voice;
		}),
		Core::App().settings().audioPlaybackSpeedChanges() | rpl::map([] {
			return AudioMsgId::Type::Song;
		})
	) | rpl::on_next([=](AudioMsgId::Type type) {
		if (_type == type) {
			_speedController->reloadFromLookup();
		}
	}, lifetime());

	instance()->trackChanged(
	) | rpl::filter([=](AudioMsgId::Type type) {
		return (type == _type);
	}) | rpl::on_next([=](AudioMsgId::Type type) {
		handleSongChange();
		updateControlsVisibility();
		updateLabelsGeometry();
	}, lifetime());

	rpl::merge(
		instance()->tracksFinished(
		) | rpl::filter([=](AudioMsgId::Type type) {
			return (type == AudioMsgId::Type::Voice);
		}) | rpl::to_empty,
		instance()->stops(AudioMsgId::Type::Voice)
	) | rpl::on_next([=] {
		_voiceIsActive = false;
		const auto currentSong = instance()->current(AudioMsgId::Type::Song);
		const auto songState = instance()->getState(AudioMsgId::Type::Song);
		if (currentSong == songState.id && !IsStoppedOrStopping(songState.state)) {
			setType(AudioMsgId::Type::Song);
		}
	}, lifetime());

	instance()->updatedNotifier(
	) | rpl::on_next([=](const TrackState &state) {
		handleSongUpdate(state);
	}, lifetime());

	_volumeController = PrepareVolumeDropdown(
		_volume.get(),
		controller,
		[=] { return _type; },
		_volumeToggle->events(
		) | rpl::filter([=](not_null<QEvent*> e) {
			return (e->type() == QEvent::Wheel);
		}) | rpl::map([=](not_null<QEvent*> e) {
			return not_null{ static_cast<QWheelEvent*>(e.get()) };
		}));
	_volumeToggle->installEventFilter(_volume.get());
	_volume->events(
	) | rpl::on_next([=](not_null<QEvent*> e) {
		if (e->type() == QEvent::Show) {
			updateVolumeGeometry();
		} else if (e->type() == QEvent::Enter) {
			markOver(true);
		} else if (e->type() == QEvent::Leave) {
			markOver(false);
		}
	}, _volume->lifetime());

	hidePlaylistOn(_playPause);
	hidePlaylistOn(_close);
	hidePlaylistOn(_rightControls);

	hideDropdownsOn(_volumeToggle);
	hideDropdownsOn(_orderToggle);
	hideDropdownsOn(_speedToggle);

	const auto otherDropdownCheck = [=](QPoint globalPosition) {
		return overDropdownControl(globalPosition);
	};
	_orderController->setOtherDropdownCheck(otherDropdownCheck);
	_speedController->setOtherDropdownCheck(otherDropdownCheck);

	setType(AudioMsgId::Type::Song);
	_playPause->finishTransform();
}

void Widget::hidePlaylistOn(not_null<Ui::RpWidget*> widget) {
	widget->events(
	) | rpl::filter([=](not_null<QEvent*> e) {
		return (e->type() == QEvent::Enter);
	}) | rpl::on_next([=] {
		updateOverLabelsState(false);
	}, widget->lifetime());
}

void Widget::hideDropdownsOn(not_null<Ui::RpWidget*> widget) {
	widget->events(
	) | rpl::filter([=](not_null<QEvent*> e) {
		return (e->type() == QEvent::Enter);
	}) | rpl::on_next([=] {
		hideDropdowns(widget);
	}, widget->lifetime());
}

bool Widget::overDropdownControl(QPoint globalPosition) const {
	const auto over = [&](not_null<Ui::RpWidget*> control) {
		return !control->isHidden()
			&& control->rect().contains(
				control->mapFromGlobal(globalPosition));
	};
	return over(_volumeToggle)
		|| over(_orderToggle)
		|| over(_speedToggle);
}

void Widget::hideDropdowns(not_null<Ui::RpWidget*> except) {
	if (except.get() != _volumeToggle.data()) {
		_volume->hideFast();
	}
	if (except.get() != _orderToggle.data()) {
		if (const auto menu = _orderController->menu()) {
			menu->hideFast();
		}
	}
	if (except.get() != _speedToggle.data()) {
		if (const auto menu = _speedController->menu()) {
			menu->hideFast();
		}
	}
}

void Widget::setupRightControls() {
	const auto raw = rightControls();
	raw->paintRequest(
	) | rpl::on_next([=](QRect clip) {
		auto p = QPainter(raw);
		const auto &icon = st::mediaPlayerControlsFade;
		const auto fade = QRect(0, 0, icon.width(), raw->height());
		const auto fill = clip.intersected(
			{ icon.width(), 0, raw->width() - icon.width(), raw->height() });
		if (miniStyle()) {
			const auto opaque = miniBackground();
			auto transparent = opaque;
			transparent.setAlpha(0);
			auto gradient = QLinearGradient(0, 0, icon.width(), 0);
			gradient.setColorAt(0., transparent);
			gradient.setColorAt(1., opaque);
			p.fillRect(fade.intersected(clip), gradient);
			p.fillRect(fill, opaque);
		} else {
			if (fade.intersects(clip)) {
				icon.fill(p, fade);
			}
			if (!fill.isEmpty()) {
				p.fillRect(fill, st::mediaPlayerBg);
			}
		}
	}, raw->lifetime());
	_rightControls->show(anim::type::instant);
}

void Widget::updateVolumeToggleIcon() {
	_volumeToggle->setIconOverride([=] {
		const auto volume = (_type == AudioMsgId::Type::Voice
			&& Extera::Volume::Separate())
			? Extera::Volume::Voice()
			: Core::App().settings().songVolume();
		return (volume == 0.)
			? &st::mediaPlayerVolumeIcon0
			: (volume < 0.66)
			? &st::mediaPlayerVolumeIcon1
			: nullptr;
	}());
}

void Widget::setCloseCallback(Fn<void()> callback) {
	_closeCallback = std::move(callback);
	_close->setClickedCallback([this] { stopAndClose(); });
}

void Widget::setShowItemCallback(
		Fn<void(not_null<const HistoryItem*>)> callback) {
	_showItemCallback = std::move(callback);
}

void Widget::stopAndClose() {
	_voiceIsActive = false;
	if (_type == AudioMsgId::Type::Voice) {
		const auto songData = instance()->current(AudioMsgId::Type::Song);
		const auto songState = instance()->getState(AudioMsgId::Type::Song);
		if (songData == songState.id && !IsStoppedOrStopping(songState.state)) {
			instance()->stop(AudioMsgId::Type::Voice);
			return;
		}
	}
	if (_closeCallback) {
		_closeCallback();
	}
}

void Widget::setShadowGeometryToLeft(int x, int y, int w, int h) {
	_shadow->setGeometryToLeft(x, y, w, h);
}

void Widget::showShadowAndDropdowns() {
	_shadow->show();
	syncProgressMode();
	if (_volumeHidden) {
		_volumeHidden = false;
		_volume->show();
	}
	_speedController->showBack();
	_orderController->showBack();
}

void Widget::updateVolumeGeometry() {
	// The right controls move independently of the player during layout.
	// Use the icon centre for X and the actual player bottom for Y.
	const auto &style = st::mediaPlayerVolumeToggle;
	const auto center = style.iconPosition.x() + style.icon.width() / 2;
	const auto x = _volumeToggle->mapToGlobal(QPoint(center, 0)).x();
	const auto y = mapToGlobal(QPoint(0, height())).y();
	const auto anchor = _volume->parentWidget()->mapFromGlobal(QPoint(x, y));
	const auto inner = _volume->rect().marginsRemoved(_volume->getMargin());
	_volume->move(anchor - QPoint(inner.x() + inner.width() / 2, inner.y()));
}

void Widget::updateDropdownsGeometry() {
	updateVolumeGeometry();
	_orderController->updateDropdownGeometry();
	_speedController->updateDropdownGeometry();
}

void Widget::hideShadowAndDropdowns() {
	_shadow->hide();
	_playbackSlider->hide();
	if (!_volume->isHidden()) {
		_volumeHidden = true;
		_volume->hide();
	}
	_speedController->hideTemporarily();
	_orderController->hideTemporarily();
}

void Widget::raiseDropdowns() {
	_volume->raise();
}

Widget::~Widget() {
	// These children retain references to the widget-owned styles.
	_playbackSlider.destroy();
	_timeLabel.destroy();
}

not_null<Ui::RpWidget*> Widget::rightControls() {
	return _rightControls->entity();
}

void Widget::handleSeekProgress(float64 progress) {
	if (!_lastDurationMs) return;

	const auto positionMs = std::clamp(
		static_cast<crl::time>(progress * _lastDurationMs),
		crl::time(0),
		_lastDurationMs);
	const auto previous = std::exchange(_seekPositionMs, positionMs);
	if (previous < 0 || previous / 1000 != positionMs / 1000) {
		updateTimeLabel();
	}
	if (previous < 0) {
		instance()->startSeeking(_type);
	}
}

void Widget::handleSeekFinished(float64 progress) {
	if (_seekPositionMs < 0) return;

	_seekPositionMs = -1;

	instance()->finishSeeking(_type, progress);
}

void Widget::resizeEvent(QResizeEvent *e) {
	updateControlsGeometry();
	_narrow = (width() < st::mediaPlayerWideWidth);
	updateControlsWrapVisibility();
}

void Widget::updateControlsGeometry() {
	// All right-aligned controls use their parent's final width.
	updateControlsWrapGeometry();
	_close->moveToRight(st::mediaPlayerCloseRight, st::mediaPlayerPlayTop);
	updatePlayPrevNextPositions();

	_playbackSlider->setGeometry(
		0,
		height() - sliderHeight(),
		width(),
		sliderHeight());

	updateDropdownsGeometry();
}

void Widget::updateControlsWrapGeometry() {
	const auto fade = st::mediaPlayerControlsFade.width();
	const auto controls = getTimeRight() + _timeLabel->width() + fade;
	rightControls()->resize(controls, _repeatToggle->height());
	auto right = 0;
	if (hasPlaybackSpeedControl()) {
		_speedToggle->moveToRight(right, 0); right += _speedToggle->width();
	}
	if (_type == AudioMsgId::Type::Song) {
		_repeatToggle->moveToRight(right, 0); right += _repeatToggle->width();
		_orderToggle->moveToRight(right, 0); right += _orderToggle->width();
	}
	_volumeToggle->moveToRight(right, 0); right += _volumeToggle->width();
	const auto top = (st::mediaPlayerHeight - _timeLabel->height()) / 2;
	_timeLabel->moveToRight(getTimeRight(), top);
	_rightControls->move(
		width() - st::mediaPlayerCloseRight - _close->width() - controls,
		st::mediaPlayerPlayTop);
}

void Widget::updateControlsWrapVisibility() {
	_rightControls->toggle(
		_over || !_narrow,
		isHidden() ? anim::type::instant : anim::type::normal);
}

void Widget::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto fill = e->rect().intersected(
		QRect(0, 0, width(), st::mediaPlayerHeight + st::lineWidth));
	if (!fill.isEmpty()) {
		p.fillRect(fill, miniStyle() ? miniBackground() : st::mediaPlayerBg->c);
		if (_ringMode && e->region().intersects(ringRect())) {
			paintRing(p);
		}
		if (const auto cover = miniCoverSize()) {
			const auto rect = QRect(
				getNameLeft() - st::mediaPlayerPadding - cover,
				(st::mediaPlayerHeight - cover) / 2,
				cover,
				cover);
			if (!e->region().intersects(rect)) {
				return;
			}
			auto hq = PainterHighQualityEnabler(p);
			const auto radius = style::ConvertScale(8);
			auto path = QPainterPath();
			path.addRoundedRect(rect, radius, radius);
			p.save();
			p.setClipPath(path);
			p.drawPixmap(rect, _miniCover);
			p.restore();
		}
	}
}

void Widget::enterEventHook(QEnterEvent *e) {
	markOver(true);
}

void Widget::leaveEventHook(QEvent *e) {
	_labelsDown = false;
	markOver(false);
}

void Widget::markOver(bool over) {
	if (over) {
		_over = true;
		_wontBeOver = false;
		InvokeQueued(this, [=] {
			updateControlsWrapVisibility();
		});
	} else {
		_wontBeOver = true;
		InvokeQueued(this, [=] {
			if (!_wontBeOver) {
				return;
			}
			_wontBeOver = false;
			_over = false;
			updateControlsWrapVisibility();
		});
		updateOverLabelsState(false);
	}
}

void Widget::saveOrder(OrderMode mode) {
	Core::App().settings().setPlayerOrderMode(mode);
	Core::App().saveSettingsDelayed();
}

float64 Widget::speedLookup(bool lastNonDefault) const {
	const auto &settings = Core::App().settings();
	return (_type == AudioMsgId::Type::Song)
		? settings.audioPlaybackSpeed(lastNonDefault)
		: settings.voicePlaybackSpeed(lastNonDefault);
}

void Widget::saveSpeed(float64 speed) {
	auto &settings = Core::App().settings();
	if (_type == AudioMsgId::Type::Song) {
		settings.setAudioPlaybackSpeed(speed);
	} else {
		settings.setVoicePlaybackSpeed(speed);
	}
	Core::App().saveSettingsDelayed();
}

void Widget::mouseMoveEvent(QMouseEvent *e) {
	updateOverLabelsState(e->pos());
}

void Widget::mousePressEvent(QMouseEvent *e) {
	if (e->button() == Qt::LeftButton) {
		updateOverLabelsState(e->pos());
		_labelsDown = _labelsOver;
	}
}

void Widget::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() == Qt::LeftButton && base::take(_labelsDown)) {
		updateOverLabelsState(e->pos());
		if (!_labelsOver) {
			return;
		}
		if (_type == AudioMsgId::Type::Song
				&& !_lastSongFromAnotherSession
				&& Extera::Bool(u"player_md3"_q)) {
			Extera::ShowPlayerBox(_controller);
			return;
		}
		if ((_type == AudioMsgId::Type::Voice)
				|| _lastSongFromAnotherSession) {
			const auto current = instance()->current(_type);
			const auto document = current.audio();
			const auto context = current.contextId();
			if (document && context && _showItemCallback) {
				if (const auto item = document->owner().message(context)) {
					_showItemCallback(item);
				}
			}
		}
	}
}

void Widget::updateOverLabelsState(QPoint pos) {
	const auto left = getNameLeft();
	const auto right = width()
		- _rightControls->x()
		- _rightControls->width()
		+ getTimeRight();
	const auto labels = myrtlrect(left, 0, width() - right - left, height() - sliderHeight());
	const auto over = labels.contains(pos);
	if (over != _labelsOver) {
		updateOverLabelsState(over);
	}
}

void Widget::updateOverLabelsState(bool over) {
	_labelsOver = over;
	const auto clickable = over
		&& ((_type == AudioMsgId::Type::Voice)
			|| _lastSongFromAnotherSession
			|| (_type == AudioMsgId::Type::Song && Extera::Bool(u"player_md3"_q)));
	setCursor(clickable ? style::cur_pointer : style::cur_default);
	_togglePlaylistRequests.fire(over && (_type == AudioMsgId::Type::Song));
}

void Widget::updatePlayPrevNextPositions() {
	auto left = st::mediaPlayerPlayLeft;
	auto top = st::mediaPlayerPlayTop;
	if (_previousTrack) {
		_previousTrack->moveToLeft(left, top); left += _previousTrack->width() + st::mediaPlayerPlaySkip;
		_playPause->moveToLeft(left, top); left += _playPause->width() + st::mediaPlayerPlaySkip;
		_nextTrack->moveToLeft(left, top);
	} else {
		_playPause->moveToLeft(left, top);
	}
	updateLabelsGeometry();
}

bool Widget::miniStyle() const {
	// checkForTypeChange already chose this widget's stream before painting.
	return _type == AudioMsgId::Type::Song && Extera::Bool(u"player_md3"_q);
}

QRect Widget::ringRect() const {
	const auto &st = st::mediaPlayerPlayButton;
	const auto button = _playPause->geometry();
	const auto center = QPoint(
		button.x() + st.rippleAreaPosition.x() + st.rippleAreaSize / 2,
		button.y() + st.rippleAreaPosition.y() + st.rippleAreaSize / 2);
	const auto half = style::ConvertScale(17);
	return QRect(center - QPoint(half, half), QSize(half * 2, half * 2));
}

// MiniPlayerUiHelper of exteraGram: a 2.5px ring that waves while the
// track plays and lies flat on pause.
void Widget::paintRing(QPainter &p) {
	auto hq = PainterHighQualityEnabler(p);
	const auto &st = st::mediaPlayerPlayButton;
	const auto button = _playPause->geometry();
	const auto x = button.x() + st.rippleAreaPosition.x() + st.rippleAreaSize / 2.;
	const auto y = button.y() + st.rippleAreaPosition.y() + st.rippleAreaSize / 2.;
	const auto dp = [](float64 value) {
		return style::ConvertScaleExact(value);
	};
	const auto radius = dp(13.);
	const auto stroke = dp(2.5);
	const auto progress = std::clamp(_ringValue, 0., 1.);
	const auto circle = radius * 2. * M_PI;
	const auto rect = QRectF(x - radius, y - radius, radius * 2., radius * 2.);
	auto accent = miniAccent();
	accent.setAlpha(255);
	auto track = accent;
	track.setAlpha(76);
	p.setBrush(Qt::NoBrush);
	if (progress < 1.) {
		const auto gap = (progress > 0.)
			? ((dp(2.) + stroke) / circle) * 360.
			: 0.;
		const auto sweep = (1. - progress) * 360. - gap * 2.;
		if (sweep > 0.) {
			p.setPen(QPen(track, stroke, Qt::SolidLine, Qt::RoundCap));
			const auto start = (progress * 360. - 90.) + gap;
			p.drawArc(rect, int(-start * 16), int(-sweep * 16));
		}
	}
	if (progress <= 0.) {
		return;
	}
	const auto fade = (progress < 0.1)
		? progress / 0.1
		: (progress > 0.9)
		? (1. - progress) / 0.1
		: 1.;
	const auto amplitude = dp(1.) * _waveFactor.value(_ringPlaying ? 1. : 0.)
		* std::clamp(fade, 0., 1.);
	p.setPen(QPen(accent, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	if (amplitude < 0.25) {
		p.drawArc(rect, 90 * 16, int(-progress * 360 * 16));
		return;
	}
	const auto length = circle * progress;
	const auto wave = dp(11.);
	const auto steps = std::max(2, int(std::ceil(length / dp(1.))));
	auto path = QPainterPath();
	for (auto i = 0; i <= steps; ++i) {
		const auto along = (i * length) / steps;
		const auto angle = along / radius - M_PI / 2.;
		const auto r = std::sin((along / wave) * 2. * M_PI + _wavePhase)
			* amplitude + radius;
		const auto point = QPointF(
			x + std::cos(angle) * r,
			y + std::sin(angle) * r);
		if (i) {
			path.lineTo(point);
		} else {
			path.moveTo(point);
		}
	}
	p.drawPath(path);
}

bool Widget::ringProgress() const {
	return miniStyle() && Extera::Bool(u"player_mini_ring"_q);
}

void Widget::syncProgressMode() {
	const auto ring = ringProgress();
	const auto changed = std::exchange(_ringMode, ring) != ring;
	if (changed) {
		if (ring) {
			_playbackSlider->cancelChange();
			if (std::exchange(_seekPositionMs, -1) >= 0) {
				updateTimeLabel();
				if (instance()->isSeeking(_type)) {
					instance()->cancelSeeking(_type);
				}
			}
		} else {
			_ringAnimation.stop();
			_waveFactor.stop();
			_ringPlaying = false;
			_playbackSlider->setValue(_ringValue);
		}
		update(ringRect());
	}
	// Zero opacity still repaints the slider and its entire parent strip.
	_playbackSlider->setVisible(!_ringMode && !_shadow->isHidden()
		&& (_type == AudioMsgId::Type::Song || _type == AudioMsgId::Type::Voice));
}

int Widget::miniCoverSize() const {
	return (miniStyle() && !_miniCover.isNull())
		? (st::mediaPlayerHeight - style::ConvertScale(8))
		: 0;
}

int Widget::sliderHeight() const {
	return st::mediaPlayerPlayback.fullWidth;
}

QColor Widget::miniBackground() const {
	return _miniBackground;
}

QColor Widget::miniAccent() const {
	return _miniAccent;
}

void Widget::updateMiniPalette() {
	const auto mini = miniStyle();
	const auto palette = Extera::MakePalette(_miniSeed, false);
	_miniBackground = palette.surface;
	_miniAccent = palette.accent;
	const auto fg = [&](const QColor &color) -> std::optional<QColor> {
		return mini ? std::optional(color) : std::nullopt;
	};
	const auto accent = fg(palette.accent);
	const auto secondary = fg(palette.textSecondary);
	_nameLabel->setTextColorOverride(fg(palette.text));
	if (secondary) {
		_miniStyleOverrides->timeColor.update(*secondary);
		_miniStyleOverrides->time.textFg = _miniStyleOverrides->timeColor.color();
	} else {
		_miniStyleOverrides->time.textFg = st::mediaPlayerTime.textFg;
	}
	_timeLabel->update();
	_playPause->setMiniColor(accent);
	_speedToggle->setMiniColor(accent);
	_volumeToggle->setIconColorOverride(secondary);
	_close->setIconColorOverride(secondary);
	_repeatToggle->setIconColorOverride(
		Core::App().settings().playerRepeatMode() == RepeatMode::None
			? secondary
			: accent);
	_orderToggle->setIconColorOverride(secondary);
	if (_previousTrack) {
		_previousTrack->setIconColorOverride(
			instance()->previousAvailable(_type) ? accent : secondary);
		_nextTrack->setIconColorOverride(
			instance()->nextAvailable(_type) ? accent : secondary);
	}
	if (mini) {
		_miniStyleOverrides->activeColor.update(palette.accent);
		_miniStyleOverrides->trackColor.update(palette.track);
		_miniStyleOverrides->slider.activeFg = _miniStyleOverrides->activeColor.color();
		_miniStyleOverrides->slider.inactiveFg = _miniStyleOverrides->trackColor.color();
		_miniStyleOverrides->slider.disabledFg = _miniStyleOverrides->trackColor.color();
	} else {
		_miniStyleOverrides->slider = st::mediaPlayerPlayback;
	}
	_playbackSlider->update();
	update();
	rightControls()->update();
}

void Widget::refreshMiniCover() {
	const auto request = ++_miniCoverRequest;
	_miniCover = QPixmap();
	_miniSeed = qRgb(128, 128, 128);
	updateMiniPalette();
	updateLabelsGeometry();
	const auto current = instance()->current(_type);
	const auto document = current.audio();
	if (_type != AudioMsgId::Type::Song
		|| !document
		|| !Extera::Bool(u"player_cover_color"_q)) {
		return;
	}
	Extera::LoadPlayerCover(
		document,
		current.contextId(),
		st::mediaPlayerHeight * 2,
		crl::guard(this, [=](const Extera::PlayerCover &cover) {
			if ((request != _miniCoverRequest)
				|| !cover.has
				|| cover.image.isNull()) {
				return;
			}
			const auto size = (st::mediaPlayerHeight - style::ConvertScale(8))
				* style::DevicePixelRatio();
			_miniCover = QPixmap::fromImage(cover.image.scaled(
				size, size, Qt::KeepAspectRatioByExpanding,
				Qt::SmoothTransformation));
			_miniCover.setDevicePixelRatio(style::DevicePixelRatio());
			_miniSeed = cover.seed;
			updateMiniPalette();
			updateLabelsGeometry();
		}));
}

int Widget::getNameLeft() const {
	auto result = st::mediaPlayerPlayLeft + _playPause->width();
	if (_previousTrack) {
		result += _previousTrack->width() + st::mediaPlayerPlaySkip + _nextTrack->width() + st::mediaPlayerPlaySkip;
	}
	result += st::mediaPlayerPadding;
	if (const auto cover = miniCoverSize()) {
		result += cover + st::mediaPlayerPadding;
	}
	return result;
}

int Widget::getNameRight() const {
	return st::mediaPlayerCloseRight
		+ _close->width()
		+ st::mediaPlayerPadding;
}

int Widget::getTimeRight() const {
	auto result = 0;
	result += _volumeToggle->width();
	if (_type == AudioMsgId::Type::Song) {
		result += _repeatToggle->width()
			+ _orderToggle->width();
	}
	if (hasPlaybackSpeedControl()) {
		result += _speedToggle->width();
	}
	result += st::mediaPlayerPadding;
	return result;
}

void Widget::updateLabelsGeometry() {
	const auto left = getNameLeft();
	const auto widthForName = width()
		- left
		- getNameRight();
	_nameLabel->resizeToNaturalWidth(widthForName);
	moveMiniText();

	updateControlsWrapGeometry();
	if (!_volume->isHidden()) {
		updateVolumeGeometry();
	}
}

void Widget::updateRepeatToggleIcon() {
	switch (Core::App().settings().playerRepeatMode()) {
	case RepeatMode::None:
		_repeatToggle->setIconOverride(
			&st::mediaPlayerRepeatDisabledIcon,
			&st::mediaPlayerRepeatDisabledIconOver);
		_repeatToggle->setRippleColorOverride(
			&st::mediaPlayerRepeatDisabledRippleBg);
		break;
	case RepeatMode::One:
		_repeatToggle->setIconOverride(&st::mediaPlayerRepeatOneIcon);
		_repeatToggle->setRippleColorOverride(nullptr);
		break;
	case RepeatMode::All:
		_repeatToggle->setIconOverride(nullptr);
		_repeatToggle->setRippleColorOverride(nullptr);
		break;
	}
	updateMiniPalette();
}

void Widget::checkForTypeChange() {
	auto hasActiveType = [](AudioMsgId::Type type) {
		const auto current = instance()->current(type);
		const auto state = instance()->getState(type);
		return (current == state.id && !IsStoppedOrStopping(state.state));
	};
	if (hasActiveType(AudioMsgId::Type::Voice)) {
		_voiceIsActive = true;
		setType(AudioMsgId::Type::Voice);
	} else if (_type != AudioMsgId::Type::Song
			&& !_voiceIsActive && hasActiveType(AudioMsgId::Type::Song)) {
		setType(AudioMsgId::Type::Song);
	}
}

bool Widget::hasPlaybackSpeedControl() const {
	return _lastSongId.changeablePlaybackSpeed()
		&& Media::Audio::SupportsSpeedControl();
}

void Widget::updateControlsVisibility() {
	_repeatToggle->setVisible(_type == AudioMsgId::Type::Song);
	_orderToggle->setVisible(_type == AudioMsgId::Type::Song);
	_speedToggle->setVisible(hasPlaybackSpeedControl());
	syncProgressMode();
	updateControlsGeometry();
}

void Widget::setType(AudioMsgId::Type type) {
	if (_type != type) {
		_speedController->resetForTrackType();
		const auto previous = _type;
		const auto cancelSeek = (_seekPositionMs >= 0);
		_type = type;
		if (_volumeController) {
			_volumeController->refresh();
		}
		updateVolumeToggleIcon();
		handleSongChange();
		if (cancelSeek && instance()->isSeeking(previous)) {
			instance()->cancelSeeking(previous);
		}
		updateControlsVisibility();
		updateLabelsGeometry();
		handleSongUpdate(instance()->getState(_type));
		updateOverLabelsState(_labelsOver);
		_playlistChangesLifetime = instance()->playlistChanges(
			_type
		) | rpl::on_next([=] {
			handlePlaylistUpdate();
		});
		// maybe the type change causes a change of the button layout
		QResizeEvent event = { size(), size() };
		resizeEvent(&event);
	}
}

void Widget::handleSongUpdate(const TrackState &state) {
	checkForTypeChange();
	if (const auto mini = miniStyle(); mini != _lastMiniStyle) {
		_lastMiniStyle = mini;
		updateLabelsGeometry();
		updateMiniPalette();
	}
	if (state.id.type() != _type || !state.id.audio()) {
		return;
	}

	if (state.id.audio()->loading()) {
		_playbackProgress->updateLoadingState(state.id.audio()->progress());
	} else {
		_playbackProgress->updateState(state);
	}

	auto showPause = ShowPauseIcon(state.state);
	if (instance()->isSeeking(_type)) {
		showPause = true;
	}
	_playPause->setState(state.id.audio()->loading()
		? PlayButton::State::Cancel
		: showPause
		? PlayButton::State::Pause
		: PlayButton::State::Play);
	_playPause->setAccessibleName(showPause
		? tr::lng_shortcuts_media_pause(tr::now)
		: tr::lng_shortcuts_media_play(tr::now));

	{
		const auto ring = _ringMode;
		const auto playing = ring && showPause && !state.id.audio()->loading();
		if (_ringPlaying != playing) {
			_ringPlaying = playing;
			if (ring) {
				_waveFactor.start(
					[=] { update(ringRect()); },
					playing ? 0. : 1.,
					playing ? 1. : 0.,
					crl::time(300));
			}
		}
		if (ring && playing && !_ringAnimation.animating()
			&& isVisible() && !window()->isMinimized() && !anim::Disabled()
			&& !Extera::Bool(u"weak_device_mode"_q)) {
			_waveLast = crl::now();
			_ringAnimation.start();
		}
	}
	if (_lyricsPaused != !showPause) {
		_lyricsPaused = !showPause;
		_lyricIndex = -2;
		if (_lyricsPaused && !_lyrics.empty()) {
			showMiniText();
		}
	}
	updateTimeText(state);
}

void Widget::updateTimeText(const TrackState &state) {
	qint64 display = 0;
	const auto frequency = (state.frequency > 0) ? state.frequency : 1000;
	const auto document = state.id.audio();
	if (!IsStoppedOrStopping(state.state)) {
		display = state.position;
	} else if (state.length) {
		display = state.length;
	} else if (document->song()) {
		display = (document->duration() * frequency) / 1000;
	}

	_lastDurationMs = (state.length * 1000LL) / frequency;
	if (!IsStoppedOrStopping(state.state)) {
		updateLyrics((state.position * 1000LL) / frequency);
	}

	if (document->loading()) {
		const auto progress = document->progress() * 100;
		_time = QString::number(int(base::SafeRound(progress))) + '%';
		_playbackSlider->setDisabled(true);
	} else {
		display = display / frequency;
		_time = Ui::FormatDurationText(display);
		_playbackSlider->setDisabled(false);
	}
	if (_seekPositionMs < 0) {
		updateTimeLabel();
	}
}

void Widget::updateTimeLabel() {
	auto timeLabelWidth = _timeLabel->width();
	if (_seekPositionMs >= 0) {
		auto playAlready = _seekPositionMs / 1000LL;
		_timeLabel->setText(Ui::FormatDurationText(playAlready));
	} else {
		_timeLabel->setText(_time);
	}
	if (timeLabelWidth != _timeLabel->width()) {
		updateLabelsGeometry();
	}
}

void Widget::handleSongChange() {
	const auto current = instance()->current(_type);
	const auto document = current.audio();
	_lastSongFromAnotherSession = document
		&& (document->session().uniqueId()
			!= _controller->session().uniqueId());
	if (!document || _lastSongId.audio() != document
		|| _lastSongId.contextId() != current.contextId()) {
		// A release after a track switch must not seek the new track.
		_playbackSlider->cancelChange();
		_seekPositionMs = -1;
		_lastDurationMs = 0;
	}
	if (!current || !document) {
		_labelsDown = false;
		_titleText = TextWithEntities();
		_lastSongId = AudioMsgId();
		if (_lyricsLoader) {
			_lyricsLoader->cancel();
		}
		_lyrics.clear();
		showMiniText();
		refreshMiniCover();
		return;
	}
	if ((_lastSongId.audio() == document)
		&& (_lastSongId.contextId() == current.contextId())) {
		return;
	}
	_labelsDown = false;
	_lastSongId = current;
	_speedController->reloadFromLookup();

	auto textWithEntities = TextWithEntities();
	if (document->isVoiceMessage() || document->isVideoMessage()) {
		textWithEntities = Ui::Text::FormatVoiceName(
			document,
			current.contextId()).textWithEntities(true);
	} else {
		textWithEntities = Ui::Text::FormatSongNameFor(document)
			.textWithEntities(true);
	}
	_titleText = textWithEntities;
	_lyrics.clear();
	_lyricIndex = -2;
	_lastPosition = 0;
	showMiniText();
	refreshMiniCover();
	if (_type == AudioMsgId::Type::Song) {
		requestLyrics(document);
	} else if (_lyricsLoader) {
		_lyricsLoader->cancel();
	}
	handlePlaylistUpdate();
	updateLabelsGeometry();
}

void Widget::requestLyrics(not_null<DocumentData*> document) {
	const auto song = document->song();
	if (!Extera::Bool(u"player_lyrics"_q) || !song) {
		if (_lyricsLoader) {
			_lyricsLoader->cancel();
		}
		return;
	}
	if (!_lyricsLoader) {
		_lyricsLoader = std::make_unique<Extera::LyricsLoader>([=](
				std::vector<Extera::LyricLine> lines) {
			_lyrics = std::move(lines);
			_lyricIndex = -2;
			updateLyrics(_lastPosition);
		});
	}
	_lyricsLoader->request({
		.artist = song->performer,
		.title = song->title,
		.durationSec = int(document->duration() / 1000),
	});
}

void Widget::updateLyrics(crl::time position) {
	_lastPosition = position;
	if (_lyrics.empty()
		|| _lyricsPaused
		|| _type != AudioMsgId::Type::Song) {
		return;
	}
	if (_lyrics.front().at == Extera::kPlainLine) {
		if (_lyricIndex != -1) {
			_lyricIndex = -1;
			showMiniText();
		}
		return;
	}
	const auto i = std::upper_bound(
		_lyrics.begin(),
		_lyrics.end(),
		position,
		[](crl::time value, const Extera::LyricLine &line) {
			return value < line.at;
		});
	const auto index = int(i - _lyrics.begin()) - 1;
	if (index == _lyricIndex) {
		return;
	}
	_lyricIndex = index;
	showMiniText(index < 0 ? QString() : _lyrics[index].text);
}

void Widget::moveMiniText() {
	_nameLabel->moveToLeft(
		getNameLeft(),
		st::mediaPlayerNameTop - st::mediaPlayerName.style.font->ascent + _lyricOffset);
}

void Widget::showMiniText(const QString &lyric) {
	_lyricAnimation.stop();
	if (lyric.isEmpty()) {
		_nameLabel->setMarkedText(_titleText);
	} else {
		_nameLabel->setText(lyric);
	}
	_nameLabel->resizeToNaturalWidth(width() - getNameLeft() - getNameRight());

	const auto mode = lyric.isEmpty()
		? 0
		: Extera::Int(u"player_mini_lyrics_animation"_q);
	const auto animate = (mode == 1 || mode == 2)
		&& isVisible() && !window()->isMinimized() && !anim::Disabled()
		&& !Extera::Bool(u"am_reduce_motion"_q)
		&& !Extera::Bool(u"weak_device_mode"_q);
	const auto shift = (animate && mode == 2) ? style::ConvertScale(5) : 0;
	_lyricOffset = shift;
	moveMiniText();
	_nameLabel->setOpacity(animate ? 0. : 1.);
	if (animate) {
		_lyricAnimation.start([=](float64 value) {
			_nameLabel->setOpacity(value);
			const auto offset = int(base::SafeRound(shift * (1. - value)));
			if (offset != _lyricOffset) {
				_lyricOffset = offset;
				moveMiniText();
			}
		}, 0., 1., crl::time(180), anim::easeOutCubic);
	}
}

void Widget::handlePlaylistUpdate() {
	const auto previousEnabled = instance()->previousAvailable(_type);
	const auto nextEnabled = instance()->nextAvailable(_type);
	if (!previousEnabled && !nextEnabled) {
		destroyPrevNextButtons();
	} else {
		createPrevNextButtons();
		_previousTrack->setIconOverride(previousEnabled ? nullptr : &st::mediaPlayerPreviousDisabledIcon);
		_previousTrack->setRippleColorOverride(previousEnabled ? nullptr : &st::mediaPlayerBg);
		_previousTrack->setPointerCursor(previousEnabled);
		_nextTrack->setIconOverride(nextEnabled ? nullptr : &st::mediaPlayerNextDisabledIcon);
		_nextTrack->setRippleColorOverride(nextEnabled ? nullptr : &st::mediaPlayerBg);
		_nextTrack->setPointerCursor(nextEnabled);
		updateMiniPalette();
	}
}

void Widget::createPrevNextButtons() {
	if (!_previousTrack) {
		_previousTrack.create(this, st::mediaPlayerPreviousButton);
		_previousTrack->show();
		_previousTrack->setClickedCallback([=]() {
			instance()->previous(_type);
		});
		_previousTrack->setAccessibleName(tr::lng_shortcuts_media_previous(tr::now));
		_nextTrack.create(this, st::mediaPlayerNextButton);
		_nextTrack->show();
		_nextTrack->setClickedCallback([=]() {
			instance()->next(_type);
		});
		_nextTrack->setAccessibleName(tr::lng_shortcuts_media_next(tr::now));
		hidePlaylistOn(_previousTrack);
		hidePlaylistOn(_nextTrack);
		updatePlayPrevNextPositions();
	}
}

void Widget::destroyPrevNextButtons() {
	if (_previousTrack) {
		_previousTrack.destroy();
		_nextTrack.destroy();
		updatePlayPrevNextPositions();
	}
}

} // namespace Player
} // namespace Media
