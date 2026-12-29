// Full screen music player, ported from exteraGram's MusicPlayerSheet:
// the geometry of PlayerLayout, the springs of Material3Tokens and the
// shapes of PlayerControlsView / ExpressiveStateDrawable / WavySeekBar.
#include "extera/extera_player_box.h"

#include "base/timer.h"
#include "base/unique_qptr.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_saved_music.h"
#include "data/data_session.h"
#include "extera/extera_config.h"
#include "extera/extera_player.h"
#include "extera/extera_rhythm.h"
#include "extera/extera_text.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "mainwidget.h"
#include "mainwindow.h"
#include "media/audio/media_audio.h"
#include "media/media_common.h"
#include "media/player/media_player_instance.h"
#include "media/player/media_player_dropdown.h"
#include "styles/style_media_player.h"
#include "window/window_controller.h"
#include "window/main_window.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"
#include "ui/painter.h"
#include "logs.h"
#include "ui/gl/gl_shader.h"
#include "ui/gl/gl_surface.h"
#include "ui/rhi/rhi_renderer.h"
#include "ui/rhi/rhi_shader.h"
#include "ui/effects/animation_value.h"
#include "ui/rp_widget.h"
#include "ui/widgets/rp_window.h"
#include "ui/layers/layer_manager.h"
#include "ui/text/format_values.h"
#include "ui/ui_utility.h"
#ifdef Q_OS_WIN
#include "ui/platform/win/ui_window_title_win.h"
#include "ui/style/style_core_palette.h"
#endif
#include "lottie/lottie_icon.h"
#include "data/data_document_media.h"
#include "ui/image/image.h"

#include <QtSvg/QSvgRenderer>
#include "ui/widgets/popup_menu.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"

#include <QtCore/QCache>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QPointer>
#include <QtCore/QTextBoundaryFinder>
#include <QtGui/QCursor>
#include <QtGui/QOpenGLFunctions>
#include <QtGui/QPaintEvent>
#include <QtGui/QScreen>
#include <QtGui/QVector4D>
#include <QOpenGLBuffer>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QtWidgets/QApplication>
#include <QtGui/QPainterPath>
#include <QtGui/QRadialGradient>
#include "ui/image/image_prepare.h"

#include <QtGui/QFontDatabase>
#include <QtGui/QLinearGradient>
#include <QtGui/QTextLayout>

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
#include <rhi/qrhi.h>
#endif

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <utility>

namespace Extera {
namespace {

constexpr auto kHoldDelay = crl::time(300);
constexpr auto kColorDuration = crl::time(450);
constexpr auto kShowDuration = crl::time(320);
constexpr auto kLineFadeDuration = crl::time(600);
constexpr auto kManualScrollHold = crl::time(2500);
constexpr auto kRewindTick = crl::time(16);

[[nodiscard]] int S(int value) {
	return style::ConvertScale(value);
}

[[nodiscard]] float64 D(float64 value) {
	return style::ConvertScaleExact(value);
}

[[nodiscard]] const QStringList &GoogleFamilies() {
	static const auto families = [] {
		const auto id = QFontDatabase::addApplicationFont(
			u":/gui/fonts/heartgram/GoogleSans-Lyrics.ttf"_q);
		return (id >= 0) ? QFontDatabase::applicationFontFamilies(id) : QStringList();
	}();
	return families;
}

[[nodiscard]] style::font Font(int size, bool bold) {
	const auto &base = bold ? st::semiboldFont : st::normalFont;
	const auto family = (Extera::Bool(u"player_google_sans"_q) && !GoogleFamilies().isEmpty())
		? GoogleFamilies().front()
		: Extera::String(u"player_font"_q);
	return family.isEmpty()
		? style::font(S(size), base->flags(), base->family())
		: style::font(S(size), base->flags(), family);
}

[[nodiscard]] float64 Lerp(float64 a, float64 b, float64 t) {
	return a + (b - a) * t;
}

[[nodiscard]] float64 Clamp01(float64 value) {
	return std::clamp(value, 0., 1.);
}

[[nodiscard]] float64 Smooth(float64 value) {
	const auto t = Clamp01(value);
	return t * t * (3. - 2. * t);
}

[[nodiscard]] QColor Mix(QColor a, QColor b, float64 k) {
	return QColor::fromRgbF(
		a.redF() + (b.redF() - a.redF()) * k,
		a.greenF() + (b.greenF() - a.greenF()) * k,
		a.blueF() + (b.blueF() - a.blueF()) * k,
		a.alphaF() + (b.alphaF() - a.alphaF()) * k);
}

[[nodiscard]] QColor Alpha(QColor color, float64 alpha) {
	color.setAlphaF(Clamp01(color.alphaF() * alpha));
	return color;
}

// A soft halo needs only a small coverage map. For large fonts the raster
// paint engine also retraces glyph outlines on each draw, so keep a separate
// full-resolution mask for the active text in that case.
struct LyricLayer {
	QRectF rect;
	QImage mask;
	QImage tinted;
	QColor solid;

	void paint(QPainter &p, QPointF origin, const QBrush &brush) {
		const auto target = rect.translated(origin);
		const auto flat = (brush.style() == Qt::SolidPattern);
		if (!flat || solid != brush.color()) {
			solid = flat ? brush.color() : QColor();
			auto tint = QPainter(&tinted);
			const auto ratio = mask.width() / rect.width();
			tint.scale(ratio, ratio);
			tint.translate(-target.topLeft());
			tint.setCompositionMode(QPainter::CompositionMode_Source);
			tint.fillRect(target, brush);
			tint.resetTransform();
			tint.setCompositionMode(QPainter::CompositionMode_DestinationIn);
			tint.drawImage(0, 0, mask);
		}
		p.save();
		p.setRenderHint(QPainter::SmoothPixmapTransform,
			p.worldTransform().isScaling()
			|| !qFuzzyCompare(p.device()->devicePixelRatioF(), mask.width() / rect.width()));
		p.drawImage(target, tinted);
		p.restore();
	}
};

struct LyricRow {
	LyricLayer glow;
	LyricLayer ink;
};

[[nodiscard]] LyricLayer MakeLyricLayer(
		const QTextLine &line,
		int &budget,
		std::optional<float64> nativeRatio = {}) {
	const auto bounds = line.naturalTextRect();
	if (bounds.isEmpty() || budget <= 0) {
		return {};
	}
	const auto ratio = nativeRatio.value_or(std::min(1., 48. / bounds.height()));
	const auto height = bounds.height() * ratio;
	const auto core = std::max(1, int(std::round(height * 0.11)));
	const auto halo = std::max(2, int(std::round(height * 0.32)));
	const auto pad = nativeRatio ? core + 2 : core + halo + 3;
	const auto pixels = QSize(
		int(std::ceil(bounds.width() * ratio)) + 2 * pad,
		int(std::ceil(height)) + 2 * pad);
	if (int64(pixels.width()) * pixels.height() > budget) {
		return {};
	}
	budget -= pixels.width() * pixels.height();
	auto mask = QImage(pixels, QImage::Format_ARGB32_Premultiplied);
	if (mask.isNull()) {
		return {};
	}
	mask.fill(nativeRatio ? Qt::transparent : Qt::black);
	{
		auto p = QPainter(&mask);
		p.setRenderHint(QPainter::TextAntialiasing);
		p.setPen(Qt::white);
		p.translate(pad, pad);
		p.scale(ratio, ratio);
		line.draw(&p, -bounds.topLeft());
	}
	auto tinted = QImage();
	if (nativeRatio) {
		tinted = QImage(pixels, mask.format());
		if (tinted.isNull()) {
			return {};
		}
	} else {
		// StackBlur keeps the original alpha. Blend a tight core and a
		// wide halo into one mask, leaving its colour free to follow the cover.
		mask = Images::BlurLargeImage(std::move(mask), core);
		tinted = Images::BlurLargeImage(mask.copy(), halo);
		if (tinted.isNull()) {
			return {};
		}
		for (auto y = 0; y != pixels.height(); ++y) {
			const auto wide = reinterpret_cast<const QRgb*>(tinted.constScanLine(y));
			const auto row = reinterpret_cast<QRgb*>(mask.scanLine(y));
			for (auto x = 0; x != pixels.width(); ++x) {
				const auto a = (2 * qGreen(row[x]) + 3 * qGreen(wide[x])) / 5;
				row[x] = qRgba(0, 0, 0, a);
			}
		}
	}
	return {
		QRectF(bounds.topLeft() - QPointF(pad, pad) / ratio, QSizeF(pixels) / ratio),
		std::move(mask),
		std::move(tinted),
		QColor(),
	};
}

void PaintLyricGlow(
		QPainter &p,
		LyricLayer &glow,
		QPointF origin,
		QColor color,
		float64 opacity,
		float64 strength,
		std::optional<float64> edge,
		int direction) {
	if (glow.mask.isNull() || opacity < 0.005) {
		return;
	}
	const auto radius = D(16.);
	if (edge && (direction > 0
			? *edge + radius <= glow.rect.left()
			: *edge - radius >= glow.rect.right())) {
		return;
	}
	color = Alpha(color, opacity);
	if (edge && (direction > 0
			? *edge - 6. * radius >= glow.rect.right()
			: *edge + 6. * radius <= glow.rect.left())) {
		glow.paint(p, origin, Alpha(color, strength * 0.38));
	} else if (edge) {
		// Follow the same sweep as the text, with a dim trail behind it.
		const auto x = origin.x() + *edge;
		const auto span = radius * direction;
		auto gradient = QLinearGradient(x - span * 6., 0., x + span, 0.);
		gradient.setColorAt(0., Alpha(color, strength * 0.38));
		gradient.setColorAt(0.58, Alpha(color, strength * 0.72));
		gradient.setColorAt(0.74, Alpha(color, strength * 0.82));
		gradient.setColorAt(1., Alpha(color, 0.));
		glow.paint(p, origin, gradient);
	} else {
		glow.paint(p, origin, Alpha(color, strength * 0.54));
	}
}

[[nodiscard]] PlayerPalette MixPalette(
		const PlayerPalette &a,
		const PlayerPalette &b,
		float64 k) {
	return {
		Mix(a.background, b.background, k),
		Mix(a.surface, b.surface, k),
		Mix(a.text, b.text, k),
		Mix(a.textSecondary, b.textSecondary, k),
		Mix(a.accent, b.accent, k),
		Mix(a.onAccent, b.onAccent, k),
		Mix(a.tonal, b.tonal, k),
		Mix(a.onTonal, b.onTonal, k),
		Mix(a.track, b.track, k),
		{
			Mix(a.glow[0], b.glow[0], k),
			Mix(a.glow[1], b.glow[1], k),
			Mix(a.glow[2], b.glow[2], k),
			Mix(a.glow[3], b.glow[3], k),
		},
	};
}

[[nodiscard]] float64 Approach(
		float64 current,
		float64 target,
		float64 dt,
		float64 up,
		float64 down) {
	const auto tau = (target > current) ? up : down;
	return current + (target - current) * (1. - std::exp(-dt / tau));
}

// WHY: the same smooth falloff as the shader, sampled finely, so the blobs
// have no visible rings where a coarse piecewise line changes its slope.
void AddSmoothStops(QGradient &gradient, QColor color, float64 alpha) {
	constexpr auto kSamples = 32;
	for (auto i = 0; i <= kSamples; ++i) {
		const auto x = float64(i) / kSamples;
		const auto k = 1. - x * x * (3. - 2. * x);
		color.setAlphaF(std::clamp(alpha * k, 0., 1.));
		gradient.setColorAt(x, color);
	}
}

// Keep only the most recent tint per source, not a variant for every
// animation frame. Render the mask and its tint in physical pixels.
struct PlayerIcon {
	QImage mask;
	QImage tinted;
	QColor color;
};

[[nodiscard]] PlayerIcon &IconMask(const QString &name, int size) {
	static auto cache = QHash<QString, PlayerIcon>();
	const auto ratio = style::DevicePixelRatio();
	const auto key = name + '/' + QString::number(size * ratio);
	if (const auto i = cache.find(key); i != cache.end()) {
		return *i;
	}
	if (cache.size() >= 64) {
		cache.clear();
	}
	auto image = QImage(
		QSize(size, size) * ratio,
		QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	{
		auto p = QPainter(&image);
		p.setRenderHint(QPainter::Antialiasing);
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		const auto path = u":/gui/art/extera/player/"_q + name;
		if (name.endsWith(u".svg"_q)) {
			auto renderer = QSvgRenderer(path);
			renderer.render(&p, QRectF(0, 0, image.width(), image.height()));
		} else {
			p.drawImage(QRect(QPoint(), image.size()), QImage(path));
		}
	}
	return *cache.insert(key, PlayerIcon{ .mask = std::move(image) });
}

void DrawIcon(
		QPainter &p,
		const QString &name,
		QPointF center,
		int size,
		QColor color) {
	auto &icon = IconMask(name, size);
	if (icon.color != color || icon.tinted.isNull()) {
		icon.color = color;
		if (icon.tinted.isNull()) {
			icon.tinted = QImage(icon.mask.size(), icon.mask.format());
		}
		auto q = QPainter(&icon.tinted);
		q.setCompositionMode(QPainter::CompositionMode_Source);
		q.drawImage(0, 0, icon.mask);
		q.setCompositionMode(QPainter::CompositionMode_SourceIn);
		q.fillRect(icon.tinted.rect(), color);
	}
	p.drawImage(
		QRectF(center.x() - size / 2., center.y() - size / 2., size, size),
		icon.tinted);
}

[[nodiscard]] QString Tr(const char *ru, const char *en) {
	return Extera::Text(QString::fromUtf8(ru), QString::fromUtf8(en));
}

[[nodiscard]] QPainterPath RoundedPath(
		QRectF rect,
		float64 left,
		float64 right) {
	auto path = QPainterPath();
	const auto l = std::min(left, std::min(rect.width(), rect.height()) / 2.);
	const auto r = std::min(right, std::min(rect.width(), rect.height()) / 2.);
	path.moveTo(rect.left() + l, rect.top());
	path.lineTo(rect.right() - r, rect.top());
	path.arcTo(QRectF(rect.right() - 2 * r, rect.top(), 2 * r, 2 * r), 90, -90);
	path.lineTo(rect.right(), rect.bottom() - r);
	path.arcTo(
		QRectF(rect.right() - 2 * r, rect.bottom() - 2 * r, 2 * r, 2 * r),
		0,
		-90);
	path.lineTo(rect.left() + l, rect.bottom());
	path.arcTo(
		QRectF(rect.left(), rect.bottom() - 2 * l, 2 * l, 2 * l),
		270,
		-90);
	path.lineTo(rect.left(), rect.top() + l);
	path.arcTo(QRectF(rect.left(), rect.top(), 2 * l, 2 * l), 180, -90);
	path.closeSubpath();
	return path;
}

// Material3Tokens.createSpring: a damped spring with unit mass.
struct Spring {
	float64 value = 0.;
	float64 velocity = 0.;
	float64 target = 0.;
	float64 damping = 1.;
	float64 stiffness = 800.;
	float64 epsilon = 0.001;
	bool running = false;

	void setup(float64 dampingRatio, float64 stiff, float64 eps) {
		damping = dampingRatio;
		stiffness = stiff;
		epsilon = eps;
	}
	void to(float64 value) {
		if (target != value || !running) {
			target = value;
			running = (std::abs(this->value - target) > epsilon)
				|| (std::abs(velocity) > epsilon);
		}
	}
	void jump(float64 value) {
		this->value = target = value;
		velocity = 0.;
		running = false;
	}
	void step(crl::time elapsed) {
		if (!running || elapsed <= 0) {
			return;
		}
		// The shared ticker reports whole milliseconds. Use a fixed integration
		// step so a 7 + 7 + 6 ms sequence follows the same spring as 10 + 10.
		constexpr auto h = 0.001;
		const auto c = 2. * damping * std::sqrt(stiffness);
		for (auto i = 0; i < elapsed; ++i) {
			const auto a = -stiffness * (value - target) - c * velocity;
			velocity += a * h;
			value += velocity * h;
		}
		if (std::abs(value - target) < epsilon
			&& std::abs(velocity) < epsilon * 10.) {
			value = target;
			velocity = 0.;
			running = false;
		}
	}
};

// The speed menu of the promo: a slider, presets and the two toggles
// that matter while listening, drawn in the colours of the cover.
class SpeedPanel final : public Ui::RpWidget {
public:
	SpeedPanel(
		not_null<QWidget*> parent,
		QRectF anchor,
		Fn<PlayerPalette()> palette,
		Fn<void(float64)> apply);

	void hideAnimated();
	[[nodiscard]] bool hiding() const { return _hiding; }
	void moveAnchor(QRectF anchor) {
		_anchor = anchor;
		setGeometry(parentWidget()->rect());
		update();
	}

protected:
	// All controls are painted here. Tab must not enter the chat underneath.
	bool focusNextPrevChild(bool) override { return true; }
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;

private:
	enum class Part {
		None,
		Inside,
		Slider,
		Chip,
		Row,
	};
	struct Hit {
		Part part = Part::None;
		int index = 0;
	};

	[[nodiscard]] float64 fitScale() const;
	[[nodiscard]] QRectF panelRect() const;
	void updatePanel();
	[[nodiscard]] QRectF sliderRect() const;
	[[nodiscard]] QRectF chipRect(int index) const;
	[[nodiscard]] QRectF rowRect(int index) const;
	[[nodiscard]] Hit hitTest(QPointF point) const;
	[[nodiscard]] float64 shownSpeed() const;
	void setSpeed(float64 speed, bool animated);
	void setFromSlider(float64 x);
	void toggleRow(int index);

	QRectF _anchor;
	Fn<PlayerPalette()> _palette;
	Fn<void(float64)> _apply;
	float64 _speed = 1.;
	float64 _speedFrom = 1.;
	Ui::Animations::Simple _shown;
	Ui::Animations::Simple _speedAnimation;
	std::array<Ui::Animations::Simple, 2> _checkAnimations;
	std::array<bool, 2> _checked = { false, false };
	bool _hiding = false;
	bool _dragging = false;

};

constexpr auto kSpeedPanelWidth = 360;
constexpr auto kSpeedPanelHeight = 240;

constexpr auto kPanelSpeedMin = 0.5;
constexpr auto kPanelSpeedMax = 2.;
constexpr auto kPanelPresets = Media::Player::kMusicSpeeds;

SpeedPanel::SpeedPanel(
	not_null<QWidget*> parent,
	QRectF anchor,
	Fn<PlayerPalette()> palette,
	Fn<void(float64)> apply)
: RpWidget(parent)
, _anchor(anchor)
, _palette(std::move(palette))
, _apply(std::move(apply))
, _speed(Core::App().settings().audioPlaybackSpeed(false))
, _speedFrom(_speed) {
	_checked[0] = Extera::Bool(u"player_change_pitch"_q);
	_checked[1] = Extera::Bool(u"player_rhythm"_q);
	setGeometry(parent->rect());
	events() | rpl::on_next([=](not_null<QEvent*> event) {
		if (_dragging && (event->type() == QEvent::WindowDeactivate
				|| event->type() == QEvent::UngrabMouse)) {
			_dragging = false;
			updatePanel();
		}
	}, lifetime());
	setMouseTracking(true);
	setFocusPolicy(Qt::StrongFocus);
	show();
	raise();
	setFocus();
	_shown.start([=] { updatePanel(); }, 0., 1., crl::time(220), anim::easeOutCirc);
}

void SpeedPanel::hideAnimated() {
	if (_hiding) {
		return;
	}
	_dragging = false;
	_hiding = true;
	if (const auto parent = parentWidget()) {
		parent->setFocus();
	}
	_shown.start([=] {
		updatePanel();
		if (!_shown.animating()) {
			deleteLater();
		}
	}, _shown.value(1.), 0., crl::time(160), anim::easeOutCirc);
}

float64 SpeedPanel::fitScale() const {
	const auto margin = std::min({ S(12), width() / 8, height() / 8 });
	return std::max(0.01, std::min({
		1.,
		float64(width() - 2 * margin) / std::max(S(kSpeedPanelWidth), 1),
		float64(height() - 2 * margin) / std::max(S(kSpeedPanelHeight), 1),
	}));
}

QRectF SpeedPanel::panelRect() const {
	const auto fit = fitScale();
	const auto w = float64(S(kSpeedPanelWidth));
	const auto h = float64(S(kSpeedPanelHeight));
	const auto margin = std::min({ S(12), width() / 8, height() / 8 }) / fit;
	const auto x = std::clamp(
		_anchor.center().x() / fit - w / 2.,
		margin,
		std::max(margin, width() / fit - w - margin));
	const auto above = _anchor.top() / fit - S(8) - h;
	const auto below = _anchor.bottom() / fit + S(8);
	const auto bottom = std::max(margin, height() / fit - h - margin);
	const auto y = (above >= margin || below > bottom) ? above : below;
	return QRectF(x, std::clamp(y, margin, bottom), w, h);
}

void SpeedPanel::updatePanel() {
	const auto r = panelRect();
	const auto fit = fitScale();
	update(QRectF(r.x() * fit, r.y() * fit, r.width() * fit, r.height() * fit)
		.adjusted(-S(2), -S(2), S(2), S(4)).toAlignedRect());
}

QRectF SpeedPanel::sliderRect() const {
	const auto r = panelRect();
	return QRectF(r.x() + S(20), r.y() + S(48), r.width() - S(40), S(20));
}

QRectF SpeedPanel::chipRect(int index) const {
	const auto r = panelRect();
	const auto gap = float64(S(4));
	const auto count = int(kPanelPresets.size());
	const auto w = (r.width() - S(40) - gap * (count - 1)) / count;
	return QRectF(r.x() + S(20) + index * (w + gap), r.y() + S(83), w, S(36));
}

QRectF SpeedPanel::rowRect(int index) const {
	const auto r = panelRect();
	return QRectF(r.x() + S(8), r.y() + S(136) + index * S(44), r.width() - S(16), S(44));
}

SpeedPanel::Hit SpeedPanel::hitTest(QPointF point) const {
	point /= fitScale();
	if (sliderRect().adjusted(-S(6), -S(10), S(6), S(10)).contains(point)) {
		return { Part::Slider };
	}
	for (auto i = 0; i != int(kPanelPresets.size()); ++i) {
		if (chipRect(i).contains(point)) {
			return { Part::Chip, i };
		}
	}
	for (auto i = 0; i != 2; ++i) {
		if (rowRect(i).contains(point)) {
			return { Part::Row, i };
		}
	}
	return { panelRect().contains(point) ? Part::Inside : Part::None };
}

float64 SpeedPanel::shownSpeed() const {
	return _speedAnimation.value(_speed);
}

void SpeedPanel::setSpeed(float64 speed, bool animated) {
	speed = std::clamp(std::round(speed * 20.) / 20., kPanelSpeedMin, kPanelSpeedMax);
	if (std::abs(speed - _speed) < 0.001) {
		return;
	}
	const auto from = shownSpeed();
	_speed = speed;
	if (animated) {
		_speedAnimation.start([=] { updatePanel(); }, from, speed, crl::time(240), anim::easeOutCirc);
	} else {
		_speedAnimation.stop();
	}
	_apply(speed);
	updatePanel();
}

void SpeedPanel::setFromSlider(float64 x) {
	const auto r = sliderRect();
	const auto k = Clamp01((x / fitScale() - r.left()) / r.width());
	setSpeed(Lerp(kPanelSpeedMin, kPanelSpeedMax, k), false);
}

void SpeedPanel::toggleRow(int index) {
	_checked[index] = !_checked[index];
	const auto now = _checked[index];
	_checkAnimations[index].start(
		[=] { updatePanel(); },
		now ? 0. : 1.,
		now ? 1. : 0.,
		crl::time(200),
		anim::easeOutCirc);
	if (index == 0) {
		Extera::Config::Instance().setBool(u"player_change_pitch"_q, now);
		Media::Player::instance()->updatePlaybackSpeed();
	} else {
		Extera::Config::Instance().setBool(u"player_rhythm"_q, now);
	}
}

void SpeedPanel::mousePressEvent(QMouseEvent *e) {
	if (_hiding || e->button() != Qt::LeftButton) {
		return;
	}
	const auto hit = hitTest(QPointF(e->pos()));
	switch (hit.part) {
	case Part::None: hideAnimated(); break;
	case Part::Slider:
		_dragging = true;
		setFromSlider(e->pos().x());
		updatePanel();
		break;
	case Part::Chip: setSpeed(kPanelPresets[hit.index], true); break;
	case Part::Row: toggleRow(hit.index); break;
	default: break;
	}
}

void SpeedPanel::mouseMoveEvent(QMouseEvent *e) {
	if (_dragging && !(e->buttons() & Qt::LeftButton)) {
		_dragging = false;
		updatePanel();
	}
	if (_dragging) {
		setFromSlider(e->pos().x());
		return;
	}
	const auto part = hitTest(QPointF(e->pos())).part;
	const auto shape = (part == Part::Slider || part == Part::Chip || part == Part::Row)
		? style::cur_pointer
		: style::cur_default;
	if (cursor().shape() != shape) {
		setCursor(shape);
	}
}

void SpeedPanel::mouseReleaseEvent(QMouseEvent *e) {
	if (e->button() == Qt::LeftButton && std::exchange(_dragging, false)) {
		updatePanel();
	}
}

void SpeedPanel::keyPressEvent(QKeyEvent *e) {
	if (_hiding) {
		return;
	}
	if (e->key() == Qt::Key_Escape) {
		hideAnimated();
	} else if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Down) {
		setSpeed(_speed - 0.05, true);
	} else if (e->key() == Qt::Key_Right || e->key() == Qt::Key_Up) {
		setSpeed(_speed + 0.05, true);
	} else {
		RpWidget::keyPressEvent(e);
	}
}

void SpeedPanel::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto shown = _shown.value(_hiding ? 0. : 1.);
	if (shown <= 0.) {
		return;
	}
	const auto c = _palette();
	const auto r = panelRect();
	const auto fit = fitScale();
	p.scale(fit, fit);
	const auto above = (r.bottom() * fit <= _anchor.top());
	const auto origin = QPointF(
		std::clamp(_anchor.center().x() / fit, r.left(), r.right()),
		above ? r.bottom() : r.top());
	const auto scale = 0.85 + 0.15 * shown;
	p.setOpacity(shown);
	p.translate(origin);
	p.scale(scale, scale);
	p.translate(-origin);

	const auto corner = D(26.);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0, 0, 0, 22));
	p.drawRoundedRect(r.translated(0., D(2.)), corner, corner);
	p.setBrush(Mix(Mix(c.surface, c.tonal, 0.40), c.text, 0.035));
	p.drawRoundedRect(r, corner, corner);

	const auto speed = shownSpeed();
	const auto pad = float64(S(20));
	p.setFont(Font(15, false));
	p.setPen(c.textSecondary);
	p.drawText(QRectF(r.x() + pad, r.y() + S(9), r.width() / 2., S(28)), Qt::AlignLeft | Qt::AlignVCenter, Tr("Скорость", "Speed"));
	p.setFont(Font(21, true));
	p.setPen(c.text);
	p.drawText(QRectF(r.x() + r.width() / 2., r.y() + S(8), r.width() / 2. - pad, S(30)), Qt::AlignRight | Qt::AlignVCenter, QString::number(speed, 'f', 2) + QChar(0x00D7));

	const auto slider = sliderRect();
	const auto k = Clamp01((speed - kPanelSpeedMin) / (kPanelSpeedMax - kPanelSpeedMin));
	const auto trackHeight = D(14.);
	const auto y = slider.center().y();
	const auto handle = D(4.);
	const auto x = slider.x() + k * slider.width();
	const auto gap = handle / 2. + D(5.);
	p.setPen(Qt::NoPen);
	const auto drawTrack = [&](float64 left, float64 right, QColor color) {
		if (right <= left) {
			return;
		}
		const auto radius = std::min(trackHeight, right - left) / 2.;
		p.setBrush(color);
		p.drawRoundedRect(QRectF(left, y - trackHeight / 2., right - left, trackHeight),
			radius, radius);
	};
	drawTrack(slider.left(), x - gap, c.accent);
	drawTrack(x + gap, slider.right(), c.track);
	if (slider.right() - x > gap + D(10.)) {
		p.setBrush(c.accent);
		p.drawEllipse(QPointF(slider.right() - D(7.), y), D(2.), D(2.));
	}
	if (_dragging) {
		p.setBrush(Alpha(c.accent, 0.13));
		p.drawEllipse(QPointF(x, y), D(19.), D(19.));
	}
	const auto thumbHeight = _dragging ? D(36.) : D(30.);
	p.setBrush(c.accent);
	p.drawRoundedRect(QRectF(x - handle / 2., y - thumbHeight / 2., handle, thumbHeight),
		handle / 2., handle / 2.);

	p.setFont(Font(14, true));
	for (auto i = 0; i != int(kPanelPresets.size()); ++i) {
		const auto chip = chipRect(i);
		const auto on = std::abs(_speed - kPanelPresets[i]) < 0.001;
		p.setPen(Qt::NoPen);
		p.setBrush(on ? c.accent : c.tonal);
		const auto radius = on ? chip.height() / 2. : D(10.);
		p.drawRoundedRect(chip, radius, radius);
		p.setPen(on ? c.onAccent : c.onTonal);
		p.drawText(chip, Qt::AlignCenter, QString::number(kPanelPresets[i], 'g', 2) + QChar(0x00D7));
	}
	p.setPen(Qt::NoPen);
	p.setBrush(Alpha(c.textSecondary, 0.2));
	p.drawRect(QRectF(r.x() + S(16), r.y() + S(129), r.width() - S(32), D(1.)));

	const auto labels = std::array<QString, 2>{
		Tr("Менять тон", "Change pitch"),
		Tr("Фон в такт музыке", "Background to the beat"),
	};
	p.setFont(Font(15, false));
	for (auto i = 0; i != 2; ++i) {
		const auto row = rowRect(i);
		const auto value = _checkAnimations[i].value(_checked[i] ? 1. : 0.);
		const auto track = QRectF(row.right() - S(58), row.center().y() - D(13.), D(46.), D(26.));
		const auto labelRect = row.adjusted(S(12), 0, -S(70), 0);
		p.setPen(c.text);
		p.drawText(labelRect, Qt::AlignLeft | Qt::AlignVCenter,
			p.fontMetrics().elidedText(labels[i], Qt::ElideRight, int(labelRect.width())));
		p.setPen(Qt::NoPen);
		p.setBrush(Mix(c.track, c.accent, value));
		p.drawRoundedRect(track, track.height() / 2., track.height() / 2.);
		const auto radius = D(8.) + value * D(2.);
		const auto center = QPointF(track.left() + D(13.) + value * D(20.), track.center().y());
		p.setBrush(Mix(c.textSecondary, c.onAccent, value));
		p.drawEllipse(center, radius, radius);
	}
}


// The OpenGL and QRhi variants use the same 16 vec4s and the same fragment shader.
struct BackdropState {
	QVector4D viewport;
	QVector4D background;
	QVector4D accent;
	QVector4D tonal;
	QVector4D cover;
	std::array<QVector4D, 4> glow;
	std::array<QVector4D, 4> orbit;
	std::array<QVector4D, 3> live;
};
static_assert(sizeof(BackdropState) == 16 * 4 * sizeof(float));

[[nodiscard]] QColor BackdropColor(const QVector4D &color) {
	return QColor::fromRgbF(color.x(), color.y(), color.z());
}

constexpr auto kGradientStep = 8;

#ifdef Q_OS_WIN
// TitleControls stores a pointer to this style, so it lives on the title
// widget rather than on the player overlay.
class PlayerCaptionStyle final : public QObject {
public:
	PlayerCaptionStyle(
			Ui::Platform::TitleWidget *title,
			const style::WindowTitle *original)
	: QObject(title)
	, original(original)
	, value(*original) {
		// Keep the window background under the tint through both fades.
		value.fg = value.fgActive = foreground.color();
	}

	void setInk(QColor ink) {
		foreground.update(ink);
		palette = *style::main_palette::get();
		for (const auto key : { "titleButtonBg", "titleButtonBgActive",
				"titleButtonCloseBg", "titleButtonCloseBgActive" }) {
			palette.setColor(QLatin1String(key), Qt::transparent);
		}
		for (const auto key : { "titleButtonFg", "titleButtonFgActive",
				"titleButtonCloseFg", "titleButtonCloseFgActive" }) {
			palette.setColor(QLatin1String(key), ink);
		}
		// Assignment copies colors but leaves a new palette uninitialized.
		palette.finalize();
		value.minimize.icon = original->minimize.icon.withPalette(palette);
		value.minimizeIconActive = original->minimizeIconActive.withPalette(palette);
		value.maximize.icon = original->maximize.icon.withPalette(palette);
		value.maximizeIconActive = original->maximizeIconActive.withPalette(palette);
		value.restoreIcon = original->restoreIcon.withPalette(palette);
		value.restoreIconActive = original->restoreIconActive.withPalette(palette);
		value.close.icon = original->close.icon.withPalette(palette);
		value.closeIconActive = original->closeIconActive.withPalette(palette);
	}

	const style::WindowTitle *original;
	style::owned_color foreground{ Qt::transparent };
	style::palette palette;
	style::WindowTitle value;
};

void PaintBackdropBase(QImage &samples, const BackdropState &s);
void PaintBackdropMotion(QImage &samples, const BackdropState &s);
#endif

class BackdropRenderer final
	: public Ui::GL::Renderer
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
	, public Ui::Rhi::Renderer
#endif
{
public:
	BackdropRenderer(
		Fn<BackdropState(QSize)> state,
		Fn<void(QPainter&)> paintCpu,
		Fn<void()> fallback)
	: _state(std::move(state))
	, _paintCpu(std::move(paintCpu))
	, _fallback(std::move(fallback)) {
	}

	void init(QOpenGLFunctions &f) override {
		auto file = QFile(u":/gui/art/extera/player/backdrop.frag"_q);
		if (!file.open(QIODevice::ReadOnly)
			|| !file.readLine().startsWith("#version")) {
			_fallback();
			return;
		}
		_buffer.emplace();
		_buffer->setUsagePattern(QOpenGLBuffer::StaticDraw);
		if (!_buffer->create() || !_buffer->bind()) {
			_fallback();
			return;
		}
		constexpr auto vertices = std::array<GLfloat, 8>{
			-1.f, -1.f, 1.f, -1.f, -1.f, 1.f, 1.f, 1.f,
		};
		_buffer->allocate(vertices.data(), int(sizeof(vertices)));
		_program.emplace();
		Ui::GL::LinkProgram(
			&*_program,
			Ui::GL::VertexShader({}),
			Ui::GL::FragmentShader({ Ui::GL::ShaderPart{
				.header = QString::fromUtf8(file.readAll()),
				.body = u"result = backdrop(vec2(gl_FragCoord.x, field[0].y - gl_FragCoord.y) / field[0].xy);"_q,
			} }));
		if (!_program->isLinked()
			|| (_position = _program->attributeLocation("position")) < 0
			|| (_fields = _program->uniformLocation("field[0]")) < 0) {
			_fallback();
		}
	}

	void deinit(QOpenGLFunctions *f) override {
		_program = std::nullopt;
		_buffer = std::nullopt;
		_position = _fields = -1;
	}

	void paint(
			not_null<QOpenGLWidget*> widget,
			QOpenGLFunctions &f) override {
		const auto size = widget->size() * widget->devicePixelRatioF();
		const auto state = _state(size);
		if (_position < 0 || _fields < 0) {
			const auto &c = state.background;
			f.glClearColor(c.x(), c.y(), c.z(), 1.f);
			f.glClear(GL_COLOR_BUFFER_BIT);
			return;
		}
		f.glViewport(0, 0, size.width(), size.height());
		_program->bind();
		const auto fields = std::bit_cast<std::array<QVector4D, 16>>(state);
		_program->setUniformValueArray(_fields, fields.data(), int(fields.size()));
		_buffer->bind();
		f.glVertexAttribPointer(
			_position,
			2,
			GL_FLOAT,
			GL_FALSE,
			2 * sizeof(GLfloat),
			nullptr);
		f.glEnableVertexAttribArray(_position);
		f.glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		f.glDisableVertexAttribArray(_position);
	}

	void paintFallback(
			QPainter &p,
			const QRegion &clip,
			Ui::GL::Backend backend) override {
		_paintCpu(p);
	}

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
	void initialize(
		QRhi *rhi,
		QRhiRenderTarget *target,
		QRhiCommandBuffer *cb) override;
	void render(
		QRhi *rhi,
		QRhiRenderTarget *target,
		QRhiCommandBuffer *cb) override;
	void releaseResources() override;
#endif

private:
	Fn<BackdropState(QSize)> _state;
	Fn<void(QPainter&)> _paintCpu;
	Fn<void()> _fallback;
	std::optional<QOpenGLShaderProgram> _program;
	std::optional<QOpenGLBuffer> _buffer;
	int _position = -1;
	int _fields = -1;
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
	QRhi *_rhi = nullptr;
	std::unique_ptr<QRhiBuffer> _vertices;
	std::unique_ptr<QRhiBuffer> _params;
	std::unique_ptr<QRhiShaderResourceBindings> _bindings;
	std::unique_ptr<QRhiRenderPassDescriptor> _pass;
	std::unique_ptr<QRhiGraphicsPipeline> _pipeline;
#endif

};

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0) && !defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
void BackdropRenderer::initialize(
		QRhi *rhi,
		QRhiRenderTarget *target,
		QRhiCommandBuffer *cb) {
	if (_pipeline && _rhi == rhi
		&& _pipeline->sampleCount() == target->sampleCount()
		&& _pass->isCompatible(target->renderPassDescriptor())) {
		return;
	}
	releaseResources();
	const auto vertex = Ui::Rhi::ShaderFromFile(u":/shaders/passthrough.vert.qsb"_q);
	const auto fragment = Ui::Rhi::ShaderFromFile(u":/shaders/player_backdrop.frag.qsb"_q);
	const auto top = rhi->isYUpInNDC() ? 1.f : -1.f;
	const auto quad = std::array<float, 16>{
		-1.f, top, 0.f, 0.f, 1.f, top, 1.f, 0.f,
		-1.f, -top, 0.f, 1.f, 1.f, -top, 1.f, 1.f,
	};
	_vertices.reset(rhi->newBuffer(
		QRhiBuffer::Immutable,
		QRhiBuffer::VertexBuffer,
		sizeof(quad)));
	_params.reset(rhi->newBuffer(
		QRhiBuffer::Dynamic,
		QRhiBuffer::UniformBuffer,
		sizeof(BackdropState)));
	if (!vertex.isValid() || !fragment.isValid()
		|| !_vertices->create() || !_params->create()) {
		_fallback();
		return;
	}
	_bindings.reset(rhi->newShaderResourceBindings());
	_bindings->setBindings({
		QRhiShaderResourceBinding::uniformBuffer(
			0,
			QRhiShaderResourceBinding::FragmentStage,
			_params.get()),
	});
	if (!_bindings->create()) {
		_fallback();
		return;
	}
	auto layout = QRhiVertexInputLayout();
	layout.setBindings({ { 4 * sizeof(float) } });
	layout.setAttributes({
		{ 0, 0, QRhiVertexInputAttribute::Float2, 0 },
		{ 0, 1, QRhiVertexInputAttribute::Float2, 2 * sizeof(float) },
	});
	_pipeline.reset(rhi->newGraphicsPipeline());
	_pipeline->setShaderStages({
		{ QRhiShaderStage::Vertex, vertex },
		{ QRhiShaderStage::Fragment, fragment },
	});
	_pipeline->setVertexInputLayout(layout);
	_pipeline->setTopology(QRhiGraphicsPipeline::TriangleStrip);
	_pipeline->setSampleCount(target->sampleCount());
	_pipeline->setShaderResourceBindings(_bindings.get());
	_pass.reset(target->renderPassDescriptor()->newCompatibleRenderPassDescriptor());
	_pipeline->setRenderPassDescriptor(_pass.get());
	if (!_pipeline->create()) {
		_pipeline.reset();
		_fallback();
		return;
	}
	_rhi = rhi;
	const auto updates = rhi->nextResourceUpdateBatch();
	updates->uploadStaticBuffer(_vertices.get(), quad.data());
	cb->resourceUpdate(updates);
}

void BackdropRenderer::render(
		QRhi *rhi,
		QRhiRenderTarget *target,
		QRhiCommandBuffer *cb) {
	const auto size = target->pixelSize();
	const auto state = _state(size);
	if (!_pipeline) {
		cb->beginPass(target, BackdropColor(state.background), { 1.f, 0 });
		cb->endPass();
		return;
	}
	const auto updates = rhi->nextResourceUpdateBatch();
	updates->updateDynamicBuffer(_params.get(), 0, sizeof(state), &state);
	cb->beginPass(target, BackdropColor(state.background), { 1.f, 0 }, updates);
	cb->setGraphicsPipeline(_pipeline.get());
	cb->setShaderResources(_bindings.get());
	cb->setViewport({ 0, 0, float(size.width()), float(size.height()) });
	const auto input = QRhiCommandBuffer::VertexInput(_vertices.get(), 0);
	cb->setVertexInput(0, 1, &input);
	cb->draw(4);
	cb->endPass();
}

void BackdropRenderer::releaseResources() {
	_pipeline.reset();
	_pass.reset();
	_bindings.reset();
	_params.reset();
	_vertices.reset();
	_rhi = nullptr;
}
#endif

enum class Id {
	None,
	Collapse,
	More,
	Profile,
	Seek,
	Duration,
	Shuffle,
	Repeat,
	Previous,
	Play,
	Next,
	Speed,
	Lyrics,
	Queue,
	Cover,
	LyricsArea,
	QueueSearch,
	QueueSort,
	QueueRow,
	Count,
};
constexpr auto kIds = int(Id::Count);

enum class LyricsState {
	Loading,
	Ready,
	NotFound,
	Offline,
};

class Screen final : public Ui::RpWidget {
public:
	Screen(
		not_null<Ui::RpWidget*> parent,
		not_null<Window::SessionController*> controller,
		const Media::Player::TrackState &initial);
	~Screen() override;

	void stackBelow(not_null<QWidget*> widget) {
		if (widget->parentWidget() == parentWidget()) {
			widget->stackUnder(_backdrop ? _backdrop.get() : this);
		}
	}

	void close();
	void finishClose();
	[[nodiscard]] bool activate(not_null<Window::SessionController*> controller);
	bool focusPlayer();

protected:
	// All controls are painted here. Tab must not enter the chat underneath.
	bool focusNextPrevChild(bool) override { return true; }
	void paintEvent(QPaintEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;
	void mouseMoveEvent(QMouseEvent *e) override;
	void mouseReleaseEvent(QMouseEvent *e) override;
	void wheelEvent(QWheelEvent *e) override;
	void keyPressEvent(QKeyEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void showEvent(QShowEvent *e) override;
	void hideEvent(QHideEvent *e) override;

private:
	struct Geometry {
		bool landscape = false;
		int contentLeft = 0;
		int contentTop = 0;
		int contentWidth = 0;
		int paneLeft = 0;
		int paneWidth = 0;
		int stageLeft = 0;
		int stageWidth = 0;
		int stageTop = 0;
		int stageBottom = 0;
		int headerBottom = 0;
		int toolbarTop = 0;
		int transportTop = 0;
		int timesTop = 0;
		int lineCenter = 0;
		int titleTop = 0;
		int textWidth = 0;
		float64 coverLeft = 0.;
		float64 coverTop = 0.;
		float64 coverSize = 0.;
		int compactCoverSize = 0;
	};

	void computeGeometry();
	void applyState(const Media::Player::TrackState &state);
	void loadTrack(const AudioMsgId &id);
	void loadLyrics();
	void cancelGesture();
	void setCover(const PlayerCover &cover);
	void updateCoverColors();
	void refreshQueue();
	void showTransition();
	void setTransitionOpacity(float64 value);
	void paintContent(QPainter &p, const QRegion &region);
	void bindParent(not_null<Ui::RpWidget*> parent);
	void restoreFocus();
	void switchWindow();
	[[nodiscard]] Ui::RpWindow *playerWindow() const;
	void createTitleTint();
	void paintTitleBackground(QPainter &p, QRect rect);
	void noteActivity();
	void setControlsHidden(bool hidden);
	void checkIdle();
	bool eventFilter(QObject *watched, QEvent *event) override;
#ifdef Q_OS_WIN
	void updateCaptionStyle();
	void restoreCaptionStyle();
	void captureCaptionEdge(const BackdropState &state);
#endif
	void setMode(int mode);
	void updateLyricIndex(bool animated);
	void updateControlTargets();
	void ensureFrames();
	bool frame(crl::time now);
	void pressed(Id id, QPoint point);
	void released(Id id, QPoint point, bool inside);
	void click(Id id);
	void longPress(Id id);
	void showMoreMenu();
	void showOrderMenu();
	void showRepeatMenu();
	void showSpeedMenu();
	void toggleSaved();
	void seekToProgress(float64 progress);
	void startRewind(int direction);
	void stopRewind();
	void applySeek(float64 progress);
	void layoutLyrics(int width);
	[[nodiscard]] Image *thumbnailFor(not_null<DocumentData*> document, FullMsgId id);
	[[nodiscard]] HistoryItem *currentItem() const;
	[[nodiscard]] bool saved() const;
	[[nodiscard]] Id hitTest(QPoint point) const;
	[[nodiscard]] QRectF rectOf(Id id) const;
	[[nodiscard]] QRectF queueRectOf(Id id) const;
	[[nodiscard]] QRectF controlRect(int index) const;
	[[nodiscard]] QRectF stageRect() const;
	[[nodiscard]] QRectF seekRect() const;
	[[nodiscard]] QRect progressRect() const;
	[[nodiscard]] QRectF coverRect() const;
	[[nodiscard]] QRect coverBounds() const;
	void updateControl(Id id);
	[[nodiscard]] float64 seekProgressAt(float64 x) const;
	[[nodiscard]] int queueRowAt(QPoint point) const;
	[[nodiscard]] float64 queueOrigin(QRectF area, int count) const;
	void clampQueueScroll();
	[[nodiscard]] QRectF queueThumb() const;
	void dragQueue(float64 y);
	[[nodiscard]] const std::vector<int> &filteredQueue() const;
	[[nodiscard]] int lyricLineAt(QPoint point) const;
	[[nodiscard]] PlayerPalette pal() const;
	[[nodiscard]] crl::time shownPosition() const;

	void createBackdrop(bool forceRaster = false);
	void updateBackdrop(bool baseChanged = true);
	void stepRhythm();
	void paintBackdropCpu(QPainter &p);
	[[nodiscard]] BackdropState backdropState(QSize pixelSize);
	[[nodiscard]] bool rhythmActive() const;
	[[nodiscard]] bool liveActive() const;
	void paintHeader(QPainter &p, const PlayerPalette &c);
	void paintCover(QPainter &p, const PlayerPalette &c);
	void paintInfo(QPainter &p, const PlayerPalette &c);
	void paintSeek(QPainter &p, const PlayerPalette &c);
	void paintTransport(QPainter &p, const PlayerPalette &c);
	void paintToolbar(QPainter &p, const PlayerPalette &c);
	void paintLyrics(QPainter &p, const PlayerPalette &c, float64 alpha, const QRegion &dirty);
	void paintQueueRows(QPainter &p, const PlayerPalette &c, const QRegion &dirty);
	void paintQueue(
		QPainter &p,
		const PlayerPalette &c,
		float64 alpha,
		const QRegion &dirty);
	void paintButtonShape(
		QPainter &p,
		Id id,
		QRectF bounds,
		QColor content,
		QColor container,
		QColor selectedContainer,
		bool alwaysContainer,
		float64 pressedRadius,
		float64 selectedRadius,
		int innerSide = 0,
		float64 innerRadius = 0.);

	const not_null<Window::SessionController*> _controller;
	const QPointer<Ui::RpWidget> _mainParent;
	QPointer<Ui::RpWindow> _detached;
	rpl::lifetime _parentLifetime;
	std::unique_ptr<Ui::LayerManager> _layers;
	base::Timer _idleTimer;
	crl::time _lastInput = 0;
	bool _hideWhenIdle = false;
	bool _controlsHidden = false;
	Ui::Animations::Simple _headerAnimation;
	base::unique_qptr<Ui::RpWidget> _titleCurtain;
	Geometry _g;

	PlayerPalette _from;
	PlayerPalette _to;
	Ui::Animations::Simple _colorAnimation;
	Ui::Animations::Simple _showAnimation;
	float64 _transitionOpacity = 0.;
	base::unique_qptr<Ui::RpWidget> _titleTint;
#ifdef Q_OS_WIN
	QPointer<PlayerCaptionStyle> _captionStyle;
	QImage _captionEdge;
#endif
	QPixmap _transition;
	base::unique_qptr<Ui::RpWidget> _transitionLayer;
	Ui::Animations::Basic _frames;
	bool _shown = false;
	bool _closing = false;
	crl::time _lastFrame = 0;

	std::array<Spring, kIds> _press;
	std::array<Spring, kIds> _selectShape;
	std::array<Spring, kIds> _selectContainer;
	std::array<Spring, 3> _widths;
	std::array<Spring, 3> _radii;
	Spring _mode;
	Spring _panelShift;
	void updatePanelSide();
	Spring _lyricsAlpha;
	Spring _queueAlpha;
	Spring _pause;
	Spring _amplitude;
	Spring _handle;
	Spring _bubble;
	Spring _lyricScroll;
	Spring _queueScroll;
	float64 _queueGrab = -1.;
	Spring _drag;
	Spring _playIcon;
	float64 _wavePhase = 0.;
	std::unique_ptr<Lottie::Icon> _prevIcon;
	std::unique_ptr<Lottie::Icon> _nextIcon;
	// Keep nearby rows warm without retaining every track scrolled past.
	QCache<quint64, std::shared_ptr<Data::DocumentMedia>> _thumbs{ 96 };
	crl::time _lastSeekApplied = 0;
	bool _wasPlayingOnRewind = false;
	std::vector<std::unique_ptr<QTextLayout>> _layouts;
	std::vector<float64> _layoutTop;
	std::vector<float64> _layoutHeight;
	int _layoutWidth = 0;
	std::vector<LyricRow> _lyricRows;
	int _lyricRowsIndex = -1;
	float64 _lyricRowsRatio = 0.;
	bool _lyricRowsGlow = false;
	bool _layoutGoogleSans = false;
	bool _raster = false;
	bool _backgroundDirty = true;
	std::optional<BackdropState> _lastBackdrop;
	QRgb _coverSeed = 0;
	QImage _background;
	bool _baseDirty = true;
	QImage _baseSamples;
	QImage _samples;
	base::unique_qptr<QWidget> _backdrop;
	QPixmap _coverScaled;
	int _coverScaledSize = 0;
	QPixmap _coverRounded;
	QRectF _roundedRect;
	float64 _roundedRadius = 0.;
	crl::time _positionAt = 0;
	crl::time _rhythmLast = 0;
	float64 _rasterCost = 0.;
	int _rasterSkip = 0;
	int _rasterStride = 1;
	float64 _rhythmAngle = 0.;
	float64 _presence = 0.;
	float64 _energy = 0.;
	float64 _bass = 0.;
	float64 _mid = 0.;
	float64 _high = 0.;
	float64 _pulse = 0.;
	float64 _impact = 0.;
	float64 _drop = 0.;
	float64 _surge = 0.;
	float64 _bloom = 0.;
	float64 _colorShift = 0.;
	int _colorTarget = 0;
	float64 _bpm = 0.;
	float64 _intensity = 0.5;
	float64 _targetIntensity = 0.5;
	float64 _spin = 0.;
	Rhythm::State _rhythmState;
	float64 _layoutTotal = 0.;

	AudioMsgId _id;
	QString _title;
	QString _artist;
	QString _source;
	QPixmap _coverPix;
	bool _hasCover = false;
	bool _coverLoading = false;
	quint64 _coverRequest = 0;
	crl::time _position = 0;
	crl::time _length = 0;
	bool _playing = false;
	float64 _lastSpeed = 1.;
	bool _loading = false;
	bool _showRemaining = false;
	int _modeValue = 0;

	bool _seeking = false;
	float64 _seekValue = 0.;
	int _rewindDirection = 0;
	int _rewindCount = 0;
	float64 _rewindProgress = 0.;
	crl::time _rewindStarted = 0;
	crl::time _rewindLast = 0;
	base::Timer _rewindTimer;
	base::Timer _holdTimer;
	bool _holding = false;

	std::unique_ptr<LyricsLoader> _lyricsLoader;
	std::vector<LyricLine> _lyrics;
	LyricsState _lyricsState = LyricsState::Loading;
	int _lyricIndex = -1;
	crl::time _fadeUntil = 0;
	bool _levelsDirty = true;
	std::vector<float64> _lineLevel;
	base::Timer _manualScrollHold;
	float64 _lyricsContentHeight = 0.;
	std::vector<std::pair<int, QRectF>> _lineRects;

	Media::Player::Instance::PlaylistView _queue;
	QString _search;
	bool _reversed = false;
	mutable std::vector<int> _queueRows;
	mutable std::optional<QString> _rowsSearch;
	mutable bool _rowsReversed = false;
	QRectF _equalizerRect;
	QColor _equalizerInk;
	QPixmap _queueLayer;
	std::vector<std::shared_ptr<Data::DocumentMedia>> _waitingForThumbs;

	base::unique_qptr<Ui::PopupMenu> _menu;
	QPointer<SpeedPanel> _speedPanel;
	QPointer<QWidget> _previousFocus;
	Id _down = Id::None;
	QPoint _downPoint;
	float64 _dragStartX = 0.;
	bool _dragging = false;
	FullMsgId _downItem;

};

Media::Player::TrackState CurrentSongState() {
	const auto player = Media::Player::instance();
	const auto type = AudioMsgId::Type::Song;
	auto state = player->getState(type);
	if (!state.id.audio()) {
		// During buffering there may be a current song but no stream yet.
		state.id = player->current(type);
	}
	return state;
}

Screen::Screen(
	not_null<Ui::RpWidget*> parent,
	not_null<Window::SessionController*> controller,
	const Media::Player::TrackState &initial)
: RpWidget(parent)
, _controller(controller)
, _mainParent(parent.get())
, _rewindTimer([=] {
	const auto now = crl::now();
	const auto dt = now - _rewindLast;
	_rewindLast = now;
	if (_rewindDirection == 0 || _length <= 0) {
		return;
	}
	const auto elapsed = now - _rewindStarted;
	_rewindCount = (elapsed > 4000) ? 3 : (elapsed > 2000) ? 2 : 1;
	const auto multiplier = (_rewindDirection < 0)
		? ((_rewindCount <= 1) ? 3. : (_rewindCount == 2) ? 6. : 12.)
		: ((_rewindCount <= 1) ? 4. : (_rewindCount == 2) ? 7. : 13.);
	_rewindProgress = Clamp01(_rewindProgress
		+ _rewindDirection * (dt * multiplier) / float64(_length));
	_seekValue = _rewindProgress;
	if (now - _lastSeekApplied > 250) {
		applySeek(_rewindProgress);
	}
	update(progressRect());
})
, _holdTimer([=] {
	if (_down == Id::Previous || _down == Id::Next) {
		_holding = true;
		startRewind((_down == Id::Previous) ? -1 : 1);
	} else if (_down == Id::Shuffle
		|| _down == Id::Repeat
		|| _down == Id::Speed) {
		_holding = true;
		longPress(_down);
	}
}) {
	for (auto i = 0; i != kIds; ++i) {
		_press[i].setup(0.6, 800., 0.002);
		_selectShape[i].setup(0.6, 800., 0.002);
		_selectContainer[i].setup(1., 1600., 0.002);
	}
	for (auto i = 0; i != 3; ++i) {
		_widths[i].setup(0.6, 800., 0.1);
		_radii[i].setup(0.6, 800., 0.1);
	}
	_mode.setup(0.95, 240., 0.002);
	_panelShift.setup(1., 220., 0.0005);
	_lyricsAlpha.setup(1., 1600., 0.002);
	_queueAlpha.setup(1., 1600., 0.002);
	_pause.setup(0.8, 380., 0.0005);
	_pause.jump(1.);
	_amplitude.setup(1., 260., 0.01);
	_handle.setup(0.6, 800., 0.01);
	_handle.jump(D(4.));
	_bubble.setup(0.6, 800., 0.01);
	_lyricScroll.setup(1., 125., 0.05);
	_queueScroll.setup(1., 460., 0.08);
	_drag.setup(0.8, 380., 0.5);
	_playIcon.setup(1., 700., 0.002);
	const auto skipIcon = [&] {
		return std::make_unique<Lottie::Icon>(Lottie::IconDescriptor{
			.path = u":/gui/art/extera/player/player_prev.json"_q,
			.color = &st::windowFg,
			.sizeOverride = QSize(S(20), S(20)),
			.colorizeUsingAlpha = true,
		});
	};
	_prevIcon = skipIcon();
	_nextIcon = skipIcon();
	_controller->session().downloaderTaskFinished(
	) | rpl::on_next([=] {
		// File downloads do not change the playlist's searchable metadata.
		// Only invalidate a cached page if one of its missing covers arrived.
		if (_modeValue != 2 || _queueLayer.isNull()) {
			return;
		}
		for (const auto &media : _waitingForThumbs) {
			if (media->thumbnail()) {
				_queueLayer = QPixmap();
				update(stageRect().toAlignedRect());
				break;
			}
		}
	}, lifetime());

	_from = _to = MakePalette(DefaultPlayerSeed(), PlayerLightTheme());
	rpl::merge(
		Extera::Config::Instance().boolChanges(u"weak_device_mode"_q) | rpl::to_empty,
		Extera::Config::Instance().boolChanges(u"player_live_gradient"_q) | rpl::to_empty,
		Extera::Config::Instance().boolChanges(u"player_rhythm"_q) | rpl::to_empty
	) | rpl::on_next([=] {
		updateBackdrop();
		ensureFrames();
		update();
	}, lifetime());

	setFocusPolicy(Qt::StrongFocus);
	setMouseTracking(true);

	Extera::Config::Instance().changes() | rpl::on_next([=](const QString &key) {
		if (key == u"player_cover_color"_q) {
			updateCoverColors();
		}
		if (key == u"player_line_progress"_q || key == u"player_lyrics_glow_strength"_q) {
			update(stageRect().toAlignedRect());
		}
		if (key == u"player_lyrics"_q && _id.audio() && _lyricsLoader) {
			loadLyrics();
			update();
		}
		if (key == u"player_google_sans"_q || key == u"player_font"_q) {
			_queueLayer = QPixmap();
			_layoutWidth = 0;
			_lyricRowsIndex = -1;
			update();
		}
		if (key == u"player_lyrics_left"_q || key == u"player_queue_right"_q) {
			updatePanelSide();
			ensureFrames();
		}
	}, lifetime());

	Extera::Config::Instance().boolChanges(u"player_lyrics_soft_glow"_q)
	| rpl::on_next([=](bool enabled) {
		if (!enabled) {
			_lyricRows.clear();
			_lyricRowsIndex = -1;
		}
		update();
	}, lifetime());

	Extera::Config::Instance().boolChanges(u"player_lyrics_google_sans"_q)
	| rpl::on_next([=](bool) {
		update();
	}, lifetime());

	// End the reading hold even if playback is paused and no frames run.
	_manualScrollHold.setCallback([=] {
		if (_shown && !_closing && _modeValue == 1) {
			update(stageRect().toAlignedRect());
		}
	});

	events() | rpl::on_next([=](not_null<QEvent*> event) {
		if ((event->type() == QEvent::WindowDeactivate
				|| event->type() == QEvent::UngrabMouse)
				&& (_down != Id::None || _queueGrab >= 0.)) {
			cancelGesture();
			ensureFrames();
		}
	}, lifetime());

	_frames.init([=](crl::time now) {
		return frame(now);
	});

	_lyricsLoader = std::make_unique<LyricsLoader>([=](
			std::vector<LyricLine> lines) {
		_lyrics = std::move(lines);
		_lineRects.clear();
		_layouts.clear();
		_layoutWidth = 0;
		_lyricsState = _lyrics.empty()
			? LyricsState::NotFound
			: LyricsState::Ready;
		_fadeUntil = 0;
		_levelsDirty = true;
		_lyricIndex = -1;
		updateLyricIndex(false);
		ensureFrames();
		update();
	});

	_idleTimer.setCallback([=] { checkIdle(); });
	bindParent(parent);
	Extera::Config::Instance().boolChanges(u"player_hide_controls"_q)
		| rpl::on_next([=](bool enabled) {
			_hideWhenIdle = enabled;
			if (enabled && _shown) {
				qApp->installEventFilter(this);
				noteActivity();
			} else {
				qApp->removeEventFilter(this);
				_idleTimer.cancel();
				setControlsHidden(false);
			}
		}, lifetime());
	// The body survives account switches. Destroy either player before
	// the old controller and its session data become unavailable.
	_controller->window().sessionControllerValue()
		| rpl::skip(1)
		| rpl::on_next([=] {
			if (const auto host = _detached.data()) {
				delete host;
			} else {
				delete this;
			}
		}, lifetime());
	Core::App().passcodeLockChanges() | rpl::on_next([=](bool locked) {
		if (locked) {
			_showAnimation.stop();
			finishClose();
		}
	}, lifetime());

	const auto instance = Media::Player::instance();
	instance->updatedNotifier(
	) | rpl::on_next([=](const Media::Player::TrackState &state) {
		if (state.id.type() == AudioMsgId::Type::Song && state.id.audio()) {
			applyState(state);
		}
	}, lifetime());
	instance->trackChanged(
	) | rpl::on_next([=](AudioMsgId::Type type) {
		if (type == AudioMsgId::Type::Song) {
			applyState(CurrentSongState());
		}
	}, lifetime());
	// A stop alone can precede a track change. The mini player's close
	// request is explicit even while the last song is still current.
	instance->closePlayerRequests() | rpl::on_next([=] {
		close();
	}, lifetime());
	instance->stops(
		AudioMsgId::Type::Song
	) | rpl::on_next([=] {
		if (!Media::Player::instance()->current(AudioMsgId::Type::Song)) {
			close();
		}
	}, lifetime());
	instance->playlistChanges(
		AudioMsgId::Type::Song
	) | rpl::on_next([=] {
		refreshQueue();
		update(0, 0, width(), _g.headerBottom);
		if (_queueAlpha.value > 0.01) {
			update(stageRect().toAlignedRect());
		}
	}, lifetime());
	rpl::merge(
		Core::App().settings().playerOrderModeValue() | rpl::to_empty,
		Core::App().settings().playerRepeatModeValue() | rpl::to_empty
	) | rpl::on_next([=] {
		const auto &settings = Core::App().settings();
		_selectShape[int(Id::Shuffle)].to(
			(settings.playerOrderMode() != Media::OrderMode::Default)
				? 1. : 0.);
		_selectContainer[int(Id::Shuffle)].to(
			_selectShape[int(Id::Shuffle)].target);
		_selectShape[int(Id::Repeat)].to(
			(settings.playerRepeatMode() != Media::RepeatMode::None)
				? 1. : 0.);
		_selectContainer[int(Id::Repeat)].to(
			_selectShape[int(Id::Repeat)].target);
		ensureFrames();
		updateControl(Id::Shuffle);
		updateControl(Id::Repeat);
	}, lifetime());

	applyState(initial);
	for (auto &spring : _selectShape) {
		spring.jump(spring.target);
	}
	for (auto &spring : _selectContainer) {
		spring.jump(spring.target);
	}
	updateControlTargets();
	for (auto i = 0; i != 3; ++i) {
		_widths[i].jump(_widths[i].target);
		_radii[i].jump(_radii[i].target);
	}
	_amplitude.jump(_amplitude.target);
	_pause.jump(_pause.target);
	_playIcon.jump(_playIcon.target);

	if (const auto saved = Extera::Int(u"player_mode"_q); saved == 1 || saved == 2) {
		setMode(saved);
		_mode.jump(_mode.target);
		_panelShift.jump(_panelShift.target);
		computeGeometry();
		_lyricsAlpha.jump(_lyricsAlpha.target);
		_queueAlpha.jump(_queueAlpha.target);
		for (const auto id : { Id::Lyrics, Id::Queue }) {
			_selectShape[int(id)].jump(_selectShape[int(id)].target);
			_selectContainer[int(id)].jump(_selectContainer[int(id)].target);
		}
	}
	if (!anim::Disabled() && !Extera::Bool(u"am_reduce_motion"_q)) {
		_transition = playerWindow()->grab();
	}
	_previousFocus = playerWindow()->focusWidget();
	// Creating the graphics surface may recreate the native window. Wait
	// until the surface and caption are both ready before starting the fade.
	_transitionOpacity = _transition.isNull() ? 1. : 0.;
	// Cover both siblings before either can paint the new frame. Creating a
	// native graphics surface can flush paint events synchronously on Windows.
	if (!_transition.isNull()) {
		showTransition();
	}
	createTitleTint();
	createBackdrop();
	show();
	raise();
	setFocus();
	if (_transitionLayer) {
		_transitionLayer->raise();
		_showAnimation.start([=](float64 shown) {
			setTransitionOpacity(shown);
		}, 0., 1., kShowDuration, anim::easeOutCubic);
	}
}

Screen::~Screen() {
	if (qApp) {
		qApp->removeEventFilter(this);
	}
	_idleTimer.cancel();
	_titleCurtain.reset();
#ifdef Q_OS_WIN
	_titleTint.reset();
	restoreCaptionStyle();
#endif
}

void Screen::showTransition() {
	// In Windows the title and the GPU body are siblings. Composite both
	// through one surface so even their first and last frames are identical.
	const auto host = playerWindow();
	auto region = QRegion(QRect(mapTo(host, QPoint()), size()));
	if (const auto title = host->titleWidget(); title && title->isVisible()) {
		region += QRect(title->mapTo(host, QPoint()), title->size());
	}
	_transitionLayer.reset(Ui::CreateChild<Ui::RpWidget>(host));
	const auto overlay = _transitionLayer.get();
	overlay->setAttribute(Qt::WA_TransparentForMouseEvents);
	overlay->setGeometry(host->rect());
	overlay->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(overlay);
		p.setClipRegion(region);
		p.setOpacity(_closing ? _transitionOpacity : 1. - _transitionOpacity);
		p.drawPixmap(QPoint(), _transition);
	}, overlay->lifetime());
	overlay->show();
	overlay->raise();
}

void Screen::setTransitionOpacity(float64 value) {
	_transitionOpacity = Clamp01(value);
	if (!_closing && _transitionOpacity >= 1.) {
		_transitionLayer.reset();
		_transition = QPixmap();
	} else if (_transitionLayer) {
		_transitionLayer->update();
	}
}

void Screen::bindParent(not_null<Ui::RpWidget*> parent) {
	// The modal dimmer must span both the title and the player body.
	_layers = std::make_unique<Ui::LayerManager>(playerWindow());
	_layers->setHideByBackgroundClick(true);
	_layers->layerShownValue() | rpl::skip(1) | rpl::on_next([=](bool shown) {
		if (!shown && !_closing) {
			// LayerManager hands focus to its host after emitting false.
			QMetaObject::invokeMethod(this, [=] {
				const auto focus = window()->focusWidget();
				if (!focus || focus == playerWindow()) {
					focusPlayer();
				}
			}, Qt::QueuedConnection);
		}
	}, _parentLifetime);
	parent->sizeValue() | rpl::on_next([=](QSize size) {
		setGeometry(QRect(QPoint(), size));
	}, _parentLifetime);
}

Ui::RpWindow *Screen::playerWindow() const {
	return _detached ? _detached.data() : _controller->widget().get();
}

void ActivatePlayerHost(not_null<Ui::RpWindow*> host) {
	if (host->isMinimized()) {
		host->showNormal();
	}
	host->show();
	host->raise();
	host->activateWindow();
}

bool Screen::activate(not_null<Window::SessionController*> controller) {
	if (_closing) {
		// A second click during the fade must not focus a dying player.
		if (_transitionLayer) {
			_showAnimation.stop();
			finishClose();
		}
		return false;
	}
	if (&_controller->session() != &controller->session()) {
		_showAnimation.stop();
		finishClose();
		return false;
	}
	if (_detached) {
		ActivatePlayerHost(_detached.data());
	}
	raise();
	focusPlayer();
	return true;
}

bool Screen::focusPlayer() {
	if (!_shown || _closing || !_layers || Core::App().passcodeLocked()
			|| (!_detached && _controller->isLayerShown())) {
		return false;
	}
	if (!_layers->setFocus()) {
		if (_speedPanel && !_speedPanel->hiding()) {
			_speedPanel->setFocus();
		} else {
			setFocus();
		}
	}
	return true;
}

void Screen::restoreFocus() {
	if (!_mainParent || Core::App().passcodeLocked() || _controller->isLayerShown()) {
		return;
	}
	if (_previousFocus && _previousFocus->isVisible() && _previousFocus->isEnabled()
			&& _previousFocus->window() == _mainParent->window()) {
		_previousFocus->setFocus();
	} else if (const auto content = _controller->content().get()) {
		content->setFocus();
	}
}

void Screen::switchWindow() {
	if (_closing || !_mainParent || Core::App().passcodeLocked()) {
		return;
	}
	_showAnimation.stop();
	setTransitionOpacity(1.);
	stopRewind();
	delete _speedPanel.data();
	_parentLifetime.destroy();
	hide();
	_layers.reset();
	_titleCurtain.reset();
	_titleTint.reset();
	// The GL surface belongs to its native window. Only move the controls,
	// keeping playback, search, lyrics, scroll positions and loaded art alive.
	_backdrop.reset();
	const auto old = _detached.data();
	if (old) {
		// The main window may now be editing a different conversation.
		_previousFocus = _mainParent->window()->focusWidget();
		_detached = nullptr;
		setParent(_mainParent.data());
		old->close();
	} else {
		restoreFocus();
		const auto host = new Ui::RpWindow();
		_detached = host;
		host->setAttribute(Qt::WA_DeleteOnClose);
		host->setAttribute(Qt::WA_QuitOnClose, false);
		host->setTitle(Tr("HeartGram — Плеер", "HeartGram — Player"));
		host->setMinimumSize(QSize(S(360), S(460)));
		const auto saved = Extera::String(u"player_window_geometry"_q);
		if (saved.isEmpty() || !host->restoreGeometry(QByteArray::fromBase64(saved.toLatin1()))) {
			const auto available = _mainParent->screen()->availableGeometry()
				.marginsRemoved(host->frameMargins());
			auto initial = QRect(QPoint(), QSize(S(430), S(700)).boundedTo(available.size()));
			initial.moveCenter(available.center());
			host->setGeometry(initial);
		}
		host->events() | rpl::on_next([host, weak = QPointer<Screen>(this)](not_null<QEvent*> event) {
			if (event->type() == QEvent::Close) {
				if (weak && weak->_detached == host) {
					weak->_closing = true;
				}
				Extera::Config::Instance().setString(u"player_window_geometry"_q,
					QString::fromLatin1(host->saveGeometry().toBase64()));
			}
		}, host->lifetime());
		setParent(host->body().get());
	}
	const auto parent = _detached ? _detached->body().get() : _mainParent.data();
	bindParent(parent);
	_queueLayer = _coverScaled = _coverRounded = QPixmap();
	_layoutWidth = 0;
	_backgroundDirty = _baseDirty = true;
	createBackdrop();
	createTitleTint();
	show();
	ActivatePlayerHost(playerWindow());
	raise();
	setFocus();
}

void Screen::createTitleTint() {
	const auto title = playerWindow()->titleWidget();
	if (!title) {
		return;
	}
	_titleTint.reset(Ui::CreateChild<Ui::RpWidget>(title));
	const auto tint = _titleTint.get();
	tint->setAttribute(Qt::WA_TransparentForMouseEvents);
	tint->setGeometry(title->rect());
	title->sizeValue(
	) | rpl::on_next([=](QSize size) {
		tint->setGeometry(QRect(QPoint(), size));
	}, tint->lifetime());
	tint->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(tint);
		paintTitleBackground(p, tint->rect());
	}, tint->lifetime());
	tint->lower();
	// Cover the system glyphs without changing native frame margins or
	// resizing the body. The caption still handles dragging and double-click.
	_titleCurtain.reset(Ui::CreateChild<Ui::RpWidget>(title));
	const auto curtain = _titleCurtain.get();
	curtain->hide();
	curtain->setAttribute(Qt::WA_TransparentForMouseEvents);
	title->sizeValue() | rpl::on_next([=](QSize size) {
		curtain->setGeometry(QRect(QPoint(), size));
	}, curtain->lifetime());
	curtain->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(curtain);
		p.setOpacity(_headerAnimation.value(_controlsHidden ? 1. : 0.));
		paintTitleBackground(p, curtain->rect());
	}, curtain->lifetime());
#ifdef Q_OS_WIN
	title->shownValue() | rpl::on_next([=](bool shown) {
		if (shown && _shown) {
			updateBackdrop();
			updateCaptionStyle();
		} else if (!shown) {
			restoreCaptionStyle();
		}
	}, tint->lifetime());
#endif
}

void Screen::paintTitleBackground(QPainter &p, QRect rect) {
#ifdef Q_OS_WIN
	if (!_captionEdge.isNull()) {
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		p.drawImage(rect, _captionEdge);
		return;
	}
#endif
	p.fillRect(rect, pal().background);
}

bool Screen::eventFilter(QObject *watched, QEvent *event) {
	switch (event->type()) {
	case QEvent::MouseMove:
	case QEvent::NonClientAreaMouseMove:
	case QEvent::MouseButtonPress:
	case QEvent::NonClientAreaMouseButtonPress:
	case QEvent::KeyPress:
	case QEvent::Wheel:
	case QEvent::TouchBegin:
	case QEvent::Enter:
		if (_shown && !_closing && _hideWhenIdle && watched->isWidgetType()
				&& static_cast<QWidget*>(watched)->window() == window()) {
			noteActivity();
		}
		break;
	default: break;
	}
	return Ui::RpWidget::eventFilter(watched, event);
}

void Screen::noteActivity() {
	_lastInput = crl::now();
	setControlsHidden(false);
	if (!_idleTimer.isActive()) {
		_idleTimer.callOnce(60000);
	}
}

void Screen::checkIdle() {
	if (!_shown || _closing || !_hideWhenIdle) {
		return;
	}
	const auto left = 60000 - (crl::now() - _lastInput);
	if (left > 0) {
		_idleTimer.callOnce(left);
	} else if (_down != Id::None || _dragging || _seeking || _queueGrab >= 0.
			|| (_menu && _menu->isVisible()) || _speedPanel || _layers->topShownLayer()
			|| (_titleTint && _titleTint->rect().contains(_titleTint->mapFromGlobal(QCursor::pos())))) {
		_idleTimer.callOnce(1000);
	} else {
		setControlsHidden(true);
	}
}

void Screen::setControlsHidden(bool hidden) {
	if (_controlsHidden == hidden) {
		return;
	}
	const auto from = _headerAnimation.value(_controlsHidden ? 1. : 0.);
	_controlsHidden = hidden;
	const auto refresh = [=](float64 value) {
		update(QRect(0, 0, width(), _g.headerBottom));
		if (_titleCurtain) {
			_titleCurtain->setVisible(value > 0.);
			_titleCurtain->update();
		}
	};
	if (_titleCurtain && hidden) {
		_titleCurtain->raise();
	}
	_headerAnimation.stop();
	if (!_shown || anim::Disabled() || Extera::Bool(u"am_reduce_motion"_q)) {
		refresh(hidden ? 1. : 0.);
	} else {
		_headerAnimation.start(refresh, from, hidden ? 1. : 0.,
			hidden ? 220 : 120, anim::easeOutCubic);
	}
}

#ifdef Q_OS_WIN
void Screen::updateCaptionStyle() {
	if (_closing || !_shown || !_titleTint || !_titleTint->isVisible()) {
		return;
	}
	const auto window = playerWindow();
	const auto title = static_cast<Ui::Platform::TitleWidget*>(window->titleWidget());
	if (!title) {
		return;
	}
	const auto colors = pal();
	const auto bg = _captionEdge.isNull()
		? colors.background
		: _captionEdge.pixelColor(_captionEdge.width() * 19 / 20, 0);
	// At the controls, use the ink with the larger luminance contrast.
	const auto luminance = [](QColor color) {
		const auto linear = [](float64 channel) {
			return (channel <= 0.04045)
				? channel / 12.92
				: std::pow((channel + 0.055) / 1.055, 2.4);
		};
		return 0.2126 * linear(color.redF())
			+ 0.7152 * linear(color.greenF())
			+ 0.0722 * linear(color.blueF());
	};
	const auto ink = QColor(luminance(bg) < 0.179 ? Qt::white : Qt::black);
	const auto previous = _captionStyle.data();
	const auto applied = previous && title->st().get() == &previous->value;
	if (!applied || previous->foreground.color()->c != ink) {
		const auto style = new PlayerCaptionStyle(
			title,
			applied ? previous->original : title->st().get());
		style->setInk(ink);
		window->setTitleStyle(style->value);
		_captionStyle = style;
		delete previous;
	}
}

void Screen::restoreCaptionStyle() {
	if (const auto style = _captionStyle.data()) {
		// The controller can already be gone during QWidget teardown. The
		// style's parent is the title, and the window may be in base destruction.
		const auto title = dynamic_cast<Ui::Platform::TitleWidget*>(style->parent());
		const auto window = title
			? dynamic_cast<Ui::RpWindow*>(title->window())
			: nullptr;
		if (window && title->st().get() == &style->value) {
			window->setTitleStyle(*style->original);
			title->update();
		}
		delete style;
	}
	_captionEdge = QImage();
}

void Screen::captureCaptionEdge(const BackdropState &state) {
	if (_closing || !_shown || !_titleTint || !_titleTint->isVisible()) {
		return;
	}
	const auto w = (int(state.viewport.x()) + kGradientStep - 1) / kGradientStep + 1;
	if (_captionEdge.width() != w) {
		_captionEdge = QImage(w, 1, QImage::Format_RGBX64);
	}
	if (!_captionEdge.isNull()) {
		PaintBackdropBase(_captionEdge, state);
		PaintBackdropMotion(_captionEdge, state);
		_titleTint->update();
		if (_titleCurtain && _titleCurtain->isVisible()) {
			_titleCurtain->update();
		}
	}
}
#endif

void Screen::close() {
	if (_closing) {
		return;
	}
	cancelGesture();
	const auto from = _transitionOpacity;
	_showAnimation.stop();
	_closing = true;
	_layers->hideAll(anim::type::instant);
	_frames.stop();
	if (_detached || !_shown || anim::Disabled()
		|| Extera::Bool(u"am_reduce_motion"_q) || from < 0.05) {
		finishClose();
		return;
	}
	if (_speedPanel) {
		_speedPanel->hide();
	}
	_transitionLayer.reset();
	const auto host = playerWindow();
	const auto dpr = devicePixelRatioF();
	_transition = QPixmap(host->size() * dpr);
	if (_transition.isNull()) {
		finishClose();
		return;
	}
	_transition.setDevicePixelRatio(dpr);
	_transition.fill(Qt::transparent);
	{
		auto p = QPainter(&_transition);
		auto hq = PainterHighQualityEnabler(p);
		if (const auto title = host->titleWidget(); title && title->isVisible()) {
			p.drawPixmap(title->mapTo(host, QPoint()), title->grab());
		}
		p.translate(mapTo(host, QPoint()));
		p.setClipRect(rect());
		paintBackdropCpu(p);
		paintContent(p, QRegion(rect()));
	}
	_colorAnimation.stop();
	// Install the common snapshot before restoring either sibling.
	showTransition();
	_titleCurtain.reset();
	_titleTint.reset();
#ifdef Q_OS_WIN
	restoreCaptionStyle();
#endif
	if (_backdrop) {
		_backdrop->hide();
	}
	_transitionLayer->raise();
	_showAnimation.start([=](float64 shown) {
		setTransitionOpacity(shown);
		if (shown <= 0.) {
			finishClose();
		}
	}, from, 0., crl::time(230 * from), anim::easeOutCubic);
}

void Screen::finishClose() {
	_closing = true;
	if (_layers) {
		_layers->hideAll(anim::type::instant);
	}
	if (_menu) {
		_menu->hide();
	}
	_transitionLayer.reset();
	_titleCurtain.reset();
	_titleTint.reset();
	_transition = QPixmap();
	if (_detached) {
		_detached->close();
		return;
	}
	hide();
	restoreFocus();
	deleteLater();
}

void Screen::showEvent(QShowEvent *e) {
	_shown = true;
	if (_hideWhenIdle && !_closing) {
		qApp->installEventFilter(this);
		noteActivity();
	}
	if (_titleTint && !_closing) {
		_titleTint->show();
	}
	_lastFrame = _rhythmLast = crl::now();
	updateBackdrop();
#ifdef Q_OS_WIN
	updateCaptionStyle();
#endif
	if (_backdrop && !_closing) {
		_backdrop->show();
	}
	ensureFrames();
}

void Screen::hideEvent(QHideEvent *e) {
	_shown = false;
	qApp->removeEventFilter(this);
	_idleTimer.cancel();
	_headerAnimation.stop();
	_controlsHidden = false;
	if (_titleCurtain) {
		_titleCurtain->hide();
	}
	cancelGesture();
	if (_backdrop) {
		_backdrop->hide();
	}
	if (_titleTint) {
		_titleTint->hide();
	}
#ifdef Q_OS_WIN
	restoreCaptionStyle();
#endif
	_frames.stop();
}

void Screen::resizeEvent(QResizeEvent *e) {
	if (_transitionLayer && _shown) {
		_showAnimation.stop();
		if (_closing) {
			finishClose();
			return;
		}
		setTransitionOpacity(1.);
	}
	computeGeometry();
	if (_speedPanel) {
		_speedPanel->moveAnchor(rectOf(Id::Speed));
	}
	_backgroundDirty = _baseDirty = true;
	if (_backdrop) {
		_backdrop->setGeometry(geometry());
		updateBackdrop();
	}
}

void Screen::createBackdrop(bool forceRaster) {
	auto backend = Ui::GL::Backend::Raster;
	if (!forceRaster && Extera::Bool(u"player_gpu"_q)) {
		backend = Ui::GL::ChooseBackendDefault(
			Ui::GL::CheckCapabilities(nullptr));
#if QT_VERSION < QT_VERSION_CHECK(6, 7, 0) || defined DESKTOP_APP_DISABLE_PRIVATE_QT_API
		if (backend == Ui::GL::Backend::QRhi) {
			backend = Ui::GL::Backend::Raster;
		}
#endif
	}
	LOG(("Player: backdrop backend %1 (player_gpu %2).").arg(int(backend)).arg(Extera::Bool(u"player_gpu"_q) ? 1 : 0));
	auto surface = Ui::GL::CreateSurface(parentWidget(), Ui::GL::ChosenRenderer{
		.renderer = std::make_unique<BackdropRenderer>(
			[=](QSize size) { return backdropState(size); },
			[=](QPainter &p) { paintBackdropCpu(p); },
			[=] {
				QMetaObject::invokeMethod(this, [=] {
					if (!isHidden() && !_closing && _backdrop && !_raster) {
						createBackdrop(true);
					}
				}, Qt::QueuedConnection);
			}),
		.backend = backend,
	});
	_raster = (backend == Ui::GL::Backend::Raster);
	// A top-level player can destroy the lower sibling before Screen.
	const auto widget = surface.release()->rpWidget();
	_backdrop.reset(widget);
	widget->setAttribute(Qt::WA_TransparentForMouseEvents);
	// Both shaders write alpha 1 everywhere, including the fallback clear.
	// Keep the chat and its animated stickers out of backdrop repaints.
	widget->setAttribute(Qt::WA_OpaquePaintEvent);
	widget->setGeometry(geometry());
	widget->stackUnder(this);
	// A replacement surface may arrive after the initial show event.
	if (_shown && !_closing) {
		widget->show();
		updateBackdrop();
	}
}

void Screen::updateBackdrop(bool baseChanged) {
	if (_closing) {
		return;
	}
	_baseDirty |= baseChanged;
	_backgroundDirty = true;
	_lastBackdrop.reset();
#ifdef Q_OS_WIN
	// Queue both repaints before Qt starts painting either sibling. The GL
	// surface may be rendered after the title or more than once per frame.
	if (_shown && _titleTint && _titleTint->isVisible() && !size().isEmpty()) {
		captureCaptionEdge(backdropState(size() * devicePixelRatioF()));
	}
#endif
	if (_backdrop) {
		_backdrop->update();
	}
}

BackdropState Screen::backdropState(QSize pixelSize) {
	if (_lastBackdrop
		&& int(_lastBackdrop->viewport.x()) == pixelSize.width()
		&& int(_lastBackdrop->viewport.y()) == pixelSize.height()) {
		return *_lastBackdrop;
	}
	stepRhythm();
	const auto c = pal();
	const auto light = PlayerLightTheme();
	const auto rgb = [](QColor color, float w = 0.f) {
		return QVector4D(color.redF(), color.greenF(), color.blueF(), w);
	};
	auto result = BackdropState();
	result.viewport = QVector4D(
		float(pixelSize.width()),
		float(pixelSize.height()),
		float(_colorShift),
		float(_presence));
	result.background = rgb(c.background, _hasCover ? 1.f : 0.f);
	const auto beat = std::clamp(Extera::Int(u"player_rhythm_beat"_q), 0, 200) / 100.;
	const auto lightGain = std::clamp(Extera::Int(u"player_rhythm_light"_q), 0, 200) / 100.;
	result.accent = rgb(c.accent, float(_pulse * lightGain));
	result.tonal = rgb(c.tonal, float(_bloom * lightGain));
	result.cover = QVector4D(
		float((_g.coverLeft + _g.coverSize / 2.) / std::max(width(), 1)),
		float((_g.coverTop + _g.coverSize / 2.) / std::max(height(), 1)),
		0.f,
		liveActive() ? (light ? 0.6f : 1.f) : 0.f);
	for (auto i = 0; i != 4; ++i) {
		result.glow[i] = rgb(c.glow[i]);
	}
	if (_presence > 0.003) {
		constexpr auto kOrbitX = std::array<float64, 4>{ 0.3, 0.34, 0.26, 0.38 };
		constexpr auto kOrbitY = std::array<float64, 4>{ 0.26, 0.3, 0.22, 0.34 };
		constexpr auto kSpin = std::array<float64, 4>{ 1., 0.75, -1.25, 0.6 };
		constexpr auto kRadius = std::array<float64, 4>{ 1.02, 0.94, 0.96, 0.86 };
		constexpr auto kAlphaDark = std::array<float64, 4>{ 0.31, 0.26, 0.29, 0.23 };
		constexpr auto kAlphaLight = std::array<float64, 4>{ 0.22, 0.19, 0.2, 0.16 };
		const auto factor = _intensity * 0.45 + 0.7;
		const auto bands = std::array<float64, 4>{ _bass, _mid, _bass, _high };
		for (auto i = 0; i != 4; ++i) {
			const auto angle = _rhythmAngle * kSpin[i] + i * M_PI / 2.;
			const auto push = beat * (_pulse * 0.095 + bands[i] * 0.035);
			const auto scale = 0.79 + beat * (_pulse * 0.13 + bands[i] * 0.09);
			const auto alpha = (light ? kAlphaLight[i] : kAlphaDark[i])
				+ lightGain * (_pulse * 0.035 + _energy * 0.07);
			result.orbit[i] = QVector4D(
				float(0.5 + std::cos(angle) * (kOrbitX[i] + push)),
				float(0.42 + std::sin(angle) * (kOrbitY[i] + push)),
				float(1. / (kRadius[i] * scale)),
				float(std::min(0.95, alpha * factor) * _presence));
		}
	}
	if (result.cover.w() > 0.f) {
		constexpr auto kX = std::array<float64, 3>{ 0.1, 0.92, 0.5 };
		constexpr auto kY = std::array<float64, 3>{ 0.08, 0.2, 1.05 };
		constexpr auto kRx = std::array<float64, 3>{ 0.7, 0.7, 1. };
		constexpr auto kRy = std::array<float64, 3>{ 0.86, 0.86, 0.69 };
		const auto t = crl::now() / 1000.;
		for (auto i = 0; i != 3; ++i) {
			const auto breathe = 1. + 0.08 * std::sin(t * 0.21 + i * 1.7);
			result.live[i] = QVector4D(
				float(kX[i] + std::sin(t * 0.13 + i * 2.1) * 0.07),
				float(kY[i] + std::cos(t * 0.11 + i * 1.3) * 0.06),
				float(1. / (kRx[i] * breathe)),
				float(1. / (kRy[i] * breathe)));
		}
	}
	_lastBackdrop = result;
	return result;
}

void Screen::computeGeometry() {
	const auto oldStage = stageRect().toAlignedRect();
	auto &g = _g;
	const auto w = width();
	const auto h = height();
	g.landscape = (w > h && w >= S(760));
	g.contentLeft = 0;
	g.contentTop = S(8);
	g.contentWidth = w;
	const auto controlsHeight = S(72);
	if (!g.landscape) {
		g.stageLeft = g.paneLeft = 0;
		g.stageWidth = g.paneWidth = w;
		g.headerBottom = g.contentTop + S(56);
		g.stageTop = g.headerBottom + S(8);
		const auto coverMax = w - S(20) * 2;
		const auto coverTopMin = g.headerBottom + S(16);
		const auto below = S(159) + controlsHeight;
		const auto bottom = h - S(64);
		g.toolbarTop = int(std::round(bottom - std::min(
			std::max(0, ((bottom - coverTopMin) - below) - coverMax) * 0.25,
			float64(S(12)))));
		g.coverSize = std::max(
			0,
			std::min(coverMax, (g.toolbarTop - below) - coverTopMin));
		g.coverLeft = (w - g.coverSize) / 2.;
		const auto extra = std::max(
			0,
			(g.toolbarTop - int(std::round(coverTopMin + g.coverSize)))
				- below);
		const auto small = std::min(extra, S(12));
		g.transportTop = ((g.toolbarTop - S(8))
			- std::min(extra - small, S(32)))
			- controlsHeight;
		g.timesTop = ((g.transportTop - S(12)) - small) - S(18);
		g.lineCenter = g.timesTop - S(14);
		g.titleTop = g.lineCenter - S(83);
		g.coverTop = g.headerBottom
			+ ((g.titleTop - g.headerBottom) - g.coverSize) / 2.;
		g.stageBottom = g.titleTop - S(16);
		if (h < S(500)) {
			// Leave room for at least one full row below the search field.
			g.stageTop = g.headerBottom;
			g.stageBottom = g.titleTop - S(8);
		}
	} else {
		const auto half = w / 2;
		const auto shift = std::clamp(_panelShift.value, -1., 1.);
		g.paneWidth = std::min(half - S(16), S(520));
		g.stageWidth = std::min(half - S(16), S(680));
		const auto center = w * 0.5 + shift * (g.stageWidth + S(16)) * 0.5;
		g.paneLeft = int(std::round(center - g.paneWidth * 0.5));
		const auto gap = S(16) + std::max(0, half - S(16) - g.paneWidth) / 2;
		g.stageLeft = (shift > 0.)
			? g.paneLeft - gap - g.stageWidth
			: g.paneLeft + g.paneWidth + gap;
		g.headerBottom = g.contentTop + S(56);
		g.stageTop = g.headerBottom + S(8);
		const auto controls = S(56) + S(8) + controlsHeight + S(30) + S(14) + S(83);
		const auto room = std::max(0, h - g.stageTop - S(16) - controls);
		g.coverSize = std::min(g.paneWidth - S(40), std::max(0, room - S(20)));
		g.coverLeft = center - g.coverSize * 0.5;
		g.coverTop = g.stageTop + std::max(0., room - g.coverSize - S(20)) * 0.5;
		g.titleTop = int(std::round(g.coverTop + g.coverSize)) + std::min(room, S(20));
		g.lineCenter = g.titleTop + S(83);
		g.timesTop = g.lineCenter + S(14);
		g.transportTop = g.timesTop + S(30);
		g.toolbarTop = g.transportTop + controlsHeight + S(8);
		g.stageBottom = h - S(16);
	}
	g.compactCoverSize = S(50);
	g.textWidth = g.paneWidth - S(20) * 2 - S(48);
	const auto stage = stageRect().toAlignedRect();
	if (oldStage.size() != stage.size()) {
		if (_modeValue == 2) {
			clampQueueScroll();
		}
		_queueLayer = QPixmap();
	} else if (!_equalizerRect.isEmpty()) {
		_equalizerRect.translate(stage.topLeft() - oldStage.topLeft());
	}
	update();
}

PlayerPalette Screen::pal() const {
	const auto t = _colorAnimation.value(1.);
	return (t >= 1.) ? _to : MixPalette(_from, _to, t);
}

HistoryItem *Screen::currentItem() const {
	const auto document = _id.audio();
	return document ? document->owner().message(_id.contextId()) : nullptr;
}

bool Screen::saved() const {
	const auto document = _id.audio();
	return document && document->owner().savedMusic().has(document);
}

void Screen::applyState(const Media::Player::TrackState &state) {
	const auto document = state.id.audio();
	if (_closing || !document) {
		return;
	}
	if (document != _id.audio() || state.id.contextId() != _id.contextId()) {
		// Playback is global. Message IDs and the player window belong to
		// one account, even if another window plays the same channel post.
		if (&document->session() != &_controller->session()) {
			_showAnimation.stop();
			finishClose();
			return;
		}
		loadTrack(state.id);
	}
	const auto wasPlaying = _playing;
	const auto wasLoading = _loading;
	const auto frequency = (state.frequency > 0) ? state.frequency : 1000;
	_position = (state.position * 1000LL) / frequency;
	_positionAt = crl::now();
	_length = state.length
		? (state.length * 1000LL) / frequency
		: state.id.audio()->duration();
	_loading = state.id.audio()->loading();
	const auto playing = Media::Player::ShowPauseIcon(state.state);
	if (_playing != playing && _rewindDirection == 0) {
		_playing = playing;
		_queueLayer = QPixmap();
		updateControlTargets();
	}
	_playIcon.to(_playing ? 1. : 0.);
	_pause.to(_playing ? 1. : 0.94);
	_amplitude.to(_playing ? D(3.) : 0.);
	const auto isSaved = saved();
	_selectShape[int(Id::Profile)].to(isSaved ? 1. : 0.);
	_selectContainer[int(Id::Profile)].to(isSaved ? 1. : 0.);
	const auto speed = Core::App().settings().audioPlaybackSpeed(false);
	const auto speedOn = std::abs(speed - 1.) > 0.01;
	_selectShape[int(Id::Speed)].to(speedOn ? 1. : 0.);
	_selectContainer[int(Id::Speed)].to(speedOn ? 1. : 0.);
	updateLyricIndex(true);
	ensureFrames();
	const auto speedChanged = (_lastSpeed != speed);
	_lastSpeed = speed;
	update(progressRect());
	if (speedChanged) {
		updateControl(Id::Speed);
	}
	if (wasPlaying != _playing || wasLoading != _loading) {
		updateControl(Id::Play);
		update(coverBounds());
		if (_queueAlpha.value > 0.01) {
			update(stageRect().toAlignedRect());
		}
	}
}

void Screen::loadTrack(const AudioMsgId &id) {
	cancelGesture();
	if (_id.contextId().peer != id.contextId().peer) {
		_waitingForThumbs.clear();
		_thumbs.clear();
	}
	_id = id;
	_rhythmState = Rhythm::State();
	_pulse = _impact = _drop = _surge = _bloom = 0.;
	const auto document = id.audio();
	const auto song = document->song();
	_artist = song ? song->performer : QString();
	_title = (song && !song->title.isEmpty())
		? song->title
		: document->filename();
	_source = QString();
	if (const auto item = currentItem()) {
		_source = item->history()->peer->name();
	}
	loadLyrics();
	_hasCover = false;
	_coverPix = _coverScaled = _coverRounded = QPixmap();
	_coverScaledSize = 0;
	const auto request = ++_coverRequest;
	_coverLoading = true;
	LoadPlayerCover(
		document,
		id.contextId(),
		1000,
		crl::guard(this, [=](const PlayerCover &cover) {
			if (request == _coverRequest) {
				setCover(cover);
			}
		}));
	refreshQueue();
	update();
}

void Screen::loadLyrics() {
	const auto document = _id.audio();
	const auto song = document->song();
	_manualScrollHold.cancel();
	_lineRects.clear();
	_lyricsContentHeight = 0.;
	_lyrics.clear();
	_layouts.clear();
	_lyricRows.clear();
	_lyricRowsIndex = -1;
	_layoutWidth = 0;
	_fadeUntil = 0;
	_lineLevel.clear();
	_lyricIndex = -1;
	_lyricScroll.jump(0.);
	if (!song) {
		_lyricsLoader->cancel();
		_lyricsState = LyricsState::NotFound;
	} else if (!Extera::Bool(u"player_lyrics"_q)) {
		_lyricsLoader->cancel();
		_lyricsState = LyricsState::Offline;
	} else {
		_lyricsState = LyricsState::Loading;
		_lyricsLoader->request({
			.artist = song->performer,
			.title = song->title,
			.durationSec = int(document->duration() / 1000),
		});
	}
}

void Screen::setCover(const PlayerCover &cover) {
	_coverLoading = false;
	_hasCover = cover.has;
	_coverPix = cover.has ? QPixmap::fromImage(cover.image) : QPixmap();
	_coverScaled = QPixmap();
	_coverRounded = QPixmap();
	_coverScaledSize = 0;
	_coverSeed = cover.seed;
	updateCoverColors();
}

void Screen::updateCoverColors() {
	if (_closing) {
		return;
	}
	const auto light = PlayerLightTheme();
	const auto next = (_hasCover && Extera::Bool(u"player_cover_color"_q))
		? MakePalette(_coverSeed, light)
		: MakePalette(DefaultPlayerSeed(), light);
	_from = pal();
	_colorAnimation.stop();
	_to = next;
	const auto refresh = [=] {
		_queueLayer = QPixmap();
		updateBackdrop();
#ifdef Q_OS_WIN
		updateCaptionStyle();
#else
		if (_titleTint) {
			_titleTint->update();
		}
#endif
		update();
	};
	if (!_shown || !_transition.isNull()) {
		// The opening transition already blends the cover and caption.
		_from = next;
	} else {
		_colorAnimation.start(refresh, 0., 1., kColorDuration);
	}
	refresh();
}

void Screen::refreshQueue() {
	if (_closing) {
		return;
	}
	_rowsSearch.reset();
	_queueLayer = QPixmap();
	_queue = Media::Player::instance()->playlistView(AudioMsgId::Type::Song);
	if (_modeValue == 2) {
		clampQueueScroll();
	}
}

const std::vector<int> &Screen::filteredQueue() const {
	// Row painting, hit testing and the scrollbar share the same search.
	auto &result = _queueRows;
	if (_rowsSearch && *_rowsSearch == _search && _rowsReversed == _reversed) {
		return result;
	}
	_rowsSearch = _search;
	_rowsReversed = _reversed;
	result.clear();
	result.reserve(_queue.items.size());
	const auto owner = _id.audio() ? &_id.audio()->owner() : nullptr;
	const auto needle = _search.trimmed();
	const auto count = int(_queue.items.size());
	for (auto k = 0; k != count; ++k) {
		const auto i = _reversed ? (count - 1 - k) : k;
		if (!needle.isEmpty()) {
			auto text = QString();
			if (owner) {
				if (const auto item = owner->message(_queue.items[i])) {
					if (const auto media = item->media()) {
						if (const auto document = media->document()) {
							if (const auto song = document->song()) {
								text = (song->title.isEmpty() ? document->filename() : song->title)
									+ ' ' + song->performer;
							} else {
								text = document->filename();
							}
						}
					}
				}
			}
			if (!text.contains(needle, Qt::CaseInsensitive)) {
				continue;
			}
		}
		result.push_back(i);
	}
	return result;
}

void Screen::updatePanelSide() {
	const auto left = (_modeValue == 1)
		? Extera::Bool(u"player_lyrics_left"_q)
		: !Extera::Bool(u"player_queue_right"_q);
	_panelShift.to(!_modeValue ? 0. : left ? 1. : -1.);
	if (anim::Disabled()) {
		_panelShift.jump(_panelShift.target);
		computeGeometry();
		updateBackdrop();
	}
}

void Screen::setMode(int mode) {
	if (_modeValue == mode) {
		mode = 0;
	}
	if (_modeValue == 2 && mode != 2) {
		_search = QString();
		_queueLayer = QPixmap();
	}
	_modeValue = mode;
	updatePanelSide();
	Extera::Config::Instance().setInt(u"player_mode"_q, mode);
	_mode.to(mode ? 1. : 0.);
	_lyricsAlpha.to(mode == 1 ? 1. : 0.);
	_queueAlpha.to(mode == 2 ? 1. : 0.);
	_selectShape[int(Id::Lyrics)].to(mode == 1 ? 1. : 0.);
	_selectContainer[int(Id::Lyrics)].to(mode == 1 ? 1. : 0.);
	_selectShape[int(Id::Queue)].to(mode == 2 ? 1. : 0.);
	_selectContainer[int(Id::Queue)].to(mode == 2 ? 1. : 0.);
	if (mode == 1) {
		_manualScrollHold.cancel();
		updateLyricIndex(false);
	} else if (mode == 2) {
		refreshQueue();
		const auto &rows = filteredQueue();
		auto position = 0;
		for (auto i = 0; i != int(rows.size()); ++i) {
			if (rows[i] == _queue.index) {
				position = i;
			}
		}
		const auto limit = std::max(
			0.,
			float64(int(rows.size()) * S(56))
				- queueRectOf(Id::QueueRow).height());
		_queueScroll.jump(std::clamp(
			float64(position - 2) * S(56),
			0.,
			limit));
	}
	ensureFrames();
	update();
}

void Screen::updateLyricIndex(bool animated) {
	if (_lyrics.empty() || _lyrics.front().at == kPlainLine) {
		_lyricIndex = -1;
		return;
	}
	const auto i = std::upper_bound(
		_lyrics.begin(),
		_lyrics.end(),
		shownPosition(),
		[](crl::time value, const LyricLine &line) {
			return value < line.at;
		});
	const auto index = int(i - _lyrics.begin()) - 1;
	if (index == _lyricIndex) {
		return;
	}
	_levelsDirty = true;
	_fadeUntil = animated ? crl::now() + kLineFadeDuration : 0;
	_lyricIndex = index;
	ensureFrames();
}

void Screen::updateControlTargets() {
	const auto skip = D(56.);
	const auto playWidth = _playing ? D(96.) : D(72.);
	auto prev = skip;
	auto play = playWidth;
	auto next = skip;
	const auto down = (_down == Id::Previous)
		? 0
		: (_down == Id::Play)
		? 1
		: (_down == Id::Next)
		? 2
		: -1;
	if (down == 1) {
		play = 1.15 * playWidth;
		prev = next = skip - (playWidth * 0.15) / 2.;
	} else if (down == 0) {
		play = playWidth - 0.15 * skip;
		prev = 1.15 * skip;
	} else if (down == 2) {
		play = playWidth - 0.15 * skip;
		next = 1.15 * skip;
	}
	const auto prevRadius = (down == 0) ? D(12.) : skip / 2.;
	const auto nextRadius = (down == 2) ? D(12.) : skip / 2.;
	const auto playRadius = (down == 1)
		? D(16.)
		: _playing
		? D(24.)
		: D(72.) / 2.;
	_widths[0].to(prev);
	_widths[1].to(play);
	_widths[2].to(next);
	_radii[0].to(prevRadius);
	_radii[1].to(playRadius);
	_radii[2].to(nextRadius);
	ensureFrames();
}

void Screen::ensureFrames() {
	// Use the same refresh ticker as Telegram's other animations, including
	// the window title, instead of requesting a second stream of Qt updates.
	if (_shown && !_closing && !_frames.animating()) {
		_lastFrame = crl::now();
		_frames.start();
	}
}

bool Screen::frame(crl::time now) {
	if (!_shown || _closing) {
		return false;
	}
	const auto elapsed = std::clamp<crl::time>(now - _lastFrame, 0, 50);
	const auto dt = elapsed / 1000.;
	_lastFrame = now;
	const auto stepOne = [&](Spring &spring) {
		const auto running = spring.running;
		spring.step(elapsed);
		return running;
	};
	auto running = false;
	auto transport = false;
	const auto step = [&](Spring &spring) {
		running |= stepOne(spring);
	};
	auto buttons = false;
	for (auto i = 0; i != kIds; ++i) {
		auto changed = stepOne(_press[i]);
		changed |= stepOne(_selectShape[i]);
		changed |= stepOne(_selectContainer[i]);
		if (changed) {
			buttons = true;
			updateControl(Id(i));
		}
	}
	for (auto &spring : _widths) {
		transport |= stepOne(spring);
	}
	for (auto &spring : _radii) {
		transport |= stepOne(spring);
	}
	step(_mode);
	const auto movingPanel = stepOne(_panelShift) && _g.landscape;
	if (movingPanel) {
		computeGeometry();
		updateBackdrop();
		running = true;
	}
	step(_lyricsAlpha);
	step(_queueAlpha);
	const auto oldCover = (_pause.running || _drag.running)
		? coverBounds()
		: QRect();
	auto cover = stepOne(_pause);
	const auto oldProgress = progressRect();
	auto progress = stepOne(_amplitude);
	progress |= stepOne(_handle);
	progress |= stepOne(_bubble);
	cover |= stepOne(_drag);
	transport |= stepOne(_playIcon);
	const auto queueMoving = (_modeValue == 2 || _queueAlpha.value > 0.)
		&& stepOne(_queueScroll);
	if (queueMoving) {
		_queueLayer = QPixmap();
	}
	const auto lyricsMoving = (_modeValue == 1 || _lyricsAlpha.value > 0.)
		&& stepOne(_lyricScroll);
	const auto scrolling = queueMoving || lyricsMoving;
	const auto speed = Core::App().settings().audioPlaybackSpeed(false);
	if (_playing && _lyricsAlpha.value > 0.001 && !_lyrics.empty()) {
		updateLyricIndex(true);
	}
	const auto levelsMoving = _levelsDirty
		&& !_lyrics.empty() && _lyricsAlpha.value > 0.001;
	if (levelsMoving) {
		_levelsDirty = false;
		if (_lineLevel.size() != _lyrics.size()) {
			_lineLevel.assign(_lyrics.size(), 0.28);
		}
		const auto plain = (_lyrics.front().at == kPlainLine);
		const auto blend = anim::Disabled() ? 1. : 1. - std::exp(-dt / 0.14);
		for (auto i = 0; i != int(_lineLevel.size()); ++i) {
			const auto target = plain
				? 0.9
				: (i == _lyricIndex)
				? 1.
				: (_lyricIndex < 0 && i == 0)
				? 0.62
				: 0.28;
			const auto next = _lineLevel[i]
				+ (target - _lineLevel[i]) * blend;
			if (std::abs(target - next) < 0.003) {
				_lineLevel[i] = target;
			} else {
				_lineLevel[i] = next;
				_levelsDirty = true;
			}
		}
	}
	const auto waving = _playing && _amplitude.value > 0.01 && !anim::Disabled();
	if (waving) {
		_wavePhase += dt * 2. * M_PI * 0.9 * std::max(0.1, speed);
	}
	const auto lines = _lyricsAlpha.value > 0.01
		&& (levelsMoving || now < _fadeUntil
			|| (_lyricsState == LyricsState::Loading && !anim::Disabled()));
	const auto spinner = !_hasCover && _coverLoading && !anim::Disabled();
	const auto loading = _loading && !_playing && !anim::Disabled();
	const auto rhythm = rhythmActive() || (_presence > 0.003) || liveActive();
	// Only the software gradient may skip ticks. Leave room for controls
	// and input when resolving the previous full-size image was expensive.
	if (rhythm && !movingPanel && !_colorAnimation.animating()) {
		if (_raster && _rasterSkip > 0) {
			--_rasterSkip;
		} else {
			updateBackdrop(false);
			if (_raster) {
				// Around 40% of one display interval, with hysteresis so
				// small variations do not alternate the cadence every frame.
				const auto display = screen();
				const auto hz = display ? display->refreshRate() : 0.;
				const auto load = _rasterCost * hz / 1000.;
				if (load > 0.45 * _rasterStride && _rasterStride < 8) {
					++_rasterStride;
				} else if (load < 0.35 * (_rasterStride - 1)) {
					--_rasterStride;
				}
				_rasterSkip = _rasterStride - 1;
			}
		}
	}
	if (running) {
		update();
	} else {
		if (transport) {
			updateControl(Id::Play);
		} else if (loading) {
			update(controlRect(1).toAlignedRect());
		}
		if (cover || spinner) {
			update(oldCover.united(coverBounds()));
		}
		if (progress || waving || _seeking || _rewindDirection) {
			update(oldProgress.united(progressRect()));
		}
		if (scrolling || lines) {
			update(stageRect().toAlignedRect());
		} else if (_lyricsAlpha.value > 0.01 && _playing && _lyricIndex >= 0
			&& (Extera::Bool(u"player_line_progress"_q)
				|| (Extera::Bool(u"player_lyrics_soft_glow"_q)
					&& Extera::Int(u"player_lyrics_glow_strength"_q) > 0))) {
			// Once scrolling settles, karaoke only changes the active phrase.
			for (const auto &[index, rect] : _lineRects) {
				if (index == _lyricIndex) {
					const auto pad = D(16.);
					update(rect.adjusted(-pad, -pad, pad, pad).toAlignedRect());
					break;
				}
			}
		}
		if (!queueMoving && _queueAlpha.value > 0.01 && _playing && !_equalizerRect.isEmpty()) {
			update(_equalizerRect.toAlignedRect());
		}
	}
	return running || buttons || scrolling || transport || cover || progress
		|| waving || lines || spinner || loading
		|| rhythm || _seeking || _rewindDirection;
}

crl::time Screen::shownPosition() const {
	if (!_playing || _loading || _seeking || _rewindDirection) {
		return _position;
	}
	const auto speed = Core::App().settings().audioPlaybackSpeed(false);
	const auto passed = std::min(
		crl::time((crl::now() - _positionAt) * speed),
		crl::time(600));
	const auto result = _position + std::max(passed, crl::time(0));
	return (_length > 0) ? std::min(result, _length) : result;
}

QRectF Screen::stageRect() const {
	return QRectF(
		_g.stageLeft,
		_g.stageTop,
		_g.stageWidth,
		std::max(S(64), _g.stageBottom - _g.stageTop));
}

QRectF Screen::seekRect() const {
	const auto left = _g.paneLeft + S(20);
	const auto width = _g.paneWidth - S(40);
	return QRectF(left, _g.lineCenter - S(52), width, S(68));
}

QRect Screen::progressRect() const {
	const auto top = _g.lineCenter - S((_bubble.value > 0.01) ? 58 : 12);
	const auto bottom = _g.timesTop + S(21);
	return QRect(_g.paneLeft, top, _g.paneWidth, bottom - top);
}

float64 Screen::seekProgressAt(float64 x) const {
	const auto rect = seekRect();
	const auto from = rect.left() + D(2.);
	const auto to = rect.right() - D(2.);
	return Clamp01((x - from) / std::max(1., to - from));
}

QRectF Screen::coverRect() const {
	const auto k = _g.landscape ? (_g.coverSize < S(64) ? 1. : 0.) : Clamp01(_mode.value);
	const auto left = Lerp(_g.coverLeft, _g.paneLeft + S(20), k);
	const auto top = Lerp(_g.coverTop, _g.titleTop, k);
	const auto size = Lerp(_g.coverSize, _g.compactCoverSize, k);
	return QRectF(left, top, size, size);
}

QRect Screen::coverBounds() const {
	// Include the original position, drag offset and spring overshoot.
	const auto cover = coverRect();
	const auto pad = std::max(0., _pause.value - 1.) * cover.width() / 2. + D(2.);
	return cover.united(cover.translated(_drag.value, 0.))
		.adjusted(-pad, -pad, pad, pad).toAlignedRect();
}

void Screen::updateControl(Id id) {
	switch (id) {
	case Id::Previous:
	case Id::Play:
	case Id::Next:
		update(_g.paneLeft, _g.transportTop - S(2), _g.paneWidth, S(76));
		return;
	case Id::Lyrics:
	case Id::Queue:
	case Id::Speed:
		// The two mode buttons change width together.
		update(_g.paneLeft, _g.toolbarTop - S(2), _g.paneWidth, S(60));
		return;
	case Id::Duration:
	case Id::Seek:
		update(progressRect());
		return;
	case Id::QueueSort:
		update(stageRect().toAlignedRect());
		return;
	case Id::Collapse:
	case Id::More:
	case Id::Profile:
	case Id::Shuffle:
	case Id::Repeat:
		update(rectOf(id).adjusted(-S(2), -S(2), S(2), S(2)).toAlignedRect());
		return;
	default:
		return;
	}
}

QRectF Screen::controlRect(int index) const {
	const auto left = _g.paneLeft + S(20) + S(40) + S(8);
	const auto width = _g.paneWidth - S(68) * 2;
	const auto centerX = left + width / 2.;
	const auto centerY = _g.transportTop + S(72) / 2.;
	const auto gap = D(8.);
	const auto total = _widths[0].value + _widths[1].value + _widths[2].value
		+ gap * 2.;
	auto x = centerX - total / 2.;
	const auto skip = D(56.);
	const auto play = D(72.);
	if (index == 0) {
		return QRectF(x, centerY - skip / 2., _widths[0].value, skip);
	}
	x += _widths[0].value + gap;
	if (index == 1) {
		return QRectF(x, centerY - play / 2., _widths[1].value, play);
	}
	x += _widths[1].value + gap;
	return QRectF(x, centerY - skip / 2., _widths[2].value, skip);
}

QRectF Screen::queueRectOf(Id id) const {
	const auto stage = stageRect();
	switch (id) {
	case Id::QueueSearch:
		return QRectF(
			stage.left() + S(20),
			stage.top(),
			stage.width() - S(40) - S(48),
			S(40));
	case Id::QueueSort:
		return QRectF(stage.right() - S(20) - S(40), stage.top(), S(40), S(40));
	case Id::QueueRow:
		return QRectF(
			stage.left(),
			stage.top() + S(52),
			stage.width(),
			stage.height() - S(52));
	default:
		return QRectF();
	}
}

QRectF Screen::rectOf(Id id) const {
	const auto button = S(40);
	const auto headerY = _g.contentTop + (S(56) - button) / 2;
	const auto paneLeft = _g.paneLeft + S(20);
	const auto paneRight = _g.paneLeft + _g.paneWidth - S(20);
	const auto transportY = _g.transportTop + (S(72) - button) / 2;
	const auto modeTop = _g.toolbarTop + (S(56) - S(48)) / 2;
	switch (id) {
	case Id::Collapse:
		return QRectF(_g.contentLeft + S(20), headerY, button, button);
	case Id::More:
		return QRectF(
			_g.contentLeft + _g.contentWidth - S(20) - button,
			headerY,
			button,
			button);
	case Id::Profile:
		return QRectF(
			paneRight - button,
			_g.titleTop + (S(50) - button) / 2,
			button,
			button);
	case Id::Seek: return seekRect();
	case Id::Duration:
		return QRectF(paneRight - S(120), _g.timesTop, S(120), S(18));
	case Id::Shuffle: return QRectF(paneLeft, transportY, button, button);
	case Id::Repeat:
		return QRectF(paneRight - button, transportY, button, button);
	case Id::Previous: return controlRect(0);
	case Id::Play: return controlRect(1);
	case Id::Next: return controlRect(2);
	case Id::Speed: return QRectF(paneLeft, modeTop, S(64), S(48));
	case Id::Queue: {
		const auto width = S(64) + D(8.) * std::max(0., _press[int(Id::Queue)].value);
		return QRectF(paneRight - width, modeTop, width, S(48));
	}
	case Id::Lyrics: {
		const auto queue = rectOf(Id::Queue);
		const auto width = S(64) + D(8.) * std::max(0., _press[int(Id::Lyrics)].value);
		return QRectF(queue.left() - D(2.) - width, modeTop, width, S(48));
	}
	case Id::Cover: return (_modeValue == 0) ? coverRect() : QRectF();
	case Id::LyricsArea: return (_modeValue == 1) ? stageRect() : QRectF();
	case Id::QueueSearch:
	case Id::QueueSort:
	case Id::QueueRow:
		return (_modeValue == 2) ? queueRectOf(id) : QRectF();
	case Id::None:
	case Id::Count:
		break;
	}
	return QRectF();
}

Id Screen::hitTest(QPoint point) const {
	for (const auto id : {
		Id::Collapse,
		Id::More,
		Id::Profile,
		Id::Duration,
		Id::Shuffle,
		Id::Repeat,
		Id::Previous,
		Id::Play,
		Id::Next,
		Id::Speed,
		Id::Lyrics,
		Id::Queue,
		Id::QueueSearch,
		Id::QueueSort,
		Id::QueueRow,
		Id::LyricsArea,
		Id::Cover,
	}) {
		if ((id == Id::Collapse && (_detached || _controlsHidden))
				|| (id == Id::More && _controlsHidden)) {
			continue;
		}
		if (rectOf(id).contains(point)) {
			return id;
		}
	}
	const auto seek = seekRect();
	if (seek.adjusted(0, S(24), 0, 0).contains(point)) {
		return Id::Seek;
	}
	return Id::None;
}

QRectF Screen::queueThumb() const {
	const auto area = queueRectOf(Id::QueueRow);
	const auto content = float64(filteredQueue().size()) * S(56);
	const auto h = area.height();
	if (content <= h || h <= D(32.)) {
		return {};
	}
	const auto thumb = std::max(D(32.), h * h / content);
	const auto top = area.top() + Clamp01(_queueScroll.value / (content - h)) * (h - thumb);
	return QRectF(area.right() - D(16.), top, D(16.), thumb);
}

void Screen::dragQueue(float64 y) {
	const auto thumb = queueThumb();
	if (thumb.isEmpty()) {
		return;
	}
	const auto area = queueRectOf(Id::QueueRow);
	const auto ratio = Clamp01((y - area.top() - _queueGrab) / (area.height() - thumb.height()));
	_queueLayer = QPixmap();
	_queueScroll.jump(ratio * (float64(filteredQueue().size()) * S(56) - area.height()));
	update(area.toAlignedRect());
}

void Screen::clampQueueScroll() {
	const auto limit = std::max(0., float64(filteredQueue().size()) * S(56)
		- queueRectOf(Id::QueueRow).height());
	if (_queueScroll.target > limit || _queueScroll.value > limit) {
		_queueScroll.jump(std::min(_queueScroll.target, limit));
		_queueLayer = QPixmap();
	}
}

float64 Screen::queueOrigin(QRectF area, int count) const {
	// Snap the whole list once, so hinted glyphs and covers move together.
	const auto limit = std::max(0., float64(count) * S(56) - area.height());
	const auto offset = std::clamp(_queueScroll.value, 0., limit);
	const auto ratio = devicePixelRatioF();
	return std::round((area.top() - offset) * ratio) / ratio;
}

int Screen::queueRowAt(QPoint point) const {
	const auto area = rectOf(Id::QueueRow);
	if (!area.contains(point)) {
		return -1;
	}
	const auto &rows = filteredQueue();
	const auto origin = queueOrigin(area, int(rows.size()));
	const auto index = int(std::floor((point.y() + 0.5 - origin) / S(56)));
	return (index >= 0 && index < int(rows.size())) ? rows[index] : -1;
}

int Screen::lyricLineAt(QPoint point) const {
	if (_lyrics.empty() || _lyrics.front().at == kPlainLine) {
		return -1;
	}
	for (const auto &[index, rect] : _lineRects) {
		if (rect.contains(point)) {
			return index;
		}
	}
	return -1;
}

void Screen::mousePressEvent(QMouseEvent *e) {
	if (_closing || _down != Id::None || _queueGrab >= 0.
			|| (e->button() != Qt::LeftButton && e->button() != Qt::RightButton)) {
		return;
	}
	const auto id = hitTest(e->pos());
	if (id == Id::QueueRow && e->button() == Qt::LeftButton) {
		const auto thumb = queueThumb();
		if (!thumb.isEmpty() && e->position().x() >= thumb.left()) {
			_down = Id::None;
			_queueGrab = thumb.contains(e->position())
				? e->position().y() - thumb.top()
				: thumb.height() * 0.5;
			dragQueue(e->position().y());
			return;
		}
	}
	_down = id;
	_downPoint = e->pos();
	_holding = false;
	if (e->button() == Qt::RightButton) {
		_down = Id::None;
		if (id == Id::Shuffle || id == Id::Repeat || id == Id::Speed) {
			longPress(id);
		}
		return;
	}
	pressed(id, e->pos());
}

// Do not commit the previous track's position on a late mouse release.
void Screen::cancelGesture() {
	_holdTimer.cancel();
	_rewindTimer.cancel();
	_rewindDirection = 0;
	_holding = _seeking = _dragging = false;
	if (std::exchange(_queueGrab, -1.) >= 0. && _shown) {
		update(queueRectOf(Id::QueueRow).toAlignedRect());
	}
	_downItem = FullMsgId();
	if (_down != Id::None) {
		const auto id = std::exchange(_down, Id::None);
		_press[int(id)].to(0.);
		_handle.to(D(4.));
		_bubble.to(0.);
		_drag.to(0.);
		updateControlTargets();
	}
}

void Screen::pressed(Id id, QPoint point) {
	if (id == Id::None) {
		return;
	}
	_press[int(id)].to(1.);
	if (id == Id::Previous || id == Id::Play || id == Id::Next) {
		updateControlTargets();
	}
	if (id == Id::Previous
		|| id == Id::Next
		|| id == Id::Shuffle
		|| id == Id::Repeat
		|| id == Id::Speed) {
		_holdTimer.callOnce(kHoldDelay);
	}
	if (id == Id::Seek) {
		_seeking = true;
		_seekValue = seekProgressAt(point.x());
		_handle.to(D(2.));
		_bubble.to(1.);
	} else if (id == Id::Cover) {
		_dragging = false;
		_dragStartX = point.x() - _drag.value;
	} else if (id == Id::QueueRow) {
		const auto row = queueRowAt(point);
		_downItem = (row >= 0) ? _queue.items[row] : FullMsgId();
	}
	ensureFrames();
	updateControl(id);
}

void Screen::mouseMoveEvent(QMouseEvent *e) {
	if ((_down != Id::None || _queueGrab >= 0.) && !(e->buttons() & Qt::LeftButton)) {
		cancelGesture();
		ensureFrames();
		return;
	}
	if (_queueGrab >= 0.) {
		dragQueue(e->position().y());
		return;
	}
	const auto point = e->pos();
	if (_down == Id::Seek && _seeking) {
		_seekValue = seekProgressAt(point.x());
		update(progressRect());
		return;
	} else if (_down == Id::Cover) {
		const auto delta = point.x() - _dragStartX;
		if (!_dragging && std::abs(point.x() - _downPoint.x()) > S(8)) {
			_dragging = true;
		}
		if (_dragging) {
			const auto limit = D(220.);
			const auto rubber = [&](float64 value) {
				return std::copysign(
					limit * (1. - 1. / ((std::abs(value) / limit) * 0.55 + 1.)),
					value);
			};
			const auto canDrag = _queue.items.size() > 1;
			const auto old = coverBounds();
			_drag.jump(canDrag ? delta : rubber(delta));
			update(old.united(coverBounds()));
		}
		return;
	}
	const auto id = hitTest(point);
	const auto pointer = (id != Id::None
		&& id != Id::Cover
		&& id != Id::LyricsArea)
		|| (id == Id::LyricsArea && lyricLineAt(point) >= 0);
	const auto shape = pointer ? style::cur_pointer : style::cur_default;
	if (cursor().shape() != shape) {
		setCursor(shape);
	}
}

void Screen::mouseReleaseEvent(QMouseEvent *e) {
	if (_closing || e->button() != Qt::LeftButton) {
		return;
	}
	if (_queueGrab >= 0.) {
		dragQueue(e->position().y());
		_queueGrab = -1.;
		update(queueRectOf(Id::QueueRow).toAlignedRect());
		return;
	}
	const auto id = std::exchange(_down, Id::None);
	_holdTimer.cancel();
	const auto inside = (id != Id::None) && rectOf(id).contains(e->pos());
	released(id, e->pos(), inside);
}

void Screen::released(Id id, QPoint point, bool inside) {
	if (id == Id::None) {
		return;
	}
	_press[int(id)].to(0.);
	if (id == Id::Previous || id == Id::Play || id == Id::Next) {
		updateControlTargets();
	}
	const auto wasHolding = std::exchange(_holding, false);
	if (id == Id::Seek) {
		if (_seeking) {
			_seeking = false;
			_handle.to(D(4.));
			_bubble.to(0.);
			applySeek(seekProgressAt(point.x()));
		}
	} else if (id == Id::Cover && _dragging) {
		_dragging = false;
		const auto page = std::max(1., coverRect().width());
		if (std::abs(_drag.value) > page * 0.3 && _queue.items.size() > 1) {
			const auto type = AudioMsgId::Type::Song;
			if (_drag.value < 0) {
				Media::Player::instance()->next(type);
			} else {
				Media::Player::instance()->previous(type);
			}
		}
		_drag.to(0.);
	} else if (wasHolding) {
		if (id == Id::Previous || id == Id::Next) {
			stopRewind();
		}
	} else if (inside) {
		click(id);
	}
	if (id == Id::QueueRow && inside) {
		const auto row = queueRowAt(point);
		if (row >= 0 && _queue.items[row] == _downItem) {
			const auto fullId = _queue.items[row];
			if (const auto document = _id.audio()) {
				if (const auto item = document->owner().message(fullId)) {
					if (const auto media = item->media()) {
						if (const auto target = media->document()) {
							Media::Player::instance()->play(
								AudioMsgId(target, fullId));
						}
					}
				}
			}
		}
	}
	if (id == Id::LyricsArea && inside) {
		const auto line = lyricLineAt(point);
		if (line >= 0 && _length > 0) {
			seekToProgress(float64(_lyrics[line].at) / _length);
			if (!_playing) {
				Media::Player::instance()->playPause(AudioMsgId::Type::Song);
			}
		}
	}
	ensureFrames();
	updateControl(id);
}

void Screen::seekToProgress(float64 progress) {
	applySeek(progress);
}

// finishSeeking restarts the stream at the position and plays it; a track
// that was paused is paused again so seeking never changes the play state.
void Screen::applySeek(float64 progress) {
	const auto instance = Media::Player::instance();
	const auto wasPlaying = _playing;
	instance->finishSeeking(AudioMsgId::Type::Song, Clamp01(progress));
	if (!wasPlaying) {
		instance->pause(AudioMsgId::Type::Song);
	}
	if (_length > 0) {
		_position = crl::time(Clamp01(progress) * _length);
		_positionAt = crl::now();
		updateLyricIndex(false);
	}
	_lastSeekApplied = crl::now();
	update(progressRect());
	if (_modeValue == 1) {
		update(stageRect().toAlignedRect());
	}
}

void Screen::startRewind(int direction) {
	if (_length <= 0) {
		return;
	}
	_rewindDirection = direction;
	_rewindStarted = _rewindLast = crl::now();
	_rewindProgress = Clamp01(float64(_position) / _length);
	_seekValue = _rewindProgress;
	_lastSeekApplied = 0;
	_rewindTimer.callEach(kRewindTick);
	ensureFrames();
}

void Screen::stopRewind() {
	if (!_rewindDirection) {
		return;
	}
	_rewindDirection = 0;
	_rewindTimer.cancel();
	applySeek(_rewindProgress);
}

void Screen::click(Id id) {
	const auto instance = Media::Player::instance();
	const auto type = AudioMsgId::Type::Song;
	auto &settings = Core::App().settings();
	switch (id) {
	case Id::Collapse: close(); break;
	case Id::More: showMoreMenu(); break;
	case Id::Profile: toggleSaved(); break;
	case Id::Duration: _showRemaining = !_showRemaining; break;
	case Id::Previous:
		_prevIcon->animate([=] { updateControl(Id::Previous); }, 0, _prevIcon->framesCount() - 1);
		instance->previous(type);
		break;
	case Id::Next:
		_nextIcon->animate([=] { updateControl(Id::Next); }, 0, _nextIcon->framesCount() - 1);
		instance->next(type);
		break;
	case Id::Play: instance->playPause(type); break;
	case Id::Shuffle:
		settings.setPlayerOrderMode(
			(settings.playerOrderMode() == Media::OrderMode::Shuffle)
				? Media::OrderMode::Default
				: Media::OrderMode::Shuffle);
		Core::App().saveSettingsDelayed();
		break;
	case Id::Repeat:
		settings.setPlayerRepeatMode([&] {
			switch (settings.playerRepeatMode()) {
			case Media::RepeatMode::None: return Media::RepeatMode::All;
			case Media::RepeatMode::All: return Media::RepeatMode::One;
			case Media::RepeatMode::One: return Media::RepeatMode::None;
			}
			return Media::RepeatMode::None;
		}());
		Core::App().saveSettingsDelayed();
		break;
	case Id::Speed: {
		const auto current = settings.audioPlaybackSpeed(false);
		const auto next = Media::Player::NextMusicSpeed(current);
		settings.setAudioPlaybackSpeed(next);
		Core::App().saveSettingsDelayed();
		instance->updatePlaybackSpeed();
		applyState(instance->getState(type));
	} break;
	case Id::Lyrics: setMode(1); break;
	case Id::Queue: setMode(2); break;
	case Id::QueueSort:
		_reversed = !_reversed;
		_queueLayer = QPixmap();
		break;
	default: break;
	}
}

void Screen::longPress(Id id) {
	if (id == Id::Shuffle) {
		showOrderMenu();
	} else if (id == Id::Repeat) {
		showRepeatMenu();
	} else if (id == Id::Speed) {
		showSpeedMenu();
	}
	_press[int(id)].to(0.);
	ensureFrames();
}

void Screen::toggleSaved() {
	const auto document = _id.audio();
	if (!document) {
		return;
	}
	auto &music = document->owner().savedMusic();
	if (music.has(document)) {
		music.remove(document);
	} else {
		music.save(document, Data::FileOrigin(_id.contextId()));
	}
	const auto isSaved = !_selectShape[int(Id::Profile)].target;
	_selectShape[int(Id::Profile)].to(isSaved ? 1. : 0.);
	_selectContainer[int(Id::Profile)].to(isSaved ? 1. : 0.);
	ensureFrames();
}

void Screen::showMoreMenu() {
	_menu = base::make_unique_q<Ui::PopupMenu>(this, st::popupMenuWithIcons);
	const auto weak = QPointer<Screen>(this);
	_menu->addAction(
		_detached
			? Tr("Вернуть в основное окно", "Move back to main window")
			: Tr("Открыть в отдельном окне", "Open in separate window"),
		[=] {
			if (weak) {
				QMetaObject::invokeMethod(weak.data(), [=] {
					weak->switchWindow();
				}, Qt::QueuedConnection);
			}
		},
		&st::menuIconNewWindow);
	_menu->addAction(
		Tr("Настройки плеера", "Player settings"),
		[=] {
			if (weak) {
				ShowPlayerSettingsBox(weak->_layers.get(), weak->width(), weak->pal());
			}
		},
		&st::menuIconSettings);
	if (const auto item = currentItem()) {
		_menu->addSeparator();
		const auto controller = _controller;
		const auto fullId = item->fullId();
		const auto stillCurrent = [weak, fullId] {
			return weak && !weak->_closing && weak->_id.contextId() == fullId;
		};
		_menu->addAction(
			saved()
				? Tr("Убрать из профиля", "Remove from profile")
				: Tr("Сохранить в профиль", "Save to profile"),
			[=] {
				if (stillCurrent()) {
					weak->toggleSaved();
				}
			},
			&st::menuIconProfile);
		_menu->addAction(
			Tr("Переслать", "Forward"),
			[=] {
				if (!stillCurrent() || !weak->currentItem()) {
					return;
				}
				if (weak->_detached) {
					ActivatePlayerHost(controller->widget().get());
				}
				Window::ShowForwardMessagesBox(
					controller,
					MessageIdsList{ fullId });
			},
			&st::menuIconForward);
		_menu->addAction(
			Tr("Показать в чате", "Show in chat"),
			[=] {
				if (const auto message = stillCurrent() ? weak->currentItem() : nullptr) {
					weak->close();
					controller->showMessage(message);
					ActivatePlayerHost(controller->widget().get());
				}
			},
			&st::menuIconShowInChat);
	}
	_menu->popup(mapToGlobal(rectOf(Id::More).bottomRight().toPoint()));
}

void Screen::showOrderMenu() {
	_menu = base::make_unique_q<Ui::PopupMenu>(this, st::defaultPopupMenu);
	const auto set = [](Media::OrderMode mode) {
		Core::App().settings().setPlayerOrderMode(mode);
		Core::App().saveSettingsDelayed();
	};
	_menu->addAction(Tr("По порядку", "In order"), [=] {
		set(Media::OrderMode::Default);
	}, nullptr);
	_menu->addAction(Tr("Обратный порядок", "Reverse order"), [=] {
		set(Media::OrderMode::Reverse);
	}, nullptr);
	_menu->addAction(Tr("Перемешать", "Shuffle"), [=] {
		set(Media::OrderMode::Shuffle);
	}, nullptr);
	_menu->popup(mapToGlobal(rectOf(Id::Shuffle).topLeft().toPoint()));
}

void Screen::showRepeatMenu() {
	_menu = base::make_unique_q<Ui::PopupMenu>(this, st::defaultPopupMenu);
	const auto set = [](Media::RepeatMode mode) {
		Core::App().settings().setPlayerRepeatMode(mode);
		Core::App().saveSettingsDelayed();
	};
	_menu->addAction(Tr("Не повторять", "No repeat"), [=] {
		set(Media::RepeatMode::None);
	}, nullptr);
	_menu->addAction(Tr("Повторять плейлист", "Repeat playlist"), [=] {
		set(Media::RepeatMode::All);
	}, nullptr);
	_menu->addAction(Tr("Повторять трек", "Repeat track"), [=] {
		set(Media::RepeatMode::One);
	}, nullptr);
	_menu->popup(mapToGlobal(rectOf(Id::Repeat).topLeft().toPoint()));
}

void Screen::showSpeedMenu() {
	if (_speedPanel) {
		_speedPanel->hideAnimated();
		return;
	}
	const auto weak = QPointer<Screen>(this);
	_speedPanel = Ui::CreateChild<SpeedPanel>(
		this,
		rectOf(Id::Speed),
		[=] { return weak ? weak->pal() : PlayerPalette(); },
		[=](float64 speed) {
			Core::App().settings().setAudioPlaybackSpeed(speed);
			Core::App().saveSettingsDelayed();
			Media::Player::instance()->updatePlaybackSpeed();
			if (weak) {
				weak->applyState(Media::Player::instance()->getState(
					AudioMsgId::Type::Song));
			}
		});
}

void Screen::wheelEvent(QWheelEvent *e) {
	if (_closing || _queueGrab >= 0.) {
		return;
	}
	const auto distance = e->pixelDelta().isNull()
		? e->angleDelta().y() * 0.8
		: float64(e->pixelDelta().y());
	if (_modeValue == 2 && stageRect().contains(e->position())) {
		const auto rows = int(filteredQueue().size());
		const auto max = std::max(
			0.,
			float64(rows * S(56)) - rectOf(Id::QueueRow).height());
		const auto target = std::clamp(_queueScroll.target - distance, 0., max);
		if (anim::Disabled() || !e->pixelDelta().isNull()) {
			_queueScroll.jump(target);
			_queueLayer = QPixmap();
			update(stageRect().toAlignedRect());
		} else {
			_queueScroll.to(target);
			ensureFrames();
		}
	} else if (_modeValue == 1 && stageRect().contains(e->position())) {
		if (!_lyrics.empty() && _lyrics.front().at != kPlainLine) {
			if (!_manualScrollHold.isActive()) {
				update(stageRect().toAlignedRect());
			}
			_manualScrollHold.callOnce(kManualScrollHold);
		}
		_lyricScroll.to(std::clamp(
			_lyricScroll.target - distance,
			0.,
			std::max(0., _lyricsContentHeight)));
		ensureFrames();
	}
}

void Screen::keyPressEvent(QKeyEvent *e) {
	const auto key = e->key();
	if (_closing || (key == Qt::Key_Escape && e->isAutoRepeat())) {
		return;
	}
	if (e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) {
		return RpWidget::keyPressEvent(e);
	}
	if (_modeValue == 2) {
		const auto text = e->text();
		auto changed = true;
		if (key == Qt::Key_Backspace && !_search.isEmpty()) {
			auto boundary = QTextBoundaryFinder(QTextBoundaryFinder::Grapheme, _search);
			boundary.toEnd();
			_search.truncate(std::max<qsizetype>(0, boundary.toPreviousBoundary()));
		} else if (key == Qt::Key_Escape && !_search.isEmpty()) {
			_search.clear();
		} else if (!text.isEmpty()
				&& (text.front().isPrint() || (text.size() > 1
					&& text.front().isHighSurrogate() && text.at(1).isLowSurrogate()))
				&& !(key == Qt::Key_Space && _search.isEmpty())) {
			_search += text;
		} else {
			changed = false;
		}
		if (changed) {
			_queueLayer = QPixmap();
			_queueScroll.jump(0.);
			update(stageRect().toAlignedRect());
			return;
		}
	}
	const auto instance = Media::Player::instance();
	const auto type = AudioMsgId::Type::Song;
	if (key == Qt::Key_Escape) {
		close();
	} else if (key == Qt::Key_Space) {
		if (!e->isAutoRepeat()) {
			instance->playPause(type);
		}
	} else if ((key == Qt::Key_Left || key == Qt::Key_Right) && _length > 0) {
		const auto delta = (key == Qt::Key_Left) ? -5000 : 5000;
		seekToProgress(float64(shownPosition() + delta) / _length);
	} else {
		RpWidget::keyPressEvent(e);
	}
}

void Screen::paintButtonShape(
		QPainter &p,
		Id id,
		QRectF bounds,
		QColor content,
		QColor container,
		QColor selectedContainer,
		bool alwaysContainer,
		float64 pressedRadius,
		float64 selectedRadius,
		int innerSide,
		float64 innerRadius) {
	const auto press = _press[int(id)].value;
	const auto shape = _selectShape[int(id)].value;
	const auto select = Clamp01(_selectContainer[int(id)].value);
	p.setPen(Qt::NoPen);
	if (!alwaysContainer && select == 0. && press <= 0.01) {
		return;
	}
	const auto max = std::min(bounds.width(), bounds.height()) / 2.;
	const auto radius = std::clamp(
		Lerp(Lerp(max, std::min(selectedRadius, max), shape),
			std::min(pressedRadius, max),
			press),
		0.,
		max);
	const auto inner = innerSide
		? std::clamp(Lerp(std::min(innerRadius, radius), radius, shape), 0., radius)
		: radius;
	const auto path = (innerSide == 1)
		? RoundedPath(bounds, inner, radius)
		: (innerSide == 2)
		? RoundedPath(bounds, radius, inner)
		: RoundedPath(bounds, radius, radius);
	const auto base = alwaysContainer ? 1. : select;
	if (base > 0. && container.isValid() && container.alpha()) {
		p.setBrush(Alpha(container, base));
		p.drawPath(path);
	}
	if (select > 0. && selectedContainer.isValid() && selectedContainer.alpha()) {
		p.setBrush(Alpha(selectedContainer, select));
		p.drawPath(path);
	}
	if (press > 0.01) {
		p.setBrush(Alpha(content, 0.1 * Clamp01(press)));
		p.drawPath(path);
	}
}

void Screen::paintEvent(QPaintEvent *e) {
	if (!_closing) {
		auto p = QPainter(this);
		auto hq = PainterHighQualityEnabler(p);
		paintContent(p, e->region());
	}
}

void Screen::paintContent(QPainter &p, const QRegion &region) {
	const auto c = pal();
	const auto dirty = [&](QRectF bounds) {
		return region.intersects(
			bounds.adjusted(-S(2), -S(2), S(2), S(2)).toAlignedRect());
	};
	if (dirty(QRectF(0, 0, width(), _g.headerBottom))) {
		const auto alpha = 1. - _headerAnimation.value(_controlsHidden ? 1. : 0.);
		if (alpha > 0.) {
			p.save();
			p.setOpacity(p.opacity() * alpha);
			paintHeader(p, c);
			p.restore();
		}
	}
	if (dirty(stageRect().adjusted(0, 0, 0, S(16)))) {
		const auto mode = _g.landscape
			? Smooth(std::abs(_panelShift.value))
			: Smooth(_mode.value);
		const auto swapping = _g.landscape && _panelShift.value * _panelShift.target < 0.;
		if (_lyricsAlpha.value > 0.01 && !(swapping && _modeValue == 1)) {
			paintLyrics(p, c, Clamp01(_lyricsAlpha.value) * mode, region);
		}
		if (_queueAlpha.value > 0.01 && !(swapping && _modeValue == 2)) {
			paintQueue(p, c, Clamp01(_queueAlpha.value) * mode, region);
		}
	}
	if (region.intersects(coverBounds())) {
		paintCover(p, c);
	}
	if (dirty(QRectF(_g.paneLeft, _g.titleTop, _g.paneWidth, S(56)))) {
		paintInfo(p, c);
	}
	if (dirty(progressRect())) {
		paintSeek(p, c);
	}
	if (dirty(QRectF(_g.paneLeft, _g.transportTop, _g.paneWidth, S(72)))) {
		paintTransport(p, c);
	}
	if (dirty(QRectF(_g.paneLeft, _g.toolbarTop, _g.paneWidth, S(56)))) {
		paintToolbar(p, c);
	}
}

void PaintBackdropBase(QImage &samples, const BackdropState &s) {
	const auto w = s.viewport.x() / kGradientStep;
	const auto h = s.viewport.y() / kGradientStep;
	const auto background = BackdropColor(s.background);
	samples.fill(background);
	auto q = QPainter(&samples);
	q.translate(0.5, 0.5);
	const auto rect = QRectF(samples.rect()).translated(-0.5, -0.5);
	const auto cover = QPointF(s.cover.x() * w, s.cover.y() * h);
	if (s.background.w() > 0.f) {
		const auto radius = std::max(w, h) * 0.55;
		const auto glow = [&](QPointF center, QColor color, float64 alpha) {
			auto gradient = QRadialGradient(center, radius);
			gradient.setColorAt(0., Alpha(color, alpha));
			gradient.setColorAt(1., Alpha(color, 0.));
			q.fillRect(rect, gradient);
		};
		const auto accent = BackdropColor(s.accent);
		const auto tonal = BackdropColor(s.tonal);
		glow(cover, accent, 0.12);
		glow(QPointF(w * 0.9, h * 0.15), Mix(accent, tonal, 0.5), 0.07);
		glow(QPointF(w * 0.15, h * 0.95), tonal, 0.12);
	}
}

void PaintBackdropMotion(QImage &samples, const BackdropState &s) {
	const auto w = s.viewport.x() / kGradientStep;
	const auto h = s.viewport.y() / kGradientStep;
	const auto background = BackdropColor(s.background);
	auto q = QPainter(&samples);
	q.translate(0.5, 0.5);
	const auto rect = QRectF(samples.rect()).translated(-0.5, -0.5);
	const auto cover = QPointF(s.cover.x() * w, s.cover.y() * h);
	if (s.cover.w() > 0.f) {
		constexpr auto kAlpha = std::array<float64, 3>{ 0.5, 0.45, 0.38 };
		for (auto i = 0; i != 3; ++i) {
			const auto &spot = s.live[i];
			const auto color = BackdropColor(s.glow[i]);
			const auto alpha = kAlpha[i] * s.cover.w();
			auto gradient = QRadialGradient(QPointF(), 1.);
			gradient.setColorAt(0., Alpha(color, alpha));
			gradient.setColorAt(0.35, Alpha(color, alpha * 0.55));
			gradient.setColorAt(0.7, Alpha(color, 0.));
			auto brush = QBrush(gradient);
			brush.setTransform(QTransform::fromTranslate(spot.x() * w, spot.y() * h)
				.scale(w / spot.z(), h / spot.w()));
			q.fillRect(rect, brush);
		}
	}
	const auto presence = s.viewport.w();
	if (presence <= 0.003f) {
		return;
	}
	const auto base = int(s.viewport.z());
	const auto part = s.viewport.z() - base;
	const auto blob = [&](QPointF center, float64 radius, QColor color, float64 alpha) {
		auto gradient = QRadialGradient(center, radius);
		AddSmoothStops(gradient, color, alpha);
		q.fillRect(rect, gradient);
	};
	for (auto i = 0; i != 4; ++i) {
		const auto &shape = s.orbit[i];
		const auto center = QPointF(shape.x() * w, shape.y() * h);
		const auto radius = w / shape.z();
		const auto color = BackdropColor(s.glow[(i + base) % 4]);
		blob(center, radius, color, shape.w() * (1. - part));
		if (part > 0.003f) {
			const auto next = BackdropColor(s.glow[(i + base + 1) % 4]);
			blob(center, radius, next, shape.w() * part);
		}
	}
	if (const auto pulse = s.accent.w(); pulse > 0.003f) {
		blob(
			cover,
			0.7 * w * (1. + pulse * 0.12),
			BackdropColor(s.glow[base % 4]),
			pulse * 0.14 * presence);
	}
	if (const auto bloom = s.tonal.w(); bloom > 0.003f) {
		blob(
			QPointF(0.5 * w, 0.42 * h),
			w * ((1. - bloom) * 0.9 + 0.6),
			Mix(BackdropColor(s.glow[0]), QColor(Qt::white), 0.45),
			bloom * 0.5 * presence);
	}
	auto scrim = QLinearGradient(0, h * 0.52, 0, h);
	scrim.setColorAt(0., Alpha(background, 0.));
	scrim.setColorAt(1., Alpha(background, 0.718 * presence));
	q.fillRect(rect, scrim);
}

// Only round to 8 bits after interpolation. A fixed subpixel threshold avoids flicker.
void ResolveBackdrop(const QImage &samples, QImage &image) {
	constexpr auto k = kGradientStep;
	constexpr int kThreshold[k][k] = {
		{ 0, 48, 12, 60, 3, 51, 15, 63 },
		{ 32, 16, 44, 28, 35, 19, 47, 31 },
		{ 8, 56, 4, 52, 11, 59, 7, 55 },
		{ 40, 24, 36, 20, 43, 27, 39, 23 },
		{ 2, 50, 14, 62, 1, 49, 13, 61 },
		{ 34, 18, 46, 30, 33, 17, 45, 29 },
		{ 10, 58, 6, 54, 9, 57, 5, 53 },
		{ 42, 26, 38, 22, 41, 25, 37, 21 },
	};
	const auto width = image.width();
	for (auto y = 0; y != image.height(); ++y) {
		const auto top = reinterpret_cast<const QRgba64*>(samples.constScanLine(y / k));
		const auto bottom = reinterpret_cast<const QRgba64*>(samples.constScanLine(y / k + 1));
		const auto row = reinterpret_cast<QRgb*>(image.scanLine(y));
		const auto &thresholds = kThreshold[y % k];
#if defined(__SSE2__) || defined(_M_X64)
		// Blend two RGBX64 samples at once in Q8.7. Interpolating from the
		// nearest endpoint keeps each signed fractional weight within 16 bits.
		const auto pair = [](const QRgba64 *p) {
			const auto rgba = _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
			return _mm_mulhi_epu16(rgba, _mm_set1_epi16(32641));
		};
		const auto both = [](int a, int b) {
			const auto left = short(a);
			const auto right = short(b);
			return _mm_setr_epi16(left, left, left, left, right, right, right, right);
		};
		const auto dither = [&](int i) {
			return both(2 * thresholds[i] + 1, 2 * thresholds[i + 1] + 1);
		};
		// The same eight dither thresholds repeat across the scanline.
		// Build their SIMD pairs once, outside the per-cell loop.
		const auto d0 = dither(0);
		const auto d2 = dither(2);
		const auto d4 = dither(4);
		const auto d6 = dither(6);
		const auto dy = y % k;
		const auto wy = _mm_set1_epi16(short((dy < 4 ? dy : dy - 8) * 8192));
		const auto draw = [&](int x, QRgb *dest) {
			const auto a = pair(top + x / k);
			const auto b = pair(bottom + x / k);
			const auto v = _mm_add_epi16(
				dy < 4 ? a : b,
				_mm_mulhi_epi16(_mm_sub_epi16(b, a), wy));
			// Change RGBA to BGRA once after interpolating both rows.
			constexpr auto order = _MM_SHUFFLE(3, 0, 1, 2);
			const auto low = _mm_shufflelo_epi16(v, order);
			const auto swizzled = _mm_shufflehi_epi16(low, order);
			const auto left = _mm_unpacklo_epi64(swizzled, swizzled);
			const auto right = _mm_unpackhi_epi64(swizzled, swizzled);
			const auto delta = _mm_sub_epi16(right, left);
			const auto resolve = [&](int i, __m128i threshold) {
				const auto first = (i < 4 ? i : i - 8) * 8192;
				const auto wx = both(first, first + 8192);
				const auto base = i < 4 ? left : right;
				const auto rgb = _mm_add_epi16(base, _mm_mulhi_epi16(delta, wx));
				return _mm_srli_epi16(_mm_add_epi16(rgb, threshold), 7);
			};
			const auto lo = _mm_packus_epi16(resolve(0, d0), resolve(2, d2));
			const auto hi = _mm_packus_epi16(resolve(4, d4), resolve(6, d6));
			_mm_storeu_si128(reinterpret_cast<__m128i*>(dest), lo);
			_mm_storeu_si128(reinterpret_cast<__m128i*>(dest + 4), hi);
		};
		auto x = 0;
		for (; x + k <= width; x += k) {
			draw(x, row + x);
		}
		if (x < width) {
			auto tail = std::array<QRgb, k>();
			draw(x, tail.data());
			std::copy_n(tail.data(), width - x, row + x);
		}
#else
		const auto vertical = [&](int x) {
			const auto a = k - y % k;
			const auto b = y % k;
			return std::array<int, 3>{
				top[x].red() * a + bottom[x].red() * b,
				top[x].green() * a + bottom[x].green() * b,
				top[x].blue() * a + bottom[x].blue() * b,
			};
		};
		auto left = vertical(0);
		for (auto x = 0; x < width; x += k) {
			const auto right = vertical(x / k + 1);
			for (auto i = 0; i != std::min(k, width - x); ++i) {
				const auto dither = thresholds[i] * 257 + 128;
				const auto channel = [&](int c) {
					const auto sum = left[c] * (k - i) + right[c] * i;
					return (sum + dither) / (k * k * 257);
				};
				row[x + i] = qRgb(channel(0), channel(1), channel(2));
			}
			left = right;
		}
#endif
	}
}

void Screen::paintBackdropCpu(QPainter &p) {
	const auto dpr = p.device()->devicePixelRatioF();
	const auto pixels = size() * dpr;
	if (pixels.isEmpty()) {
		return;
	}
	if (_background.size() != pixels) {
		_background = QImage(pixels, QImage::Format_RGB32);
		_backgroundDirty = _baseDirty = true;
	}
	if (_backgroundDirty) {
		auto timer = QElapsedTimer();
		timer.start();
		const auto state = backdropState(pixels);
		constexpr auto k = kGradientStep;
		const auto grid = QSize(
			(pixels.width() + k - 1) / k + 1,
			(pixels.height() + k - 1) / k + 1);
		if (_samples.size() != grid || _baseSamples.size() != grid) {
			_samples = QImage(grid, QImage::Format_RGBX64);
			_baseSamples = QImage(grid, QImage::Format_RGBX64);
			_baseDirty = true;
		}
		if (_background.isNull() || _samples.isNull() || _baseSamples.isNull()) {
			p.fillRect(rect(), BackdropColor(state.background));
			return;
		}
		if (state.background.w() == 0.f
			&& state.cover.w() == 0.f
			&& state.viewport.w() <= 0.003f) {
			_background.fill(BackdropColor(state.background));
		} else {
			if (_baseDirty) {
				PaintBackdropBase(_baseSamples, state);
				_baseDirty = false;
			}
			if (state.cover.w() > 0.f || state.viewport.w() > 0.003f) {
				std::memcpy(
					_samples.bits(),
					_baseSamples.constBits(),
					size_t(_samples.sizeInBytes()));
				PaintBackdropMotion(_samples, state);
				ResolveBackdrop(_samples, _background);
			} else {
				ResolveBackdrop(_baseSamples, _background);
			}
		}
		_backgroundDirty = false;
		const auto cost = timer.nsecsElapsed() / 1000000.;
		_rasterCost = (_rasterCost > 0.) ? Lerp(_rasterCost, cost, 0.125) : cost;
	}
	_background.setDevicePixelRatio(dpr);
	p.drawImage(0, 0, _background);
}

bool Screen::rhythmActive() const {
	return _playing && Extera::Bool(u"player_rhythm"_q)
		&& !anim::Disabled() && !Extera::Bool(u"weak_device_mode"_q);
}

bool Screen::liveActive() const {
	return Extera::Bool(u"player_live_gradient"_q)
		&& !anim::Disabled() && !Extera::Bool(u"weak_device_mode"_q);
}

// RhythmBackground of exteraGram: four soft blobs orbiting the middle,
// breathing with the bass, mids and highs, flaring on beats.
void Screen::stepRhythm() {
	const auto now = crl::now();
	const auto dt = _rhythmLast
		? std::clamp((now - _rhythmLast) / 1000., 0., 0.12)
		: 0.;
	_rhythmLast = now;
	const auto animating = rhythmActive();
	auto energy = 0.;
	auto bass = 0.;
	auto mid = 0.;
	auto high = 0.;
	if (animating) {
		const auto speed = Core::App().settings().audioPlaybackSpeed(false);
		const auto position = _position
			+ crl::time((now - _positionAt) * speed);
		_rhythmState.clearEvents();
		Rhythm::Read(position, _rhythmState);
		const auto &state = _rhythmState;
		// Respond to transients even before the tempo tracker locks on.
		const auto attack = std::clamp(std::max({
			(state.bass - _bass) * 2.4,
			(state.energy - _energy) * 1.8,
			state.hat * 0.45,
		}), 0., 1.);
		_impact = std::max(_impact, attack * 0.52);
		if (state.beat > 0.f) {
			const auto strength = std::min(1., state.beat / 0.7);
			_impact = std::max(
				_impact,
				state.downbeat ? strength : strength * 0.65);
			_surge = std::max(
				_surge,
				state.downbeat ? strength * 1.6 : state.beat * 0.6);
		}
		_colorTarget += state.phrases;
		if (state.drop) {
			_drop = 0.16;
			_surge = std::max(_surge, 3.);
		}
		_bpm = state.bpm;
		energy = state.energy;
		bass = state.bass;
		mid = state.mid;
		high = state.high;
		_targetIntensity = state.intensity;
	}
	_presence = Approach(_presence, animating ? 1. : 0., dt, 0.25, 0.1);
	_energy = Approach(_energy, energy, dt, 0.12, 0.35);
	_bass = Approach(_bass, bass, dt, 0.04, 0.22);
	_mid = Approach(_mid, mid, dt, 0.08, 0.3);
	_high = Approach(_high, high, dt, 0.05, 0.25);
	_intensity = Approach(
		_intensity,
		animating ? _targetIntensity : 0.5,
		dt,
		1.2,
		1.2);
	_pulse = Approach(_pulse, _impact, dt, 0.075, 0.21);
	_impact *= std::exp(-dt / 0.16);
	_surge *= std::exp(-dt / 0.3);
	_bloom = Approach(_bloom, _drop, dt, 0.16, 0.55);
	_drop *= std::exp(-dt / 0.65);
	_colorShift = Approach(_colorShift, _colorTarget, dt, 0.7, 0.7);
	if (_colorTarget >= 4 && _colorShift >= 4.) {
		_colorTarget -= 4;
		_colorShift -= 4.;
	}
	const auto factor = _intensity * 0.8 + 0.6;
	const auto spin = animating
		? ((_bpm > 0.)
			? (_bpm / 60. / 16.) * factor
			: _energy * 0.06 + 0.02)
		: 0.;
	_spin = Approach(_spin, spin, dt, 0.6, 0.6);
	_rhythmAngle = std::fmod(
		_rhythmAngle + dt * _spin * (_surge * 0.65 + 1.) * 2. * M_PI
			* (std::clamp(Extera::Int(u"player_rhythm_speed"_q), 0, 200) / 100.),
		120. * M_PI);
}

void Screen::paintHeader(QPainter &p, const PlayerPalette &c) {
	if (!_detached) {
		const auto collapse = rectOf(Id::Collapse);
		paintButtonShape(p, Id::Collapse, collapse, c.text, QColor(), QColor(), false, D(12.), D(12.));
		DrawIcon(p, u"arrow_more.png"_q, collapse.center(), S(24), c.text);
	}
	const auto more = rectOf(Id::More);
	paintButtonShape(p, Id::More, more, c.text, QColor(), QColor(), false, D(12.), D(12.));
	DrawIcon(p, u"ic_ab_other.png"_q, more.center(), S(24), c.text);
	const auto width = _g.contentWidth - S(68) * 2;
	const auto left = _g.contentLeft + S(68);
	const auto count = int(_queue.items.size());
	const auto subtitle = (_queue.index >= 0 && count > 1)
		? Extera::Text(
			QString::fromUtf8("Трек %1 из %2").arg(_queue.index + 1).arg(count),
			QString("Track %1 of %2").arg(_queue.index + 1).arg(count))
		: QString();
	const auto titleFont = Font(16, true);
	const auto subFont = Font(13, false);
	const auto total = titleFont->height + (subtitle.isEmpty() ? 0 : subFont->height);
	const auto top = _g.contentTop + (S(56) - total) / 2;
	p.setPen(c.text);
	p.setFont(titleFont->f);
	p.drawText(
		QRect(left, top, width, titleFont->height),
		Qt::AlignCenter,
		titleFont->elided(_source, width));
	if (!subtitle.isEmpty()) {
		p.setPen(c.textSecondary);
		p.setFont(subFont->f);
		p.drawText(
			QRect(left, top + titleFont->height, width, subFont->height),
			Qt::AlignCenter,
			subtitle);
	}
}

void Screen::paintCover(QPainter &p, const PlayerPalette &c) {
	const auto mode = _g.landscape ? (_g.coverSize < S(64) ? 1. : 0.) : Clamp01(_mode.value);
	auto rect = coverRect();
	if (rect.width() <= 1.) {
		return;
	}
	const auto pause = Lerp(_pause.value, 1., mode);
	const auto dragK = Clamp01(std::abs(_drag.value) / std::max(1., rect.width()));
	const auto scale = pause * Lerp(1., 0.86, dragK);
	const auto center = rect.center() + QPointF(_drag.value * (1. - mode), 0.);
	rect = QRectF(
		center.x() - rect.width() * scale / 2.,
		center.y() - rect.height() * scale / 2.,
		rect.width() * scale,
		rect.height() * scale);
	const auto radius = Lerp(D(28.), D(14.), mode) * scale;
	p.save();
	p.setOpacity(p.opacity() * Lerp(1., 0.55, dragK));
	if (_hasCover && !_coverPix.isNull()) {
		const auto ratio = style::DevicePixelRatio();
		const auto want = int(std::ceil(std::max(_g.coverSize, 1.) * ratio));
		const auto rescale = std::abs(want - _coverScaledSize) > 2
			|| _coverScaled.isNull();
		if (rescale) {
			_coverRounded = QPixmap();
			_coverScaledSize = want;
			_coverScaled = _coverPix.scaled(
				want,
				want,
				Qt::IgnoreAspectRatio,
				Qt::SmoothTransformation);
		}
		const auto draw = [&](QPainter &q, QRectF bounds) {
			auto path = QPainterPath();
			path.addRoundedRect(bounds, radius, radius);
			q.setClipPath(path);
			q.setRenderHint(QPainter::SmoothPixmapTransform);
			q.drawPixmap(bounds, _coverScaled, QRectF(_coverScaled.rect()));
		};
		// A live backdrop invalidates the translucent foreground every tick.
		// Reuse the rounded image only at rest, preserving subpixel placement.
		const auto dpr = p.device()->devicePixelRatioF();
		if (!rescale && !_panelShift.running && !_mode.running && !_pause.running
				&& !_drag.running && !_dragging && rect.width() * dpr <= 2048.) {
			const auto origin = QPointF(
				std::floor(rect.left() * dpr) / dpr,
				std::floor(rect.top() * dpr) / dpr);
			const auto local = rect.translated(-origin);
			if (_coverRounded.isNull() || _coverRounded.devicePixelRatioF() != dpr
					|| _roundedRect != local || _roundedRadius != radius) {
				_roundedRect = local;
				_roundedRadius = radius;
				_coverRounded = QPixmap(
					int(std::ceil(local.right() * dpr)),
					int(std::ceil(local.bottom() * dpr)));
				if (!_coverRounded.isNull()) {
					_coverRounded.setDevicePixelRatio(dpr);
					_coverRounded.fill(Qt::transparent);
					auto q = QPainter(&_coverRounded);
					q.setRenderHint(QPainter::Antialiasing);
					draw(q, local);
				}
			}
			if (!_coverRounded.isNull()) {
				p.drawPixmap(origin, _coverRounded);
			} else {
				draw(p, rect);
			}
		} else {
			draw(p, rect);
		}
	} else {
		p.setPen(Qt::NoPen);
		p.setBrush(c.tonal);
		auto path = QPainterPath();
		path.addRoundedRect(rect, radius, radius);
		p.drawPath(path);
		const auto note = rect.width() * 0.33;
		const auto spin = _coverLoading
			? (crl::now() % 1600) / 1600. * 2 * M_PI
			: 0.;
		if (_coverLoading && rect.width() > D(80.)) {
			auto petals = QPainterPath();
			const auto center = rect.center();
			const auto base = rect.width() * 0.08;
			for (auto i = 0; i <= 96; ++i) {
				const auto t = i / 96. * 2 * M_PI;
				const auto r = base * (1. + 0.16 * std::cos(9 * t));
				const auto point = QPointF(
					center.x() + std::cos(t + spin) * r,
					center.y() + std::sin(t + spin) * r);
				if (i) {
					petals.lineTo(point);
				} else {
					petals.moveTo(point);
				}
			}
			p.setBrush(c.onTonal);
			p.drawPath(petals);
		} else {
			p.setPen(c.onTonal);
			p.setFont(Font(std::max(8, int(note / style::Scale() * 100)), true)->f);
			p.drawText(rect, Qt::AlignCenter, QString(QChar(0x266A)));
		}
	}
	p.restore();
}

void Screen::paintInfo(QPainter &p, const PlayerPalette &c) {
	const auto mode = _g.landscape ? (_g.coverSize < S(64) ? 1. : 0.) : Clamp01(_mode.value);
	const auto shift = (_g.compactCoverSize + S(16)) * mode;
	const auto left = _g.paneLeft + S(20) + shift;
	const auto width = int(_g.textWidth - shift);
	const auto titleFont = Font(20, true);
	p.setPen(c.text);
	p.setFont(titleFont->f);
	p.drawText(
		QRectF(left, _g.titleTop, width, S(28)),
		Qt::AlignLeft | Qt::AlignVCenter,
		titleFont->elided(_title, width));
	const auto artistFont = Font(16, false);
	p.setPen(c.textSecondary);
	p.setFont(artistFont->f);
	p.drawText(
		QRectF(left, _g.titleTop + S(26), width, S(28)),
		Qt::AlignLeft | Qt::AlignVCenter,
		artistFont->elided(_artist, width));

	const auto profile = rectOf(Id::Profile);
	paintButtonShape(p, Id::Profile, profile, c.text, QColor(), c.tonal, false, D(12.), D(12.));
	const auto on = Clamp01(_selectContainer[int(Id::Profile)].value);
	const auto ink = Mix(c.text, c.onTonal, on);
	DrawIcon(
		p,
		(on > 0.5) ? u"media_like_active.png"_q : u"media_like.png"_q,
		profile.center(),
		S(24),
		ink);
}

void Screen::paintSeek(QPainter &p, const PlayerPalette &c) {
	const auto rect = seekRect();
	const auto centerY = rect.bottom() - D(16.);
	const auto from = rect.left() + D(2.);
	const auto to = rect.right() - D(2.);
	const auto progress = (_seeking || _rewindDirection)
		? _seekValue
		: ((_length > 0) ? Clamp01(float64(shownPosition()) / _length) : 0.);
	const auto x = Lerp(from, to, progress);
	const auto handle = _handle.value;
	const auto gap = handle / 2. + D(4.);
	const auto stroke = D(4.);

	p.setBrush(Qt::NoBrush);
	if (x + gap < to) {
		p.setPen(QPen(c.track, stroke, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(QPointF(x + gap, centerY), QPointF(to, centerY));
	}
	if (x - gap > from) {
		const auto fade = (progress < 0.1)
			? progress / 0.1
			: (progress > 0.9)
			? (1. - progress) / 0.1
			: 1.;
		const auto amplitude = std::max(0., _amplitude.value) * Clamp01(fade);
		const auto end = x - gap;
		if (amplitude < D(0.25)) {
			// A near-flat polyline of tiny round-joined steps strokes as beads.
			p.setPen(QPen(c.accent, stroke, Qt::SolidLine, Qt::RoundCap));
			p.drawLine(QPointF(from, centerY), QPointF(end, centerY));
		} else {
			const auto k = 2. * M_PI / D(40.);
			const auto step = std::max(D(1.5), 1.);
			auto path = QPainterPath();
			path.moveTo(from, centerY + amplitude * std::sin(-_wavePhase));
			for (auto px = from + step; px < end; px += step) {
				path.lineTo(px, centerY + amplitude * std::sin((px - from) * k - _wavePhase));
			}
			path.lineTo(end, centerY + amplitude * std::sin((end - from) * k - _wavePhase));
			p.setPen(QPen(c.accent, stroke, Qt::SolidLine, Qt::RoundCap, Qt::BevelJoin));
			p.drawPath(path);
		}
	}
	p.setPen(Qt::NoPen);
	p.setBrush(c.accent);
	const auto handleHeight = D(18.);
	p.drawRoundedRect(
		QRectF(x - handle / 2., centerY - handleHeight / 2., handle, handleHeight),
		handle / 2.,
		handle / 2.);

	const auto bubble = Clamp01(_bubble.value);
	if (bubble > 0.01 && _length > 0) {
		const auto label = Ui::FormatDurationText(crl::time(progress * _length) / 1000);
		const auto font = Font(13, true);
		const auto w = font->width(label) + D(20.);
		const auto h = D(26.);
		const auto left = std::clamp(x - w / 2., rect.left() - D(4.), rect.right() - w + D(4.));
		const auto top = centerY - D(30.) - h + D(2.);
		const auto scale = bubble * 0.4 + 0.6;
		p.save();
		p.translate(x, centerY - D(16.));
		p.scale(scale, scale);
		p.translate(-x, -(centerY - D(16.)));
		p.setOpacity(p.opacity() * bubble);
		p.setBrush(c.accent);
		p.drawRoundedRect(QRectF(left, top, w, h), h / 2., h / 2.);
		p.setPen(c.onAccent);
		p.setFont(font->f);
		p.drawText(QRectF(left, top, w, h), Qt::AlignCenter, label);
		p.restore();
	}

	const auto timeFont = Font(12, false);
	p.setFont(timeFont->f);
	p.setPen(c.textSecondary);
	const auto shown = crl::time(progress * _length);
	p.drawText(
		QRectF(_g.paneLeft + S(20), _g.timesTop, S(120), S(18)),
		Qt::AlignLeft | Qt::AlignVCenter,
		Ui::FormatDurationText(shown / 1000));
	const auto right = _showRemaining
		? (u"-"_q + Ui::FormatDurationText(std::max(crl::time(0), _length - shown) / 1000))
		: Ui::FormatDurationText(_length / 1000);
	p.drawText(rectOf(Id::Duration), Qt::AlignRight | Qt::AlignVCenter, right);
}

void Screen::paintTransport(QPainter &p, const PlayerPalette &c) {
	const auto &settings = Core::App().settings();
	const auto instance = Media::Player::instance();
	const auto type = AudioMsgId::Type::Song;

	const auto toggle = [&](Id id, bool on) {
		const auto rect = rectOf(id);
		paintButtonShape(p, id, rect, c.text, QColor(), c.tonal, false, D(12.), D(12.));
		const auto ink = Mix(c.text, c.onTonal, Clamp01(_selectContainer[int(id)].value));
		const auto name = (id == Id::Shuffle)
			? u"player_new_shuffle.svg"_q
			: (on && settings.playerRepeatMode() == Media::RepeatMode::One)
			? u"player_new_repeatone.svg"_q
			: u"player_new_repeatall.svg"_q;
		DrawIcon(p, name, rect.center(), S(28), ink);
	};
	toggle(Id::Shuffle, settings.playerOrderMode() != Media::OrderMode::Default);
	toggle(Id::Repeat, settings.playerRepeatMode() != Media::RepeatMode::None);

	const auto skip = [&](int index, bool enabled) {
		const auto rect = controlRect(index);
		const auto radius = std::min(_radii[index].value, std::min(rect.width(), rect.height()) / 2.);
		p.setPen(Qt::NoPen);
		p.setBrush(c.tonal);
		p.drawRoundedRect(rect, radius, radius);
		const auto icon = index ? _nextIcon.get() : _prevIcon.get();
		const auto color = Alpha(c.onTonal, enabled ? 1. : 0.4);
		const auto size = S(20);
		p.save();
		p.translate(rect.center());
		if (index) {
			p.rotate(180.);
		}
		icon->paint(p, -size / 2, -size / 2, color);
		p.restore();
	};
	skip(0, instance->previousAvailable(type));
	skip(2, instance->nextAvailable(type));

	const auto rect = controlRect(1);
	const auto radius = std::min(_radii[1].value, std::min(rect.width(), rect.height()) / 2.);
	p.setPen(Qt::NoPen);
	p.setBrush(c.accent);
	p.drawRoundedRect(rect, radius, radius);
	const auto center = rect.center();
	p.setBrush(c.onAccent);
	const auto k = Clamp01(_playIcon.value);
	if (_loading && !_playing) {
		const auto spin = (crl::now() % 1000) / 1000. * 360.;
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c.onAccent, D(3.), Qt::SolidLine, Qt::RoundCap));
		p.drawArc(QRectF(center.x() - D(13.), center.y() - D(13.), D(26.), D(26.)), int(-spin * 16), 270 * 16);
		return;
	}
	// The triangle splits in two halves that slide into the pause bars.
	const auto size = D(28.);
	const auto x0 = center.x() - size * 0.30;
	const auto x1 = center.x() + size * 0.40;
	const auto xm = (x0 + x1) / 2.;
	const auto top = center.y() - size * 0.36;
	const auto bottom = center.y() + size * 0.36;
	const auto mid = center.y();
	const auto midTop = top + (mid - top) * 0.5;
	const auto midBottom = bottom - (bottom - mid) * 0.5;
	const auto bar = size * 0.2;
	const auto gap = size * 0.15;
	const auto lerp = [&](QPointF a, QPointF b) {
		return QPointF(Lerp(a.x(), b.x(), k), Lerp(a.y(), b.y(), k));
	};
	const auto barLeft = center.x() - gap / 2. - bar;
	const auto barRight = center.x() + gap / 2.;
	const auto barTop = center.y() - size * 0.33;
	const auto barBottom = center.y() + size * 0.33;
	auto left = QPainterPath();
	left.moveTo(lerp({ x0, top }, { barLeft, barTop }));
	left.lineTo(lerp({ xm, midTop }, { barLeft + bar, barTop }));
	left.lineTo(lerp({ xm, midBottom }, { barLeft + bar, barBottom }));
	left.lineTo(lerp({ x0, bottom }, { barLeft, barBottom }));
	left.closeSubpath();
	auto right = QPainterPath();
	right.moveTo(lerp({ xm, midTop }, { barRight, barTop }));
	right.lineTo(lerp({ x1, mid }, { barRight + bar, barTop }));
	right.lineTo(lerp({ x1, mid }, { barRight + bar, barBottom }));
	right.lineTo(lerp({ xm, midBottom }, { barRight, barBottom }));
	right.closeSubpath();
	p.setPen(QPen(c.onAccent, D(2.), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(c.onAccent);
	p.drawPath(left);
	p.drawPath(right);
}

void Screen::paintToolbar(QPainter &p, const PlayerPalette &c) {
	const auto speedBounds = rectOf(Id::Speed);
	const auto speed = speedBounds.adjusted(0, D(6.), 0, -D(6.));
	paintButtonShape(p, Id::Speed, speed, c.text, QColor(), c.tonal, false, D(12.), D(24.));
	const auto outline = 1. - Clamp01(_selectContainer[int(Id::Speed)].value);
	if (outline > 0.01) {
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(Alpha(c.textSecondary, 0.6 * outline), D(1.5)));
		const auto r = speed.height() / 2.;
		p.drawRoundedRect(speed.adjusted(D(0.75), D(0.75), -D(0.75), -D(0.75)), r, r);
	}
	const auto value = Core::App().settings().audioPlaybackSpeed(false);
	p.setPen(Mix(c.text, c.onTonal, 1. - outline));
	p.setFont(Font(14, true)->f);
	p.drawText(speed, Qt::AlignCenter, QString::number(value, 'g', 3) + u"x"_q);

	const auto segment = [&](Id id, int side) {
		const auto rect = rectOf(id);
		paintButtonShape(p, id, rect, c.onTonal, c.tonal, c.accent, true, D(12.), D(24.), side, D(6.));
		const auto ink = Mix(c.onTonal, c.onAccent, Clamp01(_selectContainer[int(id)].value));
		DrawIcon(
			p,
			(id == Id::Lyrics)
				? u"formatting_quote.svg"_q
				: u"player_new_queue.svg"_q,
			rect.center(),
			S(24),
			ink);
	};
	segment(Id::Lyrics, 2);
	segment(Id::Queue, 1);
}

void Screen::paintLyrics(
		QPainter &p,
		const PlayerPalette &c,
		float64 alpha,
		const QRegion &dirty) {
	const auto stage = stageRect();
	p.save();
	p.setOpacity(p.opacity() * alpha);
	p.translate(0, (1. - Clamp01(_lyricsAlpha.value)) * D(16.));
	p.setClipRect(stage);
	_lineRects.clear();

	const auto message = [&](const QString &title, const QString &text) {
		const auto titleFont = Font(20, true);
		const auto textFont = Font(14, false);
		p.setPen(c.text);
		p.setFont(titleFont->f);
		const auto middle = stage.center().y();
		p.drawText(QRectF(stage.left() + S(32), middle - S(30), stage.width() - S(64), S(28)), Qt::AlignCenter, title);
		p.setPen(c.textSecondary);
		p.setFont(textFont->f);
		p.drawText(QRectF(stage.left() + S(32), middle + S(2), stage.width() - S(64), S(60)), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, text);
	};
	if (_lyricsState == LyricsState::Loading) {
		const auto now = crl::now();
		const auto center = stage.center();
		const auto size = D(9.) / 2.;
		for (auto i = 0; i != 3; ++i) {
			const auto t = (((now - i * 180) % 1400) + 1400) % 1400 / 1400.;
			const auto pulse = 0.5 - std::cos(t * 2 * M_PI) * 0.5;
			p.setPen(Qt::NoPen);
			p.setBrush(Alpha(c.text, pulse * 0.55 + 0.45));
			p.drawEllipse(QPointF(center.x() + (i - 1) * (D(9.) + D(7.)), center.y()), size * (pulse * 0.45 + 0.7), size * (pulse * 0.45 + 0.7));
		}
		p.restore();
		return;
	} else if (_lyricsState == LyricsState::NotFound) {
		message(Tr("Текст не найден", "Lyrics not found"), Tr("Для этого трека пока нет текста.", "There are no lyrics for this track yet."));
		p.restore();
		return;
	} else if (_lyricsState == LyricsState::Offline) {
		message(Tr("Тексты из сети выключены", "Online lyrics are off"), Tr("Включите их в настройках плеера.", "Turn them on in the player settings."));
		p.restore();
		return;
	}

	const auto side = S(20);
	const auto width = int(stage.width()) - side * 2;
	const auto initial = _layouts.empty();
	layoutLyrics(width);
	const auto padding = D(11.);
	const auto current = std::max(_lyricIndex, 0);
	const auto currentCenter = (current < int(_layoutTop.size()))
		? (_layoutTop[current] + _layoutHeight[current] / 2.)
		: 0.;
	const auto plain = !_lyrics.empty() && (_lyrics.front().at == kPlainLine);
	// Keep the first and last timed phrases centred, including after a seek.
	const auto focusY = (_g.landscape && _g.coverSize >= S(64))
		? _g.coverTop + _g.coverSize * 0.5 - stage.top()
		: stage.height() * 0.5;
	const auto inset = plain ? D(48.) : focusY;
	_lyricsContentHeight = plain
		? std::max(0., _layoutTotal + 2. * inset + D(36.) - stage.height())
		: _layoutTotal;
	if (!plain && !_manualScrollHold.isActive()) {
		const auto target = currentCenter;
		if (initial || anim::Disabled() || std::abs(_lyricScroll.value - target) > stage.height()) {
			_lyricScroll.jump(target);
		} else if (std::abs(_lyricScroll.target - target) > 0.5) {
			_lyricScroll.to(target);
			ensureFrames();
		}
	}
	const auto scroll = _lyricScroll.value;

	const auto progressMode = Extera::Bool(u"player_line_progress"_q);
	const auto glowStrength = (!plain && Extera::Bool(u"player_lyrics_soft_glow"_q))
		? std::clamp(Extera::Int(u"player_lyrics_glow_strength"_q), 0, 200) / 100.
		: 0.;
	auto progress = 0.;
	auto release = 1.;
	if (!plain && _lyricIndex >= 0 && _lyricIndex < int(_lyrics.size())) {
		const auto from = _lyrics[_lyricIndex].at;
		const auto last = (_lyricIndex + 1 == int(_lyrics.size()));
		const auto end = last ? _length : _lyrics[_lyricIndex + 1].at;
		// Avoid stretching the last lyric across a long instrumental outro.
		const auto to = !last ? end
			: (end > from) ? std::min(end, from + 4000)
			: (from + 4000);
		const auto position = shownPosition();
		progress = (to > from) ? Clamp01(float64(position - from) / (to - from)) : 1.;
		if (end > from) {
			release = Smooth((end - position) / std::min(240., (end - from) * 0.25));
		}
	}

	const auto fade = D(48.);
	const auto offset = scroll - inset;
	const auto cullLines = p.worldTransform().isIdentity();
	const auto at = std::lower_bound(_layoutTop.begin(), _layoutTop.end(), offset);
	const auto first = std::max(0, int(at - _layoutTop.begin()) - 1);
	for (auto i = first; i != int(_layouts.size()); ++i) {
		const auto &layout = *_layouts[i];
		const auto height = _layoutHeight[i];
		const auto top = stage.top() + _layoutTop[i] - offset;
		if (top > stage.bottom()) {
			break;
		}
		if (top + height < stage.top()) {
			continue;
		}
		_lineRects.emplace_back(i, QRectF(stage.left() + side, top, width, height));
		if (cullLines && !dirty.intersects(QRectF(
				stage.left(), top - D(16.), stage.width(), height + D(32.)).toAlignedRect())) {
			continue;
		}
		const auto edgeDistance = std::min(
			(top + height / 2.) - stage.top(),
			stage.bottom() - (top + height / 2.));
		const auto edgeAlpha = Clamp01(edgeDistance / fade);
		if (edgeAlpha <= 0.) {
			continue;
		}
		const auto active = (i == _lyricIndex);
		const auto level = (i < int(_lineLevel.size())) ? _lineLevel[i] : 0.28;
		const auto focus = plain ? 1. : Smooth((level - 0.28) / 0.72);
		const auto center = QPointF(stage.center().x(), top + height * 0.5);
		const auto distance = std::abs(center.y() - stage.top() - focusY);
		const auto falloff = (plain || _manualScrollHold.isActive())
			? 1.
			: Lerp(1., 0.16, Smooth(distance / std::max(D(180.), stage.height() * 0.42)));
		const auto opacity = level * edgeAlpha * falloff;
		const auto scale = Lerp(0.86, 1., focus);
		p.save();
		const auto origin = QPointF(stage.left() + side, top + padding);
		p.translate(center);
		p.scale(scale, scale);
		p.translate(-center);
		const auto sweep = active && progressMode && !plain;
		const auto glow = active && glowStrength > 0.;
		const auto ratio = p.device()->devicePixelRatioF();
		const auto cacheInk = active && !plain && layout.font().pixelSize() * ratio > 64.;
		if ((glow || cacheInk) && (_lyricRowsIndex != i
				|| _lyricRowsRatio != ratio || _lyricRowsGlow != glow)) {
			_lyricRowsIndex = i;
			_lyricRowsRatio = ratio;
			_lyricRowsGlow = glow;
			_lyricRows.clear();
			auto budget = 1024 * 1024; // Two 32-bit images per layer, 8 MiB total.
			for (auto l = 0; l != layout.lineCount(); ++l) {
				const auto line = layout.lineAt(l);
				auto &row = _lyricRows.emplace_back();
				if (glow) {
					row.glow = MakeLyricLayer(line, budget);
				}
				if (cacheInk) {
					row.ink = MakeLyricLayer(line, budget, ratio);
				}
			}
		}
		const auto direction = (sweep && layout.text().isRightToLeft()) ? -1 : 1;
		const auto radius = D(16.);
		auto total = 0.;
		if (sweep) {
			for (auto l = 0; l != layout.lineCount(); ++l) {
				total += layout.lineAt(l).naturalTextWidth();
			}
		}
		auto remain = Lerp(-radius, total + radius, progress);
		for (auto l = 0; l != layout.lineCount(); ++l) {
			const auto line = layout.lineAt(l);
			const auto along = remain;
			auto edge = std::optional<float64>();
			if (sweep) {
				const auto box = line.naturalTextRect();
				edge = (direction > 0) ? box.left() + remain : box.right() - remain;
				remain -= line.naturalTextWidth();
			}
			if (glow) {
				const auto light = c.text.lightnessF() < 0.5;
				PaintLyricGlow(p, _lyricRows[l].glow, origin,
					Mix(c.text, c.accent, light ? 0.32 : 0.16),
					opacity * focus * release * (light ? 0.60 : 1.),
					glowStrength, edge, direction);
			}
			if (edge && along <= -radius) {
				p.setPen(Alpha(c.text, opacity * Lerp(1., 0.48, focus)));
			} else if (edge && along < line.naturalTextWidth() + radius) {
				const auto x = origin.x() + *edge;
				auto gradient = QLinearGradient(
					x - direction * radius, 0., x + direction * radius, 0.);
				gradient.setColorAt(0., Alpha(c.text, opacity));
				gradient.setColorAt(1., Alpha(c.text, opacity * Lerp(1., 0.48, focus)));
				p.setPen(QPen(QBrush(gradient), 1.));
			} else {
				p.setPen(Alpha(c.text, opacity));
			}
			if (cacheInk && !_lyricRows[l].ink.mask.isNull()) {
				_lyricRows[l].ink.paint(p, origin, p.pen().brush());
			} else {
				line.draw(&p, origin);
			}
		}
		p.restore();
	}
	if (!_lyrics.empty() && _lyrics.front().provider) {
		const auto y = stage.top() + _layoutTotal - offset + D(6.);
		if (y < stage.bottom() && y + D(24.) > stage.top()) {
			p.setFont(Font(12, false)->f);
			p.setPen(Alpha(c.text, 0.52));
			p.drawText(QRectF(stage.left(), y, stage.width(), D(24.)), Qt::AlignCenter,
				Tr("Источник: ", "Source: ") + QString::fromLatin1(_lyrics.front().provider));
		}
	}
	p.restore();
}

void Screen::layoutLyrics(int width) {
	const auto googleSans = Extera::Bool(u"player_lyrics_google_sans"_q)
		&& !Extera::Bool(u"player_google_sans"_q);
	if (_layoutWidth == width && _layouts.size() == _lyrics.size()
		&& _layoutGoogleSans == googleSans) {
		return;
	}
	const auto preserveAnchor = (_layoutGoogleSans != googleSans)
		&& !_layoutTop.empty() && _layouts.size() == _lyrics.size();
	const auto plainPadding = (!_lyrics.empty() && _lyrics.front().at == kPlainLine)
		? D(48.)
		: 0.;
	const auto oldOffset = _lyricScroll.value - plainPadding;
	const auto anchor = preserveAnchor
		? std::max(0, int(std::upper_bound(
			_layoutTop.begin(), _layoutTop.end(), oldOffset) - _layoutTop.begin()) - 1)
		: -1;
	const auto oldTop = (anchor >= 0) ? _layoutTop[anchor] : 0.;
	_layoutGoogleSans = googleSans;
	_layoutWidth = width;
	_lyricRows.clear();
	_lyricRowsIndex = -1;
	_layouts.clear();
	_layoutTop.clear();
	_layoutHeight.clear();
	const auto timed = !_lyrics.empty() && _lyrics.front().at != kPlainLine;
	auto font = Font(timed ? (width >= S(480) ? 35 : 28) : 22, true)->f;
	if (timed) {
		font.setWeight(QFont::Bold);
	}
	if (googleSans) {
		const auto &kGoogleFamilies = GoogleFamilies();
		if (!kGoogleFamilies.empty()) {
			auto families = font.families();
			if (families.empty() && !font.family().isEmpty()) {
				families.push_back(font.family());
			}
			font.setFamilies(kGoogleFamilies + families);
		}
	}
	const auto padding = D(11.);
	auto y = 0.;
	for (const auto &line : _lyrics) {
		auto layout = std::make_unique<QTextLayout>(
			line.text.isEmpty() ? QString(QChar(0x266A)) : line.text,
			font);
		auto option = QTextOption(timed ? Qt::AlignHCenter : Qt::AlignLeft);
		option.setUseDesignMetrics(true);
		option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
		layout->setTextOption(option);
		layout->setCacheEnabled(true);
		layout->beginLayout();
		auto h = 0.;
		while (true) {
			auto text = layout->createLine();
			if (!text.isValid()) {
				break;
			}
			text.setLineWidth(width);
			text.setPosition(QPointF(0, h));
			h += text.height();
		}
		layout->endLayout();
		_layoutTop.push_back(y);
		_layoutHeight.push_back(h + padding * 2);
		y += h + padding * 2;
		_layouts.push_back(std::move(layout));
	}
	_layoutTotal = y;
	if (anchor >= 0 && anchor < int(_layoutTop.size())) {
		const auto shift = _layoutTop[anchor] - oldTop;
		_lyricScroll.value = std::max(0., _lyricScroll.value + shift);
		_lyricScroll.target = std::max(0., _lyricScroll.target + shift);
	}
}

Image *Screen::thumbnailFor(not_null<DocumentData*> document, FullMsgId id) {
	if (!document->hasThumbnail()) {
		return nullptr;
	}
	const auto key = quint64(document->id);
	const auto cached = _thumbs.object(key);
	const auto media = cached ? *cached : document->createMediaView();
	if (!cached) {
		_thumbs.insert(key, new std::shared_ptr<Data::DocumentMedia>(media));
		media->thumbnailWanted(Data::FileOrigin(id));
	}
	const auto result = media->thumbnail();
	if (!result && !_queueLayer.isNull()) {
		_waitingForThumbs.push_back(media);
	}
	return result;
}

void Screen::paintQueue(
		QPainter &p,
		const PlayerPalette &c,
		float64 alpha,
		const QRegion &dirty) {
	const auto stage = stageRect().toAlignedRect();
	p.save();
	p.setOpacity(p.opacity() * alpha);
	const auto shift = (1. - Clamp01(_queueAlpha.value)) * D(16.);
	p.translate(0, std::round(shift * devicePixelRatioF()) / devicePixelRatioF());

	// The cache is stage-local. Slide the whole page while the panel opens
	// and keep the live equalizer out of its pixels.
	const auto dpr = p.device()->devicePixelRatioF();
	const auto pixels = stage.size() * dpr;
	if (!_queueLayer.isNull() && (_queueLayer.size() != pixels
		|| _queueLayer.devicePixelRatioF() != dpr)) {
		_queueLayer = QPixmap();
	}
	if (_queueLayer.isNull() && _queueGrab < 0. && !_queueScroll.running
		&& !_colorAnimation.animating()
		&& !stage.isEmpty()) {
		_queueLayer = QPixmap(pixels);
		if (!_queueLayer.isNull()) {
			_queueLayer.setDevicePixelRatio(dpr);
			_queueLayer.fill(Qt::transparent);
			auto q = QPainter(&_queueLayer);
			auto hq = PainterHighQualityEnabler(q);
			q.translate(-stage.topLeft());
			_waitingForThumbs.clear();
			paintQueueRows(q, c, QRegion(stage));
		}
	}
	if (_queueLayer.isNull()) {
		paintQueueRows(p, c, dirty);
	} else {
		p.drawPixmap(stage.topLeft(), _queueLayer);
	}
	if (_playing && !_equalizerRect.isEmpty()) {
		p.setClipRect(queueRectOf(Id::QueueRow), Qt::IntersectClip);
		p.setPen(Qt::NoPen);
		p.setBrush(_equalizerInk);
		const auto center = _equalizerRect.center();
		const auto now = crl::now();
		for (auto b = 0; b != 3; ++b) {
			const auto phase = (now % 900) / 900. * 2 * M_PI + b * 1.7;
			const auto h = D(6.) + D(5.) * (0.5 + 0.5 * std::sin(phase));
			p.drawRoundedRect(QRectF(center.x() - D(7.) + b * D(5.), center.y() + D(7.) - h, D(3.), h), D(1.5), D(1.5));
		}
	}
	p.restore();
}

void Screen::paintQueueRows(
		QPainter &p,
		const PlayerPalette &c,
		const QRegion &dirty) {
	const auto field = queueRectOf(Id::QueueSearch);
	p.setPen(Qt::NoPen);
	p.setBrush(c.surface);
	p.drawRoundedRect(field, D(20.), D(20.));
	DrawIcon(
		p,
		u"msg_search.png"_q,
		QPointF(field.left() + D(20.), field.center().y()),
		S(20),
		c.textSecondary);
	const auto fieldFont = Font(15, false);
	p.setFont(fieldFont->f);
	const auto textRect = field.adjusted(D(36.), 0, -D(12.), 0);
	if (_search.isEmpty()) {
		p.setPen(c.textSecondary);
		p.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, Tr("Поиск по очереди", "Search the queue"));
	} else {
		p.setPen(c.text);
		p.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, fieldFont->elided(_search, int(textRect.width()), Qt::ElideLeft));
	}
	DrawIcon(
		p,
		u"player_new_order.png"_q,
		queueRectOf(Id::QueueSort).center(),
		S(24),
		_reversed ? c.accent : c.textSecondary);

	const auto area = queueRectOf(Id::QueueRow);
	const auto cullRows = p.worldTransform().isIdentity();
	p.setClipRect(area);
	const auto &rows = filteredQueue();
	const auto owner = _id.audio() ? &_id.audio()->owner() : nullptr;
	const auto rowHeight = S(56);
	const auto origin = queueOrigin(area, int(rows.size()));
	const auto side = int(area.left()) + S(20);
	const auto titleFont = Font(15, true);
	const auto subFont = Font(13, false);
	const auto ratio = p.device()->devicePixelRatioF();
	const auto baseline = [=](int offset) {
		return std::round(offset * ratio) / ratio;
	};
	const auto titleY = baseline(S(9) + titleFont->ascent);
	const auto artistY = baseline(S(29) + subFont->ascent);
	_equalizerRect = QRectF();
	const auto first = std::max(0, int((area.top() - origin) / rowHeight) - 1);
	for (auto k = first; k < int(rows.size()); ++k) {
		const auto top = origin + k * rowHeight;
		if (top > area.bottom()) {
			break;
		}
		if (top + rowHeight < area.top()) {
			continue;
		}
		const auto index = rows[k];
		const auto current = (index == _queue.index);
		const auto cover = QRectF(side, top + (rowHeight - S(44)) / 2., S(44), S(44));
		if (current && _playing) {
			_equalizerRect = cover;
		}
		// Keep animation geometry current even when only part of the list is repainted.
		if (cullRows && !dirty.intersects(QRectF(
				area.left(), top - 2., area.width(), rowHeight + 4.).toAlignedRect())) {
			continue;
		}
		if (current) {
			p.setPen(Qt::NoPen);
			p.setBrush(c.surface);
			p.drawRoundedRect(QRectF(side - S(8), top + S(2), area.width() - S(12) * 2, rowHeight - S(4)), D(16.), D(16.));
		}
		const auto radius = current ? D(12.) : cover.width() / 2.;
		const auto item = owner ? owner->message(_queue.items[index]) : nullptr;
		const auto media = item ? item->media() : nullptr;
		const auto document = media ? media->document() : nullptr;
		const auto thumb = document
			? thumbnailFor(document, _queue.items[index])
			: nullptr;
		p.setPen(Qt::NoPen);
		auto clip = QPainterPath();
		clip.addRoundedRect(cover, radius, radius);
		if (thumb) {
			p.save();
			p.setClipPath(clip, Qt::IntersectClip);
			const auto &pix = thumb->pix(S(44), S(44));
			p.drawPixmap(cover, pix, QRectF(pix.rect()));
			p.restore();
			p.setBrush(QColor(0, 0, 0, 90));
			p.drawPath(clip);
		} else {
			p.setBrush(current ? c.accent : c.tonal);
			p.drawPath(clip);
		}
		p.setBrush(thumb ? QColor(Qt::white) : (current ? c.onAccent : c.onTonal));
		const auto center = cover.center();
		if (current && _playing) {
			_equalizerInk = p.brush().color();
		} else {
			const auto h = D(6.);
			auto tri = QPainterPath();
			tri.moveTo(center.x() + h, center.y());
			tri.lineTo(center.x() - h * 0.7, center.y() - h);
			tri.lineTo(center.x() - h * 0.7, center.y() + h);
			tri.closeSubpath();
			p.drawPath(tri);
		}
		auto title = QString();
		auto subtitle = QString();
		if (document) {
			if (const auto song = document->song()) {
				title = song->title;
				subtitle = song->performer;
			}
			if (title.isEmpty()) {
				title = document->filename();
			}
		}
		const auto textLeft = side + S(60);
		const auto textWidth = int(area.right()) - textLeft - S(20);
		p.setPen(current ? c.accent : c.text);
		p.setFont(titleFont->f);
		p.drawText(QPointF(textLeft, top + titleY), titleFont->elided(title, textWidth));
		p.setPen(c.textSecondary);
		p.setFont(subFont->f);
		p.drawText(QPointF(textLeft, top + artistY), subFont->elided(subtitle, textWidth));
	}
	if (const auto thumb = queueThumb(); !thumb.isEmpty()) {
		const auto margin = (_queueGrab >= 0.) ? D(4.) : D(5.5);
		p.setPen(Qt::NoPen);
		p.setBrush(Alpha(c.text, _queueGrab >= 0. ? 0.75 : 0.38));
		p.drawRoundedRect(thumb.adjusted(margin, 0., -margin, 0.), D(4.), D(4.));
	}
}

QPointer<Screen> &CurrentScreen() {
	static auto result = QPointer<Screen>();
	return result;
}

} // namespace

bool FocusPlayerScreen(not_null<QWidget*> widget) {
	const auto screen = CurrentScreen().data();
	return screen && screen->window() == widget->window() && screen->focusPlayer();
}

void StackBelowPlayer(not_null<QWidget*> widget) {
	if (const auto screen = CurrentScreen().data()) {
		screen->stackBelow(widget);
	}
}

void ShowPlayerScreen(not_null<Window::SessionController*> controller) {
	const auto state = CurrentSongState();
	const auto document = state.id.audio();
	if (!document || &document->session() != &controller->session()) {
		return;
	}
	auto &current = CurrentScreen();
	if (current && current->activate(controller)) {
		return;
	}
	controller->content()->dismissPlayerPlaylist();
	const auto body = controller->widget()->bodyWidget();
	const auto parent = body
		? not_null<Ui::RpWidget*>(body)
		: not_null<Ui::RpWidget*>(controller->content().get());
	current = Ui::CreateChild<Screen>(parent.get(), controller, state);
}

} // namespace Extera
