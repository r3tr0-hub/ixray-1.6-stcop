#pragma once

#include "WaterDisplacement.h"

class CPHElement;
class IPhysicsShellHolder;

namespace WaterDisplacement
{
struct ElementSample
{
	CPHElement* Element = nullptr;
	Immersion State;
	float Footprint = 0.f;
	bool WasWet = false;
	float ImpactCooldown = 0.f;
};

// Owned by the shell. Allocated only when the spatial sphere reaches water.
// Retain per-link entry state, but never dereference last step's elements.
struct ShellState
{
	AppliedLoad SingleBodyLoad;
	u64 AppliedStep = 0;
	xr_vector<ElementSample> Bodies;
	xr_vector<Shape> Shapes;
	xr_vector<Shape> Overlap;
	Properties Options;
	const IPhysicsShellHolder* Owner = nullptr;
	Fvector LastSurface{};
	float LastSpeed = 0.f;
	float LastVolume = 0.f;
	float LastImpact = 1.f;
	float Cooldown = 0.f;
	float WakeCooldown = 0.f;
	bool Wet = false;

	void Transition(bool NowWet, float Step);
};
} // namespace WaterDisplacement
