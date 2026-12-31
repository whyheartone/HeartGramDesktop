#pragma once

#include "base/timer.h"
#include "extera/extera_seasonal.h"

#include <QtCore/QJsonObject>
#include <QtGui/QColor>

namespace Extera {

struct BubbleAppearance {
	QColor color; // Invalid = follow the active chat palette / pattern.
	int opacity = 100;
	int dim = 0;
};

struct ChatTileAppearance {
	int gap = 1;
	int radius = 20;
	int inner = 6;
	bool background = true;
};

struct ChatHighlightAppearance {
	QColor tint; // Invalid = the theme's own hue.
	int brightness = 0;
	int strength = 60;

	[[nodiscard]] bool isCustomized() const {
		return brightness || (strength && tint.isValid());
	}
	bool operator==(const ChatHighlightAppearance &) const = default;
};

class Config final {
public:
	[[nodiscard]] static Config &Instance();

	void setWorkingDir(const QString &path);

	[[nodiscard]] const BubbleAppearance &bubble(bool outgoing) const {
		return outgoing ? _outgoing : _incoming;
	}
	[[nodiscard]] bool bubbleOtherThemes() const { return _bubbleOtherThemes; }
	[[nodiscard]] bool weakDevice() const { return _weakDevice; }
	[[nodiscard]] const QString &wallpaperPath() const { return _wallpaperPath; }
	[[nodiscard]] bool wallpaperVideo() const { return !_wallpaperPath.isEmpty(); }
	[[nodiscard]] int wallpaperFilter() const { return _wallpaperFilter; }
	[[nodiscard]] int wallpaperIntensity() const { return _wallpaperIntensity; }
	[[nodiscard]] bool wallpaperCustom() const {
		return wallpaperVideo() || (_wallpaperFilter > 0 && _wallpaperIntensity > 0);
	}
	[[nodiscard]] int wallpaperEffect() const { return _wallpaperEffect; }
	[[nodiscard]] const Seasonal::Profiles &particles(bool menu = false) const {
		return menu ? _menuParticles : _wallpaperParticles;
	}
	[[nodiscard]] int wallpaperDim() const { return _wallpaperDim; }
	[[nodiscard]] int wallpaperTint() const { return _wallpaperTint; }
	[[nodiscard]] const ChatTileAppearance &chatTiles() const {
		return _chatTiles;
	}
	[[nodiscard]] const ChatHighlightAppearance &chatHighlight() const {
		return _chatHighlight;
	}

	[[nodiscard]] uint32 inlineRevision() const {
		return _inlineHighlights ? _inlineRevision : 0;
	}

	[[nodiscard]] bool boolValue(const QString &key) const;
	[[nodiscard]] int intValue(const QString &key) const;
	[[nodiscard]] QString stringValue(const QString &key) const;

	void setBool(const QString &key, bool value);
	void setInt(const QString &key, int value);
	void setString(const QString &key, const QString &value);

	[[nodiscard]] rpl::producer<bool> boolChanges(const QString &key) const;
	[[nodiscard]] rpl::producer<int> intChanges(const QString &key) const;
	[[nodiscard]] rpl::producer<QString> stringChanges(
		const QString &key) const;
	[[nodiscard]] rpl::producer<QString> changes() const;

	[[nodiscard]] QByteArray exportJson() const;
	bool importJson(const QByteArray &data);
	void reset();
	void resetKey(const QString &key);
	void saveNow();

private:
	Config();

	[[nodiscard]] QJsonValue value(const QString &key) const;
	void set(const QString &key, QJsonValue value);
	void load();
	void refreshAppearance();
	void refreshChatTiles();
	void refreshChatHighlight();
	[[nodiscard]] QString path() const;

	QString _path;
	QJsonObject _values;
	rpl::event_stream<QString> _changes;
	base::Timer _saveTimer;
	BubbleAppearance _incoming;
	BubbleAppearance _outgoing;
	ChatTileAppearance _chatTiles;
	ChatHighlightAppearance _chatHighlight;
	bool _bubbleOtherThemes = false;
	bool _weakDevice = false;
	QString _wallpaperPath;
	int _wallpaperFilter = 0;
	int _wallpaperIntensity = 100;
	int _wallpaperEffect = 0;
	Seasonal::Profiles _wallpaperParticles;
	Seasonal::Profiles _menuParticles;
	int _wallpaperDim = 0;
	int _wallpaperTint = 0;
	uint32 _inlineRevision = 1;
	bool _inlineHighlights = false;
	bool _loaded = false;
	bool _dirty = false;

};

[[nodiscard]] bool Bool(const QString &key);
[[nodiscard]] int Int(const QString &key);
[[nodiscard]] QString String(const QString &key);
[[nodiscard]] int RecentStickersLimit(int serverLimit);

} // namespace Extera
