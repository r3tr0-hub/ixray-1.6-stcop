#pragma once

#include <algorithm>
#include <cmath>

namespace ActorWater
{
	enum class State
	{
		Dry,
		Wading,
		Deep,
		Surface,
		Diving,
		Exit
	};

	inline bool Swimming(State Value)
	{
		return Value == State::Surface || Value == State::Diving;
	}

	// Physical membership is evaluated separately for each probe. Height alone
	// must never let a character swim in a tunnel below an unrelated pool.
	inline State Classify(bool Feet, bool Torso, bool Head, float SurfaceAboveFeet, float HeadHeight, State Previous)
	{
		if (!Torso)
		{
			return Head ? State::Deep : (Feet ? State::Wading : State::Dry);
		}
		float Threshold = HeadHeight * (Swimming(Previous) ? 0.62f : 0.72f);
		if (SurfaceAboveFeet < Threshold)
		{
			return State::Deep;
		}
		return Head ? State::Diving : State::Surface;
	}

	struct Parameters
	{
		float Speed = 2.8f;
		float VerticalSpeed = 2.1f;
		float Acceleration = 9.f;
		float Braking = 6.f;
		float Response = 0.22f;
		float Buoyancy = 0.30f;
		float Freeboard = 0.16f;
		float WadingPenalty = 0.57f;
		float WeightPenalty = 0.f;
		float FatiguePenalty = 0.f;
		float StaminaCost = 0.f;
		float BreathSeconds = 16.f;
		float RecoverySeconds = 5.f;
		float Drowning = 0.12f;
		float LedgeHeight = 0.5f;
		bool AirHud = true;
	};

	// Only the oxygen-free portion of a step counts as drowning time.
	inline float Breathe(float& Air, bool Submerged, float Step, float CapacitySeconds, float RecoverySeconds)
	{
		if (!Submerged)
		{
			Air = std::min(1.f, Air + Step / RecoverySeconds);
			return 0.f;
		}
		const float Available = Air * CapacitySeconds;
		Air = std::max(0.f, Air - Step / CapacitySeconds);
		return std::max(0.f, Step - Available);
	}

	inline float VerticalTarget(float Input, float EyeDepth, const Parameters& Settings)
	{
		if (Input < -0.02f)
		{
			return Input * Settings.VerticalSpeed;
		}
		// Fade upward strokes near the surface. Holding jump should not project
		// the capsule out of the water once the breathing point clears it.
		const float Maximum = std::max(Settings.Buoyancy, Input * Settings.VerticalSpeed);
		const float Offset = EyeDepth + Settings.Freeboard;
		return std::clamp(Offset * 2.4f, -0.8f, Maximum);
	}

	inline float ResponseRate(float TimeConstant, float Step)
	{
		return -std::expm1(-Step / TimeConstant) / Step;
	}
}
