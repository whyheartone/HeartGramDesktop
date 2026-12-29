#pragma once

#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>

#include <vector>

namespace ProjectBadges::Content {

struct Button {
	QString text;
	QString url;
};

inline QString Decode(QString text) {
	return text.replace(QChar(0x2028), QChar('\n'))
		.replace(QStringLiteral("\r\n"), QStringLiteral("\n"))
		.replace(QChar('\r'), QChar('\n'));
}

inline QString Encode(const QString &text) {
	// Android uses a line separator because the API folds literal LF to space.
	return Decode(text).trimmed().replace(QChar('\n'), QChar(0x2028));
}

inline QString Link(QString url) {
	using namespace Qt::StringLiterals;
	url = url.trimmed();
	if (url.startsWith('@')) {
		url = u"https://t.me/"_s + url.mid(1);
	} else if (url.startsWith(u"t.me/"_s) || url.startsWith(u"telegram.me/"_s)) {
		url.prepend(u"https://"_s);
	}
	const auto parsed = QUrl(url, QUrl::StrictMode);
	return (parsed.isValid() && !parsed.host().isEmpty() && parsed.userInfo().isEmpty()
		&& (parsed.scheme() == u"https"_s || parsed.scheme() == u"tg"_s))
		? url : QString();
}

inline Button ReadButton(const QJsonObject &item, const QString &fallback = {}) {
	using namespace Qt::StringLiterals;
	if (!item.value(u"show"_s).toBool(true)) {
		return {};
	}
	auto text = item.value(u"text"_s).toString(item.value(u"title"_s)
		.toString(item.value(u"name"_s).toString())).trimmed();
	return {
		text.isEmpty() ? fallback : text,
		Link(item.value(u"url"_s).toString(item.value(u"link"_s).toString())),
	};
}

inline std::vector<Button> PersonalButtons(const QJsonObject &extra, const QString &fallback) {
	using namespace Qt::StringLiterals;
	auto result = std::vector<Button>();
	const auto buttons = extra.value(u"buttons"_s);
	if (buttons.isArray()) {
		for (const auto &value : buttons.toArray()) {
			auto button = ReadButton(value.toObject(), fallback);
			if (!button.url.isEmpty() && !button.text.isEmpty()) {
				result.push_back(std::move(button));
				if (result.size() == 3) {
					break;
				}
			}
		}
	} else {
		const auto url = Link(extra.value(u"buttonUrl"_s).toString());
		const auto text = extra.value(u"buttonText"_s).toString().trimmed();
		if (!url.isEmpty()) {
			result.push_back({ text.isEmpty() ? fallback : text, url });
		}
	}
	return result;
}

inline bool SameOrigin(const QUrl &base, const QUrl &url) {
	return base.isValid() && url.isValid() && !base.host().isEmpty()
		&& base.scheme() == QStringLiteral("https") && base.scheme() == url.scheme()
		&& base.host() == url.host() && base.port(443) == url.port(443)
		&& url.userInfo().isEmpty() && base.userInfo().isEmpty();
}

inline QString InitData(const QUrl &base, const QUrl &url) {
	if (!SameOrigin(base, url)) {
		return {};
	}
	const auto query = QUrlQuery(url.fragment(QUrl::FullyEncoded));
	return query.queryItemValue(QStringLiteral("tgWebAppData"), QUrl::FullyDecoded);
}

} // namespace ProjectBadges::Content
