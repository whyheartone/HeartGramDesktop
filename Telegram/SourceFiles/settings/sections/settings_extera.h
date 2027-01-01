#pragma once

#include "settings/settings_type.h"

namespace Window {
class SessionController;
} // namespace Window

namespace Settings {

namespace Builder {
class SectionBuilder;
} // namespace Builder

void AddHeartGramMasking(Builder::SectionBuilder &builder);
void AddExteraPlugins(Builder::SectionBuilder &builder);
void AddHeartGramChatList(Builder::SectionBuilder &builder);
void AddHeartGramTranslation(Builder::SectionBuilder &builder);
void BuildAyuStickers(Builder::SectionBuilder &builder);
void BuildAyuContextMenu(Builder::SectionBuilder &builder);
void BuildAyuInput(Builder::SectionBuilder &builder);
void BuildAyuFolders(Builder::SectionBuilder &builder);
void BuildAyuTranslator(Builder::SectionBuilder &builder);

// Content of exteraGram's pages, appended to AyuGram's pages of the same name
// (HeartGram has one General / Appearance / Chats / Other page, not two).
void BuildExteraGeneral(Builder::SectionBuilder &builder);
void BuildInterfaceIcons(Builder::SectionBuilder &builder);
void BuildExteraAppearance(Builder::SectionBuilder &builder);
void AddExteraMaterialGroup(Builder::SectionBuilder &builder);
void AddHeartGramThemeEditor(Builder::SectionBuilder &builder);
void ShowLiveWallpaperPicker(not_null<Window::SessionController*> controller);
void AddHeartGramWallpaperPicker(Builder::SectionBuilder &builder);
void BuildExteraChats(Builder::SectionBuilder &builder);
void BuildExteraOther(Builder::SectionBuilder &builder);

[[nodiscard]] Type ExteraId();
[[nodiscard]] Type ExteraGeneralId();
[[nodiscard]] Type ExteraAppearanceId();
[[nodiscard]] Type ExteraChatsId();
[[nodiscard]] Type ExteraPluginsId();
[[nodiscard]] Type ExteraOtherId();
[[nodiscard]] Type ExteraPluginsEngineId();
[[nodiscard]] Type ExteraNavigationId();
[[nodiscard]] Type ExteraAiChatId();

} // namespace Settings
