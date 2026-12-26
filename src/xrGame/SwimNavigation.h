#pragma once

class ILevelGraph;
class CRestrictedObject;

namespace NpcWater
{
	bool Active();
	float WalkScale(const Fvector& Point);
	bool Traversable(const Fvector& From, const Fvector& To);
	bool CheckRoute(const ILevelGraph& Graph, xr_vector<u32>& Path, float MaxRange, u32 MaxIterations, u32 MaxNodes);
	u32 ShoreStep(const ILevelGraph& Graph, const CRestrictedObject& Restrictions, u32 Start);
}
