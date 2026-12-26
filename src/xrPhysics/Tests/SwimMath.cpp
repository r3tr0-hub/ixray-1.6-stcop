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

	Expect(Classify(true, true, false, 0.90f, 1.6f, State::Deep, true) == State::Surface, "classic waist");
	Expect(Classify(true, true, false, 0.82f, 1.6f, State::Surface, true) == State::Surface, "classic hysteresis");
	Expect(Classify(true, true, false, 0.79f, 1.6f, State::Surface, true) == State::Deep, "classic exit");
	const Parameters Settings = Parameters::SurfaceAssist();
	const Parameters Classic;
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
		Air = 1.f;
		Damage = 0.f;
		for (int I = 0; I < 24 * Hz; ++I)
		{
			Damage += Classic.Drowning * Breathe(Air, true, Step, Classic.BreathSeconds, Classic.RecoverySeconds);
		}
		Expect(Air == 0.f && std::abs(Damage - 0.20f) < 0.0004f, "classic breath and exhaustion");
		float Debt = Damage;
		float Repaid = 0.f;
		for (int I = 0; I < 9 * Hz; ++I)
		{
			Breathe(Air, false, Step, Classic.BreathSeconds, Classic.RecoverySeconds);
			Repaid += RecoverDrowning(Debt, 0.9f, Step, Classic.DrownRecovery);
		}
		Expect(std::abs(Repaid - Damage) < 0.0001f && Debt == 0.f && Air == 1.f, "recovery limited to drowning");
		Debt = 0.5f;
		Expect(RecoverDrowning(Debt, 0.f, 1.f, Classic.DrownRecovery) == 0.f && Debt == 0.f, "no banked healing");

		ActorWater::Velocity Motion{};
		for (int I = 0; I < Hz; ++I)
			Motion = Stroke(Motion, {1, 0, 0}, 0.5f, 3.f, Step, Classic);
		Expect(std::abs(Motion.X - 3.8f) < 0.002f && Motion.Y == 0.f, "steady forward stroke");
		const float ForwardSpeed = Motion.X;
		Motion = Stroke(Motion, {-1, 0, 0}, 0.5f, 3.f, Step, Classic);
		Expect(Motion.X > 0.f && Motion.X < ForwardSpeed, "no instantaneous reversal");
		for (int I = 0; I < Hz; ++I)
			Motion = Stroke(Motion, {-1, 0, 0}, 0.5f, 3.f, Step, Classic);
		Expect(std::abs(Motion.X + 3.8f) < 0.002f, "reverse stroke");
		for (int I = 0; I < Hz; ++I)
			Motion = Stroke(Motion, {}, 0.5f, 3.f, Step, Classic);
		Expect(std::abs(Motion.X) < 0.001f && std::abs(Motion.Y + Classic.IdleSink) < 0.001f, "idle drift");
		const float Sink = Motion.Y;
		Depth = 2.f;
		for (int I = 0; I < 4 * Hz; ++I)
		{
			Motion = Stroke(Motion, {0, 1, 0}, Depth, 3.f, Step, Classic);
			Depth -= Motion.Y * Step;
			Expect(std::isfinite(Depth) && Depth > -0.3f, "no surface launch");
		}
		Expect(std::abs(Depth + Classic.Freeboard) < 0.001f, "hold jump for surface");
		std::printf("%d Hz: classic forward %.4f, idle %.4f, freeboard %.4f, restored %.5f\n", Hz, ForwardSpeed, Sink, -Depth, Repaid);
		std::printf("%d Hz: damage %.6f, freeboard %.6f m, speed %.6f m/s\n", Hz, Damage, -Depth, Velocity);
	}

	float Air = 0.01f;
	Expect(std::abs(Breathe(Air, true, 0.25f, 16.f, 5.f) - 0.09f) < 0.00001f, "partial step");
	std::puts("PASS: actor water math");
}
