// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <QtGui/QImage>
#include <QtGui/QPixmap>

namespace Ayu::Ui::Itunes {

QImage FetchCoverImage(const QString &performer,
                       const QString &title,
                       int sizeHintPx,
                       int timeoutMs,
                       bool strict);

QPixmap FetchCover(const QString &performer,
                   const QString &title,
                   int sizeHintPx = 300,
                   int timeoutMs = 5000,
                   bool strict = false);

}
