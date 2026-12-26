#pragma once
#include "xrPhysics.h"

namespace WaterPhysics
{
	struct Sample
	{
		bool Wet = false;
		float Surface = 0, Bottom = 0, Depth = 0, Density = 0, Drag = 0, AngularDrag = 0, Damage = 0;
		Fvector Flow{};
		u32 Id = 0, VisualProfile = 0, SoundProfile = 0;
	};

	struct MovingPlane
	{
		float MinX, MinZ, MaxX, MaxZ, BaseY, Surface, Target, Rate;
		u32 Id;
	};
	struct WetSpan
	{
		float From, To; // normalized distances along the shot segment
		bool Entry, Exit;
	};
	XRPHYSICS_API u32 MovingPlanes(MovingPlane* Output, u32 Capacity);
	XRPHYSICS_API bool SetSurface(u32 Id, float Target, float Rate);
	XRPHYSICS_API bool RestoreMotion(u32 Id, float Surface, float Target, float Rate);
	XRPHYSICS_API void StepMotion(float Seconds);
	XRPHYSICS_API u32 Trace(const Fvector& A, const Fvector& B, WetSpan* Output, u32 Capacity);
	struct Event
	{
		Fvector Point;
		float Speed, Volume;
		bool Entering;
		bool Wake = false;
		float ImpactScale = 1.f;
	};
	struct Body
	{
		Fvector Center, BuoyancyCenter, Force;
		float Fraction;
		u32 Probes;
	};
	struct Edge
	{
		Fvector A, B;
		bool Dry;
	};
	struct Stats
	{
		u32 Bodies = 0, Probes = 0, Queries = 0, Volumes = 0;
		float Milliseconds = 0;
	};

	class World;
	XRPHYSICS_API void Load(const char* LevelName);
	XRPHYSICS_API bool Enabled();
	XRPHYSICS_API Sample Query(const Fvector& Point);
	XRPHYSICS_API bool Intersects(const Fvector& Center, float Radius);
	XRPHYSICS_API bool Uniform(const Fvector& Center, float Radius, Sample& Output);
	XRPHYSICS_API u32 Column(const Fvector& Point, float MinY, float MaxY, Sample* Output, u32 Capacity);
	XRPHYSICS_API void BodyEvent(const Fvector& Point, float Speed, float Volume, bool Entering, float ImpactScale = 1.f);
	XRPHYSICS_API void BodyWake(const Fvector& Point, float Speed, float Volume);
	XRPHYSICS_API void BodyDebug(const Fvector& Center, const Fvector& BuoyancyCenter, const Fvector& Force, float Fraction, u32 Probes);
	XRPHYSICS_API void ReadFrame(xr_vector<Event>& Events, xr_vector<Body>& Bodies, Stats& Counters, bool Debug);
	XRPHYSICS_API void GetEdges(const Fvector& Center, float Range, xr_vector<Edge>& Edges);
	XRPHYSICS_API void AddBodyTime(float Milliseconds);
}
