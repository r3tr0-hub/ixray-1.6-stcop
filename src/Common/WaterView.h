#pragma once

class IGame_Level;

// Render-thread readback for the primary SP camera. The value in metres is
// independent of actor breathing and stays zero in other viewer contexts.
namespace WaterView
{
	// Shared tail of cb_frame in common_decl.hlsli. No persistent pointers
	// to level, actor or physics data cross the game/render thread boundary.
	struct Effects
	{
		static constexpr unsigned PlaneLimit = 4;
		static constexpr unsigned RippleLimit = 12;
		Fvector4 Control; // plane count, ripple count, immersion blend, turbidity
		Fvector4 Camera;  // camera depth, wet lens, horizontal flow (XZ)
		Fvector4 Rect[PlaneLimit];  // min XZ, max XZ
		Fvector4 Level[PlaneLimit]; // authored Y, offset Y, reserved
		Fvector4 Origin[RippleLimit]; // world XYZ, ring age in seconds
		Fvector4 Shape[RippleLimit]; // direction XZ, amplitude, signed size (-wake)
	};
	ENGINE_API void Publish(const IGame_Level* Owner, const Effects& Frame);
	ENGINE_API void Read(Effects& Frame);
	ENGINE_API float Depth();
}
