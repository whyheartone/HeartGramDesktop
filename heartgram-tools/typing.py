from pathlib import Path
import sys

source, target = map(Path, sys.argv[1:])
code = source.read_text(encoding="utf-8")

def replace(old, new):
    global code
    if code.count(old) != 1:
        raise ValueError(f"Unexpected lib_ui input field code: {old}")
    code = code.replace(old, new)

duration = 'std::clamp(qApp->property("hgTypingDuration").toInt(), 160, 520)'
replace('constexpr auto kDuration = 140.;', f'const auto kDuration = double({duration});')
replace('constexpr auto kDuration = crl::time(140);', f'const auto kDuration = crl::time({duration});')
replace('auto cover = _st.textBg->c;', '''auto cover = _st.textBg->c;
		const auto effect = qApp->property("hgTypingStyle").toInt();''')
replace('''			cover.setAlphaF(alpha);
			p.fillRect(
				QRect(a.left(), a.top(), b.left() - a.left(), a.height()),
				cover);''','''			const auto rect = QRect(a.left(), a.top(), b.left() - a.left(), a.height());
			if (!effect) {
				cover.setAlphaF(alpha);
				p.fillRect(rect, cover);
				continue;
			}
			from.setPosition(till.position(), QTextCursor::KeepAnchor);
			const auto text = from.selectedText();
			if (text.size() != 1 || !text.front().isLetterOrNumber()
					|| from.charFormat().isImageFormat() || _inner->textCursor().hasSelection()) {
				continue;
			}
			const auto shift = (effect == 2) ? -alpha
				: (effect == 3) ? alpha * (1. - 4. * t) : alpha;
			p.save();
			p.setClipRect(rect.adjusted(0, -2, 0, 2), Qt::IntersectClip);
			p.fillRect(rect, cover);
			p.setFont(from.charFormat().font().resolve(_inner->font()));
			p.setPen(_st.textFg->c);
			p.setOpacity(1. - alpha);
			p.drawText(rect.translated(0, qRound(shift * rect.height() * 0.45)),
				Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text);
			p.restore();''')
replace('if (AyuUiSettings::isTypingAnimation()', '''if (charsRemoved || (!_typed.empty() && position < _typed.back().position + _typed.back().length)) {
		_typed.clear();
	}
	if (AyuUiSettings::isTypingAnimation()''')
if not target.exists() or target.read_text(encoding="utf-8") != code:
    target.write_text(code, encoding="utf-8")
