#include "media/streaming/media_streaming_audio_sampler.h"

namespace Media::Streaming {
namespace {

constexpr auto kRate = 16000;
constexpr auto kPerMs = kRate / 1000;

} // namespace

AudioSampler::AudioSampler(
	AVStream *stream,
	std::shared_ptr<AudioSamples> sink)
: _sink(std::move(sink))
, _index(stream->index)
, _timeBase(stream->time_base)
, _decoder(FFmpeg::MakeCodecPointer({
	.parameters = stream->codecpar,
	.timeBase = stream->time_base,
}))
, _frame(FFmpeg::MakeFramePointer()) {
}

// Keep the playback decoder untouched, including in muted autoplay mode.
void AudioSampler::push(const AVPacket *packet) {
	if (!_sink->active || !_decoder || !_frame) {
		return;
	}
	if (avcodec_send_packet(_decoder.get(), packet) >= 0) {
		while (avcodec_receive_frame(_decoder.get(), _frame.get()) >= 0) {
			append();
			av_frame_unref(_frame.get());
		}
	}
	if (!packet) {
		flush();
	}
}

void AudioSampler::append() {
	const auto frame = _frame.get();
	if (frame->sample_rate <= 0 || frame->nb_samples <= 0) {
		return;
	}
	auto mono = AVChannelLayout AV_CHANNEL_LAYOUT_MONO;
	_swr = FFmpeg::MakeSwresamplePointer(
		&frame->ch_layout,
		AVSampleFormat(frame->format),
		frame->sample_rate,
		&mono,
		AV_SAMPLE_FMT_S16,
		kRate,
		&_swr);
	if (!_swr) {
		return;
	}
	const auto limit = swr_get_out_samples(_swr.get(), frame->nb_samples);
	if (limit <= 0 || limit > kRate * 4) {
		return;
	}
	_buffer.resize(limit);
	auto output = reinterpret_cast<uint8_t*>(_buffer.data());
	const auto count = swr_convert(
		_swr.get(),
		&output,
		limit,
		(const uint8_t**)frame->extended_data,
		frame->nb_samples);
	if (count <= 0) {
		return;
	}
	const auto pts = (frame->best_effort_timestamp != AV_NOPTS_VALUE)
		? frame->best_effort_timestamp
		: frame->pts;
	if (pts != AV_NOPTS_VALUE) {
		const auto at = FFmpeg::PtsToTime(pts, _timeBase);
		if (at < -kDurationMax || at > kDurationMax) {
			return;
		}
		const auto elapsed = crl::time(_samples.size() / kPerMs);
		if (_start == kTimeUnknown || std::abs(at - _start - elapsed) > 160) {
			flush();
			_start = at;
		}
	} else if (_start == kTimeUnknown) {
		return;
	}
	for (auto i = 0; i != count; ++i) {
		const auto sample = _buffer[i];
		_samples.push_back(sample);
		_quiet = (std::abs(sample) < 280) ? (_quiet + 1) : 0;
		// Prefer a pause between words, with a hard bound for continuous speech.
		if ((_samples.size() >= 1600 * kPerMs && _quiet >= 110 * kPerMs)
			|| _samples.size() >= 4000 * kPerMs) {
			flush();
		}
	}
}

void AudioSampler::flush() {
	const auto count = int(_samples.size());
	if (count >= 100 * kPerMs && count > _quiet && _sink->active) {
		_sink->submit(_start, base::take(_samples));
	}
	_samples.clear();
	_quiet = 0;
	if (_start != kTimeUnknown) {
		_start += count / kPerMs;
	}
}

} // namespace Media::Streaming
