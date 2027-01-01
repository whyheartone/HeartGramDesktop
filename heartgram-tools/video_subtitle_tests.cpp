// Standalone Qt Gui test. Link media_view_subtitle_track.cpp and use QT_QPA_PLATFORM=offscreen.
#include "media/view/media_view_subtitle_track.h"

#include <QtGui/QGuiApplication>

#include <cassert>
#include <cstdio>

namespace {

using namespace Media::View::Subtitles;

void CheckTiming() {
	const auto srt = Parse(
		"\xef\xbb\xbf" "1\r\n00:01:02,030 --> 00:01:05,120\r\n"
		"<b>Привет</b>\r\nПроверка &amp; тест\r\n\r\n"
		"2\r\n00:01:05,120 --> 00:01:06,000\r\nNext");
	assert(srt.size() == 2);
	assert(srt[0].text == QStringLiteral("Привет\nПроверка & тест"));
	assert(!At(srt, 62029));
	assert(At(srt, 62030) == &srt[0]);
	assert(At(srt, 65120) == &srt[1]);
	assert(!At(srt, 66000));
	assert(At(srt, 63000) == &srt[0]); // Rewind.
	const auto vtt = Parse(
		"WEBVTT\n\nNOTE\n00:00.010 --> 00:01.500\nskip\n\n"
		"id\n00:01.000 --> 00:02.500 align:start\n<c.red>hello</c>\n\n"
		"00:00.500 --> 00:10.000\nA &lt; B");
	assert(vtt.size() == 2);
	assert(At(vtt, 2000)->text == QStringLiteral("hello"));
	assert(At(vtt, 2500)->text == QStringLiteral("A < B"));
}

void CheckInvalidInput() {
	assert(Parse("00:01.999 --> 00:01.100\nx").empty());
	assert(Parse(QByteArray(kMaxFileBytes + 1, 'x')).empty());
	assert(Parse("00:00.100 --> 00:00.200\n\xff").empty());
	assert(Parse("WEBVTT\n\n00:08.001 --> 00:70.100\nx").empty());
	assert(Parse("00:00.100 --> 00:00.200\n" + QByteArray(2100, 'x')).empty());
}

void CheckLayout() {
	auto label = Label();
	for (const auto ratio : { 1., 1.5, 2. }) {
		for (const auto width : { 160, 320, 720 }) {
			auto cue = Cue{
				.text = QStringLiteral("Привет\nПроверка"),
				.length = 6,
			};
			const auto image = label.render(cue, width, 16, ratio);
			assert(!image.isNull() && image.width() <= width * ratio);
			const auto key = image.cacheKey();
			assert(key == label.render(cue, width, 16, ratio).cacheKey());
			auto white = 0;
			auto warm = 0;
			auto frame = 0;
			auto highlight = 0;
			for (auto y = 0; y != image.height(); ++y) {
				for (auto x = 0; x != image.width(); ++x) {
					const auto color = image.pixelColor(x, y);
					white += color.blue() > 220;
					frame += color.alpha() == 127;
					highlight += color.alpha() > 155 && color.blue() > 85 && color.blue() < 150;
					warm += color.red() > 210 && color.blue() < 160;
				}
			}
			assert(white > 3 && !warm && frame > 3 && highlight > 3);
			const auto start = label.render(cue, width, 16, ratio, 0);
			assert(start != image);
			assert(label.render(cue, width, 16, ratio, 500) == image);
			cue.highlight = 7;
			assert(image != label.render(cue, width, 16, ratio));
			cue = { .text = QStringLiteral("раз два"), .highlight = 4, .length = 3, .previous = 0 };
			const auto moving = label.render(cue, width, 16, ratio, 60);
			assert(moving != label.render(cue, width, 16, ratio, 240));
			assert(moving == label.render(cue, width, 16, ratio, 60));
			cue.text = QString(2047, QChar(u'x'));
			assert(label.render(cue, width, 16, ratio).height() < 140 * ratio);
		}
	}
}

} // namespace

int main(int argc, char **argv) {
	auto app = QGuiApplication(argc, argv);
	CheckTiming();
	CheckInvalidInput();
	CheckLayout();
	std::puts("Subtitle timing, validation, wrapping, highlights and DPI passed.");
}
