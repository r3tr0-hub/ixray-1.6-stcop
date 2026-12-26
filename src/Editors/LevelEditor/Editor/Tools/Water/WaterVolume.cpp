#include "stdafx.h"
#include "WaterTools.h"

namespace WaterEditor
{
constexpr u32 VolumeChunk = 0x5741;
constexpr u32 VolumeVersion = 2;

static Fvector At(WaterVolumes::Point P, float Y)
{
	return Fvector().set(P.X, Y, P.Z);
}
} // namespace WaterEditor

CWaterVolume::CWaterVolume(void* Data, const char* Name)
	: CCustomObject(Data, Name)
{
	FClassID = OBJCLASS_WATER;
	FScale.set(1, 3, 1);
	Local.Density = 1000;
	Local.Drag = 3;
	Local.AngularDrag = 2;
	Local.Points = {{-2, -2}, {2, -2}, {2, 2}, {-2, 2}};
	UpdateTransform(true);
}

void CWaterVolume::MoveTo(const Fvector& Position, const Fvector&)
{
	SetPosition(Position);
	UpdateTransform(true);
}

void CWaterVolume::OnUpdateTransform()
{
	// Tilted fluids are not representable by the runtime format.
	FRotation.x = FRotation.z = 0.f;
	FScale.x = std::max(FScale.x, 0.001f);
	FScale.y = std::max(FScale.y, 0.001f);
	FScale.z = std::max(FScale.z, 0.001f);
	CCustomObject::OnUpdateTransform();
	Bounds.invalidate();
	World.Points.clear();
	World.Surface = FPosition.y;
	World.Bottom = FPosition.y - FScale.y;
	for (auto P : Local.Points)
	{
		Fvector TopPoint;
		FTransform.transform_tiny(TopPoint, WaterEditor::At(P, 0));
		World.Points.push_back({TopPoint.x, TopPoint.z});
		Bounds.modify(TopPoint);
		TopPoint.y = World.Bottom;
		Bounds.modify(TopPoint);
	}
	WaterGeometry::Triangulate(World.Points, Top);
}

WaterVolumes::Volume CWaterVolume::WorldVolume() const
{
	auto V = Local;
	V.Surface = World.Surface;
	V.Bottom = World.Bottom;
	V.Points = World.Points;
	return V;
}

void CWaterVolume::SetWorldVolume(const WaterVolumes::Volume& Volume)
{
	Local = Volume;
	WaterGeometry::Bounds Box(Volume.Points);
	FPosition.set((Box.MinX + Box.MaxX) * 0.5f, Volume.Surface, (Box.MinZ + Box.MaxZ) * 0.5f);
	FRotation.set(0, 0, 0);
	FScale.set(1, Volume.Surface - Volume.Bottom, 1);
	for (auto& P : Local.Points)
	{
		P.X -= FPosition.x;
		P.Z -= FPosition.z;
	}
	UpdateTransform(true);
}

WaterVolumes::Point CWaterVolume::ToLocal(const Fvector& P) const
{
	Fvector L;
	FITransform.transform_tiny(L, P);
	return {L.x, L.z};
}

bool CWaterVolume::GetBox(Fbox& Box)
{
	Box.set(Bounds);
	return Box.is_valid();
}

bool CWaterVolume::GetUTBox(Fbox& Box)
{
	Box.invalidate();
	for (auto P : Local.Points)
	{
		Box.modify(WaterEditor::At(P, 0));
		Box.modify(WaterEditor::At(P, -1));
	}
	return Box.is_valid();
}

bool CWaterVolume::FrustumPick(const CFrustum& Frustum)
{
	u32 Mask = u32(-1);
	return Frustum.testAABB(&Bounds.min.x, Mask) != fcvNone;
}

bool CWaterVolume::RayPick(float& Distance, const Fvector& Start, const Fvector& Direction, SRayPickInfo* Info)
{
	if (!LTools || LTools->GetTarget() != OBJCLASS_WATER)
	{
		return false;
	}
	const float Limit = Distance;
	if (std::abs(Direction.y) > 1e-7f)
	{
		for (float Y : {World.Surface, World.Bottom})
		{
			float T = (Y - Start.y) / Direction.y;
			if (T >= 0 && T < Distance && WaterVolumes::Contains(World, Start.x + T * Direction.x, Start.z + T * Direction.z))
			{
				Distance = T;
			}
		}
	}
	const auto& L = World.Points;
	for (size_t I = 0; I < L.size(); ++I)
	{
		auto A = L[I];
		auto B = L[(I + 1) % L.size()];
		const float DX = B.X - A.X;
		const float DZ = B.Z - A.Z;
		const float Den = Direction.x * DZ - Direction.z * DX;
		if (std::abs(Den) < 1e-7f)
		{
			continue;
		}
		const float T = ((A.X - Start.x) * DZ - (A.Z - Start.z) * DX) / Den;
		const float U = ((A.X - Start.x) * Direction.z - (A.Z - Start.z) * Direction.x) / Den;
		const float Y = Start.y + T * Direction.y;
		if (T >= 0 && T < Distance && U >= 0 && U <= 1 && Y >= World.Bottom && Y <= World.Surface)
		{
			Distance = T;
		}
	}
	if (Info && Distance < Limit)
	{
		Info->s_obj = this;
		Info->pt.mad(Start, Direction, Distance);
		Info->inf.range = Distance;
	}
	return Distance < Limit;
}

void CWaterVolume::Render(int Priority, bool Alpha)
{
	if (Priority != 1 || !Alpha || !LTools || LTools->GetTarget() != OBJCLASS_WATER)
	{
		return;
	}
	using WaterEditor::At;
	RCache.set_xform_world(Fidentity);
	const u32 Edge = Locked() ? 0xFFFF4040 : Selected()		  ? 0xFFFFDE63
										 : Local.Density == 0 ? 0xFFFF9658
															  : 0xFF49DBFF;
	const u32 Fill = (Edge & 0x00FFFFFFu) | (Selected() ? 0x46000000u : 0x23000000u);
	const float Y = World.Surface + 0.012f;
	const float Bottom = World.Bottom;
	const auto& L = World.Points;
	EDevice->SetShader(GEditorDraw.SelectionShader);
	for (const auto& T : Top)
	{
		DU_impl.DrawFace(At(T[0], Y), At(T[2], Y), At(T[1], Y), Fill, Edge, true, false);
	}
	for (size_t I = 0; I < L.size(); ++I)
	{
		auto A = L[I];
		auto B = L[(I + 1) % L.size()];
		DU_impl.DrawFace(At(A, Y), At(B, Y), At(B, Bottom), Fill, Edge, true, false);
		DU_impl.DrawFace(At(A, Y), At(B, Bottom), At(A, Bottom), Fill, Edge, true, false);
	}
	EDevice->SetShader(GEditorDraw.WireShader);
	for (size_t I = 0; I < L.size(); ++I)
	{
		auto A = L[I];
		auto B = L[(I + 1) % L.size()];
		DU_impl.DrawLine(At(A, Y), At(B, Y), Edge);
		DU_impl.DrawLine(At(A, Bottom), At(B, Bottom), Edge);
		DU_impl.DrawLine(At(A, Y), At(A, Bottom), Edge);
		if (Selected())
		{
			DU_impl.DrawRomboid(At(A, Y), 0.14f, I == 0 ? 0xFF55FF75 : Edge);
		}
	}
	if (Selected())
	{
		Fvector End;
		End.add(GetPosition(), Fvector().set(Local.FlowX, Local.FlowY, Local.FlowZ));
		DU_impl.DrawLine(GetPosition(), End, 0xFF69FFBE);
		DU_impl.DrawRomboid(End, 0.12f, 0xFF69FFBE);
	}
}

void CWaterVolume::FillProp(const char* Prefix, PropItemVec& Items)
{
	CCustomObject::FillProp(Prefix, Items);
	PHelper().CreateCaption(Items, PrepareKey(Prefix, "Water\\ID"), xr_string::ToString(Local.Id).c_str());
	PHelper().CreateCaption(Items, PrepareKey(Prefix, "Water\\Coordinates"), "Position Y = surface, scale Y = depth. Yaw only.");
	PHelper().CreateNumeric(Items, PrepareKey(Prefix, "Water\\Priority"), &Local.Priority, -100000, 100000);
	PHelper().CreateFloat(Items, PrepareKey(Prefix, "Water\\Density (0 = dry)"), &Local.Density, 0, 50000, 1, 2);
	PHelper().CreateFloat(Items, PrepareKey(Prefix, "Water\\Linear drag"), &Local.Drag, 0, 100, 0.1f, 3);
	PHelper().CreateFloat(Items, PrepareKey(Prefix, "Water\\Angular drag"), &Local.AngularDrag, 0, 100, 0.1f, 3);
	PHelper().CreateFloat(Items, PrepareKey(Prefix, "Water\\Flow X"), &Local.FlowX, -100, 100, 0.1f, 3);
	PHelper().CreateFloat(Items, PrepareKey(Prefix, "Water\\Flow Y"), &Local.FlowY, -100, 100, 0.1f, 3);
	PHelper().CreateFloat(Items, PrepareKey(Prefix, "Water\\Flow Z"), &Local.FlowZ, -100, 100, 0.1f, 3);
	PHelper().CreateFloat(Items, PrepareKey(Prefix, "Water\\Damage per second"), &Local.Damage, 0, 1000, 0.001f, 4);
	PHelper().CreateNumeric(Items, PrepareKey(Prefix, "Water\\Visual profile"), &Local.VisualProfile, 0u, 255u);
	PHelper().CreateNumeric(Items, PrepareKey(Prefix, "Water\\Sound profile"), &Local.SoundProfile, 0u, 255u);
	PHelper().CreateFloat(Items, PrepareKey(Prefix, "Water\\Motion\\Downward range (m, 0 = fixed)"), &Local.Travel, 0, 1000, 0.05f, 3);
	PHelper().CreateFloat(Items, PrepareKey(Prefix, "Water\\Motion\\Speed (m per second)"), &Local.Rate, 0.001f, 20, 0.05f, 3);
	PHelper().CreateCaption(Items, PrepareKey(Prefix, "Water\\Motion\\Limits"), "Isolated axis-aligned rectangle. Author the highest surface.");
	PHelper().CreateCaption(Items, PrepareKey(Prefix, "Water\\Surface object"), SourceObject.size() ? *SourceObject : "Not bound");
	if (!SourceObject.size())
	{
		PHelper().CreateBool(Items, PrepareKey(Prefix, "Water\\External surface verified"), &ExternalSurface);
	}
	else
	{
		PHelper().CreateBool(Items, PrepareKey(Prefix, "Water\\Unused surface is decorative"), &DecorativeRemainder);
	}
}

void CWaterVolume::SaveStream(IWriter& Output)
{
	CCustomObject::SaveStream(Output);
	Output.open_chunk(WaterEditor::VolumeChunk);
	Output.w_u32(WaterEditor::VolumeVersion);
	Output.w_u32(Local.Id);
	Output.w_s32(Local.Priority);
	Output.w_float(Local.Density);
	Output.w_float(Local.Drag);
	Output.w_float(Local.AngularDrag);
	Output.w_float(Local.FlowX);
	Output.w_float(Local.FlowY);
	Output.w_float(Local.FlowZ);
	Output.w_float(Local.Damage);
	Output.w_u32(Local.VisualProfile);
	Output.w_u32(Local.SoundProfile);
	Output.w_u32(u32(Local.Points.size()));
	for (auto P : Local.Points)
	{
		Output.w_float(P.X);
		Output.w_float(P.Z);
	}
	Output.w_u8((ExternalSurface ? 1 : 0) | (DecorativeRemainder ? 2 : 0));
	Output.w_stringZ(SourceObject);
	Output.w_stringZ(SourceMesh);
	Output.w_stringZ(SourceSurface);
	Output.w_float(Local.Travel);
	Output.w_float(Local.Rate);
	Output.close_chunk();
}

bool CWaterVolume::LoadStream(IReader& Input)
{
	if (!CCustomObject::LoadStream(Input))
	{
		return false;
	}
	const u32 Length = Input.find_chunk(WaterEditor::VolumeChunk);
	if (Length < 56 || Length > Input.elapsed())
	{
		return false;
	}
	const u32 Version = Input.r_u32();
	if (Version < 1 || Version > WaterEditor::VolumeVersion) return false;
	Local.Id = Input.r_u32();
	Local.Priority = Input.r_s32();
	Local.Density = Input.r_float();
	Local.Drag = Input.r_float();
	Local.AngularDrag = Input.r_float();
	Local.FlowX = Input.r_float();
	Local.FlowY = Input.r_float();
	Local.FlowZ = Input.r_float();
	Local.Damage = Input.r_float();
	Local.VisualProfile = Input.r_u32();
	Local.SoundProfile = Input.r_u32();
	const u32 Count = Input.r_u32();
	if (Count < 3 || Count > 512 || Length < 56 + 8 * Count)
	{
		return false;
	}
	Local.Points.resize(Count);
	for (auto& P : Local.Points)
	{
		P.X = Input.r_float();
		P.Z = Input.r_float();
	}
	const u8 Flags = Input.r_u8();
	ExternalSurface = (Flags & 1) != 0;
	DecorativeRemainder = (Flags & 2) != 0;
	size_t Left = Length - 53 - 8 * Count;
	for (shared_str* Name : {&SourceObject, &SourceMesh, &SourceSurface})
	{
		const auto* Text = static_cast<const char*>(Input.pointer());
		const auto* Zero = static_cast<const char*>(std::memchr(Text, 0, Left));
		if (!Zero || Zero - Text > 1023)
		{
			return false;
		}
		size_t Bytes = size_t(Zero - Text) + 1;
		Input.r_stringZ(*Name);
		Left -= Bytes;
	}
	Local.Travel = 0.f;
	Local.Rate = 0.45f;
	if (Version >= 2)
	{
		if (Left != 8) return false;
		Local.Travel = Input.r_float();
		Local.Rate = Input.r_float();
		Left -= 8;
	}
	UpdateTransform(true);
	return Left == 0;
}
