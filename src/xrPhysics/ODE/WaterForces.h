#pragma once

#include "WaterDisplacement.h"
#include "../../3rd-party/ode/include/ode/ode.h"
#include "../../3rd-party/ode/ode/src/objects.h"

namespace WaterDisplacement
{
inline Vector FromODE(const dReal* Point)
{
	return {Point[0], Point[1], Point[2]};
}

inline float FreeHeaveArea(dBodyID Body, float Area, float Gravity)
{
	// Ignore small numerical and air-resistance forces on a drifting body.
	return dBodyGetNumJoints(Body) == 0 && std::abs(dBodyGetForce(Body)[1]) < 0.01f * Gravity * Body->mass.mass ? Area : 0.f;
}

// A displacement moment is evaluated about a nearby reference point to retain
// precision on large levels. Only the final force application needs world space.
inline bool Apply(dBodyID Body, const Response& Result, Vector Origin, float Step, AppliedLoad* Applied = nullptr)
{
	if (Applied) *Applied = {};
	if (!Body || !dBodyIsEnabled(Body) || !dBodyGetGravityMode(Body) || !(Result.Fraction > 0.f) || !(Step > 0.f))
	{
		return false;
	}
	const Vector Point = Origin + Result.Center;
	const Vector Offset = Point - FromODE(dBodyGetPosition(Body));
	const Vector Omega = FromODE(dBodyGetAngularVel(Body));
	const Vector Moment = Offset.Cross({0.f, Result.Lift * Result.LiftLever, 0.f}) + Result.CurrentTorque;

	// Bound the angular impulse of a very light or thin object, without
	// suppressing righting torque on ordinary props or altering joint forces.
	dVector3 LocalMoment, LocalAccel;
	dBodyVectorFromWorld(Body, Moment.X, Moment.Y, Moment.Z, LocalMoment);
	dMULTIPLY0_331(LocalAccel, Body->invI, LocalMoment);
	const float Delta = Step * std::sqrt(FromODE(LocalAccel).LengthSquared());
	constexpr float MaxAngularStep = 2.f;
	const float Excess = Delta > MaxAngularStep ? 1.f - MaxAngularStep / Delta : 0.f;

	// I_world * omega keeps angular drag independent of the inertia tensor.
	dVector3 LocalOmega, LocalMomentum, Momentum;
	dBodyVectorFromWorld(Body, Omega.X, Omega.Y, Omega.Z, LocalOmega);
	dMULTIPLY0_331(LocalMomentum, Body->mass.I, LocalOmega);
	dBodyVectorToWorld(Body, LocalMomentum[0], LocalMomentum[1], LocalMomentum[2], Momentum);
	const Vector Torque = FromODE(Momentum) * -Result.AngularRate + Result.CurrentTorque - Moment * Excess;
	if (!Torque.Finite() || !Point.Finite() || !ValidFloat(Delta) || !Result.Drag.Finite() || !ValidFloat(Result.Lift))
	{
		return false;
	}
	const Vector At = Point - Offset * (1.f - Result.LiftLever);
	dBodyAddForceAtPos(Body, 0.f, Result.Lift, 0.f, At.X, At.Y, At.Z);
	dBodyAddForce(Body, Result.Drag.X, Result.Drag.Y, Result.Drag.Z);
	dBodyAddTorque(Body, Torque.X, Torque.Y, Torque.Z);
	if (Applied)
	{
		const Vector Lift{0.f, Result.Lift, 0.f};
		Applied->Force = Result.Drag + Lift;
		Applied->Torque = Torque + (At - FromODE(dBodyGetPosition(Body))).Cross(Lift);
	}
	return true;
}

// The grip supplies a reaction only to the water solver's own load. Leave
// collision constraints, gravity, explosions and other applied forces alone.
// Called only after the release/throw checks, so a freed body immediately
// receives its full buoyancy and drag, even on the release step.
inline void BalanceWaterLoad(dBodyID Body, const AppliedLoad& Applied)
{
	dBodyAddForce(Body, -Applied.Force.X, -Applied.Force.Y, -Applied.Force.Z);
	dBodyAddTorque(Body, -Applied.Torque.X, -Applied.Torque.Y, -Applied.Torque.Z);
}
} // namespace WaterDisplacement
