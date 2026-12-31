#pragma once

#include "base/basic_types.h"

#include <crl/crl_time.h>
#include <QtCore/QByteArray>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QUrl>

#include <vector>

class QNetworkAccessManager;
class QNetworkReply;

namespace Extera {

inline constexpr auto kPlainLine = crl::time(-1);

struct LyricLine {
	crl::time at = 0;
	QString text;
	const char *provider = nullptr; // Static name on the first line, retained in cache.
};

struct LyricsQuery {
	QString artist;
	QString title;
	QString album;
	int durationSec = 0;
};

class LyricsLoader final {
public:
	using Lines = std::vector<LyricLine>;

	explicit LyricsLoader(Fn<void(Lines)> done);
	~LyricsLoader();

	void request(const LyricsQuery &query);
	void cancel();

private:
	void fetch(const QUrl &url, Fn<void(const QByteArray &)> done,
		QByteArray body = {}, QByteArray token = {}, QByteArray referer = {});
	enum class Source { Deezer, Better, Binimum, NetEase, QQ };
	void catalog(LyricsQuery query, Source source, Fn<void(Lines)> store, Fn<void()> miss);
	// WHY: when lrclib has no synced text, other sources are tried one by one
	// (the same ones exteraless uses), the plain text is the last resort.
	void fallbackLyrics(
		QString name,
		QString artist,
		QString album,
		int duration,
		QString plain,
		Fn<void(Lines)> store);
	void finish(Lines lines);

	const Fn<void(Lines)> _done;
	QNetworkAccessManager *_manager = nullptr;
	QPointer<QNetworkReply> _reply;
	int _generation = 0;

};

} // namespace Extera
