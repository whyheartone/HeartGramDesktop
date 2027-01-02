#include "ayu/ayu_settings.h"
#include <cmath>
#include "ui/widgets/color_editor.h"
#include "window/themes/window_theme_preview.h"
#include "window/themes/window_theme.h"
#include "window/section_widget.h"
#include "ui/chat/chat_theme.h"
#include "ui/effects/snowflakes.h"
#include "dialogs/ui/dialogs_layout.h"
#include "extera/extera_theme_colors.h"
#include "extera/extera_wallpaper.h"
#include "extera/icons/heartgram_icon_masks.h"
#include <QtCore/QFileInfo>
#include <QtCore/QPointer>
#include <QtGui/QKeyEvent>
#include <QtGui/QWheelEvent>
#include <crl/crl_async.h>
#include <crl/crl_on_main.h>
#include <array>
#include "extera/extera_settings_backup.h"
#include "settings/sections/settings_chat.h"
#include <QtGui/QPainterPath>
#include "settings/sections/settings_extera.h"
#include "settings/sections/settings_seasonal_effect.h"

#include "core/application.h"
#include "core/file_utilities.h"
#include "ui/style/style_core_font.h"
#include "core/core_settings.h"
#include "ui/boxes/choose_language_box.h"
#include "boxes/translate_box.h"
#include "boxes/download_path_box.h"
#include "extera/extera_config.h"
#include "base/event_filter.h"
#include "ui/widgets/popup_menu.h"
#include "styles/style_menu_icons.h"
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include "extera/extera_ws_proxy.h"
#include "extera/extera_menu.h"
#include "extera/extera_inline_values.h"
#include "history/view/media/history_view_sticker.h"
#include "extera/extera_navigation.h"
#include "extera/extera_streamer.h"
#include "extera/extera_ai_chat.h"
#include "extera/extera_welcome.h"
#include "extera/extera_plugins_ui.h"
#include "extera/extera_plugins.h"
#include "extera/extera_text.h"
#include "ayu/features/project_badges/project_badges.h"
#include "ayu/features/heartgram_lite.h"
#include "lang/lang_keys.h"
#include "main/main_app_config.h"
#include "main/main_session.h"
#include "data/data_session.h"
#include "data/stickers/data_custom_emoji.h"
#include "ui/text/text_custom_emoji.h"
#include "window/window_controller.h"
#include "main/main_session_settings.h"
#include "settings/sections/settings_main.h"
#include "ayu/ui/settings/settings_appearance.h"
#include "ayu/ui/settings/settings_chats.h"
#include "ayu/ui/settings/settings_general.h"
#include "ayu/ui/settings/settings_main.h"
#include "ayu/ui/settings/settings_other.h"
#include "ayu/ui/settings/settings_ayu_utils.h"
#include "ayu/ui/boxes/font_selector.h"
#include "settings/settings_builder.h"
#include "spellcheck/spellcheck_types.h"
#include "settings/settings_common.h"
#include "settings/settings_common_session.h"
#include "ui/basic_click_handlers.h"
#include "ui/boxes/confirm_box.h"
#include "ui/boxes/single_choice_box.h"
#include "ui/layers/generic_box.h"
#include "ui/wrap/vertical_layout_reorder.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/padding_wrap.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/vertical_list.h"
#include "window/main_window.h"
#include "window/window_session_controller.h"
#include "window/main_window.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

#include <QtGui/QMouseEvent>
#include "styles/style_edit_peer_members.h"
#include "styles/style_boxes.h"
#include "styles/style_chat.h"

// AyuGram includes
#include "ayu/ayu_ui_settings.h"


not_null<Ui::RpWidget*> AddInnerToggle(
	not_null<Ui::VerticalLayout*> container,
	const style::SettingsButton &st,
	std::vector<not_null<Ui::AbstractCheckView*>> innerCheckViews,
	not_null<Ui::SlideWrap<>*> wrap,
	rpl::producer<QString> buttonLabel,
	std::optional<QString> locked,
	Settings::IconDescriptor &&icon);

namespace Settings {
namespace {

using namespace Builder;

using Phrase = tr::phrase<>;

[[nodiscard]] Extera::Config &Config() {
	return Extera::Config::Instance();
}

// Settings AyuGram already has: HeartGram keeps a single one (AyuGram's, the
// extera key is mapped onto it in extera_config.cpp), so no second row here.
[[nodiscard]] bool IsAyuDuplicate(const QString &key) {
	static const auto keys = QStringList{
		u"remove_message_tail"_q,
		u"disable_notification_delay"_q,
		u"local_premium_emoji"_q,
		u"hide_all_chats"_q,
		u"hide_stories"_q,
		u"hide_share_button"_q,
		u"md3_switches"_q,
		u"filter_zalgo"_q,
		u"disable_greeting_sticker"_q,
		u"unlimited_recent_stickers"_q,
		u"disable_telegram_ai"_q,
		u"custom_chat_themes"_q,
		u"time_with_seconds"_q,
		u"hide_phone"_q,
		u"edited_icon"_q,
		u"hide_reactions_channels"_q,
		u"hide_reactions_groups"_q,
		u"hide_reactions_private"_q,
		u"show_id_dc"_q,
		u"translate_provider"_q,
		u"bottom_button"_q,
		u"avatar_corners"_q,
		u"single_corner_radius"_q,
		u"app_icon"_q,
		u"menu_repeat"_q,
		u"menu_details"_q,
	};
	return keys.contains(key);
}

// One line under a switch that says what it really does.
[[nodiscard]] QString FeatureHint(const QString &key) {
	static const auto hints = QHash<QString, std::pair<QString, QString>>{
		{ u"wsproxy_enabled"_q, { u"Локальный прокси на 127.0.0.1 переносит трафик Telegram через WebSocket. Включает его в списке прокси сам."_q, u"A local proxy on 127.0.0.1 carries Telegram traffic over WebSocket. Adds itself to the proxy list."_q } },
		{ u"wsproxy_fronting"_q, { u"Другое имя в TLS, если прямое подключение к шлюзу блокируется."_q, u"A different name in TLS when the direct gateway connection is blocked."_q } },
		{ u"wsproxy_tcp"_q, { u"Если WebSocket недоступен, идти к дата-центру напрямую по TCP."_q, u"If WebSocket is unavailable, go to the data center directly over TCP."_q } },
		{ u"typing_animation"_q, { u"Набираемые символы плавно проявляются в поле ввода."_q, u"Typed characters fade in smoothly in the message field."_q } },
		{ u"am_enabled"_q, { u"Новые сообщения появляются в открытом чате с анимацией."_q, u"New messages animate in an open chat."_q } },
		{ u"am_on_open"_q, { u"При открытии чата анимируются только сообщения, ещё не показанные в этом сеансе."_q, u"Only animate messages not yet shown in this session."_q } },
		{ u"am_dark_safe"_q, { u"Сообщение до начала анимации остаётся чуть видимым, без чёрных вспышек на тёмной теме."_q, u"A message stays faintly visible before its animation starts, no black flashes on dark themes."_q } },
		{ u"am_reduce_motion"_q, { u"Движение слабее почти вдвое."_q, u"Motion is almost halved."_q } },
		{ u"am_follow_profile"_q, { u"Стиль и скорость берутся из пресета, а не из настроек ниже."_q, u"Style and speed come from the preset, not from the settings below."_q } },
		{ u"am_dates"_q, { u"Плашки с датами тоже появляются с анимацией."_q, u"Date separators animate too."_q } },
		{ u"am_random_chat"_q, { u"У каждого чата свой постоянный случайный стиль."_q, u"Every chat keeps its own random style."_q } },
		{ u"disable_number_rounding"_q, { u"Точные числа вместо округлённых вроде 1,2K."_q, u"Exact numbers instead of rounded ones like 1.2K."_q } },
		{ u"relative_last_seen"_q, { u"«Был(а) 5 минут назад» вместо точного времени."_q, u"Seen 5 minutes ago instead of the exact time."_q } },
		{ u"approx_last_seen"_q, { u"Оценка по загруженным сообщениям в личном чате и общих группах. Время входа может отличаться."_q, u"Estimated from loaded direct and shared chat messages. The actual visit time can differ."_q } },
		{ u"hide_status"_q, { u"Прячет ваш эмодзи-статус возле имени в боковом меню."_q, u"Hides your emoji status next to your name in the side menu."_q } },
		{ u"sender_mini_avatars"_q, { u"В списке чатов перед сообщением группы показан маленький аватар отправителя."_q, u"The chat list shows a small sender avatar before the last group message."_q } },
		{ u"comma_after_mention"_q, { u"После выбора @упоминания из подсказки ставится запятая."_q, u"A comma follows an @mention picked from the suggestions."_q } },
		{ u"online_indicator"_q, { u"Зелёная точка у аватара отправителя, если он сейчас в сети."_q, u"A green dot on the sender avatar when they are online."_q } },
		{ u"forward_count"_q, { u"Число пересылок поста под сообщением."_q, u"Number of forwards under a post."_q } },
		{ u"always_send_hd"_q, { u"Фото отправляются в высоком качестве по умолчанию."_q, u"Photos are sent in high quality by default."_q } },
		{ u"prefer_original_quality"_q, { u"Для фото и видео выбирается исходное качество, где оно есть."_q, u"Photos and videos use the original quality where available."_q } },
		{ u"md3_sliders"_q, { u"Ползунки в стиле Material 3."_q, u"Material 3 style sliders."_q } },
		{ u"md3_chat_list"_q, { u"Чаты в списке лежат скруглёнными плитками."_q, u"Chats in the list are rounded tiles."_q } },
		{ u"md3_menus"_q, { u"Пункты контекстных меню собраны в блоки."_q, u"Context menu items are grouped in blocks."_q } },
		{ u"md3_settings"_q, { u"Строки настроек и профиля собраны в карточки."_q, u"Settings and profile rows are grouped in cards."_q } },
		{ u"md3_dialogs"_q, { u"Скруглённые окна, тени и кнопки Material 3."_q, u"Rounded windows, shadows and buttons."_q } },
		{ u"player_md3"_q, { u"Плеер на весь экран в стиле Material 3."_q, u"The full screen player in Material 3."_q } },
		{ u"player_mini_ring"_q, { u"Прогресс трека кольцом вокруг обложки в мини-плеере."_q, u"Track progress as a ring around the mini player cover."_q } },
		{ u"topbar_avatar"_q, { u"Аватар собеседника в шапке открытого чата."_q, u"The chat partner avatar in the header of an open chat."_q } },
		{ u"plugins_compact_view"_q, { u"Список плагинов занимает меньше места."_q, u"The plugin list takes less space."_q } },
	};
	const auto i = hints.constFind(key);
	return (i == hints.constEnd())
		? QString()
		: Extera::Text(i->first, i->second);
}

// Settings that change how already drawn messages look: the old messages keep
// their layout until the app restarts, so offer a restart right away.
[[nodiscard]] bool NeedsRestart(const QString &key) {
	static const auto keys = QStringList{
		u"sticker_size"_q,
		u"sticker_time"_q,
		u"wide_posts"_q,
		u"wide_posts_group"_q,
		u"forward_count"_q,
	};
	return keys.contains(key);
}

void AskRestart(Window::SessionController *controller) {
	static auto last = crl::time(0);
	const auto now = crl::now();
	if (!controller || (last && (now - last) < 4000)) {
		return;
	}
	last = now;
	ShowRestartPrompt(controller);
}

void BindSubtitle(
		not_null<Ui::SettingsButton*> button,
		not_null<Ui::FlatLabel*> label,
		int customToggleWidth = 0) {
	label->setAttribute(Qt::WA_TransparentForMouseEvents);
	const auto &st = button->st();
	const auto reserved = customToggleWidth ? customToggleWidth
		: st.toggleSkip + 2 * st.toggle.border + st.toggle.diameter + st.toggle.width;
	button->widthValue() | rpl::on_next([=, &st](int width) {
		label->resizeToWidth(std::max(1,
			width - st.padding.left() - st.padding.right() - reserved));
	}, label->lifetime());
	label->heightValue() | rpl::on_next([=, &st](int height) {
		auto padding = st.padding;
		padding.setRight(padding.right() + customToggleWidth);
		padding.setBottom(padding.bottom()
			+ std::max(0, height - st::exteraSubtitle.style.font->height));
		button->setPaddingOverride(padding);
	}, label->lifetime());
	// The button already measures the wrapped title. Anchor the description
	// to its reserved bottom padding so every extra title line moves it down.
	rpl::combine(button->sizeValue(), label->heightValue()
	) | rpl::on_next([=, &st](QSize size, int height) {
		const auto extra = (size.width() < style::ConvertScale(160))
			? 0 : AyuUiSettings::settingsRowExtra();
		const auto bottom = st.padding.bottom()
			+ std::max(0, height - st::exteraSubtitle.style.font->height);
		label->moveToLeft(st.padding.left(),
			size.height() - bottom - extra + st::exteraSubtitleSkip,
			size.width());
	}, label->lifetime());
}

void AddToggle(
		SectionBuilder &builder,
		const QString &key,
		rpl::producer<QString> title,
		QStringList keywords = {},
		rpl::producer<QString> subtitle = nullptr,
		bool longSubtitle = false) {
	if (IsAyuDuplicate(key)) {
		return;
	}
	const auto controller = builder.controller();
	if (!subtitle) {
		if (const auto hint = FeatureHint(key); !hint.isEmpty()) {
			subtitle = rpl::single(hint);
		}
	}
	const auto withSubtitle = bool(subtitle);
	const auto &subtitleSt = st::exteraButtonWithSubtitle;
	const auto toggled = [&]() -> rpl::producer<bool> {
		if (key.startsWith(u"wallpaper_"_q) || key == u"bubble_other_themes"_q
				|| key.startsWith(u"wsproxy_"_q)
				|| key.startsWith(u"inline"_q)) {
			return Config().boolChanges(key);
		}
		return rpl::single(Extera::Bool(key));
	};
	const auto button = builder.addButton({
		.id = u"extera/"_q + key,
		.title = std::move(title),
		.st = (withSubtitle
			? &subtitleSt
			: &st::settingsButtonNoIcon),
		.toggled = toggled(),
		.keywords = std::move(keywords),
	});
	if (button && withSubtitle) {
		const auto label = Ui::CreateChild<Ui::FlatLabel>(
			button,
			std::move(subtitle),
			st::exteraSubtitle);
		BindSubtitle(button, label);
	}
	if (button) {
		button->toggledValue(
		) | rpl::on_next([=](bool value) {
			Config().setBool(key, value);
		}, button->lifetime());
		if (NeedsRestart(key)) {
			button->toggledChanges(
			) | rpl::on_next([=](bool) {
				AskRestart(controller);
			}, button->lifetime());
		}
	}
}

void AddChoice(
		SectionBuilder &builder,
		const QString &key,
		const Phrase &title,
		std::vector<const Phrase*> options,
		QStringList keywords = {}) {
	if (IsAyuDuplicate(key)) {
		return;
	}
	const auto controller = builder.controller();
	const auto optionText = [=](int index) {
		return (index >= 0 && index < int(options.size()))
			? (*options[index])(tr::now)
			: QString();
	};
	builder.addButton({
		.id = u"extera/"_q + key,
		.title = title(),
		.st = &st::settingsButtonNoIcon,
		.label = Config().intChanges(key) | rpl::map(optionText),
		.onClick = [=] {
			auto texts = std::vector<QString>();
			for (auto i = 0; i != int(options.size()); ++i) {
				texts.push_back(optionText(i));
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				SingleChoiceBox(box, {
					.title = title(),
					.options = texts,
					.initialSelection = Extera::Int(key),
					.callback = [=](int index) {
						Config().setInt(key, index);
						if (NeedsRestart(key)) {
							AskRestart(controller);
						}
					},
				});
			}));
		},
		.keywords = std::move(keywords),
	});
}

// Render actual masks without invalidating the global icon cache on hover.
void BindIconSample(not_null<Ui::Radiobutton*> button, int index, const QString &name) {
	// Radio buttons otherwise shrink to the label, leaving no room for samples.
	button->setNaturalWidth(-1);
	const auto sample = Ui::CreateChild<Ui::RpWidget>(button.get());
	sample->setAttribute(Qt::WA_TransparentForMouseEvents);
	const auto size = st::exteraIconPreviewSize;
	const auto step = size + st::exteraIconPreviewGap;
	const auto ratio = style::DevicePixelRatio();
	const auto pack = HeartGramIcons::LoadPack(index);
	const auto icons = pack.value(u"icons"_q).toObject();
	const auto svgs = pack.value(u"svgs"_q).toArray();
	auto masks = std::vector<QImage>();
	for (const auto &key : { u"search"_q, u"emoji"_q, u"edit"_q, u"delete"_q, u"settings"_q }) {
		const auto id = icons.value(u"menu/"_q + key).toInt(-1);
		auto mask = QImage();
		if (id >= 0 && id < svgs.size()) {
			mask = HeartGramIcons::Render(svgs.at(id).toString().toUtf8(), size, size, ratio);
		}
		if (mask.isNull()) {
			mask = QImage(u":/gui/heartgram/icons/preview/"_q + key + u".png"_q)
				.scaled(size * ratio, size * ratio, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
				.convertToFormat(QImage::Format_ARGB32_Premultiplied);
		}
		masks.push_back(std::move(mask));
	}
	const auto left = st::normalFont->width(name) + st::exteraIconPreviewSkip;
	const auto count = int(masks.size());
	button->sizeValue() | rpl::on_next([=](QSize area) {
		const auto fit = std::clamp((area.width() - left) / step, 0, count);
		sample->resize(fit * step, area.height());
		sample->moveToRight(0, 0);
	}, sample->lifetime());
	sample->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(sample);
		for (auto i = 0; i != count && i * step < sample->width(); ++i) {
			auto image = style::colorizeImage(masks[i], st::windowFg->c);
			image.setDevicePixelRatio(ratio);
			p.drawImage(i * step, (sample->height() - size) / 2, image);
		}
	}, sample->lifetime());
	sample->show();
}

void AddTextChoice(
		SectionBuilder &builder,
		const QString &key,
		const QString &title,
		QStringList options,
		QStringList altIds = {}) {
	const auto controller = builder.controller();
	const auto optionText = [=](int index) {
		return (index >= 0 && index < int(options.size()))
			? options[index]
			: QString();
	};
	builder.addButton({
		.id = u"extera/"_q + key,
		.altIds = std::move(altIds),
		.title = rpl::single(title),
		.st = &st::settingsButtonNoIcon,
		.label = Config().intChanges(key) | rpl::map(optionText),
		.onClick = [=] {
			auto texts = std::vector<QString>();
			for (const auto &option : options) {
				texts.push_back(option);
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				SingleChoiceBox(box, {
					.title = rpl::single(title),
					.options = texts,
					.initialSelection = Extera::Int(key),
					.callback = [=](int index) {
						Config().setInt(key, index);
					},
				});
			}));
		},
	});
}

void BuildAnimatedMessages(SectionBuilder &builder) {
	const auto text = [](const char *ru, const char *en) {
		return Extera::Text(QString::fromUtf8(ru), QString::fromUtf8(en));
	};
	const auto styles = QStringList{
		text("Мягкое (появление + масштаб)", "Soft (fade + scale)"),
		text("Слева направо", "Slide from right"),
		text("Снизу", "Slide from bottom"),
		text("3D-поворот (Y)", "3D flip (Y)"),
		text("Пружинный подъём", "Spring rise"),
		text("Вертолёт", "Helicopter spin"),
		text("Наклонный хлопок", "Tilt pop"),
		text("Удар", "Punch"),
		text("Слева", "Slide from left"),
		text("Прыгающий поворот", "Bounce flip"),
		text("Приближение", "Zoom from distance"),
		text("Покачивание", "Wobble"),
	};
	const auto speeds = QStringList{
		text("Медленно (x0.5)", "Slow (x0.5)"),
		text("Обычно (x1.0)", "Normal (x1.0)"),
		text("Быстро (x1.5)", "Fast (x1.5)"),
		text("Ультра (x2.0)", "Ultra (x2.0)"),
	};
	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(text(
		"Анимация сообщений",
		"Message animations")));
	builder.card([&] {
		AddToggle(
			builder,
			u"am_enabled"_q,
			rpl::single(text("Анимировать новые сообщения", "Animate new messages")));
		AddToggle(
			builder,
			u"am_on_open"_q,
			rpl::single(text(
				"Анимировать сообщения при первой загрузке",
				"Animate messages the first time they load")));
		AddToggle(
			builder,
			u"am_on_scroll"_q,
			rpl::single(text("Плавное появление при прокрутке", "Fade in messages while scrolling")));
		AddToggle(
			builder,
			u"am_native_send"_q,
			rpl::single(text("Анимация отправки Telegram", "Telegram send animation")));
		AddToggle(
			builder,
			u"am_dark_safe"_q,
			rpl::single(text(
				"Безопасно для тёмной темы",
				"Dark theme safe mode")));
		AddToggle(
			builder,
			u"am_reduce_motion"_q,
			rpl::single(text("Меньше движения", "Comfort mode (less motion)")));
		AddTextChoice(
			builder,
			u"am_profile"_q,
			text("Пресет", "Style preset"),
			{
				text("Минимум", "Minimal"),
				text("Сбалансированный", "Balanced"),
				text("Динамичный", "Dynamic"),
				text("Безумный", "Crazy"),
			});
		AddToggle(
			builder,
			u"am_follow_profile"_q,
			rpl::single(text(
				"Стиль и скорость задаёт пресет",
				"Preset controls style and speed")));
		AddTextChoice(
			builder,
			u"am_intensity"_q,
			text("Интенсивность", "Intensity"),
			{
				text("Низкая (50%)", "Low (50%)"),
				text("Обычная (100%)", "Normal (100%)"),
				text("Высокая (140%)", "High (140%)"),
				text("Безумная (180%)", "Insane (180%)"),
			});
		AddTextChoice(
			builder,
			u"am_style"_q,
			text("Входящие: стиль", "Incoming: style"),
			styles);
		AddTextChoice(
			builder,
			u"am_speed"_q,
			text("Входящие: скорость", "Incoming: speed"),
			speeds);
		AddToggle(
			builder,
			u"am_dates"_q,
			rpl::single(text(
				"Анимировать разделители дат",
				"Animate date separators")));
		AddTextChoice(
			builder,
			u"am_date_style"_q,
			text("Стиль даты", "Date style"),
			{
				text("Всплытие с отскоком", "Pop (rise + overshoot)"),
				text("Сдвиг и появление", "Slide + fade"),
				text("Переворот", "Flip tag"),
				text("Пульс", "Pulse"),
			});
		AddTextChoice(
			builder,
			u"am_date_size"_q,
			text("Размер всплытия даты", "Date pop size"),
			{
				text("Обычный", "Normal"),
				text("Большой", "Big"),
				text("Огромный", "Huge"),
				text("Ультра", "Ultra"),
			});
		AddTextChoice(
			builder,
			u"am_date_speed"_q,
			text("Скорость даты", "Date speed"),
			{
				text("Спокойно", "Relaxed"),
				text("Обычно", "Normal"),
				text("Резко", "Snappy"),
				text("Мгновенно", "Instant"),
			});
		AddToggle(
			builder,
			u"am_random_chat"_q,
			rpl::single(text(
				"Свой случайный стиль в каждом чате",
				"Stable random style per chat")));
		AddTextChoice(
			builder,
			u"am_random_mode"_q,
			text("Что случайно", "Randomize"),
			{
				text("Ничего", "Off"),
				text("Только стиль", "Style only"),
				text("Стиль и скорость", "Style and speed"),
			});
	});
	builder.addAbout(rpl::single(text(
		"Входящие и исходящие сообщения, а также даты в чате появляются с анимацией. Пресет задаёт стиль и скорость, ниже можно настроить их вручную.",
		"Messages and date separators appear with an animation. The preset sets style and speed, you can tune them by hand below.")));
}

void AddValueChoice(
		SectionBuilder &builder,
		const QString &key,
		const Phrase &title,
		std::vector<int> values,
		Fn<QString(int)> text,
		QStringList keywords = {}) {
	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extera/"_q + key,
		.title = title(),
		.st = &st::settingsButtonNoIcon,
		.label = Config().intChanges(key) | rpl::map(text),
		.onClick = [=] {
			auto texts = std::vector<QString>();
			auto selected = 0;
			const auto current = Extera::Int(key);
			for (auto i = 0; i != int(values.size()); ++i) {
				texts.push_back(text(values[i]));
				if (values[i] == current) {
					selected = i;
				}
			}
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				SingleChoiceBox(box, {
					.title = title(),
					.options = texts,
					.initialSelection = selected,
					.callback = [=](int index) {
						Config().setInt(key, values[index]);
						if (NeedsRestart(key)) {
							AskRestart(controller);
						}
					},
				});
			}));
		},
		.keywords = std::move(keywords),
	});
}

void AddLink(
		SectionBuilder &builder,
		const QString &id,
		rpl::producer<QString> title,
		const QString &label,
		const QString &url,
		IconDescriptor icon) {
	builder.addButton({
		.id = u"extera/"_q + id,
		.title = std::move(title),
		.icon = std::move(icon),
		.label = rpl::single(label),
		.onClick = [=] { UrlClickHandler::Open(url); },
	});
}

template <typename Title>
void AddSlider(
		SectionBuilder &builder,
		const QString &key,
		const Title &title,
		std::vector<int> values,
		std::vector<const Phrase*> captions,
		Fn<QString(int)> text,
		bool withTitle = true) {
	if (IsAyuDuplicate(key)) {
		return;
	}
	const auto controller = builder.controller();
	if (withTitle) {
		builder.add([=](const WidgetContext &ctx) {
			return SectionBuilder::WidgetToAdd{
				.widget = object_ptr<Ui::FlatLabel>(
					ctx.container,
					title(),
					st::defaultSubsectionTitle),
				.margin = st::defaultSubsectionTitlePadding,
			};
		});
	}
	builder.addControl({
		.factory = [=](not_null<Ui::VerticalLayout*> container) {
			auto result = object_ptr<Ui::VerticalLayout>(container);
			const auto raw = result.data();
			auto labelWidth = 0;
			for (const auto value : values) {
				labelWidth = std::max(
					labelWidth,
					st::settingsScaleLabel.style.font->width(text(value)));
			}
			const auto skip = st::normalFont->spacew * 2;
			auto sliderWithLabel = MakeSliderWithLabel(
				raw,
				st::settingsScale,
				st::settingsScaleLabel,
				skip,
				labelWidth,
				true);
			raw->add(
				std::move(sliderWithLabel.widget),
				st::settingsBigScalePadding);
			const auto slider = sliderWithLabel.slider;
			const auto label = sliderWithLabel.label;
			slider->setMaterialStyle(Extera::Bool(u"md3_sliders"_q));

			const auto closest = [=](int value) {
				auto index = 0;
				for (auto i = 1; i < int(values.size()); ++i) {
					if (std::abs(int64(values[i]) - value)
							< std::abs(int64(values[index]) - value)) {
						index = i;
					}
				}
				return index;
			};
			const auto index = closest(Extera::Int(key));
			label->setText(text(values[index]));
			slider->setPseudoDiscrete(
				int(values.size()),
				[=](int i) { return values[i]; },
				values[index],
				[=](int value) {
					label->setText(text(value));
					Config().setInt(key, value);
				},
				[=](int value) {
					label->setText(text(value));
					Config().setInt(key, value);
					if (NeedsRestart(key)) {
						AskRestart(controller);
					}
				});

			if (key.startsWith(u"monet_"_q) || key.startsWith(u"bubble_"_q)
					|| key.startsWith(u"wallpaper_"_q)
					|| key.startsWith(u"chat_highlight_"_q)) {
				// Reset and import should update both thumb and label in place.
				Config().intChanges(key) | rpl::skip(1) | rpl::on_next([=](int value) {
					const auto i = closest(value);
					label->setText(text(values[i]));
					slider->setValue(i / float64(values.size() - 1));
				}, slider->lifetime());
			}
			if (captions.empty()) {
				return result;
			}
			const auto padding = st::settingsBigScalePadding;
			const auto row = raw->add(
				object_ptr<Ui::FixedHeightWidget>(
					raw,
					st::slowmodeLabel.font->height),
				QMargins(
					padding.left(),
					0,
					padding.right() + labelWidth + skip,
					padding.bottom()));
			const auto count = int(captions.size());
			for (auto i = 0; i != count; ++i) {
				const auto caption = Ui::CreateChild<Ui::LabelSimple>(
					row,
					st::slowmodeLabel,
					(*captions[i])(tr::now));
				rpl::combine(
					row->widthValue(),
					caption->widthValue()
				) | rpl::on_next([=](int outer, int inner) {
					const auto seek = st::settingsScale.seekSize.width();
					const auto available = outer - seek;
					const auto center = (count > 1)
						? (seek / 2 + available * i / (count - 1))
						: (outer / 2);
					const auto left = (i == 0)
						? 0
						: (i == count - 1)
						? (outer - inner)
						: (center - inner / 2);
					caption->moveToLeft(left, 0, outer);
				}, caption->lifetime());
			}
			return result;
		},
		.id = u"extera/"_q + key,
		.title = title(),
	});
}

void AddFallingEffects(SectionBuilder &builder, bool menu) {
	AddSeasonalChoice(builder, menu);
	if (!menu) {
		AddToggle(builder, u"wallpaper_over_messages"_q, rpl::single(Extera::Text(
			u"Поверх сообщений"_q, u"Over messages"_q)));
		AddToggle(builder, u"wallpaper_in_dialogs"_q, rpl::single(Extera::Text(
			u"В списке чатов"_q, u"In the chat list"_q)));
	}
}

struct GroupEntry {
	QString key;
	const Phrase *title = nullptr;
	QString text;
};

void AddSwitchGroup(
		SectionBuilder &builder,
		const QString &id,
		const Phrase &title,
		std::vector<GroupEntry> entries) {
	entries.erase(
		std::remove_if(entries.begin(), entries.end(), [](const GroupEntry &e) {
			return IsAyuDuplicate(e.key);
		}),
		entries.end());
	if (entries.empty()) {
		return;
	}
	const auto controller = builder.controller();
	const auto highlights = builder.highlights();
	auto optionIds = QStringList();
	for (const auto &entry : entries) {
		optionIds.push_back(u"extera/option/"_q + entry.key);
	}
	builder.addControl({
		.factory = [=](not_null<Ui::VerticalLayout*> container) {
			auto result = object_ptr<Ui::VerticalLayout>(container);
			const auto raw = result.data();
			auto wrap = object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
				raw,
				object_ptr<Ui::VerticalLayout>(raw));
			const auto inner = wrap->entity();
			auto checks = std::vector<not_null<Ui::AbstractCheckView*>>();
			const auto material = (id == u"material_design"_q);
			for (const auto &entry : entries) {
				if (material) {
					const auto key = entry.key;
					const auto label = entry.title ? (*entry.title)(tr::now) : entry.text;
					const auto row = inner->add(object_ptr<Ui::SettingsButton>(
						inner, rpl::single(label), st::settingsButtonNoIcon));
					row->setAllowTextLines();
					row->setProperty("hgJoinTop", true);
					row->setProperty("hgJoinBottom", true);
					// The aggregate control changes these views in one click.
					const auto view = row->lifetime().make_state<Ui::ToggleView>(
						st::settingsButtonNoIcon.toggle, Extera::Bool(key), [] {});
					row->toggleOn(Config().boolChanges(key));
					row->toggledChanges() | rpl::on_next([=](bool value) {
						view->setChecked(value, anim::type::instant);
					}, row->lifetime());
					view->checkedChanges() | rpl::on_next([=](bool value) {
						Config().setBool(key, value);
						if (NeedsRestart(key)) {
							AskRestart(controller);
						}
					}, row->lifetime());
					if (highlights) {
						highlights->push_back({ u"extera/option/"_q + key, { row, {} } });
					}
					checks.push_back(view);
					continue;
				}
				const auto checkbox = inner->add(
					object_ptr<Ui::Checkbox>(
						inner,
						entry.title ? (*entry.title)(tr::now) : entry.text,
						Extera::Bool(entry.key),
						st::settingsCheckbox),
					st::settingsButtonNoIcon.padding);
				const auto button = Ui::CreateChild<Ui::RippleButton>(
					inner,
					st::defaultRippleAnimation);
				button->stackUnder(checkbox);
				rpl::combine(
					inner->widthValue(),
					checkbox->geometryValue()
				) | rpl::on_next([=](int w, const QRect &r) {
					button->setGeometry(0, r.y(), w, r.height());
				}, button->lifetime());
				checkbox->setAttribute(Qt::WA_TransparentForMouseEvents);
				const auto view = checkbox->checkView();
				button->setClickedCallback([=] {
					view->setChecked(!view->checked(), anim::type::normal);
				});
				const auto key = entry.key;
				if (highlights) {
					highlights->push_back({
						u"extera/option/"_q + key,
						{ button, {} },
					});
				}
				view->checkedChanges(
				) | rpl::on_next([=](bool checked) {
					Config().setBool(key, checked);
					if (NeedsRestart(key)) {
						AskRestart(controller);
					}
				}, checkbox->lifetime());
				checks.push_back(view);
			}
			const auto wrapRaw = wrap.data();
			wrapRaw->hide(anim::type::instant);
			const auto header = AddInnerToggle(
				raw,
				st::settingsButtonNoIcon,
				std::move(checks),
				wrapRaw,
				title(),
				std::nullopt,
				{});
			if (material) {
				header->setProperty("hgJoinTop", true);
				header->setProperty("hgJoinBottom", true);
			}
			raw->add(std::move(wrap));
			if (controller && optionIds.contains(controller->window().highlightControlId())) {
				wrapRaw->show(anim::type::instant);
			}
			return result;
		},
		.id = u"extera/"_q + id,
		.altIds = optionIds,
		.title = title(),
	});
}

void AddPreview(
		SectionBuilder &builder,
		const QString &key,
		int height,
		Fn<void(QPainter&, QRect, int)> paint,
		Fn<int()> heightValue = nullptr) {
	builder.add([=](const WidgetContext &ctx) {
		auto result = object_ptr<Ui::FixedHeightWidget>(
			ctx.container,
			heightValue ? heightValue() : height);
		const auto raw = result.data();
		raw->paintRequest(
		) | rpl::on_next([=] {
			auto p = QPainter(raw);
			auto hq = PainterHighQualityEnabler(p);
			const auto frame = raw->rect();
			p.setPen(Qt::NoPen);
			p.setBrush(st::boxDividerBg);
			const auto radius = st::exteraCardRadius;
			p.drawRoundedRect(frame, radius, radius);
			paint(p, frame, Extera::Int(key));
		}, raw->lifetime());
		Config().intChanges(
			key
		) | rpl::on_next([=] {
			if (heightValue) {
				raw->resize(raw->width(), heightValue());
			}
			raw->update();
		}, raw->lifetime());
		return SectionBuilder::WidgetToAdd{
			.widget = std::move(result),
			.margin = st::exteraPreviewPadding,
		};
	});
}

void PaintAvatarPreview(QPainter &p, QRect frame, int corners) {
	const auto size = st::exteraPreviewAvatar;
	const auto left = frame.x() + st::exteraPreviewSkip;
	const auto top = frame.y() + (frame.height() - size) / 2;
	const auto radius = size * std::clamp(corners, 0, 28) / 56.;
	p.setBrush(st::windowSubTextFg);
	p.setOpacity(0.5);
	p.drawRoundedRect(QRectF(left, top, size, size), radius, radius);
	const auto line = st::exteraPreviewLine;
	const auto textLeft = left + size + st::exteraPreviewSkip;
	const auto available = frame.right() - textLeft - st::exteraPreviewSkip;
	p.setOpacity(0.3);
	p.drawRoundedRect(
		QRectF(textLeft, top + size / 4. - line / 2., available * 0.45, line),
		line / 2.,
		line / 2.);
	p.drawRoundedRect(
		QRectF(textLeft, top + size * 3 / 4. - line / 2., available * 0.8, line),
		line / 2.,
		line / 2.);
	p.setOpacity(1.);
}

[[nodiscard]] int StickerPreviewHeight() {
	return st::exteraPreviewBubble
		+ 3 * st::exteraPreviewSkip
		+ style::ConvertScale(256);
}

void PaintStickerPreview(QPainter &p, QRect frame, int value) {
	// Built in, so the preview shows the same sticker on every account.
	static const auto image = QImage(
		u":/gui/art/extera/preview_sticker.png"_q);
	const auto skip = st::exteraPreviewSkip;
	const auto side = std::clamp(
		st::maxStickerSize * value / 14,
		style::ConvertScale(50),
		style::ConvertScale(256));
	const auto bubble = QRectF(
		frame.x() + skip,
		frame.y() + skip,
		frame.width() * 0.4,
		st::exteraPreviewBubble);
	p.setBrush(st::msgInBg);
	p.drawRoundedRect(bubble, st::bubbleRadiusLarge, st::bubbleRadiusLarge);
	const auto target = QRect(
		frame.x() + frame.width() - skip - side,
		frame.y() + 2 * skip + st::exteraPreviewBubble,
		side,
		side);
	{
		auto hq = PainterHighQualityEnabler(p);
		p.drawImage(target, image);
	}
}

struct AppIconInfo {
	QString id;
	QString title;
	QString author;
};

[[nodiscard]] const std::vector<AppIconInfo> &AppIcons() {
	static const auto result = std::vector<AppIconInfo>{
		{ QString(), QString(), u"exteraGram"_q },
		{ u"orbit"_q, u"Orbit"_q, u"exteraGram"_q },
		{ u"editor"_q, u"Editor"_q, u"exteraGram"_q },
		{ u"mole"_q, u"Mole"_q, u"whatwherewhywhen"_q },
		{ u"echpochmak"_q, u"Echpochmak"_q, u"whatwherewhywhen"_q },
		{ u"avatar"_q, u"Avatar"_q, u"cIick_cIack"_q },
		{ u"candy"_q, u"Candy"_q, u"impulz3"_q },
		{ u"guitar"_q, u"Guitar"_q, u"nekto_nkt"_q },
		{ u"sus"_q, u"Impostor"_q, u"MilesBlooper"_q },
		{ u"frog"_q, u"Frog"_q, u"cIick_cIack"_q },
		{ u"hamster"_q, u"Hamster"_q, u"whatwherewhywhen"_q },
		{ u"sponge"_q, u"Sponge"_q, u"nneeuurr"_q },
		{ u"invincible"_q, u"Invincible"_q, u"exteraGram"_q },
		{ u"flappy"_q, u"Flappy"_q, u"nneeuurr"_q },
		{ u"nyan_cat"_q, u"Nyan Cat"_q, u"n1ksly"_q },
		{ u"ice_age"_q, u"Ice Age"_q, u"exteraGram"_q },
		{ u"fish"_q, u"Fish"_q, u"whatwherewhywhen"_q },
		{ u"psychosis"_q, u"Psychosis"_q, u"cIick_cIack"_q },
		{ u"xp"_q, u"XP"_q, u"weizoqq"_q },
		{ u"nasa"_q, u"NASA"_q, u"cIick_cIack"_q },
		{ u"cyberpunk"_q, u"Cyberpunk"_q, u"exteraGram"_q },
		{ u"space"_q, u"Space"_q, u"exteraGram"_q },
		{ u"jellyfish"_q, u"Jellyfish"_q, u"whatwherewhywhen"_q },
		{ u"human"_q, u"Human"_q, u"cIick_cIack"_q },
		{ u"sunset"_q, u"Sunset"_q, u"exteraGram"_q },
		{ u"amethyst"_q, u"Amethyst"_q, u"exteraGram"_q },
		{ u"aurora"_q, u"Aurora"_q, u"exteraGram"_q },
		{ u"osu"_q, u"osu!"_q, u"ataeshi"_q },
		{ u"google"_q, u"Google"_q, u"exteraGram"_q },
		{ u"google26"_q, u"Google '26"_q, u"Slucket"_q },
		{ u"winter"_q, u"Winter"_q, u"exteraGram"_q },
		{ u"beta"_q, u"Beta"_q, u"exteraGram"_q },
		{ u"round"_q, u"Round"_q, u"exteraGram"_q },
	};
	return result;
}

[[nodiscard]] QImage AppIconImage(const QString &id) {
	return QImage(id.isEmpty()
		? u":/gui/art/logo_256.png"_q
		: (u":/gui/art/extera_icons/"_q + id + u".png"_q));
}

void PaintAppIcon(QPainter &p, const QImage &image, QRect rect) {
	auto hq = PainterHighQualityEnabler(p);
	auto path = QPainterPath();
	const auto radius = rect.width() * 0.26;
	path.addRoundedRect(rect, radius, radius);
	p.save();
	p.setClipPath(path);
	p.drawImage(rect, image);
	p.restore();
}

void ShowMessageActionsBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		const auto key = u"menu_hidden_actions"_q;
		box->setWidth(st::boxWideWidth);
		box->setTitle(tr::lng_extera_message_actions());
		const auto list = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			style::margins());
		for (const auto &id : Extera::QuickActionIds()) {
			const auto button = list->add(Settings::CreateButtonWithIcon(
				list,
				rpl::single(Extera::QuickActionTitle(id)),
				st::settingsButton,
				{ Extera::QuickActionIcon(id) }));
			button->toggleOn(Config().stringChanges(key) | rpl::map([=](const QString &value) {
				return !value.split(',', Qt::SkipEmptyParts).contains(id);
			}));
			button->toggledChanges() | rpl::on_next([=](bool visible) {
				auto hidden = Extera::String(key).split(',', Qt::SkipEmptyParts);
				if (hidden.contains(id) != visible) {
					return;
				}
				if (visible) {
					hidden.removeAll(id);
				} else {
					hidden.push_back(id);
				}
				Config().setString(key, hidden.join(','));
			}, button->lifetime());
		}
		Ui::AddDividerText(list, tr::lng_extera_message_actions_about());
		box->addLeftButton(tr::lng_signin_reset(), [=] {
			Config().setString(key, QString());
		});
		box->addButton(tr::lng_box_done(), [=] { box->closeBox(); });
	}));
}

void ShowQuickActionsBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		constexpr auto kLimit = 5;
		box->setTitle(tr::lng_extera_quick_actions_buttons());
		box->addButton(tr::lng_box_done(), [=] { box->closeBox(); });

		auto chosen = Extera::String(u"menu_quick_items"_q).split(
			',',
			Qt::SkipEmptyParts);
		auto order = chosen;
		for (const auto &id : Extera::QuickActionIds()) {
			if (!order.contains(id)) {
				order.push_back(id);
			}
		}
		const auto state = box->lifetime().make_state<QStringList>(chosen);
		const auto list = box->addRow(
			object_ptr<Ui::VerticalLayout>(box),
			style::margins());
		const auto dragging = list->lifetime().make_state<bool>(false);
		const auto save = [=] {
			auto result = QStringList();
			for (auto i = 0; i != list->count(); ++i) {
				const auto id = list->widgetAt(i)->property(
					"extera_quick_id").toString();
				if (state->contains(id)) {
					result.push_back(id);
				}
			}
			*state = result;
			Config().setString(u"menu_quick_items"_q, result.join(','));
		};
		for (const auto &id : order) {
			const auto button = list->add(Settings::CreateButtonWithIcon(
				list,
				rpl::single(Extera::QuickActionTitle(id)),
				st::settingsButton,
				{ Extera::QuickActionIcon(id) }));
			button->setProperty("extera_quick_id", id);
			const auto forced = button->lifetime().make_state<
				rpl::event_stream<bool>>();
			button->toggleOn(rpl::single(
				chosen.contains(id)
			) | rpl::then(forced->events()), true);
			button->setClickedCallback([=] {
				if (!*dragging) {
					forced->fire(!button->toggled());
				}
			});
			button->toggledValue(
			) | rpl::skip(1) | rpl::on_next([=](bool on) {
				if (on && !state->contains(id)) {
					if (state->size() >= kLimit) {
						controller->showToast(
							tr::lng_extera_quick_actions_limit(tr::now));
						crl::on_main(button, [=] {
							forced->fire(false);
						});
						return;
					}
					state->push_back(id);
				} else if (!on) {
					state->removeAll(id);
				}
				save();
			}, button->lifetime());
		}
		const auto reorder = list->lifetime().make_state<
			Ui::VerticalLayoutReorder>(list);
		reorder->updates(
		) | rpl::on_next([=](Ui::VerticalLayoutReorder::Single data) {
			using State = Ui::VerticalLayoutReorder::State;
			if (data.state == State::Started) {
				*dragging = true;
				return;
			}
			crl::on_main(list, [=] {
				*dragging = false;
			});
			if (data.state == State::Applied) {
				save();
			}
		}, list->lifetime());
		reorder->start();
		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				tr::lng_extera_quick_actions_about(),
				st::boxDividerLabel),
			st::exteraQuickAboutPadding);
	}));
}

void ShowAppIconBox(not_null<Window::SessionController*> controller) {
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setStyle(st::exteraInstallBox);
		box->setWidth(st::exteraAppIconBoxWidth);
		box->setNoContentMargin(true);
		box->addTopButton(st::boxTitleClose, [=] { box->closeBox(); });
		const auto &icons = AppIcons();
		const auto images = std::make_shared<std::vector<QImage>>();
		for (const auto &icon : icons) {
			images->push_back(AppIconImage(icon.id));
		}
		const auto current = [&] {
			const auto id = Extera::String(u"app_icon"_q);
			for (auto i = 0; i != int(icons.size()); ++i) {
				if (icons[i].id == id) {
					return i;
				}
			}
			return 0;
		}();
		const auto selected = box->lifetime().make_state<
			rpl::variable<int>>(current);
		const auto title = [=](int index) {
			const auto &icon = AppIcons()[index];
			return icon.title.isEmpty()
				? tr::lng_extera_app_icon_default(tr::now)
				: icon.title;
		};

		const auto preview = box->addRow(
			object_ptr<Ui::RpWidget>(box),
			st::exteraAppIconPreviewPadding);
		preview->resize(
			preview->width(),
			st::exteraAppIconPreview);
		preview->paintRequest() | rpl::on_next([=] {
			auto p = QPainter(preview);
			const auto size = st::exteraAppIconPreview;
			PaintAppIcon(
				p,
				(*images)[selected->current()],
				QRect((preview->width() - size) / 2, 0, size, size));
		}, preview->lifetime());
		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				selected->value() | rpl::map(title),
				st::exteraInstallName),
			st::exteraInstallNamePadding,
			style::al_top);
		const auto author = box->addRow(
			object_ptr<Ui::FlatLabel>(box, st::exteraAppIconAuthor),
			st::exteraInstallVersionPadding,
			style::al_top);
		selected->value() | rpl::on_next([=](int index) {
			const auto name = AppIcons()[index].author;
			author->setMarkedText(
				tr::link(u"@"_q + name, u"https://t.me/"_q + name));
			preview->update();
		}, author->lifetime());

		const auto columns = 4;
		const auto cell = st::exteraAppIconCellWidth;
		const auto cellHeight = st::exteraAppIconCellHeight;
		const auto rows = (int(icons.size()) + columns - 1) / columns;
		const auto grid = box->addRow(
			object_ptr<Ui::FixedHeightWidget>(box, rows * cellHeight),
			st::exteraAppIconGridPadding);
		const auto layout = [=] {
			const auto skip = (grid->width() - columns * cell) / 2;
			return skip;
		};
		grid->paintRequest() | rpl::on_next([=] {
			auto p = QPainter(grid);
			auto hq = PainterHighQualityEnabler(p);
			const auto skip = layout();
			const auto size = st::exteraAppIconSize;
			for (auto i = 0; i != int(images->size()); ++i) {
				const auto x = skip + (i % columns) * cell;
				const auto y = (i / columns) * cellHeight;
				const auto rect = QRect(x + (cell - size) / 2, y, size, size);
				PaintAppIcon(p, (*images)[i], rect);
				if (i == selected->current()) {
					p.setBrush(Qt::NoBrush);
					p.setPen(QPen(st::windowActiveTextFg, st::lineWidth * 2));
					p.drawEllipse(rect.marginsAdded({ 4, 4, 4, 4 }));
				}
				p.setPen(st::windowFg);
				p.setFont(st::exteraAppIconCaptionFont);
				const auto caption = st::exteraAppIconCaptionFont->elided(
					title(i),
					cell - 4);
				p.drawText(
					QRect(x, y + size + st::exteraAppIconCaptionSkip, cell, st::exteraAppIconCaptionFont->height),
					Qt::AlignHCenter | Qt::AlignTop,
					caption);
			}
		}, grid->lifetime());
		grid->setCursor(style::cur_pointer);
		grid->events(
		) | rpl::filter([](not_null<QEvent*> e) {
			return e->type() == QEvent::MouseButtonRelease;
		}) | rpl::on_next([=](not_null<QEvent*> e) {
			const auto mouse = static_cast<QMouseEvent*>(e.get());
			const auto point = mouse->pos();
			if (mouse->button() != Qt::LeftButton || !grid->rect().contains(point)
					|| point.x() < layout()) {
				return;
			}
			const auto column = (point.x() - layout()) / cell;
			const auto row = point.y() / cellHeight;
			const auto index = row * columns + column;
			if (column < 0
				|| column >= columns
				|| index < 0
				|| index >= int(images->size())) {
				return;
			}
			*selected = index;
			grid->update();
		}, grid->lifetime());

		const auto button = box->addRow(
			object_ptr<Ui::RoundButton>(
				box,
				selected->value() | rpl::map([=](int index) {
					return (index == current)
						? tr::lng_extera_app_icon_keep(tr::now)
						: tr::lng_extera_app_icon_apply(tr::now);
				}),
				st::exteraInstallButton),
			st::exteraInstallCancelMargin);
		button->setFullRadius(true);
		button->setTextTransform(Ui::RoundButtonTextTransform::NoTransform);
		box->widthValue() | rpl::on_next([=](int width) {
			const auto margin = st::exteraInstallCancelMargin;
			button->setFullWidth(width - margin.left() - margin.right());
		}, button->lifetime());
		button->setClickedCallback([=] {
			const auto index = selected->current();
			box->closeBox();
			if (index == current) {
				return;
			}
			Config().setString(u"app_icon"_q, AppIcons()[index].id);
			ShowRestartPrompt(controller);
		});
	}));
}

void AddAbout(SectionBuilder &builder, rpl::producer<QString> text) {
	builder.addAbout(std::move(text));
}

// General

void AddCoreToggle(
		SectionBuilder &builder,
		const QString &id,
		rpl::producer<QString> title,
		Fn<bool()> get,
		Fn<void(bool)> set) {
	const auto button = builder.addButton({
		.id = u"extera/"_q + id,
		.title = std::move(title),
		.st = &st::settingsButtonNoIcon,
		.toggled = rpl::single(get()),
	});
	if (button) {
		button->toggledValue(
		) | rpl::filter([=](bool value) {
			return value != get();
		}) | rpl::on_next([=](bool value) {
			set(value);
			Core::App().saveSettingsDelayed();
		}, button->lifetime());
	}
}

void AddStreamerRow(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto &st = st::exteraButtonWithSubtitle;
	const auto button = builder.addButton({
		.id = u"extera/streamer_mask"_q,
		.title = tr::lng_extera_streamer_mode(),
		.st = &st,
		.onClick = [=] {
			if (controller) {
				Extera::Streamer::ShowSettings(controller);
			}
		},
		.keywords = { u"streamer"_q, u"privacy"_q, u"маскировка"_q },
	});
	if (!button) {
		return;
	}
	const auto label = Ui::CreateChild<Ui::FlatLabel>(
		button,
		tr::lng_extera_streamer_mode_about(),
		st::exteraSubtitle);
	const auto toggle = Ui::CreateChild<Ui::AbstractButton>(button);
	const auto view = toggle->lifetime().make_state<Ui::ToggleView>(
		st.toggle,
		Extera::Streamer::Active(),
		[=] { toggle->update(); });
	const auto size = view->getSize();
	const auto skip = st::exteraStreamerToggleSkip;
	toggle->resize(size.width() + 2 * skip, button->height());
	toggle->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(toggle);
		p.fillRect(
			QRect(0, (toggle->height() - st::exteraStreamerSplit) / 2, st::lineWidth, st::exteraStreamerSplit),
			st::windowBgRipple);
		view->paint(
			p,
			skip,
			(toggle->height() - size.height()) / 2,
			toggle->width());
	}, toggle->lifetime());
	toggle->setClickedCallback([=] {
		Config().setBool(
			u"streamer_mask"_q,
			!Extera::Streamer::Active());
	});
	Config().boolChanges(
		u"streamer_mask"_q
	) | rpl::on_next([=](bool value) {
		view->setChecked(value, anim::type::normal);
	}, toggle->lifetime());
	button->sizeValue() | rpl::on_next([=](QSize outer) {
		toggle->resize(toggle->width(), outer.height());
		toggle->moveToRight(st.padding.right() - skip, 0, outer.width());
	}, toggle->lifetime());
	BindSubtitle(button, label, toggle->width());
}

void BuildTranslation(SectionBuilder &builder) {
	builder.addSkip();
	BuildAyuTranslator(builder);
	const auto controller = builder.controller();
	const auto settings = &Core::App().settings();

	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		u"Языки и кнопки"_q, u"Languages and controls"_q)));
	builder.card([&] {
		AddCoreToggle(
			builder,
			u"translate_button"_q,
			tr::lng_extera_translate_button(),
			[=] { return settings->translateButtonEnabled(); },
			[=](bool v) { settings->setTranslateButtonEnabled(v); });
		AddCoreToggle(
			builder,
			u"translate_chats"_q,
			tr::lng_extera_translate_chats(),
			[=] { return settings->translateChatEnabled(); },
			[=](bool v) { settings->setTranslateChatEnabled(v); });
		AddChoice(
			builder,
			u"translate_provider"_q,
			tr::lng_extera_translate_provider,
			{
				&tr::lng_extera_provider_telegram,
				&tr::lng_extera_provider_google,
			});
		builder.addButton({
			.id = u"extera/translate_target"_q,
			.title = tr::lng_extera_translate_target(),
			.st = &st::settingsButtonNoIcon,
			.label = settings->translateToValue(
			) | rpl::map([](LanguageId id) {
				return Ui::LanguageName(id);
			}),
			.onClick = [=] {
				controller->show(Ui::ChooseTranslateToBox(
					settings->translateTo(),
					[=](LanguageId id) {
						settings->setTranslateTo(id);
						Core::App().saveSettingsDelayed();
					}));
			},
		});
		builder.addButton({
			.id = u"extera/translate_skip"_q,
			.title = tr::lng_extera_translate_skip(),
			.st = &st::settingsButtonNoIcon,
			.label = settings->skipTranslationLanguagesValue(
			) | rpl::map([](const std::vector<LanguageId> &list) {
				auto names = QStringList();
				for (const auto &id : list) {
					names.push_back(Ui::LanguageName(id));
				}
				return names.join(u", "_q);
			}),
			.onClick = [=] {
				controller->show(Ui::EditSkipTranslationLanguages());
			},
		});
	});
	AddAbout(builder, tr::lng_extera_translate_about());
}

void BuildGeneral(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		u"Формат чисел"_q, u"Number format"_q)));
	builder.card([&] {
		AddToggle(
			builder,
			u"disable_number_rounding"_q,
			tr::lng_extera_number_rounding(),
			{},
			rpl::single(QString::fromUtf8("1.23K \xE2\x86\x92 1,234")));
		AddToggle(
			builder,
			u"time_with_seconds"_q,
			tr::lng_extera_time_seconds(),
			{},
			rpl::single(QString::fromUtf8("12:34 \xE2\x86\x92 12:34:56")));
		AddToggle(
			builder,
			u"filter_zalgo"_q,
			tr::lng_extera_filter_zalgo());
	});

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_speed_boost());
	builder.card([&] {
		const auto speeds = std::vector<const Phrase*>{
			&tr::lng_extera_speed_off,
			&tr::lng_extera_speed_fast,
			&tr::lng_extera_speed_ultra,
		};
		AddSlider(
			builder,
			u"download_boost"_q,
			tr::lng_extera_speed_boost,
			{ 0, 1, 2 },
			speeds,
			[=](int value) { return (*speeds[value])(tr::now); },
			false);
		AddToggle(
			builder,
			u"upload_boost"_q,
			tr::lng_extera_upload_boost());
		AddToggle(
			builder,
			u"disable_notification_delay"_q,
			tr::lng_extera_disable_notify_delay());
	});
	AddAbout(builder, tr::lng_extera_speed_about());

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_storage());
	builder.card([&] {
		builder.addButton({
			.id = u"extera/save_folder"_q,
			.title = tr::lng_extera_save_folder(),
			.st = &st::settingsButtonNoIcon,
			.onClick = [=] {
				controller->show(Box<DownloadPathBox>(controller));
			},
		});
	});
	AddAbout(builder, tr::lng_extera_save_folder_about());

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_profile());
	builder.card([&] {
		AddToggle(
			builder,
			u"relative_last_seen"_q,
			tr::lng_extera_relative_last_seen(),
			{},
			tr::lng_extera_lastseen_days(lt_count, rpl::single(2.)));
		AddToggle(
			builder,
			u"clean_links"_q,
			rpl::single(Extera::Text(
				u"Удалять UTM и рекламные метки при открытии ссылок"_q,
				u"Remove UTM and ad click IDs when opening links"_q)));
		AddToggle(
			builder,
			u"approx_last_seen"_q,
			rpl::single(Extera::Text(
				QString::fromUtf8("Примерное время в сети"),
				QString::fromUtf8("Approximate last seen"))));
		AddToggle(
			builder,
			u"hide_phone"_q,
			tr::lng_extera_hide_phone());
		AddChoice(
			builder,
			u"show_id_dc"_q,
			tr::lng_extera_show_id_dc,
			{
				&tr::lng_extera_id_hidden,
				&tr::lng_extera_id_telegram,
				&tr::lng_extera_id_bot,
			});
	});

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_archive());
	builder.card([&] {
		const auto session = builder.session();
		const auto hideArchive = builder.addButton({
			.id = u"extera/hide_archive"_q,
			.title = tr::lng_extera_hide_archive(),
			.st = &st::settingsButtonNoIcon,
			.toggled = rpl::single(session->settings().archiveInMainMenu()),
			.keywords = { u"archive"_q },
		});
		if (hideArchive) {
			hideArchive->toggledValue(
			) | rpl::filter([=](bool value) {
				return (value != session->settings().archiveInMainMenu());
			}) | rpl::on_next([=](bool value) {
				session->settings().setArchiveInMainMenu(value);
				session->saveSettingsDelayed();
			}, hideArchive->lifetime());
		}
	});
	AddAbout(builder, tr::lng_extera_hide_archive_about());
}

// Appearance

using Extera::ThemeColors::Monet;
using Extera::ThemeColors::Rgb;

[[nodiscard]] Rgb RgbOf(const QColor &c) {
	return { c.red(), c.green(), c.blue() };
}

[[nodiscard]] QColor MonetSeed() {
	const auto seed = QColor(Extera::String(u"monet_seed"_q));
	return seed.isValid() ? seed : QColor(134, 99, 214);
}

[[nodiscard]] Monet CurrentMonet(QColor seed = {}) {
	return {
		.seed = RgbOf(seed.isValid() ? seed : MonetSeed()),
		.mode = std::clamp(Extera::Int(u"monet_mode"_q), 0, 2),
		.brightness = Extera::Int(u"monet_brightness"_q),
		.intensity = Extera::Int(u"monet_intensity"_q),
	};
}

[[nodiscard]] QColor MonetTone(
		const QByteArray &name,
		QColor original,
		const Monet &style) {
	const auto key = std::string_view(name.constData(), size_t(name.size()));
	const auto rgb = Extera::ThemeColors::Tone(
		key,
		RgbOf(original),
		original.hslHue(),
		original.hslSaturation(),
		style);
	return QColor(rgb.r, rgb.g, rgb.b, original.alpha());
}

struct MonetEntry {
	QByteArray name;
	QByteArray raw;
	QColor literal;
};

// Parse the bundled palettes once. Dragging a slider must not reopen an
// archive, switch the active theme, write files or restart its revert timer.
[[nodiscard]] const std::vector<MonetEntry> &MonetEntries(bool dark) {
	const auto read = [](const QString &path) {
		auto result = std::vector<MonetEntry>();
		const auto original = Window::Theme::ReadPaletteContent(path);
		if (!original || !Window::Theme::ReadPaletteValues(*original, [&](
				QLatin1String name, QLatin1String value) {
			auto raw = QByteArray(value.data(), value.size());
			auto color = QColor();
			if (raw.startsWith('#') && (raw.size() == 7 || raw.size() == 9)) {
				// Telegram palettes use #RRGGBBAA, not Qt's #AARRGGBB.
				color = QColor(QString::fromLatin1(raw.left(7)));
				if (color.isValid() && raw.size() == 9) {
					color.setAlpha(raw.mid(7).toInt(nullptr, 16));
				}
			}
			result.push_back({ QByteArray(name.data(), name.size()), raw, color });
			return true;
		})) {
			result.clear();
		}
		return result;
	};
	if (dark) {
		static const auto entries = read(u":/gui/night.tdesktop-theme"_q);
		return entries;
	}
	static const auto entries = read(u":/gui/day-blue.tdesktop-theme"_q);
	return entries;
}

[[nodiscard]] QColor MonetValue(const MonetEntry &entry, const Monet &style) {
	if (style.mode == 2) {
		const auto key = std::string_view(entry.name.constData(), size_t(entry.name.size()));
		if (const auto rgb = Extera::ThemeColors::Caption(key)) {
			return QColor(rgb->r, rgb->g, rgb->b);
		}
	}
	return entry.literal.isValid()
		? MonetTone(entry.name, entry.literal, style)
		: QColor();
}

[[nodiscard]] QColor SampleColor(const Monet &style, QByteArray name, QColor fallback) {
	const auto &entries = MonetEntries(style.mode != 1);
	// The bundled day-blue palette inherits titleBgActive from titleBg.
	// Don't accidentally sample the current dark desktop title instead.
	if (style.mode == 1 && name == "titleBgActive") {
		name = "titleBg";
	}
	// A reference points at an earlier key. Resolve only the few colours
	// visible in the preview; the actual palette retains all aliases.
	for (auto i = entries.crbegin(); i != entries.crend(); ++i) {
		if (i->name == name) {
			const auto color = MonetValue(*i, style);
			if (color.isValid()) {
				return color;
			}
			name = i->raw;
		}
	}
	return fallback;
}

[[nodiscard]] bool PreviewMonet() {
	const auto style = CurrentMonet();
	auto bytes = QByteArray();
	for (const auto &entry : MonetEntries(style.mode != 1)) {
		const auto color = MonetValue(entry, style);
		auto raw = entry.raw;
		if (color.isValid()) {
			raw = color.name().toLatin1();
			if (entry.literal.isValid() && entry.raw.size() == 9) {
				raw += entry.raw.mid(7); // Preserve Telegram's alpha suffix.
			}
		}
		bytes += entry.name + ": " + raw + ";\n";
	}
	if (bytes.isEmpty()) {
		return false;
	}
	auto preview = Window::Theme::PreviewFromFile(
		bytes,
		u"HeartGram-Monet.tdesktop-palette"_q,
		{});
	return preview && Window::Theme::Apply(std::move(preview));
}

enum class SampleKind {
	Monet,
	Bubbles,
	Wallpaper,
	ChatHighlight,
};

[[nodiscard]] int SampleHeight(SampleKind kind) {
	const auto line = st::normalFont->height + style::ConvertScale(12);
	return (kind == SampleKind::Wallpaper)
		? style::ConvertScale(132)
		: ((kind == SampleKind::Monet || kind == SampleKind::ChatHighlight)
			? 3 : 2) * line + style::ConvertScale(24);
}

void PaintChatHighlightSample(QPainter &p, QRect frame, QColor draft) {
	struct Row {
		QColor bg;
		QColor fg;
		QString label;
	};
	const auto tiles = Extera::Bool(u"md3_chat_list"_q);
	const auto raisedTiles = tiles && Extera::Bool(u"md3_tile_background"_q);
	const auto idle = st::dialogsBg->c;
	const auto rows = std::array{
		Row{ raisedTiles ? anim::color(idle, st::windowFg->c, 0.03) : idle,
			st::dialogsNameFg->c,
			Extera::Text(u"Обычный чат"_q, u"Chat"_q) },
		Row{ st::dialogsBgOver->c, st::dialogsNameFgOver->c,
			Extera::Text(u"Под курсором"_q, u"Hovered chat"_q) },
		Row{ draft.isValid()
				? Dialogs::Ui::PreviewActiveRowBackground(draft)
				: Dialogs::Ui::ActiveRowBackground()->c,
			st::dialogsNameFgActive->c,
			Extera::Text(u"Открытый чат"_q, u"Open chat"_q) },
	};
	p.fillRect(frame, idle);
	const auto pad = style::ConvertScale(8);
	const auto gap = style::ConvertScale(tiles ? 3 : 1);
	const auto height = (frame.height() - 2 * pad - 2 * gap) / 3;
	const auto radius = tiles ? style::ConvertScale(5) : 0;
	p.setFont(st::normalFont);
	for (const auto &row : rows) {
		const auto rect = QRect(frame.x() + pad, frame.y() + pad,
			frame.width() - 2 * pad, height);
		frame.translate(0, height + gap);
		if (rect.width() <= 2 * pad || rect.isEmpty()) {
			continue;
		}
		p.setPen(Qt::NoPen);
		p.setBrush(row.bg);
		p.drawRoundedRect(rect, radius, radius);
		p.setPen(row.fg);
		const auto caption = rect.adjusted(pad, 0, -pad, 0);
		p.drawText(caption, Qt::AlignVCenter | Qt::AlignLeading,
			st::normalFont->elided(row.label, caption.width()));
	}
}

class WallpaperStrip final : public Ui::FixedHeightWidget {
public:
	WallpaperStrip(QWidget *parent, QString title, QStringList labels)
	: FixedHeightWidget(parent, headerHeight() + tileHeight())
	, _title(std::move(title))
	, _labels(std::move(labels)) {
		setCursor(Qt::PointingHandCursor);
		setFocusPolicy(Qt::StrongFocus);
		Config().intChanges(u"wallpaper_filter"_q) | rpl::on_next([=](int id) {
			const auto i = std::find(kOrder.begin(), kOrder.end(), id);
			_selected = (i == kOrder.end()) ? 0 : int(i - kOrder.begin());
			setAccessibleName(_title + u" · "_q + _labels[kOrder[_selected]]);
			centerSelection();
		}, lifetime());
		widthValue() | rpl::on_next([=](int) {
			centerSelection();
		}, lifetime());
	}

	void sample(const QImage &poster, not_null<Ui::ChatTheme*> theme, QSize size) {
		const auto &bg = theme->background();
		if (!poster.isNull()) {
			prepare(poster);
		} else if (bg.colorForFill) {
			if (_solid != *bg.colorForFill) {
				auto image = QImage(1, 1, QImage::Format_RGB32);
				image.fill(*bg.colorForFill);
				prepare(image);
				_solid = *bg.colorForFill;
			}
		} else if (!bg.isPattern && !bg.prepared.isNull()) {
			prepare(bg.prepared);
		} else {
			const auto &pix = theme->backgroundState(size).now.pixmap;
			if (!pix.isNull() && _sourceKey != pix.cacheKey()) {
				prepare(pix.toImage(), pix.cacheKey());
			}
		}
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto accent = st::windowActiveTextFg->c;
		const auto h = headerHeight();
		const auto cap = QRect(0, 0, std::max(0, width() - 2 * h), h);
		p.setFont(st::normalFont);
		p.setPen(st::windowFg);
		p.drawText(cap, Qt::AlignVCenter | Qt::AlignLeft,
			st::normalFont->elided(_title, cap.width()));
		for (const auto direction : { -1, 1 }) {
			const auto center = QPointF(width() - (direction < 0 ? 1.5 : 0.5) * h, h * 0.5);
			const auto dx = style::ConvertScale(4) * direction;
			const auto dy = style::ConvertScale(5);
			const auto enabled = direction < 0 ? _offset > 0 : _offset < limit();
			p.setOpacity(enabled ? 1. : 0.3);
			p.setPen(QPen(accent, style::ConvertScale(2), Qt::SolidLine, Qt::RoundCap));
			p.drawLine(center + QPointF(-dx / 2., -dy), center + QPointF(dx / 2., 0));
			p.drawLine(center + QPointF(-dx / 2., dy), center + QPointF(dx / 2., 0));
		}
		p.setOpacity(1.);
		const auto &font = st::exteraSubtitle.style.font;
		p.setFont(font);
		const auto radius = style::ConvertScale(11);
		const auto pad = style::ConvertScale(4);
		for (auto i = 0; i != int(kOrder.size()); ++i) {
			const auto id = kOrder[i];
			const auto x = i * tileWidth() - _offset;
			if (x >= width() || x + tileWidth() <= 0) {
				continue;
			}
			const auto target = QRect(x + pad, h + pad, tileWidth() - 2 * pad, style::ConvertScale(58));
			auto shape = QPainterPath();
			shape.addRoundedRect(QRectF(target), radius, radius);
			if (_samples[id].isNull()) {
				p.fillPath(shape, st::windowBgOver->c);
			} else {
				p.save();
				p.setClipPath(shape, Qt::IntersectClip);
				p.drawImage(target, _samples[id]);
				p.restore();
			}
			if (i == _selected) {
				p.strokePath(shape, QPen(accent, style::ConvertScale(hasFocus() ? 3 : 2)));
			}
			p.setPen(i == _selected ? accent : st::windowSubTextFg->c);
			p.drawText(QRect(x, target.bottom() + pad, tileWidth(), font->height + pad),
				Qt::AlignCenter, font->elided(_labels[id], tileWidth() - pad));
		}
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() != Qt::LeftButton) {
			return;
		}
		const auto x = e->pos().x();
		const auto h = headerHeight();
		if (e->pos().y() < h) {
			if (x >= width() - 2 * h) {
				const auto step = std::max(1, width() / tileWidth() - 1) * tileWidth();
				scrollBy(x < width() - h ? -step : step);
			}
		} else {
			pick((x + _offset) / tileWidth());
		}
	}

	void wheelEvent(QWheelEvent *e) override {
		const auto pixel = !e->pixelDelta().isNull();
		const auto delta = pixel ? e->pixelDelta() : e->angleDelta();
		const auto d = delta.x() ? delta.x() : delta.y();
		scrollBy(pixel ? -d : -qRound(d * tileWidth() / 120.));
		e->accept();
	}

	void keyPressEvent(QKeyEvent *e) override {
		switch (e->key()) {
		case Qt::Key_Left: pick(_selected - 1); break;
		case Qt::Key_Right: pick(_selected + 1); break;
		case Qt::Key_Home: pick(0); break;
		case Qt::Key_End: pick(int(kOrder.size()) - 1); break;
		default: FixedHeightWidget::keyPressEvent(e); break;
		}
	}

private:
	// Match Android's visual order without changing saved preset ids.
	static constexpr auto kOrder = std::array{
		0, 8, 9, 1, 2, 3, 4, 5, 6, 7, 10, 11, 12, 13, 14, 15, 16, 17 };
	static int headerHeight() { return st::normalFont->height + style::ConvertScale(14); }
	static int tileWidth() { return style::ConvertScale(80); }
	static int tileHeight() { return style::ConvertScale(76) + st::exteraSubtitle.style.font->height; }
	int limit() const { return std::max(0, int(kOrder.size()) * tileWidth() - width()); }

	void centerSelection() {
		_offset = std::clamp(_selected * tileWidth() + (tileWidth() - width()) / 2, 0, limit());
		update();
	}

	void scrollBy(int d) {
		const auto next = std::clamp(_offset + d, 0, limit());
		if (next != _offset) {
			_offset = next;
			update();
		}
	}

	void pick(int index) {
		if (index >= 0 && index < int(kOrder.size())) {
			if (_selected != index) {
				Config().setInt(u"wallpaper_filter"_q, kOrder[index]);
			} else {
				centerSelection();
			}
		}
	}

	void prepare(QImage image, qint64 key = 0) {
		const auto source = key ? key : image.cacheKey();
		if (image.isNull() || source == _sourceKey) {
			return;
		}
		_solid = QColor();
		_sourceKey = source;
		if (_sampling) {
			// While the old set is filtering, retain only the last replacement.
			_pendingSample = std::move(image);
		} else {
			renderSamples(std::move(image));
		}
	}

	void renderSamples(QImage image) {
		_sampling = true;
		const auto source = _sourceKey;
		const auto weak = QPointer<WallpaperStrip>(this);
		// One small static frame for the whole strip, independent of strength
		// and playback. Never run the filters in the paint handler.
		crl::async([=] {
			auto tiny = QImage(180, 145, QImage::Format_ARGB32_Premultiplied);
			if (!tiny.isNull()) {
				tiny.fill(Qt::transparent);
				auto p = QPainter(&tiny);
				p.setRenderHint(QPainter::SmoothPixmapTransform);
				auto crop = QRect(QPoint(), tiny.size().scaled(image.size(), Qt::KeepAspectRatio)
					.expandedTo(QSize(1, 1)));
				crop.moveCenter(image.rect().center());
				p.drawImage(tiny.rect(), image, crop);
			}
			auto samples = std::array<QImage, kOrder.size()>();
			for (const auto id : kOrder) {
				samples[id] = Extera::WallpaperFilter{ id, 100, 1 }.apply(tiny);
			}
			crl::on_main([=] {
				if (!weak) {
					return;
				}
				weak->_sampling = false;
				if (weak->_sourceKey != source) {
					weak->renderSamples(std::move(weak->_pendingSample));
				} else {
					weak->_pendingSample = QImage();
					weak->_samples = samples;
					weak->update();
				}
			});
		});
	}

	const QString _title;
	const QStringList _labels;
	std::array<QImage, kOrder.size()> _samples;
	QImage _pendingSample;
	bool _sampling = false;
	QColor _solid;
	qint64 _sourceKey = 0;
	int _selected = 0;
	int _offset = 0;
};

void BindThemeSample(
		not_null<Ui::FixedHeightWidget*> widget,
		SampleKind kind,
		const QString &key = {},
		ColorEditor *editor = nullptr,
		QPointer<WallpaperStrip> strip = {}) {
	const auto raw = widget.get();
	const auto draft = raw->lifetime().make_state<QColor>();
	if (editor) {
		editor->colorValue() | rpl::on_next([=](QColor c) {
			*draft = c;
			raw->update();
		}, raw->lifetime());
	}
	const auto monet = (kind == SampleKind::Monet);
	const auto chatHighlight = (kind == SampleKind::ChatHighlight);
	const auto snow = (kind == SampleKind::Wallpaper)
		? raw->lifetime().make_state<Ui::WallpaperSnow>(raw)
		: nullptr;
	const auto wallpaper = snow
		? raw->lifetime().make_state<Extera::ChatWallpaper>(raw, true)
		: nullptr;
	// Never resize the active chat's wallpaper cache for a small preview.
	const auto theme = (monet || chatHighlight) ? std::shared_ptr<Ui::ChatTheme>()
		: std::shared_ptr<Ui::ChatTheme>(Window::Theme::DefaultChatThemeOn(raw->lifetime()));
	if (theme) {
		theme->repaintBackgroundRequests() | rpl::on_next([=] {
			raw->update();
		}, raw->lifetime());
	}
	if (chatHighlight) {
		style::PaletteChanged() | rpl::on_next([=] {
			raw->update();
		}, raw->lifetime());
	}
	Config().changes() | rpl::on_next([=](const QString &changed) {
		if (changed.startsWith(u"monet_"_q) || changed.startsWith(u"bubble_"_q)
				|| (changed.startsWith(u"wallpaper_"_q) && !changed.endsWith(u"_dialogs_density"_q))
				|| changed.startsWith(u"chat_highlight_"_q)
				|| (chatHighlight && changed.startsWith(u"md3_"_q))) {
			raw->update();
		}
	}, raw->lifetime());
	raw->paintRequest() | rpl::on_next([=] {
		const auto frame = raw->rect();
		if (frame.isEmpty()) {
			return;
		}
		auto p = QPainter(raw);
		auto hq = PainterHighQualityEnabler(p);
		auto clip = QPainterPath();
		const auto radius = st::exteraCardRadius;
		clip.addRoundedRect(QRectF(frame), radius, radius);
		p.setClipPath(clip);
		if (chatHighlight) {
			PaintChatHighlightSample(p, frame, *draft);
			return;
		}
		const auto palette = monet ? CurrentMonet(*draft) : Monet{};
		const auto tone = [&](const char *name, const style::color &fallback) {
			return monet ? SampleColor(palette, QByteArray(name), fallback->c) : fallback->c;
		};
		p.fillRect(frame, tone("windowBg", st::windowBg));
		auto rain = Ui::RainSource();
		if (theme) {
			if (wallpaper) {
				wallpaper->configure(true);
			}
			Window::SectionWidget::PaintBackground(
				p, theme.get(), frame.size(), frame, !wallpaper, wallpaper,
				snow && Config().wallpaperEffect() == Extera::Seasonal::kRain ? &rain : nullptr);
		}
		if (snow) {
			if (strip && theme) {
				strip->sample(wallpaper->poster(), theme.get(), frame.size());
			}
			snow->paint(p, Config().weakDevice(),
				Config().wallpaperEffect(), Config().particles(), false, &rain);
			return;
		}
		const auto pad = style::ConvertScale(10);
		const auto line = st::normalFont->height + style::ConvertScale(12);
		p.setFont(st::normalFont);
		if (monet) {
			const auto header = QRect(0, 0, frame.width(), line);
			p.fillRect(header, tone("titleBgActive", st::titleBgActive));
			p.setPen(tone("titleFgActive", st::titleFgActive));
			p.drawText(header.adjusted(pad, 0, -pad, 0),
				Qt::AlignVCenter | Qt::AlignLeft, (palette.mode == 2) ? u"AMOLED"_q : u"Monet"_q);
			p.setPen(Qt::NoPen);
			p.setBrush(tone("windowBgActive", st::windowBgActive));
			const auto r = style::ConvertScale(6);
			p.drawEllipse(QPoint(frame.width() - pad - r, line / 2), r, r);
		}
		const auto bubble = [&](bool out, const QString &text) {
			const auto fg = out
				? tone("historyTextOutFg", st::historyTextOutFg)
				: tone("historyTextInFg", st::historyTextInFg);
			const auto original = out
				? tone("msgOutBg", st::msgOutBg)
				: tone("msgInBg", st::msgInBg);
			const auto &settings = Config().bubble(out);
			const auto editing = (key == (out ? u"bubble_out_color"_q : u"bubble_in_color"_q));
			const auto chosen = (editing && draft->isValid()) ? *draft : settings.color;
			const auto rgb = Extera::ThemeColors::Bubble(
				RgbOf(chosen.isValid() ? chosen : original), RgbOf(fg), settings.dim);
			const auto width = std::min(frame.width() - 2 * pad, st::normalFont->width(text) + 2 * pad);
			if (width <= 2 * pad) {
				return;
			}
			const auto rect = QRect(
				out ? frame.width() - pad - width : pad,
				(monet ? line : 0) + pad + (out ? line + style::ConvertScale(4) : 0),
				width,
				line);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(rgb.r, rgb.g, rgb.b, original.alpha() * settings.opacity / 100));
			p.drawRoundedRect(rect, pad, pad);
			p.setPen(fg);
			p.drawText(rect, Qt::AlignCenter, st::normalFont->elided(text, width - 2 * pad));
		};
		bubble(false, Extera::Text(u"Входящее"_q, u"Incoming"_q));
		bubble(true, Extera::Text(u"Исходящее"_q, u"Outgoing"_q));
	}, raw->lifetime());
}

void AddThemeSample(SectionBuilder &builder, SampleKind kind) {
	builder.add([=](const WidgetContext &ctx) {
		auto widget = object_ptr<Ui::FixedHeightWidget>(ctx.container, SampleHeight(kind));
		BindThemeSample(widget.data(), kind);
		return SectionBuilder::WidgetToAdd{
			.widget = std::move(widget),
			.margin = st::exteraPreviewPadding,
		};
	});
}

void AddColorEditor(SectionBuilder &builder, const QString &key, const QString &title) {
	const auto controller = builder.controller();
	const auto seed = (key == u"monet_seed"_q);
	const auto highlight = (key == u"chat_highlight_tint"_q);
	builder.addButton({
		.id = u"extera/"_q + key,
		.title = rpl::single(title),
		.st = &st::settingsButtonNoIcon,
		.label = Config().stringChanges(key) | rpl::map([](const QString &hex) {
			return QColor(hex).isValid()
				? hex.toUpper()
				: Extera::Text(u"По теме"_q, u"Automatic"_q);
		}),
		.onClick = [=] {
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				const auto out = (key == u"bubble_out_color"_q);
				const auto fallback = highlight
					? st::dialogsBgActive->c
					: (out ? st::msgOutBg : st::msgInBg)->c;
				const auto chosen = seed
					? MonetSeed()
					: highlight
					? Config().chatHighlight().tint
					: Config().bubble(out).color;
				const auto initial = chosen.isValid() ? chosen : fallback;
				const auto editor = box->addRow(object_ptr<ColorEditor>(
					box, ColorEditor::Mode::HSL, initial));
				const auto kind = seed
					? SampleKind::Monet
					: highlight ? SampleKind::ChatHighlight : SampleKind::Bubbles;
				const auto sample = box->addRow(object_ptr<Ui::FixedHeightWidget>(
					box, SampleHeight(kind)), st::exteraPreviewPadding);
				BindThemeSample(sample, kind, key, editor);
				const auto save = [=] {
					Config().setString(key, editor->color().name());
					box->closeBox();
				};
				box->setTitle(rpl::single(title));
				box->setWidth(editor->width());
				box->setFocusCallback([=] { editor->setInnerFocus(); });
				editor->submitRequests() | rpl::on_next(save, editor->lifetime());
				box->addButton(tr::lng_settings_save(), save);
				box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
				box->addLeftButton(rpl::single(seed
					? Extera::Text(u"Сбросить"_q, u"Reset"_q)
					: Extera::Text(u"По теме"_q, u"Automatic"_q)), [=] {
					Config().resetKey(key);
					box->closeBox();
				});
			}));
		},
	});
}

void AddThemeReset(SectionBuilder &builder, const QString &id,
		const QString &title, const QStringList &keys) {
	builder.addButton({
		.id = u"extera/"_q + id,
		.title = rpl::single(title),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=] {
			for (const auto &key : keys) {
				Config().resetKey(key);
			}
		},
	});
}

void BuildMonet(SectionBuilder &builder) {
	const auto controller = builder.controller();
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"extera/monet"_q,
		.title = rpl::single(u"Monet"_q),
		.keywords = { u"AMOLED"_q, u"цвет"_q, u"оттенок"_q, u"tint"_q },
		.icon = { &st::menuIconPalette },
	});
	builder.card([&] {
		AddTextChoice(builder, u"monet_mode"_q, Extera::Text(
			u"Оформление Monet"_q, u"Monet style"_q), {
			Extera::Text(u"Тёмное"_q, u"Dark"_q),
			Extera::Text(u"Светлое"_q, u"Light"_q),
			u"AMOLED"_q,
		});
		AddColorEditor(builder, u"monet_seed"_q,
			Extera::Text(u"Основной цвет"_q, u"Seed color"_q));
		AddThemeSample(builder, SampleKind::Monet);
		const auto percent = [](int v) { return QString::number(v) + u"%"_q; };
		AddSlider(builder, u"monet_brightness"_q, [] {
			return rpl::single(Extera::Text(u"Яркость Monet"_q, u"Monet brightness"_q));
		}, { 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100 }, {}, percent);
		AddSlider(builder, u"monet_intensity"_q, [] {
			return rpl::single(Extera::Text(u"Насыщенность оттенка"_q, u"Tint strength"_q));
		}, { 0, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100 }, {}, percent);
		builder.addButton({
			.id = u"extera/monet_apply"_q,
			.title = rpl::single(Extera::Text(u"Применить тему Monet"_q, u"Apply Monet theme"_q)),
			.icon = { &st::menuIconPalette },
			.onClick = [=] {
				if (!PreviewMonet()) {
					controller->showToast(Extera::Text(
						u"Не удалось создать тему"_q, u"Could not generate theme"_q));
				}
			},
		});
		AddThemeReset(builder, u"monet_reset"_q,
			Extera::Text(u"Сбросить настройки Monet"_q, u"Reset Monet settings"_q),
			{ u"monet_mode"_q, u"monet_seed"_q, u"monet_brightness"_q, u"monet_intensity"_q });
	});
}

void BuildChatHighlight(SectionBuilder &builder) {
	builder.addSkip();
	builder.addSubsectionTitle({
		.id = u"extera/chat_highlight"_q,
		.title = rpl::single(Extera::Text(
			u"Подсветка открытого чата"_q, u"Open chat highlight"_q)),
		.keywords = { u"выделение"_q, u"список чатов"_q, u"selected chat"_q, u"active row"_q },
		.icon = { &st::menuIconPalette },
	});
	builder.card([&] {
		AddThemeSample(builder, SampleKind::ChatHighlight);
		AddColorEditor(builder, u"chat_highlight_tint"_q,
			Extera::Text(u"Оттенок выделения"_q, u"Highlight tint"_q));
		AddSlider(builder, u"chat_highlight_brightness"_q, [] {
			return rpl::single(Extera::Text(u"Яркость выделения"_q, u"Highlight brightness"_q));
		}, { -100, -90, -80, -70, -60, -50, -40, -30, -20, -10, 0,
			  10, 20, 30, 40, 50, 60, 70, 80, 90, 100 }, {}, [](int v) {
			return !v
				? Extera::Text(u"По теме"_q, u"By theme"_q)
				: (v > 0 ? u"+"_q : u"−"_q) + QString::number(std::abs(v)) + u"%"_q;
		});
		AddSlider(builder, u"chat_highlight_strength"_q, [] {
			return rpl::single(Extera::Text(u"Сила оттенка"_q, u"Tint strength"_q));
		}, { 0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100 }, {}, [](int v) {
			return QString::number(v) + u"%"_q;
		});
		AddThemeReset(builder, u"chat_highlight_reset"_q,
			Extera::Text(u"Сбросить подсветку чата"_q, u"Reset chat highlight"_q),
			{ u"chat_highlight_tint"_q, u"chat_highlight_brightness"_q,
			  u"chat_highlight_strength"_q });
	});
	AddAbout(builder, rpl::single(Extera::Text(
		u"Только фон открытого чата в списке. Диапазон яркости зависит от темы, чтобы текст оставался читаемым."_q,
		u"Only the open chat's row is changed. Brightness stays within the theme's readable range."_q)));
}

void BuildThemeEditor(SectionBuilder &builder) {
	const auto controller = builder.controller();
	BuildMonet(builder);
	BuildChatHighlight(builder);
	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		u"Фон сообщений"_q, u"Message backgrounds"_q)));
	builder.card([&] {
		const auto percent = [](int value) { return QString::number(value) + u"%"_q; };
		AddToggle(builder, u"bubble_other_themes"_q, rpl::single(Extera::Text(
			u"Применять и без Monet"_q, u"Also apply without Monet"_q)));
		AddThemeSample(builder, SampleKind::Bubbles);
		AddColorEditor(builder, u"bubble_in_color"_q,
			Extera::Text(u"Цвет входящих"_q, u"Incoming color"_q));
		AddColorEditor(builder, u"bubble_out_color"_q,
			Extera::Text(u"Цвет исходящих"_q, u"Outgoing color"_q));
		const auto levels = std::vector<int>{
			20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100 };
		AddSlider(builder, u"bubble_in_opacity"_q, [] {
			return rpl::single(Extera::Text(u"Непрозрачность входящих"_q, u"Incoming opacity"_q));
		}, levels, {}, percent);
		AddSlider(builder, u"bubble_out_opacity"_q, [] {
			return rpl::single(Extera::Text(u"Непрозрачность исходящих"_q, u"Outgoing opacity"_q));
		}, levels, {}, percent);
		const auto dim = std::vector<int>{
			0, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100 };
		AddSlider(builder, u"bubble_in_dim"_q, [] {
			return rpl::single(Extera::Text(u"Затемнение входящих сообщений"_q, u"Darken incoming messages"_q));
		}, dim, {}, percent);
		AddSlider(builder, u"bubble_out_dim"_q, [] {
			return rpl::single(Extera::Text(u"Затемнение исходящих сообщений"_q, u"Darken outgoing messages"_q));
		}, dim, {}, percent);
		AddThemeReset(builder, u"bubble_reset"_q,
			Extera::Text(u"Сбросить фон сообщений"_q, u"Reset message backgrounds"_q),
			{ u"bubble_in_color"_q, u"bubble_out_color"_q, u"bubble_in_opacity"_q,
			  u"bubble_out_opacity"_q, u"bubble_in_dim"_q, u"bubble_out_dim"_q,
			  u"bubble_other_themes"_q });
	});
	AddAbout(builder, rpl::single(Extera::Text(
		u"Слишком близкий к тексту цвет автоматически корректируется. Прозрачность меняет только фон."_q,
		u"Very low-contrast colors are adjusted for readability. Opacity affects only the background."_q)));

	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(u"Обои"_q, u"Wallpaper"_q)));
	builder.card([&] {
		const auto title = Extera::Text(u"Стиль обоев"_q, u"Wallpaper style"_q);
		const auto names = QStringList{
			Extera::Text(u"Оригинал"_q, u"Original"_q), Extera::Text(u"Моно"_q, u"Mono"_q),
			Extera::Text(u"Закат"_q, u"Sunset"_q), Extera::Text(u"Лёд"_q, u"Ice"_q),
			Extera::Text(u"Плёнка"_q, u"Film"_q), Extera::Text(u"Сепия"_q, u"Sepia"_q),
			Extera::Text(u"Сирень"_q, u"Lilac"_q), Extera::Text(u"Полночь"_q, u"Midnight"_q),
			u"ASCII"_q, Extera::Text(u"Терминал"_q, u"Terminal"_q),
			Extera::Text(u"Пиксели"_q, u"Pixels"_q), Extera::Text(u"Растр"_q, u"Halftone"_q),
			Extera::Text(u"Дизеринг"_q, u"Dither"_q), Extera::Text(u"Кинескоп"_q, u"CRT"_q),
			Extera::Text(u"Неон"_q, u"Neon"_q), Extera::Text(u"Сдвиг RGB"_q, u"RGB shift"_q),
			Extera::Text(u"Тушь"_q, u"Ink"_q), Extera::Text(u"Постер"_q, u"Poster"_q),
		};
		builder.addControl({
			.factory = [=](not_null<Ui::VerticalLayout*> container) {
				auto result = object_ptr<Ui::VerticalLayout>(container);
				const auto raw = result.data();
				const auto preview = raw->add(object_ptr<Ui::FixedHeightWidget>(
					raw, SampleHeight(SampleKind::Wallpaper)));
				const auto strip = raw->add(object_ptr<WallpaperStrip>(raw, title, names));
				BindThemeSample(preview, SampleKind::Wallpaper, {}, nullptr, strip);
				return result;
			},
			.id = u"extera/wallpaper_filter"_q,
			.title = rpl::single(title),
			.margin = st::exteraPreviewPadding,
			.keywords = names,
		});
		AddHeartGramWallpaperPicker(builder);
		builder.addButton({
			.id = u"extera/wallpaper_video"_q,
			.title = rpl::single(Extera::Text(u"Живые обои"_q, u"Live wallpaper"_q)),
			.st = &st::settingsButtonNoIcon,
			.label = Config().stringChanges(u"wallpaper_video"_q) | rpl::map([](const QString &path) {
				return path.isEmpty()
					? Extera::Text(u"Выбрать видео"_q, u"Choose video"_q)
					: st::normalFont->elided(QFileInfo(path).fileName(), style::ConvertScale(140));
			}),
			.onClick = [=] { ShowLiveWallpaperPicker(controller); },
		});
		const auto percent = [](int v) { return QString::number(v) + u"%"_q; };
		AddSlider(builder, u"wallpaper_intensity"_q, [] {
			return rpl::single(Extera::Text(u"Интенсивность стиля"_q, u"Style strength"_q));
		}, { 0, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100 }, {}, percent);
		AddSlider(builder, u"wallpaper_dim"_q, [] {
			return rpl::single(Extera::Text(u"Затемнение обоев"_q, u"Wallpaper dimming"_q));
		}, { 0, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100 }, {}, percent);
		AddSlider(builder, u"wallpaper_tint"_q, [] {
			return rpl::single(Extera::Text(u"Оттенок темы на обоях"_q, u"Theme tint on wallpaper"_q));
		}, { 0, 5, 10, 15, 20, 25, 30, 35, 40 }, {}, percent);
		AddToggle(builder, u"wallpaper_blur"_q, rpl::single(Extera::Text(
			u"Размыть фоновое фото"_q, u"Blur default background photo"_q)));
		AddFallingEffects(builder, false);
		auto reset = QStringList{
			u"wallpaper_filter"_q, u"wallpaper_intensity"_q,
			u"wallpaper_dim"_q, u"wallpaper_tint"_q,
			u"wallpaper_blur"_q, u"wallpaper_effect"_q,
			u"wallpaper_over_messages"_q, u"wallpaper_in_dialogs"_q,
		};
		for (const auto kind : Extera::Seasonal::kKinds) {
			Extera::Seasonal::Visit(false, kind, {}, [&](const QString &key, int) {
				reset.push_back(key);
			});
		}
		AddThemeReset(builder, u"wallpaper_reset"_q,
			Extera::Text(u"Сбросить эффекты обоев"_q, u"Reset wallpaper effects"_q), reset);
	});
	AddAbout(builder, rpl::single(Extera::Text(
		u"Видео без звука повторяется в чатах со стандартным фоном. Не перемещайте исходный файл. Размытие применяется к фоновому фото."_q,
		u"Muted video loops in chats using the default background. Keep the original file in place. Blur applies to the background photo."_q)));
}

void BuildChatList(SectionBuilder &builder) {
	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_chat_list());
	builder.card([&] {
		AddToggle(
			builder,
			u"hide_status"_q,
			tr::lng_extera_hide_status());
		AddToggle(
			builder,
			u"hide_stories"_q,
			tr::lng_extera_hide_stories());
		AddToggle(
			builder,
			u"sender_mini_avatars"_q,
			tr::lng_extera_mini_avatars());
	});
	AddAbout(builder, tr::lng_extera_chat_list_about());

	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		u"Плитки списка чатов"_q, u"Chat list tiles"_q)));
	builder.card([&] {
		AddToggle(builder, u"md3_tile_background"_q, rpl::single(Extera::Text(
			u"Подложка плиток"_q, u"Tile background"_q)));
		const auto pixels = [](int value) { return QString::number(value); };
		const auto radii = std::vector<int>{ 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28 };
		AddSlider(builder, u"md3_tile_radius"_q, [] {
			return rpl::single(Extera::Text(u"Внешние углы"_q, u"Outer corners"_q));
		}, radii, {}, pixels);
		AddSlider(builder, u"md3_tile_inner"_q, [] {
			return rpl::single(Extera::Text(u"Внутренние углы"_q, u"Inner corners"_q));
		}, radii, {}, pixels);
		AddSlider(builder, u"md3_tile_gap"_q, [] {
			return rpl::single(Extera::Text(u"Зазор между плитками"_q, u"Tile spacing"_q));
		}, { 0, 1, 2, 3, 4, 5 }, {}, [](int value) {
			return QString::number(2 * value);
		});
	});
	builder.addSkip();
	BuildAyuFolders(builder);
	builder.card([&] {
		AddChoice(
			builder,
			u"folder_title_style"_q,
			tr::lng_extera_folder_title,
			{
				&tr::lng_extera_folder_title_both,
				&tr::lng_extera_folder_title_text,
				&tr::lng_extera_folder_title_icons,
			});
		AddChoice(
			builder,
			u"folder_counter"_q,
			tr::lng_extera_folder_counter,
			{
				&tr::lng_extera_counter_all,
				&tr::lng_extera_counter_unmuted,
			});
		AddToggle(
			builder,
			u"hide_all_chats"_q,
			tr::lng_extera_hide_all_chats());
	});
}

void BuildAppearance(SectionBuilder &builder) {
	const auto controller = builder.controller();
	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		u"Эффекты"_q, u"Effects"_q)));
	builder.card([&] {
		AddToggle(builder, u"weak_device_mode"_q, rpl::single(Extera::Text(
			u"Режим для слабых ПК"_q, u"Low power mode"_q)), {},
			rpl::single(Extera::Text(
				u"Приостанавливает анимации сообщений и набора, свечение и движение фона плеера."_q,
				u"Pauses message and typing animations, media glow and player background motion."_q)), true);
		AddToggle(builder, u"media_glow"_q, rpl::single(Extera::Text(
			u"Свечение фото и видео"_q, u"Photo and video glow"_q)));
		AddSlider(builder, u"glow_size"_q, [] {
			return rpl::single(Extera::Text(u"Размер свечения"_q, u"Glow size"_q));
		}, { 0, 1, 2, 3, 4, 5, 6, 7 }, {}, [](int value) {
			return QString::number(4 * (value + 1)) + u"%"_q;
		});
		AddSlider(builder, u"glow_opacity"_q, [] {
			return rpl::single(Extera::Text(u"Яркость"_q, u"Brightness"_q));
		}, { 10, 20, 30, 40, 50, 55, 60, 70, 80, 90, 100 }, {}, [](int value) {
			return QString::number(value) + u"%"_q;
		});
		AddSlider(builder, u"glow_softness"_q, [] {
			return rpl::single(Extera::Text(u"Мягкость краёв"_q, u"Edge softness"_q));
		}, { 4, 6, 8, 10, 12, 14, 16, 20, 24, 28 }, {}, [](int value) {
			return QString::number(value);
		});
		AddSlider(builder, u"glow_roundness"_q, [] {
			return rpl::single(Extera::Text(u"Скругление свечения"_q, u"Glow roundness"_q));
		}, { 6, 10, 14, 18, 22, 26, 30, 36, 42, 48 }, {}, [](int value) {
			return QString::number(value);
		});
	});

	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(u"Шрифты"_q, u"Fonts"_q)));
	builder.card([&] {
		const auto settings = &Core::App().settings();
		AddCoreToggle(
			builder,
			u"system_fonts"_q,
			tr::lng_extera_system_fonts(),
			[=] {
				return settings->customFontFamily() == style::SystemFontTag();
			},
			[=](bool v) {
				settings->setCustomFontFamily(v
					? style::SystemFontTag()
					: QString());
				ShowRestartPrompt(controller);
			});
		AddToggle(
			builder,
			u"custom_chat_themes"_q,
			tr::lng_extera_custom_themes());
	});
	builder.card([&] {
		builder.addButton({
			.id = u"extera/player_font"_q,
			.title = rpl::single(Extera::Text(
				QString::fromUtf8("Шрифт плеера"),
				QString::fromUtf8("Player font"))),
			.st = &st::settingsButtonNoIcon,
			.label = Config().stringChanges(
				u"player_font"_q
			) | rpl::map([](const QString &family) {
				return family.isEmpty()
					? Extera::Text(
						QString::fromUtf8("Как в приложении"),
						QString::fromUtf8("Same as the app"))
					: family;
			}),
			.onClick = [=] {
				AyuUi::FontSelectorBox::Show(
					controller,
					[](QString family) {
						Config().setString(u"player_font"_q, family);
					},
					false);
			},
		});
	});
	AddAbout(builder, rpl::single(Extera::Text(
		QString::fromUtf8("Нажмите на мини-плеер, чтобы открыть плеер на весь экран. Настройки плеера в его меню ⋮."),
		QString::fromUtf8("Click the mini player to open the full screen player. Its settings are in its ⋮ menu."))));
}

// Chats

void AddCurrencyChoice(
		SectionBuilder &builder,
		const QString &key,
		const QString &title,
		const QString &automatic,
		bool rubles) {
	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extera/"_q + key,
		.title = rpl::single(title),
		.st = &st::settingsButtonNoIcon,
		.label = Config().stringChanges(key) | rpl::map([=](const QString &code) {
			return code.isEmpty() ? automatic : code;
		}),
		.onClick = [=] {
			auto codes = Extera::Inline::Currencies();
			if (rubles) {
				codes.removeAll(u"RUB"_q);
			}
			codes.prepend(QString());
			auto labels = std::vector<QString>(codes.begin(), codes.end());
			labels.front() = automatic;
			const auto selected = std::max(0, int(codes.indexOf(Extera::String(key))));
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				SingleChoiceBox(box, {
					.title = rpl::single(title),
					.options = labels,
					.initialSelection = selected,
					.callback = [=](int index) {
						if (index >= 0 && index < codes.size()) {
							Config().setString(key, codes[index]);
						}
					},
				});
			}));
		},
	});
}

void BuildInlineValues(SectionBuilder &builder) {
	const auto text = [](const char *ru, const char *en) {
		return Extera::Text(QString::fromUtf8(ru), QString::fromUtf8(en));
	};
	const auto automatic = text("Автоматически", "Automatic");
	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(text(
		"Подсветка и пересчёт", "Highlights and conversions")));
	builder.card([&] {
		AddToggle(builder, u"inline_highlights"_q,
			rpl::single(text("Подсветка в сообщениях", "Highlights in messages")),
			{ u"USD"_q, u"BTC"_q, u"TON"_q, u"UTC"_q, text("валюта", "currency") },
			rpl::single(text(
				"Нажмите на цену, единицу другой системы мер или время с часовым поясом.",
				"Click a price, a foreign unit or a time with a time zone to convert it.")),
			true);
		AddToggle(builder, u"inlineMathResult"_q,
			rpl::single(text("Пересчёт при наборе", "Convert as you type")),
			{},
			rpl::single(text(
				"Введите «25 USD в EUR =» или «10 миль =» и нажмите пробел, чтобы вставить результат.",
				"Type “25 USD in EUR =” or “10 miles =” and press Space to insert the result.")),
			true);
		AddToggle(builder, u"inline_math"_q,
			tr::lng_extera_inline_math(), {}, tr::lng_extera_inline_math_about(), true);
	});
	builder.addAbout(rpl::single(text(
		"Курсы загружаются с Coinbase при нажатии на сумму или вводе «=». Текст и суммы остаются на устройстве. Курс звёзд задаёт Telegram.",
		"Rates are fetched from Coinbase when you click an amount or type “=”. Text and amounts stay on this device. Telegram supplies the Stars rate.")));
	builder.card([&] {
		AddToggle(builder, u"inlineCurrencyRates"_q,
			rpl::single(text("Курсы валют", "Exchange rates")));
		const auto local = Extera::Inline::LocalCurrency(
			builder.session()->appConfig().phoneCountryIso2());
		AddCurrencyChoice(builder, u"inlineTargetCurrency"_q,
			text("Основная валюта", "Display currency"),
			text("Авто (%1)", "Auto (%1)").arg(local), false);
		AddCurrencyChoice(builder, u"inlineRubTarget"_q,
			text("Если основная валюта ₽", "When ₽ is primary"),
			text("Не пересчитывать", "Off"), true);
		AddToggle(builder, u"inlineUnitConversion"_q,
			rpl::single(text("Единицы измерения", "Unit conversion")));
		AddTextChoice(builder, u"inlineMeasureSystem"_q,
			text("Система мер", "Measurement system"), {
				automatic,
				text("Метрическая", "Metric"),
				text("Британская", "Imperial"),
			});
		AddToggle(builder, u"inlineTimeZones"_q,
			rpl::single(text("Часовые пояса", "Time zones")));
		AddTextChoice(builder, u"inlineNumberFormat"_q,
			text("Десятичный знак", "Decimal separator"), {
				automatic,
				text("Запятая", "Comma"),
				text("Точка", "Period"),
			});
		AddToggle(builder, u"inlineDigitGrouping"_q,
			rpl::single(text("Разделять тысячи пробелом", "Group thousands with spaces")));
	});
}

void BuildChatMedia(SectionBuilder &builder) {
	builder.addSkip();
	BuildAyuStickers(builder);
	builder.card([&] {
		auto sizes = std::vector<int>();
		for (auto i = 4; i <= 20; ++i) {
			sizes.push_back(i);
		}
		AddSlider(
			builder,
			u"sticker_size"_q,
			tr::lng_extera_sticker_size,
			std::move(sizes),
			{ &tr::lng_extera_sticker_small, &tr::lng_extera_sticker_large },
			[](int value) { return QString::number(value); });
		AddPreview(
			builder,
			u"sticker_size"_q,
			st::exteraPreviewStickerHeight,
			PaintStickerPreview,
			StickerPreviewHeight);
		AddChoice(
			builder,
			u"sticker_time"_q,
			tr::lng_extera_sticker_time,
			{
				&tr::lng_extera_sticker_time_default,
				&tr::lng_extera_sticker_time_side,
				&tr::lng_extera_sticker_time_hidden,
			});
	});
	builder.addDivider();
	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_photos());
	builder.card([&] {
		AddToggle(builder, u"always_send_hd"_q, tr::lng_extera_send_hd());
	});
	builder.addDivider();

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_videos());
	builder.card([&] {
		AddValueChoice(
			builder,
			u"video_seek_step"_q,
			tr::lng_extera_seek_step,
			{ 5, 10, 15, 30 },
			[](int value) {
				return tr::lng_extera_seconds(tr::now, lt_count, value);
			});
		AddToggle(
			builder,
			u"prefer_original_quality"_q,
			tr::lng_extera_original_quality());
		AddSwitchGroup(
			builder,
			u"auto_pause"_q,
			tr::lng_extera_auto_pause,
			{
				{ u"pause_on_minimize_video"_q, &tr::lng_extera_pause_video },
				{ u"pause_on_minimize_voice"_q, &tr::lng_extera_pause_voice },
				{ u"pause_on_minimize_round"_q, &tr::lng_extera_pause_round },
			});
	});
	AddAbout(builder, tr::lng_extera_auto_pause_about());
	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		QString::fromUtf8("Громкость"),
		QString::fromUtf8("Volume"))));
	builder.card([&] {
		AddToggle(
			builder,
			u"separate_volumes"_q,
			rpl::single(Extera::Text(
				QString::fromUtf8("Отдельная громкость для голосовых и кружков"),
				QString::fromUtf8("Separate volume for voice messages and round videos"))));
	});
}

void BuildChatMenu(SectionBuilder &builder) {
	const auto actions = std::vector<const Phrase*>{
		&tr::lng_extera_action_reply,
		&tr::lng_extera_action_reaction,
		&tr::lng_extera_action_edit,
		&tr::lng_extera_action_copy,
		&tr::lng_extera_action_forward,
		&tr::lng_extera_action_none,
	};

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_gestures());
	builder.card([&] {
		AddChoice(
			builder,
			u"double_click_incoming"_q,
			tr::lng_extera_double_click_incoming,
			actions);
		AddChoice(
			builder,
			u"double_click_outgoing"_q,
			tr::lng_extera_double_click_outgoing,
			actions);
	});
	AddAbout(builder, tr::lng_extera_double_tap_about());
	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_message_menu());
	builder.card([&] {
		const auto controller = builder.controller();
		builder.addButton({
			.id = u"extera/message_menu"_q,
			.title = tr::lng_extera_message_actions(),
			.st = &st::settingsButtonNoIcon,
			.onClick = [=] { ShowMessageActionsBox(controller); },
			.keywords = { u"menu"_q },
		});
		AddToggle(
			builder,
			u"menu_quick_row"_q,
			tr::lng_extera_quick_actions(),
			{ u"menu"_q },
			tr::lng_extera_quick_actions_about_toggle(),
			true);
		builder.addButton({
			.id = u"extera/menu_quick_items"_q,
			.title = tr::lng_extera_quick_actions_buttons(),
			.st = &st::settingsButtonNoIcon,
			.onClick = [=] { ShowQuickActionsBox(controller); },
			.keywords = { u"menu"_q },
		});
	});
	builder.addSkip();
	BuildAyuContextMenu(builder);
}

void BuildChatInput(SectionBuilder &builder) {
	BuildInlineValues(builder);
	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		u"Набор текста"_q, u"Typing"_q)));
	builder.card([&] {
		AddToggle(
			builder,
			u"comma_after_mention"_q,
			tr::lng_extera_comma_mention());
		AddToggle(
			builder,
			u"hide_send_as"_q,
			tr::lng_extera_hide_send_as());
	});
	AddAbout(builder, tr::lng_extera_hide_send_as_about());
	builder.addSkip();
	BuildAyuInput(builder);
}

void BuildChatMotion(SectionBuilder &builder) {
	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		u"Набор текста"_q, u"Typing"_q)));
	builder.card([&] {
		AddToggle(
			builder,
			u"typing_animation"_q,
			rpl::single(Extera::Text(
				u"Анимация ввода текста"_q,
				u"Typing animation"_q)));
		AddSlider(builder, u"ta_duration"_q, [] {
			return rpl::single(Extera::Text(u"Длительность появления букв"_q, u"Letter duration"_q));
		}, { 160, 260, 380, 520 }, {}, [](int value) {
			return QString::number(value) + Extera::Text(u" мс"_q, u" ms"_q);
		});
		AddSlider(builder, u"ta_character"_q, [] {
			return rpl::single(Extera::Text(u"Появление букв"_q, u"Letter animation"_q));
		}, { 0, 1, 2, 3 }, {}, [](int value) {
			switch (value) {
			case 1: return Extera::Text(u"Снизу"_q, u"From below"_q);
			case 2: return Extera::Text(u"Сверху"_q, u"From above"_q);
			case 3: return Extera::Text(u"С перелётом"_q, u"Overshoot"_q);
			default: return Extera::Text(u"Плавно"_q, u"Fade"_q);
			}
		});
	});
	BuildAnimatedMessages(builder);
}

void AddChatGroups(SectionBuilder &builder);

void BuildChats(SectionBuilder &builder) {
	AddChatGroups(builder);
	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_chats_section());
	builder.card([&] {
		AddChoice(
			builder,
			u"bottom_button"_q,
			tr::lng_extera_bottom_button,
			{
				&tr::lng_extera_bottom_mute,
				&tr::lng_extera_bottom_discuss,
				&tr::lng_extera_bottom_hidden,
			});
		AddSwitchGroup(
			builder,
			u"wide_posts_group"_q,
			tr::lng_extera_wide_posts,
			{
				{ u"feed_wide_posts"_q, &tr::lng_extera_wide_feed },
				{ u"wide_posts"_q, &tr::lng_extera_wide_channels },
			});
		AddToggle(
			builder,
			u"disable_telegram_ai"_q,
			tr::lng_extera_disable_ai());
		AddToggle(
			builder,
			u"disable_greeting_sticker"_q,
			tr::lng_extera_disable_greeting());
	});
	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_messages());
	builder.card([&] {
		AddToggle(
			builder,
			u"remove_message_tail"_q,
			tr::lng_extera_remove_tail());
		AddToggle(
			builder,
			u"edited_icon"_q,
			tr::lng_extera_edited_icon());
		AddToggle(
			builder,
			u"online_indicator"_q,
			tr::lng_extera_online_indicator());
		AddToggle(
			builder,
			u"forward_count"_q,
			tr::lng_extera_forward_count());
		AddToggle(
			builder,
			u"hide_share_button"_q,
			tr::lng_extera_hide_share());
		AddToggle(
			builder,
			u"reply_full_quote"_q,
			rpl::single(Extera::Text(u"Цитировать весь текст"_q, u"Quote the full text"_q)),
			{ u"quote"_q, u"reply"_q, u"ответ"_q, u"цитата"_q },
			rpl::single(Extera::Text(
				u"При ответе на короткое сообщение цитировать его целиком. Если выделен фрагмент, цитировать только его."_q,
				u"Quote the full text when replying to short messages. Selecting a passage quotes just that part."_q)));
		AddToggle(
			builder,
			u"poll_results_before_voting"_q,
			tr::lng_extera_poll_results(),
			{ u"poll"_q },
			rpl::single(Extera::Text(
				u"Проценты и число голосов по вариантам, если Telegram их показывает. В открытых опросах доступна кнопка списка участников. Ваш голос не отправляется."_q,
				u"Show percentages and counts per option when available. Public polls also have a voter list button. No vote is sent."_q)),
			true);
	});
}


// Plugins

void BuildPlugins(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.card([&] {
		const auto engine = builder.addButton({
			.id = u"extera/plugins_enabled"_q,
			.title = tr::lng_extera_plugins_engine(),
			.st = &st::settingsButtonNoIcon,
			.toggled = rpl::single(Extera::Bool(u"plugins_enabled"_q)),
			.keywords = { u"plugins"_q },
		});
		if (engine) {
			engine->toggledValue(
			) | rpl::filter([](bool value) {
				return value != Extera::Bool(u"plugins_enabled"_q);
			}) | rpl::on_next([=](bool value) {
				Config().setBool(u"plugins_enabled"_q, value);
				ShowRestartPrompt(controller);
			}, engine->lifetime());
		}
		builder.addSectionButton({
			.title = tr::lng_extera_plugins_engine_title(),
			.targetSection = ExteraPluginsEngineId(),
			.icon = { &st::menuIconSettings },
		});
		builder.addButton({
			.id = u"extera/plugins_install"_q,
			.title = tr::lng_extera_plugins_install_file(),
			.icon = { &st::menuIconDownload },
			.onClick = [=] {
				if (Extera::Plugins::Started()) {
					Extera::Plugins::ChooseAndInstall(controller);
				} else {
					controller->showToast(
						tr::lng_extera_plugins_not_running(tr::now));
				}
			},
		});
	});
	if (!Extera::Plugins::Available()) {
		AddAbout(builder, tr::lng_extera_plugins_runtime_missing());
	} else if (!Extera::Plugins::RuntimeError().isEmpty()) {
		AddAbout(builder, rpl::single(Extera::Plugins::RuntimeError()));
	} else {
		builder.addDivider();
	}

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_plugins());
	builder.add([=](const WidgetContext &ctx) {
		auto list = object_ptr<Ui::VerticalLayout>(ctx.container);
		Extera::Plugins::FillPluginsList(list.data(), controller);
		return SectionBuilder::WidgetToAdd{ .widget = std::move(list) };
	});
}

void BuildPluginsEngine(SectionBuilder &builder) {
	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_plugins_settings());
	builder.card([&] {
		AddToggle(
			builder,
			u"plugins_compact_view"_q,
			tr::lng_extera_plugins_compact());
		AddToggle(
			builder,
			u"plugins_safe_mode"_q,
			tr::lng_extera_plugins_safe());
	});
	AddAbout(builder, tr::lng_extera_plugins_safe_about());

	builder.addSkip();
	builder.card([&] {
		AddToggle(builder, u"plugins_message_events"_q, rpl::single(Extera::Text(
			u"События сообщений для плагинов"_q,
			u"Message events for plugins"_q)));
	});
	AddAbout(builder, rpl::single(Extera::Text(
		u"Разрешает подписанным на события плагинам читать новые входящие сообщения, их правки и номера удалённых сообщений активного аккаунта. Включайте только для доверенных плагинов."_q,
		u"Subscribed plugins can read new incoming messages, edits and deleted message IDs in the active account. Only enable this for trusted plugins."_q)));

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_plugins_runtime());
	builder.card([&] {
		builder.addButton({
			.id = u"extera/plugins_runtime"_q,
			.title = tr::lng_extera_plugins_runtime_python(),
			.st = &st::settingsButtonNoIcon,
			.label = rpl::single(Extera::Plugins::Started()
				? tr::lng_extera_plugins_runtime_running(tr::now)
				: tr::lng_extera_plugins_runtime_stopped(tr::now)),
		});
	});
	AddAbout(builder, tr::lng_extera_plugins_runtime_about());

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_links());
	builder.card([&] {
		AddLink(
			builder,
			u"plugins_docs"_q,
			tr::lng_extera_plugins_docs(),
			QString(),
			u"https://plugins.exteragram.app/docs"_q,
			{ &st::menuIconFaq });
		AddLink(
			builder,
			u"plugins_trusted"_q,
			tr::lng_extera_plugins_trusted(),
			QString(),
			u"https://t.me/exteraPlugins"_q,
			{ &st::menuIconStar });
	});
	AddAbout(builder, tr::lng_extera_plugins_powered());
}

// AI Chat

void BuildAiChat(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.add([=](const WidgetContext &ctx) {
		auto header = object_ptr<Ui::VerticalLayout>(ctx.container);
		const auto raw = header.data();
		raw->add(
			object_ptr<Ui::FlatLabel>(
				raw,
				tr::lng_extera_ai_chat(),
				st::exteraInstallName),
			st::exteraAiHeaderTitlePadding,
			style::al_top);
		raw->add(
			object_ptr<Ui::FlatLabel>(
				raw,
				tr::lng_extera_ai_header_about(),
				st::exteraAppIconAuthor),
			st::exteraAiHeaderAboutPadding,
			style::al_top);
		return SectionBuilder::WidgetToAdd{ .widget = std::move(header) };
	});
	builder.addDivider();

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_ai_general());
	builder.card([&] {
		builder.addButton({
			.id = u"extera/ai_open"_q,
			.title = tr::lng_extera_ai_open(),
			.icon = { &st::menuIconBotCommands },
			.onClick = [=] {
				if (controller) {
					Extera::ShowAiChat(controller);
				}
			},
			.keywords = { u"ai"_q, u"gemini"_q },
		});
		builder.addButton({
			.id = u"extera/ai_service"_q,
			.title = tr::lng_extera_ai_service(),
			.icon = { &st::exteraIconWebsite },
			.label = rpl::single(u"Google Gemini"_q),
		});
		builder.addButton({
			.id = u"extera/ai_key"_q,
			.title = tr::lng_extera_ai_key(),
			.icon = { &st::menuIconLock },
			.label = Config().stringChanges(
				u"ai_chat_key"_q
			) | rpl::map([](const QString &key) {
				return key.trimmed().isEmpty()
					? tr::lng_extera_ai_key_missing(tr::now)
					: tr::lng_extera_ai_key_set(tr::now);
			}),
			.onClick = [=] {
				if (controller) {
					Extera::ShowKeyBox(controller);
				}
			},
		});
		AddChoice(
			builder,
			u"ai_chat_model"_q,
			tr::lng_extera_ai_model,
			{
				&tr::lng_extera_ai_model_flash,
				&tr::lng_extera_ai_model_pro,
				&tr::lng_extera_ai_model_lite,
			});
		AddChoice(
			builder,
			u"ai_chat_role"_q,
			tr::lng_extera_ai_role,
			{
				&tr::lng_extera_ai_role_assistant,
				&tr::lng_extera_ai_role_translator,
				&tr::lng_extera_ai_role_editor,
				&tr::lng_extera_ai_role_summary,
			});
		AddChoice(
			builder,
			u"ai_chat_history"_q,
			tr::lng_extera_ai_history,
			{
				&tr::lng_extera_ai_history_none,
				&tr::lng_extera_ai_history_10,
				&tr::lng_extera_ai_history_30,
				&tr::lng_extera_ai_history_all,
			});
	});
	AddAbout(builder, tr::lng_extera_ai_history_about());

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_ai_generation());
	builder.card([&] {
		AddToggle(
			builder,
			u"ai_chat_streaming"_q,
			tr::lng_extera_ai_streaming(),
			{},
			tr::lng_extera_ai_streaming_about());
	});
	builder.addDivider();

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_ai_temperature());
	builder.card([&] {
		auto values = std::vector<int>();
		for (auto i = 0; i <= 20; ++i) {
			values.push_back(i);
		}
		AddSlider(
			builder,
			u"ai_chat_temperature"_q,
			tr::lng_extera_ai_temperature,
			std::move(values),
			{ &tr::lng_extera_ai_temperature_min, &tr::lng_extera_ai_temperature_max },
			[](int value) {
				return QString::number(value / 10.0, 'f', 1);
			},
			false);
	});
	AddAbout(builder, tr::lng_extera_ai_temperature_about());
	AddAbout(builder, tr::lng_extera_ai_about());
}

// Navigation

void BuildNavigation(SectionBuilder &builder) {
	const auto bots = builder.addButton({
		.id = u"ayu/showBotsInDrawer"_q,
		.title = tr::lng_filters_type_bots(),
		.icon = { &st::menuIconBot },
		.toggled = rpl::single(AyuSettings::getInstance().showBotsInDrawer()),
	});
	if (bots) {
		bots->toggledChanges() | rpl::on_next([](bool shown) {
			AyuSettings::getInstance().setShowBotsInDrawer(shown);
		}, bots->lifetime());
	}
	builder.card([&] {
		AddToggle(builder, u"hide_news_badge"_q, rpl::single(Extera::Text(
			u"Скрыть метку «Новое» у новостей"_q,
			u"Hide the New badge on News"_q)));
	});
	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		u"Шапка бокового меню"_q, u"Side menu header"_q)));
	builder.card([&] { AddFallingEffects(builder, true); });
	builder.addSkip();
	builder.add([=](const WidgetContext &ctx) {
		auto list = object_ptr<Ui::VerticalLayout>(ctx.container);
		Extera::Navigation::FillSettings(list.data());
		return SectionBuilder::WidgetToAdd{ .widget = std::move(list) };
	});
}

// Other

void BuildOther(SectionBuilder &builder) {
	const auto controller = builder.controller();

	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		u"О сборке HeartGram"_q,
		u"About HeartGram"_q)));
	builder.card([&] {
		AddLink(
			builder,
			u"project_repository"_q,
			rpl::single(Extera::Text(u"Репозиторий"_q, u"Repository"_q)),
			u"GitHub"_q,
			u"https://github.com/whyheartone/HeartGramDesktop"_q,
			{ &st::menuIconGithub });
		AddLink(
			builder,
			u"build_author"_q,
			rpl::single(Extera::Text(u"Разработчик"_q, u"Developer"_q)),
			u"@whyheartone"_q,
			u"https://t.me/whyheartone"_q,
			{ &st::exteraIconDeveloper });
		builder.addButton({
			.id = u"extera/show_welcome"_q,
			.title = rpl::single(Extera::Text(
				u"О программе"_q,
				u"About"_q)),
			.icon = { &st::menuIconInfo },
			.onClick = [=] { Extera::ShowWelcomeBox(controller); },
		});
	});
	builder.addDivider();

	builder.addSkip();
	builder.addSubsectionTitle(rpl::single(Extera::Text(
		u"Обход блокировок"_q,
		u"Bypass blocks"_q)));
	builder.card([&] {
		AddToggle(
			builder,
			u"wsproxy_enabled"_q,
			rpl::single(Extera::Text(
				u"Встроенный WebSocket-прокси"_q,
				u"Built-in WebSocket proxy"_q)));
		AddToggle(
			builder,
			u"wsproxy_fronting"_q,
			rpl::single(Extera::Text(
				u"Маскировка соединения"_q,
				u"Connection fronting"_q)));
		AddToggle(
			builder,
			u"wsproxy_tcp"_q,
			rpl::single(Extera::Text(
				u"Запасной путь по TCP"_q,
				u"TCP fallback"_q)));
		builder.addButton({
			.id = u"extera/wsproxy_status"_q,
			.title = rpl::single(Extera::Text(
				u"Статус прокси"_q,
				u"Proxy status"_q)),
			.icon = { &st::menuIconInfo },
			.onClick = [=] {
				controller->showToast(Extera::WsProxy::StatusText());
			},
		});
	});
	builder.addDivider();

	builder.addSkip();
	builder.addSubsectionTitle(tr::lng_extera_backup());
	builder.card([&] {
		builder.addButton({
			.id = u"extera/export"_q,
			.title = tr::lng_extera_export(),
			.icon = { &st::exteraIconExport },
			.onClick = [=] {
				FileDialog::GetWritePath(
					Core::App().getFileDialogParent(),
					tr::lng_extera_export(tr::now),
					u"JSON (*.json)"_q,
					u"heartgram-settings.json"_q,
					[weak = base::make_weak(controller)](QString &&path) {
						const auto window = weak.get();
						if (!window || path.isEmpty()) {
							return;
						}
						const auto saved = Extera::SettingsBackup::Write(
							path,
							Config().exportJson());
						window->showToast(saved
							? tr::lng_extera_exported(tr::now)
							: Extera::Text(
								u"Не удалось сохранить настройки. Проверьте путь и свободное место."_q,
								u"Could not save settings. Check the destination and free space."_q));
					});
			},
		});
		builder.addButton({
			.id = u"extera/import"_q,
			.title = tr::lng_extera_import(),
			.icon = { &st::exteraIconImport },
			.onClick = [=] {
				FileDialog::GetOpenPath(
					Core::App().getFileDialogParent(),
					tr::lng_extera_import(tr::now),
					u"JSON (*.json)"_q,
					[weak = base::make_weak(controller)](FileDialog::OpenResult &&result) {
						const auto window = weak.get();
						if (!window || (result.paths.isEmpty() && result.remoteContent.isEmpty())) {
							return;
						}
						auto data = result.remoteContent;
						if (data.isEmpty() && !result.paths.isEmpty()) {
							auto file = QFile(result.paths.front());
							if (file.open(QIODevice::ReadOnly)) {
								data = file.readAll();
							}
						}
						window->showToast(Config().importJson(data)
							? tr::lng_extera_imported(tr::now)
							: tr::lng_extera_import_failed(tr::now));
					});
			},
		});
		builder.addButton({
			.id = u"extera/reset"_q,
			.title = tr::lng_extera_reset(),
			.icon = { &st::exteraIconReset },
			.onClick = [=] {
				controller->show(Ui::MakeConfirmBox({
					.text = tr::lng_extera_reset_sure(),
					.confirmed = [=](Fn<void()> close) {
						Config().reset();
						close();
					},
					.confirmText = tr::lng_extera_reset(),
					.confirmStyle = &st::attentionBoxButton,
				}));
			},
		});
	});
	builder.addAbout(rpl::single(Extera::Text(
		u"Ключ ИИ, секрет прокси и списки чатов для ленты и режима стримера остаются на устройстве."_q,
		u"The AI key, proxy secret and chat lists for the feed and streamer mode stay on this device."_q)));
}

template <int Index>
class ExteraSection : public Section<ExteraSection<Index>> {
public:
	ExteraSection(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

};

using ExteraPlugins = ExteraSection<4>;
using ExteraPluginsEngine = ExteraSection<6>;
using ExteraNavigation = ExteraSection<7>;
using ExteraAiChat = ExteraSection<8>;
using HeartGramThemeEditor = ExteraSection<9>;
using HeartGramChatInput = ExteraSection<10>;
using HeartGramChatMotion = ExteraSection<11>;
using HeartGramChatMenu = ExteraSection<12>;
using HeartGramChatMedia = ExteraSection<13>;
using HeartGramChatList = ExteraSection<14>;
using HeartGramTranslation = ExteraSection<15>;

const auto kPluginsMeta = BuildHelper({
	.id = ExteraPlugins::Id(),
	.parentId = AyuMainId(),
	.title = &tr::lng_extera_plugins,
	.icon = &st::exteraIconPlugins,
}, BuildPlugins);

const auto kPluginsEngineMeta = BuildHelper({
	.id = ExteraPluginsEngine::Id(),
	.parentId = ExteraPlugins::Id(),
	.title = &tr::lng_extera_plugins_engine_title,
	.icon = &st::menuIconSettings,
}, BuildPluginsEngine);

const auto kNavigationMeta = BuildHelper({
	.id = ExteraNavigation::Id(),
	.parentId = AyuMainId(),
	.title = &tr::lng_extera_nav_title,
	.icon = &st::menuIconReorder,
}, BuildNavigation);

const auto kAiChatMeta = BuildHelper({
	.id = ExteraAiChat::Id(),
	.parentId = AyuChatsId(),
	.title = &tr::lng_extera_ai_chat,
	.icon = &st::menuIconBotCommands,
}, BuildAiChat);

const auto kThemeEditorMeta = BuildHelper({
	.id = HeartGramThemeEditor::Id(),
	.parentId = ChatId(),
	.title = u"Monet"_q,
	.icon = &st::menuIconPalette,
}, BuildThemeEditor);

const auto kChatInputMeta = BuildHelper({
	.id = HeartGramChatInput::Id(),
	.parentId = AyuChatsId(),
	.title = &tr::lng_extera_group_input,
	.icon = &st::menuIconEdit,
}, BuildChatInput);

const auto kChatMotionMeta = BuildHelper({
	.id = HeartGramChatMotion::Id(),
	.parentId = AyuChatsId(),
	.title = &tr::lng_extera_group_motion,
	.icon = &st::menuIconBoosts,
}, BuildChatMotion);

const auto kChatMenuMeta = BuildHelper({
	.id = HeartGramChatMenu::Id(),
	.parentId = AyuChatsId(),
	.title = &tr::lng_extera_group_menu,
	.icon = &st::menuIconManage,
}, BuildChatMenu);

const auto kChatMediaMeta = BuildHelper({
	.id = HeartGramChatMedia::Id(),
	.parentId = AyuChatsId(),
	.title = &tr::lng_extera_group_media,
	.icon = &st::menuIconStickers,
}, BuildChatMedia);

const auto kChatListMeta = BuildHelper({
	.id = HeartGramChatList::Id(),
	.parentId = AyuAppearanceId(),
	.title = &tr::lng_extera_group_list,
	.icon = &st::menuIconChats,
}, BuildChatList);

const auto kTranslationMeta = BuildHelper({
	.id = HeartGramTranslation::Id(),
	.parentId = AyuGeneralId(),
	.title = &tr::lng_translate_settings_subtitle,
	.icon = &st::menuIconTranslate,
}, BuildTranslation);

void AddChatGroups(SectionBuilder &builder) {
	builder.addSkip();
	builder.addSectionButton({
		.title = tr::lng_extera_group_input(),
		.targetSection = HeartGramChatInput::Id(),
		.icon = { &st::menuIconEdit },
	});
	builder.addSectionButton({
		.title = tr::lng_extera_group_motion(),
		.targetSection = HeartGramChatMotion::Id(),
		.icon = { &st::menuIconBoosts },
	});
	builder.addSectionButton({
		.title = tr::lng_extera_group_menu(),
		.targetSection = HeartGramChatMenu::Id(),
		.icon = { &st::menuIconManage },
	});
	builder.addSectionButton({
		.title = tr::lng_extera_group_media(),
		.targetSection = HeartGramChatMedia::Id(),
		.icon = { &st::menuIconStickers },
	});
	builder.addSectionButton({
		.title = tr::lng_extera_ai_chat(),
		.targetSection = ExteraAiChatId(),
		.icon = { &st::menuIconBotCommands },
	});
	builder.addSkip();
	builder.addDivider();
}

[[nodiscard]] QString ThemeEditorTitle() {
	return Extera::Text(u"Monet, сообщения и обои"_q, u"Monet, messages and wallpaper"_q);
}

[[nodiscard]] const BuildHelper &Meta(int index) {
	switch (index) {
	case 4: return kPluginsMeta;
	case 6: return kPluginsEngineMeta;
	case 7: return kNavigationMeta;
	case 8: return kAiChatMeta;
	case 9: return kThemeEditorMeta;
	case 10: return kChatInputMeta;
	case 11: return kChatMotionMeta;
	case 12: return kChatMenuMeta;
	case 13: return kChatMediaMeta;
	case 14: return kChatListMeta;
	case 15: return kTranslationMeta;
	}
	Unexpected("Index in Extera Meta.");
}

[[nodiscard]] rpl::producer<QString> Title(int index) {
	switch (index) {
	case 4: return tr::lng_extera_plugins();
	case 6: return tr::lng_extera_plugins_engine_title();
	case 7: return tr::lng_extera_nav_title();
	case 8: return tr::lng_extera_ai_chat();
	case 9: return rpl::single(ThemeEditorTitle());
	case 10: return tr::lng_extera_group_input();
	case 11: return tr::lng_extera_group_motion();
	case 12: return tr::lng_extera_group_menu();
	case 13: return tr::lng_extera_group_media();
	case 14: return tr::lng_extera_group_list();
	case 15: return tr::lng_translate_settings_subtitle();
	}
	Unexpected("Index in Extera Title.");
}

template <int Index>
ExteraSection<Index>::ExteraSection(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section<ExteraSection<Index>>(parent, controller) {
	const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
	this->build(content, Meta(Index).build);
	Ui::ResizeFitChild(this, content);
}

template <int Index>
rpl::producer<QString> ExteraSection<Index>::title() {
	return Title(Index);
}

} // namespace

void ShowLiveWallpaperPicker(not_null<Window::SessionController*> controller) {
	const auto choose = [] {
		FileDialog::GetOpenPath(
			Core::App().getFileDialogParent(),
			Extera::Text(u"Выбрать видео"_q, u"Choose video"_q),
			u"Video (*.mp4 *.m4v *.mov *.webm *.mkv *.gif)"_q,
			[](FileDialog::OpenResult &&result) {
				if (!result.paths.isEmpty()) {
					Config().setString(u"wallpaper_video"_q, result.paths.front());
				}
			});
	};
	if (Extera::String(u"wallpaper_video"_q).isEmpty()) {
		choose();
		return;
	}
	controller->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(Extera::Text(u"Живые обои"_q, u"Live wallpaper"_q)));
		box->addRow(object_ptr<Ui::SettingsButton>(box,
			rpl::single(Extera::Text(u"Заменить видео"_q, u"Replace video"_q)),
			st::settingsButtonNoIcon))->addClickHandler([=] {
				box->closeBox();
				choose();
			});
		box->addRow(object_ptr<Ui::SettingsButton>(box,
			rpl::single(Extera::Text(u"Вернуть обычные обои"_q, u"Restore regular wallpaper"_q)),
			st::settingsButtonNoIcon))->addClickHandler([=] {
				Config().resetKey(u"wallpaper_video"_q);
				box->closeBox();
			});
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	}));
}

void AddHeartGramMasking(Builder::SectionBuilder &builder) {
	AddStreamerRow(builder);
}

void AddHeartGramChatList(Builder::SectionBuilder &builder) {
	builder.addSectionButton({
		.title = tr::lng_extera_group_list(),
		.targetSection = HeartGramChatList::Id(),
		.icon = { &st::menuIconChats },
	});
}

void AddHeartGramTranslation(Builder::SectionBuilder &builder) {
	builder.addSectionButton({
		.title = tr::lng_translate_settings_subtitle(),
		.targetSection = HeartGramTranslation::Id(),
		.icon = { &st::menuIconTranslate },
	});
}

void AddExteraPlugins(Builder::SectionBuilder &builder) {
	builder.addSectionButton({
		.title = tr::lng_extera_plugins(),
		.targetSection = ExteraPluginsId(),
		.icon = { &st::exteraIconPlugins },
	});
}

void AddHeartGramThemeEditor(Builder::SectionBuilder &builder) {
	builder.addSectionButton({
		.title = rpl::single(ThemeEditorTitle()),
		.targetSection = HeartGramThemeEditor::Id(),
		.icon = { &st::menuIconPalette },
		.keywords = { u"Monet"_q, u"AMOLED"_q, u"wallpaper"_q, u"обои"_q, u"цвет"_q },
	});
}

void BuildExteraGeneral(Builder::SectionBuilder &builder) {
	BuildGeneral(builder);
}

void AddExteraMaterialGroup(Builder::SectionBuilder &builder) {
	AddSwitchGroup(
		builder,
		u"material_design"_q,
		tr::lng_extera_material,
		{
			{ u"md3_sliders"_q, &tr::lng_extera_md3_sliders },
			{
				u"md3_chat_list"_q,
				nullptr,
				Extera::Text(u"Список чатов плитками"_q, u"Chat list tiles"_q),
			},
			{
				u"md3_menus"_q,
				nullptr,
				Extera::Text(u"Меню блоками"_q, u"Menu groups"_q),
			},
			{
				u"md3_menu_backing"_q,
				nullptr,
				Extera::Text(u"Полупрозрачная подложка меню"_q, u"Translucent menu background"_q),
			},
			{
				u"md3_menu_stagger"_q,
				nullptr,
				Extera::Text(u"Появление пунктов сверху вниз"_q, u"Reveal menu items top to bottom"_q),
			},
			{
				u"md3_no_backing"_q,
				nullptr,
				Extera::Text(u"Убрать фон кнопок MD3"_q, u"Remove MD3 button backgrounds"_q),
			},
			{
				u"md3_settings"_q,
				nullptr,
				Extera::Text(u"Карточки в профиле и настройках"_q, u"Profile and settings cards"_q),
			},
			{
				u"md3_dialogs"_q,
				nullptr,
				Extera::Text(u"Окна и кнопки Material 3"_q, u"Material 3 windows and buttons"_q),
			},
			{
				u"player_md3"_q,
				nullptr,
				Extera::Text(u"Плеер Material 3"_q, u"Material 3 player"_q),
			},
			{
				u"player_mini_ring"_q,
				nullptr,
				Extera::Text(u"Кольцо в мини-плеере"_q, u"Ring in the mini player"_q),
			},
			{
				u"topbar_avatar"_q,
				nullptr,
				Extera::Text(u"Аватар в шапке чата"_q, u"Avatar in the chat header"_q),
			},
		});
}

void BuildInterfaceIcons(Builder::SectionBuilder &builder) {
	const auto key = u"interface_icon_pack"_q;
	const auto title = Extera::Text(u"Иконки интерфейса"_q, u"Interface icons"_q);
	const auto names = QStringList{
		u"Telegram"_q, u"Solar"_q, u"Remix"_q, u"Lucide"_q, u"Tabler"_q,
		u"Phosphor"_q, u"Phosphor Fill"_q, u"Phosphor Duotone"_q,
	};
	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extera/"_q + key,
		.title = rpl::single(title),
		.st = &st::settingsButtonNoIcon,
		.label = Config().intChanges(key) | rpl::map([=](int index) {
			return names.value(index, names.front());
		}),
		.onClick = [=] {
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(title));
				box->setWidth(st::boxWideWidth);
				const auto initial = Extera::Int(key);
				const auto group = std::make_shared<Ui::RadiobuttonGroup>(
					(initial >= 0 && initial < names.size()) ? initial : 0);
				for (auto i = 0; i != names.size(); ++i) {
					const auto button = box->addRow(object_ptr<Ui::Radiobutton>(
						box, group, i, names[i], st::settingsSendType),
						st::settingsCheckboxPadding);
					BindIconSample(button, i, names[i]);
				}
				box->addButton(tr::lng_settings_save(), [=] {
					Config().setInt(key, group->current());
					box->closeBox();
				});
				box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
			}));
		},
	});
}

void BuildExteraAppearance(Builder::SectionBuilder &builder) {
	BuildAppearance(builder);
}

void BuildExteraChats(Builder::SectionBuilder &builder) {
	BuildChats(builder);
}

void BuildExteraOther(Builder::SectionBuilder &builder) {
	BuildOther(builder);
}

// Section links (including the old extera/ aliases) open the same pages
// as the menu and the search index.
Type ExteraId() {
	return AyuMainId();
}

Type ExteraGeneralId() {
	return AyuGeneralId();
}

Type ExteraAppearanceId() {
	return AyuAppearanceId();
}

Type ExteraChatsId() {
	return AyuChatsId();
}

Type ExteraPluginsId() {
	return ExteraPlugins::Id();
}

Type ExteraOtherId() {
	return AyuOtherId();
}

Type ExteraPluginsEngineId() {
	return ExteraPluginsEngine::Id();
}

Type ExteraNavigationId() {
	return ExteraNavigation::Id();
}

Type ExteraAiChatId() {
	return ExteraAiChat::Id();
}

} // namespace Settings
