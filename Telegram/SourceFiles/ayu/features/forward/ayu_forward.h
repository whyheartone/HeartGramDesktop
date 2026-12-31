// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "history/history.h"
#include "main/main_session.h"

#include "api/api_common.h"

namespace AyuForward {
bool isForwarding(const PeerId &id, const Main::Session &session);
void cancelForward(const PeerId &id, const Main::Session &session);
std::pair<QString, QString> stateName(const PeerId &id, const Main::Session &session);

bool isAyuForwardNeeded(const std::vector<not_null<HistoryItem*>> &items);
bool isAyuForwardNeeded(not_null<HistoryItem*> item);
bool isFullAyuForwardNeeded(not_null<HistoryItem*> item);
void repeatRichMessage(
	not_null<Main::Session*> session,
	FullMsgId itemId,
	const Api::SendAction &action);
void forwardMessages(
	not_null<Main::Session*> session,
	const std::vector<Api::SendAction> &actions,
	bool allCustom,
	const Data::ResolvedForwardDraft &draft);

}
