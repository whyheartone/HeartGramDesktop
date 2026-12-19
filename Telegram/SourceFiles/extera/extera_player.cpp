#include "extera/extera_player.h"

#include "extera/extera_config.h"
#include "ui/painter.h"
#include "styles/style_widgets.h"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QUrlQuery>
#include <QtCore/QXmlStreamReader>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <algorithm>
#include <cmath>

namespace Extera {
namespace {

constexpr auto kAmplitudeDuration = crl::time(320);
constexpr auto kWavePeriod = crl::time(1500);
constexpr auto kRequestTimeout = 3500;
constexpr auto kCacheLimit = 40;

[[nodiscard]] QHash<QString, LyricsLoader::Lines> &Cache() {
	static auto result = QHash<QString, LyricsLoader::Lines>();
	return result;
}

[[nodiscard]] QString CleanTitle(QString title) {
	static const auto extension = QRegularExpression(
		u"\\.(mp3|m4a|flac|ogg|oga|opus|wav|aac|wma)$"_q,
		QRegularExpression::CaseInsensitiveOption);
	static const auto decoration = QRegularExpression(
		u"\\s*[(\\[][^)\\]]*(official|lyric|video|audio|visualizer|remaster|hq|hd)[^)\\]]*[)\\]]"_q,
		QRegularExpression::CaseInsensitiveOption);
	title.remove(extension);
	title.replace('_', ' ');
	const auto stripped = title.remove(decoration).trimmed();
	return stripped.isEmpty() ? title.trimmed() : stripped;
}

[[nodiscard]] LyricsLoader::Lines ParseSynced(const QString &text) {
	static const auto stamp = QRegularExpression(
		u"\\[(\\d+):(\\d+(?:[.,]\\d+)?)\\]"_q);
	auto result = LyricsLoader::Lines();
	for (const auto &raw : text.split('\n')) {
		auto times = std::vector<crl::time>();
		auto lastEnd = 0;
		auto i = stamp.globalMatch(raw);
		while (i.hasNext()) {
			const auto match = i.next();
			const auto seconds = match.captured(2).replace(',', '.').toDouble();
			times.push_back(crl::time(
				match.captured(1).toInt() * 60000 + seconds * 1000));
			lastEnd = match.capturedEnd();
		}
		if (times.empty()) {
			continue;
		}
		const auto line = raw.mid(lastEnd).trimmed();
		for (const auto at : times) {
			result.push_back({ at, line });
		}
	}
	std::stable_sort(result.begin(), result.end(), [](
			const LyricLine &a,
			const LyricLine &b) {
		return a.at < b.at;
	});
	return result;
}

[[nodiscard]] LyricsLoader::Lines ParsePlain(const QString &text) {
	auto result = LyricsLoader::Lines();
	for (const auto &raw : text.split(u'\n')) {
		const auto line = raw.trimmed();
		if (!line.isEmpty()) {
			result.push_back({ kPlainLine, line });
		}
	}
	return result;
}

// Better Lyrics and Binimum use TTML, including nested word spans.
[[nodiscard]] crl::time TtmlTime(QString value) {
	auto factor = 1000.;
	if (value.endsWith(u"ms"_q)) {
		value.chop(2);
		factor = 1.;
	} else if (value.endsWith(u's')) {
		value.chop(1);
	}
	auto seconds = 0.;
	for (const auto &part : value.split(u':')) {
		auto ok = false;
		const auto number = part.toDouble(&ok);
		if (!ok || !(number >= 0. && number < 86400000.)) {
			return -1;
		}
		seconds = seconds * 60. + number;
	}
	return (seconds * factor < 86400000.)
		? crl::time(std::round(seconds * factor))
		: -1;
}

[[nodiscard]] LyricsLoader::Lines ParseTtml(const QString &xml) {
	auto reader = QXmlStreamReader(xml);
	auto lines = LyricsLoader::Lines();
	while (!reader.atEnd()) {
		reader.readNext();
		if (reader.isDTD()) {
			return {};
		}
		if (!reader.isStartElement() || reader.name() != u"p") {
			continue;
		}
		auto at = TtmlTime(reader.attributes().value(u"begin"_q).toString());
		auto text = QString();
		while (!reader.atEnd()) {
			reader.readNext();
			if (reader.isEndElement() && reader.name() == u"p") {
				break;
			} else if (reader.isCharacters()) {
				text += reader.text().toString();
			} else if (reader.isStartElement()) {
				const auto attrs = reader.attributes();
				const auto role = attrs.value(u"ttm:role"_q);
				if (role == u"x-bg" || role == u"x-translation" || role == u"x-roman") {
					reader.skipCurrentElement();
				} else if (at < 0) {
					at = TtmlTime(attrs.value(u"begin"_q).toString());
				}
			}
		}
		if (at >= 0 && !text.trimmed().isEmpty()) {
			lines.push_back({ at, text.simplified() });
		}
	}
	if (reader.hasError()) {
		return {};
	}
	std::stable_sort(lines.begin(), lines.end(), [](const auto &a, const auto &b) {
		return a.at < b.at;
	});
	return lines;
}

[[nodiscard]] QString MatchKey(QString name) {
	static const auto decorations = QRegularExpression(u"\\([^)]*\\)|\\[[^]]*\\]"_q);
	return name.remove(decorations).simplified().toCaseFolded();
}

[[nodiscard]] bool MatchesSong(
		const QJsonObject &item,
		const QString &name,
		const QString &artist,
		int duration) {
	const auto title = item.value(u"trackName"_q).toString(item.value(u"title"_q).toString());
	const auto by = item.value(u"artistName"_q).toString(item.value(u"artist"_q).toString());
	const auto seconds = item.value(u"duration"_q).toDouble();
	return !title.isEmpty() && MatchKey(title) == MatchKey(name)
		&& (artist.isEmpty() || MatchKey(by) == MatchKey(artist))
		&& (duration <= 0 || seconds <= 0 || std::abs(seconds - duration) <= 6.);
}

} // namespace

WavySlider::WavySlider(QWidget *parent, const style::FilledSlider &st)
: Ui::FilledSlider(parent, st)
, _st(st) {
	_frames.init([=](crl::time) {
		update();
		return wavy()
			&& !isHidden()
			&& (_playing || _amplitude.animating());
	});
	Extera::Config::Instance().boolChanges(
		u"player_md3"_q
	) | rpl::on_next([=](bool) {
		update();
		refreshFrames();
	}, lifetime());
}

void WavySlider::setPlaying(bool playing) {
	if (_playing != playing) {
		_playing = playing;
		_amplitude.start(
			[=] { update(); },
			playing ? 0. : 1.,
			playing ? 1. : 0.,
			kAmplitudeDuration);
	}
	refreshFrames();
}

bool WavySlider::wavy() const {
	return _allowed && (_forced || Extera::Bool(u"player_md3"_q));
}

void WavySlider::setAllowed(bool allowed) {
	if (_allowed != allowed) {
		_allowed = allowed;
		update();
		refreshFrames();
	}
}

void WavySlider::setForced(bool forced) {
	_forced = forced;
	update();
	refreshFrames();
}

void WavySlider::setColors(QColor active, QColor inactive) {
	_active = active;
	_inactive = inactive;
	update();
}

void WavySlider::refreshFrames() {
	const auto need = wavy()
		&& !isHidden()
		&& (_playing || _amplitude.animating());
	if (need && !_frames.animating()) {
		_frames.start();
	} else if (!need && _frames.animating()) {
		_frames.stop();
	}
}

void WavySlider::paintEvent(QPaintEvent *e) {
	if (!wavy()) {
		Ui::FilledSlider::paintEvent(e);
		return;
	}
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);

	const auto seek = getSeekRect();
	const auto disabled = isDisabled();
	const auto active = _active
		? *_active
		: (disabled ? _st.disabledFg : _st.activeFg)->c;
	const auto thickness = _st.lineWidth * 0.8;
	const auto centerY = height() / 2.;
	const auto from = float64(seek.x());
	const auto end = from + seek.width();
	const auto mid = from + getCurrentValue() * seek.width();
	const auto gap = thickness * 1.6;
	const auto wavelength = _st.fullWidth * 1.9;
	const auto amplitude = _amplitude.value(_playing ? 1. : 0.)
		* _st.fullWidth * 0.2;
	const auto phase = (std::fmod(float64(crl::now()), float64(kWavePeriod))
		/ kWavePeriod) * 2 * M_PI;

	p.setOpacity(fadeOpacity());
	p.setBrush(Qt::NoBrush);

	if (end > mid + gap) {
		auto color = _inactive ? *_inactive : _st.inactiveFg->c;
		color.setAlphaF(color.alphaF() * 0.75);
		p.setPen(QPen(color, thickness, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(QPointF(mid + gap, centerY), QPointF(end, centerY));
	}

	const auto waveEnd = mid - gap;
	if (waveEnd > from) {
		auto path = QPainterPath();
		path.moveTo(from, centerY + amplitude * std::sin(-phase));
		for (auto x = from + 2.; x < waveEnd; x += 2.) {
			path.lineTo(
				x,
				centerY + amplitude * std::sin(
					(x - from) / wavelength * 2 * M_PI - phase));
		}
		path.lineTo(
			waveEnd,
			centerY + amplitude * std::sin(
				(waveEnd - from) / wavelength * 2 * M_PI - phase));
		p.setPen(QPen(
			active,
			thickness,
			Qt::SolidLine,
			Qt::RoundCap,
			Qt::RoundJoin));
		p.drawPath(path);
	}

	p.setPen(Qt::NoPen);
	p.setBrush(active);
	const auto handleWidth = thickness * 1.1;
	const auto handleHeight = _st.fullWidth * 0.95;
	p.drawRoundedRect(
		QRectF(
			mid - handleWidth / 2.,
			centerY - handleHeight / 2.,
			handleWidth,
			handleHeight),
		handleWidth / 2.,
		handleWidth / 2.);
}

LyricsLoader::LyricsLoader(Fn<void(Lines)> done)
: _done(std::move(done))
, _manager(new QNetworkAccessManager()) {
}

LyricsLoader::~LyricsLoader() {
	cancel();
	delete _manager;
}

void LyricsLoader::cancel() {
	++_generation;
	if (const auto reply = _reply.data()) {
		reply->disconnect();
		reply->abort();
		reply->deleteLater();
	}
	_reply = nullptr;
}

void LyricsLoader::request(const LyricsQuery &query) {
	cancel();
	const auto title = CleanTitle(query.title);
	auto artist = query.artist.trimmed();
	auto name = title;
	if (artist.isEmpty()) {
		const auto split = name.indexOf(u" - "_q);
		if (split > 0) {
			artist = name.left(split).trimmed();
			name = name.mid(split + 3).trimmed();
		}
	}
	if (name.isEmpty()) {
		finish({});
		return;
	}
	const auto key = (artist + QChar(1) + name + QChar(1)
		+ QString::number(query.durationSec)).toLower();
	if (const auto i = Cache().constFind(key); i != Cache().constEnd()) {
		finish(i.value());
		return;
	}
	const auto generation = _generation;
	const auto store = [=](Lines lines) {
		if (Cache().size() >= kCacheLimit) {
			Cache().clear();
		}
		if (!lines.empty()) {
			if (!lines.front().provider) {
				lines.front().provider = "LRCLIB";
			}
			Cache().insert(key, lines);
		}
		if (generation == _generation) {
			finish(std::move(lines));
		}
	};

	auto get = QUrl(u"https://lrclib.net/api/get"_q);
	auto items = QUrlQuery();
	items.addQueryItem(u"track_name"_q, name);
	if (!artist.isEmpty()) {
		items.addQueryItem(u"artist_name"_q, artist);
	}
	if (!query.album.trimmed().isEmpty()) {
		items.addQueryItem(u"album_name"_q, query.album.trimmed());
	}
	if (query.durationSec > 0) {
		items.addQueryItem(
			u"duration"_q,
			QString::number(query.durationSec));
	}
	get.setQuery(items);

	auto search = QUrl(u"https://lrclib.net/api/search"_q);
	auto searchItems = QUrlQuery();
	searchItems.addQueryItem(u"track_name"_q, name);
	if (!artist.isEmpty()) {
		searchItems.addQueryItem(u"artist_name"_q, artist);
	}
	search.setQuery(searchItems);

	const auto duration = query.durationSec;
	fetch(get, [=](const QByteArray &data) {
		const auto object = QJsonDocument::fromJson(data).object();
		const auto exact = MatchesSong(object, name, artist, duration);
		const auto synced = exact ? object.value(u"syncedLyrics"_q).toString() : QString();
		if (!synced.isEmpty()) {
			if (auto lines = ParseSynced(synced); !lines.empty()) {
				store(std::move(lines));
				return;
			}
		}
		const auto exactPlain = exact ? object.value(u"plainLyrics"_q).toString() : QString();
		if (generation != _generation) {
			return;
		}
		fetch(search, [=](const QByteArray &data) {
			const auto list = QJsonDocument::fromJson(data).array();
			const auto pick = [&](const QString &key) {
				auto best = QString();
				auto bestDelta = 1 << 30;
				for (const auto &entry : list) {
					const auto item = entry.toObject();
					if (!MatchesSong(item, name, artist, duration)) {
						continue;
					}
					const auto text = item.value(key).toString();
					if (text.isEmpty()) {
						continue;
					}
					const auto delta = (duration > 0)
						? std::abs(int(item.value(u"duration"_q).toDouble())
							- duration)
						: 0;
					if (delta < bestDelta) {
						bestDelta = delta;
						best = text;
					}
				}
				const auto fits = duration <= 0 || bestDelta <= 6;
				return fits ? best : QString();
			};
			if (const auto best = pick(u"syncedLyrics"_q); !best.isEmpty()) {
				if (auto lines = ParseSynced(best); !lines.empty()) {
					store(std::move(lines));
					return;
				}
			}
			// WHY: some tracks only have plain text on lrclib, it is the last resort
			// after the other sources.
			auto plain = pick(u"plainLyrics"_q);
			if (plain.isEmpty()) {
				plain = exactPlain;
			}
			const auto cleaned = LyricsQuery{ artist, name, query.album.trimmed(), duration };
			catalog(cleaned, Source::Deezer, store, [=] {
				fallbackLyrics(name, artist, cleaned.album, duration, plain, store);
			});
		});
	});
}

void LyricsLoader::fallbackLyrics(
		QString name,
		QString artist,
		QString album,
		int duration,
		QString plain,
		Fn<void(Lines)> store) {
	const auto generation = _generation;
	const auto finishPlain = [=] {
		store(plain.isEmpty() ? Lines() : ParsePlain(plain));
	};

	auto plus = QUrl(u"https://lyricsplus.binimum.org/v2/lyrics/get"_q);
	auto plusItems = QUrlQuery();
	plusItems.addQueryItem(u"title"_q, name);
	plusItems.addQueryItem(u"artist"_q, artist);
	if (duration > 0) {
		plusItems.addQueryItem(u"duration"_q, QString::number(duration));
	}
	if (!album.isEmpty()) {
		plusItems.addQueryItem(u"album"_q, album);
	}
	plus.setQuery(plusItems);

	auto mux = QUrl(u"https://api.lrcmux.dev/get"_q);
	auto muxItems = QUrlQuery();
	muxItems.addQueryItem(u"title"_q, name);
	muxItems.addQueryItem(u"level"_q, u"line"_q);
	muxItems.addQueryItem(u"format"_q, u"json"_q);
	if (!artist.isEmpty()) {
		muxItems.addQueryItem(u"artist"_q, artist);
	}
	if (!album.isEmpty()) {
		muxItems.addQueryItem(u"album"_q, album);
	}
	if (duration > 0) {
		muxItems.addQueryItem(u"duration"_q, QString::number(duration));
	}
	mux.setQuery(muxItems);

	const auto tryPlus = [=] {
		if (generation != _generation) {
			return;
		}
		if (artist.isEmpty()) {
			finishPlain();
			return;
		}
		fetch(plus, [=](const QByteArray &data) {
			if (generation != _generation) {
				return;
			}
			const auto object = QJsonDocument::fromJson(data).object();
			if (!MatchesSong(object.value(u"metadata"_q).toObject(), name, artist, duration)) {
				finishPlain();
				return;
			}
			const auto type = object.value(u"type"_q).toString();
			const auto rows = object.value(u"lyrics"_q).toArray();
			const auto words = (type.compare(u"Word"_q, Qt::CaseInsensitive) == 0);
			if (rows.isEmpty()
				|| (!words && type.compare(u"Line"_q, Qt::CaseInsensitive) != 0)) {
				finishPlain();
				return;
			}
			auto lines = Lines();
			for (const auto &entry : rows) {
				const auto row = entry.toObject();
				auto text = QString();
				if (words) {
					for (const auto &part : row.value(u"syllabus"_q).toArray()) {
						const auto syllable = part.toObject();
						if (!syllable.value(u"isBackground"_q).toBool()) {
							text += syllable.value(u"text"_q).toString();
						}
					}
				} else {
					text = row.value(u"text"_q).toString();
				}
				text = text.trimmed();
				if (text.isEmpty()) {
					continue;
				}
				lines.push_back({
					.at = crl::time(row.value(u"time"_q).toDouble()),
					.text = text,
				});
			}
			if (lines.size() < 2) {
				finishPlain();
				return;
			}
			lines.front().provider = "LyricsPlus";
			store(std::move(lines));
		});
	};

	fetch(mux, [=](const QByteArray &data) {
		if (generation != _generation) {
			return;
		}
		const auto object = QJsonDocument::fromJson(data).object();
		const auto meta = object.value(u"meta"_q).toObject();
		const auto track = object.value(u"track"_q).toObject();
		const auto fits = MatchesSong(track, name, artist, duration);
		const auto level = meta.value(u"level"_q).toString();
		const auto rows = object.value(u"lines"_q).toArray();
		if (!fits
			|| meta.value(u"instrumental"_q).toBool()
			|| rows.isEmpty()
			|| level.isEmpty()
			|| level == u"none"_q) {
			tryPlus();
			return;
		}
		auto lines = Lines();
		for (const auto &entry : rows) {
			const auto row = entry.toObject();
			const auto text = row.value(u"text"_q).toString().trimmed();
			if (text.isEmpty()) {
				continue;
			}
			lines.push_back({
				.at = crl::time(std::max(0., row.value(u"start"_q).toDouble())),
				.text = text,
			});
		}
		if (lines.size() < 2) {
			tryPlus();
			return;
		}
		lines.front().provider = "lrcmux";
		store(std::move(lines));
	});
}

// Same catalog requests as HeartGram Android (exteraGram LyricsSources).
void LyricsLoader::catalog(
		LyricsQuery query,
		Source source,
		Fn<void(Lines)> store,
		Fn<void()> miss) {
	if (query.artist.isEmpty()) {
		miss();
		return;
	}
	const auto next = [=] {
		if (source == Source::QQ) {
			miss();
		} else {
			catalog(query, Source(int(source) + 1), store, miss);
		}
	};
	const auto accept = [=](Lines lines) {
		if (lines.empty()) {
			next();
		} else {
			switch (source) {
			case Source::Deezer: lines.front().provider = "Deezer"; break;
			case Source::Better: lines.front().provider = "Better Lyrics"; break;
			case Source::Binimum: lines.front().provider = "Binimum"; break;
			case Source::NetEase: lines.front().provider = "NetEase"; break;
			case Source::QQ: lines.front().provider = "QQ Music"; break;
			}
			store(std::move(lines));
		}
	};
	const auto search = query.artist + u' ' + query.title;
	auto url = QUrl();
	auto items = QUrlQuery();
	auto referer = QByteArray();
	switch (source) {
	case Source::Deezer:
		url = QUrl(u"https://api.deezer.com/search"_q);
		items.addQueryItem(u"q"_q, search);
		items.addQueryItem(u"limit"_q, u"10"_q);
		break;
	case Source::Better:
	case Source::Binimum: {
		const auto better = source == Source::Better;
		url = QUrl(better ? u"https://lyrics-api.boidu.dev/getLyrics"_q
			: u"https://lyrics-api.binimum.org/"_q);
		items.addQueryItem(better ? u"s"_q : u"track"_q, query.title);
		items.addQueryItem(better ? u"a"_q : u"artist"_q, query.artist);
		if (query.durationSec > 0) {
			items.addQueryItem(better ? u"d"_q : u"duration"_q, QString::number(query.durationSec));
		}
		if (!query.album.isEmpty()) {
			items.addQueryItem(better ? u"al"_q : u"album"_q, query.album);
		}
	} break;
	case Source::NetEase:
		url = QUrl(u"https://music.163.com/api/cloudsearch/pc"_q);
		referer = "https://music.163.com/";
		items.addQueryItem(u"s"_q, search);
		items.addQueryItem(u"type"_q, u"1"_q);
		items.addQueryItem(u"limit"_q, u"10"_q);
		break;
	case Source::QQ:
		url = QUrl(u"https://c.y.qq.com/soso/fcgi-bin/client_search_cp"_q);
		referer = "https://y.qq.com/";
		items.addQueryItem(u"w"_q, search);
		items.addQueryItem(u"format"_q, u"json"_q);
		items.addQueryItem(u"p"_q, u"1"_q);
		items.addQueryItem(u"n"_q, u"10"_q);
		break;
	}
	url.setQuery(items);
	fetch(url, [=](const QByteArray &bytes) {
		const auto root = QJsonDocument::fromJson(bytes).object();
		if (source == Source::Better) {
			accept(ParseTtml(root.value(u"ttml"_q).toString()));
			return;
		}
		const auto net = source == Source::NetEase;
		const auto qq = source == Source::QQ;
		const auto bin = source == Source::Binimum;
		const auto rows = net ? root.value(u"result"_q).toObject().value(u"songs"_q).toArray()
			: qq ? root.value(u"data"_q).toObject().value(u"song"_q).toObject().value(u"list"_q).toArray()
			: root.value(bin ? u"results"_q : u"data"_q).toArray();
		auto best = QString();
		auto delta = 6;
		for (const auto &entry : rows) {
			const auto row = entry.toObject();
			const auto title = row.value(net ? u"name"_q : qq ? u"songname"_q
				: bin ? u"track_name"_q : u"title_short"_q).toString(row.value(u"title"_q).toString());
			if (MatchKey(title) != MatchKey(query.title)) {
				continue;
			}
			auto artists = QStringList();
			if (net || qq) {
				for (const auto &a : row.value(net ? u"ar"_q : u"singer"_q).toArray()) {
					artists.push_back(a.toObject().value(u"name"_q).toString());
				}
			} else {
				artists.push_back(bin ? row.value(u"artist_name"_q).toString()
					: row.value(u"artist"_q).toObject().value(u"name"_q).toString());
			}
			const auto artist = MatchKey(query.artist);
			if (!std::any_of(artists.begin(), artists.end(), [&](const QString &a) {
				const auto key = MatchKey(a);
				return !key.isEmpty() && (artist == key || artist.startsWith(key + u',')
					|| artist.startsWith(key + u" feat."_q) || artist.startsWith(key + u" & "_q));
			})) {
				continue;
			}
			const auto seconds = net ? qRound(row.value(u"dt"_q).toDouble() / 1000.)
				: row.value(qq ? u"interval"_q : u"duration"_q).toInt();
			const auto diff = (seconds > 0 && query.durationSec > 0)
				? std::abs(seconds - query.durationSec) : 0;
			const auto id = row.value(bin ? u"lyricsUrl"_q : qq ? u"songmid"_q : u"id"_q).toVariant().toString();
			if (!id.isEmpty() && diff < delta) {
				if (bin) {
					const auto link = QUrl(id);
					if (link.scheme() != u"https"_q || link.host() != u"lrc.red"_q
						|| !link.userInfo().isEmpty() || link.port(443) != 443) {
						continue;
					}
				}
				best = id;
				delta = diff;
			}
		}
		if (best.isEmpty()) {
			next();
		} else if (bin) {
			fetch(QUrl(best), [=](const QByteArray &xml) {
				accept(ParseTtml(QString::fromUtf8(xml)));
			});
		} else if (net || qq) {
			auto link = QUrl(net ? u"https://music.163.com/api/song/lyric?lv=-1&kv=-1&tv=-1"_q
				: u"https://c.y.qq.com/lyric/fcgi-bin/fcg_query_lyric_new.fcg?format=json&nobase64=1"_q);
			auto args = QUrlQuery(link);
			args.addQueryItem(net ? u"id"_q : u"songmid"_q, best);
			link.setQuery(args);
			fetch(link, [=](const QByteArray &body) {
				const auto obj = QJsonDocument::fromJson(body).object();
				auto lrc = (net ? obj.value(u"lrc"_q).toObject() : obj).value(u"lyric"_q).toString();
				lrc.replace(u"&#10;"_q, u"\n"_q).replace(u"&amp;"_q, u"&"_q);
				accept(ParseSynced(lrc));
			}, {}, {}, referer);
		} else {
			fetch(QUrl(u"https://auth.deezer.com/login/anonymous?jo=p&rto=c&i=c"_q), [=](const QByteArray &auth) {
				const auto token = QJsonDocument::fromJson(auth).object().value(u"jwt"_q).toString().toUtf8();
				if (token.isEmpty()) {
					next();
					return;
				}
				const auto body = QJsonDocument(QJsonObject{
					{ u"query"_q, u"query TrackLyrics($trackId: String!) { track(trackId: $trackId) { lyrics { text synchronizedLines { milliseconds line } synchronizedWordByWordLines { start words { word } } } } }"_q },
					{ u"variables"_q, QJsonObject{ { u"trackId"_q, best } } },
				}).toJson(QJsonDocument::Compact);
				fetch(QUrl(u"https://pipe.deezer.com/api"_q), [=](const QByteArray &data) {
					const auto lyrics = QJsonDocument::fromJson(data).object().value(u"data"_q)
						.toObject().value(u"track"_q).toObject().value(u"lyrics"_q).toObject();
					auto lines = Lines();
					for (const auto words : { false, true }) {
						const auto list = lyrics.value(words ? u"synchronizedWordByWordLines"_q : u"synchronizedLines"_q).toArray();
						for (const auto &part : list) {
							const auto row = part.toObject();
							auto text = row.value(u"line"_q).toString();
							for (const auto &word : row.value(u"words"_q).toArray()) {
								text += word.toObject().value(u"word"_q).toString();
							}
							auto ok = false;
							const auto ms = row.value(words ? u"start"_q : u"milliseconds"_q).toVariant().toLongLong(&ok);
							if (ok && ms >= 0 && !text.trimmed().isEmpty()
								&& (lines.empty() || ms >= lines.back().at)) {
								lines.push_back({ ms, text.trimmed() });
							}
						}
						if (!lines.empty()) {
							break;
						}
					}
					accept(lines.empty() ? ParsePlain(lyrics.value(u"text"_q).toString()) : std::move(lines));
				}, body, token);
			});
		}
	}, {}, {}, referer);
}

void LyricsLoader::fetch(
		const QUrl &url,
		Fn<void(const QByteArray &)> done,
		QByteArray body,
		QByteArray token,
		QByteArray referer) {
	if (!Extera::Bool(u"player_lyrics"_q)) {
		finish({});
		return;
	}
	auto request = QNetworkRequest(url);
	request.setHeader(
		QNetworkRequest::UserAgentHeader,
		u"HeartGram Desktop (https://t.me/whyheartone)"_q);
	request.setTransferTimeout(kRequestTimeout);
	if (!referer.isEmpty()) {
		request.setRawHeader("Referer", referer);
	}
	if (!token.isEmpty()) {
		request.setRawHeader("Authorization", "Bearer " + token);
		request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_q);
	}
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
	const auto reply = body.isEmpty() ? _manager->get(request) : _manager->post(request, body);
	_reply = reply;
	constexpr auto kMaxBytes = 2 * 1024 * 1024;
	QObject::connect(reply, &QNetworkReply::readyRead, [=] {
		if (reply->bytesAvailable() > kMaxBytes) {
			reply->abort();
		}
	});
	QObject::connect(reply, &QNetworkReply::finished, [=] {
		const auto data = (reply->error() == QNetworkReply::NoError)
			? reply->readAll()
			: QByteArray();
		reply->deleteLater();
		if (_reply.data() == reply) {
			_reply = nullptr;
		}
		if (Extera::Bool(u"player_lyrics"_q)) {
			done(data);
		} else {
			finish({});
		}
	});
}

void LyricsLoader::finish(Lines lines) {
	if (_done) {
		_done(std::move(lines));
	}
}

} // namespace Extera
