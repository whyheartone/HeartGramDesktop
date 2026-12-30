#include "extera/extera_menu.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "base/unixtime.h"
#include "data/data_chat_participant_status.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "extera/extera_config.h"
#include "ui/widgets/menu/menu_common.h"
#include "ui/widgets/menu/menu_action.h"
#include "ui/widgets/menu/menu_item_base.h"
#include "ui/painter.h"
#include "ui/text/text_utilities.h"
#include "ui/abstract_button.h"
#include "styles/style_chat.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include "extera/extera_utils.h"
#include "extera/extera_plugins_ui.h"
#include "ayu/ayu_settings.h"
#include "ayu/ui/context_menu/context_menu.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "ui/boxes/confirm_box.h"
#include "ui/text/format_values.h"
#include "ui/widgets/popup_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_menu_icons.h"

namespace Extera {
namespace {

constexpr auto kMaxQuickActions = 5;


class DetailAction final : public Ui::Menu::ItemBase {
public:
	DetailAction(
		not_null<Ui::Menu::Menu*> parent,
		const style::Menu &st,
		const style::icon *icon,
		const QString &title,
		const QString &value);

	bool isEnabled() const override;

protected:
	int contentHeight() const override;
	void paintEvent(QPaintEvent *e) override;

private:
	const style::Menu &_st;
	const style::icon *_icon = nullptr;
	const QString _title;
	const QString _value;
	int _height = 0;

};

DetailAction::DetailAction(
	not_null<Ui::Menu::Menu*> parent,
	const style::Menu &st,
	const style::icon *icon,
	const QString &title,
	const QString &value)
: ItemBase(parent, st)
, _st(st)
, _icon(icon)
, _title(title)
, _value(value) {
	_height = _st.itemPadding.top()
		+ _st.itemStyle.font->height
		+ st::normalFont->height
		+ _st.itemPadding.bottom();
	setMinWidth(_st.itemPadding.left()
		+ std::max(
			_st.itemStyle.font->width(_title),
			st::normalFont->width(_value))
		+ _st.itemPadding.right());
	fitToMenuWidth();
	enableMouseSelecting();
	setActionTriggered([=] {
		QGuiApplication::clipboard()->setText(_value);
	});
}

bool DetailAction::isEnabled() const {
	return true;
}

int DetailAction::contentHeight() const {
	return _height;
}

void DetailAction::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto selected = isSelected();
	p.fillRect(rect(), selected ? _st.itemBgOver : _st.itemBg);
	RippleButton::paintRipple(p, 0, 0);
	if (_icon) {
		_icon->paint(
			p,
			_st.itemIconPosition.x(),
			(_height - _icon->height()) / 2,
			width());
	}
	const auto left = _st.itemPadding.left();
	const auto available = width() - left - _st.itemPadding.right();
	auto top = _st.itemPadding.top();
	p.setFont(_st.itemStyle.font);
	p.setPen(selected ? _st.itemFgOver : _st.itemFg);
	Ui::DrawTextLeft(p,
		left,
		top,
		width(),
		_st.itemStyle.font->elided(_title, available));
	top += _st.itemStyle.font->height;
	p.setFont(st::normalFont);
	p.setPen(selected ? _st.itemFgShortcutOver : _st.itemFgShortcut);
	Ui::DrawTextLeft(p,
		left,
		top,
		width(),
		st::normalFont->elided(_value, available));
}

struct QuickEntry {
	QString id;
	std::vector<tr::phrase<>> labels;
	const style::icon *icon = nullptr;
};

[[nodiscard]] const std::vector<QuickEntry> &QuickEntries() {
	static const auto result = std::vector<QuickEntry>{
		{
			u"reply"_q,
			{ tr::lng_context_reply_msg, tr::lng_context_quote_and_reply, tr::lng_context_reply_to_task },
			&st::menuIconReply,
		},
		{ u"delete"_q, { tr::lng_context_delete_msg }, &st::menuIconDelete },
		{
			u"copy"_q,
			{ tr::lng_context_copy_text, tr::lng_context_copy_selected },
			&st::menuIconCopy,
		},
		{ u"edit"_q, { tr::lng_context_edit_msg }, &st::menuIconEdit },
		{
			u"forward"_q,
			{ tr::lng_context_forward_msg },
			&st::menuIconForward,
		},
		{
			u"pin"_q,
			{ tr::lng_context_pin_msg, tr::lng_context_unpin_msg },
			&st::menuIconPin,
		},
		{ u"select"_q, { tr::lng_context_select_msg }, &st::menuIconSelect },
	};
	return result;
}

class QuickRow final : public Ui::Menu::ItemBase {
public:
	QuickRow(
		not_null<Ui::Menu::Menu*> parent,
		const style::Menu &st,
		Fn<void()> hide);

	void addButton(
		base::unique_qptr<Ui::Menu::ItemBase> owned,
		const style::icon *icon,
		const QString &label);

	bool isEnabled() const override;

protected:
	int contentHeight() const override;

private:
	void layout();

	const style::Menu &_st;
	const Fn<void()> _hide;
	std::vector<base::unique_qptr<Ui::Menu::ItemBase>> _actions;
	std::vector<not_null<Ui::AbstractButton*>> _buttons;

};

QuickRow::QuickRow(
	not_null<Ui::Menu::Menu*> parent,
	const style::Menu &st,
	Fn<void()> hide)
: ItemBase(parent, st)
, _st(st)
, _hide(std::move(hide)) {
	fitToMenuWidth();
	widthValue() | rpl::on_next([=] {
		layout();
	}, lifetime());
}

void QuickRow::addButton(
		base::unique_qptr<Ui::Menu::ItemBase> owned,
		const style::icon *icon,
		const QString &label) {
	const auto action = owned.get();
	action->setParent(this);
	_actions.push_back(std::move(owned));
	const auto button = Ui::CreateChild<Ui::AbstractButton>(this);
	button->setAccessibleName(label);
	button->setPointerCursor(true);
	button->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(button);
		if (button->isOver() || button->isDown()) {
			auto hq = PainterHighQualityEnabler(p);
			p.setPen(Qt::NoPen);
			p.setBrush(_st.itemBgOver);
			const auto radius = st::roundRadiusLarge;
			p.drawRoundedRect(button->rect(), radius, radius);
		}
		icon->paintInCenter(p, button->rect());
	}, button->lifetime());
	button->setClickedCallback([=] {
		const auto weak = base::make_weak(this);
		action->trigger();
		if (weak) {
			_hide();
		}
	});
	_buttons.push_back(button);
	setMinWidth(int(_buttons.size()) * st::exteraQuickButtonWidth
		+ 2 * st::exteraQuickPadding);
	layout();
}

void QuickRow::layout() {
	if (_buttons.empty()) {
		return;
	}
	const auto padding = st::exteraQuickPadding;
	const auto available = width() - 2 * padding;
	const auto count = int(_buttons.size());
	const auto each = available / count;
	for (auto i = 0; i != count; ++i) {
		_buttons[i]->setGeometry(
			padding + i * each,
			padding,
			each,
			contentHeight() - 2 * padding);
	}
}

bool QuickRow::isEnabled() const {
	return false;
}

int QuickRow::contentHeight() const {
	return st::exteraQuickHeight;
}

} // namespace

void AddMessageMenuActions(
		not_null<Ui::PopupMenu*> menu,
		not_null<HistoryItem*> item,
		not_null<Window::SessionController*> controller) {
	if (!item->isRegular()) {
		return;
	}
	const auto itemId = item->fullId();
	const auto session = &item->history()->session();
	if (Bool(u"menu_repeat"_q)
		&& item->allowsForward()
		&& Data::CanSendAnything(item->history())) {
		menu->addAction(tr::lng_extera_menu_repeat(tr::now), [=] {
			if (const auto item = session->data().message(itemId)) {
				session->api().forwardMessages(
					Data::ResolvedForwardDraft{
						.items = { item },
						.options = Data::ForwardOptions::NoSenderNames,
					},
					Api::SendAction(item->history()));
			}
		}, &st::menuIconRestore);
	}
}

QStringList QuickActionIds() {
	auto result = QStringList();
	for (const auto &entry : QuickEntries()) {
		result.push_back(entry.id);
	}
	return result;
}

QString QuickActionTitle(const QString &id) {
	for (const auto &entry : QuickEntries()) {
		if (entry.id == id) {
			return entry.labels.front()(tr::now);
		}
	}
	return id;
}

const style::icon *QuickActionIcon(const QString &id) {
	for (const auto &entry : QuickEntries()) {
		if (entry.id == id) {
			return entry.icon;
		}
	}
	return nullptr;
}

namespace {

void RemoveExtraSeparators(not_null<Ui::PopupMenu*> menu) {
	auto previousSeparator = true;
	for (auto i = 0; i < int(menu->items().size());) {
		const auto separator = menu->items()[i]->isSeparator();
		if (separator && previousSeparator) {
			menu->removeAction(i);
			continue;
		}
		previousSeparator = separator;
		++i;
	}
	if (!menu->empty() && menu->items().back()->isSeparator()) {
		menu->removeAction(int(menu->items().size()) - 1);
	}
}

[[nodiscard]] bool MatchesEntry(const QuickEntry &entry, const QString &text) {
	return ranges::any_of(entry.labels, [&](const tr::phrase<> &label) {
		const auto title = label(tr::now);
		return text == title
			|| (title.contains('&') && text == Ui::Text::FixAmpersandInAction(title));
	});
}

} // namespace

void ApplyMessageMenuSettings(
		not_null<Ui::PopupMenu*> menu,
		bool allowQuickRow) {
	const auto hidden = String(u"menu_hidden_actions"_q).split(',', Qt::SkipEmptyParts);
	if (!hidden.isEmpty()) {
		for (auto i = int(menu->items().size()); i > 0; --i) {
			const auto &action = menu->items()[i - 1];
			if (action->isSeparator() || action->hasSubmenu()) {
				continue;
			}
			const auto text = action->text();
			if (ranges::any_of(QuickEntries(), [&](const QuickEntry &entry) {
				return hidden.contains(entry.id) && MatchesEntry(entry, text);
			})) {
				menu->removeAction(i - 1);
			}
		}
		RemoveExtraSeparators(menu);
	}
	// The shortcut strip is pointer-only. Keep visible keyboard actions as rows.
	if (!allowQuickRow || !Bool(u"menu_quick_row"_q)) {
		return;
	}
	const auto ids = String(u"menu_quick_items"_q).split(
		',',
		Qt::SkipEmptyParts);
	struct Found {
		Ui::Menu::ItemBase *action = nullptr;
		const style::icon *icon = nullptr;
		QString label;
	};
	auto found = std::vector<Found>();
	for (const auto &id : ids) {
		if (found.size() >= kMaxQuickActions) {
			break;
		}
		const auto entry = ranges::find(QuickEntries(), id, &QuickEntry::id);
		if (entry == end(QuickEntries())) {
			continue;
		}
		for (const auto &action : menu->items()) {
			if (action->isSeparator() || action->hasSubmenu() || !action->isEnabled()) {
				continue;
			}
			const auto text = action->text();
			if (MatchesEntry(*entry, text)) {
				found.push_back({ action.get(), entry->icon, text });
				break;
			}
		}
	}
	if (found.empty()) {
		return;
	}
	const auto weak = base::make_weak(menu.get());
	auto row = base::make_unique_q<QuickRow>(
		menu->menu(),
		menu->st().menu,
		[=] {
			if (const auto strong = weak.get()) {
				strong->hideMenu();
			}
		});
	for (const auto &entry : found) {
		const auto &items = menu->items();
		const auto i = ranges::find_if(items, [&](const auto &item) {
			return item.get() == entry.action;
		});
		if (i != end(items)) {
			row->addButton(
				menu->menu()->takeAction(int(i - begin(items))),
				entry.icon,
				entry.label);
		}
	}
	RemoveExtraSeparators(menu);
	if (!menu->empty() && !menu->items().back()->isSeparator()) {
		menu->addSeparator(&st::expandedMenuSeparator);
	}
	menu->addAction(std::move(row));
}

} // namespace Extera
