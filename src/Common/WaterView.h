#pragma once

class IGame_Level;

// Render-thread readback for the primary SP camera. The value in metres is
// independent of actor breathing and stays zero in other viewer contexts.
namespace WaterView
{
	ENGINE_API void SetDepth(const IGame_Level* Owner, float Depth);
	ENGINE_API float Depth();
}
