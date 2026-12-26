#pragma once

class CLevel;
namespace WaterMedia
{
	extern int Debug;
	void Frame(CLevel& Owner);
	void Environment();
	void RenderDebug();
	void Stop(CLevel& Owner);
	u32 LastEvent();
	int EventKind(u32 Serial);
	Fvector EventPoint(u32 Serial);
	bool CameraWet();
}
