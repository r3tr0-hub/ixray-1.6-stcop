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
	inline State Classify(bool Feet, bool Torso, bool Head, float SurfaceAboveFeet, float HeadHeight, State Previous,
		bool Classic = false)
	{
		if (!Torso)
		{
			return Head ? State::Deep : (Feet ? State::Wading : State::Dry);
		}
		const float Threshold = HeadHeight * (Classic ? (Swimming(Previous) ? 0.50f : 0.56f)
			: (Swimming(Previous) ? 0.62f : 0.72f));
		if (SurfaceAboveFeet < Threshold)
		{
			return State::Deep;
		}
		return Head ? State::Diving : State::Surface;
	}

	struct Parameters
	{
		float Speed = 3.8f;
		float VerticalSpeed = 3.8f;
		float Acceleration = 25.f;
		float Braking = 6.f;
		float Response = 0.22f;
		float Buoyancy = 0.30f;
		float Freeboard = 0.16f;
		float WadingPenalty = 0.24f;
		float WeightPenalty = 0.f;
		float FatiguePenalty = 0.f;
		float StaminaCost = 0.f;
		float BreathSeconds = 22.f;
		float RecoverySeconds = 8.f;
		float Drowning = 0.10f;
		float DrownRecovery = 0.05f;
		float IdleSink = 1.2f;
		float LedgeHeight = 0.5f;
		bool AirHud = true;
		bool Classic = true;
		bool AutoExit = true;

		static Parameters SurfaceAssist()
		{
			Parameters Value;
			Value.Classic = false;
			Value.AutoExit = false;
			Value.Speed = 2.8f;
			Value.VerticalSpeed = 2.1f;
			Value.Acceleration = 9.f;
			Value.WadingPenalty = 0.57f;
			Value.BreathSeconds = 16.f;
			Value.RecoverySeconds = 5.f;
			Value.Drowning = 0.12f;
			Value.DrownRecovery = 0.f;
			return Value;
		}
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

	// All velocities here are relative to the local current. Use the same
	// integrator in the standalone regression test and in the ODE character.
	struct Velocity
	{
		float X, Y, Z;
	};

	inline Velocity Stroke(Velocity Current, Velocity Input, float EyeDepth, float Drag,
		float Step, const Parameters& Settings)
	{
		const float Effort2 = Input.X * Input.X + Input.Y * Input.Y + Input.Z * Input.Z;
		const bool Idle = Effort2 < 0.0004f;
		// Inertia is retained through turns. Releasing the controls lets the
		// player settle towards the bottom, but a horizontal stroke holds depth.
		const float Resistance = std::max(0.f, Drag);
		const float Retain = std::exp(-(Resistance + (Idle ? Settings.Braking : 1.f)) * Step);
		if (Idle)
		{
			return {Current.X * Retain, Current.Y * Retain - Settings.IdleSink * (1.f - Retain), Current.Z * Retain};
		}
		Current.X *= Retain;
		Current.Y *= Retain;
		Current.Z *= Retain;
		float Vertical = Input.Y * Settings.VerticalSpeed;
		if (Vertical > 0.f)
		{
			// Stop the upward stroke while the capsule still occupies water.
			// Exiting over a ledge is a separate, clearance-tested impulse.
			Vertical = std::min(Vertical, std::max(-0.9f, (EyeDepth + Settings.Freeboard) * 5.f));
		}
		const float Dx = Input.X * Settings.Speed - Current.X;
		const float Dy = Vertical - Current.Y;
		const float Dz = Input.Z * Settings.Speed - Current.Z;
		const float Distance = std::sqrt(Dx * Dx + Dy * Dy + Dz * Dz);
		const float Gain = std::min(1.f, Settings.Acceleration * Step / std::max(0.00001f, Distance));
		return {Current.X + Dx * Gain, Current.Y + Dy * Gain, Current.Z + Dz * Gain};
	}

	// Repay only previous oxygen deprivation. Never reimburse toxicity,
	// gunfire or other damage, or keep credit once health is full.
	inline float RecoverDrowning(float& Debt, float Missing, float DryTime, float Rate)
	{
		Debt = std::clamp(Debt, 0.f, std::max(0.f, Missing));
		const float Amount = std::min(Debt, DryTime * Rate);
		Debt -= Amount;
		return Amount;
	}
}
