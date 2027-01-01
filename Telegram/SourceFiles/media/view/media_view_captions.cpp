#include "media/view/media_view_captions.h"

#include "core/application.h"
#include "data/data_document.h"
#include "extera/extera_config.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "media/streaming/media_streaming_common.h"
#include "speech/speech_catalog.h"

#include <QtCore/QFileInfo>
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

QString Captions::filename() const {
	return _filename;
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
				weak->_filename = QFileInfo(path).fileName();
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
	_filename.clear();
	remember(QString());
	_repaint();
}

void Captions::setAutomatic(bool enabled) {
	_allowDownload = enabled;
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
}

std::shared_ptr<Streaming::AudioSamples> Captions::begin() {
	cancel();
	if (external() || !Enabled() || !Available(_document)) {
		return nullptr;
	}
	if (!_allowDownload && !Installed(_document)) {
		if (_notify && !std::exchange(_warned, true)) {
			_notify(tr::lng_extera_subtitles_model(tr::now));
		}
		return nullptr;
	}
	_sink = std::make_shared<Streaming::AudioSamples>();
	const auto generation = _generation;
	const auto weak = base::make_weak(this);
	_sink->submit = [=](crl::time start, std::vector<int16> samples) {
		crl::on_main(weak, [=, data = std::move(samples)]() mutable {
			if (weak->_generation == generation && weak->_pending.size() < 24) {
				weak->_pending.push_back({ start, std::move(data) });
				weak->next();
			}
		});
	};
	return _sink;
}

void Captions::next() {
	if (_job || _pending.empty()) {
		return;
	}
	auto chunk = std::move(_pending.front());
	_pending.pop_front();
	const auto generation = _generation;
	_job = std::make_unique<Speech::Transcriber>(
		_document,
		Data::FileOrigin(),
		[=, start = chunk.start](std::vector<Speech::Recognizer::Unit> units) {
			// A later short phrase may be misidentified as another language.
			// Never download a succession of unrelated models in the background.
			_allowDownload = false;
			append(start, units);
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
	_job->startVideoChunk(std::move(chunk.samples), _allowDownload);
}

void Captions::append(
		crl::time start,
		const std::vector<Speech::Recognizer::Unit> &units) {
	const auto time = [&](double seconds) {
		return start + crl::time(std::clamp(seconds, 0., 4.) * 1000.);
	};
	auto i = 0;
	const auto count = int(units.size());
	while (i < count) {
		auto text = QString();
		const auto base = _spoken.size();
		while (i < count) {
			const auto &word = units[i];
			if (!std::isfinite(word.start) || !std::isfinite(word.end)) {
				++i;
				continue;
			}
			if (!text.isEmpty() && (text.size() + word.text.size() > 44
					|| word.start - units[i - 1].end > 0.6)) {
				break;
			}
			const auto from = time(word.start);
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
				.end = std::max(from + 100, time(word.end) + 360),
				.highlight = int(text.size()),
				.length = int(word.text.size()),
			});
			text += word.text;
			++i;
		}
		for (auto j = base; j < _spoken.size(); ++j) {
			_spoken[j].text = text;
		}
	}
	if (_spoken.size() > 6000) {
		_spoken.erase(_spoken.begin(), _spoken.begin() + 1000);
	}
}

const QImage &Captions::image(
		crl::time position,
		int width,
		int size,
		qreal ratio) {
	static const auto empty = QImage();
	const auto cue = At(_file.empty() ? _spoken : _file, position);
	return cue ? _label.render(*cue, width, size, ratio) : empty;
}

} // namespace Media::View::Subtitles
