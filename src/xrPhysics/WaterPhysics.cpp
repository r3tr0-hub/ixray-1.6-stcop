#include "StdAfx.h"
#include "WaterPhysics.h"
#include "IPHWorld.h"
#include "../Common/WaterIndex.h"
#include <atomic>
#include <shared_mutex>
#include <mutex>

namespace WaterPhysics
{
	class World
	{
	public:
		WaterVolumes::Index Index;
		MovingPlane Planes[4]{};
		double Height[4]{}; // Accumulate sub-ULP motion high above the level origin.
		u32 Slot[4]{}, Count = 0;
		std::shared_mutex Motion;
		std::atomic_bool Advancing{false};
		auto Snapshot()
		{
			std::shared_lock<std::shared_mutex> Hold(Motion, std::defer_lock);
			if (Count) Hold.lock();
			return Hold;
		}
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
		// The BVH encloses the highest possible level and stays immutable.
		for (u32 I=0; I<Data->Index.Volumes.size(); ++I)
		{
			const auto& V=Data->Index.Volumes[I];
			if (V.Travel<=0.f) continue;
			Data->Slot[Data->Count]=I;
			Data->Height[Data->Count]=V.Surface;
			auto& P=Data->Planes[Data->Count++];
			P={100001.f,100001.f,-100001.f,-100001.f,V.Surface,V.Surface,V.Surface,V.Rate,V.Id};
			for (auto A : V.Points)
			{
				P.MinX=std::min(P.MinX,A.X); P.MaxX=std::max(P.MaxX,A.X);
				P.MinZ=std::min(P.MinZ,A.Z); P.MaxZ=std::max(P.MaxZ,A.Z);
			}
		}
		Owner->WaterData = Data;
		Msg("* Water: loaded %u volumes from %s", u32(Data->Index.Volumes.size()), Relative.c_str());
	}

	bool Enabled()
	{
		return Current() != nullptr;
	}

	u32 MovingPlanes(MovingPlane* Output, u32 Capacity)
	{
		auto* W=Current();
		if (!Output || !W || !W->Count) return 0;
		auto Hold=W->Snapshot();
		const u32 N=std::min(W->Count,Capacity);
		std::copy_n(W->Planes,N,Output);
		return N;
	}

	static bool Move(u32 Id, float Surface, float Target, float Rate, bool Restore)
	{
		auto* W=Current();
		if (!W || !W->Count || !WaterVolumes::Finite(Target) || !WaterVolumes::Finite(Surface) ||
			!(Rate==0.f || WaterVolumes::InRange(Rate,0.001f,20.f))) return false;
		std::unique_lock Hold(W->Motion);
		for (u32 I=0; I<W->Count; ++I)
		{
			auto& P=W->Planes[I];
			if (P.Id!=Id) continue;
			auto& V=W->Index.Volumes[W->Slot[I]];
			if (!WaterVolumes::InRange(Target,P.BaseY-V.Travel,P.BaseY) ||
				(Restore && !WaterVolumes::InRange(Surface,P.BaseY-V.Travel,P.BaseY))) return false;
			P.Target=Target;
			P.Rate=Rate>0 ? Rate : V.Rate;
			if (Restore) W->Height[I]=V.Surface=P.Surface=Surface;
			W->Advancing.store(true);
			return true;
		}
		return false;
	}
	bool SetSurface(u32 Id, float Target, float Rate) { return Move(Id,0.f,Target,Rate,false); }
	bool RestoreMotion(u32 Id, float Surface, float Target, float Rate) { return Move(Id,Surface,Target,Rate,true); }

	void StepMotion(float Seconds)
	{
		auto* W=Current();
		if (!W || !W->Advancing.load() || !WaterVolumes::InRange(Seconds,0.000001f,1.f)) return;
		std::unique_lock Hold(W->Motion);
		bool More=false;
		for (u32 I=0; I<W->Count; ++I)
		{
			auto& P=W->Planes[I];
			double& Y=W->Height[I];
			const double Target=P.Target;
			if (Y==Target) continue;
			const double D=double(P.Rate)*Seconds;
			Y=Y<Target ? std::min(Y+D,Target) : std::max(Y-D,Target);
			P.Surface=static_cast<float>(Y);
			W->Index.Volumes[W->Slot[I]].Surface=P.Surface;
			More |= Y!=Target;
		}
		W->Advancing.store(More);
	}

	u32 Trace(const Fvector& A, const Fvector& B, WetSpan* Output, u32 Capacity)
	{
		auto* W=Current();
		if (!W || !Output || !Capacity) return 0;
		auto Hold=W->Snapshot();
		u32 N=0;
		W->Index.Trace(A.x,A.y,A.z,B.x,B.y,B.z,[&](float From,float To)
		{
			Output[N++]={From,To,From>0.f,To<1.f};
			return N<Capacity;
		});
		return N;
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
		auto Hold=Data->Snapshot();
		const auto* V = Data->Index.At(Point.x, Point.y, Point.z);
		return V ? Liquid(*V, V->Bottom, V->Surface, V->Surface - Point.y) : Sample{};
	}

	bool Intersects(const Fvector& Center, float Radius)
	{
		World* Data = Current();
		if (!Data) return false;
		auto Hold=Data->Snapshot();
		return Data->Index.Visit(Center.x, Center.y - Radius, Center.y + Radius, Center.z, Radius,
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
		auto Hold=Data->Snapshot();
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
		auto Hold=Data->Snapshot();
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

	void BodyEvent(const Fvector& Point, float Speed, float Volume, bool Entering, float ImpactScale)
	{
		if (World* Data = Current())
		{
			xrCriticalSectionGuard Guard(Data->Lock);
			if (Data->Events.size() < 128)
			{
				Data->Events.push_back({Point, Speed, Volume, Entering, false, ImpactScale});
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
			auto Hold=Data->Snapshot();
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
