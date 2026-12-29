// Standalone Qt Core test, no network or user credentials.
#include "../Telegram/SourceFiles/ayu/features/project_badges/badge_content.h"

#include <cassert>
#include <cstdio>

int main() {
	using namespace ProjectBadges::Content;
	using namespace Qt::StringLiterals;
	const auto raw = u"Первая\n\n**Вторая**\n[Канал](https://t.me/test)"_s;
	assert(Decode(Encode(raw)) == raw);
	assert(Decode(u"a\r\nb\rc\u2028d"_s) == u"a\nb\nc\nd"_s);
	assert(Encode(u" a\r\nb "_s) == u"a\u2028b"_s);
	assert(Encode(u" \n "_s).isEmpty());

	const auto old = QJsonObject{ { u"buttonUrl"_s, u"t.me/one"_s } };
	auto buttons = PersonalButtons(old, u"Open"_s);
	assert(buttons.size() == 1 && buttons.front().url == u"https://t.me/one"_s);
	auto extra = old;
	extra.insert(u"buttons"_s, QJsonArray{});
	assert(PersonalButtons(extra, u"Open"_s).empty());
	extra.insert(u"buttons"_s, QJsonArray{
		QJsonObject{ { u"text"_s, u"One"_s }, { u"url"_s, u"@test"_s } },
		QJsonObject{ { u"text"_s, u"Hidden"_s }, { u"url"_s, u"https://test.org"_s },
			{ u"show"_s, false } },
		QJsonObject{ { u"title"_s, u"Two"_s }, { u"link"_s, u"tg://resolve?domain=test"_s } },
		QJsonObject{ { u"name"_s, u"Bad"_s }, { u"url"_s, u"file:///private"_s } },
	});
	buttons = PersonalButtons(extra, u"Open"_s);
	assert(buttons.size() == 2 && buttons[0].url == u"https://t.me/test"_s);
	assert(buttons[1].text == u"Two"_s && buttons[1].url.startsWith(u"tg://"_s));
	assert(Link(u"javascript:alert(1)"_s).isEmpty());
	assert(Link(u"https://example.org@other.org"_s).isEmpty());
	assert(Link(u"https://example.org/?a=b&c=1#d"_s) == u"https://example.org/?a=b&c=1#d"_s);

	const auto base = QUrl(u"https://example.org/api/ext/clients"_s);
	const auto launch = QUrl(u"https://example.org/app#tgWebAppData=a%3D%2520%26b%3D2&v=1"_s);
	assert(InitData(base, launch) == u"a=%20&b=2"_s);
	assert(InitData(base, QUrl(u"https://other.org/#tgWebAppData=test"_s)).isEmpty());
	assert(!SameOrigin(base, QUrl(u"http://example.org/app"_s)));
	assert(!SameOrigin(base, QUrl(u"https://example.org:8443/app"_s)));
	assert(InitData(base, base).isEmpty());
	std::puts("Badge captions, link buttons, login origin and launch data passed.");
}
