#pragma once

#include "SwimMath.h"
#include "WaterPhysics.h"

namespace ActorWater
{
	struct Command
	{
		Parameters Tuning;
		Fvector Direction;
		float HeadHeight = 1.55f;
		float LedgeRise = 0.f;
		Fvector DeckVelocity{0.f, 0.f, 0.f};
		float BreathSeconds = 16.f;
		bool Enabled = false;
		bool Wet = false;
	};

	struct Feedback
	{
		float Air = 1.f;
		float HealthLoss = 0.f;
		float DrowningLoss = 0.f;
		float BreathingTime = 0.f;
		float Effort = 0.f;
	};

	struct Immersion
	{
		State Mode = State::Dry;
		WaterPhysics::Sample Fluid{};
		float Depth = 0.f;
		bool HeadWet = false;
	};

	inline Immersion Inspect(const Fvector& Feet, float HeadHeight, State Previous, bool Classic)
	{
		const auto Probe = [&Feet](float Height)
		{
			return WaterPhysics::Query(Fvector(Feet.x, Feet.y + Height, Feet.z));
		};
		const auto Foot = Probe(0.03f);
		const auto Torso = Probe(HeadHeight * (Classic ? 0.495f : 0.53f));
		const auto Head = Probe(HeadHeight);
		Immersion Result;
		Result.Fluid = Torso.Wet ? Torso : (Head.Wet ? Head : Foot);
		Result.Depth = Result.Fluid.Wet ? std::max(0.f, Result.Fluid.Surface - Feet.y) : 0.f;
		Result.HeadWet = Head.Wet && Head.Depth > 0.f;
		// Debounce the camera-independent animation state but never the actual breath.
		const bool Diving = Result.HeadWet && (Previous == State::Diving || Head.Depth > 0.025f);
		Result.Mode = Classify(Foot.Wet, Torso.Wet, Diving, Result.Depth, HeadHeight, Previous, Classic);
		return Result;
	}
}
