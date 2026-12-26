#pragma once

class IPHCapture;
class IPhysicsShellHolder;

// Keep the generic script/drag capture ABI intact. An action is only
// consumed while an opt-in single-body prop is held by the local actor.
enum class EWaterCarryAction : unsigned char { Release, Throw, Turn, Tilt };
XRPHYSICS_API bool phcapture_water_action(IPHCapture* capture, EWaterCarryAction action);
XRPHYSICS_API IPhysicsShellHolder* phcapture_water_target(IPHCapture* capture);
XRPHYSICS_API bool phcapture_water_state(IPHCapture* capture, Fmatrix& relative);
XRPHYSICS_API bool phcapture_water_restore(IPHCapture* capture, const Fmatrix& relative);
