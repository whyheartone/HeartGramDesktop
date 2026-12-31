// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/forward/ayu_forward_rich.h"

#include "ayu/features/forward/ayu_sync.h"
#include "base/flat_map.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_peer.h"
#include "data/data_photo.h"
#include "data/data_session.h"
#include "history/history.h"
#include "iv/iv_rich_message_serializer.h"
#include "iv/iv_rich_page.h"
#include "storage/localimageloader.h"

namespace AyuForward {
namespace {

using Block = Iv::RichPage::Block;
using BlockKind = Iv::RichPage::BlockKind;

struct RichMedia
{
	base::flat_map<PhotoId, not_null<PhotoData*>> photos;
	base::flat_map<DocumentId, not_null<DocumentData*>> documents;
};

[[nodiscard]] PhotoData *resolvePhoto(not_null<Main::Session*> session, PhotoId id, PhotoData *photo) {
	return photo ? photo : (id ? session->data().photo(id).get() : nullptr);
}

[[nodiscard]] DocumentData *resolveDocument(not_null<Main::Session*> session,
											DocumentId id,
											DocumentData *document) {
	return document ? document : (id ? session->data().document(id).get() : nullptr);
}

[[nodiscard]] bool isSerializableKind(BlockKind kind) {
	switch (kind) {
	case BlockKind::Unsupported:
	case BlockKind::AuthorDate:
	case BlockKind::Embed:
	case BlockKind::EmbedPost:
	case BlockKind::Channel:
	case BlockKind::RelatedArticles:
		return false;
	default:
		return true;
	}
}

void collectMedia(not_null<Main::Session*> session, const std::vector<Block> &blocks, RichMedia &media) {
	const auto addPhoto = [&](PhotoId id, PhotoData *photo)
	{
		if (const auto resolved = resolvePhoto(session, id, photo)) {
			media.photos.emplace(resolved->id, resolved);
		}
	};
	const auto addDocument = [&](DocumentId id, DocumentData *document)
	{
		if (const auto resolved = resolveDocument(session, id, document)) {
			media.documents.emplace(resolved->id, resolved);
		}
	};

	for (const auto &block : blocks) {
		if (!isSerializableKind(block.kind)) {
			continue;
		}

		switch (block.kind) {
		case BlockKind::Photo:
			addPhoto(block.photoId, block.photo);
			break;
		case BlockKind::Video:
		case BlockKind::Audio:
		case BlockKind::File:
			addDocument(block.documentId, block.document);
			break;
		case BlockKind::GroupedMedia:
			for (const auto &item : block.mediaItems) {
				if (item.kind == BlockKind::Photo) {
					addPhoto(item.photoId, item.photo);
				} else if (item.kind == BlockKind::Video) {
					addDocument(item.documentId, item.document);
				}
			}
			break;
		default:
			break;
		}

		collectMedia(session, block.blocks, media);
		for (const auto &item : block.listItems) {
			collectMedia(session, item.blocks, media);
		}
	}
}

[[nodiscard]] RichMedia reuploadMedia(
		not_null<Main::Session*> session,
		const Api::SendAction &action,
		Data::FileOrigin origin,
		const RichMedia &source,
		const Fn<bool()> &cancelled) {
	auto result = RichMedia();
	for (const auto &[id, photo] : source.photos) {
		if (cancelled()) {
			return result;
		}
		auto file = Ui::PreparedFile(QString());
		file.content = AyuSync::loadPhotoSync(session, photo, origin, cancelled);
		const auto uploaded = AyuSync::uploadFileSync(
			session, action, std::move(file), SendMediaType::Photo, false, cancelled);
		if (uploaded.photo) {
			result.photos.emplace(id, uploaded.photo);
		} else if (!cancelled()) {
			LOG(("AyuForward: failed to transfer photo %1 for rich message").arg(id));
		}
	}
	for (const auto &[id, document] : source.documents) {
		if (cancelled()) {
			return result;
		}
		const auto loaded = AyuSync::loadDocumentSync(session, document, origin, cancelled);
		auto file = Ui::PreparedFile(loaded.path);
		file.displayName = loaded.displayName;
		file.size = loaded.size;
		const auto uploaded = AyuSync::uploadFileSync(
			session, action, std::move(file), SendMediaType::File, !loaded.playable, cancelled);
		if (uploaded.document) {
			result.documents.emplace(id, uploaded.document);
		} else if (!cancelled()) {
			LOG(("AyuForward: failed to transfer document %1 for rich message").arg(id));
		}
	}
	return result;
}

void sanitizeRichText(Iv::RichPage::RichText &text) {
	text.anchorId = QString();
	text.anchorIds.clear();
	const auto autolink = [](const EntityInText &entity)
	{
		switch (entity.type()) {
		case EntityType::Mention:
		case EntityType::Hashtag:
		case EntityType::BotCommand:
		case EntityType::Cashtag:
		case EntityType::Url:
		case EntityType::Email:
		case EntityType::Phone:
		case EntityType::BankCard:
			return true;
		default:
			return false;
		}
	};
	const auto removed = std::ranges::remove_if(text.text.entities, autolink);
	text.text.entities.erase(removed.begin(), removed.end());
}

[[nodiscard]] bool isSerializableButton(const HistoryMessageMarkupButton &button) {
	using Type = HistoryMessageMarkupButton::Type;
	switch (button.type) {
	case Type::Url:
	case Type::CopyText:
	case Type::Disabled:
		return true;
	case Type::UserProfile:
		return button.data.toULongLong() != 0;
	default:
		return false;
	}
}

void pruneBlocks(not_null<Main::Session*> session, std::vector<Block> &blocks, const RichMedia &remap);

[[nodiscard]] bool prepareBlock(not_null<Main::Session*> session, Block &block, const RichMedia &remap) {
	if (!isSerializableKind(block.kind)) {
		return false;
	}

	const auto remapPhoto = [&](PhotoId &id, PhotoData *&photo)
	{
		const auto resolved = resolvePhoto(session, id, photo);
		const auto i = resolved ? remap.photos.find(resolved->id) : remap.photos.end();
		if (i == remap.photos.end()) {
			return false;
		}
		photo = i->second;
		id = i->second->id;
		return true;
	};
	const auto remapDocument = [&](DocumentId &id, DocumentData *&document)
	{
		const auto resolved = resolveDocument(session, id, document);
		const auto i = resolved ? remap.documents.find(resolved->id) : remap.documents.end();
		if (i == remap.documents.end()) {
			return false;
		}
		document = i->second;
		id = i->second->id;
		return true;
	};

	switch (block.kind) {
	case BlockKind::Photo:
		if (!remapPhoto(block.photoId, block.photo)) {
			return false;
		}
		break;
	case BlockKind::Video:
	case BlockKind::Audio:
	case BlockKind::File:
		if (!remapDocument(block.documentId, block.document)) {
			return false;
		}
		break;
	case BlockKind::ButtonRow: {
		auto &buttons = block.buttons;
		const auto removed = std::ranges::remove_if(buttons, [](
				const Iv::RichPage::Button &button) {
			return !isSerializableButton(button.button);
		});
		buttons.erase(removed.begin(), removed.end());
		if (buttons.empty()) {
			return false;
		}
		for (auto &button : buttons) {
			sanitizeRichText(button.text);
		}
		break;
	}
	case BlockKind::GroupedMedia: {
		auto &items = block.mediaItems;
		for (auto i = items.begin(); i != items.end();) {
			auto kept = false;
			if (i->kind == BlockKind::Photo) {
				kept = remapPhoto(i->photoId, i->photo);
			} else if (i->kind == BlockKind::Video) {
				kept = remapDocument(i->documentId, i->document);
			}
			i = kept ? (i + 1) : items.erase(i);
		}
		if (items.empty()) {
			return false;
		}
		break;
	}
	case BlockKind::Anchor:
		if (block.anchorId.isEmpty()) {
			return false;
		}
		break;
	case BlockKind::Quote:
		if (block.pullquote && !block.blocks.empty()) {
			return false;
		}
		break;
	case BlockKind::Code:
		if (!block.blocks.empty()) {
			return false;
		}
		break;
	case BlockKind::Map:
		if (block.zoom <= 0) {
			return false;
		}
		break;
	default:
		break;
	}

	sanitizeRichText(block.text);
	sanitizeRichText(block.caption);
	if (block.kind != BlockKind::Anchor) {
		block.anchorId = QString();
	}
	for (auto &row : block.tableRows) {
		for (auto &cell : row.cells) {
			sanitizeRichText(cell.text);
		}
	}

	pruneBlocks(session, block.blocks, remap);
	for (auto &item : block.listItems) {
		sanitizeRichText(item.text);
		item.anchorId = QString();
		pruneBlocks(session, item.blocks, remap);
	}
	return true;
}

void pruneBlocks(not_null<Main::Session*> session, std::vector<Block> &blocks, const RichMedia &remap) {
	auto write = blocks.begin();
	for (auto read = blocks.begin(); read != blocks.end(); ++read) {
		if (prepareBlock(session, *read, remap)) {
			if (write != read) {
				*write = std::move(*read);
			}
			++write;
		}
	}
	blocks.erase(write, blocks.end());
}

} // namespace

bool forwardRichMessage(
	not_null<Main::Session*> session,
	FullMsgId itemId,
	const Api::SendAction &action,
	const Fn<bool()> &cancelled) {
	const auto source = AyuSync::loadFullRichPageSync(session, itemId, cancelled);
	if (!source || cancelled()) {
		return false;
	}

	struct PrepareState
	{
		Iv::RichPage page;
		RichMedia media;
		bool premiumBlocked = false;
	};
	auto prepared = PrepareState();

	crl::on_main_sync([&] {
		if (cancelled()) {
			return;
		}
		prepared.page = *source;
		prepared.page.part = false;
		prepared.page.views = 0;
		prepared.premiumBlocked = !session->premium()
			&& Iv::RichPageUsesPremiumFormatting(prepared.page);
		if (!prepared.premiumBlocked) {
			collectMedia(session, prepared.page.blocks, prepared.media);
		}
	});
	if (prepared.premiumBlocked || cancelled()) {
		return false;
	}

	const auto uploaded = reuploadMedia(
		session,
		action,
		itemId,
		prepared.media,
		cancelled);
	if (cancelled()) {
		return false;
	}

	auto serialized = std::optional<MTPInputRichMessage>();
	crl::on_main_sync([&] {
		if (cancelled()) {
			return;
		}
		pruneBlocks(session, prepared.page.blocks, uploaded);
		if (prepared.page.blocks.empty()) {
			return;
		}
		const auto result = Iv::SerializeInputRichMessage(
			session,
			prepared.page,
			Iv::SerializeInputRichMessageMode::FinalSubmit);
		if (result.status == Iv::SerializeInputRichMessageStatus::Success) {
			serialized = result.value;
		}
	});
	if (!serialized || cancelled()) {
		return false;
	}

	return AyuSync::sendRichMessageSync(session, *serialized, action, cancelled);
}

} // namespace AyuForward
