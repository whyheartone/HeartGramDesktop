#pragma once

#include "data/data_msg_id.h"

#include <QtGui/QColor>
#include <QtGui/QImage>

#include <array>
#include <memory>

class DocumentData;
class QWidget;

namespace Data {
class DocumentMedia;
} // namespace Data

namespace Ui {
class LayerManager;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Extera {

struct PlayerCover {
	QImage image;
	QRgb seed = 0;
	bool has = false;
};

struct PlayerPalette {
	QColor background;
	QColor surface;
	QColor text;
	QColor textSecondary;
	QColor accent;
	QColor onAccent;
	QColor tonal;
	QColor onTonal;
	QColor track;
	std::array<QColor, 4> glow;

	friend bool operator==(const PlayerPalette &, const PlayerPalette &) = default;
};

// PlayerColors.fromSeed: Lab tones of the seed colour of the cover.
[[nodiscard]] PlayerPalette MakePalette(QRgb seed, bool light);
[[nodiscard]] QRgb DefaultPlayerSeed();
[[nodiscard]] bool PlayerLightTheme();

// Yields a snapshot on the UI thread, including a synchronous cache hit.
void LoadPlayerThumbnail(
	const std::shared_ptr<Data::DocumentMedia> &media,
	FullMsgId context,
	bool allowDownload,
	Fn<void(QImage)> done);

// May call back right away (cached) or later; the caller guards its own lifetime.
void LoadPlayerCover(
	not_null<DocumentData*> document,
	FullMsgId context,
	int sizePx,
	Fn<void(const PlayerCover &)> done);

void ShowPlayerBox(not_null<Window::SessionController*> controller);
[[nodiscard]] bool FocusPlayerScreen(not_null<QWidget*> widget);
void StackBelowPlayer(not_null<QWidget*> widget);
void ShowPlayerScreen(not_null<Window::SessionController*> controller);
void ShowPlayerSettingsBox(
	not_null<Ui::LayerManager*> layers,
	int availableWidth,
	const PlayerPalette &palette);

} // namespace Extera
