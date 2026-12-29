#pragma once

#include <QtCore/QStringList>
#include <QtCore/QUrl>

namespace Core::DeepLinks {

// Keep the original encoding, order, duplicate fields and fragment intact.
[[nodiscard]] inline QString CleanTrackingQuery(const QString &url, bool enabled) {
	using namespace Qt::StringLiterals;
	const auto query = url.indexOf('?');
	if (query < 0 || !enabled
			|| (!url.startsWith(u"https://"_s, Qt::CaseInsensitive)
				&& !url.startsWith(u"http://"_s, Qt::CaseInsensitive))) {
		return url;
	}
	const auto hash = url.indexOf('#');
	const auto end = hash < 0 ? url.size() : hash;
	if (end <= query) {
		return url;
	}
	const auto parsed = QUrl(url);
	auto host = parsed.host().toLower();
	while (host.endsWith('.')) {
		host.chop(1);
	}
	if (!parsed.isValid() || host.isEmpty()) {
		return url;
	}
	for (const auto domain : { u"t.me"_s, u"telegram.me"_s, u"telegram.org"_s,
			u"telegram.dog"_s, u"telesco.pe"_s }) {
		if (host == domain || host.endsWith('.' + domain)) {
			return url;
		}
	}
	const auto parts = url.mid(query + 1, end - query - 1).split('&');
	auto keep = QStringList();
	for (const auto &part : parts) {
		const auto key = part.section('=', 0, 0).toLower();
		if (key.contains('%') || key.contains(u"sign"_s) || key == u"sig"_s
				|| key.contains(u"token"_s) || key.startsWith(u"x-amz-"_s)
				|| key.startsWith(u"x-goog-"_s) || key == u"hash"_s
				|| key == u"code"_s || key == u"state"_s || key == u"auth"_s
				|| key == u"expires"_s || key == u"hmac"_s
				|| key == u"oauth"_s || key == u"redirect_uri"_s
				|| key == u"access_key"_s || key == u"policy"_s
				|| part.contains(u"://"_s) || part.contains(';') || part.contains('?')) {
			return url;
		}
		// Unknown utm_* keys may carry application data (e.g. map coordinates).
		if (key != u"utm_source"_s && key != u"utm_medium"_s
				&& key != u"utm_campaign"_s && key != u"utm_term"_s
				&& key != u"utm_content"_s && key != u"utm_id"_s
				&& key != u"utm_source_platform"_s && key != u"utm_creative_format"_s
				&& key != u"utm_marketing_tactic"_s && key != u"fbclid"_s
				&& key != u"gclid"_s && key != u"yclid"_s
				&& key != u"msclkid"_s && key != u"mc_eid"_s
				&& key != u"mc_cid"_s && key != u"ttclid"_s) {
			keep.push_back(part);
		}
	}
	return (keep.size() == parts.size()) ? url : (url.left(query)
		+ (keep.isEmpty() ? QString() : (u"?"_s + keep.join('&')))
		+ url.mid(end));
}

} // namespace Core::DeepLinks
