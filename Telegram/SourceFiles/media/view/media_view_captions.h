#pragma once

#include "base/weak_ptr.h"
#include "media/view/media_view_subtitle_track.h"
#include "speech/speech_transcriber.h"

#include <deque>

namespace Media::Streaming {
struct AudioSamples;
} // namespace Media::Streaming

namespace Media::View::Subtitles {

class Captions final : public base::has_weak_ptr {
public:
	Captions(
		not_null<DocumentData*> document,
		Fn<void()> repaint,
		Fn<void(QString)> notify = nullptr,
		Fn<void()> restoreAutomatic = nullptr);
	~Captions();

	[[nodiscard]] static bool Enabled();
	[[nodiscard]] static bool Installed(not_null<DocumentData*> document);
	[[nodiscard]] static bool Available(not_null<DocumentData*> document);
	[[nodiscard]] bool external() const;
	[[nodiscard]] QString filename() const;
	[[nodiscard]] std::shared_ptr<Streaming::AudioSamples> begin();
	[[nodiscard]] const QImage &image(
		crl::time position,
		int width,
		int size,
		qreal ratio);

	void select(QString path, QByteArray bytes = {});
	void removeFile();
	void setAutomatic(bool enabled);

private:
	struct Chunk {
		crl::time start = 0;
		std::vector<int16> samples;
	};

	[[nodiscard]] QString key() const;
	void remember(const QString &path);
	void load(QString path, QByteArray bytes, bool restoring);
	void cancel();
	void next();
	void append(crl::time start, const std::vector<Speech::Recognizer::Unit> &units);

	const not_null<DocumentData*> _document;
	const Fn<void()> _repaint;
	const Fn<void(QString)> _notify;
	const Fn<void()> _restoreAutomatic;
	QString _filename;
	Track _file;
	Label _label;
	Track _spoken;
	std::shared_ptr<Streaming::AudioSamples> _sink;
	std::deque<Chunk> _pending;
	std::unique_ptr<Speech::Transcriber> _job;
	uint64 _generation = 0;
	uint64 _request = 0;
	bool _allowDownload = false;
	bool _restoring = false;
	bool _warned = false;
	rpl::lifetime _lifetime;

};

} // namespace Media::View::Subtitles
