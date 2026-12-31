#include "extera/extera_player_box.h"

#include "ayu/ui/utils/itunes_search.h"
#include "ayu/ui/utils/palette.h"
#include "base/unique_qptr.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_file_origin.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_saved_music.h"
#include "data/data_session.h"
#include "extera/extera_config.h"
#include "extera/extera_player.h"
#include "extera/extera_text.h"
#include "ffmpeg/ffmpeg_utility.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "media/audio/media_audio.h"
#include "media/media_common.h"
#include "media/player/media_player_instance.h"
#include "settings/settings_common.h"
#include "ui/widgets/continuous_sliders.h"
#include "styles/style_layers.h"
#include "styles/style_media_player.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include "ui/effects/animation_value.h"
#include "ui/image/image.h"
#include "ui/layers/generic_box.h"
#include "ui/layers/layer_manager.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/text/format_values.h"
#include "ui/ui_utility.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/discrete_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/slide_wrap.h"
#include "mainwindow.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

#include <QtCore/QCache>
#include <QtCore/QHash>
#include <QtCore/QTimer>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainterPath>
#include <QtGui/QTextLayout>

#include <array>
#include <cmath>
#include <limits>

namespace Extera {
namespace {

constexpr auto kCoverCacheLimit = 8;
constexpr auto kCoverSource = 1000;
constexpr auto kSmallCover = 500;

constexpr auto kThumbnailWaitMs = 2000;

using CoverCallback = Fn<void(const PlayerCover &)>;

// Main thread only. The mini and full players often request the same
// document while its thumbnail or higher resolution artwork is pending.
[[nodiscard]] QCache<quint64, PlayerCover> &CoverCache() {
	static QCache<quint64, PlayerCover> result(kCoverCacheLimit);
	return result;
}

struct PendingCover {
	std::vector<CoverCallback> listeners;
	PlayerCover preview;
};

[[nodiscard]] auto &PendingCovers() {
	static QHash<quint64, PendingCover> result;
	return result;
}

void PublishCover(quint64 id, const PlayerCover &cover, bool final) {
	// Keep the preview while loading so even a late subscriber sees it
	// if other songs have evicted the regular cache in the meantime.
	if (!final) {
		auto &pending = PendingCovers()[id];
		pending.preview = cover;
		const auto listeners = pending.listeners;
		for (const auto &listener : listeners) {
			listener(cover);
		}
		return;
	}
	auto entry = PendingCovers().take(id);
	if (!cover.has && entry.preview.has) {
		// Everyone already received this thumbnail. A failed upgrade should
		// not restart a colour transition or rebuild rounded pixmaps.
		CoverCache().insert(id, new PlayerCover(std::move(entry.preview)));
		return;
	}
	if (cover.has) {
		CoverCache().insert(id, new PlayerCover(cover));
	}
	for (const auto &listener : entry.listeners) {
		listener(cover);
	}
}

[[nodiscard]] QImage ExtractEmbeddedCover(const QString &path) {
	if (path.isEmpty()) {
		return {};
	}
	AVFormatContext *format = nullptr;
	const auto utf8 = path.toUtf8();
	if (avformat_open_input(&format, utf8.constData(), nullptr, nullptr) < 0) {
		return {};
	}
	auto result = QImage();
	for (auto i = 0U; i != format->nb_streams; ++i) {
		const auto stream = format->streams[i];
		if ((stream->disposition & AV_DISPOSITION_ATTACHED_PIC)
			&& stream->attached_pic.size > 0) {
			result = QImage::fromData(
				stream->attached_pic.data,
				stream->attached_pic.size);
			break;
		}
	}
	avformat_close_input(&format);
	return result;
}

struct Lab {
	double l = 0.;
	double a = 0.;
	double b = 0.;
};

[[nodiscard]] double ToLinear(double c) {
	return (c <= 0.04045) ? (c / 12.92) : std::pow((c + 0.055) / 1.055, 2.4);
}

[[nodiscard]] double FromLinear(double c) {
	return (c <= 0.0031308)
		? (12.92 * c)
		: (1.055 * std::pow(c, 1. / 2.4) - 0.055);
}

[[nodiscard]] Lab ToLab(QRgb rgb) {
	const auto r = ToLinear(qRed(rgb) / 255.);
	const auto g = ToLinear(qGreen(rgb) / 255.);
	const auto b = ToLinear(qBlue(rgb) / 255.);
	const auto x = (r * 0.4124 + g * 0.3576 + b * 0.1805) / 0.95047;
	const auto y = (r * 0.2126 + g * 0.7152 + b * 0.0722);
	const auto z = (r * 0.0193 + g * 0.1192 + b * 0.9505) / 1.08883;
	const auto f = [](double t) {
		return (t > 216. / 24389.)
			? std::cbrt(t)
			: ((24389. / 27. * t + 16.) / 116.);
	};
	const auto fx = f(x);
	const auto fy = f(y);
	const auto fz = f(z);
	return { 116. * fy - 16., 500. * (fx - fy), 200. * (fy - fz) };
}

[[nodiscard]] QColor FromLab(double l, double a, double b) {
	const auto fy = (l + 16.) / 116.;
	const auto fx = fy + a / 500.;
	const auto fz = fy - b / 200.;
	const auto inverse = [](double t) {
		const auto cube = t * t * t;
		return (cube > 216. / 24389.) ? cube : ((116. * t - 16.) * 27. / 24389.);
	};
	const auto x = inverse(fx) * 0.95047;
	const auto y = (l > 8.) ? std::pow(fy, 3.) : (l * 27. / 24389.);
	const auto z = inverse(fz) * 1.08883;
	const auto r = x * 3.2406 + y * -1.5372 + z * -0.4986;
	const auto g = x * -0.9689 + y * 1.8758 + z * 0.0415;
	const auto bl = x * 0.0557 + y * -0.2040 + z * 1.0570;
	const auto channel = [](double c) {
		return std::clamp(int(std::round(FromLinear(c) * 255.)), 0, 255);
	};
	return QColor(channel(r), channel(g), channel(bl));
}

// ColorTones.withTone: the seed hue with the given lightness and at most
// the given chroma.
[[nodiscard]] QColor WithTone(QRgb seed, double tone, double maxChroma) {
	auto lab = ToLab(seed);
	const auto chroma = std::hypot(lab.a, lab.b);
	if (chroma > maxChroma && chroma > 0.) {
		lab.a *= maxChroma / chroma;
		lab.b *= maxChroma / chroma;
	}
	return FromLab(tone, lab.a, lab.b);
}

[[nodiscard]] double HueDistance(double a, double b) {
	const auto d = std::fmod(std::abs(a - b), 360.);
	return (d > 180.) ? (360. - d) : d;
}

[[nodiscard]] QRgb ComputeSeed(const std::vector<Ayu::Ui::Swatch> &list) {
	if (list.empty()) {
		return 0;
	}
	const auto size = int(list.size());
	auto population = 0LL;
	for (const auto &swatch : list) {
		population += swatch.population();
	}
	if (population <= 0) {
		return 0;
	}
	auto hues = std::vector<double>(size);
	auto chromas = std::vector<double>(size);
	auto shares = std::vector<double>(size);
	for (auto i = 0; i != size; ++i) {
		const auto lab = ToLab(list[i].rgb());
		chromas[i] = std::hypot(lab.a, lab.b);
		hues[i] = std::atan2(lab.b, lab.a) * 180. / M_PI;
		shares[i] = double(list[i].population()) / population;
	}
	auto best = -1;
	auto bestScore = std::numeric_limits<double>::lowest();
	auto dominant = 0;
	for (auto i = 0; i != size; ++i) {
		if (shares[i] > shares[dominant]) {
			dominant = i;
		}
		if (chromas[i] < 8. || shares[i] < 0.01) {
			continue;
		}
		auto nearby = 0.;
		for (auto j = 0; j != size; ++j) {
			if (chromas[j] >= 8. && HueDistance(hues[i], hues[j]) <= 15.) {
				nearby += shares[j];
			}
		}
		const auto c = chromas[i];
		const auto score = nearby * 70. + (c - 48.) * ((c < 48.) ? 0.1 : 0.3);
		if (score > bestScore) {
			bestScore = score;
			best = i;
		}
	}
	return list[(best >= 0) ? best : dominant].rgb() | 0xFF000000U;
}

[[nodiscard]] QImage UpgradedCover(
		const QImage &image,
		const QString &path,
		const QString &performer,
		const QString &title) {
	if (auto embedded = ExtractEmbeddedCover(path); !embedded.isNull()) {
		return embedded;
	}
	if (!image.isNull() && std::min(image.width(), image.height()) >= kSmallCover) {
		return {};
	}
	return Ayu::Ui::Itunes::FetchCoverImage(
		performer,
		title,
		kCoverSource,
		5000);
}

[[nodiscard]] PlayerCover MakeCover(QImage image) {
	if (image.isNull()) {
		return {};
	}
	if (std::max(image.width(), image.height()) > kCoverSource) {
		image = image.scaled(
			kCoverSource,
			kCoverSource,
			Qt::KeepAspectRatio,
			Qt::SmoothTransformation);
	}
	if (image.width() != image.height()) {
		const auto side = std::min(image.width(), image.height());
		image = image.copy(
			(image.width() - side) / 2,
			(image.height() - side) / 2,
			side,
			side);
	}
	const auto scale = std::min(1., 112. / std::max(image.width(), image.height()));
	const auto small = image.scaled(
		std::max(1, int(std::round(image.width() * scale))),
		std::max(1, int(std::round(image.height() * scale))),
		Qt::IgnoreAspectRatio,
		Qt::SmoothTransformation);
	auto builder = Ayu::Ui::Palette::from(small);
	builder.maximumColorCount(24).clearFilters();
	const auto palette = builder.generate();
	auto result = PlayerCover();
	result.image = std::move(image);
	result.has = true;
	result.seed = ComputeSeed(palette.swatches());
	if (!result.seed) {
		result.seed = qRgb(128, 128, 128);
	}
	return result;
}

} // namespace

PlayerPalette MakePalette(QRgb seed, bool light) {
	const auto dark = !light;
	const auto t = [&](double darkTone, double lightTone, double chroma) {
		return WithTone(seed, dark ? darkTone : lightTone, chroma);
	};
	const auto unlimited = 1000.;
	// PlayerColors.setGlow: four blobs around the seed hue.
	auto glow = std::array<QColor, 4>();
	{
		const auto lab = ToLab(seed);
		const auto chroma = std::min(std::hypot(lab.a, lab.b), 70.);
		const auto hue = std::atan2(lab.b, lab.a);
		constexpr auto shifts = std::array<double, 4>{ 0., 50., -35., 0. };
		constexpr auto darkTones = std::array<double, 4>{ 42., 48., 36., 60. };
		constexpr auto lightTones = std::array<double, 4>{ 78., 84., 74., 88. };
		for (auto i = 0; i != 4; ++i) {
			const auto angle = shifts[i] * M_PI / 180. + hue;
			glow[i] = FromLab(
				dark ? darkTones[i] : lightTones[i],
				std::cos(angle) * chroma,
				std::sin(angle) * chroma);
		}
	}
	return {
		.background = t(10., 98., 6.),
		.surface = t(17., 93., 8.),
		.text = t(93., 10., 4.),
		.textSecondary = t(70., 44., 10.),
		.accent = t(80., 40., unlimited),
		.onAccent = t(20., 100., unlimited),
		.tonal = t(30., 90., 24.),
		.onTonal = t(90., 30., dark ? 24. : 40.),
		.track = t(24., 90., 16.),
		.glow = glow,
	};
}

QRgb DefaultPlayerSeed() {
	return st::windowActiveTextFg->c.rgb();
}

bool PlayerLightTheme() {
	return st::windowBg->c.lightness() > 127;
}

namespace {

[[nodiscard]] QString Tr(const char *ru, const char *en) {
	return Extera::Text(QString::fromUtf8(ru), QString::fromUtf8(en));
}

} // namespace

void ShowPlayerSettingsBox(
		not_null<Ui::LayerManager*> layers,
		int availableWidth,
		const PlayerPalette &palette) {
	const auto scale = [](int value) { return style::ConvertScale(value); };
	const auto width = std::min(scale(548),
		std::max(1, availableWidth - scale(24)));
	const auto height = std::clamp(layers->toastParent()->height() - scale(170),
		scale(180), scale(472));
	layers->showBox(Box([=](not_null<Ui::GenericBox*> box) {
		struct Style {
			style::owned_color surface;
			style::owned_color text;
			style::owned_color hover;
			style::owned_color accent;
			style::owned_color onAccent;
			style::owned_color track;
			style::owned_color secondary;
			style::owned_color transparent;
			style::Box box = st::defaultBox;
			style::SettingsButton row = st::settingsButtonNoIcon;
			style::SettingsSlider tabs = st::defaultTabsSlider;
			style::SettingsSlider choices = st::settingsSlider;
			style::MediaSlider slider = st::settingsScale;
		};
		auto hover = palette.text;
		hover.setAlpha(23);
		const auto skin = box->lifetime().make_state<Style>(Style{
			style::owned_color(palette.surface),
			style::owned_color(palette.text),
			style::owned_color(hover),
			style::owned_color(palette.accent),
			style::owned_color(palette.onAccent),
			style::owned_color(palette.track),
			style::owned_color(palette.textSecondary),
			style::owned_color(QColor(Qt::transparent)),
		});
		skin->box.bg = skin->surface.color();
		skin->box.title.textFg = skin->text.color();
		skin->box.button.textBg = skin->box.button.textBgOver = skin->accent.color();
		skin->box.button.textFg = skin->box.button.textFgOver = skin->onAccent.color();
		skin->row.textBg = skin->transparent.color();
		skin->row.textBgOver = skin->hover.color();
		skin->row.textFg = skin->text.color();
		skin->row.textFgOver = skin->text.color();
		skin->row.padding = style::margins(scale(16), scale(9), scale(16), scale(9));
		for (const auto slider : { &skin->tabs, &skin->choices }) {
			slider->labelFg = skin->secondary.color();
			slider->labelFgActive = skin->accent.color();
			slider->barFgActive = skin->accent.color();
			slider->rippleBg = slider->rippleBgActive = skin->hover.color();
		}
		skin->choices.barFg = skin->track.color();
		skin->slider.activeFg = skin->slider.activeFgOver = skin->accent.color();
		skin->slider.inactiveFg = skin->slider.inactiveFgOver = skin->track.color();
		for (const auto toggle : { &skin->row.toggle, &skin->row.toggleOver }) {
			toggle->toggledBg = skin->onAccent.color();
			toggle->toggledFg = skin->accent.color();
			toggle->untoggledBg = skin->track.color();
			toggle->untoggledFg = skin->secondary.color();
		}
		box->setStyle(skin->box);
		box->setWidth(width);
		// Keep the tabs under the pointer while rows expand and pages change.
		box->setMinHeight(height);
		box->setMaxHeight(height);
		box->setTitle(rpl::single(Tr("Настройки плеера", "Player settings")));
		const auto tabs = box->setPinnedToTopContent(
			object_ptr<Ui::SettingsSlider>(box, skin->tabs));
		tabs->setSections(std::vector<QString>{
			Tr("Плеер", "Player"),
			Tr("Текст", "Lyrics"),
			Tr("Фон", "Background"),
		});
		const auto page = [&](int index) {
			const auto wrap = box->addRow(
				object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
					box,
					object_ptr<Ui::VerticalLayout>(box)),
				style::margins());
			wrap->toggle(index == 0, anim::type::instant);
			tabs->sectionActivated(
			) | rpl::on_next([=](int active) {
				wrap->toggle(index == active, anim::type::instant);
			}, wrap->lifetime());
			return wrap->entity();
		};
		const auto add = [&](
				Ui::VerticalLayout *parent,
				const QString &key,
				const QString &title) {
			const auto button = parent->add(
				object_ptr<Ui::SettingsButton>(parent, rpl::single(title), skin->row));
			button->toggleOn(Extera::Config::Instance().boolChanges(key));
			button->setAllowTextLines();
			button->toggledChanges(
			) | rpl::on_next([=](bool value) {
				Extera::Config::Instance().setBool(key, value);
			}, button->lifetime());
		};
		const auto control = [&](
				Ui::VerticalLayout *parent,
				const QString &key,
				const QString &title,
				const QString &enabledBy) {
			auto row = Settings::MakeSliderWithLabel(
				parent, skin->slider, st::settingsScaleLabel, scale(8), scale(130), true);
			const auto label = row.label;
			label->setTextColorOverride(palette.text);
			const auto show = [=](int value) {
				label->setText(title + u"  "_q + QString::number(value) + u'%');
			};
			const auto value = std::clamp(Extera::Int(key), 0, 200);
			show(value);
			const auto apply = [=](int v) {
				show(v);
				Extera::Config::Instance().setInt(key, v);
			};
			row.slider->setMaterialStyle(Extera::Bool(u"md3_sliders"_q));
			row.slider->setPseudoDiscrete(41, [](int i) { return i * 5; }, value, apply, apply);
			const auto padding = style::margins(scale(16), scale(8), scale(16), scale(8));
			parent->add(object_ptr<Ui::SlideWrap<>>(parent, std::move(row.widget), padding))
				->toggleOn(Extera::Config::Instance().boolChanges(enabledBy))
				->finishAnimating();
		};

		const auto heading = [&](Ui::VerticalLayout *parent, const QString &title) {
			parent->add(
				object_ptr<Ui::FlatLabel>(parent, title),
				style::margins(scale(16), scale(12), scale(16), scale(4))
			)->setTextColorOverride(palette.accent);
		};

		const auto player = page(0);
		heading(player, Tr("На широком экране", "On wide screens"));
		add(player, u"player_queue_right"_q, Tr("Очередь справа", "Queue on the right"));
		add(player, u"player_lyrics_left"_q, Tr("Текст песни слева", "Lyrics on the left"));
		heading(player, Tr("Верхняя панель", "Top bar"));
		add(player, u"player_hide_controls"_q,
			Tr("Скрывать кнопки через минуту бездействия", "Hide controls after a minute of inactivity"));
		heading(player, Tr("Шрифт и звук", "Font and sound"));
		add(player, u"player_google_sans"_q, Tr("Google Sans во всём плеере", "Google Sans throughout the player"));
		add(player, u"player_lyrics_google_sans"_q, Tr("Google Sans для текста песни", "Google Sans for lyrics"));
		add(player, u"player_change_pitch"_q, Tr("Менять тон вместе со скоростью", "Adjust pitch with speed"));

		const auto lyrics = page(1);
		add(lyrics, u"player_lyrics"_q, Tr("Искать текст песни в сети", "Look up lyrics online"));
		add(lyrics, u"player_line_progress"_q, Tr("Подсвечивать слова", "Highlight sung words"));
		add(lyrics, u"player_lyrics_soft_glow"_q, Tr("Мягкое свечение", "Soft glow"));
		control(lyrics, u"player_lyrics_glow_strength"_q,
			Tr("Сила свечения", "Glow strength"), u"player_lyrics_soft_glow"_q);

		heading(lyrics, Tr("Смена строки в мини-плеере", "Mini player lyric transition"));
		const auto choices = lyrics->add(
			object_ptr<Ui::SettingsSlider>(lyrics, skin->choices),
			style::margins(scale(16), 0, scale(16), scale(8)));
		const auto animation = u"player_mini_lyrics_animation"_q;
		choices->setSections(std::vector<QString>{
			Tr("Выкл.", "Off"),
			Tr("Плавно", "Fade"),
			Tr("Сдвиг вверх", "Slide up"),
		});
		choices->setActiveSectionFast(std::clamp(Extera::Int(animation), 0, 2));
		choices->sectionActivated(
		) | rpl::on_next([=](int index) {
			Extera::Config::Instance().setInt(animation, index);
		}, choices->lifetime());

		const auto background = page(2);
		add(background, u"player_cover_color"_q, Tr("Цвета обложки", "Cover colors"));
		add(background, u"player_live_gradient"_q, Tr("Живой градиент", "Live gradient"));
		const auto rhythm = u"player_rhythm"_q;
		add(background, rhythm, Tr("Фон в такт музыке", "Background to the beat"));
		control(background, u"player_rhythm_beat"_q, Tr("Пульсация", "Pulse"), rhythm);
		control(background, u"player_rhythm_speed"_q, Tr("Скорость", "Motion speed"), rhythm);
		control(background, u"player_rhythm_light"_q, Tr("Вспышки", "Flashes"), rhythm);
		add(background, u"player_gpu"_q,
			Tr("Фон на GPU (после переоткрытия)", "GPU background (after reopening)"));
		tabs->sectionActivated(
		) | rpl::on_next([=](int) {
			box->scrollToY(0);
		}, box->lifetime());
		box->addButton(tr::lng_close(), [=] { box->closeBox(); }, skin->box.button);
	}));
}

void LoadPlayerThumbnail(
		const std::shared_ptr<Data::DocumentMedia> &media,
		FullMsgId context,
		bool allowDownload,
		Fn<void(QImage)> done) {
	if (const auto thumb = media->thumbnail()) {
		done(thumb->original());
		return;
	}
	const auto document = media->owner();
	if (!allowDownload || !document->isSongWithCover()) {
		done(QImage());
		return;
	}
	media->thumbnailWanted(Data::FileOrigin(context));
	// A local thumbnail can be ready without a downloader event.
	if (const auto thumb = media->thumbnail()) {
		done(thumb->original());
		return;
	}
	if (document->thumbnailFailed()) {
		done(QImage());
		return;
	}

	const auto holder = std::make_shared<rpl::lifetime>();
	const auto pending = std::make_shared<Fn<void(QImage)>>(std::move(done));
	const auto finish = [pending](QImage result) {
		if (auto callback = base::take(*pending)) {
			callback(std::move(result));
		}
	};
	document->session().downloaderTaskFinished(
	) | rpl::filter([=] {
		return media->thumbnail() || document->thumbnailFailed();
	}) | rpl::take(1) | rpl::on_next([=] {
		const auto thumb = media->thumbnail();
		finish(thumb ? thumb->original() : QImage());
	}, *holder);
	// The timer owns the subscription, never the callback itself.
	QTimer::singleShot(kThumbnailWaitMs, [holder, finish] {
		holder->destroy();
		finish(QImage());
	});
}

void LoadPlayerCover(
		not_null<DocumentData*> document,
		FullMsgId context,
		[[maybe_unused]] int sizePx,
		Fn<void(const PlayerCover &)> done) {
	const auto id = quint64(document->id);
	auto &pending = PendingCovers();
	if (const auto i = pending.find(id); i != pending.end()) {
		const auto preview = i->preview;
		i->listeners.push_back(done);
		if (preview.has) {
			done(preview);
		}
		return;
	}
	if (const auto cached = CoverCache().object(id)) {
		const auto copy = *cached;
		done(copy);
		return;
	}
	pending[id].listeners.push_back(std::move(done));
	const auto song = document->song();
	const auto performer = song ? song->performer : QString();
	const auto title = song ? song->title : QString();
	const auto path = document->filepath(true);
	const auto media = document->createMediaView();
	LoadPlayerThumbnail(media, context, true, [=](QImage image) {
		crl::async([=] {
			const auto preview = !image.isNull() && (!path.isEmpty()
				|| std::min(image.width(), image.height()) < kSmallCover);
			if (preview) {
				auto quick = MakeCover(image);
				crl::on_main([=, quick = std::move(quick)] {
					PublishCover(id, quick, false);
				});
			}
			auto upgrade = UpgradedCover(image, path, performer, title);
			auto cover = !upgrade.isNull()
				? MakeCover(std::move(upgrade))
				: preview ? PlayerCover() : MakeCover(image);
			crl::on_main([=, cover = std::move(cover)] {
				PublishCover(id, cover, true);
			});
		});
	});
}

void ShowPlayerBox(not_null<Window::SessionController*> controller) {
	ShowPlayerScreen(controller);
}

} // namespace Extera
