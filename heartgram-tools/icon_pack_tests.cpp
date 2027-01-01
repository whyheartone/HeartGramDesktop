#include "extera/icons/heartgram_icon_masks.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtGui/QGuiApplication>
#include <cassert>
#include <cstdio>

int main(int argc, char **argv) {
	QGuiApplication app(argc, argv);
	assert(argc == 2);
	for (const auto name : { "solar", "remix", "lucide", "tabler", "phosphor",
			"phosphor_fill", "phosphor_duotone" }) {
		QFile file(QString::fromLocal8Bit(argv[1]) + "/" + name + ".json");
		assert(file.open(QIODevice::ReadOnly));
		const auto pack = QJsonDocument::fromJson(file.readAll()).object();
		HeartGramIcons::SetPack(pack);
		const auto icons = pack.value("icons").toObject();
		assert(icons.size() > 400);
		for (const auto key : { "chat/input_record", "chat/input_video", "chat/input_send" }) {
			assert(HeartGramIcons::HasIcon(QLatin1StringView(key)));
		}
		if (QByteArray(name) == "remix" || QByteArray(name) == "solar") {
			assert(HeartGramIcons::HasIcon(QLatin1StringView("chat/input_attach")));
			assert(HeartGramIcons::HasIcon(QLatin1StringView("chat/input_smile_face")));
		}
		for (auto i = icons.begin(); i != icons.end(); ++i) {
			const auto tagged = "HG:" + i.key().toUtf8() + "\nPNG";
			auto raw = QByteArray::fromRawData(tagged.constData(), tagged.size());
			const auto svg = HeartGramIcons::TakeReplacement(raw);
			assert(raw == "PNG" && !svg.isEmpty());
			const auto image = HeartGramIcons::Render(svg, 24, 24, 2);
			assert(image.size() == QSize(48, 48) && image.devicePixelRatio() == 2);
			auto visible = false;
			for (auto y = 0; y != image.height() && !visible; ++y) {
				for (auto x = 0; x != image.width(); ++x) {
					if (qBlue(image.pixel(x, y)) > 0) {
						visible = true;
						break;
					}
				}
			}
			if (!visible) {
				fprintf(stderr, "%s: empty %s\n", name, qPrintable(i.key()));
				return 1;
			}
		}
		printf("%s: %d rendered\n", name, int(icons.size()));
	}
	HeartGramIcons::SetPack({});
	assert(!HeartGramIcons::HasIcon(QLatin1StringView("chat/input_record")));
	auto missing = QByteArray::fromRawData("HG:menu/edit\nSVG:test", 21);
	assert(HeartGramIcons::TakeReplacement(missing).isEmpty() && missing == "SVG:test");
	auto raw = QByteArray("GENERATE:SIZE:");
	assert(HeartGramIcons::TakeReplacement(raw).isEmpty() && raw == "GENERATE:SIZE:");
}
