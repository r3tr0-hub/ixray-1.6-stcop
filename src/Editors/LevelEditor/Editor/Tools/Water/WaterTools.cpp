#include "stdafx.h"
#include "WaterTools.h"
#include "../../../../../xrServerEntities/xrServer_Objects_ALife.h"

namespace WaterEditor
{
using namespace WaterGeometry;

static bool IsWater(CSceneObject& Object, CSurface* Surface)
{
	if (!Surface || !Object.GetReference() || Object.IsDynamic())
	{
		return false;
	}
	// The rendered instance may have material overrides.
	const auto& Base = Object.GetReference()->m_Surfaces;
	for (size_t I = 0; I < Base.size() && I < Object.m_Surfaces.size(); ++I)
	{
		if (Base[I] == Surface)
		{
			Surface = Object.m_Surfaces[I];
			break;
		}
	}
	return IsWaterSurface(Surface);
}

bool IsWaterSurface(CSurface* Surface)
{
	if (!Surface || !Surface->_GameMtlName() || !Surface->_ShaderName())
	{
		return false;
	}
	const int Id = Surface->_GameMtl();
	auto* Material = Id != GAMEMTL_NONE_ID ? GameMaterialLibraryEditors->GetMaterialByID(Id) : nullptr;
	return (Material && Material->Flags.is(SGameMtl::flLiquid)) || std::strstr(Surface->_ShaderName(), "water");
}

static void ReadSkin(CSceneObject& Object, CEditableMesh& Mesh, CSurface* Surface, float Y, Triangles& Faces, u32 Picked, size_t& Seed)
{
	const auto It = Mesh.m_SurfFaces.find(Surface);
	if (It == Mesh.m_SurfFaces.end())
	{
		return;
	}
	for (int Index : It->second)
	{
		Fvector W[3];
		Object.GetReference()->GetFaceWorld(Object._Transform(), &Mesh, Index, W);
		if (std::abs(W[0].y - Y) > 0.01f || std::abs(W[1].y - Y) > 0.01f || std::abs(W[2].y - Y) > 0.01f)
		{
			continue;
		}
		Triangle T = {{{W[0].x, W[0].z}, {W[1].x, W[1].z}, {W[2].x, W[2].z}}};
		if (std::abs(Cross(T[0], T[1], T[2])) < 1e-10)
		{
			continue;
		}
		if (u32(Index) == Picked)
		{
			Seed = Faces.size();
		}
		Faces.push_back(T);
	}
}

struct Binding
{
	Triangles Skin;
	Triangles Footprints;
	bool DecorativeRemainder = false;
};
using Bindings = xr_map<std::tuple<xr_string, xr_string, xr_string, float>, Binding>;

static bool ReadBinding(const CWaterVolume& Object, const Volume& V, Triangles& Skin)
{
	auto* Static = static_cast<CSceneObject*>(Scene->FindObjectByName(*Object.SourceObject, OBJCLASS_SCENEOBJECT));
	if (!Static || Static->IsDeleted() || (!Static->GetReference() && !Static->StreamIn()) || !Static->Meshes())
	{
		ELog.Msg(mtError, "Water #%u: unavailable static object '%s'. Bind the volume again.", V.Id, *Object.SourceObject);
		return false;
	}
	for (CEditableMesh* Mesh : *Static->Meshes())
	{
		if (Mesh->m_Name != Object.SourceMesh)
		{
			continue;
		}
		for (const auto& Entry : Mesh->m_SurfFaces)
		{
			auto* Surface = Entry.first;
			if (Surface && Surface->_Name() && Object.SourceSurface == Surface->_Name() && IsWater(*Static, Surface))
			{
				size_t Unused = 0;
				ReadSkin(*Static, *Mesh, Surface, V.Surface, Skin, u32(-1), Unused);
			}
		}
	}
	return true;
}

static bool CheckBinding(const CWaterVolume& Object, const Volume& V, Bindings& Cache)
{
	if (V.Density == 0)
	{
		return true;
	}
	if (!Object.SourceObject.size())
	{
		if (Object.ExternalSurface)
		{
			ELog.Msg(mtWarning, "Water #%u: external surface. Verify height and boundaries in game.", V.Id);
			return true;
		}
		ELog.Msg(mtError, "Water #%u: bind a water face. For precompiled maps verify the external surface manually.", V.Id);
		return false;
	}

	if (!Object.SourceMesh.size() || !Object.SourceSurface.size())
	{
		ELog.Msg(mtError, "Water #%u: incomplete binding. Bind the volume again.", V.Id);
		return false;
	}
	auto& Group = Cache[{*Object.SourceObject, *Object.SourceMesh, *Object.SourceSurface, V.Surface}];
	auto& Skin = Group.Skin;
	if (Skin.empty() && !ReadBinding(Object, V, Skin))
	{
		return false;
	}
	Triangles Top;
	if (Skin.empty() || !Triangulate(V.Points, Top))
	{
		ELog.Msg(mtError, "Water #%u: check mesh, shader, material and surface Y (%.3f m).", V.Id, V.Surface);
		return false;
	}
	double Missing = 0;
	if (!Covered(Top, Skin, Missing))
	{
		if (Missing < 0)
		{
			ELog.Msg(mtError, "Water #%u: too many intersections. Split the footprint before exporting.", V.Id);
		}
		else
		{
			ELog.Msg(mtError, "Water #%u: %.5f m2 outside the bound surface. Adjust the footprint or rebind.", V.Id, Missing);
		}
		return false;
	}
	Group.Footprints.insert(Group.Footprints.end(), Top.begin(), Top.end());
	Group.DecorativeRemainder |= Object.DecorativeRemainder;
	return true;
}

static void ReportNeighbours(const xr_vector<Volume>& Volumes)
{
	struct Entry
	{
		Bounds Box;
		const Volume* V;
	};
	xr_vector<Entry> Sorted;
	for (const Volume& V : Volumes)
	{
		Sorted.push_back({Bounds(V.Points), &V});
	}
	std::sort(Sorted.begin(), Sorted.end(), [](const Entry& A, const Entry& B)
			  { return A.Box.MinX < B.Box.MinX; });
	for (size_t I = 0; I < Sorted.size(); ++I)
	{
		auto& A = *Sorted[I].V;
		for (size_t J = I + 1; J < Sorted.size() && Sorted[J].Box.MinX <= Sorted[I].Box.MaxX + 0.05f; ++J)
		{
			auto& B = *Sorted[J].V;
			if (!Sorted[I].Box.Near(Sorted[J].Box, 0.05f))
			{
				continue;
			}
			auto Pair = Classify(A, B);
			if (Pair == Relation::Gap && A.Density > 0 && B.Density > 0)
			{
				ELog.Msg(mtWarning, "Water #%u / #%u: horizontal gap under 5 cm.", A.Id, B.Id);
			}
			else if (Pair == Relation::Overlap)
			{
				auto& Winner = (A.Priority > B.Priority || (A.Priority == B.Priority && A.Id < B.Id)) ? A : B;
				if (A.Priority == B.Priority || ((A.Density == 0 || B.Density == 0) && Winner.Density > 0))
				{
					ELog.Msg(mtWarning, "Water #%u / #%u overlap. #%u wins. Check priorities and dry cuts.", A.Id, B.Id, Winner.Id);
				}
			}
		}
	}
}
} // namespace WaterEditor

void ESceneWaterTool::Clear(bool Specific)
{
	ESceneCustomOTool::Clear(Specific);
	NextId = 1;
	Current = Mode::Box;
}

// The lab's source generator cannot serialize branch-specific server entities.
// Materialize its small versioned fixture once using the same factory as Add Spawn.
// After the first Save the editor owns these records in the ordinary spawn.part.
bool ESceneWaterTool::LoadStream(IReader& Input)
{
	if (!ESceneCustomOTool::LoadStream(Input))
	{
		return false;
	}
	const u32 Bytes = Input.find_chunk(0x5742);
	if (!Bytes || Scene->m_LevelOp.m_FNLevelPath != "water_lab" || Scene->ObjCount(OBJCLASS_SPAWNPOINT))
	{
		return true;
	}
	if (Bytes < 8 || Bytes > Input.elapsed() || Input.r_u32() != 1)
	{
		return false;
	}
	const u32 Count = Input.r_u32();
	if (Count < 2 || Count > 402 || Bytes != 8 + Count * 24)
	{
		return false;
	}
	constexpr const char* Visuals[] = {
		"dynamics\\box\\box_wood_01", "dynamics\\fence\\wooden_board_01_2m", "dynamics\\balon\\bochka_close_1", "dynamics\\box\\box_metall_01",
		"dynamics\\scene_objects\\hospital\\hospital_wooden_board_01", "dynamics\\box\\box_metall_01", "dynamics\\box\\box_metall_01",
		"water_lab\\pontoon", "water_lab\\lift", "water_lab\\float", "water_lab\\pair", "water_lab\\barrel"
	};
	xr_vector<xr_unique_ptr<CSpawnPoint>> Objects;
	for (u32 I = 0; I < Count; ++I)
	{
		const u32 Kind = Input.r_u32();
		Fvector Position;
		Input.r_fvector3(Position);
		const float Pitch = Input.r_float();
		const float Mass = Input.r_float();
		if ((I < 2 ? Kind != I : Kind < 2 || Kind >= 2 + std::size(Visuals)) ||
			!WaterVolumes::InRange(Pitch, -6.29f, 6.29f) || !WaterVolumes::InRange(Mass, 0.01f, 10000.f) ||
			!WaterVolumes::InRange(Position.x, -100.f, 100.f) || !WaterVolumes::InRange(Position.y, -100.f, 100.f) ||
			!WaterVolumes::InRange(Position.z, -100.f, 100.f))
		{
			return false;
		}
		constexpr const char* Sections[] = {"water_lab_actor", "graph_point", "physic_object", "physic_object", "physic_object",
										   "physic_object", "wp_demo_raft", "wp_demo_load", "wp_demo_case",
										   "wp_lab_pontoon", "wp_lab_lift", "wp_lab_float", "wp_lab_pair", "wp_lab_barrel"};
		static_assert(std::size(Sections) == std::size(Visuals) + 2);
		const char* Section = Sections[Kind];
		string64 Name;
		xr_sprintf(Name, "water_lab_%s_%03u", Kind == 0 ? "actor" : Section, I);
		auto Spawn = xr_make_unique<CSpawnPoint>(nullptr, Name);
		if (!pSettings->section_exist(Section) || !Spawn->CreateSpawnData(Section))
		{
			ELog.Msg(mtError, "Water lab: failed to create %s. Check the original game data.", Section);
			return false;
		}
		Spawn->SetValid(true);
		Spawn->NumSetPosition(Position);
		Spawn->NumSetRotation(Fvector().set(Pitch, 0, 0));
		if (Kind >= 2)
		{
			auto* Body = smart_cast<CSE_ALifeObjectPhysic*>(Spawn->m_SpawnData.GetEntity());
			if (!Body || !Body->visual())
			{
				return false;
			}
			Body->visual()->visual_name = Visuals[Kind - 2];
			Body->type = (Kind == 4 || Kind >= 6) ? epotSkeleton : epotBox;
			Body->mass = Mass;
			if (Kind == 10) Body->fixed_bones = "anchor";
			Body->_flags.set(CSE_PHSkeleton::flActive, true);
		}
		Spawn->UpdateTransform(true);
		Spawn->PreExportSpawn();
		Objects.push_back(std::move(Spawn));
	}
	for (auto& Spawn : Objects)
	{
		Scene->AppendObject(Spawn.release(), false);
	}
	return true;
}

CCustomObject* ESceneWaterTool::CreateObject(void* Data, const char* Name)
{
	auto* V = new CWaterVolume(Data, Name);
	V->FParentTools = this;
	V->FScale.y = Depth;
	V->UpdateTransform(true);
	return V;
}

bool ESceneWaterTool::_AppendObject(CCustomObject* Object)
{
	auto* New = static_cast<CWaterVolume*>(Object);
	auto Used = [&](u32 Id)
	{
		return std::any_of(m_Objects.begin(), m_Objects.end(), [&](CCustomObject* O)
						   { return static_cast<CWaterVolume*>(O)->Local.Id == Id; });
	};
	auto& Id = New->Local.Id;
	if (Id == 0 || Used(Id))
	{
		while (!NextId || Used(NextId))
		{
			++NextId;
		}
		Id = NextId++;
	}
	return ESceneCustomOTool::_AppendObject(Object);
}

CWaterVolume* ESceneWaterTool::Add(const WaterVolumes::Volume& Volume)
{
	string256 Name;
	Scene->GenObjectName(OBJCLASS_WATER, Name, nullptr);
	auto* New = static_cast<CWaterVolume*>(CreateObject(nullptr, Name));
	New->SetWorldVolume(Volume);
	Scene->AppendObject(New, false);
	New->Select(true);
	return New;
}

void ESceneWaterTool::PickSurface(bool Trace)
{
	auto* Selected = SelectedVolume();
	if (!Trace && !Selected)
	{
		ELog.Msg(mtError, "Water: select one unlocked volume first.");
		return;
	}
	SRayPickInfo Pick;
	auto* Static = static_cast<CSceneObject*>(Scene->RayPickObject(EContext.UI->ZFar(), EContext.UI->m_CurrentRStart, EContext.UI->m_CurrentRDir, OBJCLASS_SCENEOBJECT, &Pick, nullptr));
	auto* Mesh = Pick.e_mesh;
	if (!Static || !Mesh || !Static->GetReference() || Pick.inf.tris_id >= Mesh->m_Faces.size())
	{
		ELog.Msg(mtError, "Water: click an existing static water surface.");
		return;
	}
	auto* Surface = Mesh->GetSurfaceByFaceID(Pick.inf.tris_id);
	if (!WaterEditor::IsWater(*Static, Surface) || !Surface->_Name())
	{
		ELog.Msg(mtError, "Water: use a liquid game material or a water shader.");
		return;
	}
	Fvector W[3];
	Static->GetReference()->GetFaceWorld(Static->_Transform(), Mesh, Pick.inf.tris_id, W);
	const float Y = W[0].y;
	if (std::abs(W[1].y - Y) > 0.01f || std::abs(W[2].y - Y) > 0.01f)
	{
		ELog.Msg(mtError, "Water: the picked triangle is not horizontal.");
		return;
	}
	g_LevelAutoBackup.Cancel();
	if (Trace)
	{
		WaterGeometry::Triangles Faces;
		size_t Seed = SIZE_MAX;
		WaterEditor::ReadSkin(*Static, *Mesh, Surface, Y, Faces, Pick.inf.tris_id, Seed);
		WaterVolumes::Volume V = {};
		V.Surface = Y;
		V.Bottom = Y - Depth;
		V.Density = 1000;
		V.Drag = 3;
		V.AngularDrag = 2;
		V.Id = 1;
		xr_string Error;
		if (!WaterGeometry::Trace(Faces, Seed, V.Points) || !WaterVolumes::Validate({V}, Error))
		{
			ELog.DlgMsg(mtError, "Water: unable to trace a single simple loop (holes, seams, too many vertices or invalid geometry). Use smaller manual volumes. %s", Error.c_str());
			return;
		}
		V.Id = 0;
		Scene->SelectObjects(false, OBJCLASS_WATER);
		Selected = Add(V);
	}
	else
	{
		Selected->FPosition.y = Y;
		Selected->UpdateTransform(true);
	}
	Selected->SourceObject = Static->FName;
	Selected->SourceMesh = Mesh->m_Name;
	Selected->SourceSurface = Surface->_Name();
	Selected->ExternalSurface = false;
	Selected->DecorativeRemainder = false;
	Scene->UndoSave();
	ExecCommand(COMMAND_UPDATE_PROPERTIES);
	SetMode(Mode::Box);
}

bool ESceneWaterTool::Collect(xr_vector<WaterVolumes::Volume>& Volumes)
{
	xr_vector<CWaterVolume*> Objects;
	for (auto* Object : m_Objects)
	{
		if (!Object->IsDeleted())
		{
			auto* V = static_cast<CWaterVolume*>(Object);
			V->UpdateTransform(true);
			Objects.push_back(V);
			Volumes.push_back(V->WorldVolume());
		}
	}
	xr_string Error;
	if (!WaterVolumes::Validate(Volumes, Error))
	{
		ELog.Msg(mtError, "Water: %s", Error.c_str());
		return false;
	}
	bool Ok = true;
	WaterEditor::Bindings Cache;
	for (size_t I = 0; I < Volumes.size(); ++I)
	{
		if (!WaterEditor::CheckBinding(*Objects[I], Volumes[I], Cache))
		{
			Ok = false;
		}
	}
	for (const auto& [Key, Group] : Cache)
	{
		double Missing = 0;
		if (!Group.DecorativeRemainder && !Group.Footprints.empty() &&
			!WaterGeometry::Covered(Group.Skin, Group.Footprints, Missing))
		{
			const auto& [Name, Mesh, Surface, Y] = Key;
			ELog.Msg(mtError, "Water: %s/%s/%s Y=%.3f: %.5f m2 without physics (-1 = too complex). Split, cover or mark unused surface as decorative.",
					 Name.c_str(), Mesh.c_str(), Surface.c_str(), Y, Missing);
			Ok = false;
		}
	}
	WaterEditor::ReportNeighbours(Volumes);
	return Ok;
}

bool ESceneWaterTool::Validate(bool)
{
	xr_vector<WaterVolumes::Volume> Volumes;
	return Collect(Volumes);
}

bool ESceneWaterTool::Export(const char* Path)
{
	xr_string Name = xr_string(Path) + "level.water";
	if (m_Objects.empty() && !FS.exist(Name.c_str()))
	{
		return true;
	}
	xr_vector<WaterVolumes::Volume> Volumes;
	if (!Collect(Volumes))
	{
		return false;
	}
	const xr_string Text = WaterVolumes::Serialize(Volumes);
	if (FS.exist(Name.c_str()))
	{
		EFS.MarkFile(Name.c_str(), true);
	}
	auto* Output = FS.w_open(Name.c_str());
	if (!Output)
	{
		return false;
	}
	Output->w(Text.data(), u32(Text.size()));
	FS.w_close(Output);
	IReader* Check = FS.r_open(Name.c_str());
	const bool Ok = Check && Check->length() == Text.size() && std::memcmp(Check->pointer(), Text.data(), Text.size()) == 0;
	if (Check)
	{
		FS.r_close(Check);
	}
	return Ok;
}

void ESceneWaterTool::Import()
{
	if (!m_Objects.empty() || !Builder.PreparePath())
	{
		ELog.DlgMsg(mtError, "Water: import needs an empty water tool and a level path.");
		return;
	}
	const auto Name = Builder.MakeLevelPath("level.water");
	IReader* Input = FS.r_open(Name.c_str());
	if (!Input)
	{
		ELog.DlgMsg(mtError, "Water: cannot open %s", Name.c_str());
		return;
	}
	xr_vector<WaterVolumes::Volume> Volumes;
	xr_string Error;
	bool Ok = WaterVolumes::Parse(static_cast<const char*>(Input->pointer()), Input->length(), Volumes, Error);
	FS.r_close(Input);
	if (!Ok)
	{
		ELog.DlgMsg(mtError, "Water: %s", Error.c_str());
		return;
	}
	for (auto& V : Volumes)
	{
		auto* New = Add(V);
		New->Select(false);
	}
	Scene->UndoSave();
	ExecCommand(COMMAND_UPDATE_PROPERTIES);
	ELog.DlgMsg(mtInformation, "Imported %u volumes. Bind wet volumes to their visible faces before exporting.", u32(Volumes.size()));
}
