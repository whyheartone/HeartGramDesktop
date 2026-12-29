// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/data/entities.h"

#include <optional>

namespace AyuMessages {

// Snapshot the UI objects before queuing work or saving navigation state.
struct HistoryQuery {
	ID userId = 0;
	ID dialogId = 0;
	ID topicId = 0;
	std::optional<ID> messageId;

	bool operator==(const HistoryQuery &) const = default;
};

HistoryQuery historyQuery(not_null<PeerData*> peer, const HistoryItem *item, ID topicId);
std::vector<AyuMessageBase> getHistoryMessages(
	const HistoryQuery &query,
	ID minId,
	ID maxId,
	int totalLimit,
	const QString &searchQuery);

void addEditedMessage(not_null<HistoryItem *> item);
bool hasRevisions(not_null<HistoryItem*> item);

void addDeletedMessage(not_null<HistoryItem*> item);
std::vector<AyuMessageBase> getDeletedMessages(not_null<PeerData*> peer, ID topicId, ID minId, ID maxId, int totalLimit, const QString &searchQuery = QString());
bool hasDeletedMessages(not_null<PeerData*> peer, ID topicId);
void removeDeletedMessage(not_null<HistoryItem*> item);
[[nodiscard]] bool clearDeletedMessages(not_null<PeerData*> peer, ID topicId);

}
