#pragma once

class PeerData;

namespace Data {
class ChatFilter;
struct ChatFilterTitle;
} // namespace Data

namespace Window {
class SessionController;
} // namespace Window

namespace Extera::Streamer {

enum class PhoneMode {
	Unknown,
	Spoiler,
	Shown,
};

enum class UsernameMode {
	Spoiler,
	Hidden,
	Shown,
};

enum class IdMode {
	Middle,
	Full,
	Shown,
};

enum class ChatType {
	Private,
	Bot,
	Group,
	Channel,
};

struct ChatHide {
	bool avatar = false;
	bool name = false;
	bool text = false;

	[[nodiscard]] bool any() const {
		return avatar || name || text;
	}
	[[nodiscard]] bool all() const {
		return avatar && name && text;
	}
};

enum class Exception {
	None,
	Shown,
	Hidden,
};

[[nodiscard]] bool Active();
[[nodiscard]] bool HideName();
[[nodiscard]] bool HideAvatar();
[[nodiscard]] bool HideProfile();
[[nodiscard]] bool HideArchivePreview();
[[nodiscard]] Data::ChatFilterTitle FolderTitle(const Data::ChatFilter &filter);
[[nodiscard]] rpl::producer<> FolderVisibilityChanges();
[[nodiscard]] PhoneMode Phone();
[[nodiscard]] UsernameMode Username();
[[nodiscard]] IdMode Id();

[[nodiscard]] ChatType TypeOf(not_null<PeerData*> peer);
[[nodiscard]] ChatHide ForPeer(not_null<PeerData*> peer);
[[nodiscard]] Exception ExceptionFor(not_null<PeerData*> peer);
void SetException(not_null<PeerData*> peer, Exception exception);

[[nodiscard]] QString Name();
[[nodiscard]] const QImage &Avatar();
[[nodiscard]] QString MaskId(const QString &id);

void Refresh();
void ShowSettings(not_null<Window::SessionController*> controller);
void ShowExceptionSettings(
	not_null<Window::SessionController*> controller,
	not_null<PeerData*> peer);

} // namespace Extera::Streamer
