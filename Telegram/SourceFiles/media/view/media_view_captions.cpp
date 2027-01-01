#include "media/view/media_view_captions.h"

#include "core/application.h"
#include "data/data_document.h"
#include "extera/extera_config.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "media/streaming/media_streaming_common.h"
#include "speech/speech_catalog.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>

#include <cmath>

namespace Media::View::Subtitles {
namespace {

[[nodiscard]] QJsonArray Files() {
	return QJsonDocument::fromJson(
		Extera::String(u"video_subtitle_files"_q).toUtf8()).array();
}

} // namespace

Captions::Captions(
	not_null<DocumentData*> document,
	Fn<void()> repaint,
	Fn<void(QString)> notify,
	Fn<void()> restoreAutomatic)
: _document(document)
, _repaint(std::move(repaint))
, _notify(std::move(notify))
, _restoreAutomatic(std::move(restoreAutomatic)) {
	if (_notify) {
		const auto id = key();
		for (const auto &item : Files()) {
			const auto pair = item.toArray();
			if (pair.size() == 2 && pair[0].toString() == id) {
				_restoring = true;
				load(pair[1].toString(), {}, true);
				break;
			}
		}
	}
	Extera::Config::Instance().boolChanges(
		u"video_captions"_q
	) | rpl::on_next([=](bool enabled) {
		if (!enabled && _sink) {
			cancel();
			_repaint();
		}
	}, _lifetime);
}

Captions::~Captions() {
	cancel();
}

bool Captions::Enabled() {
	return Extera::Bool(u"video_captions"_q);
}

bool Captions::Available(not_null<DocumentData*> document) {
	return !document->isSilentVideo()
		&& Core::App().speechCatalog().store().usable(&document->session());
}

bool Captions::Installed(not_null<DocumentData*> document) {
	const auto &catalog = Core::App().speechCatalog();
	return Available(document) && ranges::any_of(
		catalog.list().models,
		[&](const Speech::Model &model) {
			return catalog.store().downloaded(model.key);
		});
}

QString Captions::key() const {
	return QString::number(_document->session().uniqueId())
		+ QChar('/') + QString::number(_document->id);
}

void Captions::remember(const QString &path) {
	const auto id = key();
	auto files = QJsonArray();
	if (!path.isEmpty()) {
		files.push_back(QJsonArray{ id, path });
	}
	for (const auto &item : Files()) {
		const auto pair = item.toArray();
		if (pair.size() == 2 && pair[0].toString() != id && files.size() < 100) {
			files.push_back(item);
		}
	}
	Extera::Config::Instance().setString(
		u"video_subtitle_files"_q,
		QString::fromUtf8(QJsonDocument(files).toJson(QJsonDocument::Compact)));
}

bool Captions::external() const {
	return _restoring || !_file.empty();
}

void Captions::select(QString path, QByteArray bytes) {
	load(std::move(path), std::move(bytes), false);
}

void Captions::load(QString path, QByteArray bytes, bool restoring) {
	const auto request = ++_request;
	crl::async([=, weak = base::make_weak(this)] {
		auto track = bytes.isEmpty() ? Read(path) : Parse(bytes);
		crl::on_main(weak, [=, track = std::move(track)]() mutable {
			if (request != weak->_request) {
				return;
			}
			const auto missing = weak->_restoring && track.empty();
			weak->_restoring = false;
			if (track.empty()) {
				if (missing) {
					weak->remember(QString());
				}
				weak->_notify(tr::lng_extera_subtitles_error(tr::now));
				if (missing && Enabled() && weak->_restoreAutomatic) {
					const auto restore = weak->_restoreAutomatic;
					restore();
					return;
				}
			} else {
				weak->cancel();
				weak->_file = std::move(track);
				if (!restoring) {
					weak->remember(path);
				}
			}
			weak->_repaint();
		});
	});
}

void Captions::removeFile() {
	++_request;
	_restoring = false;
	_file.clear();
	remember(QString());
	_repaint();
}

bool Captions::useCloud(const std::vector<Speech::Recognizer::Unit> &words) {
	if (words.empty() || external()) {
		return false;
	}
	// Keep the timed track only while this video is open, including seeks.
	auto local = std::exchange(_spoken, Track());
	append(0, 0, Streaming::kDurationMax, words);
	if (_spoken.empty()) {
		_spoken = std::move(local);
		return false;
	}
	_file = std::move(_spoken);
	cancel();
	_repaint();
	return true;
}

void Captions::setAutomatic(bool enabled, bool local) {
	if (!enabled) {
		++_request;
		_model = {};
	} else if (local) {
		// Warm up language detection while the player reads the first packets.
		Core::App().speechCatalog().store().acquireLanguageIdentifier(
			&_document->session(),
			[](auto) {});
	}
	_allowDownload = enabled && local;
	_warned = false;
	Extera::Config::Instance().setBool(u"video_captions"_q, enabled);
}

void Captions::cancel() {
	++_generation;
	if (_sink) {
		_sink->active = false;
		_sink.reset();
	}
	_job.reset();
	_pending.clear();
	_spoken.clear();
	_previous.clear();
}

std::shared_ptr<Streaming::AudioSamples> Captions::begin(crl::time position) {
	auto previous = std::move(_spoken.empty() ? _previous : _spoken);
	cancel();
	_position = position;
	if (external() || !Enabled() || !Available(_document)) {
		return nullptr;
	}
	if (!_allowDownload && !Installed(_document)) {
		if (_notify && !std::exchange(_warned, true)) {
			_notify(tr::lng_extera_subtitles_model(tr::now));
		}
		return nullptr;
	}
	_previous = std::move(previous);
	_sink = std::make_shared<Streaming::AudioSamples>();
	const auto generation = _generation;
	const auto weak = base::make_weak(this);
	_sink->submit = [=](
			crl::time start,
			crl::time from,
			crl::time till,
			std::vector<int16> samples) {
		crl::on_main(weak, [=, data = std::move(samples)]() mutable {
			if (weak->_generation != generation || till <= weak->_position) {
				return;
			} else if (weak->_pending.size() < 24) {
				weak->_pending.push_back({ start, from, till, std::move(data) });
				weak->next();
			}
		});
	};
	return _sink;
}

void Captions::next() {
	while (!_pending.empty() && _pending.front().till <= _position) {
		_pending.pop_front();
	}
	if (_job || _pending.empty()) {
		return;
	}
	auto chunk = std::move(_pending.front());
	_pending.pop_front();
	const auto generation = _generation;
	_job = std::make_unique<Speech::Transcriber>(
		_document,
		Data::FileOrigin(),
		[=, start = chunk.start, from = chunk.from, till = chunk.till](
				std::vector<Speech::Recognizer::Unit> units) {
			// A later short phrase may be misidentified as another language.
			// Never download a succession of unrelated models in the background.
			_allowDownload = false;
			_model = _job->videoModel();
			append(start, from, till, units);
			_repaint();
		},
		[=](Speech::TranscriptionResult result) {
			// A model lookup may finish synchronously inside startVideoChunk().
			crl::on_main(this, [=] {
				if (generation != _generation) {
					return;
				}
				_job.reset();
				if (result != Speech::TranscriptionResult::Done) {
					if (_notify && !std::exchange(_warned, true)) {
						_notify(tr::lng_extera_subtitles_model(tr::now));
					}
					if (result != Speech::TranscriptionResult::Unavailable) {
						cancel();
						_repaint();
						return;
					}
				}
				next();
			});
		});
	_job->startVideoChunk(std::move(chunk.samples), _allowDownload, _model);
}

void Captions::append(
		crl::time start,
		crl::time first,
		crl::time till,
		const std::vector<Speech::Recognizer::Unit> &units) {
	const auto time = [&](double seconds) {
		return start + crl::time(std::clamp(seconds, 0., (till - start) / 1000. + 0.5) * 1000.);
	};
	auto i = 0;
	const auto count = int(units.size());
	while (i < count) {
		auto text = QString();
		const auto base = _spoken.size();
		while (i < count) {
			const auto &word = units[i];
			if (!std::isfinite(word.start) || !std::isfinite(word.end)
				|| word.end < word.start || word.text.isEmpty()) {
				++i;
				continue;
			}
			const auto from = time(word.start);
			const auto middle = (from + time(word.end)) / 2;
			if (middle < first || middle >= till) {
				++i;
				continue;
			}
			constexpr auto kTail = 360;
			constexpr auto kPhraseGap = 700;
			if (!text.isEmpty()
				&& (text.size() + word.text.size() + int(!word.join) > 36
					|| from - _spoken.back().end > kPhraseGap - kTail)) {
				break;
			}
			if (!_spoken.empty()) {
				auto &last = _spoken.back();
				if (from < last.start) {
					++i;
					continue;
				}
				last.end = text.isEmpty() ? std::min(last.end, from) : from;
			}
			if (!text.isEmpty() && !word.join) {
				text += QChar(' ');
			}
			_spoken.push_back({
				.start = from,
				.end = std::max(from + 100, time(word.end) + kTail),
				.highlight = int(text.size()),
				.length = int(word.text.size()),
				.previous = (_spoken.size() == base) ? -1 : _spoken.back().highlight,
			});
			text += word.text;
			++i;
		}
		for (auto j = base; j < _spoken.size(); ++j) {
			_spoken[j].text = text;
		}
	}
	if (till != Streaming::kDurationMax && _spoken.size() > 6000) {
		_spoken.erase(_spoken.begin(), _spoken.begin() + 1000);
	}
}

const QImage &Captions::image(
		crl::time position,
		int width,
		int size,
		qreal ratio) {
	static const auto empty = QImage();
	if (position >= 0) {
		_position = position;
	}
	const auto cue = !_file.empty()
		? At(_file, position)
		: (_spoken.empty() || position < _spoken.front().start)
		? At(_previous, position)
		: At(_spoken, position);
	return cue
		? _label.render(*cue, width, size, ratio, position - cue->start)
		: empty;
}

} // namespace Media::View::Subtitles
