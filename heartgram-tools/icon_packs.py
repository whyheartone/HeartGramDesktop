# Preserve resource names in generated masks, without modifying submodule checkouts.
from pathlib import Path
import sys


def generate(source, target, replacements):
    text = Path(source).read_text(encoding="utf-8")
    for needle, replacement in replacements:
        if text.count(needle) != 1:
            raise ValueError(f"{source}: expected one occurrence of {needle!r}")
        text = text.replace(needle, replacement)
    output = Path(target)
    if not output.exists() or output.read_text(encoding="utf-8") != text:
        output.write_text(text, encoding="utf-8")


generator, renderer, out = sys.argv[1:]
out = Path(out)
write = 'source_->stream() << "const uchar iconMask"'
generate(generator, out / 'heartgram_style_generator.cpp', [
    (write, '''// Only tag named resources. Generated rectangles and transformed
        // masks keep their original representation.
        const auto path = QDir::fromNativeSeparators(filePath);
        const auto icons = path.lastIndexOf("/icons/");
        if (icons >= 0) {
            auto key = path.mid(icons + 7);
            // The generator shares one SVG byte array across size variants.
            if (maskData.startsWith("SVG:")) {
                key = key.section('-', 0, 0);
            }
            if (!key.contains('-')) {
                maskData.prepend("HG:" + key.toUtf8() + '\\n');
            }
        }
        ''' + write),
])

generate(renderer, out / 'heartgram_style_icon.cpp', [
    ('#include <QtSvg/QSvgRenderer>', '''#include <QtSvg/QSvgRenderer>
#include "heartgram_icon_masks.h"'''),
    ('if (data.startsWith("SVG:")) {', '''const auto replacement = HeartGramIcons::TakeReplacement(data);
    if (data.startsWith("SVG:")) {'''),
    ('auto maskImage = QImage(\n', '''if (!replacement.isEmpty()) {
            auto result = HeartGramIcons::Render(replacement, width, height, ratio);
            if (!result.isNull()) {
                return result;
            }
        }
        auto maskImage = QImage(
'''),
    ('QImage::fromData(mask->data(), mask->size(), "PNG")', 'QImage::fromData(data, "PNG")'),
    ('const auto one = QRect(0, 0, width, height);', '''if (!replacement.isEmpty()) {
        auto result = HeartGramIcons::Render(replacement,
            ConvertScale(width, scale), ConvertScale(height, scale), ratio);
        if (!result.isNull()) {
            return result;
        }
    }
    const auto one = QRect(0, 0, width, height);'''),
    ('void MonoIcon::reset() const {', '''void MonoIcon::reset() const {
    _maskImage = QImage();
    _colorizedImage = QImage();'''),
    ('void DestroyIcons() {', '''void SetHeartGramIconPack(const QJsonObject &pack) {
    {
        QMutexLocker lock(&IconMasksMutex);
        HeartGramIcons::SetPack(pack);
        IconMasks.clear();
    }
    ResetIcons();
}

void DestroyIcons() {'''),
])
