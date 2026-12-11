#include "stdafx.h"
#include <chrono>

 TUI_ControlObjectAdd::TUI_ControlObjectAdd(int st, int act, ESceneToolBase* parent):TUI_CustomControl(st,act,parent)
{
}

bool  TUI_ControlObjectAdd::Start(TShiftState Shift)
{
   if (Shift==ssRBOnly){ ExecCommand(COMMAND_SHOWCONTEXTMENU,OBJCLASS_SCENEOBJECT); return false;}
	PROF_EVENT("Static object Add")
	static const bool LogTimings = strstr(Core.Params, "-le_add_timings") != nullptr;
	using Clock = std::chrono::steady_clock;
	using Milliseconds = std::chrono::duration<double, std::milli>;
	const auto Started = LogTimings ? Clock::now() : Clock::time_point{};

    UIObjectTool* fraObject = (UIObjectTool*)parent_tool->pForm; VERIFY(fraObject);
	Fvector p,n;

	if (!LUI->PickGround(p, EContext.UI->m_CurrentRStart, EContext.UI->m_CurrentRDir, 1, &n))
	{
		return false;
	}

	const auto Picked = LogTimings ? Clock::now() : Clock::time_point{};
    { // pick already executed (see top)
		ESceneObjectTool* ot = smart_cast<ESceneObjectTool*>(parent_tool);
    	const char* N;
        if (ot->IsAppendRandomActive()&&ot->m_AppendRandomObjects.size()){
        	N = ot->m_AppendRandomObjects[Random.randI(ot->m_AppendRandomObjects.size())].c_str();  
        }else{
            N = ((UIObjectTool*)parent_tool->pForm)->Current();
            if(!N){
                ELog.DlgMsg(mtInformation,"Nothing selected.");
                return false;
            }
        }

        string256 namebuffer;
        Scene->GenObjectName(OBJCLASS_SCENEOBJECT, namebuffer, N);
        CSceneObject *obj = new CSceneObject((LPVOID)0,namebuffer);
        CEditableObject* ref = obj->SetReference(N);
        if (!ref){
        	ELog.DlgMsg(mtError,"TUI_ControlObjectAdd:: Can't load reference object.");
        	xr_delete(obj);
        	return false;
        }

        if (ot->IsAppendRandomActive())
        {
            Fvector S;
            Fvector p;
            p.set(Random.randF(ot->m_AppendRandomMinRotation.x, ot->m_AppendRandomMaxRotation.x),
                Random.randF(ot->m_AppendRandomMinRotation.y, ot->m_AppendRandomMaxRotation.y),
                Random.randF(ot->m_AppendRandomMinRotation.z, ot->m_AppendRandomMaxRotation.z));
            obj->SetRotation(p);
            Fvector s;
            if (ot->IsAppendRandomScaleProportional()) {
                s.x = Random.randF(ot->m_AppendRandomMinScale.x, ot->m_AppendRandomMaxScale.x);
                s.set(s.x, s.x, s.x);
            }
            else {
                s.set(Random.randF(ot->m_AppendRandomMinScale.x, ot->m_AppendRandomMaxScale.x),
                    Random.randF(ot->m_AppendRandomMinScale.y, ot->m_AppendRandomMaxScale.y),
                    Random.randF(ot->m_AppendRandomMinScale.z, ot->m_AppendRandomMaxScale.z));
            }
            obj->SetScale(s);
        }
        obj->MoveTo(p,n);

		const auto BeforeSelection = LogTimings ? Clock::now() : Clock::time_point{};
        Scene->SelectObjects(false,OBJCLASS_SCENEOBJECT);
		const auto BeforeAppend = LogTimings ? Clock::now() : Clock::time_point{};
        Scene->AppendObject( obj );
		const auto Appended = LogTimings ? Clock::now() : Clock::time_point{};
		if (LogTimings)
		{
			// Input is handled while drawing the UI, after the current viewport image was rendered.
			// The next redraw callback runs after the following presentation on the UI thread.
			EContext.UI->CommandList[TUI::ECommandListID::NextFrame].push_back(
				[Started, Picked, BeforeSelection, BeforeAppend, Appended]()
				{
					const auto AfterRedraw = Clock::now();
					Msg("* LE_ADD_TIMING pick_ms=%.3f setup_ms=%.3f deselect_ms=%.3f append_ms=%.3f next_redraw_ms=%.3f",
						Milliseconds(Picked - Started).count(), Milliseconds(BeforeSelection - Picked).count(),
						Milliseconds(BeforeAppend - BeforeSelection).count(), Milliseconds(Appended - BeforeAppend).count(),
						Milliseconds(AfterRedraw - Started).count());
				});
		}
        if (Shift&ssCtrl) 
        	ExecCommand(COMMAND_SHOW_PROPERTIES);
        if (!(Shift&ssAlt)) 
        	ResetActionToSelect();
    }
    return false;
}

void  TUI_ControlObjectAdd::Move(TShiftState _Shift)
{
}
bool  TUI_ControlObjectAdd::End(TShiftState _Shift)
{
    return true;
}


