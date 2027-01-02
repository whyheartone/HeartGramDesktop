#pragma once

#include "base/weak_ptr.h"
#include "extera/extera_wallpaper_filter.h"
#include "media/clip/media_clip_reader.h"

#include <QtCore/QPointer>
#include <QtGui/QBrush>
#include <QtGui/QPixmap>

namespace Ui { struct RainSource; }

namespace Extera {

// The window owns the shared video. Previews and static filters are independent.
class ChatWallpaper final : public base::has_weak_ptr {
public:
	explicit ChatWallpaper(not_null<QWidget*> host, bool preview = false);

	void setHost(not_null<QWidget*> host);
	void configure(bool allowVideo);
	bool paintVideo(QPainter &p, QSize fill, bool paused, Ui::RainSource *rain = nullptr);
	[[nodiscard]] const QImage &poster() const { return _poster; }
	[[nodiscard]] bool filtering() const { return bool(_filter); }
	[[nodiscard]] const QPixmap &filtered(
		const QPixmap &source,
		bool current,
		qint64 photoKey = 0);
	[[nodiscard]] QBrush solid(QColor color);

private:
	void process(QImage image, qint64 key, bool video, qint64 photoKey = 0);

	QPointer<QWidget> _host;
	const bool _preview;
	WallpaperFilter _filter;
	QString _path;
	Media::Clip::ReaderPointer _reader;
	Media::Clip::FrameRequest _request;
	QImage _frame;
	QImage _poster;
	QPixmap _still;
	QBrush _solid;
	QColor _solidColor;
	qint64 _key = 0;
	qint64 _photoKey = 0;
	int _generation = 0;
	bool _stillDirty = false;
	bool _busy = false;
	bool _next = false;
	bool _paused = false;
};

} // namespace Extera
