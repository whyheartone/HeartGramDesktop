#include "extera/extera_wallpaper.h"

#include "extera/extera_config.h"
#include "extera/extera_text.h"
#include "ui/effects/animations.h"
#include "ui/effects/rain_lens.h"
#include "ui/power_saving.h"
#include "ui/toast/toast.h"

#include <crl/crl_async.h>
#include <QtGui/QPainter>
#include <QtWidgets/QWidget>

namespace Extera {

ChatWallpaper::ChatWallpaper(not_null<QWidget*> host, bool preview)
: _host(host.get())
, _preview(preview) {
}

void ChatWallpaper::setHost(not_null<QWidget*> host) {
	if (_host.data() != host.get()) {
		_host = host.get();
		_next = true;
	}
}

void ChatWallpaper::configure(bool allowVideo) {
	const auto &config = Config::Instance();
	const auto filter = WallpaperFilter{
		config.wallpaperFilter(),
		config.wallpaperIntensity(),
		style::ConvertScale(1) * style::DevicePixelRatio(),
	};
	const auto samePath = allowVideo ? (_path == config.wallpaperPath()) : _path.isEmpty();
	if (samePath && filter == _filter) {
		return;
	}
	const auto resize = bool(_filter) != bool(filter);
	++_generation;
	_filter = filter;
	_solidColor = QColor();
	_solid = QBrush();
	_stillDirty = true;
	_next = true;
	if (!_filter || !samePath) {
		_still = QPixmap();
		_key = _photoKey = 0;
	}
	if (!samePath) {
		_path = allowVideo ? config.wallpaperPath() : QString();
		_poster = QImage();
		_frame = QImage();
		_reader.reset();
		_request = {};
	} else if (resize && !_preview) {
		// current() can resize a running reader without seeking to the start.
		_request.frame = QSize();
	}
}

void ChatWallpaper::process(QImage image, qint64 key, bool video, qint64 photoKey) {
	// Consume at most one frame at a time. Never queue frames behind a
	// slow filter and never let a previous selection replace a newer one.
	_busy = true;
	const auto weak = base::make_weak(this);
	const auto generation = _generation;
	const auto filter = _filter;
	crl::async([=] {
		if (!weak) {
			return;
		}
		crl::on_main(weak, [=, result = filter.apply(image)]() mutable {
			_busy = false;
			if (generation == _generation) {
				if (video) {
					_frame = result.isNull() ? image : std::move(result);
				} else {
					_still = QPixmap::fromImage(result.isNull() ? image : std::move(result));
					_key = key;
					_photoKey = photoKey;
					_stillDirty = false;
				}
			}
			if (_host) {
				_host->update();
			}
		});
	});
}

const QPixmap &ChatWallpaper::filtered(
		const QPixmap &source,
		bool current,
		qint64 photoKey) {
	if (!_filter || source.isNull()) {
		return source;
	}
	const auto same = (_key == source.cacheKey() && _photoKey == photoKey);
	if (same && !_stillDirty) {
		return _still;
	}
	if (current && !_busy && !_reader) {
		process(source.toImage(), source.cacheKey(), false, photoKey);
	}
	// A filter change can reuse this pixmap. A resize also needs proof
	// that the replacement pixmap came from the very same source photo.
	const auto resized = (photoKey && photoKey == _photoKey);
	return (current && (same || resized) && !_still.isNull()) ? _still : source;
}

QBrush ChatWallpaper::solid(QColor color) {
	if (!_filter) {
		return QBrush(color);
	}
	if (color != _solidColor) {
		// Common period of the glyphs, scanlines, dots and ordered dither.
		auto tile = QImage(QSize(20, 28) * std::clamp(_filter.unit, 1, 8),
			QImage::Format_ARGB32_Premultiplied);
		tile.fill(color);
		_solidColor = color;
		_solid = QBrush(_filter.apply(std::move(tile)));
	}
	return _solid;
}

bool ChatWallpaper::paintVideo(QPainter &p, QSize fill, bool paused, Ui::RainSource *rain) {
	using namespace Media::Clip;
	if (!_host || _path.isEmpty() || fill.isEmpty() || _reader.isBad()) {
		return false;
	}
	paused = paused || anim::Disabled() || PowerSaving::On(PowerSaving::kChatBackground)
		|| Config::Instance().weakDevice() || _host->window()->isMinimized();
	if (!_reader) {
		_paused = paused;
		_reader = MakeReader(_path, [=](Notification notification) {
			if (!_reader || !_host) {
				return;
			}
			if (_reader->state() == State::Error || _reader->state() == State::Finished) {
				// Reader owns this callback. Release it on the next paint.
				_frame = QImage();
				_poster = QImage();
				++_generation;
				if (_preview) {
					Ui::Toast::Show(_host.data(), Text(u"Не удалось открыть видеообои"_q,
						u"Could not open video wallpaper"_q));
				}
				_host->update();
			} else if (!_paused || _frame.isNull() || notification == Notification::Reinit) {
				_next = true;
				if (!_busy) {
					_host->update();
				}
			}
		}, Reader::Mode::Wallpaper);
		return false;
	}
	if (_reader->state() != State::Reading) {
		_reader.setBad();
		return false;
	}
	if (!_reader->ready()) {
		return false;
	}
	const auto started = _reader->started();
	if (!started || _request.frame.isEmpty()) {
		// Bound the decoded surface independently of the size of the original.
		const auto size = QSize(_reader->width(), _reader->height());
		const auto limit = (_preview ? 480 : _filter ? 960 : 1920) / style::DevicePixelRatio();
		_request.frame = size.scaled(std::min(limit, size.width()),
			std::min(limit, size.height()), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
		if (!started) {
			_reader->start(_request);
		}
		_next = true;
	}
	if (paused != _paused || (!paused && _reader->autoPausedGif())) {
		_paused = paused;
		_next = true;
	}
	if (_next && !_busy) {
		_next = false;
		const auto image = _reader->current(_request, paused ? 0 : crl::now());
		if (!image.isNull()) {
			if (_preview && _poster.isNull()) {
				_poster = image;
			}
			if (_filter) {
				process(image, 0, true);
			} else {
				_frame = image;
			}
		}
	}
	if (_frame.isNull()) {
		return false;
	}
	const auto crop = fill.scaled(_frame.size(), Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
	auto source = QRect(QPoint(), crop);
	source.moveCenter(_frame.rect().center());
	if (rain) {
		*rain = { _frame, source, QRect(QPoint(), fill) };
	}
	p.save();
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.drawImage(QRect(QPoint(), fill), _frame, source);
	p.restore();
	return true;
}

} // namespace Extera
