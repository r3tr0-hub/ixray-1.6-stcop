#pragma once
#include "WaterVolumes.h"

namespace WaterVolumes
{
	// A flat escape-index BVH skips entire dry subtrees without allocating a query stack.
	class Index
	{
		struct Box
		{
			float X0, Y0, Z0, X1, Y1, Z1;
			u32 Item, End;
			bool Overlaps(float X, float YMin, float YMax, float Z, float Radius) const
			{
				return X >= X0 - Radius && X <= X1 + Radius && Z >= Z0 - Radius && Z <= Z1 + Radius && YMax >= Y0 && YMin <= Y1;
			}
			void Include(const Box& Other)
			{
				X0 = std::min(X0, Other.X0); Y0 = std::min(Y0, Other.Y0); Z0 = std::min(Z0, Other.Z0);
				X1 = std::max(X1, Other.X1); Y1 = std::max(Y1, Other.Y1); Z1 = std::max(Z1, Other.Z1);
			}
		};
		static constexpr u32 Parent = ~0u;
		xr_vector<Box> Tree;

		void Divide(Box* Begin, Box* End)
		{
			const u32 Root = u32(Tree.size());
			Tree.push_back(*Begin);
			if (End - Begin > 1)
			{
				Box& Node = Tree[Root];
				Node.Item = Parent;
				for (Box* It = Begin + 1; It != End; ++It)
				{
					Node.Include(*It);
				}
				const bool SplitX = Node.X1 - Node.X0 >= Node.Z1 - Node.Z0;
				Box* Mid = Begin + (End - Begin) / 2;
				std::nth_element(Begin, Mid, End, [SplitX](const Box& A, const Box& B)
				{
					return SplitX ? A.X0 + A.X1 < B.X0 + B.X1 : A.Z0 + A.Z1 < B.Z0 + B.Z1;
				});
				Divide(Begin, Mid);
				Divide(Mid, End);
			}
			Tree[Root].End = u32(Tree.size());
		}

		static bool Better(const Volume& V, const Volume* Best)
		{
			return !Best || V.Priority > Best->Priority || (V.Priority == Best->Priority && V.Id < Best->Id);
		}

	public:
		xr_vector<Volume> Volumes;

		void Build()
		{
			Tree.clear();
			xr_vector<Box> Work;
			for (u32 I = 0; I < Volumes.size(); ++I)
			{
				const auto& V = Volumes[I];
				Box B{100001, V.Bottom, 100001, -100001, V.Surface, -100001, I, 0};
				for (Point P : V.Points)
				{
					B.X0 = std::min(B.X0, P.X); B.Z0 = std::min(B.Z0, P.Z);
					B.X1 = std::max(B.X1, P.X); B.Z1 = std::max(B.Z1, P.Z);
				}
				Work.push_back(B);
			}
			if (!Work.empty())
			{
				Tree.reserve(Work.size() * 2);
				Divide(Work.data(), Work.data() + Work.size());
			}
		}

		template<class Visitor>
		bool Visit(float X, float YMin, float YMax, float Z, float Radius, Visitor Fn) const
		{
			if (!Finite(X) || !Finite(Z) || !Finite(YMin) || !Finite(YMax) || !Finite(Radius) || Radius < 0 || YMin > YMax)
			{
				return false;
			}
			for (u32 I = 0; I < Tree.size();)
			{
				const auto& B = Tree[I];
				if (!B.Overlaps(X, YMin, YMax, Z, Radius))
				{
					I = B.End;
					continue;
				}
				if (B.Item != Parent && Volumes[B.Item].Surface >= YMin && Fn(Volumes[B.Item]))
				{
					return true;
				}
				++I;
			}
			return false;
		}

		const Volume* At(float X, float Y, float Z) const
		{
			const Volume* Winner = nullptr;
			Visit(X, Y, Y, Z, 0, [&](const Volume& V)
			{
				if (Better(V, Winner) && Contains(V, X, Z))
				{
					Winner = &V;
				}
				return false;
			});
			return Winner && Winner->Density > 0 ? Winner : nullptr;
		}

		// Reuse a single vertical interval for all probes of a primitive only
		// when its complete projected disk lies inside one polygon. Any nearby
		// edge, competing volume or dry exclusion falls back to exact columns.
		const Volume* Uniform(float X, float Y, float Z, float Radius) const
		{
			const Volume* Candidate = nullptr;
			const bool Conflict = Visit(X, Y - Radius, Y + Radius, Z, Radius, [&](const Volume& V)
			{
				if (Candidate || V.Density <= 0.f)
				{
					return true;
				}
				Candidate = &V;
				return false;
			});
			if (Conflict || !Candidate || !Contains(*Candidate, X, Z))
			{
				return nullptr;
			}
			Point A = Candidate->Points.back();
			for (Point B : Candidate->Points)
			{
				const double Dx = double(B.X) - A.X;
				const double Dz = double(B.Z) - A.Z;
				const double Px = double(X) - A.X;
				const double Pz = double(Z) - A.Z;
				const double Length = Dx * Dx + Dz * Dz;
				const double T = Length > 0.0 ? std::clamp((Px * Dx + Pz * Dz) / Length, 0.0, 1.0) : 0.0;
				const double U = Px - T * Dx;
				const double V = Pz - T * Dz;
				if (U * U + V * V <= double(Radius) * Radius)
				{
					return nullptr;
				}
				A = B;
			}
			return Candidate;
		}

		// Cut a trajectory at horizontal faces and every footprint crossing.
		// Midpoint membership resolves overlaps, concave shorelines and dry masks
		// just like the actor probes. Adjacent wet intervals are coalesced.
		template<class Visitor>
		void Trace(float X, float Y, float Z, float X1, float Y1, float Z1, Visitor Emit) const
		{
			const float DX=X1-X, DY=Y1-Y, DZ=Z1-Z;
			if (!Finite(DX) || !Finite(DY) || !Finite(DZ) || DX*DX+DY*DY+DZ*DZ < 1.e-12f) return;
			xr_vector<float> Cuts;
			const float R = 0.5f * std::max(std::abs(DX), std::abs(DZ));
			Visit(X+DX*0.5f, std::min(Y,Y1), std::max(Y,Y1), Z+DZ*0.5f, R, [&](const Volume& V)
			{
				if (Cuts.empty()) { Cuts.push_back(0); Cuts.push_back(1); }
				auto Cut = [&](float T){ if (T>0.f && T<1.f) Cuts.push_back(T); };
				if (DY != 0.f) { Cut((V.Bottom-Y)/DY); Cut((V.Surface-Y)/DY); }
				Point A=V.Points.back();
				for (Point B : V.Points)
				{
					const double U=double(B.X)-A.X, W=double(B.Z)-A.Z;
					const double Det=DX*W-DZ*U;
					if (Det != 0.0)
					{
						const double Q=((A.X-X)*DZ-(A.Z-Z)*DX)/Det;
						if (Q>=0.0 && Q<=1.0) Cut(float(((A.X-X)*W-(A.Z-Z)*U)/Det));
					}
					A=B;
				}
				return false;
			});
			if (Cuts.empty()) return;
			std::sort(Cuts.begin(), Cuts.end());
			float Start=-1.f;
			for (size_t I=1; I<Cuts.size(); ++I)
			{
				const float T=(Cuts[I]+Cuts[I-1])*0.5f;
				if (Cuts[I]<=Cuts[I-1]) continue;
				if (At(X+T*DX,Y+T*DY,Z+T*DZ))
				{
					if (Start<0) Start=Cuts[I-1];
				}
				else if (Start>=0)
				{
					if (!Emit(Start,Cuts[I-1])) return;
					Start=-1.f;
				}
			}
			if (Start>=0) Emit(Start,1.f);
		}

		// Split at the next actual boundary, including the floor and ceiling of dry voids.
		template<class Visitor>
		void Column(float X, float Low, float High, float Z, Visitor Emit) const
		{
			if (!Finite(Low) || !Finite(High))
			{
				return;
			}
			while (Low < High)
			{
				float Next = High;
				const Volume* Winner = nullptr;
				Visit(X, Low, High, Z, 0, [&](const Volume& V)
				{
					if (V.Surface <= Low || V.Bottom >= Next || !Contains(V, X, Z))
					{
						return false;
					}
					if (V.Bottom > Low)
					{
						Next = V.Bottom;
					}
					else if (Better(V, Winner))
					{
						Winner = &V;
						Next = std::min(Next, V.Surface);
					}
					return false;
				});
				if (Winner && Winner->Density > 0 && !Emit(*Winner, Low, Next))
				{
					break;
				}
				Low = Next;
			}
		}
	};
}
