/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "window/window_main_menu.h"

#include "extera/extera_config.h"
#include "extera/extera_plugins.h"
#include "extera/extera_text.h"
#include "extera/extera_feed.h"
#include "extera/extera_navigation.h"
#include "extera/extera_streamer.h"
#include "core/version.h"

#include "api/api_news_feed.h"
#include "apiwrap.h"
#include "base/event_filter.h"
#include "base/qt_signal_producer.h"
#include "boxes/about_box.h"
#include "boxes/contacts_box.h"
#include "boxes/premium_preview_box.h"
#include "calls/group/calls_group_common.h"
#include "calls/calls_box_controller.h"
#include "calls/calls_instance.h"
#include "core/application.h"
#include "core/click_handler_types.h"
#include "core/update_channel.h"
#include "data/data_changes.h"
#include "data/data_folder.h"
#include "data/data_group_call.h"
#include "data/data_session.h"
#include "data/data_stories.h"
#include "data/data_user.h"
#include "info/profile/info_profile_badge.h"
#include "info/profile/info_profile_emoji_status_panel.h"
#include "info/stories/info_stories_widget.h"
#include "info/info_memento.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_app_config.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "settings/sections/settings_advanced.h"
#include "settings/sections/settings_calls.h"
#include "settings/sections/settings_information.h"
#include "settings/settings_common.h"
#include "storage/localstorage.h"
#include "storage/storage_account.h"
#include "support/support_templates.h"
#include "ui/boxes/confirm_box.h"
#include "ui/controls/button_context_menu.h"
#include "ui/controls/swipe_handler.h"
#include "ui/controls/userpic_button.h"
#include "ui/effects/snowflakes.h"
#include "ui/power_saving.h"
#include "ui/effects/toggle_arrow.h"
#include "ui/text/text_options.h"
#include "ui/widgets/menu/menu_add_action_callback_factory.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/widgets/shadow.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/delayed_activation.h"
#include "ui/new_badges.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/unread_badge_paint.h"
#include "ui/vertical_list.h"
#include "wallet/wallet_panel.h"
#include "window/themes/window_theme.h"
#include "window/window_controller.h"
#include "window/window_main_menu_helpers.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

#include "styles/style_chat.h" // popupMenuExpandedSeparator
#include "styles/style_dialogs.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_wallet.h"
#include "styles/style_window.h"
#include "styles/style_window_main_menu.h"

#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtGui/QWindow>

// AyuGram includes
#include "settings/settings_tiles.h"
#include "ayu/ayu_settings.h"
#include "ayu/utils/telegram_helpers.h"
#include "ayu/features/project_badges/project_badges.h"
#include "boxes/abstract_box.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"
#include <QtCore/QRegularExpression>
#include "styles/style_ayu_icons.h"
#include "lang_auto.h"
#include "ayu/ui/settings/settings_main.h"
#include "styles/style_info.h"

// AyuGram includes
#include "ayu/ayu_ui_settings.h"
#include "ui/effects/animation_value.h"



namespace Window {
namespace {

constexpr auto kPlayStatusLimit = 12;

[[nodiscard]] bool CanCheckSpecialEvent() {
	static const auto result = [] {
		const auto now = QDate::currentDate();
		return (now.month() == 12) || (now.month() == 1 && now.day() == 1);
	}();
	return result;
}

[[nodiscard]] bool CheckSpecialEvent() {
	const auto now = QDate::currentDate();
	return (now.month() == 12 && now.day() >= 24)
		|| (now.month() == 1 && now.day() == 1);
}

[[nodiscard]] rpl::producer<TextWithEntities> SetStatusLabel(
		not_null<Main::Session*> session) {
	return rpl::single(Extera::Text(
		u"Настройки HeartGram"_q,
		u"HeartGram Settings"_q)
	) | rpl::map([](const QString& text) {
		return tr::link(text);
	});
}

} // namespace

class MainMenu::ToggleAccountsButton final : public Ui::AbstractButton {
public:
	ToggleAccountsButton(QWidget *parent, not_null<Main::Account*> current);

	[[nodiscard]] int rightSkip() const {
		return _rightSkip.current();
	}
	[[nodiscard]] rpl::producer<int> rightSkipValue() const {
		return _rightSkip.value();
	}

private:
	void paintEvent(QPaintEvent *e) override;
	void paintUnreadBadge(QPainter &p);

	void validateUnreadBadge();
	[[nodiscard]] QString computeUnreadBadge() const;

	const not_null<Main::Account*> _current;
	rpl::variable<int> _rightSkip = 0;
	Ui::Animations::Simple _toggledAnimation;
	bool _toggled = false;

	QString _unreadBadge;
	bool _unreadBadgeStale = false;

};

class MainMenu::ResetScaleButton final : public Ui::AbstractButton {
public:
	ResetScaleButton(QWidget *parent);

protected:
	void paintEvent(QPaintEvent *e) override;

	static constexpr auto kText = "100%";

};

MainMenu::ToggleAccountsButton::ToggleAccountsButton(
	QWidget *parent,
	not_null<Main::Account*> current)
: AbstractButton(parent)
, _current(current) {
	rpl::single(rpl::empty) | rpl::then(
		Core::App().unreadBadgeChanges()
	) | rpl::on_next([=] {
		_unreadBadgeStale = true;
		if (!_toggled) {
			validateUnreadBadge();
			update();
		}
	}, lifetime());

	auto &settings = Core::App().settings();
	if (Core::App().domain().accounts().size() < 2
		&& settings.mainMenuAccountsShown()) {
		settings.setMainMenuAccountsShown(false);
	}
	settings.mainMenuAccountsShownValue(
	) | rpl::filter([=](bool value) {
		return (_toggled != value);
	}) | rpl::on_next([=](bool value) {
		_toggled = value;
		_toggledAnimation.start(
			[=] { update(); },
			_toggled ? 0. : 1.,
			_toggled ? 1. : 0.,
			st::slideWrapDuration);
		validateUnreadBadge();
	}, lifetime());
	_toggledAnimation.stop();
}

void MainMenu::ToggleAccountsButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	const auto path = Ui::ToggleUpDownArrowPath(
		0. + width() - st::mainMenuTogglePosition.x(),
		0. + height() - st::mainMenuTogglePosition.y(),
		st::mainMenuToggleSize,
		st::mainMenuToggleFourStrokes,
		_toggledAnimation.value(_toggled ? 1. : 0.));

	auto hq = PainterHighQualityEnabler(p);
	p.fillPath(path, st::windowSubTextFg);

	paintUnreadBadge(p);
}

void MainMenu::ToggleAccountsButton::paintUnreadBadge(QPainter &p) {
	const auto progress = 1. - _toggledAnimation.value(_toggled ? 1. : 0.);
	if (!progress) {
		return;
	}
	validateUnreadBadge();
	if (_unreadBadge.isEmpty()) {
		return;
	}

	auto st = Settings::Badge::Style();
	const auto right = width()
		- st::mainMenuTogglePosition.x()
		- st::mainMenuToggleSize * 3;
	const auto top = height()
		- st::mainMenuTogglePosition.y()
		- st::mainMenuBadgeSize / 2;
	p.setOpacity(progress);
	Ui::PaintUnreadBadge(p, _unreadBadge, right, top, st);
}

void MainMenu::ToggleAccountsButton::validateUnreadBadge() {
	const auto base = st::mainMenuTogglePosition.x()
		+ 2 * st::mainMenuToggleSize;
	if (_toggled) {
		_rightSkip = base;
		return;
	} else if (!_unreadBadgeStale) {
		return;
	}
	_unreadBadge = computeUnreadBadge();

	auto skip = base;
	if (!_unreadBadge.isEmpty()) {
		const auto st = Settings::Badge::Style();
		skip += 2 * st::mainMenuToggleSize
			+ Ui::CountUnreadBadgeSize(_unreadBadge, st).width();
	}
	_rightSkip = skip;
}

QString MainMenu::ToggleAccountsButton::computeUnreadBadge() const {
	const auto state = OtherAccountsUnreadStateCurrent(_current);
	return state.allMuted
		? QString()
		: (state.count > 0)
		? Lang::FormatCountToShort(state.count).string
		: QString();
}

MainMenu::ResetScaleButton::ResetScaleButton(QWidget *parent)
: AbstractButton(parent) {
	const auto margin = st::mainMenuCloudButton.height
		- st::mainMenuCloudSize;
	const auto textWidth = st::mainMenuResetScaleFont->width(kText);
	const auto innerWidth = st::mainMenuResetScaleLeft
		+ textWidth
		+ st::mainMenuResetScaleRight;
	const auto width = margin + innerWidth;
	resize(width, st::mainMenuCloudButton.height);
}

void MainMenu::ResetScaleButton::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);

	const auto innerHeight = st::mainMenuCloudSize;
	const auto radius = innerHeight / 2;
	const auto margin = st::mainMenuCloudButton.height
		- st::mainMenuCloudSize;
	const auto textWidth = st::mainMenuResetScaleFont->width(kText);
	const auto innerWidth = st::mainMenuResetScaleLeft
		+ textWidth
		+ st::mainMenuResetScaleRight;
	const auto left = margin / 2;
	const auto top = margin / 2;
	p.setPen(Qt::NoPen);
	p.setBrush(st::mainMenuCloudBg);
	p.drawRoundedRect(left, top, innerWidth, innerHeight, radius, radius);

	st::settingsIconInterfaceScale.paint(
		p,
		left + st::mainMenuResetScaleIconLeft,
		top + ((innerHeight - st::settingsIconInterfaceScale.height()) / 2),
		width(),
		st::mainMenuCloudFg->c);

	p.setFont(st::mainMenuResetScaleFont);
	p.setPen(st::mainMenuCloudFg);
	p.drawText(
		left + st::mainMenuResetScaleLeft,
		top + st::mainMenuResetScaleTop + st::mainMenuResetScaleFont->ascent,
		kText);
}

MainMenu::MainMenu(
	QWidget *parent,
	not_null<SessionController*> controller)
: LayerWidget(parent)
, _controller(controller)
, _userpicButton(
	this,
	_controller->session().user(),
	st::mainMenuUserpic)
, _toggleAccounts(this, &controller->session().account())
, _setEmojiStatus(this, SetStatusLabel(&controller->session()))
, _emojiStatusPanel(std::make_unique<Info::Profile::EmojiStatusPanel>())
, _badge(std::make_unique<Info::Profile::Badge>(
	this,
	st::settingsInfoPeerBadge,
	&controller->session(),
	rpl::combine(
		Info::Profile::BadgeContentForPeer(controller->session().user()),
		Extera::Config::Instance().boolChanges(u"hide_status"_q)
	) | rpl::map([](Info::Profile::Badge::Content content, bool hide) {
		return hide ? Info::Profile::Badge::Content() : content;
	}),
	_emojiStatusPanel.get(),
	[=] { return controller->isGifPausedAtLeastFor(GifPauseReason::Layer); },
	kPlayStatusLimit,
	Info::Profile::BadgeType::Premium))
, _exteraBadge(std::make_unique<Info::Profile::Badge>(
	this,
	st::infoPeerBadge,
	&controller->session(),
	ExteraBadgeTypeFromPeer(controller->session().user()),
	nullptr,
	[=] { return controller->isGifPausedAtLeastFor(GifPauseReason::Layer); },
	0,
	Info::Profile::BadgeType::Extera | Info::Profile::BadgeType::ExteraSupporter | Info::Profile::BadgeType::ExteraCustom))
, _projectBadge(std::make_unique<Info::Profile::Badge>(
	this,
	st::infoPeerBadge,
	&controller->session(),
	ProjectBadges::BadgeContent(controller->session().user()),
	nullptr,
	[=] { return controller->isGifPausedAtLeastFor(GifPauseReason::Layer); }))
, _scroll(this, st::defaultSolidScroll)
, _inner(_scroll->setOwnedWidget(
	object_ptr<Ui::VerticalLayout>(_scroll.data())))
, _topShadowSkip(_inner->add(
	object_ptr<Ui::FixedHeightWidget>(_inner.get(), st::lineWidth)))
, _accounts(_inner->add(object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
	_inner.get(),
	object_ptr<Ui::VerticalLayout>(_inner.get()))))
, _shadow(_inner->add(object_ptr<Ui::SlideWrap<Ui::PlainShadow>>(
	_inner.get(),
	object_ptr<Ui::PlainShadow>(_inner.get()))))
, _menu(_inner->add(
	object_ptr<Ui::VerticalLayout>(_inner.get()),
	{ 0, st::mainMenuSkip, 0, 0 }))
, _footer(_inner->add(object_ptr<Ui::RpWidget>(_inner.get())))
, _telegram(
	Ui::CreateChild<Ui::FlatLabel>(_footer.get(), st::mainMenuTelegramLabel))
, _version(AddVersionLabel(_footer)) {
	setAttribute(Qt::WA_OpaquePaintEvent);

	setupUserpicButton();
	setupAccountsToggle();
	setupSetEmojiStatus();
	setupAccounts();
	setupArchive();
	setupMenu();

	const auto shadow = Ui::CreateChild<Ui::PlainShadow>(this);
	shadow->setProperty("hgDrawerLine", true);
	_shadow->entity()->setProperty("hgDrawerLine", true);
	widthValue(
	) | rpl::on_next([=](int width) {
		const auto line = st::lineWidth;
		shadow->setGeometry(0, st::mainMenuCoverHeight - line, width, line);
	}, shadow->lifetime());

	_nightThemeSwitch.setCallback([this] {
		if (!_nightThemeToggle) {
			return;
		}

		const auto nightMode = Window::Theme::IsNightMode();
		if (_nightThemeToggle->toggled() != nightMode) {
			Window::Theme::ToggleNightMode();
			Window::Theme::KeepApplied();
		}
	});

	rpl::combine(
		_footer->heightValue(),
		_telegram->heightValue(),
		_version->heightValue()
	) | rpl::on_next([=] {
		_telegram->moveToLeft(st::mainMenuFooterLeft, _footer->height() - st::mainMenuTelegramBottom - _telegram->height());
		_version->moveToLeft(st::mainMenuFooterLeft, _footer->height() - st::mainMenuVersionBottom - _version->height());
	}, _footer->lifetime());

	rpl::combine(
		heightValue(),
		_accounts->heightValue(),
		_shadow->heightValue(),
		_menu->heightValue()
	) | rpl::on_next([=] {
		updateInnerControlsGeometry();
	}, _inner->lifetime());

	_telegram->setMarkedText(tr::link(
		u"HeartGram Desktop"_q,
		u"https://t.me/whyheartone"_q));
	_telegram->setLinksTrusted();
	// The canary version is too long for the "Version {version}" form.
	_version->setMarkedText(
		tr::link(
			Core::BuildIsCanary
				? currentVersionShortText()
				: tr::lng_settings_current_version(
					tr::now,
					lt_version,
					currentVersionShortText()),
			1) // Link 1.
		.append(QChar(' '))
		.append(QChar(8211))
		.append(QChar(' '))
		.append(tr::link(tr::lng_menu_about(tr::now), 2))); // Link 2.
	_version->setLink(
		1,
		std::make_shared<UrlClickHandler>(Core::App().changelogLink()));
	_version->setLink(
		2,
		std::make_shared<LambdaClickHandler>([=] {
			controller->show(Box(AboutBox, controller));
		}));

	parentResized();

	rpl::combine(
		_toggleAccounts->rightSkipValue(),
		rpl::single(rpl::empty) | rpl::then(_badge->updated()),
		rpl::single(rpl::empty) | rpl::then(_exteraBadge->updated()),
		rpl::single(rpl::empty) | rpl::then(_projectBadge->updated())
	) | rpl::on_next([=] {
		moveBadge();
	}, lifetime());
	_badge->setPremiumClickCallback([=] {
		chooseEmojiStatus();
	});
	{
		const auto user = controller->session().user();
		const auto isCustomBadge = isCustomBadgePeer(getBareID(user));
		const auto isExtera = isExteraPeer(getBareID(user));
		const auto isSupporter = isSupporterPeer(getBareID(user));
		if (isExtera || isSupporter || isCustomBadge) {
			_exteraBadge->setPremiumClickCallback(badgeClickHandler(user));
		}
		_projectBadge->setPremiumClickCallback(
			ProjectBadges::ClickHandler(user));
	}

	_controller->session().downloaderTaskFinished(
	) | rpl::on_next([=] {
		update();
	}, lifetime());

	initResetScaleButton();

	// A transparent overlay leaves the existing cover, name and hit targets intact.
	const auto effects = Ui::CreateChild<Ui::RpWidget>(this);
	effects->setAttribute(Qt::WA_TransparentForMouseEvents);
	effects->lower();
	widthValue() | rpl::on_next([=](int w) {
		effects->setGeometry(0, 0, w, st::mainMenuCoverHeight);
	}, effects->lifetime());
	const auto particles = effects->lifetime().make_state<Ui::WallpaperSnow>(effects);
	const auto kind = effects->lifetime().make_state<int>(0);
	rpl::combine(
		Extera::Config::Instance().intChanges(u"menu_effect"_q),
		Window::Theme::IsNightModeValue(),
		_showFinished.value()
	) | rpl::on_next([=](int choice, bool night, bool shown) {
		const auto holiday = choice == Extera::Seasonal::kHoliday && night
			&& CanCheckSpecialEvent() && CheckSpecialEvent();
		*kind = Extera::Seasonal::Effect(choice, true, holiday);
		if (!shown || !*kind) {
			particles->stop();
		}
		effects->setVisible(shown && *kind != 0);
		effects->update();
	}, effects->lifetime());
	Extera::Config::Instance().changes() | rpl::on_next([=](const QString &key) {
		if (key.startsWith(u"menu_effect"_q) || key == u"weak_device_mode"_q) {
			effects->update();
		}
	}, effects->lifetime());
	PowerSaving::Changes() | rpl::on_next([=] { effects->update(); }, effects->lifetime());
	effects->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(effects);
		const auto &config = Extera::Config::Instance();
		particles->paint(p, config.weakDevice(), *kind, config.particles(true));
	}, effects->lifetime());

	setupSwipe();
}

MainMenu::~MainMenu() = default;

void MainMenu::moveBadge() {
	const auto badgeWidth = _badge->widget()
		? _badge->widget()->width()
		: 0;
	const auto exteraBadgeWidth = (_exteraBadge->widget()
		? _exteraBadge->widget()->width()
		: 0) + (_projectBadge->widget()
		? _projectBadge->widget()->width()
		: 0);
	if (!badgeWidth && !exteraBadgeWidth) {
		return;
	}
	const auto nameGap = badgeWidth ? st::semiboldFont->spacew : 0;
	const auto exteraGap = exteraBadgeWidth
		? st::infoVerifiedCheckPosition.x()
		: 0;
	const auto reserved = nameGap
		+ badgeWidth
		+ exteraGap
		+ exteraBadgeWidth;
	const auto available = width()
		- st::mainMenuCoverNameLeft
		- _toggleAccounts->rightSkip()
		- reserved;
	const auto nameLeft = st::mainMenuCoverNameLeft;
	const auto nameEnd = nameLeft
		+ std::min(_name.maxWidth(), available);
	if (_badge->widget()) {
		_badge->move(
			nameEnd + nameGap,
			st::mainMenuCoverNameTop,
			st::mainMenuCoverNameTop + st::semiboldFont->height);
	}
	const auto exteraOnly = _exteraBadge->widget()
		? _exteraBadge->widget()->width()
		: 0;
	if (_exteraBadge->widget()) {
		_exteraBadge->move(
			nameEnd + nameGap + badgeWidth,
			st::mainMenuCoverNameTop,
			st::mainMenuCoverNameTop + st::semiboldFont->height);
	}
	if (_projectBadge->widget()) {
		_projectBadge->move(
			nameEnd + nameGap + badgeWidth + exteraOnly
				- (exteraOnly ? st::infoVerifiedCheckPosition.x() : 0),
			st::mainMenuCoverNameTop,
			st::mainMenuCoverNameTop + st::semiboldFont->height);
	}
}

void MainMenu::setupArchive() {
	using namespace Settings;

	const auto controller = _controller;
	const auto folder = [=] {
		return controller->session().data().folderLoaded(Data::Folder::kId);
	};
	const auto showArchive = [=](Qt::KeyboardModifiers modifiers) {
		if (const auto f = folder()) {
			if (modifiers & Qt::ControlModifier) {
				controller->showInNewWindow(Window::SeparateId(
					Window::SeparateType::Archive,
					&controller->session()));
			} else {
				controller->openFolder(f);
			}
			controller->window().hideSettingsAndLayer();
			controller->removeLayerBlackout();
		}
	};
	const auto checkArchive = [=] {
		const auto f = folder();
		return f
			&& (!f->chatsList()->empty() || f->storiesCount() > 0)
			&& controller->session().settings().archiveInMainMenu();
	};

	const auto wrap = _menu->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			_menu,
			object_ptr<Ui::VerticalLayout>(_menu)));
	const auto inner = wrap->entity();
	wrap->toggle(checkArchive(), anim::type::instant);

	const auto button = AddButtonWithIcon(
		inner,
		tr::lng_archived_name(),
		st::mainMenuButton,
		{ &st::menuIconArchiveOpen });
	inner->add(
		object_ptr<Ui::PlainShadow>(inner),
		{ 0, st::mainMenuSkip, 0, st::mainMenuSkip }
	)->setProperty("hgDrawerLine", true);
	button->setAcceptBoth(true);
	button->clicks(
	) | rpl::on_next([=](Qt::MouseButton which) {
		if (which == Qt::LeftButton) {
			showArchive(button->clickModifiers());
			return;
		} else if (which != Qt::RightButton) {
			return;
		}
		_contextMenu = base::make_unique_q<Ui::PopupMenu>(
			this,
			st::popupMenuExpandedSeparator);
		Window::FillDialogsEntryMenu(
			_controller,
			Dialogs::EntryState{
				.key = folder(),
				.section = Dialogs::EntryState::Section::ContextMenu,
			},
			Ui::Menu::CreateAddActionCallback(_contextMenu));
		_contextMenu->popup(QCursor::pos());
	}, button->lifetime());

	const auto now = folder();
	auto folderValue = now
		? (rpl::single(now) | rpl::type_erased)
		: controller->session().data().chatsListChanges(
		) | rpl::filter([](Data::Folder *folder) {
			return folder && (folder->id() == Data::Folder::kId);
		}) | rpl::take(1);

	using namespace Settings;
	Badge::AddUnread(button, rpl::single(rpl::empty) | rpl::then(std::move(
		folderValue
	) | rpl::map([=](not_null<Data::Folder*> folder) {
		return folder->owner().chatsList(folder)->unreadStateChanges();
	}) | rpl::flatten_latest() | rpl::to_empty) | rpl::map([=] {
		const auto loaded = folder();
		const auto state = loaded
			? loaded->chatListBadgesState()
			: Dialogs::BadgesState();
		return Badge::UnreadBadge{ state.unreadCounter, true };
	}));

	rpl::merge(
		controller->session().data().chatsListChanges(
		) | rpl::filter([](Data::Folder *folder) {
			return folder && (folder->id() == Data::Folder::kId);
		}) | rpl::to_empty,
		controller->session().data().stories().sourcesChanged(
			Data::StorySourcesList::Hidden
		)
	) | rpl::on_next([=] {
		const auto isArchiveVisible = checkArchive();
		wrap->toggle(isArchiveVisible, anim::type::normal);
		if (!isArchiveVisible) {
			_contextMenu = nullptr;
		}
		update();
	}, lifetime());
}

void MainMenu::setupUserpicButton() {
	_userpicButton->setClickedCallback([=] { toggleAccounts(); });
	_userpicButton->show();
}

void MainMenu::toggleAccounts() {
	auto &settings = Core::App().settings();
	const auto shown = !settings.mainMenuAccountsShown();
	settings.setMainMenuAccountsShown(shown);
	Core::App().saveSettingsDelayed();
}

void MainMenu::setupAccounts() {
	const auto inner = _accounts->entity();
	Settings::AttachTiles(inner);

	inner->add(object_ptr<Ui::FixedHeightWidget>(inner, st::mainMenuSkip));
	auto events = Settings::SetupAccounts(inner, _controller);
	inner->add(object_ptr<Ui::FixedHeightWidget>(inner, st::mainMenuSkip));

	std::move(
		events.closeRequests
	) | rpl::on_next([=] {
		closeLayer();
	}, inner->lifetime());

	_accounts->toggleOn(Core::App().settings().mainMenuAccountsShownValue());
	_accounts->finishAnimating();

	_shadow->setDuration(0)->toggleOn(_accounts->shownValue());
}

void MainMenu::setupAccountsToggle() {
	_toggleAccounts->show();
	_toggleAccounts->setAcceptBoth();
	_toggleAccounts->addClickHandler([=](Qt::MouseButton button) {
		if (button == Qt::LeftButton) {
			toggleAccounts();
		}
	});
}

void MainMenu::setupSetEmojiStatus() {
	_setEmojiStatus->overrideLinkClickHandler([=] {
		_controller->showSettings(Settings::AyuMain::Id());
	});
}

void MainMenu::parentResized() {
	resize(st::mainMenuWidth, parentWidget()->height());
}

void MainMenu::showFinished() {
	_showFinished = true;

	_controller->checkHighlightControl(
		u"main-menu/emoji-status"_q,
		_setEmojiStatus,
		Settings::SubsectionTitleHighlight());
	_controller->checkHighlightControl(
		u"main-menu/night-mode"_q,
		_nightThemeToggle);
}

void MainMenu::setupMenu() {
	using namespace Settings;

	Ui::SettingsButton::AddCompactStyle(&st::mainMenuButton);
	Ui::SettingsButton::AddCompactStyle(&st::mainMenuAddAccountButton);

	AttachTiles(_menu);

	const auto &settings = AyuSettings::getInstance();

	const auto controller = _controller;
	const auto addAction = [&](
			rpl::producer<QString> text,
			IconDescriptor &&descriptor) {
		return AddButtonWithIcon(
			_menu,
			std::move(text),
			st::mainMenuButton,
			std::move(descriptor));
	};
	const auto tag = [&](const char *id) {
		if (const auto count = _menu->count()) {
			_menu->widgetAt(count - 1)->setProperty(
				"extera_menu_id",
				QString::fromLatin1(id));
		}
	};
	const auto addToggledAction = [&](
			rpl::producer<QString> text,
			IconDescriptor &&descriptor,
			rpl::producer<bool> shown) {
		const auto result = _menu->add(
			object_ptr<Ui::SlideWrap<Ui::SettingsButton>>(
				_menu,
				CreateButtonWithIcon(
					_menu,
					std::move(text),
					st::mainMenuButton,
					std::move(descriptor))));
		result->toggleOn(std::move(shown), anim::type::instant);
		result->finishAnimating();
		return result->entity();
	};
	const auto addBadgedAction = [&](
			rpl::producer<QString> text,
			IconDescriptor &&descriptor,
			rpl::producer<bool> shown,
			QDate firstPublicReleaseDateWithBadge) {
		const auto result = addToggledAction(
			rpl::duplicate(text),
			std::move(descriptor),
			std::move(shown));
		Ui::NewBadge::AddAfterButtonText(
			result,
			std::move(text),
			st::mainMenuButton,
			firstPublicReleaseDateWithBadge);
		return result;
	};
	if (!_controller->session().supportMode()) {
		_menu->add(
			CreateButtonWithIcon(
				_menu,
				tr::lng_menu_my_profile(),
				st::mainMenuButton,
				{ &st::menuIconProfile })
		)->setClickedCallback([=] {
			controller->showSection(
				Info::Stories::MakeMyProfile(controller->session().user()));
		});
		tag("profile");
		if (controller->session().user()->isBot()) {
			addAction(tr::lng_extera_bot_tools(), { &st::menuIconChannel }
			)->setClickedCallback([=] {
				const auto id = QString::number(controller->session().userId().bare);
				const auto name = controller->session().user()->username();
				controller->show(Box([=](not_null<Ui::GenericBox*> box) {
					box->setWidth(st::boxWideWidth);
					box->setTitle(tr::lng_extera_bot_tools());
					const auto addActionRow = [=](rpl::producer<QString> text) {
						return box->addRow(object_ptr<Ui::SettingsButton>(
							box, std::move(text), st::settingsButtonNoIcon), QMargins());
					};
					box->addRow(object_ptr<Ui::FlatLabel>(
						box,
						rpl::single((name.isEmpty() ? QString() : u"@"_q + name + u"\n"_q)
							+ u"ID "_q + id),
						st::boxLabel))->setSelectable(true);
					addActionRow(tr::lng_extera_bot_copy_id())->setClickedCallback([=] {
						QGuiApplication::clipboard()->setText(id);
						controller->showToast(tr::lng_extera_bot_copied(tr::now));
					});
					if (!name.isEmpty()) {
						const auto field = box->addRow(object_ptr<Ui::InputField>(
							box,
							st::defaultInputField,
							tr::lng_extera_bot_payload()));
						addActionRow(tr::lng_context_copy_link())->setClickedCallback([=] {
							const auto value = field->getLastText().trimmed();
							static const auto valid = QRegularExpression(
								u"^[A-Za-z0-9_-]{0,64}$"_q);
							if (!valid.match(value).hasMatch()) {
								field->showError();
								return;
							}
							QGuiApplication::clipboard()->setText(u"https://t.me/"_q
								+ name + (value.isEmpty() ? QString() : u"?start="_q + value));
							controller->showToast(tr::lng_username_copied(tr::now));
						});
					}
					box->addButton(tr::lng_close(), [=] { box->closeBox(); });
				}));
			});
		}

		if (!controller->session().user()->isBot() && settings.showBotsInDrawer()) {
			SetupMenuBots(_menu, controller);
		}

		_menu->add(
			object_ptr<Ui::PlainShadow>(_menu),
			{ 0, st::mainMenuSkip, 0, st::mainMenuSkip }
		)->setProperty("hgDrawerLine", true);

		AddMyChannelsBox(addAction(
			tr::lng_create_group_title(),
			{ &st::menuIconGroups }
		), controller, true)->addClickHandler([=](Qt::MouseButton which) {
			if (which == Qt::LeftButton) {
				controller->showNewGroup();
			}
		});
		tag("new_group");

		AddMyChannelsBox(addAction(
			tr::lng_create_channel_title(),
			{ &st::menuIconChannel }
		), controller, false)->addClickHandler([=](Qt::MouseButton which) {
			if (which == Qt::LeftButton) {
				controller->showNewChannel();
			}
		});
		tag("new_channel");

		{
			addAction(
				tr::lng_menu_contacts(),
				{ &st::menuIconUserShow }
			)->setClickedCallback([=] {
				controller->show(PrepareContactsBox(controller));
			});
			tag("contacts");
		}
		{
			addAction(
				tr::lng_menu_calls(),
				{ &st::menuIconPhone }
			)->setClickedCallback([=] {
				::Calls::ShowCallsBox(controller);
			});
			tag("calls");
		}
		{
			addAction(
				tr::lng_saved_messages(),
				{ &st::menuIconSavedMessages }
			)->setClickedCallback([=] {
				controller->showPeerHistory(controller->session().user());
			});
			tag("saved");
		}
		if (Extera::Bool(u"feed_in_menu"_q)) {
			const auto feed = addAction(
				tr::lng_extera_feed(),
				{ &st::menuIconChannel });
			feed->setClickedCallback([=] {
				Extera::ShowChannelFeed(controller);
			});
			tag("feed");
			if (const auto unread = Extera::FeedUnreadCount(
					&controller->session())) {
				const auto text = QString::number(unread);
				const auto &font = st::dialogsUnreadFont;
				const auto height = st::dialogsUnreadHeight;
				const auto width = std::max(
					height,
					font->width(text) + 2 * st::dialogsUnreadPadding);
				const auto badge = Ui::CreateChild<Ui::RpWidget>(feed.get());
				badge->resize(width, height);
				badge->setAttribute(Qt::WA_TransparentForMouseEvents);
				badge->paintRequest() | rpl::on_next([=] {
					auto p = QPainter(badge);
					auto hq = PainterHighQualityEnabler(p);
					p.setPen(Qt::NoPen);
					p.setBrush(st::dialogsUnreadBgMuted);
					p.drawRoundedRect(
						badge->rect(),
						height / 2.,
						height / 2.);
					p.setPen(st::dialogsUnreadFg);
					p.setFont(font);
					p.drawText(badge->rect(), Qt::AlignCenter, text);
				}, badge->lifetime());
				feed->sizeValue() | rpl::on_next([=](QSize size) {
					badge->moveToRight(
						st::mainMenuButton.padding.right(),
						(size.height() - height) / 2,
						size.width());
				}, badge->lifetime());
			}
		}
		addAction(
			tr::lng_extera_plugins(),
			{ &st::exteraIconPlugins }
		)->setClickedCallback([=] {
			UrlClickHandler::Open(u"tg://settings/heartgram/plugins"_q);
		});
		tag("plugins");
		if (Extera::Plugins::Subscription(Extera::Plugins::Event::Menus)) {
			auto context = Extera::Plugins::ChatMenuContext(controller->session().user());
			context.insert(u"peer"_q, 0);
			for (const auto &item : Extera::Plugins::MenuItems(u"drawer_menu"_q, context)) {
				addAction(rpl::single(item.text), { &st::exteraIconPlugins }
				)->setClickedCallback([=] {
					Extera::Plugins::ClickMenuItem(item, context);
				});
			}
		}

		{
			addAction(
				tr::ayu_LReadMessages(),
				{&st::ayuLReadMenuIcon}
			)->setClickedCallback([=]() mutable
			{
				auto &ghost = AyuSettings::ghost(&controller->session());
				const auto prev = ghost.sendReadMessages();
				ghost.setSendReadMessages(false);

				const auto chats = controller->session().data().chatsList();
				MarkAsReadChatList(chats);

				ghost.setSendReadMessages(prev);
			});
			tag("lread");
		}

		{
			auto callback = [=](Fn<void()> &&close) mutable {
				auto &ghost = AyuSettings::ghost(&controller->session());
				const auto prev = ghost.sendReadMessages();
				ghost.setSendReadMessages(true);

				auto chats = controller->session().data().chatsList();
				MarkAsReadChatList(chats);

				// slight delay for forums to send packets
				dispatchToMainThread(crl::guard(controller, [=] {
					auto &ghost = AyuSettings::ghost(&controller->session());
					ghost.setSendReadMessages(prev);
				}), 200);
				close();
			};

			addAction(
				tr::ayu_SReadMessages(),
				{&st::ayuSReadMenuIcon}
			)->setClickedCallback([=]
			{
				auto box = Ui::MakeConfirmBox({
					.text = tr::ayu_ReadConfirmationBoxQuestion(),
					.confirmed = callback,
					.confirmText = tr::ayu_ReadConfirmationBoxActionText()
				});
				Ui::show(std::move(box));
			});
			tag("sread");
		}
		if (!controller->session().user()->isBot()) {
			const auto session = &controller->session();
			addToggledAction(
				tr::lng_wallet_menu(),
				{ &st::walletMenuIcon },
				session->appConfig().value(
				) | rpl::map([=] {
					return session->appConfig().walletAvailable();
				}) | rpl::distinct_until_changed()
			)->setClickedCallback([=] {
				controller->window().hideSettingsAndLayer();
				Wallet::ShowWallet(session);
			});
			tag("wallet");
			const auto showNews = [=](Qt::KeyboardModifiers modifiers) {
				controller->window().hideSettingsAndLayer();
				if (!(modifiers & Qt::ControlModifier)) {
					controller->openNews();
				} else if (Api::NewsAvailable(session)) {
					controller->showInNewWindow(Window::SeparateId(
						Window::SeparateType::News,
						session));
				}
				controller->removeLayerBlackout();
			};
			const auto news = addBadgedAction(
				tr::lng_menu_news(),
				{ &st::menuIconNews },
				Api::NewsAvailableValue(session),
				Extera::Bool(u"hide_news_badge"_q) ? QDate() : QDate(2026, 12, 3));
			tag("news");
			news->setClickedCallback([=] {
				showNews(news->clickModifiers());
			});
			Ui::SetupButtonContextMenu(news, &st::popupMenuWithIcons, [=](
					not_null<Ui::PopupMenu*> menu) {
				menu->addAction(
					tr::lng_context_new_window(tr::now),
					[=] {
						Ui::PreventDelayedActivation();
						showNews(Qt::ControlModifier);
					},
					&st::menuIconNewWindow);
			});
		}
	} else {
		addAction(
			tr::lng_profile_add_contact(),
			{ &st::menuIconProfile }
		)->setClickedCallback([=] {
			controller->showAddContact();
		});
		addAction(
			rpl::single(u"Fix chats order"_q),
			{ &st::menuIconPin }
		)->toggleOn(rpl::single(
			_controller->session().settings().supportFixChatsOrder()
		))->toggledChanges(
		) | rpl::on_next([=](bool fix) {
			_controller->session().settings().setSupportFixChatsOrder(fix);
			_controller->session().saveSettings();
		}, _menu->lifetime());
		addAction(
			rpl::single(u"Reload templates"_q),
			{ &st::menuIconRestore }
		)->setClickedCallback([=] {
			_controller->session().supportTemplates().reload();
		});
	}
	addAction(
		tr::lng_menu_settings(),
		{ &st::menuIconSettings }
	)->setClickedCallback([=] {
		controller->showSettings();
	});
	tag("settings");

	{

	_nightThemeToggle = addAction(
		tr::lng_menu_night_mode(),
		{ &st::menuIconNightMode }
	)->toggleOn(_nightThemeSwitches.events_starting_with(
		Window::Theme::IsNightMode()
	));
	tag("night");
	_nightThemeToggle->toggledChanges(
	) | rpl::filter([=](bool night) {
		return (night != Window::Theme::IsNightMode());
	}) | rpl::on_next([=](bool night) {
		if (Window::Theme::Background()->editingTheme()) {
			_nightThemeSwitches.fire(!night);
			controller->show(Ui::MakeInformBox(
				tr::lng_theme_editor_cant_change_theme()));
			return;
		}
		const auto weak = base::make_weak(this);
		const auto toggle = [=] {
			if (!weak) {
				Window::Theme::ToggleNightMode();
				Window::Theme::KeepApplied();
			} else {
				_nightThemeSwitch.callOnce(st::mainMenu.itemToggle.duration);
			}
		};
		Window::Theme::ToggleNightModeWithConfirmation(
			&_controller->window(),
			toggle);
	}, _nightThemeToggle->lifetime());
	Core::App().settings().systemDarkModeValue(
	) | rpl::on_next([=](std::optional<bool> darkMode) {
		const auto darkModeEnabled
			= Core::App().settings().systemDarkModeEnabled();
		if (darkModeEnabled && darkMode.has_value()) {
			_nightThemeSwitches.fire_copy(*darkMode);
		}
	}, _nightThemeToggle->lifetime());

	}

	{
		auto ghostActiveChanges = AyuSettings::getInstance().useGlobalGhostModeValue()
			| rpl::map([controller = _controller](bool) {
				return AyuSettings::ghost(&controller->session()).ghostModeActiveValue();
			})
			| rpl::flatten_latest();

		const auto ghostModeToggle = addAction(
			tr::ayu_GhostModeToggle(),
			{&st::ayuGhostIcon}
		)->toggleOn(std::move(ghostActiveChanges));
		tag("ghost");

		ghostModeToggle->toggledChanges(
		) | rpl::on_next(
			[controller = _controller](bool ghostMode)
			{
				auto &ghost = AyuSettings::ghost(&controller->session());
				ghost.setGhostModeEnabled(ghostMode);
			},
			ghostModeToggle->lifetime());
	}

	{
		const auto streamerModeToggle = addAction(
			tr::ayu_StreamerModeToggle(),
			{&st::ayuStreamerModeMenuIcon}
		)->toggleOn(AyuSettings::getInstance().streamerModeValue());
		tag("streamer");

		streamerModeToggle->toggledChanges(
		) | rpl::on_next(
			[=](bool enabled)
			{
				AyuSettings::getInstance().setStreamerMode(enabled);
			},
			streamerModeToggle->lifetime());
	}
	Extera::Navigation::ApplyMenuLayout(_menu);
}

void MainMenu::resizeEvent(QResizeEvent *e) {
	_inner->resizeToWidth(width());
	updateControlsGeometry();
}

void MainMenu::updateControlsGeometry() {
	_userpicButton->moveToLeft(
		st::mainMenuUserpicLeft,
		st::mainMenuUserpicTop);
	if (_resetScaleButton) {
		_resetScaleButton->moveToRight(0, 0);
	}
	_setEmojiStatus->moveToLeft(
		st::mainMenuCoverStatusLeft,
		st::mainMenuCoverStatusTop,
		width());
	_toggleAccounts->setGeometry(
		0,
		st::mainMenuCoverNameTop,
		width(),
		st::mainMenuCoverHeight - st::mainMenuCoverNameTop);
	// Allow cover shadow over the scrolled content.
	const auto top = st::mainMenuCoverHeight - st::lineWidth;
	_scroll->setGeometry(0, top, width(), height() - top);
	updateInnerControlsGeometry();
}

void MainMenu::updateInnerControlsGeometry() {
	const auto contentHeight = _accounts->height()
		+ _shadow->height()
		+ st::mainMenuSkip
		+ _menu->height();
	const auto available = height() - st::mainMenuCoverHeight - contentHeight;
	const auto footerHeight = std::max(
		available,
		st::mainMenuFooterHeightMin);
	if (_footer->height() != footerHeight) {
		_footer->resize(_footer->width(), footerHeight);
	}
}

void MainMenu::chooseEmojiStatus() {
	if (_controller->showFrozenError()) {
		return;
	} else if (const auto widget = _badge->widget()) {
		setupEmojiStatusDismiss();
		_emojiStatusPanel->show(_controller, widget, _badge->sizeTag());
	} else {
		ShowPremiumPreviewBox(_controller, PremiumFeature::EmojiStatus);
	}
}

void MainMenu::setupEmojiStatusDismiss() {
	if (_emojiStatusDismissSetup) {
		return;
	}
	_emojiStatusDismissSetup = true;

	base::install_event_filter(this, parentWidget(), [=](
			not_null<QEvent*> e) {
		if (e->type() != QEvent::MouseButtonPress
			|| !_emojiStatusPanel->shown()) {
			return base::EventFilterResult::Continue;
		}
		_emojiStatusPanel->hideAnimated();
		return base::EventFilterResult::Cancel;
	});
}

bool MainMenu::eventHook(QEvent *event) {
	const auto type = event->type();
	if (type == QEvent::TouchBegin
		|| type == QEvent::TouchUpdate
		|| type == QEvent::TouchEnd
		|| type == QEvent::TouchCancel) {
		QGuiApplication::sendEvent(_inner, event);
	}
	return RpWidget::eventHook(event);
}

void MainMenu::hideEvent(QHideEvent *e) {
	_emojiStatusPanel->hideFast();
}

void MainMenu::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto clip = e->rect();
	const auto cover = QRect(0, 0, width(), st::mainMenuCoverHeight);

	p.fillRect(clip, st::mainMenuBg);
	if (AyuUiSettings::isMaterialSettings()
			&& !AyuUiSettings::removeButtonBacking()
			&& cover.intersects(clip)) {
		auto hq = PainterHighQualityEnabler(p);
		const auto side = style::ConvertScale(8);
		const auto tile = QRectF(cover).adjusted(
			side,
			style::ConvertScale(6),
			-side,
			-style::ConvertScale(3));
		const auto radius = std::min(
			qreal(style::ConvertScale(20)),
			tile.height() * 0.18);
		p.setPen(Qt::NoPen);
		p.setBrush(anim::color(
			st::mainMenuBg->c,
			st::windowFg->c,
			0.045));
		p.drawRoundedRect(tile, radius, radius);
	}
	if (cover.intersects(clip)) {
		drawName(p);
	}
}

void MainMenu::drawName(QPainter &p) {
	const auto widthText = width()
		- st::mainMenuCoverNameLeft
		- _toggleAccounts->rightSkip();

	const auto user = _controller->session().user();
	if (_nameVersion < user->nameVersion()) {
		_nameVersion = user->nameVersion();
		_name.setText(
			st::semiboldTextStyle,
			user->name(),
			Ui::NameTextOptions());
		moveBadge();
	}
	p.setFont(st::semiboldFont);
	p.setPen(st::windowBoldFg);
	const auto badgeWidth = _badge->widget()
		? _badge->widget()->width()
		: 0;
	const auto exteraBadgeWidth = (_exteraBadge->widget()
		? _exteraBadge->widget()->width()
		: 0) + (_projectBadge->widget()
		? _projectBadge->widget()->width()
		: 0);
	const auto nameGap = badgeWidth ? st::semiboldFont->spacew : 0;
	const auto exteraGap = exteraBadgeWidth
		? st::infoVerifiedCheckPosition.x()
		: 0;
	const auto reserved = nameGap
		+ badgeWidth
		+ exteraGap
		+ exteraBadgeWidth;
	_name.drawLeftElided(
		p,
		st::mainMenuCoverNameLeft,
		st::mainMenuCoverNameTop,
		widthText - reserved,
		width());
}

void MainMenu::initResetScaleButton() {
	_controller->widget()->screenValue(
	) | rpl::map([](not_null<QScreen*> screen) {
		return rpl::single(
			screen->availableGeometry()
		) | rpl::then(
			base::qt_signal_producer(
				screen.get(),
				&QScreen::availableGeometryChanged
			)
		);
	}) | rpl::flatten_latest(
	) | rpl::map([](QRect available) {
		return (available.width() >= st::windowMinWidth)
			&& (available.height() >= st::windowMinHeight);
	}) | rpl::distinct_until_changed(
	) | rpl::on_next([=](bool good) {
		if (good) {
			_resetScaleButton.destroy();
		} else {
			_resetScaleButton.create(this);
			_resetScaleButton->addClickHandler([] {
				cSetConfigScale(style::kScaleDefault);
				Local::writeSettings();
				Core::Restart();
			});
			_resetScaleButton->show();
			updateControlsGeometry();
		}
	}, lifetime());
}

OthersUnreadState OtherAccountsUnreadStateCurrent(
		not_null<Main::Account*> current) {
	const auto &domain = Core::App().domain();
	auto counter = 0;
	auto allMuted = true;
	for (const auto &[index, account] : domain.accounts()) {
		if (account.get() == current) {
			continue;
		} else if (const auto session = account->maybeSession()) {
			counter += session->data().unreadWithMentionsBadge();
			if (!session->data().unreadWithMentionsBadgeMuted()) {
				allMuted = false;
			}
		}
	}
	return {
		.count = counter,
		.allMuted = allMuted,
	};
}

rpl::producer<OthersUnreadState> OtherAccountsUnreadState(
		not_null<Main::Account*> current) {
	return rpl::single(rpl::empty) | rpl::then(
		Core::App().unreadBadgeChanges()
	) | rpl::map([=] {
		return OtherAccountsUnreadStateCurrent(current);
	});
}

base::EventFilterResult MainMenu::redirectToInnerChecked(not_null<QEvent*> e) {
	if (_insideEventRedirect) {
		return base::EventFilterResult::Continue;
	}
	const auto weak = base::make_weak(this);
	_insideEventRedirect = true;
	QGuiApplication::sendEvent(_inner, e);
	if (weak) {
		_insideEventRedirect = false;
	}
	return base::EventFilterResult::Cancel;
}

void MainMenu::setupSwipe() {
	const auto outer = _controller->widget()->body();
	base::install_event_filter(this, outer, [=](not_null<QEvent*> e) {
		const auto type = e->type();
		if (type == QEvent::TouchBegin
			|| type == QEvent::TouchUpdate
			|| type == QEvent::TouchEnd
			|| type == QEvent::TouchCancel) {
			return redirectToInnerChecked(e);
		} else if (type == QEvent::Wheel) {
			const auto w = static_cast<QWheelEvent*>(e.get());
			const auto d = Ui::ScrollDeltaF(w);
			if (std::abs(d.x()) > std::abs(d.y())) {
				return redirectToInnerChecked(e);
			}
		}
		return base::EventFilterResult::Continue;
	});
	const auto handles = outer->testAttribute(Qt::WA_AcceptTouchEvents);
	if (!handles) {
		outer->setAttribute(Qt::WA_AcceptTouchEvents);
		lifetime().add([=] {
			outer->setAttribute(Qt::WA_AcceptTouchEvents, false);
		});
	}

	auto update = [=](Ui::Controls::SwipeContextData data) {
		if (data.translation < 0) {
			if (!_swipeBackData.callback) {
				_swipeBackData = Ui::Controls::SetupSwipeBack(
					this,
					[=]() -> std::pair<QColor, QColor> {
						return {
							st::historyForwardChooseBg->c,
							st::historyForwardChooseFg->c,
						};
					});
			}
			_swipeBackData.callback(data);
			return;
		} else if (_swipeBackData.lifetime) {
			_swipeBackData = {};
		}
	};

	auto init = [=](Ui::Controls::SwipeHandlerInitData data) {
		if (data.direction != Qt::LeftToRight) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		if (_emojiStatusPanel && _emojiStatusPanel->hasFocus()) {
			return Ui::Controls::SwipeHandlerFinishData();
		}
		return Ui::Controls::DefaultSwipeBackHandlerFinishData([=] {
			closeLayer();
		});
	};

	Ui::Controls::SetupSwipeHandler({
		.widget = _inner,
		.scroll = _scroll.data(),
		.update = std::move(update),
		.init = std::move(init),
	});
}

} // namespace Window
