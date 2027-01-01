#include "media/view/media_view_overlay_streamed.h"

#include "chat_helpers/compose/compose_show.h"
#include "core/file_utilities.h"
#include "data/data_document.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "media/streaming/media_streaming_player.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtGui/QPainter>

namespace Media::View {

OverlayWidget::Streamed::Streamed(
	not_null<OverlayWidget*> view,
	not_null<DocumentData*> quality,
	not_null<DocumentData*> original,
	HistoryItem *context,
	Data::FileOrigin origin,
	Fn<void()> waitingCallback)
: viewer(view)
, instance(quality, original, context, origin, std::move(waitingCallback)) {
}

OverlayWidget::Streamed::Streamed(
	not_null<OverlayWidget*> view,
	not_null<PhotoData*> photo,
	Data::FileOrigin origin,
	Fn<void()> waitingCallback)
: viewer(view)
, instance(photo, origin, std::move(waitingCallback)) {
}

Fn<void()> OverlayWidget::Streamed::setupSubtitles() {
	auto subtitles = Fn<void()>();
	if (viewer->_document
		&& viewer->_document->isVideoFile()
		&& !viewer->_stories
		&& (!viewer->_message || !viewer->_message->isSponsored())) {
		captions = std::make_unique<Subtitles::Captions>(
			viewer->_document,
			[=] { updateSubtitles(); },
			[=](QString text) { viewer->uiShow()->showToast(std::move(text)); },
			[=] { restartWithSubtitles(); });
		subtitleLayer = std::make_unique<Ui::RpWidget>(viewer->_body);
		const auto layer = subtitleLayer.get();
		layer->setAttribute(Qt::WA_TransparentForMouseEvents);
		layer->hide();
		layer->paintRequest() | rpl::on_next([=] {
			if (subtitleLayer.get() == layer) {
				auto painter = QPainter(layer);
				painter.drawImage(0, 0, subtitle);
			}
		}, layer->lifetime());
		subtitles = crl::guard(captions.get(), [=] { showSubtitles(); });
	}
	return subtitles;
}

void OverlayWidget::Streamed::showSubtitles() {
	if (!captions) {
		return;
	}
	const auto weak = base::make_weak(captions.get());
	viewer->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
		if (!weak) {
			return;
		}
		box->setTitle(tr::lng_extera_subtitles());
		const auto action = [&](rpl::producer<QString> title, Fn<void()> go) {
			const auto button = box->addRow(object_ptr<Ui::SettingsButton>(
				box, std::move(title), st::settingsButtonNoIcon), QMargins());
			button->addClickHandler([=] {
				box->closeBox();
				if (weak) {
					go();
				}
			});
		};
		const auto note = [&](const QString &text) {
			box->addRow(object_ptr<Ui::FlatLabel>(
				box, text, st::defaultSubTextLabel));
		};
		if (weak->external()) {
			const auto name = weak->filename();
			note(name.isEmpty() ? tr::lng_extera_subtitles_using(tr::now) : name);
			action(tr::lng_extera_subtitles_remove(), [=] {
				weak->removeFile();
				if (Subtitles::Captions::Enabled()) {
					restartWithSubtitles();
				}
			});
			note(tr::lng_extera_subtitles_saved(tr::now));
		} else if (!viewer->_document->isSilentVideo()) {
			const auto enabled = Subtitles::Captions::Enabled();
			action(enabled
				? tr::lng_extera_subtitles_off()
				: tr::lng_extera_subtitles_on(), [=] {
				if (!enabled && !Subtitles::Captions::Available(viewer->_document)) {
					viewer->uiShow()->showToast(tr::lng_extera_subtitles_model(tr::now));
					return;
				}
				weak->setAutomatic(!enabled);
				if (!enabled) {
					viewer->uiShow()->showToast(tr::lng_extera_subtitles_start(tr::now));
					restartWithSubtitles();
				}
			});
			note(tr::lng_extera_subtitles_about(tr::now));
		}
		action(tr::lng_extera_subtitles_file(), [=] {
			FileDialog::GetOpenPath(
				viewer->_body.get(),
				tr::lng_extera_subtitles_file(tr::now),
				u"SRT / WebVTT (*.srt *.vtt)"_q,
				[=](FileDialog::OpenResult &&result) {
					if (weak) {
						weak->select(
							result.paths.value(0),
							std::move(result.remoteContent));
					}
				});
		});
		box->addButton(tr::lng_close(), [=] { box->closeBox(); });
	}));
}

void OverlayWidget::Streamed::restartWithSubtitles() {
	if (!captions) {
		return;
	}
	const auto &player = instance.player();
	const auto now = player.videoPosition();
	const auto position = (now == kTimeUnknown) ? viewer->_streamedPosition : now;
	viewer->_streamingStartPaused = player.paused() || player.finished();
	viewer->restartAtSeekPosition(std::max(crl::time(0), position));
}

void OverlayWidget::Streamed::updateSubtitles() {
	if (!captions || !controls) {
		return;
	}
	const auto layer = subtitleLayer.get();
	const auto rect = viewer->finalContentRect().intersected(viewer->_body->rect());
	const auto margin = style::ConvertScale(12);
	if (!viewer->videoShown()
		|| rect.width() < 5 * margin
		|| rect.height() < 4 * margin) {
		layer->hide();
		return;
	}
	const auto size = std::clamp(
		rect.height() / 30,
		style::ConvertScale(16),
		style::ConvertScale(32));
	const auto &image = captions->image(
		instance.player().videoPosition(),
		rect.width() - 2 * margin,
		size,
		layer->devicePixelRatioF());
	if (image.isNull()) {
		layer->hide();
		return;
	}
	auto bottom = rect.bottom() + 1;
	if (!viewer->_fullScreenVideo || viewer->_controlsState != ControlsHidden) {
		bottom = std::min(bottom, controls->y());
	}
	if (!viewer->_fullScreenVideo
		&& !viewer->_caption.isEmpty()
		&& viewer->_controlsState != ControlsHidden) {
		bottom = std::min(bottom, viewer->captionGeometry().top());
	}
	const auto dimensions = image.deviceIndependentSize().toSize();
	if (dimensions.height() > rect.height()) {
		layer->hide();
		return;
	}
	const auto target = QRect(
		rect.x() + (rect.width() - dimensions.width()) / 2,
		std::max(rect.y(), bottom - margin - dimensions.height()),
		dimensions.width(),
		dimensions.height());
	if (target != layer->geometry()) {
		layer->setGeometry(target);
	}
	if (subtitle.cacheKey() != image.cacheKey()) {
		subtitle = image;
		layer->update();
	}
	if (layer->isHidden()) {
		layer->show();
	}
}

} // namespace Media::View
