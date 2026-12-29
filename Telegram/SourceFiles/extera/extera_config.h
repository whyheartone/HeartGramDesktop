#pragma once

#include "base/timer.h"

#include <QtCore/QJsonObject>
#include <QtGui/QColor>

namespace Extera {

struct BubbleAppearance {
	QColor color; // Invalid = follow the active chat palette / pattern.
	int opacity = 100;
	int dim = 0;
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
	[[nodiscard]] bool wallpaperVideo() const { return _wallpaperVideo; }
	[[nodiscard]] bool wallpaperCustom() const { return _wallpaperCustom; }
	[[nodiscard]] int wallpaperEffect() const { return _wallpaperEffect; }
	[[nodiscard]] int wallpaperDensity() const { return _wallpaperDensity; }
	[[nodiscard]] int chatListDensity() const { return _chatListDensity; }
	[[nodiscard]] int wallpaperSpeed() const { return _wallpaperSpeed; }
	[[nodiscard]] int wallpaperDim() const { return _wallpaperDim; }
	[[nodiscard]] int wallpaperTint() const { return _wallpaperTint; }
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
	void refreshChatHighlight();
	[[nodiscard]] QString path() const;

	QString _path;
	QJsonObject _values;
	rpl::event_stream<QString> _changes;
	base::Timer _saveTimer;
	BubbleAppearance _incoming;
	BubbleAppearance _outgoing;
	ChatHighlightAppearance _chatHighlight;
	bool _bubbleOtherThemes = false;
	bool _wallpaperVideo = false;
	bool _wallpaperCustom = false;
	int _wallpaperEffect = 0;
	int _wallpaperDensity = 100;
	int _chatListDensity = 100;
	int _wallpaperSpeed = 100;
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
