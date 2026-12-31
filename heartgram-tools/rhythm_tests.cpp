// Standalone Qt Core test. Build together with extera_rhythm.cpp,
// adding Telegram/SourceFiles to the include path.
#include "extera/extera_rhythm.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

namespace {

using namespace Extera::Rhythm;

constexpr auto kMono16 = 0x1101;
constexpr auto kStereoFloat = 0x10011;

void CheckBands(int rate) {
	Reset();
	// Supply enough samples for the analysis window and beat lookahead
	// even at the lowest effective sample rate.
	const auto frames = std::max(16384, rate);
	auto samples = std::vector<float>(frames * 2);
	auto seed = quint32(325);
	for (auto &value : samples) {
		seed = seed * 1664525U + 1013904223U;
		value = (int(seed >> 16) - 32768) / 65536.f;
	}
	Feed(31, 0, reinterpret_cast<const char*>(samples.data()),
		int(samples.size() * sizeof(float)), kStereoFloat, rate);
	auto state = State();
	const auto end = frames * 1000 / rate + 1;
	assert(!Read(32, end, state));
	auto count = 0;
	for (auto ms = 0; ms <= end; ms += 5) {
		if (Read(31, ms, state)) {
			++count;
			for (const auto value : { state.bass, state.mid, state.high,
					state.energy, state.intensity, state.hat, state.beat, state.bpm }) {
				assert(std::isfinite(value));
			}
			state.clearEvents();
		}
	}
	assert(count > 0);
	assert(!Read(31, end + 100, state));
}

void CheckRestart() {
	Reset();
	constexpr auto rate = 48000;
	auto samples = std::vector<qint16>(rate, 900);
	const auto feed = [&](quint32 play, qint64 start) {
		Feed(play, start, reinterpret_cast<const char*>(samples.data()),
			int(samples.size() * sizeof(qint16)), kMono16, rate);
	};
	feed(1, 0);
	auto state = State();
	assert(Read(1, 100, state) && state.energy > 0.f);
	// A different stream can start exactly where the old buffer ended.
	std::fill(samples.begin(), samples.end(), 0);
	feed(2, 1000);
	assert(!Read(1, 2000, state));
	assert(!Read(2, 500, state));
	assert(Read(2, 1500, state) && state.energy == 0.f);
	feed(2, 12000);
	assert(!Read(2, 2100, state));
	assert(Read(2, 12500, state));
	Reset();
	assert(!Read(2, 13000, state));
}

} // namespace

int main() {
	for (const auto rate : { 4185, 8000, 11025, 11359, 14581, 16000, 18716,
			22050, 24000, 32000, 44100, 48000, 96000 }) {
		CheckBands(rate);
	}
	CheckRestart();
	std::puts("Rhythm tests passed.");
}
