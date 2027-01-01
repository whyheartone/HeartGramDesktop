#pragma once

#include "base/power_save_blocker.h"
#include "media/streaming/media_streaming_instance.h"
#include "media/view/media_view_captions.h"
#include "media/view/media_view_overlay_widget.h"
#include "media/view/media_view_playback_sponsored.h"

namespace Media::View {

struct OverlayWidget::Streamed {
	Streamed(
		not_null<OverlayWidget*> viewer,
		not_null<DocumentData*> quality,
		not_null<DocumentData*> original,
		HistoryItem *context,
		Data::FileOrigin origin,
		Fn<void()> waitingCallback);
	Streamed(
		not_null<OverlayWidget*> viewer,
		not_null<PhotoData*> photo,
		Data::FileOrigin origin,
		Fn<void()> waitingCallback);

	void setupSubtitles();
	[[nodiscard]] bool canToggleSubtitles() const;
	[[nodiscard]] QString subtitlesTitle() const;
	void toggleSubtitles();
	void openSubtitleFile();
	bool tryCloudSubtitles();
	void restartWithSubtitles();
	void updateSubtitles();

	const not_null<OverlayWidget*> viewer;
	Streaming::Instance instance;
	std::unique_ptr<PlaybackControls> controls;
	std::unique_ptr<Subtitles::Captions> captions;
	std::unique_ptr<Ui::RpWidget> subtitleLayer;
	QImage subtitle;
	rpl::lifetime cloud;
	std::unique_ptr<PlaybackSponsored> sponsored;
	std::unique_ptr<base::PowerSaveBlocker> powerSaveBlocker;

	bool ready = false;
	bool withSound = false;
	bool pausedBySeek = false;
	bool resumeOnCallEnd = false;
};

} // namespace Media::View
