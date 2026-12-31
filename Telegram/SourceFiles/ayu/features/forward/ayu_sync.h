// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "apiwrap.h"
#include "base/flat_map.h"
#include "base/random.h"
#include "data/data_document.h"
#include "data/data_media_types.h"
#include "data/data_photo.h"
#include "history/history_item.h"
#include "storage/file_download.h"
#include "storage/file_upload.h"
#include "storage/localimageloader.h"
#include "storage/storage_account.h"
#include "ui/chat/attach/attach_prepare.h"

namespace Iv {
struct RichPage;
} // namespace Iv

namespace AyuSync {

// Only value data is inspected on the worker, even after an account logout.
struct DocumentFile {
	QString path;
	QString displayName;
	int64 size = 0;
	SendMediaType type = SendMediaType::File;
	bool sticker = false;
	bool playable = false;
};

using DocumentFiles = base::flat_map<not_null<DocumentData*>, DocumentFile>;

// A message and its Media can disappear while a previous attachment is
// loading. Keep value data and session-owned files, never either view object.
struct ForwardItem {
	FullMsgId id;
	MessageGroupId groupId;
	TextWithTags text;
	DocumentData *document = nullptr;
	PhotoData *photo = nullptr;
	bool rich = false;
	bool invert = false;

	[[nodiscard]] bool hasMedia() const {
		return document || photo;
	}
};

struct UploadedFile
{
	PhotoData *photo = nullptr;
	DocumentData *document = nullptr;
};

[[nodiscard]] DocumentFiles loadDocuments(
	not_null<Main::Session*> session,
	const std::vector<ForwardItem> &items,
	const Fn<bool()> &cancelled);
void sendMessageSync(
		not_null<Main::Session*> session,
		Api::MessageToSend &&message,
		const Fn<bool()> &cancelled);

void sendDocumentSync(
		not_null<Main::Session*> session,
		Ui::PreparedGroup &group,
		SendMediaType type,
		TextWithTags &&caption,
		const Api::SendAction &action,
		const Fn<bool()> &cancelled);

void sendStickerSync(
		not_null<Main::Session*> session,
		Api::MessageToSend &&message,
		not_null<DocumentData*> document,
		const Fn<bool()> &cancelled);
[[nodiscard]] QByteArray loadPhotoSync(
	not_null<Main::Session*> session,
	not_null<PhotoData*> photo,
	Data::FileOrigin origin,
	const Fn<bool()> &cancelled);
[[nodiscard]] DocumentFile loadDocumentSync(
	not_null<Main::Session*> session,
	not_null<DocumentData*> document,
	Data::FileOrigin origin,
	const Fn<bool()> &cancelled);
void forwardMessagesSync(
		not_null<Main::Session*> session,
		const MessageIdsList &ids,
		const ApiWrap::SendAction &action,
		Data::ForwardOptions options,
		const Fn<bool()> &cancelled);
void sendVoiceSync(
		not_null<Main::Session*> session,
		const QByteArray &data,
		not_null<DocumentData*> document,
		Api::MessageToSend &&message,
		const Fn<bool()> &cancelled);

[[nodiscard]] UploadedFile uploadFileSync(
	not_null<Main::Session*> session,
	const Api::SendAction &action,
	Ui::PreparedFile &&file,
	SendMediaType type,
	bool forceFile,
	const Fn<bool()> &cancelled);

[[nodiscard]] std::shared_ptr<const Iv::RichPage> loadFullRichPageSync(
	not_null<Main::Session*> session,
	FullMsgId itemId,
	const Fn<bool()> &cancelled);

[[nodiscard]] bool sendRichMessageSync(
	not_null<Main::Session*> session,
	const MTPInputRichMessage &richMessage,
	const Api::SendAction &action,
	const Fn<bool()> &cancelled);

} // namespace AyuSync
