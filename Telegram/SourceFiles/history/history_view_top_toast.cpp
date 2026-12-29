/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "history/history_view_top_toast.h"

#include "core/ui_integration.h"
#include "ui/toast/toast.h"
#include "ui/widgets/elastic_scroll.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/scroll_area.h"
#include "ui/widgets/tooltip.h"
#include "ui/rect.h"
#include "ui/painter.h"

#include "styles/style_chat.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

namespace HistoryView {

namespace {

constexpr auto kAnchoredTooltipDuration = 4 * crl::time(1000);

[[nodiscard]] crl::time CountToastDuration(const TextWithEntities &text) {
	return std::clamp(
		crl::time(1000) * int(text.text.size()) / 14,
		crl::time(1000) * 5,
		crl::time(1000) * 8);
}

} // namespace

InfoTooltip::InfoTooltip() = default;

void InfoTooltip::show(
		not_null<QWidget*> parent,
		not_null<Main::Session*> session,
		const TextWithEntities &text,
		Fn<void()> hiddenCallback) {
	hide(anim::type::normal);
	_topToast = Ui::Toast::Show(parent, Ui::Toast::Config{
		.text = text,
		.textContext = Core::TextContext({ .session = session }),
		.icon = &st::historyInfoToastIcon,
		.st = &st::historyInfoToast,
		.attach = RectPart::Top,
		.duration = CountToastDuration(text),
	});
	if (const auto strong = _topToast.get()) {
		if (hiddenCallback) {
			QObject::connect(
				strong->widget(),
				&QObject::destroyed,
				hiddenCallback);
		}
	} else if (hiddenCallback) {
		hiddenCallback();
	}
}

void InfoTooltip::hide(anim::type animated) {
	if (const auto strong = _topToast.get()) {
		if (animated == anim::type::normal) {
			strong->hideAnimated();
		} else {
			strong->hide();
		}
	}
}

void AnchoredTooltip::show(
		not_null<Ui::ElasticScroll*> scroll,
		QRect globalArea,
		TextWithEntities text) {
	show(scroll, scroll->scrolls(), globalArea, std::move(text));
}

void AnchoredTooltip::show(
		not_null<QWidget*> widget,
		rpl::producer<> scrolls,
		QRect globalArea,
		TextWithEntities text) {
	if (globalArea.isEmpty()) {
		globalArea = QRect(QCursor::pos(), Size(1));
	}
	_tooltip = base::make_unique_q<Ui::ImportantTooltip>(
		widget,
		Ui::MakeNiceTooltipLabel(
			widget,
			rpl::single(std::move(text)),
			st::boxWideWidth,
			st::defaultImportantTooltipLabel),
		st::defaultImportantTooltip);
	const auto raw = _tooltip.get();
	raw->toggleFast(false);

	const auto local = QRect(
		widget->mapFromGlobal(globalArea.topLeft()),
		globalArea.size());
	raw->pointAt(local, RectPart::Top | RectPart::Center);
	raw->toggleAnimated(true);
	raw->hideAfter(kAnchoredTooltipDuration);

	std::move(scrolls) | rpl::on_next([=] {
		raw->toggleAnimated(false);
	}, raw->lifetime());
}

void AnchoredTooltip::showInlineResult(
		not_null<Ui::ElasticScroll*> scroll,
		Fn<QRect()> anchor,
		QString result,
		QString original) {
	const auto &stHint = st::historyInlineResult;
	const auto edge = stHint.arrow + stHint.arrowSkipMin + stHint.margin.left();
	const auto inset = stHint.margin.left() + stHint.padding.left();
	const auto available = scroll->width() - 2 * inset;
	const auto initial = anchor().intersected(scroll->rect());
	if (scroll->width() < 2 * edge
			|| available <= 0
			|| initial.isEmpty()) {
		return;
	}
	const auto &main = st::semiboldFont;
	const auto &small = st::defaultImportantTooltipLabel.style.font;
	const auto width = std::min({
		available,
		style::ConvertScale(260),
		std::max(main->width(result), small->width(original)),
	});
	const auto gap = style::ConvertScale(2);
	const auto height = main->height + (original.isEmpty() ? 0 : gap + small->height);
	auto content = object_ptr<Ui::RpWidget>(scroll);
	const auto label = content.data();
	label->resize(width, height);
	const auto title = main->elided(result, width);
	const auto subtitle = small->elided(original, width);
	label->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(label);
		p.setPen(st::defaultImportantTooltipLabel.textFg->c);
		p.setFont(main->f);
		p.drawText(QRect(0, 0, width, main->height), Qt::AlignCenter, title);
		if (!subtitle.isEmpty()) {
			p.setOpacity(0.76);
			p.setFont(small->f);
			p.drawText(QRect(0, main->height + gap, width, small->height),
				Qt::AlignCenter, subtitle);
		}
	}, label->lifetime());

	// A little more separation from the message under this particular
	// tooltip. Keep the theme hue and leave other Telegram toasts alone.
	auto background = stHint.bg->c;
	background.setAlpha(std::min(255, background.alpha() + 12));
	const auto fill = label->lifetime().make_state<style::owned_color>(background);
	const auto hint = label->lifetime().make_state<style::ImportantTooltip>(stHint);
	hint->bg = fill->color();
	// ImportantTooltip normally travels towards its anchor. Start the arrow
	// at the number instead, on either side of the line. Its side selection
	// adds shift to the required space, so compensate in the vertical margins.
	const auto travel = gap + initial.height() / 2;
	hint->shift = -travel;
	hint->margin.setTop(stHint.margin.top() + travel);
	hint->margin.setBottom(stHint.margin.bottom() + travel);
	_tooltip = base::make_unique_q<Ui::ImportantTooltip>(
		scroll, std::move(content), *hint);
	const auto raw = _tooltip.get();
	raw->setAttribute(Qt::WA_TransparentForMouseEvents);
	raw->toggleFast(false);
	const auto originalWidth = scroll->width();
	const auto last = raw->lifetime().make_state<QRect>();
	const auto follow = [=] {
		const auto area = anchor().intersected(scroll->rect());
		if (area.isEmpty() || scroll->width() != originalWidth) {
			raw->toggleFast(false);
			return;
		}
		if (*last != area) {
			*last = area;
			// Leave room for the arrow and rounded corners at either edge.
			// ImportantTooltip flips below when space above is insufficient.
			const auto x = std::clamp(area.center().x(), edge, originalWidth - edge);
			// A line can be almost entirely scrolled out of view. Respect the
			// viewport margins even when only one pixel remains visible.
			const auto top = std::min(area.y() - gap,
				scroll->height() - stHint.margin.bottom());
			const auto bottom = std::max(area.y() + area.height() + gap,
				stHint.margin.top());
			raw->pointAt(QRect(x, top, 1, bottom - top),
				RectPart::Top | RectPart::Center);
		}
	};
	follow();
	raw->setHiddenCallback([=] { raw->deleteLater(); });
	raw->toggleAnimated(true);
	raw->hideAfter(crl::time(2800));
	scroll->scrolls() | rpl::on_next(follow, raw->lifetime());
	scroll->geometryValue() | rpl::skip(1) | rpl::on_next(follow, raw->lifetime());
}

void AnchoredTooltip::hide() {
	if (const auto raw = _tooltip.get()) {
		raw->toggleAnimated(false);
	}
}

} // namespace HistoryView
