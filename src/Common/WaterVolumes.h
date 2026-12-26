#pragma once
#include <algorithm>
#include <charconv>
#include <cmath>
#include <string_view>
#include <limits>
#include <bit>
#include <cstdint>

// Shared by the editor and xrPhysics. Coordinates are in metres, Y up.
namespace WaterVolumes
{
	struct Point
	{
		float X = 0, Z = 0;
	};
	struct Volume
	{
		u32 Id = 0;
		int Priority = 0;
		float Bottom = -3, Surface = 0, Density = 1000, Drag = 3, AngularDrag = 2;
		float FlowX = 0, FlowY = 0, FlowZ = 0, Damage = 0;
		u32 VisualProfile = 0, SoundProfile = 0;
		xr_vector<Point> Points;
		float Travel = 0.f, Rate = 0.45f;

	};

	inline bool Finite(float Value)
	{
		return (std::bit_cast<std::uint32_t>(Value) & 0x7f800000u) != 0x7f800000u;
	}

	inline double Orient(Point A, Point B, Point P)
	{
		return (double(B.X) - A.X) * (double(P.Z) - A.Z) - (double(B.Z) - A.Z) * (double(P.X) - A.X);
	}

	inline bool Bounds(Point A, Point B, Point P)
	{
		return P.X >= std::min(A.X, B.X) && P.X <= std::max(A.X, B.X)
			&& P.Z >= std::min(A.Z, B.Z) && P.Z <= std::max(A.Z, B.Z);
	}

	inline bool Crosses(Point A, Point B, Point C, Point D)
	{
		const double C1 = Orient(A, B, C), D1 = Orient(A, B, D), A1 = Orient(C, D, A), B1 = Orient(C, D, B);
		return (C1 == 0 && Bounds(A, B, C)) || (D1 == 0 && Bounds(A, B, D))
			|| (A1 == 0 && Bounds(C, D, A)) || (B1 == 0 && Bounds(C, D, B))
			|| (C1 * D1 < 0 && A1 * B1 < 0);
	}

	inline bool Contains(const Volume& V, float X, float Z)
	{
		bool Inside = false;
		const Point P{X, Z};
		if (V.Points.size() < 3)
		{
			return false;
		}
		Point A = V.Points.back();
		for (Point B : V.Points)
		{
			const double Side = Orient(A, B, P);
			if (Side == 0 && Bounds(A, B, P))
			{
				return true;
			}
			if ((A.Z > Z) != (B.Z > Z) && (Side > 0) == (B.Z > A.Z))
			{
				Inside = !Inside;
			}
			A = B;
		}
		return Inside;
	}

	inline bool InRange(float Value, float Low, float High)
	{
		return Finite(Value) && Value >= Low && Value <= High;
	}

	template<class T>
	inline void Append(xr_string& Text, T Value)
	{
		char Buffer[64];
		auto Result = std::to_chars(Buffer, Buffer + sizeof(Buffer), Value);
		Text.append(Buffer, size_t(Result.ptr - Buffer));
	}

	inline bool Validate(const xr_vector<Volume>& Volumes, xr_string& Error)
	{
		Error.clear();
		if (Volumes.size() > 32768)
		{
			Error = "Too many water volumes";
			return false;
		}
		xr_vector<u32> Ids;
		size_t Budget = 32000000;
		u32 Moving = 0;
		for (const Volume& V : Volumes)
		{
			auto Fail = [&](const char* Reason)
			{
				Error = "Volume ";
				Append(Error, V.Id);
				Error += ": ";
				Error += Reason;
				return false;
			};
			const size_t N = V.Points.size();
			if (!InRange(V.Travel, 0.f, 1000.f) || !InRange(V.Rate, 0.001f, 20.f))
				return Fail("invalid travel or speed");
			if (V.Travel > 0.f)
			{
				if (++Moving > 4 || V.Density <= 0.f || V.Surface - V.Bottom - V.Travel < 0.01f || N != 4)
					return Fail("motion requires a wet rectangle, at least 1 cm residual depth and max four per map");
				for (size_t I = 0; I < N; ++I)
				{
					Point A = V.Points[I], B = V.Points[(I + 1) % N];
					if (std::abs(A.X - B.X) > 0.0005f && std::abs(A.Z - B.Z) > 0.0005f)
						return Fail("moving water must be aligned with the X and Z axes");
				}
			}
			if (!V.Id || N < 3 || N > 512 || V.Priority < -100000 || V.Priority > 100000 || V.VisualProfile > 255 || V.SoundProfile > 255)
			{
				return Fail("invalid id, priority, profile or vertex count");
			}
			if (N * N > Budget)
			{
				return Fail("polygon complexity limit");
			}
			Budget -= N * N;
			Ids.push_back(V.Id);
			if (!InRange(V.Bottom, -100000, 100000) || !InRange(V.Surface, -100000, 100000) || V.Bottom >= V.Surface
				|| !InRange(V.Density, 0, 50000) || !InRange(V.Drag, 0, 100) || !InRange(V.AngularDrag, 0, 100)
				|| !InRange(V.Damage, 0, 1000) || !InRange(V.FlowX, -100, 100) || !InRange(V.FlowY, -100, 100) || !InRange(V.FlowZ, -100, 100))
			{
				return Fail("invalid elevation or liquid parameters");
			}
			double Area = 0;
			for (size_t I = 0; I < N; ++I)
			{
				Point A = V.Points[I], B = V.Points[(I + 1) % N], C = V.Points[(I + 2) % N];
				if (!InRange(A.X, -100000, 100000) || !InRange(A.Z, -100000, 100000) || (A.X == B.X && A.Z == B.Z))
				{
					return Fail("invalid vertex or zero-length edge");
				}
				Area += Orient({}, A, B);
				if (Orient(A, B, C) == 0 && (Bounds(A, B, C) || Bounds(B, C, A)))
				{
					return Fail("backtracking edge");
				}
				for (size_t J = I + 2; J < N; ++J)
				{
					if ((J + 1) % N != I && Crosses(A, B, V.Points[J], V.Points[(J + 1) % N]))
					{
						return Fail("self-intersection");
					}
				}
			}
			if (std::abs(Area) < 0.000002)
			{
				return Fail("degenerate polygon");
			}
		}
		std::sort(Ids.begin(), Ids.end());
		if (std::adjacent_find(Ids.begin(), Ids.end()) != Ids.end())
		{
			Error = "Duplicate water volume id";
			return false;
		}
		return true;
	}

	inline xr_string Serialize(const xr_vector<Volume>& Volumes)
	{
		xr_string Text = "IXWATER 1\n";
		auto Field = [&](auto Value) { Text += ' '; Append(Text, Value); };
		for (auto& V : Volumes)
		{
			Append(Text, V.Id);
			Field(V.Priority); Field(V.Bottom); Field(V.Surface); Field(V.Density); Field(V.Drag); Field(V.AngularDrag);
			Field(V.FlowX); Field(V.FlowY); Field(V.FlowZ); Field(V.Damage); Field(V.VisualProfile); Field(V.SoundProfile);
			Field(V.Points.size());
			for (Point P : V.Points)
			{
				Field(P.X); Field(P.Z);
			}
			if (V.Travel > 0.f)
			{
				Text += " lift";
				Field(V.Travel); Field(V.Rate);
			}
			Text += '\n';
		}
		return Text;
	}

	inline bool Parse(const char* Data, size_t Size, xr_vector<Volume>& Volumes, xr_string& Error)
	{
		Error = "Missing or invalid IXWATER 1 header";
		if (!Data || !Size || Size > 16 * 1024 * 1024)
		{
			return false;
		}
		std::string_view Input(Data, Size);
		if (Input.starts_with("\xef\xbb\xbf"))
		{
			Input.remove_prefix(3);
		}
		xr_vector<Volume> Result;
		bool Header = false;
		u32 LineNumber = 0;
		while (!Input.empty())
		{
			++LineNumber;
			auto End = Input.find('\n');
			auto Line = Input.substr(0, End);
			Input.remove_prefix(End == Input.npos ? Input.size() : End + 1);
			Line = Line.substr(0, Line.find_first_of(";#"));
			auto Next = [&]()
			{
				const size_t Pos = Line.find_first_not_of(" \t\r");
				Line.remove_prefix(Pos == Line.npos ? Line.size() : Pos);
				auto Word = Line.substr(0, Line.find_first_of(" \t\r"));
				Line.remove_prefix(Word.size());
				return Word;
			};
			auto Read = [&](auto& Value)
			{
				const auto Word = Next();
				if (Word.empty())
				{
					return false;
				}
				auto Last = Word.data() + Word.size();
				auto R = std::from_chars(Word.data(), Last, Value);
				return R.ec == std::errc{} && R.ptr == Last;
			};
			if (Line.find_first_not_of(" \t\r") == Line.npos)
			{
				continue;
			}
			if (!Header)
			{
				if (Next() != "IXWATER" || Next() != "1" || !Next().empty())
				{
					return false;
				}
				Header = true;
				continue;
			}
			Error = "Malformed water record at line ";
			Append(Error, LineNumber);
			Volume V;
			u32 N = 0;
			if (Result.size() >= 32768 || !Read(V.Id) || !Read(V.Priority) || !Read(V.Bottom) || !Read(V.Surface)
				|| !Read(V.Density) || !Read(V.Drag) || !Read(V.AngularDrag) || !Read(V.FlowX) || !Read(V.FlowY)
				|| !Read(V.FlowZ) || !Read(V.Damage) || !Read(V.VisualProfile) || !Read(V.SoundProfile) || !Read(N) || N < 3 || N > 512)
			{
				return false;
			}
			V.Points.resize(N);
			for (Point& P : V.Points)
			{
				if (!Read(P.X) || !Read(P.Z))
				{
					return false;
				}
			}
			const auto Extension = Next();
			if (!Extension.empty() && (Extension != "lift" || !Read(V.Travel) || !Read(V.Rate) || !Next().empty()))
			{
				return false;
			}
			Result.push_back(std::move(V));
		}
		if (!Header || !Validate(Result, Error))
		{
			return false;
		}
		Volumes.swap(Result);
		return true;
	}
}
