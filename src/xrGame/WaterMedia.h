#pragma once

class CLevel;
namespace WaterMedia
{
	extern int Debug;
	void Frame(CLevel& Owner);
	void Environment();
	void RenderDebug();
	void Stop(CLevel& Owner);
	// Game thread. Point lies on the liquid surface. Trail is clipped to the
	// flooded part of a shot by the caller and checked again at emission.
	void Impact(const Fvector& Point, float Scale, bool Explosion = false);
	void Trail(const Fvector& From, const Fvector& To);
	u32 LastEvent();
	int EventKind(u32 Serial);
	Fvector EventPoint(u32 Serial);
	bool CameraWet();
}
