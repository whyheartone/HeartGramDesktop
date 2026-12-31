// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/data/entities.h"
#include "ayu/libs/sqlite/sqlite_orm.h"

#include <limits>

namespace AyuDatabase::Queries {

[[nodiscard]] inline auto DialogPageIndex() {
	using namespace sqlite_orm;

	// Whole-dialog pages need the message key before the optional topic.
	// In ties the original covering index visited topics and row IDs ascending.
	return make_index("idx_deleted_message_dialog_page",
		column<DeletedMessage>(&DeletedMessage::userId),
		column<DeletedMessage>(&DeletedMessage::dialogId),
		indexed_column(column<DeletedMessage>(&DeletedMessage::messageId)).desc(),
		column<DeletedMessage>(&DeletedMessage::topicId));
}

template <typename Storage>
[[nodiscard]] bool HasDeletedMessages(
		Storage &storage,
		ID userId,
		ID dialogId,
		ID topicId) {
	using namespace sqlite_orm;

	const auto row = column<DeletedMessage>(&DeletedMessage::fakeId);
	const auto topic = column<DeletedMessage>(&DeletedMessage::topicId);
	const auto chat = (column<DeletedMessage>(&DeletedMessage::userId) == userId)
		and (column<DeletedMessage>(&DeletedMessage::dialogId) == dialogId);
	return topicId
		? !storage.select(row, where(chat and (topic == topicId)), limit(1)).empty()
		: !storage.select(row, where(chat), limit(1)).empty();
}

template <typename Storage>
[[nodiscard]] std::vector<DeletedMessage> DeletedMessages(
		Storage &storage,
		ID userId,
		ID dialogId,
		ID topicId,
		ID minId,
		ID maxId,
		int totalLimit,
		const std::string &searchQuery) {
	using namespace sqlite_orm;

	const auto user = column<DeletedMessage>(&DeletedMessage::userId);
	const auto dialog = column<DeletedMessage>(&DeletedMessage::dialogId);
	const auto topic = column<DeletedMessage>(&DeletedMessage::topicId);
	const auto id = column<DeletedMessage>(&DeletedMessage::messageId);
	const auto row = column<DeletedMessage>(&DeletedMessage::fakeId);
	// Message IDs are 32-bit. Wide bounds let SQLite seek into the index
	// even for the first page, without nullable OR predicates.
	const auto after = minId ? minId : std::numeric_limits<ID>::lowest();
	const auto before = maxId ? maxId : std::numeric_limits<ID>::max();
	const auto range = (user == userId) and (dialog == dialogId)
		and (id > after) and (id < before);
	const auto order = multi_order_by(
		order_by(id).desc(), order_by(topic).asc(), order_by(row).asc());
	if (searchQuery.empty()) {
		const auto ids = topicId
			? storage.select(
				row,
				where(range and (topic == topicId)),
				order,
				limit(totalLimit))
			: storage.select(row, where(range), order, limit(totalLimit));
		if (ids.empty()) {
			return {};
		}
		// The second pass reads rows by their primary key, not by topic.
		return storage.template get_all<DeletedMessage>(
			where(in(row, ids)),
			multi_order_by(order_by(id).desc(), order_by(row).asc()));
	}

	std::string escaped;
	escaped.reserve(searchQuery.size());
	for (const auto c : searchQuery) {
		if (c == '%' || c == '_' || c == '\\') {
			escaped += '\\';
		}
		escaped += c;
	}
	const auto pattern = "%" + escaped + "%";
	const auto matches = range and like(
		column<DeletedMessage>(&DeletedMessage::text), pattern, "\\");
	return topicId
		? storage.template get_all<DeletedMessage>(
			where(matches and (topic == topicId)),
			order,
			limit(totalLimit))
		: storage.template get_all<DeletedMessage>(
			where(matches),
			order,
			limit(totalLimit));
}

} // namespace AyuDatabase::Queries
