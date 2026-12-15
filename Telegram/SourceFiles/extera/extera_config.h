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

class Config final {
public:
	[[nodiscard]] static Config &Instance();

	void setWorkingDir(const QString &path);

	[[nodiscard]] const BubbleAppearance &bubble(bool outgoing) const {
		return outgoing ? _outgoing : _incoming;
	}
	[[nodiscard]] bool bubbleOtherThemes() const { return _bubbleOtherThemes; }
	[[nodiscard]] int wallpaperDim() const { return _wallpaperDim; }
	[[nodiscard]] int wallpaperTint() const { return _wallpaperTint; }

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
	[[nodiscard]] QString path() const;

	QString _path;
	QJsonObject _values;
	rpl::event_stream<QString> _changes;
	base::Timer _saveTimer;
	base::Timer _appearanceTimer;
	BubbleAppearance _incoming;
	BubbleAppearance _outgoing;
	bool _bubbleOtherThemes = false;
	int _wallpaperDim = 0;
	int _wallpaperTint = 0;
	bool _loaded = false;

};

[[nodiscard]] bool Bool(const QString &key);
[[nodiscard]] int Int(const QString &key);
[[nodiscard]] QString String(const QString &key);
[[nodiscard]] int RecentStickersLimit(int serverLimit);

[[nodiscard]] QString SettingLink(const QString &id);
[[nodiscard]] QString SettingId(const QString &row);

} // namespace Extera
