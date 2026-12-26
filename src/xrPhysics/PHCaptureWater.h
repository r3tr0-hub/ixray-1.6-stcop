#pragma once

class IPHCapture;

// Keep the generic script/drag capture ABI intact. An action is only
// consumed while an opt-in single-body prop is held by the local actor.
enum class EWaterCarryAction : unsigned char { Release, Throw, Turn, Tilt };
XRPHYSICS_API bool phcapture_water_action(IPHCapture* capture, EWaterCarryAction action);
