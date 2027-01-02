#include "settings/sections/settings_seasonal_effect.h"

#include "extera/extera_config.h"
#include "extera/extera_seasonal.h"
#include "extera/extera_text.h"
#include "lang/lang_keys.h"
#include "mainwindow.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "ui/abstract_button.h"
#include "ui/effects/snowflakes.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/power_saving.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/continuous_sliders.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/padding_wrap.h"
#include "extera/extera_wallpaper.h"
#include "ui/chat/chat_theme.h"
#include "window/section_widget.h"
#include "window/themes/window_theme.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"

#include <QtCore/QDate>
#include <QtCore/QPointer>
#include <QtGui/QPainterPath>

namespace Settings {
namespace {

namespace Seasonal = Extera::Seasonal;
using Extera::Text;
using Profile = Seasonal::Profile;

struct Draft {
	Seasonal::Profiles profiles;
	int selected = 0;
	int kind = 0;
	bool list = false;
	bool editable = false;
	std::vector<Fn<void()>> sync;
	Fn<void()> refresh;
};

[[nodiscard]] QStringList Names(bool menu, bool compact) {
	auto result = QStringList{
		Text(u"Нет"_q, u"Off"_q),
		Text(u"Снег"_q, u"Snow"_q),
		compact ? Text(u"Сакура"_q, u"Sakura"_q)
			: Text(u"Лепестки сакуры"_q, u"Cherry blossoms"_q),
		compact ? Text(u"Листья"_q, u"Leaves"_q)
			: Text(u"Кленовые листья"_q, u"Maple leaves"_q),
	};
	if (menu) {
		result.push_back(compact ? Text(u"Праздники"_q, u"Holidays"_q)
			: Text(u"Авто · по праздникам"_q, u"Auto · holidays"_q));
	}
	result.push_back(Text(u"Светлячки"_q, u"Fireflies"_q));
	result.push_back(compact ? Text(u"По сезону"_q, u"Seasonal"_q)
		: Text(u"Авто · по сезонам"_q, u"Auto · seasons"_q));
	result.push_back(Text(u"Дождь"_q, u"Rain"_q));
	return result;
}

void BindPreview(
		not_null<Ui::FixedHeightWidget*> preview,
		not_null<Draft*> draft,
		bool expanded) {
	const auto raw = preview.get();
	const auto particles = raw->lifetime().make_state<Ui::WallpaperSnow>(raw);
	const auto theme = std::shared_ptr<Ui::ChatTheme>(
		Window::Theme::DefaultChatThemeOn(raw->lifetime()));
	const auto wallpaper = raw->lifetime().make_state<Extera::ChatWallpaper>(raw, true);
	const auto listTitle = Text(u"Список чатов"_q, u"Chat list"_q);
	const auto expand = Text(u"Развернуть"_q, u"Expand"_q);
	theme->repaintBackgroundRequests() | rpl::on_next([=] {
		raw->update();
	}, raw->lifetime());
	PowerSaving::Changes() | rpl::on_next([=] {
		raw->update();
	}, raw->lifetime());
	raw->paintRequest() | rpl::on_next([=] {
		const auto frame = raw->rect();
		if (frame.isEmpty()) {
			return;
		}
		auto p = QPainter(raw);
		const auto radius = st::exteraCardRadius;
		auto clip = QPainterPath();
		clip.addRoundedRect(QRectF(frame), radius, radius);
		p.setRenderHint(QPainter::Antialiasing);
		p.setClipPath(clip);
		p.fillRect(frame, st::windowBg->c);
		// Freeze the background frame, not the particles, for video wallpapers.
		wallpaper->configure(true);
		auto rain = Ui::RainSource();
		Window::SectionWidget::PaintBackground(
			p, theme.get(), frame.size(), frame, true, wallpaper,
			draft->kind == Extera::Seasonal::kRain ? &rain : nullptr);
		particles->paint(p, Extera::Config::Instance().weakDevice(),
			draft->kind, draft->profiles, draft->list, &rain);
		const auto badge = [&](const QString &text, bool right) {
			const auto w = st::normalFont->width(text) + 2 * radius;
			const auto area = QRect(right ? frame.width() - w - radius : radius,
				radius, w, st::normalFont->height + radius);
			p.setBrush(QColor(0, 0, 0, 144));
			p.setPen(Qt::NoPen);
			p.drawRoundedRect(area, radius, radius);
			p.setFont(st::normalFont);
			p.setPen(Qt::white);
			p.drawText(area, Qt::AlignCenter, text);
		};
		if (!expanded) {
			badge(expand, true);
		}
		if (draft->list) {
			badge(listTitle, false);
		}
	}, raw->lifetime());
}

void AddOptions(
		not_null<Ui::VerticalLayout*> parent,
		not_null<Draft*> draft,
		bool menu) {
	const auto labels = Names(menu, true);
	// The display order follows the phone. The stored indices remain stable.
	const auto order = menu
		? std::array{ 0, 6, 4, 1, 7, 2, 3, 5 }
		: std::array{ 0, 5, 1, 6, 2, 3, 4, -1 };
	const auto gap = style::ConvertScale(5);
	const auto height = std::max(style::ConvertScale(34), st::normalFont->height + 2 * gap);
	const auto grid = parent->add(object_ptr<Ui::FixedHeightWidget>(
		parent, 2 * height + gap), style::margins{ 0, 2 * gap, 0, gap });
	for (auto i = 0; i != int(labels.size()); ++i) {
		const auto button = Ui::CreateChild<Ui::AbstractButton>(grid);
		const auto choice = order[i];
		const auto label = labels[choice];
		const auto count = (i < 4) ? 4 : int(labels.size()) - 4;
		button->setPointerCursor(true);
		button->setAccessibleName(label);
		button->setClickedCallback([=] {
			draft->selected = choice;
			draft->refresh();
		});
		grid->widthValue() | rpl::on_next([=](int width) {
			const auto x = [&](int index) { return (width + gap) * index / count; };
			const auto column = i % 4;
			button->setGeometry(x(column), (i / 4) * (height + gap),
				std::max(0, x(column + 1) - x(column) - gap), height);
		}, button->lifetime());
		button->paintRequest() | rpl::on_next([=] {
			auto p = QPainter(button);
			p.setRenderHint(QPainter::Antialiasing);
			const auto active = draft->selected == choice;
			const auto bg = active ? st::windowBgActive->c
				: (button->isOver() || button->isDown()) ? st::windowBgRipple->c
				: st::windowBgOver->c;
			p.setPen(Qt::NoPen);
			p.setBrush(bg);
			p.drawRoundedRect(button->rect(), gap * 2, gap * 2);
			p.setPen(active ? st::windowFgActive->c : st::windowFg->c);
			p.setFont(st::normalFont);
			p.drawText(button->rect(), Qt::AlignCenter,
				st::normalFont->elided(label, std::max(0, button->width() - gap)));
		}, button->lifetime());
		draft->sync.push_back([=] { button->update(); });
		button->show();
	}
}

void AddControl(
		not_null<Ui::VerticalLayout*> parent,
		not_null<Ui::FixedHeightWidget*> preview,
		not_null<Draft*> draft,
		const QString &caption,
		int Profile::*field,
		int low,
		int high) {
	const auto list = (field == &Profile::listDensity);
	const auto text = [=](int value) {
		return (list && !value)
			? Text(u"Как на обоях"_q, u"Match wallpaper"_q)
			: QString::number(value) + (field == &Profile::angle ? u"°"_q : u"%"_q);
	};
	const auto gap = style::ConvertScale(6);
	parent->add(object_ptr<Ui::FlatLabel>(parent, caption, st::boxLabel),
		style::margins{ 0, gap, 0, 0 });
	auto row = MakeSliderWithLabel(parent, st::settingsScale, st::settingsScaleLabel,
		st::normalFont->spacew * 2, st::settingsScaleLabel.style.font->width(
			text(list ? 0 : high)), true);
	const auto slider = row.slider;
	const auto label = row.label;
	parent->add(std::move(row.widget), style::margins{ 0, gap, 0, gap });
	slider->setMaterialStyle(Extera::Bool(u"md3_sliders"_q));
	// The first notch of the list slider follows the wallpaper.
	const auto start = list ? low - 1 : low;
	slider->setPseudoDiscrete(high - start + 1,
		[=](int i) { return (list && !i) ? 0 : start + i; },
		low,
		[=](int value) {
			draft->profiles[draft->kind].*field = value;
			draft->list = list;
			label->setText(text(value));
			preview->update();
		});
	draft->sync.push_back([=] {
		const auto active = draft->editable
			&& (field != &Profile::spread || draft->kind == Seasonal::kRain);
		slider->setEnabled(active);
		slider->setDisabled(!active);
		const auto value = draft->profiles[draft->kind].*field;
		slider->setValue(std::max(value - start, 0) / double(high - start));
		label->setText(active ? text(value) : u"—"_q);
	});
}

void EffectBox(
		not_null<Ui::GenericBox*> box,
		Window::SessionController *controller,
		const QString &key,
		const QString &title,
		bool menu,
		QSize expanded = {},
		const Draft *initial = nullptr,
		Fn<void(const Draft &)> apply = nullptr) {
	box->setTitle(rpl::single(title));
	const auto available = controller->widget()->width() - st::boxPadding.left() * 4;
	box->setWidth(initial ? expanded.width() : std::clamp(
		available, st::boxWidth, style::ConvertScale(464)));
	const auto draft = box->lifetime().make_state<Draft>();
	draft->profiles = initial ? initial->profiles : Extera::Config::Instance().particles(menu);
	const auto original = draft->profiles;
	const auto saved = initial ? initial->selected : Extera::Int(key);
	draft->selected = (saved >= 0 && saved < int(Names(menu, true).size())) ? saved : 0;
	const auto body = box->addRow(object_ptr<Ui::VerticalLayout>(box));
	const auto preview = body->add(object_ptr<Ui::FixedHeightWidget>(
		body, initial ? expanded.height() : st::exteraEffectPreviewHeight));
	BindPreview(preview, draft, initial != nullptr);
	if (!initial) {
		const auto expand = Ui::CreateChild<Ui::AbstractButton>(preview);
		expand->setPointerCursor(true);
		expand->setAccessibleName(Text(u"Развернуть предпросмотр"_q, u"Expand preview"_q));
		preview->sizeValue() | rpl::on_next([=](QSize size) {
			expand->resize(size);
		}, expand->lifetime());
		expand->setClickedCallback([=] {
			const auto area = preview->window()->size();
			const auto width = std::min(st::exteraEffectPreviewWidth,
				std::max(st::boxWidth, area.width() - st::boxPadding.left() * 4));
			const auto height = std::max(st::exteraEffectPreviewHeight,
				std::min(area.height() - style::ConvertScale(550), width * 2 / 3));
			const auto weak = QPointer<Ui::GenericBox>(box.get());
			const auto accept = [=](const Draft &edited) {
				if (!weak) {
					return;
				}
				draft->profiles = edited.profiles;
				draft->selected = edited.selected;
				draft->refresh();
				draft->list = edited.list;
			};
			controller->show(Box([=](not_null<Ui::GenericBox*> full) {
				if (!weak) {
					return;
				}
				EffectBox(full, controller, key, title, menu, QSize(width, height), draft, accept);
			}), Ui::LayerOption::KeepOther);
		});
		expand->show();
	}
	AddOptions(body, draft, menu);
	const auto hint = body->add(object_ptr<Ui::FlatLabel>(body, st::boxLabel));
	// All rows keep their slots so the selector and confirmation stay under the pointer.
	AddControl(body, preview, draft, Text(u"Угол"_q, u"Angle"_q), &Profile::angle, -60, 60);
	AddControl(body, preview, draft, Text(u"Количество"_q, u"Amount"_q), &Profile::density, 25, 200);
	AddControl(body, preview, draft, Text(u"Скорость"_q, u"Speed"_q), &Profile::speed, 25, 200);
	if (!menu) {
		AddControl(body, preview, draft, Text(u"Частицы в списке чатов"_q, u"Chat list density"_q),
			&Profile::listDensity, 25, 200);
	}
	AddControl(body, preview, draft, Text(u"Разброс капель дождя"_q, u"Rain spread"_q),
		&Profile::spread, 0, 100);
	const auto reset = box->addLeftButton(tr::lng_signin_reset(), [=] {
		draft->profiles[draft->kind] = Seasonal::Default(draft->kind);
		draft->refresh();
	});
	draft->refresh = [=] {
		const auto holiday = menu && draft->selected == Seasonal::kHoliday;
		const auto effect = Seasonal::Effect(draft->selected, menu, true);
		const auto automatic = effect == Seasonal::kAuto;
		draft->kind = automatic ? Seasonal::Season(QDate::currentDate().month()) : effect;
		draft->list = false;
		draft->editable = (draft->kind != 0 && !holiday);
		hint->setText(holiday
			? Text(u"В праздники — снег"_q, u"Snow on holidays"_q)
			: automatic
			? Text(u"Сейчас · "_q, u"Now · "_q) + Names(false, true)[draft->kind]
			: !draft->kind
			? Text(u"Эффект выключен"_q, u"Effect disabled"_q)
			: Text(u"Настройки · "_q, u"Settings · "_q) + Names(false, true)[draft->kind]);
		for (const auto &sync : draft->sync) {
			sync();
		}
		if (reset) {
			reset->setDisabled(!draft->editable);
		}
		preview->update();
	};
	draft->refresh();
	if (initial) {
		draft->list = initial->list;
		box->addButton(tr::lng_box_done(), [=] {
			apply(*draft);
			box->closeBox();
		});
		box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
		return;
	}
	box->addButton(tr::lng_settings_save(), [=] {
		auto &config = Extera::Config::Instance();
		for (const auto kind : Seasonal::kKinds) {
			if (original[kind] != draft->profiles[kind]) {
				Seasonal::Visit(menu, kind, draft->profiles[kind], [&](const QString &k, int v) {
					config.setInt(k, v);
				});
			}
		}
		config.setInt(key, draft->selected);
		box->closeBox();
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

} // namespace

void AddSeasonalChoice(Builder::SectionBuilder &builder, bool menu) {
	const auto key = menu ? u"menu_effect"_q : u"wallpaper_effect"_q;
	const auto title = menu ? Text(u"Эффект в меню"_q, u"Menu effect"_q)
		: Text(u"Эффект на обоях"_q, u"Wallpaper effect"_q);
	const auto labels = Names(menu, false);
	const auto controller = builder.controller();
	builder.addButton({
		.id = u"extera/"_q + key,
		.altIds = menu
			? QStringList{ u"extera/menu_effect_density"_q, u"extera/menu_effect_speed"_q }
			: QStringList{ u"extera/wallpaper_snow"_q, u"extera/wallpaper_density"_q,
				u"extera/wallpaper_dialogs_density"_q, u"extera/wallpaper_speed"_q },
		.title = rpl::single(title),
		.st = &st::settingsButtonNoIcon,
		.label = Extera::Config::Instance().intChanges(key) | rpl::map([=](int i) {
			return labels.value(i, labels.front());
		}),
		.onClick = [=] {
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				EffectBox(box, controller, key, title, menu);
			}));
		},
		.keywords = labels + QStringList{ u"дождь"_q, u"rain"_q, u"частицы"_q, u"particles"_q,
			u"угол"_q, u"разброс"_q, u"скорость"_q, u"количество"_q },
	});
}

} // namespace Settings
