/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "info/saved/info_saved_music_common.h"

#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_saved_music.h"
#include "data/data_saved_sublist.h"
#include "history/history_item.h"
#include "info/info_controller.h"
#include "info/info_memento.h"
#include "info/profile/info_profile_music_button.h"
#include "info/saved/info_saved_music_widget.h"
#include "ui/text/format_song_document_name.h"
#include "ui/widgets/buttons.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/vertical_list.h"

// AyuGram includes
#include "ayu/ayu_settings.h"
#include "media/player/media_player_instance.h"
#include "ayu/ayu_ui_settings.h"
#include "ayu/ui/components/saved_music.h"
#include "data/data_document.h"
#include "styles/style_info.h"
#include "styles/style_layers.h"

namespace Info::Saved {

namespace {

[[nodiscard]] Profile::MusicButtonData DocumentMusicButtonData(
		not_null<DocumentData*> document, FullMsgId id) {
	const auto name = Ui::Text::FormatSongNameFor(document);

	return {
		.name = name,
		.title = name.composedName().title,
		.performer = name.composedName().performer,
		.msgId = id,
		.mediaView = document->createMediaView(),
	};
}

} // namespace

int MusicRowBottomSkip() {
	return AyuUiSettings::isMaterialSettings()
		? style::ConvertScale(2)
		: st::infoMusicButtonPadding.left();
}

int MusicRowSide() {
	return AyuUiSettings::isMaterialSettings()
		? style::ConvertScale(8)
		: st::infoMusicButtonPadding.left();
}

int MusicRowRadius() {
	return AyuUiSettings::isMaterialSettings()
		? style::ConvertScale(18)
		: AyuUiSettings::dialogRadius(st::boxRadius);
}

rpl::producer<bool> SetupSavedMusic(
		not_null<Ui::VerticalLayout*> container,
		not_null<Info::Controller*> controller,
		not_null<PeerData*> peer,
		rpl::producer<std::optional<QColor>> topBarColor) {
	if (!Data::SavedMusic::Supported(peer->id)) {
		return rpl::single(false);
	}
	const auto side = MusicRowSide();
	const auto wrap = container->add(
		object_ptr<Ui::SlideWrap<Profile::AyuMusicButton>>(
			container,
			object_ptr<Profile::AyuMusicButton>(container),
			style::margins(side, st::infoMusicButtonPadding.top(), side, MusicRowBottomSkip())));
	wrap->hide(anim::type::instant);
	wrap->ease = anim::easeOutCubic;
	wrap->setDuration(250);
	const auto button = wrap->entity();
	std::move(topBarColor) | rpl::on_next([=](std::optional<QColor> color) {
		button->setOverrideBg(color);
	}, button->lifetime());

	// The first item is owned by SavedMusic and can be destroyed before
	// changed() fires. Only keep its id, and resolve it again on a click.
	const auto first = [=]() -> HistoryItem* {
		const auto &list = peer->owner().savedMusic().list(peer->id);
		return list.empty() ? nullptr : list.front().get();
	};
	button->clicks() | rpl::on_next([=](Qt::MouseButton mouseButton) {
		const auto item = first();
		if (!item || button->messageId() != item->fullId()) {
			return;
		}
		if (mouseButton == Qt::RightButton) {
			controller->showSection(Info::Saved::MakeMusic(peer));
		} else if (mouseButton == Qt::MiddleButton) {
			auto &settings = AyuSettings::getInstance();
			settings.setAdaptiveCoverColor(!settings.adaptiveCoverColor());
		} else if (mouseButton == Qt::LeftButton && item->media()) {
			if (const auto document = item->media()->document()) {
				::Media::Player::instance()->playPause(AudioMsgId(document, item->fullId()));
			}
		}
	}, button->lifetime());

	rpl::merge(
		rpl::single(rpl::empty_value()),
		Data::SavedMusicList(peer, nullptr, 1) | rpl::to_empty,
		peer->owner().savedMusic().changed(
		) | rpl::filter(rpl::mappers::_1 == peer->id) | rpl::to_empty
	) | rpl::map([=] {
		const auto item = first();
		return (item && item->media() && item->media()->document())
			? item->fullId()
			: FullMsgId();
	}) | rpl::distinct_until_changed() | rpl::on_next([=](FullMsgId id) {
		const auto item = first();
		if (!id || !item || item->fullId() != id) {
			button->clearData();
			wrap->hide(anim::type::instant);
			return;
		}
		button->updateData(DocumentMusicButtonData(item->media()->document(), id));
		if (!wrap->toggled()) {
			wrap->show(anim::type::normal);
		}
	}, button->lifetime());

	return wrap->toggledValue();
}

} // namespace Info::Saved
