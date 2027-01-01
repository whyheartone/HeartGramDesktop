#pragma once

#include "ffmpeg/ffmpeg_utility.h"
#include "media/streaming/media_streaming_common.h"

namespace Media::Streaming {

class AudioSampler final {
public:
	AudioSampler(AVStream *stream, std::shared_ptr<AudioSamples> sink);

	[[nodiscard]] int index() const { return _index; }
	void push(const AVPacket *packet);

private:
	void append();
	void flush(int overlap = 0);

	const std::shared_ptr<AudioSamples> _sink;
	const int _index;
	const AVRational _timeBase;
	FFmpeg::CodecPointer _decoder;
	FFmpeg::FramePointer _frame;
	FFmpeg::SwresamplePointer _swr;
	std::vector<int16> _buffer;
	std::vector<int16> _samples;
	crl::time _start = kTimeUnknown;
	int _quiet = 0;
	int _prefix = 0;
	bool _first = true;

};

} // namespace Media::Streaming
