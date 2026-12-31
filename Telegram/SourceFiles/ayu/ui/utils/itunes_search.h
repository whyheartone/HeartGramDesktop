// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <QtGui/QImage>

namespace Ayu::Ui::Itunes {

// Pure metadata selection. A miss leaves the local cover intact.
[[nodiscard]] QString MatchCoverUrl(
	const QByteArray &json,
	const QString &performer,
	const QString &title);

[[nodiscard]] QImage FetchCoverImage(
	const QString &performer,
	const QString &title,
	int sizeHintPx,
	int timeoutMs);

} // namespace Ayu::Ui::Itunes
