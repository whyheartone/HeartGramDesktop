#pragma once

#include "data/data_document.h"
#include "extera/extera_player_box.h"
#include "ui/image/image.h"
#include "ui/style/style_core_scale.h"
#include "ui/style/style_core_types.h"

#include <QtCore/QCache>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <cmath>

namespace Extera {

// The screen owns the viewport and the animated equalizer. Only completed,
// static rows are reusable while that viewport moves.
class PlayerQueueRows final {
public:
	struct Layout {
		const PlayerPalette &palette;
		QRectF area;
		int height;
		style::font title;
		style::font artist;
		bool stableColors;
		bool scrolling;
	};

	struct Row {
		qreal top;
		QRectF cover;
		DocumentData *document;
		Image *thumb;
		bool current;
		QColor *equalizerInk;
	};

	void paint(QPainter &p, const Layout &layout, const Row &row);
	void clear() {
		_tiles.clear();
	}

private:
	QCache<quint64, QPixmap> _tiles{ 12 * 1024 }; // KiB.
};

inline void PlayerQueueRows::paint(
		QPainter &p,
		const Layout &layout,
		const Row &row) {
	const auto &c = layout.palette;
	const auto &area = layout.area;
	const auto rowHeight = layout.height;
	const auto &titleFont = layout.title;
	const auto &subFont = layout.artist;
	const auto top = row.top;
	const auto &cover = row.cover;
	const auto side = int(cover.left());
	const auto document = row.document;
	const auto thumb = row.thumb;
	const auto current = row.current;
	const auto ratio = p.device()->devicePixelRatioF();
	const auto baseline = [=](int offset) {
		return std::round(offset * ratio) / ratio;
	};
	const auto titleY = baseline(style::ConvertScale(9) + titleFont->ascent);
	const auto artistY = baseline(style::ConvertScale(29) + subFont->ascent);
	// Avoid resampling text between physical pixels on fractional displays.
	const auto tileSize = QSize(int(area.width()), rowHeight) * ratio;
	const auto tileCost = (qint64(tileSize.width()) * tileSize.height() + 255) / 256;
	const auto cacheRows = layout.stableColors
		&& tileCost > 0
		&& tileCost * (int(area.height() / rowHeight) + 3) <= _tiles.maxCost()
		&& std::round(area.left() * ratio) == area.left() * ratio
		&& tileSize.height() == rowHeight * ratio
		&& tileSize.width() == area.width() * ratio;
	if (current) {
		p.setPen(Qt::NoPen);
		p.setBrush(c.surface);
		const auto rect = QRectF(
			side - style::ConvertScale(8),
			top + style::ConvertScale(2),
			area.width() - style::ConvertScale(12) * 2,
			rowHeight - style::ConvertScale(4));
		const auto rounding = style::ConvertScaleExact(16.);
		p.drawRoundedRect(rect, rounding, rounding);
	}
	const auto radius = current ? style::ConvertScaleExact(12.) : cover.width() / 2.;
	const auto draw = [&](QPainter &out) {
		out.setPen(Qt::NoPen);
		auto clip = QPainterPath();
		clip.addRoundedRect(cover, radius, radius);
		if (thumb) {
			out.save();
			out.setClipPath(clip, Qt::IntersectClip);
			const auto &pix = thumb->pix(style::ConvertScale(44), style::ConvertScale(44));
			out.drawPixmap(cover, pix, QRectF(pix.rect()));
			out.restore();
			out.setBrush(QColor(0, 0, 0, 90));
			out.drawPath(clip);
		} else {
			out.setBrush(current ? c.accent : c.tonal);
			out.drawPath(clip);
		}
		out.setBrush(thumb ? QColor(Qt::white) : (current ? c.onAccent : c.onTonal));
		const auto center = cover.center();
		if (row.equalizerInk) {
			*row.equalizerInk = out.brush().color();
		} else {
			const auto h = style::ConvertScaleExact(6.);
			auto tri = QPainterPath();
			tri.moveTo(center.x() + h, center.y());
			tri.lineTo(center.x() - h * 0.7, center.y() - h);
			tri.lineTo(center.x() - h * 0.7, center.y() + h);
			tri.closeSubpath();
			out.drawPath(tri);
		}
		auto title = QString();
		auto subtitle = QString();
		if (document) {
			if (const auto song = document->song()) {
				title = song->title;
				subtitle = song->performer;
			}
			if (title.isEmpty()) {
				title = document->filename();
			}
		}
		const auto textLeft = side + style::ConvertScale(60);
		const auto textWidth = int(area.right()) - textLeft - style::ConvertScale(20);
		out.setPen(current ? c.accent : c.text);
		out.setFont(titleFont->f);
		out.drawText(QPointF(textLeft, top + titleY), titleFont->elided(title, textWidth));
		out.setPen(c.textSecondary);
		out.setFont(subFont->f);
		out.drawText(QPointF(textLeft, top + artistY), subFont->elided(subtitle, textWidth));
	};
	// The active row has animated controls. A pending thumbnail must
	// get a chance to replace its placeholder on the very next paint.
	if (!cacheRows || current || !document
		|| (!thumb && document->hasThumbnail())) {
		draw(p);
		return;
	}
	const auto key = quint64(document->id);
	const auto at = QPointF(area.left(), top);
	const auto cached = _tiles.object(key);
	if (cached && cached->size() == tileSize
		&& cached->devicePixelRatioF() == ratio) {
		p.drawPixmap(at, *cached);
	} else if (!layout.scrolling) {
		draw(p);
	} else {
		auto tile = QPixmap(tileSize);
		if (tile.isNull()) {
			draw(p);
			return;
		}
		tile.setDevicePixelRatio(ratio);
		tile.fill(Qt::transparent);
		{
			auto q = QPainter(&tile);
			q.setRenderHints(p.renderHints());
			q.translate(-at);
			draw(q);
		}
		p.drawPixmap(at, tile);
		_tiles.insert(key, new QPixmap(std::move(tile)), int(tileCost));
	}
}

} // namespace Extera
