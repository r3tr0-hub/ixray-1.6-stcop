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

// A displacement moment is evaluated about a nearby reference point to retain
// precision on large levels. Only the final force application needs world space.
inline bool Apply(dBodyID Body, const Response& Result, Vector Origin, float Step)
{
	if (!Body || !dBodyIsEnabled(Body) || !dBodyGetGravityMode(Body) || !(Result.Fraction > 0.f) || !(Step > 0.f))
	{
		return false;
	}
	const Vector Point = Origin + Result.Center;
	const Vector Offset = Point - FromODE(dBodyGetPosition(Body));
	const Vector Omega = FromODE(dBodyGetAngularVel(Body));
	const Vector Moment = Offset.Cross({0.f, Result.Lift, 0.f}) + Result.CurrentTorque;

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
	dBodyAddForceAtPos(Body, 0.f, Result.Lift, 0.f, Point.X, Point.Y, Point.Z);
	dBodyAddForce(Body, Result.Drag.X, Result.Drag.Y, Result.Drag.Z);
	dBodyAddTorque(Body, Torque.X, Torque.Y, Torque.Z);
	return true;
}
} // namespace WaterDisplacement
