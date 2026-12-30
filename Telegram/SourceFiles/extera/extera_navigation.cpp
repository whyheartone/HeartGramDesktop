#include "ayu/ayu_settings.h"
#include "extera/extera_navigation.h"

#include "extera/extera_config.h"
#include "lang/lang_keys.h"
#include "settings/settings_common.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/shadow.h"
#include "ui/wrap/vertical_layout.h"
#include "ui/wrap/vertical_layout_reorder.h"
#include "styles/style_ayu_icons.h"
#include "styles/style_info.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_wallet.h"
#include "styles/style_window.h"
#include "styles/style_window_main_menu.h"

namespace Extera::Navigation {
namespace {

constexpr auto kProperty = "extera_menu_id";
const auto kDivider = u"divider"_q;
const auto kSettings = u"settings"_q;

struct Item {
	QString id;
	tr::phrase<> title;
	const style::icon *icon = nullptr;
};

[[nodiscard]] const std::vector<Item> &Items() {
	static const auto result = std::vector<Item>{
		{ u"profile"_q, tr::lng_menu_my_profile, &st::menuIconProfile },
		{ u"new_group"_q, tr::lng_create_group_title, &st::menuIconGroups },
		{ u"new_channel"_q, tr::lng_create_channel_title, &st::menuIconChannel },
		{ u"contacts"_q, tr::lng_menu_contacts, &st::menuIconUserShow },
		{ u"calls"_q, tr::lng_menu_calls, &st::menuIconPhone },
		{ u"saved"_q, tr::lng_saved_messages, &st::menuIconSavedMessages },
		{ u"feed"_q, tr::lng_extera_feed, &st::menuIconChannel },
		{ u"plugins"_q, tr::lng_extera_plugins, &st::exteraIconPlugins },
		{ u"lread"_q, tr::ayu_LReadMessages, &st::ayuLReadMenuIcon },
		{ u"wallet"_q, tr::lng_wallet_menu, &st::walletMenuIcon },
		{ u"news"_q, tr::lng_menu_news, &st::menuIconNews },
		{ u"sread"_q, tr::ayu_SReadMessages, &st::ayuSReadMenuIcon },
		{ u"settings"_q, tr::lng_menu_settings, &st::menuIconSettings },
		{ u"night"_q, tr::lng_menu_night_mode, &st::menuIconNightMode },
		{ u"ghost"_q, tr::ayu_GhostModeToggle, &st::ayuGhostIcon },
		{ u"streamer"_q, tr::ayu_StreamerModeToggle, &st::ayuStreamerModeMenuIcon },
	};
	return result;
}

[[nodiscard]] const Item *FindItem(const QString &id) {
	for (const auto &item : Items()) {
		if (item.id == id) {
			return &item;
		}
	}
	return nullptr;
}

[[nodiscard]] QStringList Hidden() {
	auto hidden = String(u"menu_hidden"_q).split(',', Qt::SkipEmptyParts);
	if (!Bool(u"drawer_migrated"_q)) {
		const auto &old = AyuSettings::getInstance();
		if (!old.showMyProfileInDrawer()) hidden.push_back(u"profile"_q);
		if (!old.showNewGroupInDrawer()) hidden.push_back(u"new_group"_q);
		if (!old.showNewChannelInDrawer()) hidden.push_back(u"new_channel"_q);
		if (!old.showContactsInDrawer()) hidden.push_back(u"contacts"_q);
		if (!old.showCallsInDrawer()) hidden.push_back(u"calls"_q);
		if (!old.showSavedMessagesInDrawer()) hidden.push_back(u"saved"_q);
		if (!old.showLReadToggleInDrawer()) hidden.push_back(u"lread"_q);
		if (!old.showSReadToggleInDrawer()) hidden.push_back(u"sread"_q);
		if (!old.showNightModeToggleInDrawer()) hidden.push_back(u"night"_q);
		if (!old.showGhostToggleInDrawer()) hidden.push_back(u"ghost"_q);
		if (!old.showStreamerToggleInDrawer()) hidden.push_back(u"streamer"_q);
		hidden.removeDuplicates();
		Config::Instance().setString(u"menu_hidden"_q, hidden.join(','));
		Config::Instance().setBool(u"drawer_migrated"_q, true);
	}
	hidden.removeDuplicates();
	hidden.removeIf([](const QString &id) {
		return id == kSettings || !FindItem(id);
	});
	return hidden;
}

[[nodiscard]] QStringList Order() {
	auto result = QStringList();
	const auto hidden = Hidden();
	for (const auto &id : String(u"menu_order"_q).split(',', Qt::SkipEmptyParts)) {
		if (id == kDivider
			|| (FindItem(id) && !hidden.contains(id) && !result.contains(id))) {
			result.push_back(id);
		}
	}
	auto previous = QString();
	for (const auto &item : Items()) {
		if (!result.contains(item.id) && !hidden.contains(item.id)) {
			const auto after = previous.isEmpty()
				? -1
				: result.indexOf(previous);
			if (after >= 0) {
				result.insert(after + 1, item.id);
			} else {
				result.push_back(item.id);
			}
		}
		if (result.contains(item.id)) {
			previous = item.id;
		}
	}
	return result;
}

void Save(const QStringList &order, const QStringList &hidden) {
	Config::Instance().setString(u"menu_order"_q, order.join(','));
	Config::Instance().setString(u"menu_hidden"_q, hidden.join(','));
}

[[nodiscard]] object_ptr<Ui::RpWidget> MakeDivider(QWidget *parent) {
	return object_ptr<Ui::PlainShadow>(parent);
}

void AddDragHandle(not_null<Ui::RpWidget*> button) {
	const auto handle = Ui::CreateChild<Ui::RpWidget>(button.get());
	const auto &icon = st::usernamesReorderIcon;
	handle->resize(icon.width(), icon.height());
	handle->setAttribute(Qt::WA_TransparentForMouseEvents);
	handle->paintRequest() | rpl::on_next([=] {
		auto p = QPainter(handle);
		icon.paint(p, 0, 0, handle->width());
	}, handle->lifetime());
	button->sizeValue() | rpl::on_next([=](QSize size) {
		handle->moveToRight(
			st::settingsButtonNoIcon.padding.right(),
			(size.height() - handle->height()) / 2,
			size.width());
	}, handle->lifetime());
	// Rebuilt rows may already be visible when the handle is created.
	handle->show();
}

} // namespace

void ApplyMenuLayout(not_null<Ui::VerticalLayout*> menu) {
	auto tagged = base::flat_map<QString, Ui::RpWidget*>();
	auto first = -1;
	for (auto i = 0; i != menu->count(); ++i) {
		const auto widget = menu->widgetAt(i);
		const auto id = widget->property(kProperty).toString();
		if (!id.isEmpty()) {
			tagged.emplace(id, widget.get());
			if (first < 0) {
				first = i;
			}
		}
	}
	if (first < 0) {
		return;
	}
	for (const auto &id : Hidden()) {
		const auto i = tagged.find(id);
		if (i != end(tagged)) {
			// Hidden rows must leave the layout: a merely hidden widget keeps
			// its height and leaves an empty slot in the menu.
			i->second->hide();
			i->second->deleteLater();
			tagged.erase(i);
		}
	}
	const auto indexOf = [&](not_null<Ui::RpWidget*> widget) {
		for (auto i = 0; i != menu->count(); ++i) {
			if (menu->widgetAt(i) == widget) {
				return i;
			}
		}
		return -1;
	};
	auto position = first;
	for (const auto &id : Order()) {
		if (id == kDivider) {
			menu->insert(
				position++,
				MakeDivider(menu),
				{ 0, st::mainMenuSkip, 0, st::mainMenuSkip });
			continue;
		}
		const auto i = tagged.find(id);
		if (i == end(tagged)) {
			continue;
		}
		const auto index = indexOf(i->second);
		if (index >= 0) {
			if (index != position) {
				menu->reorderRows(index, position);
			}
			++position;
		}
		tagged.erase(i);
	}
}

void FillSettings(not_null<Ui::VerticalLayout*> container) {
	// The container owns this callback. A shared_ptr captured by the
	// callback itself would keep it alive after closing the page.
	const auto rebuild = container->lifetime().make_state<Fn<void()>>();
	*rebuild = [=] {
		container->clear();
		auto order = Order();
		auto hidden = Hidden();

		Ui::AddSubsectionTitle(container, tr::lng_extera_nav_items());
		const auto list = container->add(
			object_ptr<Ui::VerticalLayout>(container));
		const auto dragging = list->lifetime().make_state<bool>(false);
		for (const auto &id : order) {
			const auto item = FindItem(id);
			const auto button = list->add(item
				? Settings::CreateButtonWithIcon(
					list,
					item->title(),
					st::settingsButton,
					{ item->icon })
				: Settings::CreateButtonWithIcon(
					list,
					tr::lng_extera_nav_divider(),
					st::settingsButton,
					{ &st::menuIconRemove }));
			button->setProperty(kProperty, id);
			AddDragHandle(button);
			button->setClickedCallback([=] {
				if (*dragging) {
					return;
				}
				auto order = Order();
				auto hidden = Hidden();
				const auto index = [&] {
					for (auto i = 0; i != list->count(); ++i) {
						if (list->widgetAt(i) == button) {
							return i;
						}
					}
					return -1;
				}();
				if (index >= 0 && index < order.size()) {
					if (id == kSettings) {
						return;
					}
					order.removeAt(index);
					if (id != kDivider) {
						hidden.push_back(id);
					}
					Save(order, hidden);
					crl::on_main(container, [=] { (*rebuild)(); });
				}
			});
		}
		const auto reorder = list->lifetime().make_state<
			Ui::VerticalLayoutReorder>(list);
		reorder->updates(
		) | rpl::on_next([=](Ui::VerticalLayoutReorder::Single data) {
			using State = Ui::VerticalLayoutReorder::State;
			if (data.state == State::Started) {
				*dragging = true;
				return;
			}
			crl::on_main(list, [=] {
				*dragging = false;
			});
			if (data.state != State::Applied) {
				return;
			}
			auto order = QStringList();
			for (auto i = 0; i != list->count(); ++i) {
				order.push_back(
					list->widgetAt(i)->property(kProperty).toString());
			}
			Save(order, Hidden());
		}, list->lifetime());
		reorder->start();

		container->add(Settings::CreateButtonWithIcon(
			container,
			tr::lng_extera_nav_add_divider(),
			st::settingsButtonActive,
			{
				&st::settingsIconAdd,
				Settings::IconType::Round,
				&st::windowBgActive,
			}
		))->setClickedCallback([=] {
			auto order = Order();
			order.push_back(kDivider);
			Save(order, Hidden());
			crl::on_main(container, [=] { (*rebuild)(); });
		});
		Ui::AddDividerText(container, tr::lng_extera_nav_items_about());

		if (!hidden.isEmpty()) {
			Ui::AddSubsectionTitle(container, tr::lng_extera_nav_hidden());
			for (const auto &id : hidden) {
				const auto item = FindItem(id);
				if (!item) {
					continue;
				}
				container->add(Settings::CreateButtonWithIcon(
					container,
					item->title(),
					st::settingsButton,
					{ item->icon }
				))->setClickedCallback([=] {
					auto order = Order();
					auto hidden = Hidden();
					hidden.removeAll(id);
					order.push_back(id);
					Save(order, hidden);
					crl::on_main(container, [=] { (*rebuild)(); });
				});
			}
			Ui::AddDividerText(container, tr::lng_extera_nav_hidden_about());
		}
		container->resizeToWidth(container->width());
	};
	(*rebuild)();
}

} // namespace Extera::Navigation
