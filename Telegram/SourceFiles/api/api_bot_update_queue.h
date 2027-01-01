#pragma once

#include <map>
#include <utility>

namespace Api {

// Only account-scoped events with a positive pts_count belong here.
// The server difference is authoritative for events up to its final pts.
template <typename Packet>
class BotUpdateQueue final {
public:
	void push(int current, int pts, int count, const Packet &packet) {
		if (count <= 0 || pts <= current || _pending.size() >= kLimit) {
			return;
		}
		_pending.try_emplace(pts, count, packet);
	}

	template <typename Apply>
	bool replay(int current, Apply apply) {
		// Delivery can re-enter the update stream. Leave new arrivals for
		// the next sync and let getDifference handle any remaining gap.
		const auto pending = std::exchange(_pending, {});
		auto applied = false;
		for (const auto &[pts, entry] : pending) {
			if (pts <= current) {
				continue;
			}
			if (pts - entry.first != current || !apply(entry.second)) {
				break;
			}
			applied = true;
			current = pts;
		}
		return applied;
	}

private:
	static constexpr auto kLimit = 128;
	std::map<int, std::pair<int, Packet>> _pending;
};

} // namespace Api
