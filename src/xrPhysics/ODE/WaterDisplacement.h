#pragma once

// No game types here. The standalone tests use exactly the same integration as ODE.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <cmath>
#include <span>

namespace WaterDisplacement
{
// The engine uses fast floating-point optimizations in release builds.
inline bool ValidFloat(float Value)
{
	return (std::bit_cast<std::uint32_t>(Value) & 0x7f800000u) != 0x7f800000u;
}

struct Vector
{
	float X{}, Y{}, Z{};
	Vector operator+(Vector Other) const { return {X + Other.X, Y + Other.Y, Z + Other.Z}; }
	Vector operator-(Vector Other) const { return {X - Other.X, Y - Other.Y, Z - Other.Z}; }
	Vector operator*(float Value) const { return {X * Value, Y * Value, Z * Value}; }
	float Dot(Vector Other) const { return X * Other.X + Y * Other.Y + Z * Other.Z; }
	float LengthSquared() const { return Dot(*this); }
	Vector Cross(Vector Other) const { return {Y * Other.Z - Z * Other.Y, Z * Other.X - X * Other.Z, X * Other.Y - Y * Other.X}; }
	bool Finite() const { return ValidFloat(X) && ValidFloat(Y) && ValidFloat(Z); }
};

enum class Geometry
{
	Box,
	Sphere,
	Cylinder
};

struct Shape
{
	Geometry Type{};
	Vector Center;
	Vector Axis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
	float Half[3]{}; // Radii in X and Z, half-height in Y for a cylinder.
	float Volume = 0.f;
	float Radius = 0.f;

	// Vertical projection of a convex collision primitive on the water plane.
	float Footprint() const
	{
		constexpr float PiValue = 3.14159265359f;
		if (Type == Geometry::Sphere)
			return PiValue * Half[0] * Half[0];
		if (Type == Geometry::Cylinder)
		{
			const float Cosine = std::min(1.f, std::abs(Axis[1].Y));
			return PiValue * Half[0] * Half[0] * Cosine +
				4.f * Half[0] * Half[1] * std::sqrt(1.f - Cosine * Cosine);
		}
		return 4.f * (Half[1] * Half[2] * std::abs(Axis[0].Y) +
			Half[0] * Half[2] * std::abs(Axis[1].Y) + Half[0] * Half[1] * std::abs(Axis[2].Y));
	}

	bool Prepare()
	{
		constexpr float PiValue = 3.14159265359f;
		for (int I = 0; I < 3; ++I)
		{
			if (!ValidFloat(Half[I]) || !(Half[I] > 0.f && Half[I] < 10000.f) || !Axis[I].Finite() || std::abs(Axis[I].LengthSquared() - 1.f) > 0.01f)
			{
				return false;
			}
		}
		switch (Type)
		{
			case Geometry::Sphere:
				Radius = Half[0];
				Volume = (4.f / 3.f) * PiValue * Radius * Radius * Radius;
				break;
			case Geometry::Cylinder:
				Radius = std::sqrt(Half[0] * Half[0] + Half[1] * Half[1]);
				Volume = PiValue * Half[0] * Half[0] * (2.f * Half[1]);
				break;
			case Geometry::Box:
				Radius = std::sqrt(Half[0] * Half[0] + Half[1] * Half[1] + Half[2] * Half[2]);
				Volume = 8.f * Half[0] * Half[1] * Half[2];
				break;
		}
		return Center.Finite() && ValidFloat(Volume) && Volume > 0.f;
	}
};

struct Rod
{
	// Position = Center + Arm * T, -1 <= T <= 1. Arm always points upwards.
	Vector Center;
	Vector Arm;
	float Volume;
};

inline bool Slab(float Offset, float Slope, float Extent, float& From, float& To)
{
	if (std::abs(Slope) < 1.e-8f)
	{
		return std::abs(Offset) <= Extent;
	}
	const float A = (-Extent - Offset) / Slope;
	const float B = (Extent - Offset) / Slope;
	From = std::max(From, std::min(A, B));
	To = std::min(To, std::max(A, B));
	return To > From;
}

inline bool Clip(const Shape& Other, const Rod& Line, float& From, float& To)
{
	Vector Offset = Line.Center - Other.Center;
	Vector Slope = Line.Arm;
	if (Other.Type == Geometry::Box)
	{
		for (int I = 0; I < 3; ++I)
		{
			if (!Slab(Offset.Dot(Other.Axis[I]), Slope.Dot(Other.Axis[I]), Other.Half[I], From, To))
			{
				return false;
			}
		}
		return true;
	}
	if (Other.Type == Geometry::Cylinder)
	{
		const Vector Axis = Other.Axis[1];
		if (!Slab(Offset.Dot(Axis), Slope.Dot(Axis), Other.Half[1], From, To))
		{
			return false;
		}
		Offset = Offset - Axis * Offset.Dot(Axis);
		Slope = Slope - Axis * Slope.Dot(Axis);
	}
	const float A = Slope.LengthSquared();
	const float B = Offset.Dot(Slope);
	const float C = Offset.LengthSquared() - Other.Half[0] * Other.Half[0];
	if (A < 1.e-16f)
	{
		return C <= 0.f;
	}
	const float Discriminant = B * B - A * C;
	if (Discriminant <= 0.f)
	{
		return false;
	}
	const float Root = std::sqrt(Discriminant);
	From = std::max(From, (-B - Root) / A);
	To = std::min(To, (-B + Root) / A);
	return To > From;
}

// Remove the interval union covered by *any* preceding collision primitive of
// the same shell, including other linked bodies. No per-probe heap allocation.
template <typename Visitor>
void VisitUnique(const Rod& Line, std::span<const Shape> Previous, Visitor&& Visit)
{
	float Cursor = -1.f;
	while (Cursor < 1.f)
	{
		float First = 1.f;
		float Last = 1.f;
		for (const Shape& Other : Previous)
		{
			float From = Cursor;
			float To = 1.f;
			if (Clip(Other, Line, From, To) && From < First)
			{
				First = From;
				Last = To;
			}
		}
		if (Cursor < First)
		{
			Visit(Line, Cursor, First);
		}
		Cursor = Last;
	}
}

template <typename Visitor>
void VisitRods(const Shape& Form, Visitor&& Visit)
{
	constexpr int N = 6;
	constexpr Vector Up{0, 1, 0};
	if (Form.Type == Geometry::Box)
	{
		int Main = 0;
		for (int I = 1; I < 3; ++I)
		{
			if (std::abs(Form.Axis[I].Y) * Form.Half[I] > std::abs(Form.Axis[Main].Y) * Form.Half[Main])
			{
				Main = I;
			}
		}
		const int U = (Main + 1) % 3;
		const int V = (Main + 2) % 3;
		const Vector Arm = Form.Axis[Main] * std::copysign(Form.Half[Main], Form.Axis[Main].Y);
		for (int I = 0; I < N; ++I)
		{
			const Vector Center = Form.Center + Form.Axis[U] * (((2.f * I + 1.f) / N - 1.f) * Form.Half[U]);
			for (int J = 0; J < N; ++J)
			{
				Visit(Rod{Center + Form.Axis[V] * (((2.f * J + 1.f) / N - 1.f) * Form.Half[V]), Arm, Form.Volume / (N * N)});
			}
		}
		return;
	}

	const bool Sphere = Form.Type == Geometry::Sphere;
	const float R = Form.Half[0];
	const Vector Axis = Form.Axis[1];
	if (!Sphere && std::abs(Axis.Y) < 0.70710678f)
	{
		// Sideways cylinders: use vertical chords of the circular section.
		// Gauss-Chebyshev weights integrate the full disk area exactly.
		constexpr float Nodes[] = {-0.90096887f, -0.62348980f, -0.22252093f, 0.22252093f, 0.62348980f, 0.90096887f};
		const Vector Radial = (Up - Axis * Axis.Y) * (1.f / std::sqrt(1.f - Axis.Y * Axis.Y));
		const Vector Across = Axis.Cross(Radial);
		for (float Node : Nodes)
		{
			const float Weight = 2.f * (1.f - Node * Node) / (N + 1.f);
			const Vector Arm = Radial * (R * std::sqrt(1.f - Node * Node));
			const Vector Center = Form.Center + Across * (Node * R);
			for (int I = 0; I < N; ++I)
			{
				Visit(Rod{Center + Axis * (((2.f * I + 1.f) / N - 1.f) * Form.Half[1]), Arm, Form.Volume * Weight / N});
			}
		}
		return;
	}

	// Disk rings. Spheres are invariant to rotation. Weight each spherical ring
	// by its exact volume and use its area-averaged chord length.
	constexpr float C = 0.70710678118f;
	constexpr float Dx[] = {1, C, 0, -C, -1, -C, 0, C};
	constexpr float Dz[] = {0, C, 1, C, 0, -C, -1, -C};
	const Vector X = Sphere ? Vector{1, 0, 0} : Form.Axis[0];
	const Vector Z = Sphere ? Vector{0, 0, 1} : Form.Axis[2];
	const int Rings = Sphere ? N : 4;
	for (int I = 0; I < Rings; ++I)
	{
		const float A = float(I) / Rings;
		const float B = float(I + 1) / Rings;
		const float Weight = Sphere ? B * B * B - A * A * A : 1.f / Rings;
		const float Height = Sphere ? (2.f / 3.f) * Weight / (B * B - A * A) : 1.f;
		const float Distance = R * std::sqrt(Sphere ? 1.f - Height * Height : (A + B) * 0.5f);
		const Vector Arm = Sphere ? Up * (Height * R) : Axis * std::copysign(Form.Half[1], Axis.Y);
		for (int J = 0; J < 8; ++J)
		{
			Visit(Rod{Form.Center + (X * Dx[J] + Z * Dz[J]) * Distance, Arm, Form.Volume * Weight / 8.f});
		}
	}
}

struct Immersion
{
	float Volume{};
	float Wet{};
	float WaterplaneMass{}; // local slope of displaced mass, kg per metre
	float DisplacedMass{};
	float Drag{};
	float AngularDrag{};
	Vector Moment;
	Vector MassMoment;
	Vector FlowMoment;
	Vector ResistanceMoment;
	Vector FlowCouple;
	Vector Contact;
	float Dominant{};
	unsigned Probes{};

	// Columns are evaluated in shell-local translation, with world-aligned axes.
	// Each wet interval contributes its length and exact first moment on the rod.
	template <typename Column>
	void Accumulate(const Rod& Line, float From, float To, Column&& Read)
	{
		Volume += Line.Volume * (0.5f * (To - From));
		if (Line.Arm.Y <= 0.f)
		{
			return;
		}
		const float Horizontal = (To - From) * std::sqrt(Line.Arm.X * Line.Arm.X + Line.Arm.Z * Line.Arm.Z);
		const int Count = std::clamp(1 + int(Horizontal / 0.35f), 1, 6);
		for (int I = 0; I < Count; ++I)
		{
			const float Start = From + (To - From) * (float(I) / Count);
			const float End = From + (To - From) * (float(I + 1) / Count);
			const Vector Mid = Line.Center + Line.Arm * ((Start + End) * 0.5f);
			++Probes;
			Read(Mid, Line.Center.Y + Start * Line.Arm.Y, Line.Center.Y + End * Line.Arm.Y, [&](float Low, float High, float Density, float Linear, float Angular, Vector Flow)
				 {
					const float A = std::max(Start, (Low - Line.Center.Y) / Line.Arm.Y);
					const float B = std::min(End, (High - Line.Center.Y) / Line.Arm.Y);
					if (!ValidFloat(Low) || !ValidFloat(High) || B <= A || !ValidFloat(Density) || !(Density > 0.f) || !Flow.Finite() || !ValidFloat(Linear) || !ValidFloat(Angular))
					{
						return;
					}
					const float Part = Line.Volume * (0.5f * (B - A));
					// Only rods cut by the free surface contribute stiffness.
					// A fully submerged rod or the bottom of a pool does not.
					if (B < End - 0.00001f)
						WaterplaneMass += Density * Line.Volume / (2.f * Line.Arm.Y);
					const float Mass = Part * Density;
					const Vector Point = Line.Center + Line.Arm * ((A + B) * 0.5f);
					Wet += Part;
					DisplacedMass += Mass;
					Moment = Moment + Point * Part;
					MassMoment = MassMoment + Point * Mass;
					const float Resistance = std::max(0.f, Linear) * Mass;
					Drag += Resistance;
					AngularDrag += std::max(0.f, Angular) * Mass;
					FlowMoment = FlowMoment + Flow * Resistance;
					ResistanceMoment = ResistanceMoment + Point * Resistance;
					FlowCouple = FlowCouple + Point.Cross(Flow) * Resistance;
					if (Part > Dominant)
					{
						Contact = {Mid.X, Point.Y, Mid.Z};
						Dominant = Part;
					} });
		}
	}
};

struct Properties
{
	float Buoyancy = 1.f;
	float Displacement = 0.f;
	float Permeability = 0.f;
	float Drag = 1.f;
	float AngularDrag = 1.f;
};

// Only hydrodynamic loads applied by this solver, never the accumulated
// external ODE force/torque. Stored for one fixed step on single-body shells.
struct AppliedLoad
{
	Vector Force;
	Vector Torque;
};

struct Response
{
	Vector Center;
	Vector Drag;
	Vector Flow;
	Vector CurrentTorque;
	float Lift{};
	float LiftLever = 1.f;
	float AngularRate{};
	float Fraction{};
};

inline float Damping(float Rate, float Step)
{
	// Backward Euler. The drag impulse alone cannot reverse relative velocity.
	return Rate / (1.f + Rate * Step);
}

inline Response Solve(const Immersion& State, const Properties& Options, float VolumeScale, float Mass, Vector Velocity, float Gravity, float Step,
					  float FreeArea = 0.f)
{
	if (!(Mass > 0.f && Gravity > 0.f && Step > 0.f && State.Volume > 0.f && State.Wet > 0.f && State.DisplacedMass > 0.f) ||
		!ValidFloat(State.Volume) || !ValidFloat(State.Wet) || !ValidFloat(State.DisplacedMass) || !ValidFloat(VolumeScale) ||
		!ValidFloat(Mass) || !ValidFloat(Gravity) || !ValidFloat(Step) || !Velocity.Finite())
	{
		return {};
	}
	Response Out;
	Out.Fraction = std::min(1.f, State.Wet / State.Volume);
	Out.Center = State.MassMoment * (1.f / State.DisplacedMass);
	Out.Flow = State.Drag > 0.f ? State.FlowMoment * (1.f / State.Drag) : Vector{};
	const Vector Relative = Out.Flow - Velocity;
	const float Scale = VolumeScale / Mass;
	const float Ratio = State.DisplacedMass * Scale * Options.Buoyancy * (1.f - Options.Permeability);
	// Budget an impulse instead of clipping the lift at eight dry weights.
	// A light float can carry a much heavier load through the contact solver.
	// Leave room for 20:1 floats even at a 20 ms integration step.
	const float MaxDelta = 8.f;
	Out.Lift = Mass * std::clamp(Gravity * Ratio, 0.f, Gravity + MaxDelta / Step);
	const float Drag = State.Drag * Scale * Options.Drag * (1.f + 0.15f * std::sqrt(Relative.LengthSquared()));
	Out.Drag = Relative * (Mass * Damping(Drag, Step));
	Out.AngularRate = Damping(State.AngularDrag * Scale * Options.AngularDrag, Step);
	// Thin pontoons have a steep waterline spring. At large displacement
	// ratios the submerged fraction alone underestimates heave/roll damping.
	// Use a semi-implicit critical damping estimate, preserving the force
	// at rest and leaving advection in XZ unchanged.
	if (State.WaterplaneMass > 0.f && Ratio > 0.f && Ratio > 4.f * Out.Fraction)
	{
		const float W = std::sqrt(Gravity * State.WaterplaneMass * Ratio / State.DisplacedMass);
		const float H = std::min(W * Step, 1.f);
		const float Rate = H * (2.f - H) / Step;
		if (Options.Drag > 0.f && State.Drag > 0.f)
			Out.Drag.Y = Relative.Y * Mass * std::max(Rate, Damping(Drag, Step));
		if (Options.AngularDrag > 0.f && State.AngularDrag > 0.f)
			Out.AngularRate = std::max(Out.AngularRate, Rate);
	}
	// A light, unloaded pontoon can traverse its entire thickness in one
	// step. Integrate its heave with implicit drag and the slope of the
	// restoring force. Use the projected area even before the rods cross
	// the waterline. Do not remove the reaction required by a supported
	// load, a fixed joint, a hinge or a player standing on the deck.
	if (FreeArea > 0.f && Ratio > 6.f * Out.Fraction && Drag > 0.f)
	{
		const float Slope = Gravity * Ratio * std::max(FreeArea / State.Wet, State.WaterplaneMass / State.DisplacedMass);
		const float Resistance = Drag + Step * Slope;
		const float Gain = 1.f / (1.f + Step * Resistance);
		Out.Lift = Mass * Gravity + (Out.Lift - Mass * Gravity) * Gain;
		Out.Drag.Y = Relative.Y * (Mass * Damping(Resistance, Step));
		Out.LiftLever = 1.f / (1.f + Step * Step * Slope);
	}
	// Only the nonuniform part of the current can produce this torque.
	// Subtract its uniform component in the same local space used by the rods.
	Out.CurrentTorque = (State.FlowCouple - State.ResistanceMoment.Cross(Out.Flow)) *
		(VolumeScale * Options.Drag / (1.f + Drag * Step));
	if (!Out.Center.Finite() || !Out.Drag.Finite() || !Out.CurrentTorque.Finite() || !ValidFloat(Out.AngularRate) || !ValidFloat(Out.Lift))
	{
		return {};
	}
	return Out;
}

// Integrate a short contact pulse over its own duration, independent of
// the ODE tick. Dissipate only the velocity left after continuous drag.
inline float Entry(Response& Result, Vector Velocity, float Area, float Density, float Mass,
				   float Step, float DragScale, bool NewContact)
{
	const Vector Relative = Velocity - Result.Flow;
	if (!(Area > 0.f && Mass > 0.f && Density > 0.f && Step > 0.f) || !Relative.Finite())
		return 1.f;
	const float Normal = std::abs(Relative.Y);
	const float Speed = std::sqrt(Relative.LengthSquared());
	if (NewContact && Relative.Y < -0.5f && DragScale > 0.f)
	{
		constexpr float PulseTime = 0.010f;
		const float SweptMass = 0.5f * Density * Area * Normal * DragScale * PulseTime;
		const float Share = std::min(0.65f, SweptMass / (Mass + SweptMass));
		const float Tangent = Share * (0.15f + 0.35f * Normal / Speed);
		const Vector Remaining = Relative * (Mass / Step) + Result.Drag;
		if (ValidFloat(Share) && Remaining.Finite())
		{
			Result.Drag.Y -= std::min(0.f, Remaining.Y) * Share;
			Result.Drag.X -= Remaining.X * Tangent;
			Result.Drag.Z -= Remaining.Z * Tangent;
			const float SpinLoss = std::min(0.55f, Share * 0.80f);
			Result.AngularRate += std::max(0.f, 1.f / Step - Result.AngularRate) * SpinLoss;
		}
	}
	// Weak grazing splashes turn into short ripples. Compress the dynamic
	// range of A * v_normal^2 * mass before passing it on to visual effects.
	const float Incidence = Normal / std::max(0.1f, Speed);
	const float Energy = std::min(10000.f, Area * Normal * Normal * Mass);
	return std::clamp(0.32f + Incidence * 0.24f + 0.18f * std::sqrt(std::sqrt(Energy)), 0.32f, 2.4f);
}

// Physics may run several times between two camera samples. Smooth the
// derivative, not the target position. Clamp fast mouse turns and large
// changes in the permitted reach so they cannot launch a held body.
inline Vector HandVelocity(Vector Previous, Vector Travel, float Step)
{
	if (!(Step > 0.f) || !Travel.Finite() || !Previous.Finite())
		return {};
	const Vector Next = (Previous * 0.045f + Travel) * (1.f / (0.045f + Step));
	const float V2 = Next.LengthSquared();
	if (!ValidFloat(V2))
		return {};
	return V2 > 100.f ? Next * (10.f / std::sqrt(V2)) : Next;
}

// Implicit critically damped spring, acceleration in m/s^2. The prop remains
// an ordinary dynamic body with gravity, solid contacts and water forces.
inline Vector CarryAcceleration(Vector Error, Vector Velocity, float Gravity, float Step)
{
	if (!Error.Finite() || !Velocity.Finite() || !(Step > 0.f && Gravity > 0.f))
		return {};
	constexpr float K = 380.f, D = 39.f;
	const Vector Acceleration = (Error * K - Velocity * (D + K * Step)) * (1.f / (1.f + D * Step + K * Step * Step))
		+ Vector{0.f, Gravity, 0.f};
	const float Speed2 = Acceleration.LengthSquared();
	if (!ValidFloat(Speed2))
		return {};
	return Speed2 > 10000.f ? Acceleration * (100.f / std::sqrt(Speed2)) : Acceleration;
}
} // namespace WaterDisplacement
