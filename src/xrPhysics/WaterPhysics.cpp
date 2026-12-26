#include "StdAfx.h"
#include "WaterPhysics.h"
#include "IPHWorld.h"
#include "../Common/WaterIndex.h"
#include <atomic>

namespace WaterPhysics
{
	class World
	{
	public:
		WaterVolumes::Index Index;
		xrCriticalSection Lock;
		xr_vector<Event> Events;
		xr_vector<Body> Bodies;
		std::atomic<u32> Queries{0};
		std::atomic_bool Debug{false};
		u32 Processed = 0, Probes = 0;
		float Elapsed = 0;
	};

	void Release(World*& Data)
	{
		xr_delete(Data);
	}

	static World* Current()
	{
		IPHWorld* Owner = physics_world();
		return Owner ? Owner->WaterData : nullptr;
	}

	void Load(const char* LevelName)
	{
		IPHWorld* Owner = physics_world();
		if (!Owner || Owner->WaterData || !LevelName || !*LevelName)
		{
			return;
		}
#ifdef IXRAY_PHYSICS_BOX3D
		return;
#endif
		constexpr const char* Filename = "water_physics.ltx";
		if (FS.exist(_game_config_, Filename))
		{
			string_path Path{};
			FS.update_path(Path, _game_config_, Filename);
			const CInifile Config(Path);
			if (!Config.read_if_exists<bool>("water", "enabled", true))
			{
				return;
			}
		}

		const xr_string Relative = xr_string(LevelName) + "\\level.water";
		IReader* File = FS.r_open(_game_levels_, Relative.c_str());
		if (!File)
		{
			return;
		}
		xr_string Error;
		World* Data = new World();
		const bool Valid = WaterVolumes::Parse(static_cast<const char*>(File->pointer()), File->length(), Data->Index.Volumes, Error);
		FS.r_close(File);
		if (!Valid || Data->Index.Volumes.empty())
		{
			Msg("! Water: %s ignored: %s", Relative.c_str(), Valid ? "empty" : Error.c_str());
			Release(Data);
			return;
		}
		Data->Index.Build();
		Owner->WaterData = Data;
		Msg("* Water: loaded %u volumes from %s", u32(Data->Index.Volumes.size()), Relative.c_str());
	}

	bool Enabled()
	{
		return Current() != nullptr;
	}

	static Sample Liquid(const WaterVolumes::Volume& V, float Bottom, float Surface, float Depth)
	{
		return {true, Surface, Bottom, Depth, V.Density, V.Drag, V.AngularDrag, V.Damage,
			{V.FlowX, V.FlowY, V.FlowZ}, V.Id, V.VisualProfile, V.SoundProfile};
	}

	Sample Query(const Fvector& Point)
	{
		World* Data = Current();
		if (!Data)
		{
			return {};
		}
		if (Data->Debug.load(std::memory_order_relaxed))
		{
			Data->Queries.fetch_add(1, std::memory_order_relaxed);
		}
		const auto* V = Data->Index.At(Point.x, Point.y, Point.z);
		return V ? Liquid(*V, V->Bottom, V->Surface, V->Surface - Point.y) : Sample{};
	}

	bool Intersects(const Fvector& Center, float Radius)
	{
		World* Data = Current();
		return Data && Data->Index.Visit(Center.x, Center.y - Radius, Center.y + Radius, Center.z, Radius,
			[](const WaterVolumes::Volume& V) { return V.Density > 0; });
	}

	bool Uniform(const Fvector& Center, float Radius, Sample& Output)
	{
		World* Data = Current();
		if (!Data)
		{
			return false;
		}
		if (Data->Debug.load(std::memory_order_relaxed))
		{
			Data->Queries.fetch_add(1, std::memory_order_relaxed);
		}
		const auto* V = Data->Index.Uniform(Center.x, Center.y, Center.z, Radius);
		if (!V)
		{
			return false;
		}
		Output = Liquid(*V, V->Bottom, V->Surface, 0.f);
		return true;
	}

	u32 Column(const Fvector& Point, float MinY, float MaxY, Sample* Output, u32 Capacity)
	{
		World* Data = Current();
		if (!Data || !Output || !Capacity)
		{
			return 0;
		}
		if (Data->Debug.load(std::memory_order_relaxed))
		{
			Data->Queries.fetch_add(1, std::memory_order_relaxed);
		}
		u32 Count = 0;
		Data->Index.Column(Point.x, MinY, MaxY, Point.z, [&](const WaterVolumes::Volume& V, float Low, float High)
		{
			if (Count && Output[Count - 1].Id == V.Id && Output[Count - 1].Surface == Low)
			{
				Output[Count - 1].Surface = High;
			}
			else
			{
				if (Count == Capacity)
				{
					return false;
				}
				Output[Count++] = Liquid(V, Low, High, 0);
			}
			return true;
		});
		return Count;
	}

	void BodyEvent(const Fvector& Point, float Speed, float Volume, bool Entering)
	{
		if (World* Data = Current())
		{
			xrCriticalSectionGuard Guard(Data->Lock);
			if (Data->Events.size() < 128)
			{
				Data->Events.push_back({Point, Speed, Volume, Entering});
			}
		}
	}

	void BodyWake(const Fvector& Point, float Speed, float Volume)
	{
		if (World* Data = Current())
		{
			xrCriticalSectionGuard Guard(Data->Lock);
			if (Data->Events.size() < 48)
			{
				Data->Events.push_back({Point, Speed, Volume, false, true});
			}
		}
	}

	void BodyDebug(const Fvector& Center, const Fvector& BuoyancyCenter, const Fvector& Force, float Fraction, u32 Probes)
	{
		World* Data = Current();
		if (Data && Data->Debug.load(std::memory_order_relaxed))
		{
			xrCriticalSectionGuard Guard(Data->Lock);
			++Data->Processed;
			Data->Probes += Probes;
			if (Data->Bodies.size() < 512)
			{
				Data->Bodies.push_back({Center, BuoyancyCenter, Force, Fraction, Probes});
			}
		}
	}

	void AddBodyTime(float Milliseconds)
	{
		World* Data = Current();
		if (Data && Data->Debug.load(std::memory_order_relaxed))
		{
			xrCriticalSectionGuard Guard(Data->Lock);
			Data->Elapsed += Milliseconds;
		}
	}

	void ReadFrame(xr_vector<Event>& Events, xr_vector<Body>& Bodies, Stats& Counters, bool Debug)
	{
		Events.clear();
		Bodies.clear();
		Counters = {};
		if (World* Data = Current())
		{
			xrCriticalSectionGuard Guard(Data->Lock);
			Data->Debug.store(Debug, std::memory_order_relaxed);
			Data->Events.swap(Events);
			Data->Bodies.swap(Bodies);
			Counters = {Data->Processed, Data->Probes, Data->Queries.exchange(0), u32(Data->Index.Volumes.size()), Data->Elapsed};
			Data->Processed = Data->Probes = 0;
			Data->Elapsed = 0;
		}
	}

	void GetEdges(const Fvector& Center, float Range, xr_vector<Edge>& Edges)
	{
		Edges.clear();
		if (World* Data = Current())
		{
			Data->Index.Visit(Center.x, Center.y - Range, Center.y + Range, Center.z, Range, [&](const WaterVolumes::Volume& V)
			{
				auto A = V.Points.back();
				for (auto B : V.Points)
				{
					const bool Dry = V.Density == 0;
					Edges.push_back({{A.X, V.Surface, A.Z}, {B.X, V.Surface, B.Z}, Dry});
					Edges.push_back({{A.X, V.Bottom, A.Z}, {B.X, V.Bottom, B.Z}, Dry});
					Edges.push_back({{A.X, V.Bottom, A.Z}, {A.X, V.Surface, A.Z}, Dry});
					A = B;
				}
				return Edges.size() >= 8192;
			});
		}
	}
}
