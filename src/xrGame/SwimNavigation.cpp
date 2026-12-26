#include "StdAfx.h"
#include "SwimNavigation.h"
#include "Level.h"
#include "level_graph.h"
#include "restricted_object.h"
#include "../xrPhysics/WaterPhysics.h"
#include <queue>

namespace NpcWater
{
	bool Active()
	{
		return WaterPhysics::Enabled() && IsGameTypeSingle();
	}

	// A zero multiplier excludes a node for walkers. Test the actual volume at
	// ankle height, never the projected surface over a dry floor or under a bridge.
	float WalkScale(const Fvector& Point)
	{
		const auto Fluid = WaterPhysics::Query(Fvector(Point.x, Point.y + 0.06f, Point.z));
		if (!Fluid.Wet)
		{
			return 1.f;
		}
		const float Depth = Fluid.Surface - Point.y;
		if (Depth >= 0.85f || Fluid.Damage > 0.f)
		{
			return 0.f;
		}
		return std::clamp(1.f - Depth * 0.6f, 0.5f, 1.f);
	}

	bool Traversable(const Fvector& From, const Fvector& To)
	{
		const float Distance = From.distance_to(To);
		Fvector Center;
		Center.lerp(From, To, 0.5f);
		if (!WaterPhysics::Intersects(Center, Distance * 0.5f + 0.08f))
		{
			return true;
		}
		const int Count = std::clamp(iCeil(Distance / 0.25f), 1, 4096);
		for (int I = 1; I <= Count; ++I)
		{
			Fvector Probe;
			Probe.lerp(From, To, float(I) / float(Count));
			if (WalkScale(Probe) == 0.f)
			{
				return false;
			}
		}
		return true;
	}

	// Reuse the stock search whenever its result is safe. Only paths that
	// actually cross a blocked segment need a second search. The existing
	// restrictor border is still applied, and the shared graph is never edited.
	bool CheckRoute(const ILevelGraph& Graph, xr_vector<u32>& Path, float MaxRange, u32 MaxIterations, u32 MaxNodes)
	{
		if (Path.empty() || !Active())
		{
			return true;
		}
		const u32 Start = Path.front();
		const u32 Goal = Path.back();
		const Fvector Destination = Graph.vertex_position(Goal);
		if (WalkScale(Destination) == 0.f)
		{
			Path.clear();
			return false;
		}
		bool Clear = true;
		for (size_t I = 1; I < Path.size(); ++I)
		{
			if (!Traversable(Graph.vertex_position(Path[I - 1]), Graph.vertex_position(Path[I])))
			{
				Clear = false;
				break;
			}
		}
		if (Clear)
		{
			return true;
		}
		Path.clear();
		struct Node
		{
			u32 Vertex;
			float Cost;
			float Score;
			bool operator<(const Node& Other) const { return Score > Other.Score; }
		};
		struct Link
		{
			u32 Parent;
			float Cost;
		};
		std::priority_queue<Node, xr_vector<Node>> Open;
		xr_hash_map<u32, Link> Visited;
		Open.push({Start, 0.f, 0.f});
		Visited.emplace(Start, Link{Start, 0.f});
		const u32 Limit = std::min(MaxNodes, 65536u);
		while (!Open.empty() && MaxIterations > 0)
		{
			--MaxIterations;
			const Node Current = Open.top();
			Open.pop();
			if (Current.Cost > Visited.at(Current.Vertex).Cost)
			{
				continue;
			}
			if (Current.Vertex == Goal)
			{
				for (u32 Id = Goal; Id != Start; Id = Visited.at(Id).Parent)
				{
					Path.push_back(Id);
				}
				Path.push_back(Start);
				std::reverse(Path.begin(), Path.end());
				return true;
			}
			const Fvector Here = Graph.vertex_position(Current.Vertex);
			for (u32 I = 0; I < 4; ++I)
			{
				const u32 Id = Graph.vertex(Current.Vertex)->link(I);
				if (!Graph.is_accessible(Id))
				{
					continue;
				}
				const auto It = Visited.find(Id);
				const float Cost = Current.Cost + Graph.header().cell_size();
				if ((It != Visited.end() && It->second.Cost <= Cost) || (It == Visited.end() && Visited.size() >= Limit))
				{
					continue;
				}
				const Fvector There = Graph.vertex_position(Id);
				const float Remaining = std::abs(There.x - Destination.x) + std::abs(There.z - Destination.z);
				if (Remaining > MaxRange || !Traversable(Here, There))
				{
					continue;
				}
				Visited[Id] = {Current.Vertex, Cost};
				Open.push({Id, Cost, Cost + Remaining});
			}
		}
		return false;
	}

	// A walker pushed into a pool may use existing AI links to reach the
	// nearest safe cell. No new links or out-of-graph destinations are created.
	u32 ShoreStep(const ILevelGraph& Graph, const CRestrictedObject& Restrictions, u32 Start)
	{
		if (!Graph.IsEditorNodeEnabled(Start))
		{
			return u32(-1);
		}
		if (WalkScale(Graph.vertex_position(Start)) > 0.f && Restrictions.accessible(Start))
		{
			return Start;
		}
		constexpr size_t Limit = 256;
		xr_vector<u32> Queue;
		xr_hash_map<u32, u32> FirstStep;
		Queue.push_back(Start);
		FirstStep.emplace(Start, Start);
		for (size_t J = 0; J < Queue.size() && Queue.size() < Limit; ++J)
		{
			const u32 Current = Queue[J];
			for (u32 I = 0; I < 4; ++I)
			{
				const u32 Id = Graph.vertex(Current)->link(I);
				if (!Graph.is_accessible(Id) || FirstStep.contains(Id) || !Restrictions.accessible(Id))
				{
					continue;
				}
				const u32 Next = Current == Start ? Id : FirstStep.at(Current);
				if (WalkScale(Graph.vertex_position(Id)) > 0.f)
				{
					return Next;
				}
				FirstStep.emplace(Id, Next);
				Queue.push_back(Id);
			}
		}
		return u32(-1);
	}
}
