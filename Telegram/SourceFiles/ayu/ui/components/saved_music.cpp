// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/components/saved_music.h"
#include "info/saved/info_saved_music_common.h"

#include "extera/extera_player_box.h"
#include "ayu/ayu_settings.h"
#include "ayu/ui/utils/color_utils.h"
#include "ayu/ui/utils/itunes_search.h"
#include "ayu/ui/utils/palette.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_auto_download.h"
#include "info/profile/info_profile_music_button.h"
#include "main/main_session.h"
#include "main/main_session_settings.h"
#include "styles/palette.h"
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include "ui/painter.h"
#include "ui/style/style_core.h"
#include "ui/color_contrast.h"
#include "ui/effects/ripple_animation.h"
#include "ui/ui_utility.h"
#include "ui/image/image.h"
#include "ui/widgets/labels.h"
#include "window/themes/window_theme.h"

#include <QSvgRenderer>

namespace Info::Profile {

namespace {

[[nodiscard]] int CoverSize() {
	return 2 * st::infoMusicButtonTitle.style.font->height + st::normalFont->spacew / 2;
}

QRgb AdjustHsl(QRgb color, float luminance, float saturation = -1.0f) {
	auto hsl = Ayu::Ui::ColorUtils::colorToHSL(color);

	if (saturation > 0.0f) {
		hsl[1] = std::min(hsl[1] * saturation, 1.0f);
	}

	hsl[2] = std::min(hsl[2] * luminance, 1.0f);

	return Ayu::Ui::ColorUtils::HSLToRGB(hsl);
}

QRgb BlendARGB(QRgb color1, QRgb color2, float ratio) {
	const auto inverseRatio = 1.0f - ratio;
	const auto r = static_cast<int>(qRed(color1) * inverseRatio + qRed(color2) * ratio);
	const auto g = static_cast<int>(qGreen(color1) * inverseRatio + qGreen(color2) * ratio);
	const auto b = static_cast<int>(qBlue(color1) * inverseRatio + qBlue(color2) * ratio);
	const auto a = static_cast<int>(qAlpha(color1) * inverseRatio + qAlpha(color2) * ratio);
	return qRgba(r, g, b, a);
}

QColor GetNoCoverBgColor(std::optional<QColor> overrideBg) {
	if (overrideBg) {
		return Ui::IsLightBackground(*overrideBg)
			? Ui::BlendColors(
				*overrideBg,
				Qt::black,
				st::infoProfileTopBarActionButtonBgOpacity)
			: Ui::BlendColors(*overrideBg, Qt::white, 0.14);
	}

	return st::shadowFg->c;
}

[[nodiscard]] QPixmap MakeNoCoverImage(int side) {
	const auto pixels = side * style::DevicePixelRatio();
	auto image = QImage(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
	image.fill(Window::Theme::IsNightMode()
		? st::windowBoldFg->c.darker()
		: st::windowBoldFg->c.lighter());
	{
		auto p = QPainter(&image);
		auto hq = PainterHighQualityEnabler(p);
		auto icon = QSvgRenderer(u":/gui/icons/ayu/nocover.svg"_q);
		icon.render(&p, QRect(0, 0, pixels, pixels));
	}
	return Image(std::move(image)).pixNoCache(
		pixels, pixels, { .options = Images::Option::RoundSmall });
}

[[nodiscard]] std::optional<QRgb> ExtractColorFromCover(const QImage &cover) {
	const auto palette = Ayu::Ui::Palette::from(cover).generate();

	const auto *swatch = palette.darkVibrantSwatch();
	if (!swatch) {
		swatch = palette.mutedSwatch();
	}
	if (!swatch) {
		swatch = palette.darkMutedSwatch();
	}
	if (!swatch) {
		swatch = palette.dominantSwatch();
	}

	if (!swatch) {
		return std::nullopt;
	}

	const auto extractedColor = swatch->rgb();

	constexpr auto whiteColor = qRgb(255, 255, 255);
	const auto contrast = Ayu::Ui::ColorUtils::calculateContrast(whiteColor, extractedColor);

	auto adjustedColor = extractedColor;
	if (contrast > 15.0f) {
		adjustedColor = AdjustHsl(extractedColor, 2.0f);
	} else if (contrast < 10.0f) {
		adjustedColor = AdjustHsl(extractedColor, 0.5f);
	}

	if (Ayu::Ui::ColorUtils::calculateContrast(whiteColor, adjustedColor) < 3.0f) {
		adjustedColor = BlendARGB(adjustedColor, qRgb(0, 0, 0), 0.3f);
	}

	return adjustedColor;
}

} // namespace

AyuMusicButton::AyuMusicButton(QWidget *parent)
: RippleButton(parent, st::infoMusicButtonRipple)
, _performer(std::make_unique<Ui::FlatLabel>(this, st::infoMusicButtonPerformer))
, _title(std::make_unique<Ui::FlatLabel>(this, st::infoMusicButtonTitle)) {
	setAcceptBoth(true);
	_title->setAttribute(Qt::WA_TransparentForMouseEvents);
	_performer->setAttribute(Qt::WA_TransparentForMouseEvents);

	AyuSettings::getInstance().adaptiveCoverColorChanges(
	) | rpl::on_next([=] {
		refreshColors();
	}, lifetime());
	style::PaletteChanged() | rpl::on_next([=] {
		_fallback = QPixmap();
		refreshColors();
	}, lifetime());
}

AyuMusicButton::~AyuMusicButton() = default;

void AyuMusicButton::clearData() {
	++_request;
	clearState();
	_msgId = FullMsgId();
	_cover = QPixmap();
	_tint.reset();
}

void AyuMusicButton::updateData(MusicButtonData data) {
	clearData();
	_msgId = data.msgId;
	_performer->setText(data.performer);
	_title->setText(data.title);
	resizeToWidth(widthNoMargins());
	refreshColors();

	// The row is usable immediately. A download never owns a HistoryItem
	// and a previous track's callback cannot replace the current artwork.
	const auto weak = base::make_weak(this);
	const auto request = _request;
	const auto document = data.mediaView->owner();
	const auto &settings = document->session().settings().autoDownload();
	const auto allow = settings.shouldDownload(
		Data::AutoDownload::Source::User,
		Data::AutoDownload::Type::File,
		document->size);
	const auto pixels = CoverSize() * style::DevicePixelRatio();
	const auto title = data.title;
	const auto performer = data.performer;
	Extera::LoadPlayerThumbnail(data.mediaView, data.msgId, allow, [=](QImage image) {
		const auto button = weak.get();
		if (!button || request != button->_request) {
			return;
		}
		crl::async([=, image = std::move(image)]() mutable {
			// Only value types cross the worker boundary. Theme, SVG and
			// pixmap access stay on the GUI thread.
			if (image.isNull()) {
				image = Ayu::Ui::Itunes::FetchCoverImage(
					performer, title, pixels, 5000);
			}
			if (image.isNull()) {
				return;
			}
			const auto tint = ExtractColorFromCover(image);
			const auto side = std::min(image.width(), image.height());
			if (image.width() != image.height()) {
				image = image.copy(
					(image.width() - side) / 2, (image.height() - side) / 2, side, side);
			}
			image = image.scaled(
				pixels, pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
			crl::on_main([=, image = std::move(image)]() mutable {
				const auto strong = weak.get();
				if (!strong || request != strong->_request || image.isNull()) {
					return;
				}
				strong->_cover = Image(std::move(image)).pixNoCache(
					pixels, pixels, { .options = Images::Option::RoundSmall });
				strong->_tint = tint;
				strong->refreshColors();
			});
		});
	});
}

void AyuMusicButton::setOverrideBg(std::optional<QColor> color) {
	if (_overrideBg != color) {
		_overrideBg = color;
		if (!_gradient) {
			refreshColors();
		}
	}
}

void AyuMusicButton::refreshColors() {
	_gradient = _tint.has_value() && AyuSettings::getInstance().adaptiveCoverColor();
	if (_gradient) {
		_background = QColor::fromRgb(*_tint);
		_gradientEnd = QColor::fromRgb(AdjustHsl(*_tint, 1.5f));
		_title->setTextColorOverride(Qt::white);
		_performer->setTextColorOverride(QColor(255, 255, 255, 153));
	} else {
		_background = GetNoCoverBgColor(_overrideBg);
		const auto fg = _overrideBg ? st::groupCallMembersFg->c : st::windowBoldFg->c;
		_title->setTextColorOverride(fg);
		_performer->setTextColorOverride(fg);
	}
	update();
}

void AyuMusicButton::paintEvent(QPaintEvent *e) {
	if (!_msgId) {
		return;
	}
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto radius = float64(Info::Saved::MusicRowRadius());
	p.setPen(Qt::NoPen);
	if (_gradient) {
		auto gradient = QRadialGradient(rect().topRight(), rect().width() * 2.);
		gradient.setColorAt(0, _background);
		gradient.setColorAt(1, _gradientEnd);
		p.setBrush(gradient);
	} else {
		p.setBrush(_background);
	}
	p.drawRoundedRect(QRectF(rect()), radius, radius);
	paintRipple(p, QPoint());

	const auto side = CoverSize();
	const auto padding = st::infoMusicButtonPadding;
	if (_cover.isNull() && _fallback.isNull()) {
		_fallback = MakeNoCoverImage(side);
	}
	p.drawPixmap(
		QRect(padding.left(), padding.top(), side, side),
		_cover.isNull() ? _fallback : _cover);
}

QImage AyuMusicButton::prepareRippleMask() const {
	return Ui::RippleAnimation::RoundRectMask(
		size(),
		Info::Saved::MusicRowRadius());
}

int AyuMusicButton::resizeGetHeight(int newWidth) {
	const auto padding = st::infoMusicButtonPadding;
	const auto &font = st::infoMusicButtonTitle.style.font;

	const auto top = padding.top();
	const auto skip = st::normalFont->spacew / 2;

	const auto left = padding.left() + CoverSize() + padding.left();
	const auto available = std::max(0, newWidth - left - padding.right());
	_title->resizeToNaturalWidth(available);
	_title->moveToLeft(left, top);
	_performer->resizeToNaturalWidth(available);
	_performer->moveToLeft(left, top + font->height + skip);

	return padding.top() + font->height + skip + font->height + padding.bottom();
}

} // namespace Info::Profile
