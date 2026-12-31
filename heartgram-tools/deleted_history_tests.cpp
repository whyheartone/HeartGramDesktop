// Standalone Qt Core test. Link with the bundled sqlite3.c compiled as C.
// Add Telegram/SourceFiles to the include path. Uses only an in-memory DB.
#include "ayu/data/deleted_message_queries.h"

#include <cassert>
#include <cstdio>

int main() {
	using namespace sqlite_orm;
	namespace queries = AyuDatabase::Queries;

	auto db = make_storage(":memory:",
		queries::DialogPageIndex(),
		make_table<DeletedMessage>(
			"DeletedMessage",
			make_column("fakeId", &DeletedMessage::fakeId, primary_key().autoincrement()),
			make_column("userId", &DeletedMessage::userId),
			make_column("dialogId", &DeletedMessage::dialogId),
			make_column("topicId", &DeletedMessage::topicId),
			make_column("messageId", &DeletedMessage::messageId),
			make_column("text", &DeletedMessage::text)));
	db.open_forever();
	db.sync_schema();
	const auto add = [&](ID user, ID chat, ID topic, int id, std::string text) {
		auto row = DeletedMessage{};
		row.userId = user;
		row.dialogId = chat;
		row.topicId = topic;
		row.messageId = id;
		row.text = std::move(text);
		db.insert(row);
	};
	add(1, -8, 50, 20, "tag_a");
	add(1, -8, 40, 20, "tag%a");
	add(1, -8, 40, 20, "tag\\a");
	add(1, -8, 50, 21, "taga");
	add(1, -8, 0, 19, "other");
	add(2, -8, 30, 22, "wrong account");
	add(1, -9, 30, 23, "wrong chat");

	assert(queries::HasDeletedMessages(db, 1, -8, 0));
	assert(queries::HasDeletedMessages(db, 1, -8, 40));
	assert(!queries::HasDeletedMessages(db, 1, -8, 30));
	assert(!queries::HasDeletedMessages(db, 2, -8, 50));
	assert(!queries::HasDeletedMessages(db, 1, -7, 0));

	const auto check = [&](
			ID topic,
			ID after,
			ID before,
			int limit,
			const std::string &search,
			const std::vector<ID> &expected) {
		const auto page = queries::DeletedMessages(
			db, 1, -8, topic, after, before, limit, search);
		auto rows = std::vector<ID>();
		for (const auto &row : page) {
			rows.push_back(row.fakeId);
		}
		assert(rows == expected);
	};
	// Ties qualify by topic, then insertion order. Non-search pages load
	// the qualified rows by primary key before sorting them by message ID.
	check(0, 0, 0, 20, "", { 4, 1, 2, 3, 5 });
	check(0, 0, 0, 2, "", { 4, 2 });
	check(0, 0, 0, 0, "", {});
	check(40, 0, 0, 2, "", { 2, 3 });
	check(50, 19, 21, 20, "", { 1 });
	check(0, 19, 21, 20, "", { 1, 2, 3 });
	check(0, 20, 20, 20, "", {});
	check(0, 0, 20, 20, "", { 5 });
	check(0, 20, 0, 20, "", { 4 });
	check(0, 0, 0, 20, "tag", { 4, 2, 3, 1 });
	check(40, 0, 0, 1, "tag", { 2 });
	check(0, 0, 0, 20, "_", { 1 });
	check(0, 0, 0, 20, "%", { 2 });
	check(0, 0, 0, 20, "\\", { 3 });
	check(0, 0, 0, 20, "wrong", {});
	std::puts("Deleted message pages and topic checks passed.");
}
