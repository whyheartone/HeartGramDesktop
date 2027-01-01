// Standalone C++20 regression tests for bot messages arriving during sync.
#include "../Telegram/SourceFiles/api/api_bot_update_queue.h"

#include <cassert>
#include <cstdio>
#include <vector>

int main() {
	auto queue = Api::BotUpdateQueue<int>();
	auto shown = std::vector<int>();
	const auto accept = [&](int id) {
		shown.push_back(id);
		return true;
	};

	// Account switch. A reply arrives before the incoming message.
	queue.push(40, 42, 1, 202);
	queue.push(40, 41, 1, 201);
	queue.push(40, 42, 1, 202);
	assert(queue.replay(40, accept));
	assert((shown == std::vector{ 201, 202 }));
	assert(!queue.replay(42, accept));

	// The response already contains the first event, or both events.
	shown.clear();
	queue.push(42, 43, 1, 203);
	queue.push(42, 44, 1, 204);
	assert(queue.replay(43, accept));
	assert((shown == std::vector{ 204 }));
	queue.push(44, 45, 1, 205);
	assert(!queue.replay(45, accept));

	// Never move past a gap, stale update or failed delivery.
	queue.push(45, 45, 1, 205);
	queue.push(45, 46, 0, 206);
	queue.push(45, 47, 1, 207);
	assert(!queue.replay(45, accept));
	queue.push(45, 47, 2, 207);
	queue.push(45, 48, 1, 208);
	assert(!queue.replay(45, [](int) { return false; }));
	assert((shown == std::vector{ 204 }));

	// A batch can advance pts by more than one. A reentrant event must
	// not be applied or discarded by the batch that triggered it.
	queue.push(48, 51, 3, 209);
	assert(queue.replay(48, [&](int id) {
		queue.push(51, 52, 1, 210);
		return accept(id);
	}));
	assert((shown == std::vector{ 204, 209 }));
	assert(queue.replay(51, accept));
	assert((shown == std::vector{ 204, 209, 210 }));

	shown.clear();
	for (auto i = 1; i <= 500; ++i) {
		queue.push(52, 52 + i, 1, i);
	}
	assert(queue.replay(52, accept));
	assert(shown.size() == 128 && shown.front() == 1 && shown.back() == 128);
	std::puts("Bot update replay, duplicates, partial sync, gaps and bounds passed.");
}
