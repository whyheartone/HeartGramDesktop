// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "data/data_msg_id.h"
#include "ui/widgets/buttons.h"

namespace Ui {
class FlatLabel;
} // namespace Ui

namespace Info::Profile {

struct MusicButtonData;

class AyuMusicButton final : public Ui::RippleButton
{
public:
	explicit AyuMusicButton(QWidget *parent);
	~AyuMusicButton();

	void updateData(MusicButtonData data);
	void clearData();
	void setOverrideBg(std::optional<QColor> color);
	[[nodiscard]] FullMsgId messageId() const { return _msgId; }

private:
	void refreshColors();
	void paintEvent(QPaintEvent *e) override;
	int resizeGetHeight(int newWidth) override;
	QImage prepareRippleMask() const override;

	std::unique_ptr<Ui::FlatLabel> _performer;
	std::unique_ptr<Ui::FlatLabel> _title;
	FullMsgId _msgId;
	uint64 _request = 0;
	QPixmap _cover;
	QPixmap _fallback;
	std::optional<QRgb> _tint;
	std::optional<QColor> _overrideBg;
	QColor _background;
	QColor _gradientEnd;
	bool _gradient = false;
};

} // namespace Info::Profile
