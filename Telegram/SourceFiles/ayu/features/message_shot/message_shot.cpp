// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/message_shot/message_shot.h"

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include "ayu/ayu_settings.h"
#include "ayu/ui/boxes/message_shot_box.h"
#include "boxes/abstract_box.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_file_origin.h"
#include "data/data_forum.h"
#include "data/data_peer.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "dialogs/ui/dialogs_video_userpic.h"
#include "history/history.h"
#include "history/history_inner_widget.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "history/view/history_view_element.h"
#include "history/view/media/history_view_media.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "styles/style_ayu_styles.h"
#include "styles/style_chat.h"
#include "styles/style_layers.h"
#include "ui/painter.h"
#include "ui/chat/chat_theme.h"
#include "ui/effects/path_shift_gradient.h"
#include "ui/layers/box_content.h"
#include "window/section_widget.h"
#include "window/window_session_controller.h"
#include "window/themes/window_theme.h"

namespace AyuFeatures::MessageShot {

ShotConfig *config = nullptr;

int renderRatio = 0;
bool choosingTheme = false;

void setShotConfig(ShotConfig &config) {
	MessageShot::config = &config;
}

void resetShotConfig() {
	config = nullptr;
}

ShotConfig getShotConfig() {
	return *config;
}

bool ignoreRender(RenderPart part) {
	if (!config) {
		return false;
	}

	const auto &s = AyuSettings::getInstance().messageShotSettings();
	return isTakingShot()
		&& ((part == RenderPart::Date && !s.showDate())
			|| (part == RenderPart::Reactions && !s.showReactions())
			|| (part == RenderPart::HeaderDecorations
				&& !s.showHeaderDecorations()));
}

bool isTakingShot() {
	return renderRatio != 0;
}

double mediaPixelScale() {
	return renderRatio
		? std::max(1., double(renderRatio) / style::DevicePixelRatio())
		: 1.;
}

bool setChoosingTheme(bool val) {
	choosingTheme = val;
	return choosingTheme;
}

bool isChoosingTheme() {
	return choosingTheme;
}

class MessageShotDelegate final : public HistoryView::DefaultElementDelegate
{
public:
	MessageShotDelegate(
		not_null<QWidget*> parent,
		not_null<Ui::ChatStyle*> st,
		Fn<void()> update,
		not_null<History*> history);

	bool elementAnimationsPaused() override;
	not_null<Ui::PathShiftGradient*> elementPathShiftGradient() override;
	HistoryView::Context elementContext() override;
	bool elementHideReply(not_null<const HistoryView::Element*> view) override;
	HistoryView::ElementChatMode elementChatMode() override;

private:
	const not_null<QWidget*> _parent;
	const std::unique_ptr<Ui::PathShiftGradient> _pathGradient;
	not_null<History*> _history;
};

MessageShotDelegate::MessageShotDelegate(
	not_null<QWidget*> parent,
	not_null<Ui::ChatStyle*> st,
	Fn<void()> update,
	not_null<History*> history)
	: _parent(parent)
	  , _pathGradient(HistoryView::MakePathShiftGradient(st, update))
	  , _history(history) {
}

bool MessageShotDelegate::elementAnimationsPaused() {
	return _parent->window()->isActiveWindow();
}

auto MessageShotDelegate::elementPathShiftGradient()
	-> not_null<Ui::PathShiftGradient*> {
	return _pathGradient.get();
}

HistoryView::Context MessageShotDelegate::elementContext() {
	return HistoryView::Context::AdminLog;
}

bool MessageShotDelegate::elementHideReply(not_null<const HistoryView::Element*> view) {
	if (const auto reply = view->data()->Get<HistoryMessageReply>()) {
		const auto replyToPeerId = reply->externalPeerId()
									   ? reply->externalPeerId()
									   : _history->peer->id;

		if (reply->fields().manualQuote) {
			return false;
		} else if (replyToPeerId == _history->peer->id) {
			return _history->asForum() && _history->asForum()->topicFor(reply->messageId());
		}
	}
	return false;
}

HistoryView::ElementChatMode MessageShotDelegate::elementChatMode() {
	using Mode = HistoryView::ElementChatMode;
	return Mode::Wide;
}

namespace {

// QPainter's raster engine clips very long coordinates. Budget both the
// untrimmed surface and the final padded image before allocating either.
[[nodiscard]] int ShotRatio(int width, int64 height, int padding, int wanted) {
	constexpr auto kMaxSide = 32767;
	constexpr auto kMaxPixels = 32 * 1024 * 1024;
	if (width <= 0 || height <= 0 || width > kMaxSide || height > kMaxSide) {
		return 0;
	}
	for (auto ratio = wanted; ratio >= 1; --ratio) {
		const auto w = (width + 2 * padding) * ratio;
		const auto h = (height + 2 * padding) * ratio;
		if (w <= kMaxSide && h <= kMaxSide && w * h <= kMaxPixels) {
			return ratio;
		}
	}
	return 0;
}

[[nodiscard]] QRect ContentBounds(const QImage &image) {
	auto left = image.width();
	auto right = -1;
	auto top = image.height();
	auto bottom = -1;
	for (auto y = 0; y < image.height(); ++y) {
		const auto row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
		auto x = 0;
		while (x < image.width() && !qAlpha(row[x])) {
			++x;
		}
		if (x == image.width()) {
			continue;
		}
		left = std::min(left, x);
		top = std::min(top, y);
		bottom = y;
		for (auto i = image.width() - 1; i > right; --i) {
			if (qAlpha(row[i])) {
				right = i;
				break;
			}
		}
	}
	return (right < left)
		? QRect()
		: QRect(QPoint(left, top), QPoint(right, bottom));
}

} // namespace

QColor makeDefaultBackgroundColor() {
	if (Window::Theme::IsNightMode()) {
		return st::boxBg->c.lighter(175);
	}

	return st::boxBg->c.darker(110);
}

namespace {

[[nodiscard]] QImage Render(
		not_null<QWidget*> box,
		const ShotConfig &config,
		Output output) {
	const auto controller = config.controller;
	const auto st = config.st;
	auto messages = HistoryItemsList();
	messages.reserve(config.ids.size());
	for (const auto id : config.ids) {
		if (const auto item = controller->session().data().message(id)) {
			messages.push_back(item);
		}
	}
	// The file picker and media preloading can outlive a selected message.
	if (messages.empty() || (output == Output::Export
			&& messages.size() != config.ids.size())) {
		return {};
	}
	auto delegate = MessageShotDelegate(
		box,
		st.get(),
		[=] { box->update(); },
		messages.front()->history());

	auto views = std::vector<std::unique_ptr<HistoryView::Element>>();
	views.reserve(messages.size());
	for (const auto message : messages) {
		views.push_back(message->createView(&delegate));
	}

	auto previousView = views.front().get();
	previousView->setAttachToPrevious(false);
	for (auto i = size_t(1); i != views.size(); ++i) {
		const auto view = views[i].get();
		if (view->isHidden()) {
			view->setDisplayDate(false);
			continue;
		}
		view->setDisplayDate(view->dateTime().date() != previousView->dateTime().date());
		const auto attached = view->computeIsAttachToPrevious(previousView);
		view->setAttachToPrevious(attached, previousView);
		previousView->setAttachToNext(attached, view);
		previousView = view;
	}
	previousView->setAttachToNext(false);

	const auto boxSkip = st::boxPadding.left() + st::boxPadding.right();
	const auto shotWidth = std::clamp(
		controller->widget()->width()
			- boxSkip * 4
			- st::messageShotPadding * 2,
		st::msgMinWidth,
		st::msgMaxWidth + boxSkip);

	const auto showBackground = AyuSettings::getInstance().messageShotSettings().showBackground();
	const auto native = int(style::DevicePixelRatio());
	const auto wanted = (output == Output::Export) ? std::max(4, native) : native;
	const auto previous = std::exchange(renderRatio, native);
	const auto reset = gsl::finally([&] { renderRatio = previous; });
	auto height = int64(0);
	for (const auto &view : views) {
		view->itemDataChanged();
		height += view->resizeGetHeight(shotWidth);
		if (AyuSettings::getInstance().messageShotSettings().revealSpoilers()) {
			view->revealSpoilers();
		}
	}
	const auto padding = int(st::messageShotPadding);
	const auto ratio = ShotRatio(shotWidth, height, padding, wanted);
	if (!ratio) {
		return {};
	}
	renderRatio = ratio;
	const auto viewport = QRect(0, 0, shotWidth, int(height));
	auto image = QImage(viewport.size() * ratio, QImage::Format_ARGB32_Premultiplied);
	if (image.isNull()) {
		return {};
	}
	image.setDevicePixelRatio(ratio);
	image.fill(Qt::transparent);
	const auto theme = controller->currentChatTheme();
	base::flat_map<not_null<PeerData*>, Ui::PeerUserpicView> userpics;
	auto p = QPainter(&image);
	p.setRenderHints(QPainter::Antialiasing
		| QPainter::TextAntialiasing
		| QPainter::SmoothPixmapTransform);

	// draw the messages
	int y = 0;
	for (const auto &view : views) {
		const auto message = view->data();

		const auto displayUserpic = view->displayFromPhoto() || message->isPost();

		const auto rect = QRect(0, 0, viewport.width(), view->height());

		auto context = theme->preparePaintContext(
			st.get(),
			viewport,
			rect,
			rect,
			true);

		p.translate(0, y);
		view->draw(p, context);
		p.translate(0, -y);

		if (displayUserpic) {
			const auto picX = st::msgMargin.left();
			const auto picY = y + view->height() - st::msgPhotoSize;

			if (const auto from = message->displayFrom()) {
				Dialogs::Ui::PaintUserpic(
					p,
					from,
					nullptr,
					userpics[from],
					picX,
					picY,
					shotWidth,
					st::msgPhotoSize,
					context.paused);
			} else if (const auto info = message->displayHiddenSenderInfo()) {
				if (info->customUserpic.empty()) {
					info->emptyUserpic.paintCircle(
						p,
						picX,
						picY,
						shotWidth,
						st::msgPhotoSize);
				}
			}
		}

		y += view->height();
	}

	p.end();
	renderRatio = previous;

	const auto bounds = ContentBounds(image);
	if (bounds.isEmpty()) {
		return {};
	}
	// Compose the crop, padding and wallpaper in one pass, at native pixels.
	const auto border = 2 * padding * ratio;
	const auto background = showBackground
		? makeDefaultBackgroundColor()
		: QColor(Qt::transparent);
	auto result = QImage(
		bounds.size() + QSize(border, border),
		(output == Output::Export && background.alpha() == 255)
			? QImage::Format_RGB32
			: QImage::Format_ARGB32_Premultiplied);
	if (result.isNull()) {
		return {};
	}
	result.setDevicePixelRatio(ratio);
	result.fill(background);
	auto painter = QPainter(&result);
	if (showBackground) {
		const auto size = result.deviceIndependentSize().toSize();
		painter.save();
		painter.setRenderHint(QPainter::SmoothPixmapTransform);
		Window::SectionWidget::PaintBackground(
			painter, theme, size, QRect(QPoint(), size), true);
		painter.restore();
	}
	painter.drawImage(
		QRectF(QPointF(padding, padding), QSizeF(bounds.size()) / ratio),
		image,
		QRectF(bounds));
	painter.end();
	return result;
}

} // namespace

void Make(
		not_null<QWidget*> box,
		const ShotConfig &config,
		Output output,
		Fn<void(const QImage&, bool)> callback) {
	const auto controller = config.controller;
	struct MediaPreload {
		std::vector<std::shared_ptr<Data::PhotoMedia>> photos;
		std::vector<std::shared_ptr<Data::DocumentMedia>> documents;
	};
	auto preload = std::make_shared<MediaPreload>();

	for (const auto id : config.ids) {
		const auto message = controller->session().data().message(id);
		if (!message || !message->media()) continue;
		const auto origin = Data::FileOrigin(message->fullId());
		if (const auto photo = message->media()->photo()) {
			auto media = photo->activeMediaView()
				? photo->activeMediaView()
				: photo->createMediaView();
			if (!media->loaded()) {
				photo->load(origin, LoadFromCloudOrLocal, false);
			}
			preload->photos.push_back(std::move(media));
		} else if (const auto document = message->media()->document()) {
			if (document->hasThumbnail()) {
				auto media = document->activeMediaView()
					? document->activeMediaView()
					: document->createMediaView();
				if (!media->thumbnail()) {
					document->loadThumbnail(origin);
				}
				preload->documents.push_back(std::move(media));
			}
		}
	}

	const auto weakBox = QPointer<QWidget>(box.get());
	const auto weakController = base::make_weak(controller);
	const auto render = [=, media = preload](bool final) {
		// Hold loaded photo data until the new views have finished painting.
		Q_UNUSED(media);
		if (weakBox && weakController) {
			callback(Render(box, config, output), final);
		}
	};
	const auto ready = [=] {
		for (const auto &media : preload->photos) {
			if (media->owner()->loading()) return false;
		}
		for (const auto &media : preload->documents) {
			if (media->owner()->thumbnailLoading()) return false;
		}
		return true;
	};
	if (ready()) {
		render(true);
		return;
	}
	if (output == Output::Preview) {
		render(false);
	}

	// Keep media alive, but never retain views or raw message pointers
	// across the wait. Closing the box also cancels the subscription.
	const auto timer = new QTimer(box.get());
	timer->setSingleShot(true);
	const auto lifetime = std::make_shared<rpl::lifetime>();
	QObject::connect(timer, &QTimer::timeout, timer, [=] {
		timer->deleteLater();
		lifetime->destroy();
		render(true);
	});
	controller->session().downloaderTaskFinished(
	) | rpl::filter(ready) | rpl::take(1) | rpl::on_next([=] {
		timer->start(0);
	}, *lifetime);
	timer->start(ready() ? 0 : 3000);
}

namespace {

// 🥀🥀🥀

std::shared_ptr<Ui::ChatStyle> BuildShotChatStyle(
		not_null<Window::SessionController*> controller) {
	const auto &shot = AyuSettings::getInstance().messageShotSettings();
	const auto hasSavedTheme = shot.embeddedThemeType() != -1
		|| shot.cloudThemeId() != 0;
	const auto persistedPalette = getPersistedPalette();
	if (hasSavedTheme && persistedPalette) {
		return std::make_shared<Ui::ChatStyle>(persistedPalette.get());
	}
	return std::make_shared<Ui::ChatStyle>(controller->chatStyle());
}

template <typename ResolveMessage>
void ShowMessageShotBox(
		ResolveMessage resolveMessage,
		not_null<Window::SessionController*> controller,
		const MessageIdsList &ids,
		Fn<void()> clearSelected) {
	auto messages = MessageIdsList();
	messages.reserve(ids.size());
	for (const auto item : ids) {
		if (const auto message = resolveMessage(item)) {
			messages.push_back(message->fullId());
		}
	}
	if (messages.empty()) {
		return;
	}

	const AyuFeatures::MessageShot::ShotConfig config = {
		controller,
		BuildShotChatStyle(controller),
		std::move(messages),
	};
	auto box = Box<MessageShotBox>(config);
	const auto raw = box.data();
	raw->boxClosing() | rpl::on_next([=]
	{
		if (raw->tookShot()) clearSelected();
	}, raw->lifetime());
	controller->show(std::move(box));
}

template <typename Widget, typename GetIds>
void WrapperImpl(
		not_null<Widget*> widget,
		not_null<Window::SessionController*> controller,
		GetIds getIds,
		Fn<void()> clearSelected) {
	const auto items = getIds(widget);
	if (items.empty()) {
		return;
	}

	const auto session = &widget->session();
	ShowMessageShotBox(
		[=](const auto item) { return session->data().message(item); },
		controller,
		items,
		crl::guard(widget, std::move(clearSelected)));
}

}

void Wrapper(not_null<HistoryView::ListWidget*> widget, Fn<void()> clearSelected) {
	WrapperImpl(
		widget,
		widget->controller(),
		[](const auto widget) { return widget->getSelectedIds(); },
		std::move(clearSelected));
}

void Wrapper(
		not_null<HistoryInner*> widget,
		not_null<Window::SessionController*> controller,
		Fn<void()> clearSelected) {
	WrapperImpl(
		widget,
		controller,
		[](const auto widget) { return widget->getSelectedItems(); },
		std::move(clearSelected));
}

}
