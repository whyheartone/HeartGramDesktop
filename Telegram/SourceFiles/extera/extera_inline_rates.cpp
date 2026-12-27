#include "extera/extera_inline_rates.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>

#include <utility>

namespace Extera::Inline {
namespace {

using namespace Qt::StringLiterals;

constexpr auto kFreshMs = 5 * 60 * 1000;
constexpr auto kRetryMs = 30 * 1000;
constexpr auto kMaxSize = 512 * 1024;

class RateCache final : public QObject {
public:
	using QObject::QObject;

	void request(std::function<void(const Rates&)> done) {
		if (_age.isValid() && _age.elapsed() < (_rates.isEmpty() ? kRetryMs : kFreshMs)) {
			done(_rates);
			return;
		}
		if (_pending.size() >= 64) {
			done({});
			return;
		}
		_pending.push_back(std::move(done));
		if (_pending.size() > 1) {
			return;
		}
		auto request = QNetworkRequest(QUrl(
			u"https://api.coinbase.com/v2/exchange-rates?currency=USD"_s));
		request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
			QNetworkRequest::SameOriginRedirectPolicy);
		request.setTransferTimeout(8000);
		const auto reply = _manager.get(request);
		connect(reply, &QNetworkReply::readyRead, reply, [=] {
			if (reply->bytesAvailable() > kMaxSize) {
				reply->abort();
			}
		});
		connect(reply, &QNetworkReply::finished, this, [=, this] {
			reply->deleteLater();
			_rates = (reply->error() == QNetworkReply::NoError
					&& reply->bytesAvailable() <= kMaxSize)
				? ParseRates(reply->readAll())
				: Rates();
			_age.start();
			const auto requests = std::exchange(_pending, {});
			for (const auto &callback : requests) {
				callback(_rates);
			}
		});
	}

private:
	QNetworkAccessManager _manager;
	QElapsedTimer _age;
	Rates _rates;
	std::vector<std::function<void(const Rates&)>> _pending;

};

} // namespace

void Resolve(Hit hit, double usdPerStar, Callback done) {
	const auto local = [](const QString &code) {
		return code == u"USD" || code == u"XTR";
	};
	if (hit.currency.isEmpty() || (local(hit.currency) && local(hit.target))) {
		done(Convert(hit, {}, usdPerStar));
		return;
	}
	static const auto cache = new RateCache(QCoreApplication::instance());
	cache->request([=](const Rates &rates) {
		done(Convert(hit, rates, usdPerStar));
	});
}

} // namespace Extera::Inline
