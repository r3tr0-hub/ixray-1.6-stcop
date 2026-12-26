#include "stdafx.h"
#include "WaterTools.h"

namespace WaterEditor
{
using Mode = ESceneWaterTool::Mode;

static bool Cursor(float Surface, Fvector& Hit)
{
	const Fvector& Start = EContext.UI->m_CurrentRStart;
	const Fvector& Direction = EContext.UI->m_CurrentRDir;
	if (std::abs(Direction.y) < 1e-6f)
	{
		return false;
	}
	const float T = (Surface - Start.y) / Direction.y;
	if (T <= 0 || T > EContext.UI->ZFar())
	{
		return false;
	}
	Hit.mad(Start, Direction, T);
	return true;
}

class Control final : public TUI_CustomControl
{
public:
	explicit Control(ESceneWaterTool* Tool)
		: TUI_CustomControl(estDefault, etaAdd, Tool), Owner(Tool) {}

	bool Start(TShiftState Shift) override
	{
		if (Shift == ssRBOnly)
		{
			Owner->SetMode(Mode::Box);
			return false;
		}
		const Mode Kind = Owner->Current;
		if (Kind == Mode::Box)
		{
			return TUI_CustomControl::Start(Shift);
		}
		if (Kind == Mode::Trace || Kind == Mode::Bind)
		{
			Owner->PickSurface(Kind == Mode::Trace);
			return false;
		}
		auto* Selected = Owner->SelectedVolume();
		Fvector Hit;
		if (!Selected || !Cursor(Selected->FPosition.y, Hit))
		{
			return false;
		}
		const auto& Outline = Selected->Outline();
		const WaterVolumes::Point Mouse{Hit.x, Hit.z};
		double Nearest = 1e20;
		size_t Best = 0;
		const bool Insert = (Shift & ssCtrl) != 0;
		for (size_t I = 0; I < Outline.size(); ++I)
		{
			double D = Insert ? WaterGeometry::ToSegmentSq(Mouse, Outline[I], Outline[(I + 1) % Outline.size()]) : WaterGeometry::DistanceSq(Mouse, Outline[I]);
			if (D < Nearest)
			{
				Nearest = D;
				Best = I;
			}
		}
		auto& Points = Selected->Local.Points;
		if (!Insert)
		{
			const float Threshold = std::max(0.18f, Hit.distance_to(EContext.UI->m_CurrentRStart) * 0.008f);
			if (Nearest > Threshold * Threshold)
			{
				return false;
			}
		}
		g_LevelAutoBackup.Cancel();
		if (Insert)
		{
			if (Points.size() >= 512)
			{
				ELog.Msg(mtError, "Water: at most 512 vertices per volume. Split this footprint.");
				return false;
			}
			++Best;
			Points.insert(Points.begin() + Best, Selected->ToLocal(Hit));
			Selected->UpdateTransform(true);
		}
		else if (Shift & ssAlt)
		{
			if (Points.size() > 3)
			{
				Points.erase(Points.begin() + Best);
				Selected->UpdateTransform(true);
				Scene->UndoSave();
			}
			return false;
		}
		DragId = Selected->Local.Id;
		Vertex = Best;
		Changed = Insert;
		return true;
	}

	void Move(TShiftState Shift) override
	{
		auto* V = Owner->SelectedVolume();
		Fvector Hit;
		if (V && V->Local.Id == DragId && Vertex < V->Local.Points.size() && (Shift & ssLeft) && Cursor(V->FPosition.y, Hit))
		{
			V->Local.Points[Vertex] = V->ToLocal(Hit);
			V->UpdateTransform(true);
			EContext.UI->RedrawScene();
			Changed = true;
		}
	}

	bool End(TShiftState) override
	{
		if (Changed)
		{
			Scene->UndoSave();
		}
		DragId = 0;
		Changed = false;
		return true;
	}

private:
	ESceneWaterTool* Owner;
	size_t Vertex = 0;
	u32 DragId = 0;
	bool Changed = false;
};

class Panel final : public UIToolCustom
{
public:
	explicit Panel(ESceneWaterTool* Tool)
		: Owner(Tool) {}
	void OnDrawUI() override {}

	void Draw() override
	{
		ImGui::BeginDisabled(g_LevelAutoBackup.IsToolLocked(OBJCLASS_WATER) || Scene->IsPlayInEditor());
		auto* Selected = Owner->SelectedVolume();
		const Mode Current = Owner->Current;
		ImGui::Text("Water volumes: %d", Owner->ObjCount());
		ImGui::SetNextItemWidth(-1);
		ImGui::DragFloat("##WaterDepth", &Owner->Depth, 0.05f, 0.01f, 5000.f, "New depth: %.2f m", ImGuiSliderFlags_AlwaysClamp);

		if (ImGui::Button("Place 4 x 4 m box", {-1, 0}))
		{
			Owner->SetMode(Mode::Box);
			ExecCommand(COMMAND_CHANGE_ACTION, etaAdd);
		}
		if (ImGui::Button("Trace water surface", {-1, 0}))
		{
			Owner->SetMode(Mode::Trace);
		}
		if (Current == Mode::Trace)
		{
			ImGui::TextWrapped("Click a flat water face to create one volume. Right-click to cancel.");
		}
		ImGui::Separator();
		if (Selected)
		{
			ImGui::Text("%s  #%u", Selected->GetName(), Selected->Local.Id);
			ImGui::Text("Top %.3f  Bottom %.3f", Selected->FPosition.y, Selected->FPosition.y - Selected->FScale.y);
			if (ImGui::BeginCombo("##FluidType", "Liquid presets"))
			{
				auto Preset = [&](const char* Name, float Density, float Linear, float Angular)
				{
					if (ImGui::Selectable(Name))
					{
						g_LevelAutoBackup.Cancel();
						auto& V = Selected->Local;
						V.Density = Density;
						V.Drag = Linear;
						V.AngularDrag = Angular;
						Scene->UndoSave();
						ExecCommand(COMMAND_UPDATE_PROPERTIES);
					}
				};
				Preset("Fresh water", 1000, 3, 2);
				Preset("Sea water", 1025, 3, 2);
				Preset("Thick mud", 1250, 12, 8);
				Preset("Dry cut", 0, 0, 0);
				ImGui::EndCombo();
			}
			ImGui::TextWrapped("Skin: %s", Selected->SourceObject.size() ? *Selected->SourceObject : Selected->Local.Density == 0 ? "Dry cut"
																								 : Selected->ExternalSurface	  ? "External"
																																  : "Unbound");
			if (ImGui::Button("Bind to water face", {-1, 0}))
			{
				Owner->SetMode(Mode::Bind);
			}
			if (Current == Mode::Bind)
			{
				ImGui::TextWrapped("Click a flat face to align this volume's top, keeping depth. Right-click to cancel.");
			}
			if (ImGui::Button("Edit outline", {-1, 0}))
			{
				Owner->SetMode(Mode::Vertices);
			}
			if (Current == Mode::Vertices)
			{
				ImGui::TextWrapped("Add tool: drag a corner. Ctrl-click inserts on the nearest edge. Alt-click removes. Right-click finishes.");
			}
			if (ImGui::Button("Finish / Select", {-1, 0}))
			{
				Owner->SetMode(Mode::Box);
			}
			if (ImGui::TreeNode("Coordinates (world XZ)"))
			{
				auto& Points = Selected->Local.Points;
				for (size_t I = 0; I < Points.size(); ++I)
				{
					auto P = Selected->Outline()[I];
					float Position[2] = {P.X, P.Z};
					ImGui::PushID(int(I));
					ImGui::Text("%3u", u32(I) + 1);
					ImGui::SameLine();
					ImGui::SetNextItemWidth(-1);
					if (ImGui::DragFloat2("##Corner", Position, 0.02f, -100000, 100000, "%.3f", ImGuiSliderFlags_AlwaysClamp))
					{
						g_LevelAutoBackup.Cancel();
						Points[I] = Selected->ToLocal(Fvector().set(Position[0], Selected->FPosition.y, Position[1]));
						Selected->UpdateTransform(true);
						EContext.UI->RedrawScene();
					}
					if (ImGui::IsItemDeactivatedAfterEdit())
					{
						Scene->UndoSave();
					}
					ImGui::PopID();
				}
				ImGui::TreePop();
			}
		}
		else
		{
			ImGui::TextWrapped("Select one unlocked volume. Set properties in Object Properties.");
			if (Current != Mode::Box && ImGui::Button("Cancel", {-1, 0}))
			{
				Owner->SetMode(Mode::Box);
			}
		}
		ImGui::Separator();
		if (ImGui::Button("Validate water", {-1, 0}))
		{
			bool Ok = Owner->Validate(true);
			ELog.DlgMsg(Ok ? mtInformation : mtError, Ok ? "Water volumes valid. Check log for warnings." : "Water check failed. See log.");
		}
		if (ImGui::Button("Import level.water", {-1, 0}))
		{
			Owner->Import();
		}
		if (ImGui::Button("Export level.water", {-1, 0}))
		{
			if (!Builder.PreparePath())
			{
				ELog.DlgMsg(mtError, "Set the level path first.");
			}
			else
			{
				const auto File = Builder.MakeLevelPath("level.water");
				if (!FS.exist(File.c_str()) || ELog.DlgMsg(mtConfirmation, mbYes | mbNo, "Replace %s with %d volumes?", File.c_str(), Owner->ObjCount()) == mrYes)
				{
					bool Ok = Owner->Export(Builder.m_LevelPath);
					ELog.DlgMsg(Ok ? mtInformation : mtError, Ok ? "Water export complete." : "Water export failed. See log.");
				}
			}
		}
		ImGui::EndDisabled();
	}

private:
	ESceneWaterTool* Owner;
};
} // namespace WaterEditor

void ESceneWaterTool::CreateControls()
{
	CreateDefaultControls(estDefault);
	AddControl(new WaterEditor::Control(this));
	pForm = new WaterEditor::Panel(this);
}

void ESceneWaterTool::SetMode(Mode Target)
{
	Current = Target;
	ExecCommand(COMMAND_CHANGE_ACTION, Target == Mode::Box ? etaSelect : etaAdd);
}

CWaterVolume* ESceneWaterTool::SelectedVolume()
{
	CWaterVolume* Result = nullptr;
	for (auto* O : m_Objects)
	{
		if (O->Selected() && O->Visible() && !O->Locked() && !O->IsDeleted())
		{
			if (Result)
			{
				return nullptr;
			}
			Result = static_cast<CWaterVolume*>(O);
		}
	}
	return Result;
}
