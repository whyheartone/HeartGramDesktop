from pathlib import Path
import sys

source, target = map(Path, sys.argv[1:])
code = source.read_text(encoding="utf-8")


def replace(old, new):
    global code
    if code.count(old) != 1:
        raise ValueError(f"Unexpected lib_ui input field code: {old}")
    code = code.replace(old, new)


# Replace only the blocks added by lib_ui.patch. Keep the submodule untouched.
def replace_block(start, end, new):
    begin = code.index(start)
    finish = code.index(end, begin)
    replace(code[begin:finish], new)


replace('#include <QtGui/QTextBlock>', '''#include <QtGui/QTextBlock>
#include <QtGui/QTextLayout>''')
replace('void InputField::paintEventInner(QPaintEvent *e) {', '''namespace {

[[nodiscard]] crl::time TypingDuration() {
	return std::clamp(qApp->property("hgTypingDuration").toInt(), 160, 520);
}

struct TypedCell {
	QTextLine line;
	QPointF origin;
	QRectF rect;
	int index = 0;
};

// Use the document's shaped glyphs, bidi direction and real baseline.
// Query the live layout again after wrapping, scrolling or font changes.
[[nodiscard]] TypedCell FindTypedCell(QTextEdit *edit, int position, int length) {
	const auto document = edit->document();
	const auto block = document->findBlock(position);
	if (!block.isValid() || position + length >= block.position() + block.length()) {
		return {};
	}
	const auto origin = document->documentLayout()->blockBoundingRect(block).topLeft()
		- QPointF(edit->horizontalScrollBar()->value(), edit->verticalScrollBar()->value());
	const auto layout = block.layout();
	const auto index = position - block.position();
	if (!layout || !layout->preeditAreaText().isEmpty()
			|| !layout->isValidCursorPosition(index)
			|| !layout->isValidCursorPosition(index + length)) {
		return {};
	}
	const auto line = layout->lineForTextPosition(index);
	if (!line.isValid() || index + length > line.textStart() + line.textLength()) {
		return {};
	}
	const auto left = line.cursorToX(index);
	const auto right = line.cursorToX(index + length - 1, QTextLine::Trailing);
	const auto rect = QRectF(
		origin.x() + std::min(left, right),
		origin.y() + line.y(),
		std::abs(right - left),
		line.height());
	return { line, origin, rect, index };
}

} // namespace

void InputField::paintEventInner(QPaintEvent *e) {''')

replace_block('	if (!_typed.empty()) {\n		constexpr auto kDuration = 140.;',
              '#ifndef QT_SPELLCHECK_UNDERLINE_FROM_CHROME', '''	if (!_typed.empty() && !_inner->textCursor().hasSelection()) {
		const auto duration = double(TypingDuration());
		const auto now = crl::now();
		const auto effect = qApp->property("hgTypingStyle").toInt();
		auto p = QPainter(_inner->viewport());
		for (const auto &chars : _typed) {
			const auto cell = FindTypedCell(_inner.get(), chars.position, chars.length);
			const auto &rect = cell.rect;
			if (rect.isEmpty() || !rect.adjusted(0, -2, 0, 2).intersects(e->rect())) {
				continue;
			}
			const auto t = std::clamp((now - chars.start) / duration, 0., 1.);
			const auto alpha = (1. - t) * (1. - t);
			if (!effect) {
				auto cover = _st.textBg->c;
				cover.setAlphaF(alpha);
				p.fillRect(rect, cover);
				continue;
			}
			const auto runs = cell.line.glyphRuns(cell.index, chars.length);
			if (runs.isEmpty()) {
				continue;
			}
			const auto shift = (effect == 2) ? -alpha
				: (effect == 3) ? alpha * (1. - 4. * t) : alpha;
			p.save();
			p.setClipRect(rect.adjusted(0, -2, 0, 2), Qt::IntersectClip);
			p.fillRect(rect, _st.textBg->c);
			p.setRenderHint(QPainter::VerticalSubpixelPositioning);
			p.setPen(_st.textFg->c);
			p.setOpacity(1. - alpha);
			const auto offset = QPointF(0., shift * rect.height() * 0.45);
			for (const auto &run : runs) {
				p.drawGlyphRun(cell.origin + offset, run);
			}
			p.restore();
		}
	}
''')

# Compose() resolves actual insertions after emoji conversion, IME and length limits.
replace_block('	if (AyuUiSettings::isTypingAnimation()', '	// Qt bug workaround https://bugreports.qt.io/browse/QTBUG-49062', '')
replace('	handleContentsChanged();\n	if (publish) {', '''	if (publish) {
		if (!_typed.empty() && (charsRemoved
				|| position != _typed.back().position + _typed.back().length)) {
			_typed.clear();
			_inner->viewport()->update();
		}
		if (AyuUiSettings::isTypingAnimation()
				&& !anim::Disabled()
				&& !_performingUndoRedo
				&& !charsRemoved
				&& charsAdded > 0 && charsAdded <= 3
				&& _mode != Mode::SingleLine
				&& _inner->hasFocus()
				&& _st.textBg->c.alpha() == 255
				&& document->characterAt(position) != QChar::ObjectReplacementCharacter
				&& !document->characterAt(position).isSpace()
				&& (!qApp->property("hgTypingStyle").toInt()
					|| (charsAdded == 1 && document->characterAt(position).isLetterOrNumber()))) {
			_typed.push_back({ position, charsAdded, crl::now() });
			if (!_typedAnimation.animating()) {
				_typedAnimation.init([this](crl::time now) {
					if (_typed.empty()) {
						return false;
					}
					if (!AyuUiSettings::isTypingAnimation() || anim::Disabled()
							|| !_inner->hasFocus() || _inner->textCursor().hasSelection()) {
						_typed.clear();
						_inner->viewport()->update();
						return false;
					}
					// Include expiring cells in the final repaint.
					auto dirty = QRect();
					const auto duration = TypingDuration();
					for (const auto &chars : _typed) {
						const auto cell = FindTypedCell(_inner.get(), chars.position, chars.length);
						dirty |= cell.rect.toAlignedRect();
					}
					_typed.erase(std::remove_if(_typed.begin(), _typed.end(),
						[&](const TypedChars &chars) {
							return (now - chars.start) >= duration;
						}), _typed.end());
					if (!dirty.isEmpty()) {
						_inner->viewport()->update(dirty.adjusted(-1, -3, 1, 3));
					}
					return !_typed.empty();
				});
				_typedAnimation.start();
			}
		}
	}
	handleContentsChanged();
	if (publish) {''')

if not target.exists() or target.read_text(encoding="utf-8") != code:
    target.write_text(code, encoding="utf-8")
