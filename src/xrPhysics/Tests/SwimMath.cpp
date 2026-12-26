#include "../SwimMath.h"
#include <cstdio>
#include <cstdlib>

namespace
{
	void Expect(bool Value, const char* What)
	{
		if (!Value)
		{
			std::fprintf(stderr, "failed: %s\n", What);
			std::exit(1);
		}
	}
}

int main()
{
	using namespace ActorWater;
	Expect(Classify(false, false, false, 20.f, 1.6f, State::Surface) == State::Dry, "dry tunnel");
	Expect(Classify(true, false, false, 0.1f, 1.6f, State::Dry) == State::Wading, "ankles");
	Expect(Classify(true, true, false, 1.1f, 1.6f, State::Dry) == State::Deep, "chest");
	Expect(Classify(true, true, false, 1.25f, 1.6f, State::Deep) == State::Surface, "swim threshold");
	Expect(Classify(true, true, false, 1.1f, 1.6f, State::Surface) == State::Surface, "hysteresis");
	Expect(Classify(true, true, true, 1.8f, 1.6f, State::Surface) == State::Diving, "underwater");
	Expect(Classify(true, true, false, 0.95f, 1.6f, State::Surface) == State::Deep, "leave threshold");

	const Parameters Settings;
	for (const int Hz : {25, 50, 100, 200})
	{
		const float Step = 1.f / Hz;
		float Air = 1.f;
		float Damage = 0.f;
		for (int I = 0; I < 19 * Hz; ++I)
		{
			Damage += Settings.Drowning * Breathe(Air, true, Step, Settings.BreathSeconds, Settings.RecoverySeconds);
		}
		Expect(Air == 0.f && std::abs(Damage - 0.36f) < 0.0003f, "oxygen exhaustion");
		for (int I = 0; I < 6 * Hz; ++I)
		{
			Expect(Breathe(Air, false, Step, Settings.BreathSeconds, Settings.RecoverySeconds) == 0.f, "dry breath");
		}
		Expect(Air == 1.f, "recovery");

		float Depth = 2.f;
		float Velocity = 0.f;
		for (int I = 0; I < 18 * Hz; ++I)
		{
			const float Target = VerticalTarget(0.f, Depth, Settings);
			Velocity += ((Target - Velocity) * ResponseRate(Settings.Response, Step) - 1.5f * Velocity) * Step;
			Depth -= Velocity * Step;
		}
		Expect(std::abs(Depth + Settings.Freeboard) < 0.001f, "surface equilibrium");
		Expect(std::abs(Velocity) < 0.001f, "stable idle");
		Expect(VerticalTarget(1.f, Depth, Settings) < 0.01f, "no surface launch");
		Expect(VerticalTarget(-1.f, Depth, Settings) < -1.f, "dive");
		std::printf("%d Hz: damage %.6f, freeboard %.6f m, speed %.6f m/s\n", Hz, Damage, -Depth, Velocity);
	}

	float Air = 0.01f;
	Expect(std::abs(Breathe(Air, true, 0.25f, 16.f, 5.f) - 0.09f) < 0.00001f, "partial step");
	std::puts("PASS: actor water math");
}
