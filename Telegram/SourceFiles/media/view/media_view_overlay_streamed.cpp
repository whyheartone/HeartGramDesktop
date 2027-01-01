#include "media/view/media_view_overlay_streamed.h"

#include "api/api_transcribes.h"
#include "apiwrap.h"
#include "chat_helpers/compose/compose_show.h"
#include "core/file_utilities.h"
#include "data/data_document.h"
#include "data/data_peer.h"
#include "history/history.h"
#include "history/history_item.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "media/streaming/media_streaming_player.h"
#include "ui/rp_widget.h"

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

void OverlayWidget::Streamed::setupSubtitles() {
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
		if (Subtitles::Captions::Enabled()) {
			tryCloudSubtitles();
		}
	}
}

bool OverlayWidget::Streamed::canToggleSubtitles() const {
	return captions
		&& viewer->_document
		&& (captions->external() || !viewer->_document->isSilentVideo());
}

QString OverlayWidget::Streamed::subtitlesTitle() const {
	const auto on = captions->external() || Subtitles::Captions::Enabled();
	return tr::lng_extera_subtitles(tr::now) + u"\t"_q
		+ (on
			? tr::lng_extera_subtitles_on(tr::now)
			: tr::lng_extera_subtitles_off(tr::now));
}

void OverlayWidget::Streamed::toggleSubtitles() {
	if (!canToggleSubtitles()) {
		return;
	}
	if (captions->external() || Subtitles::Captions::Enabled()) {
		cloud.destroy();
		captions->setAutomatic(false);
		if (captions->external()) {
			captions->removeFile();
		}
		subtitleLayer->hide();
	} else if (tryCloudSubtitles()) {
		captions->setAutomatic(true, false);
		viewer->uiShow()->showToast(tr::lng_extera_subtitles_cloud_wait(tr::now));
	} else if (!Subtitles::Captions::Available(viewer->_document)) {
		viewer->uiShow()->showToast(tr::lng_extera_subtitles_model(tr::now));
	} else {
		captions->setAutomatic(true);
		viewer->uiShow()->showToast(tr::lng_extera_subtitles_start(tr::now));
		restartWithSubtitles();
	}
}

bool OverlayWidget::Streamed::tryCloudSubtitles() {
	const auto item = viewer->_message;
	if (!item || !item->isHistoryEntry() || item->isLocal()
		|| !item->media() || item->media()->document() != viewer->_document
		|| viewer->_document->isSilentVideo() || captions->external()
		|| !viewer->_document->session().premium()) {
		return false;
	}
	const auto session = &viewer->_document->session();
	const auto sender = cloud.make_state<MTP::Sender>(&session->mtp());
	const auto guard = base::make_weak(cloud.make_state<base::has_weak_ptr>());
	const auto finish = [=](std::vector<Speech::Recognizer::Unit> words) {
		crl::on_main(guard, [=, words = std::move(words)] {
			cloud.destroy();
			if (!Subtitles::Captions::Enabled() || captions->external()
				|| captions->useCloud(words)) {
				return;
			}
			if (Subtitles::Captions::Available(viewer->_document)) {
				captions->setAutomatic(true);
				restartWithSubtitles();
			} else {
				viewer->uiShow()->showToast(tr::lng_extera_subtitles_model(tr::now));
			}
		});
	};
	const auto complete = [=](const auto &data) {
		const auto text = qs(data.vtext());
		const auto units = Api::TranscriptionUnits(text, data.vtimestamps());
		if (units.empty() || units.size() > 50000
			|| (units.size() > 1 && units.back().startMs == units.front().startMs)) {
			finish({});
			return;
		}
		auto words = std::vector<Speech::Recognizer::Unit>();
		for (auto i = 0; i < int(units.size()); ++i) {
			const auto &unit = units[i];
			const auto next = (i + 1 < int(units.size()))
				? units[i + 1].from
				: int(text.size());
			if (next - unit.from > 64) {
				finish({});
				return;
			}
			words.push_back({
				.text = text.mid(unit.from, next - unit.from).trimmed(),
				.start = unit.startMs / 1000.,
				.end = std::min(unit.endMs / 1000., unit.startMs / 1000. + .6),
			});
		}
		finish(std::move(words));
	};
	// A slow cloud response should not cost the first part of the video.
	cloud.make_state<base::Timer>([=] { finish({}); })->callOnce(2000);
	sender->request(MTPmessages_TranscribeAudio(
		item->history()->peer->input(),
		MTP_int(item->id)
	)).done([=](const MTPmessages_TranscribedAudio &result) {
		const auto &data = result.data();
		if (!data.is_pending()) {
			complete(data);
			return;
		}
		const auto id = data.vtranscription_id().v;
		session->api().transcribes().videoUpdates(
		) | rpl::on_next([=](const MTPDupdateTranscribedAudio *update) {
			if (id == update->vtranscription_id().v && !update->is_pending()) {
				complete(*update);
			}
		}, cloud);
	}).fail([=](const MTP::Error &) {
		finish({});
	}).send();
	return true;
}

void OverlayWidget::Streamed::openSubtitleFile() {
	FileDialog::GetOpenPath(
		viewer->_body.get(),
		tr::lng_extera_subtitles(tr::now),
		u"SRT / WebVTT (*.srt *.vtt)"_q,
		[weak = base::make_weak(captions.get())](FileDialog::OpenResult &&result) {
			if (weak && (!result.paths.isEmpty() || !result.remoteContent.isEmpty())) {
				weak->select(result.paths.value(0), std::move(result.remoteContent));
			}
		});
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
	if (!captions->active()) {
		if (!layer->isHidden()) {
			layer->hide();
		}
		return;
	}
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
