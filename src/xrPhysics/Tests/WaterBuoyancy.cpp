// Standalone test of the production displacement solver and ODE force bridge.
// Link to the repository's ODE target with dSINGLE and C++20 or newer.
#include "../ODE/WaterForces.h"
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

using u32 = std::uint32_t;
using xr_string = std::string;
template <typename T>
using xr_vector = std::vector<T>;
#include "../../Common/WaterIndex.h"

namespace
{
using namespace WaterDisplacement;
constexpr float Gravity = 19.62f;

void Require(bool Pass, const char* What)
{
	if (!Pass)
	{
		std::fprintf(stderr, "FAIL %s\n", What);
		std::exit(1);
	}
}

Shape Make(Geometry Type, float X, float Y, float Z)
{
	Shape Form{};
	Form.Type = Type;
	Form.Half[0] = X;
	Form.Half[1] = Y;
	Form.Half[2] = Z;
	Require(Form.Prepare(), "shape");
	return Form;
}

template <typename Reader>
Immersion Measure(const Shape& Form, Reader&& Column, std::span<const Shape> Previous = {})
{
	Immersion State;
	VisitRods(Form, [&](const Rod& Line)
			  { VisitUnique(Line, Previous, [&](const Rod& Segment, float A, float B)
							{ State.Accumulate(Segment, A, B, Column); }); });
	return State;
}

struct Pool
{
	float Surface = 0.f;
	Vector Current{};
	void operator()(Vector, float Low, float High, auto&& Accept) const
	{
		if (Low < Surface && High > -50.f)
		{
			Accept(-50.f, Surface, 1000.f, 3.f, 2.f, Current);
		}
	}
};

void GeometryTests()
{
	const Shape Cube = Make(Geometry::Box, 0.5f, 0.5f, 0.5f);
	const Shape Ball = Make(Geometry::Sphere, 1, 1, 1);
	Shape Barrel = Make(Geometry::Cylinder, 1, 0.5f, 1);
	const auto Half = Measure(Cube, Pool{});
	Require(std::abs(Half.Wet - 0.5f) < 1.e-5f && std::abs(Half.Moment.Y / Half.Wet + 0.25f) < 1.e-5f, "half immersion and moment");
	Require(std::abs(Measure(Cube, Pool{-0.499f}).Wet - 0.001f) < 1.e-6f, "1 mm of water");
	Require(Measure(Cube, Pool{-2.f}).Wet == 0.f, "dry body");
	Require(Measure(Cube, Pool{1.f}, std::span(&Cube, 1)).Volume < 1.e-6f, "coincident shell shapes");
	Shape Copy = Cube;
	Copy.Center.X = 0.5f;
	Require(std::abs(Measure(Copy, Pool{1.f}, std::span(&Cube, 1)).Volume - 0.5f) < 1.e-5f, "overlapping shell shapes");
	Require(Measure(Ball, Pool{2.f}, std::span(&Ball, 1)).Volume < 1.e-5f, "coincident spheres");
	Require(Measure(Barrel, Pool{2.f}, std::span(&Barrel, 1)).Volume < 1.e-5f, "coincident cylinders");
	Barrel.Axis[0] = {0, 1, 0};
	Barrel.Axis[1] = {-1, 0, 0};
	float SphereError = 0.f;
	float CylinderError = 0.f;
	float BoxError = 0.f;
	for (int I = -100; I <= 100; ++I)
	{
		const float H = I * 0.01f;
		const float BallTarget = (1.f + H) * (1.f + H) * (2.f - H) / 4.f;
		const float CylinderTarget = (std::acos(-H) + H * std::sqrt(1.f - H * H)) / 3.14159265359f;
		SphereError = std::max(SphereError, std::abs(Measure(Ball, Pool{H}).Wet / Ball.Volume - BallTarget));
		CylinderError = std::max(CylinderError, std::abs(Measure(Barrel, Pool{H}).Wet / Barrel.Volume - CylinderTarget));
		BoxError = std::max(BoxError, std::abs(Measure(Cube, Pool{H}).Wet - std::clamp(H + 0.5f, 0.f, 1.f)));
	}
	std::printf("Max absolute fraction errors over 201 planes: box %.7f, sphere %.7f, horizontal cylinder %.7f\n", BoxError, SphereError, CylinderError);
	Require(BoxError < 1.e-5f && SphereError < 0.006f && CylinderError < 0.015f, "volume estimates");
	const auto Layers = Measure(Cube, [](Vector, float, float, auto&& Accept)
								{
		Accept(-0.5f, -0.25f, 1200.f, 3.f, 2.f, Vector{});
		Accept(0.25f, 0.5f, 800.f, 3.f, 2.f, Vector{}); });
	Require(std::abs(Layers.Wet - 0.5f) < 1.e-5f && std::abs(Layers.DisplacedMass - 500.f) < 0.01f, "dry tunnel and stacked water");
	Require(std::abs(Layers.MassMoment.Y / Layers.DisplacedMass + 0.075f) < 1.e-5f, "density-weighted moment");
	const auto OneSide = Measure(Cube, [](Vector Point, float, float, auto&& Accept)
								 {
		if (Point.X < 0.f)
		{
			Accept(-1.f, 1.f, 1000.f, 3.f, 2.f, Vector{});
		} });
	Require(std::abs(OneSide.MassMoment.X / OneSide.DisplacedMass + 0.25f) < 1.e-5f, "shoreline center of buoyancy");
	Properties Permeable;
	Permeable.Permeability = 0.6f;
	const auto Base = Solve(Half, Permeable, 1.f, 500.f, {}, Gravity, 0.01f);
	Require(std::abs(Base.Lift - 200.f * Gravity) < 0.1f, "permeability");
	const auto Invalid = Solve(Half, {}, 1.f, std::numeric_limits<float>::quiet_NaN(), {}, Gravity, 0.01f);
	Require(Invalid.Fraction == 0.f && Invalid.Lift == 0.f, "nan rejection");
	const auto Impact = Solve(Half, {}, 1.f, 1.f, {0, -180.f, 0}, Gravity, 0.05f);
	Require(Impact.Drag.Y > 0.f && Impact.Drag.Y * 0.05f <= 180.f && Impact.Lift <= 8.f * Gravity, "bounded impact");
}

Response ApplyShape(dBodyID Body, Shape& Form, float Mass, float Dt, Vector Flow)
{
	const Vector Origin = FromODE(dBodyGetPosition(Body));
	const dReal* Rotation = dBodyGetRotation(Body);
	for (int I = 0; I < 3; ++I)
	{
		Form.Axis[I] = {Rotation[I], Rotation[4 + I], Rotation[8 + I]};
	}
	const Immersion State = Measure(Form, Pool{-Origin.Y, Flow});
	const Response Result = Solve(State, {}, 1.f, Mass, FromODE(dBodyGetLinearVel(Body)), Gravity, Dt);
	Apply(Body, Result, Origin, Dt);
	return Result;
}

struct Scene
{
	dWorldID World = dWorldCreate();
	dBodyID Body = dBodyCreate(World);
	Shape Form;
	float Mass;
	Scene(Shape Form, float Mass, float InitialY)
		: Form(Form), Mass(Mass)
	{
		dWorldSetGravity(World, 0.f, -Gravity, 0.f);
		dMass Tensor;
		if (Form.Type == Geometry::Cylinder)
		{
			dMassSetCylinder(&Tensor, 1.f, 2, Form.Half[0], 2.f * Form.Half[1]);
		}
		else
		{
			dMassSetBox(&Tensor, 1.f, 2.f * Form.Half[0], 2.f * Form.Half[1], 2.f * Form.Half[2]);
		}
		dMassAdjust(&Tensor, Mass);
		dBodySetMass(Body, &Tensor);
		dBodySetPosition(Body, 0.f, InitialY, 0.f);
	}
	~Scene() { dWorldDestroy(World); }

	Response Step(float Dt, Vector Flow = {}, float Load = 0.f)
	{
		const Response Result = ApplyShape(Body, Form, Mass, Dt, Flow);
		if (Load > 0.f)
		{
			dBodyAddForceAtRelPos(Body, 0.f, -Load * Gravity, 0.f, 0.5f, 0.f, 0.f);
		}
		dWorldStep(World, Dt);
		Require(FromODE(dBodyGetPosition(Body)).Finite() && FromODE(dBodyGetAngularVel(Body)).Finite(), "ODE nan");
		return Result;
	}
};

void EntryAndCarryTests()
{
	Shape Board = Make(Geometry::Box, 1.f, 0.05f, 0.3f);
	const float Area = Board.Footprint();
	Board.Axis[0] = {0, 1, 0};
	Board.Axis[1] = {-1, 0, 0};
	const float Edge = Board.Footprint();
	Require(Area > Edge * 19.f, "broadside area vs edge");
	Response Flat, Upright, Across, Staying;
	const float Big = Entry(Flat, {0, -6, 0}, Area, 1000, 55, 0.01f, 1.f, true);
	const float Small = Entry(Upright, {0, -6, 0}, Edge, 1000, 55, 0.01f, 1.f, true);
	const float Graze = Entry(Across, {6, 0, 0}, Area, 1000, 55, 0.01f, 1.f, true);
	Entry(Staying, {0, -6, 0}, Area, 1000, 55, 0.01f, 1.f, false);
	Require(Big > Small && Small > Graze && Flat.Drag.Y > Upright.Drag.Y && Upright.Drag.Y > 0.f &&
		Flat.Drag.Y * 0.01f < 55.f * 6.f && !Across.Drag.Y && !Staying.Drag.Y, "single pressure impulse");
	std::printf("Water entry: flat/edge/grazing scale %.4f %.4f %.4f, added normal impulse %.3f %.3f Ns\n",
		Big, Small, Graze, Flat.Drag.Y * 0.01f, Upright.Drag.Y * 0.01f);

	const auto Cube = Make(Geometry::Box, 0.5f, 0.5f, 0.5f);
	const auto Shear = Measure(Cube, [](Vector Point, float, float, auto&& Accept)
	{
		Accept(-1, 1, 1000.f, 3.f, 2.f, Vector{0.f, 0.f, Point.X > 0.f ? 1.f : -1.f});
	});
	const Response Twist = Solve(Shear, {}, 1.f, 1000.f, {}, Gravity, 0.01f);
	const Response Still = Solve(Measure(Cube, Pool{1.f, {1, 0, 0}}), {}, 1.f, 1000.f, {}, Gravity, 0.01f);
	Require(Twist.CurrentTorque.Y < -500.f && Twist.Flow.LengthSquared() < 0.001f &&
		Still.CurrentTorque.LengthSquared() < 0.001f, "nonuniform flow couple only");
	std::printf("Counterflow torque %.3f Nm\n", Twist.CurrentTorque.Y);

	for (float Dt : {0.005f, 0.01f, 0.02f})
	{
		Scene Case(Make(Geometry::Box, 0.22f, 0.1f, 0.125f), 15.f, 0.3f);
		for (int I = 0; I < int(2.f / Dt); ++I)
		{
			const Vector F = CarryAcceleration(Vector{0, -1.5f, 0} - FromODE(dBodyGetPosition(Case.Body)),
				FromODE(dBodyGetLinearVel(Case.Body)), Gravity, Dt) * Case.Mass;
			Require(F.LengthSquared() <= 1501.f * 1501.f, "carry bounded acceleration");
			dBodyAddForce(Case.Body, F.X, F.Y, F.Z);
			Case.Step(Dt);
		}
		const float Held = dBodyGetPosition(Case.Body)[1];
		Response Released;
		for (int I = 0; I < int(8.f / Dt); ++I)
			Released = Case.Step(Dt);
		std::printf("Carry %.3f s, held center y=%.4f, released fraction %.6f\n", Dt, Held, Released.Fraction);
		Require(Held < -1.25f && Held > -1.6f && std::abs(Released.Fraction - 15.f / 22.f) < 0.002f,
			"submerged carry and buoyant recovery");
	}
}

void MotionTests()
{
	const Shape Box = Make(Geometry::Box, 0.5f, 0.5f, 0.5f);
	for (float Dt : {0.005f, 0.01f, 0.02f})
	{
		Scene Wood(Box, 450.f, 3.f);
		dBodySetLinearVel(Wood.Body, 0.f, -12.f, 0.f);
		Response Result;
		for (int I = 0; I < int(12.f / Dt); ++I)
		{
			Result = Wood.Step(Dt);
		}
		std::printf("ODE %.3f s, 450 kg box, immersed %.6f, target 0.450000\n", Dt, Result.Fraction);
		Require(std::abs(Result.Fraction - 0.45f) < 0.001f, "wood equilibrium");
		dBodySetPosition(Wood.Body, 0.f, -3.f, 0.f);
		for (int I = 0; I < int(12.f / Dt); ++I)
		{
			Result = Wood.Step(Dt, {1, 0, 0});
		}
		Require(std::abs(Result.Fraction - 0.45f) < 0.001f && std::abs(dBodyGetLinearVel(Wood.Body)[0] - 1.f) < 0.002f, "recovery and current");
		dBodySetPosition(Wood.Body, 0.f, 3.f, 0.f);
		dBodySetLinearVel(Wood.Body, 0.f, 0.f, 0.f);
		Require(Wood.Step(Dt).Fraction == 0.f && std::abs(dBodyGetLinearVel(Wood.Body)[1] + Gravity * Dt) < 1.e-5f, "dry gravity restored");
	}
	Scene Steel(Box, 7800.f, -2.f);
	Scene Neutral(Box, 1001.f, -2.f);
	for (int I = 0; I < 100; ++I)
	{
		Steel.Step(0.01f);
		Neutral.Step(0.01f);
	}
	std::printf("ODE after 1 s: steel vy %.6f, nearly neutral vy %.6f\n", dBodyGetLinearVel(Steel.Body)[1], dBodyGetLinearVel(Neutral.Body)[1]);
	Require(dBodyGetLinearVel(Steel.Body)[1] < -4.f && dBodyGetLinearVel(Neutral.Body)[1] < 0.f && dBodyGetLinearVel(Neutral.Body)[1] > -0.01f, "density sorting");
	const auto Drum = Make(Geometry::Cylinder, 0.3f, 0.45f, 0.3f);
	Scene Hollow(Drum, 30.f, -2.f);
	dMatrix3 Roll;
	dRFromAxisAndAngle(Roll, 0, 0, 1, 1.57f);
	dBodySetRotation(Hollow.Body, Roll);
	dBodySetAngularVel(Hollow.Body, 0, 2, 0);
	Response Result;
	for (int I = 0; I < 2000; ++I)
	{
		Result = Hollow.Step(0.01f);
	}
	const float Target = 30.f / (1000.f * Drum.Volume);
	std::printf("ODE empty barrel fraction %.6f, target %.6f\n", Result.Fraction, Target);
	Require(std::abs(Result.Fraction - Target) < 0.003f, "hollow drum");
	Scene Board(Make(Geometry::Box, 1.f, 0.05f, 0.3f), 55.f, 0.f);
	for (int I = 0; I < 500; ++I)
	{
		Board.Step(0.01f, {}, 10.f);
	}
	const float Slope = Board.Form.Axis[0].Y;
	for (int I = 0; I < 600; ++I)
	{
		Board.Step(0.01f);
	}
	std::printf("ODE plank slope loaded %.6f, unloaded %.6f\n", Slope, Board.Form.Axis[0].Y);
	Require(Slope < -0.003f && std::abs(Board.Form.Axis[0].Y) < 0.001f, "off-center load and righting");
	dBodyDisable(Board.Body);
	Require(!Apply(Board.Body, Result, {}, 0.01f) && !dBodyIsEnabled(Board.Body), "sleep retention");
}

void LinkedTest()
{
	const Shape Box = Make(Geometry::Box, 0.25f, 0.25f, 0.25f);
	Scene Left(Box, 50.f, -1.5f);
	Shape Other = Box;
	dBodyID Right = dBodyCreate(Left.World);
	dBodySetMass(Right, &Left.Body->mass);
	dBodySetPosition(Right, 1.f, -1.5f, 0.f);
	dJointID Joint = dJointCreateFixed(Left.World, nullptr);
	dJointAttach(Joint, Left.Body, Right);
	dJointSetFixed(Joint);
	Response A, B;
	for (int I = 0; I < 1000; ++I)
	{
		B = ApplyShape(Right, Other, 50.f, 0.01f, {0.5f, 0.f, 0.f});
		A = Left.Step(0.01f, {0.5f, 0.f, 0.f});
	}
	const Vector Delta = FromODE(dBodyGetPosition(Right)) - FromODE(dBodyGetPosition(Left.Body));
	std::printf("ODE fixed pair fractions %.6f %.6f, separation %.6f m\n", A.Fraction, B.Fraction, std::sqrt(Delta.LengthSquared()));
	Require(std::abs(A.Fraction - 0.4f) < 0.002f && std::abs(B.Fraction - 0.4f) < 0.002f, "linked equilibrium");
	Require(std::abs(Delta.LengthSquared() - 1.f) < 0.001f && dBodyGetPosition(Right)[0] > 4.f, "joint and shared current");
	dJointDestroy(Joint);
}

void FloorContactTest()
{
	Scene Steel(Make(Geometry::Box, 0.25f, 0.25f, 0.25f), 975.f, 1.f);
	dGeomID Floor = dCreatePlane(nullptr, 0.f, 1.f, 0.f, -4.f);
	dGeomID Solid = dCreateBox(nullptr, 0.5f, 0.5f, 0.5f);
	dGeomSetBody(Solid, Steel.Body);
	for (int I = 0; I < 500; ++I)
	{
		dContact Contacts[8] = {};
		dJointID Joints[8] = {};
		const int Count = dCollide(Solid, Floor, 8, &Contacts[0].geom, sizeof(dContact));
		for (int J = 0; J < Count; ++J)
		{
			// Match the game's Coulomb friction pyramid. Approx0 interprets
			// mu as a fixed force cap rather than a friction coefficient.
			Contacts[J].surface.mode = dContactApprox1;
			Contacts[J].surface.mu = 0.8f;
			Joints[J] = dJointCreateContact(Steel.World, nullptr, &Contacts[J]);
			dJointAttach(Joints[J], Steel.Body, nullptr);
		}
		Steel.Step(0.01f);
		// The engine's contact groups rely on PHIsland to unlink contacts.
		// These contacts belong to a standalone ODE world, so unlink individually.
		for (int J = Count; J > 0; --J)
		{
			dJointDestroy(Joints[J - 1]);
		}
	}
	const float Height = dBodyGetPosition(Steel.Body)[1];
	std::printf("ODE steel on floor y %.6f, target -3.750000\n", Height);
	Require(std::abs(Height + 3.75f) < 0.005f, "ODE bottom contact");
	dGeomDestroy(Solid);
	dGeomDestroy(Floor);
}

void UniformTests()
{
	WaterVolumes::Index Index;
	WaterVolumes::Volume V;
	V.Id = 1;
	V.Points = {{0, 0}, {8, 0}, {8, 4}, {4, 4}, {4, 8}, {0, 8}};
	Index.Volumes.push_back(V);
	Index.Build();
	Require(Index.Uniform(2.f, 0.f, 2.f, 1.f) == &Index.Volumes[0], "uniform interior");
	Require(!Index.Uniform(3.9f, 0.f, 3.9f, 0.25f), "concave corner");
	Require(!Index.Uniform(5.f, 0.f, 5.f, 0.25f), "outside concave footprint");
	V.Id = 2;
	V.Priority = 10;
	V.Density = 0.f;
	V.Bottom = -2.f;
	V.Surface = -1.f;
	V.Points = {{1, 1}, {3, 1}, {3, 3}, {1, 3}};
	Index.Volumes.push_back(V);
	Index.Build();
	Require(!Index.Uniform(2.f, -1.5f, 2.f, 0.25f), "dry void veto");
	Require(Index.Uniform(2.f, 0.f, 2.f, 0.25f) == &Index.Volumes[0], "water over void");
}

void Benchmark(int Bodies, bool Wet, bool Cache)
{
	using Clock = std::chrono::steady_clock;
	const auto Box = Make(Geometry::Box, 0.5f, 0.5f, 0.5f);
	WaterVolumes::Index Index;
	for (u32 I = 0; I < 4096; ++I)
	{
		const float X = 32.f * float(I % 64), Z = 32.f * float(I / 64);
		WaterVolumes::Volume V;
		V.Id = I + 1;
		V.FlowX = 1.f;
		V.Points = {{X, Z}, {X + 16.f, Z}, {X + 16.f, Z + 16.f}, {X, Z + 16.f}};
		Index.Volumes.push_back(V);
	}
	Index.Build();
	const auto Start = Clock::now();
	double Checksum = 0;
	constexpr int Frames = 240;
	for (int Frame = 0; Frame < Frames; ++Frame)
	{
		for (int I = 0; I < Bodies; ++I)
		{
			const float X = 32.f * float(I % 64) + (Wet ? 8.f : 24.f);
			const float Y = ((I + Frame) % 70 - 35) * 0.01f;
			const float Z = 32.f * float(I / 64) + 8.f;
			if (!Index.Visit(X, Y - Box.Radius, Y + Box.Radius, Z, Box.Radius, [](const auto& V)
							 { return V.Density > 0.f; }))
			{
				continue;
			}
			const auto* Shared = Cache ? Index.Uniform(X, Y, Z, Box.Radius) : nullptr;
			const auto State = Measure(Box, [&](Vector Point, float Low, float High, auto&& Accept)
									   {
				if (Shared)
				{
					Accept(Shared->Bottom - Y, Shared->Surface - Y, Shared->Density, Shared->Drag, Shared->AngularDrag, Vector{Shared->FlowX, Shared->FlowY, Shared->FlowZ});
					return;
				}
				Index.Column(Point.X + X, Low + Y, High + Y, Point.Z + Z, [&](const WaterVolumes::Volume& V, float Bottom, float Surface)
				{
					Accept(Bottom - Y, Surface - Y, V.Density, V.Drag, V.AngularDrag, Vector{V.FlowX, V.FlowY, V.FlowZ});
					return true;
				}); });
			const auto Result = Solve(State, {}, 1.f, 500.f, {}, Gravity, 0.01f);
			Checksum += Result.Lift + Result.Drag.X + Result.Center.Y + State.Probes;
		}
	}
	const auto Ms = std::chrono::duration<double, std::milli>(Clock::now() - Start).count() / Frames;
	Require((Checksum > 0.0) == Wet, "BVH candidates");
	std::printf("BVH + solver, 4096 ponds, %s, %d boxes, %.6f ms/step (check %.2f)\n", Wet ? (Cache ? "wet" : "uncached") : "dry", Bodies, Ms, Checksum);
}
} // namespace

int main()
{
	// A solver fallback can still produce a plausible final height. Treat any
	// such diagnostic as a failure even when the last sample is in tolerance.
	dSetMessageHandler([](int Code, const char* Format, va_list Args)
	{
		std::fprintf(stderr, "FAIL ODE message %d: ", Code);
		std::vfprintf(stderr, Format, Args);
		std::fputc('\n', stderr);
		std::exit(1);
	});
	GeometryTests();
	EntryAndCarryTests();
	MotionTests();
	LinkedTest();
	FloorContactTest();
	UniformTests();
	for (int Count : {32, 128, 512})
	{
		Benchmark(Count, false, true);
		Benchmark(Count, true, false);
		Benchmark(Count, true, true);
	}
	std::puts("PASS WaterBuoyancy");
	return 0;
}
