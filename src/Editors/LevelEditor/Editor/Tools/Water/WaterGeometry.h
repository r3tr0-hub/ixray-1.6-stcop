#pragma once

// XZ footprint operations, shared with the stand-alone editor tests.
// Include the water format first for the point and volume types.
namespace WaterGeometry
{
using WaterVolumes::Point;
using WaterVolumes::Volume;
using Loop = xr_vector<Point>;
using Triangle = std::array<Point, 3>;
using Triangles = xr_vector<Triangle>;

inline double Cross(Point A, Point B, Point P)
{
	return (double(B.X) - A.X) * (double(P.Z) - A.Z) - (double(B.Z) - A.Z) * (double(P.X) - A.X);
}

inline double DistanceSq(Point A, Point B)
{
	const double X = double(A.X) - B.X;
	const double Z = double(A.Z) - B.Z;
	return X * X + Z * Z;
}

inline double ToSegmentSq(Point P, Point A, Point B)
{
	const double Len = DistanceSq(A, B);
	if (Len <= 0.0)
	{
		return DistanceSq(P, A);
	}
	const double T = ((double(P.X) - A.X) * (double(B.X) - A.X) + (double(P.Z) - A.Z) * (double(B.Z) - A.Z)) / Len;
	if (T <= 0.0 || T >= 1.0)
	{
		return DistanceSq(P, T <= 0.0 ? A : B);
	}
	const double D = Cross(A, B, P);
	return D * D / Len;
}

inline double Area2(const Loop& L)
{
	double Area = 0;
	for (size_t I = 2; I < L.size(); ++I)
	{
		Area += Cross(L.front(), L[I - 1], L[I]);
	}
	return Area;
}

// Ear clipping avoids rendering or validating a fan across the banks of concave rivers.
inline bool Triangulate(Loop L, Triangles& Result)
{
	Result.clear();
	if (L.size() < 3 || L.size() > 512)
	{
		return false;
	}
	if (Area2(L) < 0)
	{
		std::reverse(L.begin(), L.end());
	}
	while (L.size() >= 3)
	{
		bool Removed = false;
		for (size_t I = 0; I < L.size(); ++I)
		{
			const size_t A = (I + L.size() - 1) % L.size();
			const size_t C = (I + 1) % L.size();
			double Turn = Cross(L[A], L[I], L[C]);
			if (Turn < 0)
			{
				continue;
			}
			if (Turn > 0)
			{
				bool Occupied = false;
				for (size_t J = 0; J < L.size(); ++J)
				{
					if (J != A && J != I && J != C && Cross(L[A], L[I], L[J]) >= 0 &&
						Cross(L[I], L[C], L[J]) >= 0 && Cross(L[C], L[A], L[J]) >= 0)
					{
						Occupied = true;
						break;
					}
				}
				if (Occupied)
				{
					continue;
				}
				Result.push_back({L[A], L[I], L[C]});
			}
			L.erase(L.begin() + I);
			Removed = true;
			break;
		}
		if (!Removed)
		{
			Result.clear();
			return false;
		}
	}
	return !Result.empty();
}

struct Bounds
{
	float MinX, MinZ, MaxX, MaxZ;

	template <class Polygon>
	explicit Bounds(const Polygon& P)
		: MinX(P[0].X), MinZ(P[0].Z), MaxX(P[0].X), MaxZ(P[0].Z)
	{
		for (auto V : P)
		{
			MinX = std::min(MinX, V.X);
			MinZ = std::min(MinZ, V.Z);
			MaxX = std::max(MaxX, V.X);
			MaxZ = std::max(MaxZ, V.Z);
		}
	}

	bool Near(const Bounds& B, float Pad = 0) const
	{
		return MaxX + Pad >= B.MinX && B.MaxX + Pad >= MinX && MaxZ + Pad >= B.MinZ && B.MaxZ + Pad >= MinZ;
	}
};

// Walk only the connected component under the cursor. A second loop may be an
// island or a shaft into a dry room. Never silently replace it with a hull.
inline bool Trace(const Triangles& Faces, size_t Seed, Loop& Boundary)
{
	using Key = xr_pair<float, float>;
	using Edge = xr_pair<Key, Key>;
	xr_map<Edge, xr_vector<size_t>> Neighbours;
	auto GetEdge = [&](size_t Index, size_t Side)
	{
		Point A = Faces[Index][Side];
		Point B = Faces[Index][(Side + 1) % 3];
		Edge E{{A.X, A.Z}, {B.X, B.Z}};
		if (E.second < E.first)
		{
			std::swap(E.first, E.second);
		}
		return E;
	};
	Boundary.clear();
	if (Seed >= Faces.size())
	{
		return false;
	}
	for (size_t I = 0; I < Faces.size(); ++I)
	{
		for (size_t K = 0; K < 3; ++K)
		{
			Neighbours[GetEdge(I, K)].push_back(I);
		}
	}
	xr_map<Key, xr_vector<Key>> Ring;
	xr_vector<size_t> Queue;
	xr_vector<u8> Seen(Faces.size(), 0);
	Queue.push_back(Seed);
	Seen[Seed] = 1;
	for (size_t I = 0; I < Queue.size(); ++I)
	{
		for (size_t K = 0; K < 3; ++K)
		{
			Edge E = GetEdge(Queue[I], K);
			const auto& Adjacent = Neighbours.at(E);
			if (Adjacent.size() > 2)
			{
				return false;
			}
			if (Adjacent.size() == 1)
			{
				Ring[E.first].push_back(E.second);
				Ring[E.second].push_back(E.first);
			}
			for (size_t Other : Adjacent)
			{
				if (!Seen[Other])
				{
					Seen[Other] = 1;
					Queue.push_back(Other);
				}
			}
		}
	}
	if (Ring.size() < 3)
	{
		return false;
	}

	Key First = Ring.begin()->first;
	Key Current = First;
	Key Prev = First;
	do
	{
		const auto& Adjacent = Ring.at(Current);
		if (Adjacent.size() != 2 || Boundary.size() >= Ring.size())
		{
			return false;
		}
		Boundary.push_back({Current.first, Current.second});
		const Key Next = Adjacent[0] == Prev ? Adjacent[1] : Adjacent[0];
		Prev = Current;
		Current = Next;
	} while (Current != First);
	if (Boundary.size() != Ring.size())
	{
		return false;
	}

	Loop Corners;
	for (size_t I = 0; I < Boundary.size(); ++I)
	{
		if (Cross(Boundary[(I + Boundary.size() - 1) % Boundary.size()], Boundary[I], Boundary[(I + 1) % Boundary.size()]) != 0)
		{
			Corners.push_back(Boundary[I]);
		}
	}
	Boundary.swap(Corners);
	return Boundary.size() >= 3 && Boundary.size() <= 512;
}

// Clip in double precision. Subtract the union of visible triangles rather
// than summing intersection areas, so overlapping faces cannot conceal a hole.
struct DPoint
{
	double X, Z;
	DPoint(Point P)
		: X(P.X), Z(P.Z) {}
	DPoint(double X, double Z)
		: X(X), Z(Z) {}
};
using Piece = xr_vector<DPoint>;

inline double PieceArea(const Piece& P)
{
	double TwiceArea = 0;
	for (size_t I = 2; I < P.size(); ++I)
	{
		TwiceArea += (P[I - 1].X - P[0].X) * (P[I].Z - P[0].Z) - (P[I - 1].Z - P[0].Z) * (P[I].X - P[0].X);
	}
	return std::abs(TwiceArea) * 0.5;
}

inline void Cut(const Piece& P, Point A, Point B, Piece& Inside, Piece& Outside)
{
	auto Side = [&](DPoint Q)
	{
		return (double(B.X) - A.X) * (Q.Z - A.Z) - (double(B.Z) - A.Z) * (Q.X - A.X);
	};
	DPoint Prev = P.back();
	double D0 = Side(Prev);
	for (DPoint Q : P)
	{
		const double D1 = Side(Q);
		if ((D0 < 0 && D1 > 0) || (D1 < 0 && D0 > 0))
		{
			const double K = D0 / (D0 - D1);
			DPoint Hit(Prev.X + K * (Q.X - Prev.X), Prev.Z + K * (Q.Z - Prev.Z));
			Inside.push_back(Hit);
			Outside.push_back(Hit);
		}
		if (D1 >= 0)
		{
			Inside.push_back(Q);
		}
		if (D1 <= 0)
		{
			Outside.push_back(Q);
		}
		D0 = D1;
		Prev = Q;
	}
}

inline bool Covered(const Triangles& Top, const Triangles& Skin, double& MissingArea)
{
	MissingArea = 0;
	xr_vector<Bounds> Boxes;
	Boxes.reserve(Skin.size());
	for (const Triangle& T : Skin)
	{
		Boxes.emplace_back(T);
	}

	size_t Work = 0;
	for (const Triangle& T : Top)
	{
		Bounds Box(T);
		xr_vector<Piece> Remaining;
		Remaining.push_back({T[0], T[1], T[2]});
		for (size_t I = 0; I < Skin.size() && !Remaining.empty(); ++I)
		{
			if (!Box.Near(Boxes[I]))
			{
				continue;
			}
			Triangle Face = Skin[I];
			if (Cross(Face[0], Face[1], Face[2]) < 0)
			{
				std::swap(Face[1], Face[2]);
			}
			xr_vector<Piece> Next;
			for (auto& Part : Remaining)
			{
				if (++Work > 4000000 || Next.size() > 8192)
				{
					MissingArea = -1;
					return false;
				}
				auto Entirely = [&](auto Predicate)
				{ return std::all_of(Part.begin(), Part.end(), Predicate); };
				if (Entirely([&](DPoint Q)
							 { return Q.X <= Boxes[I].MinX; }) ||
					Entirely([&](DPoint Q)
							 { return Q.X >= Boxes[I].MaxX; }) ||
					Entirely([&](DPoint Q)
							 { return Q.Z <= Boxes[I].MinZ; }) ||
					Entirely([&](DPoint Q)
							 { return Q.Z >= Boxes[I].MaxZ; }))
				{
					Next.push_back(std::move(Part));
					continue;
				}
				for (size_t K = 0; K < 3 && Part.size() >= 3; ++K)
				{
					Piece In, Out;
					Cut(Part, Face[K], Face[(K + 1) % 3], In, Out);
					if (PieceArea(Out) > 1e-10)
					{
						Next.push_back(std::move(Out));
					}
					Part.swap(In);
				}
			}
			Remaining.swap(Next);
		}
		for (const auto& Part : Remaining)
		{
			MissingArea += PieceArea(Part);
		}
	}
	return !Top.empty() && !Skin.empty() && MissingArea <= 0.0001;
}

enum class Relation
{
	Apart,
	Gap,
	Overlap
};

inline Relation Classify(const Volume& A, const Volume& B)
{
	constexpr float Gap = 0.05f;
	if (std::min(A.Surface, B.Surface) <= std::max(A.Bottom, B.Bottom) || !Bounds(A.Points).Near(Bounds(B.Points), Gap))
	{
		return Relation::Apart;
	}
	double Best = 1e9;
	for (size_t I = 0; I < A.Points.size(); ++I)
	{
		Point P = A.Points[I];
		Point Q = A.Points[(I + 1) % A.Points.size()];
		for (size_t J = 0; J < B.Points.size(); ++J)
		{
			Point R = B.Points[J];
			Point S = B.Points[(J + 1) % B.Points.size()];
			if (Cross(P, Q, R) * Cross(P, Q, S) < 0 && Cross(R, S, P) * Cross(R, S, Q) < 0)
			{
				return Relation::Overlap;
			}
			Best = std::min({Best, ToSegmentSq(P, R, S), ToSegmentSq(R, P, Q)});
		}
	}
	auto In = [](const Loop& L, const Volume& V)
	{
		for (size_t I = 0; I < L.size(); ++I)
		{
			Point P = L[I];
			Point Q = L[(I + 1) % L.size()];
			for (Point X : {P, Point{(P.X + Q.X) * 0.5f, (P.Z + Q.Z) * 0.5f}})
			{
				if (!WaterVolumes::Contains(V, X.X, X.Z))
				{
					continue;
				}
				double D = 1e9;
				for (size_t J = 0; J < V.Points.size(); ++J)
				{
					D = std::min(D, ToSegmentSq(X, V.Points[J], V.Points[(J + 1) % V.Points.size()]));
				}
				if (D > 1e-10)
				{
					return true;
				}
			}
		}
		return false;
	};
	if (In(A.Points, B) || In(B.Points, A))
	{
		return Relation::Overlap;
	}
	if (Best <= 1e-10)
	{
		Triangles Tris;
		if (Triangulate(A.Points, Tris))
		{
			for (const auto& T : Tris)
			{
				if (WaterVolumes::Contains(B, (T[0].X + T[1].X + T[2].X) / 3, (T[0].Z + T[1].Z + T[2].Z) / 3))
				{
					return Relation::Overlap;
				}
			}
		}
		return Relation::Apart;
	}
	return Best < Gap * Gap ? Relation::Gap : Relation::Apart;
}
} // namespace WaterGeometry
