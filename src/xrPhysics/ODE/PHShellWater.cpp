#include "StdAfx.h"
#include "PHDynamicData.h"
#include "Physics.h"
#include "IPhysicsShellHolder.h"
#include "PHShell.h"
#include "WaterForces.h"
#include "../WaterPhysics.h"
#include <chrono>

namespace WaterDisplacement
{
static Fvector ToEngine(Vector Value)
{
	Fvector Result;
	Result.set(Value.X, Value.Y, Value.Z);
	return Result;
}

static Vector FromEngine(const Fvector& Value)
{
	return {Value.x, Value.y, Value.z};
}

static void ReadOptions(Properties& Settings, const char* Section)
{
	if (!pSettings || !Section || !*Section || !pSettings->section_exist(Section))
	{
		return;
	}
	auto Read = [&](const char* Key, float& Value, float Limit)
	{
		if (pSettings->line_exist(Section, Key))
		{
			const float Override = pSettings->r_float(Section, Key);
			if (ValidFloat(Override))
			{
				Value = std::clamp(Override, 0.f, Limit);
			}
		}
	};
	Read("water_buoyancy", Settings.Buoyancy, 100.f);
	Read("water_displacement", Settings.Displacement, 100000.f);
	Read("water_permeability", Settings.Permeability, 1.f);
	Read("water_drag", Settings.Drag, 100.f);
	Read("water_angular_drag", Settings.AngularDrag, 100.f);
}

static bool GetShape(CODEGeom& GeometryObject, Vector Origin, Shape& Form)
{
	if (!GeometryObject.geometry_transform())
	{
		return false;
	}
	dGeomID Raw = GeometryObject.geometry_bt();
	if (!Raw)
	{
		return false;
	}
	const int Type = dGeomGetClass(Raw);
	if (Type == dBoxClass)
	{
		Form.Type = Geometry::Box;
		dVector3 Size;
		dGeomBoxGetLengths(Raw, Size);
		for (int I = 0; I < 3; ++I)
		{
			Form.Half[I] = Size[I] * 0.5f;
		}
	}
	else if (Type == dSphereClass)
	{
		Form.Type = Geometry::Sphere;
		Form.Half[0] = Form.Half[1] = Form.Half[2] = dGeomSphereGetRadius(Raw);
	}
	else if (Type == dCylinderClassUser)
	{
		Form.Type = Geometry::Cylinder;
		dReal Radius, Length;
		dGeomCylinderGetParams(Raw, &Radius, &Length);
		Form.Half[0] = Form.Half[2] = Radius;
		Form.Half[1] = Length * 0.5f;
	}
	else
	{
		return false;
	}
	Fmatrix Pose;
	GeometryObject.get_xform(Pose);
	Form.Center = FromEngine(Pose.c) - Origin;
	Form.Axis[0] = FromEngine(Pose.i);
	Form.Axis[1] = FromEngine(Pose.j);
	Form.Axis[2] = FromEngine(Pose.k);
	return Form.Prepare();
}

static void Integrate(ShellState& Cache, Immersion& State, const Shape& Form, Vector Origin)
{
	Cache.Overlap.clear();
	for (const Shape& Other : Cache.Shapes)
	{
		const float Distance = Other.Radius + Form.Radius;
		if ((Other.Center - Form.Center).LengthSquared() < Distance * Distance)
		{
			Cache.Overlap.push_back(Other);
		}
	}
	Cache.Shapes.push_back(Form);
	if (Cache.Overlap.empty() && !WaterPhysics::Intersects(ToEngine(Origin + Form.Center), Form.Radius))
	{
		State.Volume += Form.Volume;
		return;
	}

	WaterPhysics::Sample Layers[8];
	const bool Reuse = WaterPhysics::Uniform(ToEngine(Origin + Form.Center), Form.Radius, Layers[0]);
	auto Column = [&](Vector Point, float Low, float High, auto&& Accept)
	{
		const u32 Count = Reuse ? 1u : WaterPhysics::Column(ToEngine(Origin + Point), Origin.Y + Low, Origin.Y + High, Layers, 8);
		for (u32 I = 0; I < Count; ++I)
		{
			const auto& Layer = Layers[I];
			Accept(Layer.Bottom - Origin.Y, Layer.Surface - Origin.Y, Layer.Density, Layer.Drag, Layer.AngularDrag, FromEngine(Layer.Flow));
		}
	};
	VisitRods(Form, [&](const Rod& Line)
			  { VisitUnique(Line, std::span<const Shape>(Cache.Overlap.data(), Cache.Overlap.size()), [&](const Rod& Segment, float From, float To)
							{ State.Accumulate(Segment, From, To, Column); }); });
}

void ShellState::Transition(bool NowWet, float Step)
{
	Cooldown = std::max(0.f, Cooldown - Step);
	WakeCooldown = std::max(0.f, WakeCooldown - Step);
	if (Wet != NowWet)
	{
		Wet = NowWet;
		if (Cooldown == 0.f && LastSpeed > 0.2f)
		{
			WaterPhysics::BodyEvent(LastSurface, LastSpeed, LastVolume, NowWet, LastImpact);
			Cooldown = 0.18f;
		}
	}
}

static void UpdateShell(ShellState& Cache, const ELEMENT_STORAGE& Elements, Vector Origin, float Radius, float Step)
{
	Cache.Bodies.resize(Elements.size());
	Cache.AppliedStep = 0;
	Cache.Shapes.clear();
	const auto* Holder = Elements.front()->PhysicsRefObject();
	if (Cache.Owner != Holder)
	{
		Cache.Owner = Holder;
		Cache.Options = {};
		if (Holder)
		{
			ReadOptions(Cache.Options, Holder->ObjectNameSect());
			if (const char* Name = Holder->ObjectName(); Name && *Name)
			{
				const xr_string Section = xr_string("water_object_") + Name;
				ReadOptions(Cache.Options, Section.c_str());
			}
		}
	}

	float Volume = 0.f;
	float Wet = 0.f;
	u32 Slot = 0;
	for (CPHElement* Element : Elements)
	{
		auto& Entry = Cache.Bodies[Slot++];
		if (Entry.Element != Element)
			Entry = {};
		Entry.Element = Element;
		Entry.State = {};
		Entry.Footprint = 0.f;
		Entry.ImpactCooldown = std::max(0.f, Entry.ImpactCooldown - Step);
		if (!Element->CanDisplaceWater())
		{
			Entry.WasWet = false;
			continue;
		}
		const u16 Count = Element->numberOfGeoms();
		for (u16 I = 0; I < Count; ++I)
		{
			Shape Form{};
			CODEGeom* Actual = Element->geometry(I);
			if (Actual && GetShape(*Actual, Origin, Form))
			{
				const float Before = Entry.State.Volume;
				const float Submerged = Entry.State.Wet;
				Integrate(Cache, Entry.State, Form, Origin);
				if (Entry.State.Wet > Submerged)
				{
					const float Unique = std::clamp((Entry.State.Volume - Before) / Form.Volume, 0.f, 1.f);
					Entry.Footprint += Form.Footprint() * Unique;
				}
			}
		}
		Volume += Entry.State.Volume;
		Wet += Entry.State.Wet;
	}
	const float Scale = Cache.Options.Displacement > 0.f && Volume > 0.f ? Cache.Options.Displacement / Volume : 1.f;
	const float Gravity = inl_ph_world().Gravity();
	const float Threshold = Cache.Wet ? 0.00005f : 0.0005f;
	const bool NowWet = Volume > 0.f && Wet > Threshold * Volume;
	float Peak = -1.f;
	float SurfaceSpeed = 0.f;
	for (ElementSample& Entry : Cache.Bodies)
	{
		const Immersion& State = Entry.State;
		// Different links can hit the surface many ticks apart. Keep the
		// overall event for effects, but compute impact for each rigid body.
		const bool WetLink = State.Wet > State.Volume * (Entry.WasWet ? 0.00005f : 0.0005f);
		const bool Entering = WetLink && !Entry.WasWet && Entry.ImpactCooldown == 0.f;
		Entry.WasWet = WetLink;
		if (!(State.Wet > 0.f))
			continue;
		dBodyID Body = Entry.Element->get_body();
		if (!dBodyIsEnabled(Body))
		{
			continue;
		}
		if (Entering)
			Entry.ImpactCooldown = 0.18f;
		const float Mass = Body->mass.mass;
		const Vector Velocity = FromODE(dBodyGetLinearVel(Body));
		Response Result = Solve(State, Cache.Options, Scale, Mass, Velocity, Gravity, Step,
			FreeHeaveArea(Body, Entry.Footprint, Gravity));
		const float Impact = WaterDisplacement::Entry(Result, Velocity, Entry.Footprint, State.DisplacedMass / State.Wet,
			Mass, Step, Cache.Options.Drag, Entering);
		if (!Apply(Body, Result, Origin, Step, Elements.size() == 1 ? &Cache.SingleBodyLoad : nullptr))
		{
			continue;
		}

		if (Elements.size() == 1)
			Cache.AppliedStep = inl_ph_world().StepsNum();

		// Native sleep thresholds otherwise stop slow free drift of objects
		// whose density is very close to that of the surrounding liquid.
		const Vector Force = Result.Drag + Vector{0.f, Result.Lift, 0.f};
		const float NetAcceleration = (Force * (1.f / Mass) - Vector{0.f, Gravity, 0.f}).LengthSquared();
		const bool FreeDrift = dBodyGetNumJoints(Body) == 0 && (NetAcceleration > 1.e-5f || Velocity.LengthSquared() > 1.e-6f);
		Entry.Element->SetWaterDrive(FreeDrift);
		WaterPhysics::BodyDebug(ToEngine(FromODE(dBodyGetPosition(Body))), ToEngine(Origin + Result.Center), ToEngine(Force), Result.Fraction, State.Probes);

		const float Speed = std::sqrt((Velocity - Result.Flow).LengthSquared());
		if (Speed > Peak)
		{
			Peak = Speed;
			Cache.LastSpeed = Speed;
			Cache.LastImpact = Impact;
			Cache.LastVolume = Volume * Scale;
			Cache.LastSurface = ToEngine(Origin + State.Contact);
			const auto Medium = WaterPhysics::Query(Cache.LastSurface);
			SurfaceSpeed = 0.f;
			if (Medium.Wet)
			{
				Cache.LastSurface.y = Medium.Surface;
				if (std::abs(Medium.Surface - Origin.Y) <= Radius && Result.Fraction > 0.002f && Result.Fraction < 0.998f)
				{
					SurfaceSpeed = std::sqrt(Velocity.X * Velocity.X + Velocity.Z * Velocity.Z);
				}
			}
		}
	}
	Cache.Transition(NowWet, Step);
	if (Cache.Wet && Cache.Cooldown == 0.f && Cache.WakeCooldown == 0.f && SurfaceSpeed > 0.25f)
	{
		WaterPhysics::BodyWake(Cache.LastSurface, SurfaceSpeed, Cache.LastVolume);
		Cache.WakeCooldown = std::clamp(0.35f / SurfaceSpeed, 0.12f, 0.5f);
	}
}
} // namespace WaterDisplacement

// CPHWorld runs shell PhTune before CPHCapture::PhTune. A sleeping shell
// or a dry step may skip the solve; never replay a previous step's forces.
const WaterDisplacement::AppliedLoad* CPHShell::WaterLoad(const CPHElement* element) const
{
	if (!WaterState || !WaterState->AppliedStep || WaterState->AppliedStep != inl_ph_world().StepsNum() ||
		WaterState->Bodies.size() != 1 || WaterState->Bodies.front().Element != element)
		return nullptr;
	return &WaterState->SingleBodyLoad;
}

void CPHShell::TuneWater(float Step)
{
	if (elements.empty() || !WaterPhysics::Enabled())
	{
		WaterState.reset();
		return;
	}
	using Clock = std::chrono::steady_clock;
	const auto Start = Clock::now();
	const Fsphere& Bounds = SpatialComponent->sphere;
	if (WaterPhysics::Intersects(Bounds.P, Bounds.R))
	{
		if (!WaterState)
		{
			WaterState = xr_make_unique<WaterDisplacement::ShellState>();
		}
		WaterDisplacement::UpdateShell(*WaterState, elements, WaterDisplacement::FromEngine(Bounds.P), Bounds.R, Step);
	}
	else if (WaterState)
	{
		for (auto& Link : WaterState->Bodies)
		{
			Link.WasWet = false;
			Link.ImpactCooldown = std::max(0.f, Link.ImpactCooldown - Step);
		}
		WaterState->Transition(false, Step);
	}
	WaterPhysics::AddBodyTime(std::chrono::duration<float, std::milli>(Clock::now() - Start).count());
}

void CPHShell::WakeInWater(bool StartDisabled)
{
	if (!StartDisabled || !WaterPhysics::Enabled() || !WaterPhysics::Intersects(SpatialComponent->sphere.P, SpatialComponent->sphere.R))
	{
		return;
	}
	// A prop spawned asleep in a mapped volume needs a first solve. Do not
	// override a later explicit Disable(), a fixed joint, or a kinematic body.
	WaterDisplacement::ShellState Temporary;
	const WaterDisplacement::Vector Origin = WaterDisplacement::FromEngine(SpatialComponent->sphere.P);
	for (CPHElement* Element : elements)
	{
		if (!Element->CanDisplaceWater())
		{
			continue;
		}
		for (u16 I = 0; I < Element->numberOfGeoms(); ++I)
		{
			WaterDisplacement::Shape Form{};
			CODEGeom* Actual = Element->geometry(I);
			if (Actual && WaterDisplacement::GetShape(*Actual, Origin, Form))
			{
				WaterDisplacement::Immersion State;
				WaterDisplacement::Integrate(Temporary, State, Form, Origin);
				if (State.Wet > 0.f)
				{
					Enable();
					return;
				}
			}
		}
	}
}
