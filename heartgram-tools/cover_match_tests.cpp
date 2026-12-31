// Offline test. Link itunes_search.cpp against Qt Core, Gui and Network.
// MatchCoverUrl only consumes synthetic metadata and never contacts a service.
#include "ayu/ui/utils/itunes_search.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>

#include <cassert>
#include <cstdio>

int main() {
	using Ayu::Ui::Itunes::MatchCoverUrl;

	const auto match = [](const char *artist, const char *title, const char *json) {
		return MatchCoverUrl(
			QByteArray(json),
			QString::fromUtf8(artist),
			QString::fromUtf8(title));
	};
	const auto many = R"json({"results":[
		{"artistName":"River","trackName":"Lighthouse","artworkUrl100":"long"},
		{"artistName":"Birch","trackName":"Light","artworkUrl100":"other"},
		{"artistName":"River","trackName":"Light (Remix)","artworkUrl100":"mix"},
		{"artistName":"River","trackName":"Light (feat. Sky)","artworkUrl100":"guest"},
		{"artistName":"River & Sky","trackName":"Light","artworkUrl100":"joint"},
		{"artistName":"River","trackName":"Light","artworkUrl100":"same"}
	]})json";
	assert(match("River", "light!", many) == QString::fromUtf8("same"));
	assert(match("River", "Light (Remix)", many) == QString::fromUtf8("mix"));
	assert(match("river", "light feat. sky", many) == QString::fromUtf8("guest"));
	assert(match("RIVER ft. SKY", "light", many) == QString::fromUtf8("joint"));
	assert(match("River", "Light (Slowed)", many).isEmpty());
	assert(match("Else", "Light", many).isEmpty());
	assert(match("River", "House", many).isEmpty());
	assert(match("River", "Sunlight", many).isEmpty());
	assert(match("River", "", many).isEmpty());
	assert(match("", "Light", many).isEmpty());
	assert(match("River", "Light", "{").isEmpty());

	const auto one = R"json({"results":[
		{"artistName":"Left Bank","trackName":"A","artworkUrl100":"short"},
		{"artistName":"Альфа & Бета","trackName":"Сон","artworkUrl100":"ru"},
		{"artistName":"Sun","trackName":"Home (feat. Sky)","artworkUrl100":"feat"},
		{"artistName":"Rock","trackName":"Boom","artworkUrl100":""}
	]})json";
	assert(match("Left Bank", "A", one) == QString::fromUtf8("short"));
	assert(match("Bank", "A", one).isEmpty());
	assert(match("Le", "A", one).isEmpty());
	assert(match("альфа", "СОН", one) == QString::fromUtf8("ru"));
	assert(match("Гамма feat. Бета", "Сон", one).isEmpty());
	assert(match("Sun", "Home", one) == QString::fromUtf8("feat"));
	assert(match("Sun", "Home (feat. Lake)", one).isEmpty());
	assert(match("Rock", "Boom", one).isEmpty());
	std::puts("19 artwork selection checks passed.");
}
