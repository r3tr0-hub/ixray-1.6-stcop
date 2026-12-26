#include <array>
#include <vector>
#include <map>
#include <string>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

using u32 = std::uint32_t;
using u8 = std::uint8_t;
using xr_string = std::string;
template <class T>
using xr_vector = std::vector<T>;
template <class A, class B>
using xr_map = std::map<A, B>;
template <class A, class B>
using xr_pair = std::pair<A, B>;
#include "../../Common/WaterVolumes.h"
#include "../LevelEditor/Editor/Tools/Water/WaterGeometry.h"

namespace WaterTests
{
using namespace WaterGeometry;

static void Require(bool Condition, const char* Message)
{
	if (!Condition)
	{
		std::fprintf(stderr, "FAIL: %s\n", Message);
		std::exit(1);
	}
}

static void Tile(Triangles& Faces, float X, float Z, float Size = 1.f)
{
	Point A{X, Z}, B{X + Size, Z}, C{X + Size, Z + Size}, D{X, Z + Size};
	Faces.push_back({A, B, C});
	Faces.push_back({C, A, D});
}

static Volume Prism(float X, float Z)
{
	Volume V;
	V.Id = 1;
	V.Points = {{X, Z}, {X + 1, Z}, {X + 1, Z + 1}, {X, Z + 1}};
	return V;
}

static void TestTrace()
{
	Triangles Skin;
	Tile(Skin, 0, 0);
	Tile(Skin, 0, 1);
	Tile(Skin, 1, 1);
	Tile(Skin, 5, 0);
	Loop L;
	Require(Trace(Skin, 1, L) && L.size() == 6, "clicked concave component");
	Require(std::abs(Area2(L)) == 6, "concave area");
	Triangles Top;
	Require(Triangulate(L, Top), "concave decomposition");
	double Area = 0;
	for (const auto& T : Top)
	{
		Area += Cross(T[0], T[1], T[2]);
	}
	Require(std::abs(Area - 6) < 1e-8, "area preserved during triangulation");
	double Missing = 0;
	Require(Covered(Top, Skin, Missing), "mixed winding and boundaries");
	Require(Trace(Skin, 7, L) && L.size() == 4, "second disconnected quad");
	Skin.push_back(Skin[0]);
	Require(!Trace(Skin, 0, L), "non-manifold edge rejection");
	Require(!Trace(Skin, Skin.size(), L), "bad selection rejection");

	Skin.clear();
	for (int X = 0; X < 3; ++X)
	{
		for (int Z = 0; Z < 3; ++Z)
		{
			if (X != 1 || Z != 1)
			{
				Tile(Skin, float(X), float(Z));
			}
		}
	}
	Require(!Trace(Skin, 0, L), "do not fill dry hole");
	Top.clear();
	Tile(Top, 0, 0, 3);
	Tile(Skin, 0, 0);
	Require(!Covered(Top, Skin, Missing) && std::abs(Missing - 1) < 1e-8, "overlap cannot compensate for missing patch");
	Tile(Skin, 1, 1);
	Require(Covered(Top, Skin, Missing), "complete coverage across seams");
	Top.clear();
	Tile(Top, 0.5f, 0.4f, 2.1f);
	Require(Covered(Top, Skin, Missing), "partial footprint");
}

static void TestLayout()
{
	const auto A = Prism(0, 0);
	Require(Classify(A, Prism(1, 0)) == Relation::Apart, "shared edge");
	Require(Classify(A, Prism(1.02f, 0)) == Relation::Gap, "two centimetre gap");
	Require(Classify(A, Prism(1.2f, 0)) == Relation::Apart, "disconnected");
	Require(Classify(A, A) == Relation::Overlap, "coincident volumes");
	Require(Classify(A, Prism(0.7f, 0.7f)) == Relation::Overlap, "crossing edges");
	auto B = Prism(0, 0);
	B.Bottom = 0;
	B.Surface = 2;
	Require(Classify(A, B) == Relation::Apart, "same footprint, different elevation");
	B = Prism(0.4f, 0);
	Require(Classify(A, B) == Relation::Overlap, "aligned edges overlapping");
	auto Level = WaterVolumes::Serialize({A});
	xr_vector<Volume> Result;
	xr_string Error;
	Require(WaterVolumes::Parse(Level.data(), Level.size(), Result, Error) && WaterVolumes::Serialize(Result) == Level, "level.water round trip");
}

static void TestLargeGrid()
{
	Triangles Skin;
	for (int X = 0; X < 24; ++X)
	{
		for (int Z = 0; Z < 24; ++Z)
		{
			Tile(Skin, 3000.f + X, -2100.f + Z);
		}
	}
	Loop L;
	Require(Trace(Skin, 903, L) && L.size() == 4, "grid contour without collinear points");
	Triangles Top;
	double Missing;
	Require(Triangulate(L, Top) && Covered(Top, Skin, Missing), "1152-triangle surface");
	Skin.erase(Skin.begin() + 2);
	Require(!Covered(Top, Skin, Missing) && std::abs(Missing - 0.5) < 1e-8, "locate missing grid face");
}

static void TestLab(const char* Path)
{
	std::ifstream Input(Path, std::ios::binary);
	Require(Input.good(), "open lab level.water");
	const std::string Data(std::istreambuf_iterator<char>{Input}, {});
	xr_vector<Volume> Volumes;
	xr_string Error;
	const bool Parsed = WaterVolumes::Parse(Data.data(), Data.size(), Volumes, Error);
	Require(Parsed, Error.c_str());
	Require(Volumes.size() == 82, "lab volume count");
	for (const auto& V : Volumes)
	{
		const bool Raised = V.Surface > 0;
		if (!V.Density)
		{
			continue;
		}
		const float X = Raised ? 12.f : -11.f;
		const float End = Raised ? 20.f : 8.f;
		const Triangles Skin = {Triangle{{{X, -4}, {X, 12}, {End, 12}}}, Triangle{{{X, -4}, {End, 12}, {End, -4}}}};
		Triangles Top;
		double Missing = 0;
		Require(Triangulate(V.Points, Top) && Covered(Top, Skin, Missing), "lab surface covers physical volume");
	}
	auto At = [&](float X, float Y, float Z)
	{
		const Volume* Result = nullptr;
		for (auto& V : Volumes)
		{
			if (Y >= V.Bottom && Y <= V.Surface && WaterVolumes::Contains(V, X, Z) &&
				(!Result || V.Priority > Result->Priority || (V.Priority == Result->Priority && V.Id < Result->Id)))
			{
				Result = &V;
			}
		}
		return Result && Result->Density ? Result : nullptr;
	};
	Require(At(-10.8f, -.05f, 0) && !At(-10.8f, -.2f, 0), "lab shallow bank");
	Require(At(1, -3, 1) && At(1, -3, 1)->FlowZ == 1.3f && !At(1, -5, 1), "dry tunnel below current");
	Require(At(4, -3, 4) && !At(4, -1.2f, 4) && At(4, -.8f, 4), "swim under or over roof");
	for (const float z : {5.f, 5.46f, 6.71f, 7.65f, 8.72f})
		for (const float x : {4.04f, 4.31f, 4.58f})
			for (const float y : {-.1f, -1.2f, -2.4f, -3.95f})
				Require(At(x, y, z), "unobstructed barrel dive and insertion");
	Require(!At(6, -2, 10) && At(6, -.1f, 6), "wet stair cutouts");
	Require(!At(10, 0, 0) && At(13, 1, 1) && !At(13, 1.4f, 1), "separate raised pool");
	std::puts("PASS: water_lab levels, masks, skin coverage and current.");
}
} // namespace WaterTests

int main(int argc, char** argv)
{
	WaterTests::TestTrace();
	WaterTests::TestLayout();
	WaterTests::TestLargeGrid();
	if (argc == 2)
	{
		WaterTests::TestLab(argv[1]);
	}
	std::puts("PASS: water editor geometry, coverage, adjacency and format.");
}
