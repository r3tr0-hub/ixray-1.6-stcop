#pragma once

#include "../../../../../Common/WaterVolumes.h"
#include "WaterGeometry.h"

namespace WaterEditor
{
bool IsWaterSurface(CSurface* Surface);
}

class CWaterVolume final : public CCustomObject
{
public:
	CWaterVolume(void* Data, const char* Name);

	bool CanAttach() override { return false; }
	void MoveTo(const Fvector& Position, const Fvector& Up) override;
	void OnUpdateTransform() override;
	bool GetBox(Fbox& Box) override;
	bool GetUTBox(Fbox& Box) override;
	bool FrustumPick(const CFrustum& Frustum) override;
	bool RayPick(float& Distance, const Fvector& Start, const Fvector& Direction, SRayPickInfo* Info) override;
	void Render(int Priority, bool Alpha) override;
	void FillProp(const char* Prefix, PropItemVec& Items) override;
	void SaveStream(IWriter& Output) override;
	bool LoadStream(IReader& Input) override;

	WaterVolumes::Volume WorldVolume() const;
	void SetWorldVolume(const WaterVolumes::Volume& Volume);
	WaterVolumes::Point ToLocal(const Fvector& P) const;
	const WaterGeometry::Loop& Outline() const { return World.Points; }

	// The transform places the pivot on the surface. Y scale stores depth.
	WaterVolumes::Volume Local = {};
	shared_str SourceObject;
	shared_str SourceMesh;
	shared_str SourceSurface;
	bool ExternalSurface = false;
	bool DecorativeRemainder = false;

private:
	WaterVolumes::Volume World = {};
	WaterGeometry::Triangles Top;
	Fbox Bounds;
};

class ESceneWaterTool final : public ESceneCustomOTool
{
public:
	enum class Mode : int
	{
		Box,
		Vertices,
		Bind,
		Trace
	};

	ESceneWaterTool()
		: ESceneCustomOTool(OBJCLASS_WATER) {}

	const char* ClassName() override { return "water"; }
	const char* ClassDesc() override { return "Water"; }
	int RenderPriority() override { return 11; }
	void Clear(bool Specific = false) override;
	bool IsNeedSave() override { return true; }
	bool can_use_inifile() override { return false; }
	bool LoadStream(IReader& Input) override;
	CCustomObject* CreateObject(void* Data, const char* Name) override;
	bool _AppendObject(CCustomObject* Object) override;
	bool Validate(bool FullBuild) override;
	bool Export(const char* Path) override;
	void Import();
	CWaterVolume* SelectedVolume();
	void PickSurface(bool Trace);
	void SetMode(Mode Target);
	float Depth = 3.f;
	Mode Current = Mode::Box;
	void OnDeactivate() override
	{
		Current = Mode::Box;
		ESceneCustomOTool::OnDeactivate();
	}

private:
	void CreateControls() override;
	bool Collect(xr_vector<WaterVolumes::Volume>& Volumes);
	CWaterVolume* Add(const WaterVolumes::Volume& Volume);
	u32 NextId = 1;
};
