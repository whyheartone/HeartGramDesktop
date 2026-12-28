#include "extera/extera_inline.h"

#include "extera/extera_config.h"
#include "extera/extera_inline_rates.h"
#include "extera/extera_text.h"
#include "main/main_app_config.h"
#include "main/main_session.h"
#include "ui/widgets/fields/input_field.h"
#include "styles/style_widgets.h"

#include <QtCore/QLocale>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtGui/QTextBlock>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QTextEdit>

namespace Extera::Inline {
namespace {

QString CurrencySetting(const QString &key, const QString &fallback) {
	const auto value = String(key);
	static const auto choices = Currencies();
	return choices.contains(value) ? value : fallback;
}

QString AccountCurrency(Main::Session &session) {
	const auto country = session.appConfig().phoneCountryIso2();
	static auto cache = QHash<QString, QString>();
	auto i = cache.constFind(country);
	if (i != cache.cend()) {
		return *i;
	}
	const auto currency = LocalCurrency(country);
	cache.insert(country, currency);
	return currency;
}

class Composer final : public Ui::RpWidget {
public:
	Composer(Ui::InputField *field, Main::Session &session)
	: RpWidget(field->rawTextEdit()->viewport())
	, _field(field)
	, _edit(field->rawTextEdit().get())
	, _session(session) {
		hide();
		setAttribute(Qt::WA_TransparentForMouseEvents);
		_edit->installEventFilter(this);
		_edit->viewport()->installEventFilter(this);
		_field->changes() | rpl::on_next([=] {
			refresh();
		}, lifetime());
		Config::Instance().changes() | rpl::on_next([=](const QString &key) {
			if (key.startsWith(u"inline"_q)) {
				refresh();
			}
		}, lifetime());
		connect(_edit, &QTextEdit::cursorPositionChanged, this, [=] {
			position();
		});
		connect(_edit, &QTextEdit::selectionChanged, this, [=] {
			position();
		});
		connect(_edit->verticalScrollBar(), &QScrollBar::valueChanged, this, [=] {
			position();
		});
	}

private:
	bool atEnd() const {
		const auto cursor = _edit->textCursor();
		return !cursor.hasSelection() && cursor.atEnd();
	}

	void refresh() {
		const auto serial = ++_serial;
		_result.clear();
		hide();
		const auto &original = _field->getLastText();
		if (!original.endsWith(u'=') || !_edit->hasFocus()) {
			return;
		}
		if (Bool(u"inlineMathResult"_q)) {
			if (auto hit = Preview(original, Settings(_session))) {
				const auto guard = QPointer<Composer>(this);
				Resolve(std::move(*hit),
					_session.appConfig().starsSellRate() / 100.,
					[guard, serial](QString result) {
						if (guard && guard->_serial == serial) {
							guard->display(std::move(result));
						}
					});
				return;
			}
		}
		if (Bool(u"inline_math"_q)) {
			if (const auto result = MathPreview(original)) {
				display(*result);
			}
		}
	}

	void display(QString result) {
		if (!result.isEmpty()) {
			_result = Insertion(_field->getLastText(), std::move(result));
			QTimer::singleShot(0, this, [=] { position(); });
		}
	}

	void position() {
		if (_result.isEmpty() || !_edit->hasFocus() || !atEnd()) {
			hide();
			return;
		}
		const auto &font = _field->st().style.font;
		const auto cursor = _edit->cursorRect();
		const auto width = font->width(_result) + font->spacew;
		const auto rtl = (_edit->textCursor().block().textDirection()
			== Qt::RightToLeft);
		const auto x = rtl ? cursor.x() - width : cursor.x() + cursor.width();
		const auto bounds = QRect(x, cursor.y(), width, cursor.height());
		// Never cover a previous line or accept an off-screen result on Space.
		if (!_edit->viewport()->rect().contains(bounds)) {
			hide();
			return;
		}
		setGeometry(bounds);
		show();
		update();
	}

	void paintEvent(QPaintEvent *) override {
		auto p = QPainter(this);
		p.setFont(_field->st().style.font->f);
		p.setPen(_field->st().placeholderFg->c);
		p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, _result);
	}

	bool eventFilter(QObject *watched, QEvent *event) override {
		if (watched != _edit) {
			if (event->type() == QEvent::Resize && !_result.isEmpty()) {
				// QTextEdit reflows the document after the viewport filter.
				hide();
				QTimer::singleShot(0, this, [=] { position(); });
			}
			return RpWidget::eventFilter(watched, event);
		}
		switch (event->type()) {
		case QEvent::FocusIn:
			QTimer::singleShot(0, this, [=] { refresh(); });
			break;
		case QEvent::FocusOut:
			++_serial;
			_result.clear();
			hide();
			break;
		case QEvent::KeyPress: {
			const auto key = static_cast<QKeyEvent*>(event);
			if (key->key() == Qt::Key_Space && key->modifiers() == Qt::NoModifier
					&& isVisible() && !_result.isEmpty() && _edit->hasFocus()
					&& !_edit->isReadOnly()
					&& _edit->viewport()->rect().contains(geometry())
					&& atEnd() && _field->getLastText().endsWith(u'=')) {
				auto cursor = _edit->textCursor();
				const auto insertion = _result;
				cursor.insertText(insertion);
				_edit->setTextCursor(cursor);
				return true;
			}
		} break;
		}
		return false;
	}

	Ui::InputField *const _field;
	QTextEdit *const _edit;
	Main::Session &_session;
	QString _result;
	uint64 _serial = 0;

};

} // namespace

Options Settings(Main::Session &session) {
	auto result = Options();
	if (Bool(u"inlineCurrencyRates"_q)) {
		result.currency = CurrencySetting(
			u"inlineTargetCurrency"_q, AccountCurrency(session));
		result.rubTarget = CurrencySetting(u"inlineRubTarget"_q, QString());
	}
	result.units = Bool(u"inlineUnitConversion"_q);
	result.timeZones = Bool(u"inlineTimeZones"_q);
	const auto system = Int(u"inlineMeasureSystem"_q);
	result.imperial = (system == 2) || (system == 0
		&& QLocale::system().measurementSystem() == QLocale::ImperialUSSystem);
	const auto language = Lang::GetInstance().id();
	result.cyrillic = language.startsWith(u"ru"_q)
		|| language.startsWith(u"uk"_q)
		|| language.startsWith(u"be"_q)
		|| Lang::GetInstance().baseId().startsWith(u"ru"_q);
	result.grouping = Bool(u"inlineDigitGrouping"_q);
	switch (Int(u"inlineNumberFormat"_q)) {
	case 1: result.separator = u','; break;
	case 2: result.separator = u'.'; break;
	}
	return result;
}

void Attach(Ui::InputField *field, Main::Session &session) {
	new Composer(field, session);
}

} // namespace Extera::Inline
