#include <vector>
#include <string>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>

using u32 = std::uint32_t;
using xr_string = std::string;
template <class T>
using xr_vector = std::vector<T>;
#include "../../Common/WaterIndex.h"

namespace
{
using namespace WaterVolumes;

void Expect(bool Ok, const char* What)
{
	if (!Ok)
	{
		std::fprintf(stderr, "FAIL: %s\n", What);
		std::exit(1);
	}
}

Volume Rect(u32 Id, float X, float Z, float Bottom, float Top, int Priority, float Density)
{
	Volume V;
	V.Id = Id;
	V.Bottom = Bottom;
	V.Surface = Top;
	V.Priority = Priority;
	V.Density = Density;
	V.Points = {{X, Z}, {X + 6, Z}, {X + 6, Z + 6}, {X, Z + 6}};
	return V;
}

void TestFormat()
{
	auto V = Rect(42, -8, -8, -20.125f, -7.2f, -1, 987.125f);
	V.FlowX = 0.00012345f;
	xr_string Error;
	xr_string Text = Serialize({V});
	const auto File = "\xef\xbb\xbf# test\r\n" + Text + "; end\r\n";
	xr_vector<Volume> Result;
	Expect(Parse(File.data(), File.size(), Result, Error) && Serialize(Result) == Text, "roundtrip");
	for (const xr_string& Input : xr_vector<xr_string>{"", "IXWATER 2", "IXWATER 1\n1 2", Text + "garbage", Serialize({V, V})})
	{
		Expect(!Parse(Input.data(), Input.size(), Result, Error) && !Error.empty() && Serialize(Result) == Text, "atomic rejection");
	}
	V.Points = {{0, 0}, {3, 3}, {0, 3}, {2, 0}};
	Expect(!Validate({V}, Error), "crossed polygon");
	V.Points = {{0, 0}, {1, 0}, {1, 0}, {0, 2}};
	Expect(!Validate({V}, Error), "zero edge");
	V.Points = {{0, 0}, {3, 0}, {3, 1}, {1, 1}, {1, 2}, {0, 2}};
	Expect(Validate({V}, Error) && Contains(V, 1, 1.5f) && !Contains(V, 1.1f, 1.5f), "concavity");
	V.Bottom = V.Surface;
	Expect(!Validate({V}, Error), "empty slab");
	V.Bottom = -20;
	V.Drag = std::numeric_limits<float>::quiet_NaN();
	Expect(!Validate({V}, Error), "NaN");
}

void TestIndex()
{
	Index I;
	I.Volumes = {Rect(4, -4, -4, -8, 0, 0, 1000), Rect(3, -4, -4, -6, -2, 0, 1050),
		Rect(6, -2, -2, -5, -3, 1, 0), Rect(7, -4, -4, 3, 4, 1, 870)};
	I.Build();
	Expect(!I.At(0, -4, 0) && !I.At(0, -9, 0) && !I.At(0, 1, 0), "tunnel, bottom and bridge");
	Expect(I.At(0, -2.5f, 0)->Id == 3 && I.At(0, 3, 0)->Id == 7, "tie and second pool");
	Expect(!I.At(NAN, 0, 0) && !I.At(0, INFINITY, 0), "nonfinite points");
	float Sum = 0;
	I.Column(0, -20, 20, 0, [&](const Volume&, float Low, float High) { Sum += High - Low; return true; });
	Expect(Sum == 7.f, "exclusive displacement");
	Index Moving;
	auto Pool=Rect(1,0,0,-4,1,1,1000);
	Pool.Travel=2.f;
	xr_string Error;
	auto Text=Serialize({Pool,Rect(2,2,2,-3,1,3,0)});
	Expect(Parse(Text.data(),Text.size(),Moving.Volumes,Error) && Moving.Volumes.front().Travel==2.f,"moving format");
	Moving.Build();
	Moving.Volumes[0].Surface=-1.f;
	Expect(!Moving.At(1,0,1)&&Moving.At(1,-2,1),"retreating surface");
	float Wet=0.f;
	auto Add=[&](float A,float B){ Wet+=B-A; return true; };
	Moving.Trace(1,2,1,1,-6,1,Add);
	Expect(std::abs(Wet-3.f/8.f)<1.e-6f,"vertical bullet entry and floor");
	Wet=0.f;
	Moving.Trace(-1,-2,3,7,-2,3,Add);
	Expect(std::abs(Wet-0.25f)<1.e-6f,"horizontal bullet and dry cut");
	Pool.Travel=6.f;
	Expect(!Validate({Pool},Error),"reject dry moving floor");
	std::mt19937 Rng(781);
	for (u32 N = 8; N < 520; ++N)
	{
		const int X = int(Rng() % 50) - 25;
		const int Z = int(Rng() % 50) - 25;
		const int Y = int(Rng() % 14) - 7;
		I.Volumes.push_back(Rect(N, float(X), float(Z), float(Y), float(Y + 4), N % 4, N % 9 ? 950.f : 0.f));
	}
	I.Build();
	for (int N = 0; N < 5000; ++N)
	{
		const float X = int(Rng() % 100) * .5f - 25;
		const float Z = int(Rng() % 100) * .5f - 25;
		u32 Cells[22]{};
		I.Column(X, -11, 11, Z, [&](const Volume& V, float Low, float High)
		{
			for (int Y = int(Low); Y < High; ++Y)
			{
				Expect(!Cells[Y + 11], "duplicate column interval");
				Cells[Y + 11] = V.Id;
			}
			return true;
		});
		for (int Y = -11; Y < 11; ++Y)
		{
			const Volume* Best = nullptr;
			for (auto& V : I.Volumes)
			{
				if (Y >= V.Bottom && Y < V.Surface && Contains(V, X, Z) &&
					(!Best || V.Priority > Best->Priority || (V.Priority == Best->Priority && V.Id < Best->Id)))
				{
					Best = &V;
				}
			}
			if (Best && Best->Density == 0) Best = nullptr;
			Expect(I.At(X, Y + 0.5f, Z) == Best && Cells[Y + 11] == (Best ? Best->Id : 0), "BVH vs linear search");
		}
	}
}
} // namespace

int main()
{
	TestFormat();
	TestIndex();
	std::puts("PASS: water format, dry cuts and 110000 point / column comparisons");
}
