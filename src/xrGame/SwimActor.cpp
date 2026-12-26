#include "StdAfx.h"
#include "Actor.h"
#include "CharacterPhysicsSupport.h"
#include "Inventory.h"
#include "Level.h"
#include "UIGameCustom.h"
#include "../xrEngine/CameraBase.h"
#include "../xrPhysics/IPHCharacter.h"
#include "../xrPhysics/PhysicsShell.h"
#include "../xrPhysics/SwimControl.h"
#ifdef IXRAY_UNIT_TEST
#include "../xrEngine/Autotest.h"
#include "../xrEngine/xr_level_controller.h"
#endif

void CActor::LoadSwimSettings()
{
	constexpr const char* Filename = "water_actor.ltx";
	if (!FS.exist(_game_config_, Filename))
	{
		return;
	}

	string_path Path{};
	FS.update_path(Path, _game_config_, Filename);
	const CInifile Config(Path);
	const bool Classic = Config.read_if_exists<bool>("actor", "classic_movement", true);
	Swim = Classic ? ActorWater::Parameters{} : ActorWater::Parameters::SurfaceAssist();
	Swim.Inertial = Classic && Config.read_if_exists<bool>("classic", "inertial_movement", true);
	const auto Read = [&Config, Classic](const char* Name, float& Value, float Low, float High)
	{
		const float Raw = Config.read_if_exists<float>(Classic ? "classic" : "actor", Name, Value);
		if (std::isfinite(Raw))
		{
			Value = std::clamp(Raw, Low, High);
		}
	};
	Read("speed", Swim.Speed, 0.1f, 15.f);
	Read("vertical_speed", Swim.VerticalSpeed, 0.1f, 8.f);
	Read("acceleration", Swim.Acceleration, 1.f, 40.f);
	Read("braking", Swim.Braking, 1.f, 40.f);
	Read("response_time", Swim.Response, 0.03f, 2.f);
	Read("buoyancy", Swim.Buoyancy, 0.f, 3.f);
	Read("freeboard", Swim.Freeboard, 0.04f, 0.30f);
	Read("wading_penalty", Swim.WadingPenalty, 0.f, 0.90f);
	Read("idle_sink", Swim.IdleSink, 0.f, 4.f);
	const auto Common = [&Config](const char* Name)
	{
		const float Raw = Config.read_if_exists<float>("actor", Name, 0.f);
		return std::isfinite(Raw) ? std::clamp(Raw, 0.f, 1.f) : 0.f;
	};
	Swim.WeightPenalty = Common("weight_penalty");
	Swim.FatiguePenalty = Common("fatigue_penalty");
	Swim.StaminaCost = Common("stamina_cost");
	Read("breath_seconds", Swim.BreathSeconds, 1.f, 1800.f);
	Read("lung_seconds", Swim.LungSeconds, 0.f, Swim.BreathSeconds);
	Read("refill_delay", Swim.RefillDelay, 0.f, 10.f);
	Read("stroke_power", Swim.StrokePower, 1.f, 120.f);
	Read("coast_loss", Swim.CoastLoss, 0.01f, 20.f);
	Read("recovery_seconds", Swim.RecoverySeconds, 0.1f, 300.f);
	Read("drowning", Swim.Drowning, 0.f, 2.f);
	Read("drown_recovery", Swim.DrownRecovery, 0.f, 1.f);
	Read("ledge_height", Swim.LedgeHeight, 0.f, 0.70f);
	Swim.AutoExit = Config.read_if_exists<bool>(Classic ? "classic" : "actor", "auto_exit", Classic);
	Swim.AirHud = Config.read_if_exists<bool>("actor", "air_hud", true);
}

void CActor::ResetSwimControl()
{
#ifdef IXRAY_UNIT_TEST
	if (WaterTest.Stage != WaterTestRun::Phase::Inactive)
	{
		FinishWaterTest(false, "actor reset, moved externally or died");
	}
#endif
	if (SwimActive)
	{
		if (auto* Character = character_physics_support()->movement()->PHCharacter())
		{
			ActorWater::Feedback Ignored;
			Character->UpdateSwim({}, Ignored);
		}
	}
	SwimActive = false;
	WaterMode = ActorWater::State::Dry;
	SwimMoving = false;
	HeadWet = false;
	WadeScale = 1.f;
	LedgeCooldown = 0.f;
}

float CActor::SwimLedgeRise(const Fvector& Feet, float Surface, const Fvector& Input, float Radius, Fvector& DeckVelocity)
{
	if (Swim.LedgeHeight <= 0.f)
	{
		return 0.f;
	}
	Fvector Forward(Input.x, 0.f, Input.z);
	if (Forward.square_magnitude() < 0.25f)
	{
		return 0.f;
	}
	Forward.normalize();
	const float Reach = Radius + 0.40f;
	auto& Space = Level().ObjectSpace;
	collide::rq_result Hit{};
	const auto Normal = [&Space](const collide::rq_result& Contact)
	{
		Fvector N(0.f, 0.f, 0.f);
		const auto& Tris = Space.GetStaticTris();
		if (Contact.element >= 0 && static_cast<size_t>(Contact.element) < Tris.size())
		{
			const auto& Tri = Tris[Contact.element];
			const auto& V = Space.GetStaticVerts();
			N.mknormal(V[Tri.verts[0]], V[Tri.verts[1]], V[Tri.verts[2]]);
		}
		return N;
	};
	Fvector Probe(Feet.x, Surface - 0.26f, Feet.z);
	// A shallow floating slab may have no solid face 26 cm underwater.
	// Identify the support from above before requiring a wall for a land exit.
	const bool WallHit = Space.RayPick(Probe, Forward, Radius + 0.22f, collide::rqtStatic, Hit, this);
	const Fvector Wall = WallHit ? Normal(Hit) : Fvector(0.f, 0.f, 0.f);
	const bool StaticLip = WallHit && std::abs(Wall.dotproduct(Forward)) >= 0.65f && std::abs(Wall.y) <= 0.55f;
	if (!StaticLip && !Swim.Inertial) return 0.f;

	// Check the lip, landing surface and head clearance. The tests only
	// authorize a stroke. The collider remains live for the entire exit.
	Probe.y = Surface + Swim.LedgeHeight + 0.05f;
	if (Space.RayPick(Probe, Forward, Reach, collide::rqtBoth, Hit, this))
	{
		return 0.f;
	}
	Probe.mad(Forward, Reach);
	const auto Mask = Swim.Inertial ? collide::rqtBoth : collide::rqtStatic;
	const Fvector Down(0.f, -1.f, 0.f);
	if (!Space.RayPick(Probe, Down, Swim.LedgeHeight + 0.23f, Mask, Hit, this)) return 0.f;
	const float Top = Probe.y - Hit.range;
	const auto* Deck = Hit.IsStatic() ? nullptr : Hit.GetDynamic();
	if (!Deck)
	{
		if (!StaticLip || Normal(Hit).y < 0.71f) return 0.f;
	}
	else
	{
		auto* Object = const_cast<CObject*>(Deck);
		auto* Holder = Object->cast_physics_shell_holder();
		if (!Holder || Object->getDestroy() || Holder->cast_entity_alive()) return 0.f;
		auto* Shell = Holder->PPhysicsShell();
		if (!Shell || !Shell->isActive() || Top < Surface - 0.08f) return 0.f;
		Shell->get_LinearVel(DeckVelocity);
		if (!_valid(DeckVelocity) || std::abs(DeckVelocity.y) > 1.2f || DeckVelocity.square_magnitude() > 9.f)
			return 0.f;
		// Avoid a boost over a wall into a second physics object.
		Fvector Block(Feet.x, Surface, Feet.z);
		if (Space.RayPick(Block, Forward, Reach, collide::rqtBoth, Hit, this)
			&& (Hit.IsStatic() || Hit.GetDynamic() != Deck)) return 0.f;
		Fvector Test;
		Test.mad(Probe, Forward, Radius);
		if (!Space.RayPick(Test, Down, Swim.LedgeHeight + 0.23f, collide::rqtBoth, Hit, this) ||
			Hit.IsStatic() || Hit.GetDynamic() != Deck || std::abs(Test.y - Hit.range - Top) > 0.60f * Radius)
			return 0.f;
	}

	Fvector Size;
	character_physics_support()->movement()->Box().getsize(Size);
	const float Rise = Top - Feet.y;
	Probe.set(Feet.x, Feet.y + Size.y, Feet.z);
	if (Rise <= 0.f || Top > Surface + Swim.LedgeHeight ||
		Space.RayPick(Probe, Fvector(0.f, 1.f, 0.f), Rise + 0.2f, collide::rqtBoth, Hit, this))
	{
		return 0.f;
	}
	Probe.y = Top + Size.y + 0.2f;
	if (Space.RayPick(Probe, Forward, Reach, collide::rqtBoth, Hit, this))
	{
		return 0.f;
	}
	Probe.mad(Forward, Reach);
	if (Space.RayPick(Probe, Fvector(0.f, -1.f, 0.f), Size.y + 0.15f, collide::rqtBoth, Hit, this))
	{
		return 0.f;
	}
	// Avoid boosting into a doorway that is only clear on its centre line.
	const Fvector Side(-Forward.z, 0.f, Forward.x);
	for (float Offset : {-0.8f * Radius, 0.8f * Radius})
	{
		Fvector Margin;
		Margin.mad(Feet, Side, Offset);
		float SideTop = Top;
		if (Deck)
		{
			Fvector SideProbe;
			SideProbe.mad(Margin, Forward, Reach);
			SideProbe.y = Surface + Swim.LedgeHeight + 0.05f;
			if (!Space.RayPick(SideProbe, Down, Swim.LedgeHeight + 0.23f, collide::rqtBoth, Hit, this)
				|| Hit.IsStatic() || Hit.GetDynamic() != Deck) return 0.f;
			SideTop = SideProbe.y - Hit.range;
			if (std::abs(SideTop - Top) > 0.60f * std::abs(Offset) || SideTop > Surface + Swim.LedgeHeight)
				return 0.f;
		}
		Margin.y = SideTop + 0.04f;
		if (Space.RayPick(Margin, Forward, Reach + Radius * 0.6f, collide::rqtBoth, Hit, this))
		{
			return 0.f;
		}
		Margin.mad(Forward, Reach);
		if (Space.RayPick(Margin, Fvector(0.f, 1.f, 0.f), Size.y + 0.18f, collide::rqtBoth, Hit, this) ||
			(!Deck && (!Space.RayPick(Margin, Down, 0.17f, collide::rqtStatic, Hit, this) || Normal(Hit).y < 0.71f)))
		{
			return 0.f;
		}
	}
#ifdef IXRAY_UNIT_TEST
	if (Deck && Autotest::Active())
		Msg("~ [water_deck] boarded candidate rise=%.3f velocity=(%.3f %.3f %.3f)", Rise, VPUSH(DeckVelocity));
#endif
	return Rise;
}

bool CActor::PrepareSwimControl(u32 Wish, float Dt, Fvector& Control)
{
	using namespace ActorWater;
	WadeScale = 1.f;
	if (!IsGameTypeSingle() || !g_Alive() || m_holder || !WaterPhysics::Enabled() || psActorFlags.test(AF_NO_CLIP))
	{
		if (SwimActive)
		{
			ResetSwimControl();
		}
		Air = 1.f;
		DrowningDebt = 0.f;
		return false;
	}
	CPHMovementControl* Movement = character_physics_support()->movement();
	IPHCharacter* Character = Movement->PHCharacter();
	if (!Character || !Character->Exists() || Movement->bNonInteractiveMode)
	{
		ResetSwimControl();
		return false;
	}

	Fvector Feet;
	Character->GetPosition(Feet);
	ActorWater::Command Next;
	Next.Enabled = true;
	Next.Tuning = Swim;
	Next.HeadHeight = std::clamp(CameraHeight(), 0.3f, 4.f);
	Next.BreathSeconds = Swim.BreathSeconds;
	const Immersion Water = Inspect(Feet, Next.HeadHeight, WaterMode, Swim.Classic);
#ifdef IXRAY_UNIT_TEST
	if (WaterTest.Stage != WaterTestRun::Phase::Inactive)
	{
		UpdateWaterTest(Wish, Dt, Next.HeadHeight, Water.Mode, Water.HeadWet);
	}
#endif
	Next.Wet = Water.Fluid.Wet && (Water.HeadWet || ActorWater::Swimming(Water.Mode) ||
		Water.Fluid.Damage > 0.f || Water.Fluid.Flow.square_magnitude() > EPS_S);
	// Keep the physical clock running even on a dry bank when health needs
	// more time to recover than the breath reserve. Inspect() alone decides
	// actual immersion, this flag only wakes a sleeping character.
	Next.Wet |= DrowningDebt > 0.f && Swim.DrownRecovery > 0.f && !GodMode();
	const bool Ladder = Movement->Environment() == CPHMovementControl::peAtWall;
	const bool InMotion = ActorWater::Swimming(Water.Mode) && !Ladder;
	const bool CanSteer = InMotion && !IsTalking() && !IsCameraFocusInputLocked() && !SuicideNow && !DeathActionStarted &&
		CurrentGameUI() && !CurrentGameUI()->TopInputReceiver();
	LedgeCooldown = std::max(0.f, LedgeCooldown - Dt);

	if (Water.HeadWet)
	{
		for (u16 Slot : {u16(HELMET_SLOT), u16(OUTFIT_SLOT)})
		{
			if (auto* Gear = inventory().ItemFromSlot(Slot))
			{
				const float Factor = pSettings->read_if_exists<float>(Gear->object().cNameSect().c_str(), "water_breath_factor", 1.f);
				if (std::isfinite(Factor))
				{
					Next.BreathSeconds *= std::clamp(Factor, 0.1f, 10.f);
				}
			}
		}
	}

	if (CanSteer)
	{
		const float Forward = (Wish & (mcFwd | mcBack)) ? leftStickThreshold.y : 0.f;
		const float Strafe = (Wish & (mcLStrafe | mcRStrafe)) ? leftStickThreshold.x : 0.f;
		Next.Direction.mul(cam_Active()->Direction(), Forward);
		Fvector Right = cam_Active()->Right();
		Right.y = 0.f;
		Right.normalize_safe();
		Next.Direction.mad(Right, Strafe);
		const bool Up = (Wish & mcJump) != 0;
		const bool Down = (Wish & mcCrouch) != 0;
		if (Up || Down)
		{
			Next.Direction.y = Swim.Inertial && Up && !Down ? Next.Direction.y + 1.f : float(Up) - float(Down);
		}
		else if (std::abs(Next.Direction.y) < (Swim.Inertial ? 0.025f : 0.10f))
		{
			Next.Direction.y = 0.f;
		}
		else if (Swim.Classic && Next.Direction.y > 0.f)
		{
			Next.Direction.y += Swim.Inertial ? std::min(1.f, 2.f * Next.Direction.y) : 1.5f * Next.Direction.y;
		}
		if (Next.Direction.square_magnitude() > 1.f)
		{
			Next.Direction.normalize();
		}
		float Factor = 1.f;
		if (Swim.WeightPenalty > 0.f)
		{
			const float Load = inventory().TotalWeight() / std::max(1.f, MaxCarryWeight());
			Factor -= Swim.WeightPenalty * std::clamp(Load, 0.f, 2.f);
		}
		Factor -= Swim.FatiguePenalty * (1.f - std::clamp(conditions().GetPower(), 0.f, 1.f));
		Factor = std::clamp(Factor * (1.f - m_hit_slowmo), 0.15f, 1.f);
		Next.Tuning.Speed *= Factor;
		Next.Tuning.VerticalSpeed *= Factor;
		if ((Up || Swim.AutoExit) && !Down && Forward > 0.f && Next.Direction.y >= 0.f &&
			!Water.HeadWet && LedgeCooldown <= 0.f && !Movement->PHCapture())
		{
			Fvector Motion;
			Character->GetVelocity(Motion);
			if (Motion.y > -3.4f && Motion.x * Next.Direction.x + Motion.z * Next.Direction.z > -0.15f)
			{
				Next.LedgeRise = SwimLedgeRise(Feet, Water.Fluid.Surface, Next.Direction, Character->FootRadius(), Next.DeckVelocity);
			}
			LedgeCooldown = Next.LedgeRise > 0.f ? 0.85f : 0.08f;
		}
	}

	ActorWater::Feedback Result;
	Result.Air = Air;
	if (!Character->UpdateSwim(Next, Result))
	{
		ResetSwimControl();
		return false;
	}
	SwimActive = true;
	Air = std::clamp(Result.Air, 0.f, 1.f);
	HeadWet = Water.HeadWet;
	if (!GodMode())
	{
		if (Result.HealthLoss + Result.DrowningLoss > 0.f)
		{
			conditions().ChangeHealth(-Result.HealthLoss - Result.DrowningLoss);
		}
		if (Swim.DrownRecovery > 0.f)
		{
			if (Result.DrowningLoss > 0.f)
			{
				DrowningDebt = std::min(1.f, DrowningDebt + Result.DrowningLoss);
			}
			else if (!HeadWet && DrowningDebt > 0.f && Result.BreathingTime > 0.f)
			{
				const float Amount = RecoverDrowning(DrowningDebt, 1.f - GetfHealth(), Result.BreathingTime, Swim.DrownRecovery);
				conditions().ChangeHealth(Amount);
			}
		}
		if (Result.Effort > 0.f && Swim.StaminaCost > 0.f)
		{
			conditions().ChangePower(-Swim.StaminaCost * Result.Effort);
		}
	}

	const bool WasSwimming = ActorWater::Swimming(WaterMode);
	WaterMode = Water.Mode;
	SwimMoving = !Next.Direction.similar(Fvector(), 0.01f);
	if (!InMotion)
	{
		if ((Ladder && Water.Fluid.Wet) || WasSwimming)
		{
			WaterMode = ActorWater::State::Exit;
		}
		if (!Ladder && Water.Fluid.Wet)
		{
			WadeScale = 1.f - Swim.WadingPenalty * std::clamp(Water.Depth / (Next.HeadHeight * (Swim.Classic ? 0.56f : 0.72f)), 0.f, 1.f);
		}
		return false;
	}

	// Keep movement intent so the stock ladder acquisition can still see it.
	// Walking, sprint, step effects and fall flags do not describe swimming.
	mstate_real &= ~(mcAnyMove | mcJumpSeq | mcSprint | mcLookout | mcAccel);
	mstate_wishful &= ~mcSprint;
	if (!WasSwimming && (mstate_real & mcCrouch) && Movement->ActivateBoxDynamic(0))
	{
		mstate_real &= ~mcCrouch;
	}
	m_bJumpKeyPressed = (Wish & mcJump) != 0;
	m_fJumpTime = 0.12f;
	m_fFallTime = 0.2f;
	Control.set(Next.Direction.x, 0.f, Next.Direction.z);
	Control.mul(10.f * Next.Tuning.Speed);
	return true;
}

#ifdef IXRAY_UNIT_TEST
bool CActor::StartWaterTest(const Fvector& Start)
{
	if (!Autotest::Active() || WaterTest.Stage != WaterTestRun::Phase::Inactive ||
		!IsGameTypeSingle() || !g_Alive() || m_holder || psActorFlags.test(AF_NO_CLIP) ||
		!Level().ObjectSpace.GetBoundingVolume().contains(Start) || WaterPhysics::Query(Start).Wet)
	{
		return false;
	}
	auto* Character = character_physics_support()->movement()->PHCharacter();
	if (!Character || !Character->Exists())
	{
		return false;
	}
	WaterPhysics::Sample Layers[8]{};
	const u32 Count = WaterPhysics::Column(Start, Start.y - 30.f, Start.y, Layers, 8);
	if (!Count || Count == 8)
	{
		return false;
	}
	const auto& Pool = Layers[Count - 1];
	if (Pool.Surface >= Start.y || Start.y - Pool.Surface > 5.f || Pool.Surface - Pool.Bottom < 2.f)
	{
		return false;
	}

	Fmatrix Pose = XFORM();
	Pose.c = Start;
	ForceTransform(Pose);
	Character->SetVelocity(Fvector(0.f, 0.f, 0.f));
	WaterTest = {};
	WaterTest.Surface = Pool.Surface;
	WaterTest.Stage = WaterTestRun::Phase::Entry;
	Msg("~ [water_test] start=(%.3f,%.3f,%.3f) id=%u surface=%.3f bottom=%.3f hp=%.4f air=%.4f",
		VPUSH(Start), Pool.Id, Pool.Surface, Pool.Bottom, GetfHealth(), Air);
	return true;
}

void CActor::FinishWaterTest(bool Passed, const char* Reason)
{
	Msg("~ [water_test] %s reason=%s time=%.3f max_head_depth=%.3f initial_air=%.5f min_air=%.5f air=%.5f hp=%.4f",
		Passed ? "PASS" : "FAIL", Reason, WaterTest.Elapsed, WaterTest.MaxDepth,
		WaterTest.InitialAir, WaterTest.MinimumAir, Air, GetfHealth());
	WaterTest.Stage = WaterTestRun::Phase::Inactive;
	Autotest::Complete(Passed);
}

void CActor::UpdateWaterTest(u32& Wish, float Dt, float HeadHeight, ActorWater::State Mode, bool Under)
{
	// Exercise the normal crouch and jump paths. Only the initial placement
	// uses ForceTransform. There are no position or velocity writes in this run.
	using Phase = WaterTestRun::Phase;
	auto& Test = WaterTest;
	Wish = 0;
	auto* Character = character_physics_support()->movement()->PHCharacter();
	Fvector Feet, Velocity;
	Character->GetPosition(Feet);
	Character->GetVelocity(Velocity);
	const float Depth = Test.Surface - Feet.y - HeadHeight;
	const bool AtSurface = Mode == ActorWater::State::Surface && !Under && Depth < 0.f;
	Test.Elapsed += Dt;
	if (Test.Elapsed >= Test.NextLog)
	{
		Msg("~ [water_test] t=%.3f phase=%d state=%d feet=(%.3f,%.3f,%.3f) depth=%.3f vy=%.3f speed=%.3f air=%.5f hp=%.4f",
			Test.Elapsed, int(Test.Stage), int(Mode), VPUSH(Feet), Depth, Velocity.y, Velocity.magnitude(), Air, GetfHealth());
		Test.NextLog = Test.Elapsed + 0.25f;
	}
	if (!_valid(Feet) || !_valid(Velocity) || !std::isfinite(Air) || !std::isfinite(GetfHealth()) ||
		GetfHealth() <= 0.f || Test.Elapsed >= 30.f)
	{
		FinishWaterTest(false, "timeout, death or invalid physics");
		return;
	}
	if (Test.Stage == Phase::Entry)
	{
		if (Swim.Classic && ActorWater::Swimming(Mode))
		{
			Wish = mcJump;
		}
		Test.Stable = AtSurface && std::abs(Velocity.y) < 0.24f ? Test.Stable + Dt : 0.f;
		if (Test.Stable >= 0.30f && Air >= 0.9f)
		{
			Test.InitialAir = Air;
			Test.MinimumAir = Air;
			Test.Stage = Swim.Classic && Swim.IdleSink > 0.f ? Phase::Drift : Phase::Dive;
			Test.Stable = 0.f;
			Test.NextLog = 0.f;
		}
	}
	else if (Test.Stage == Phase::Drift)
	{
		if (Under && Mode == ActorWater::State::Diving && Depth > 0.05f && Velocity.y < 0.f)
		{
			Msg("~ [water_test] idle sink verified depth=%.3f vy=%.3f", Depth, Velocity.y);
			Test.Stage = Phase::Dive;
		}
	}
	else if (Test.Stage == Phase::Dive)
	{
		Wish = mcCrouch;
		Test.MinimumAir = std::min(Test.MinimumAir, Air);
		Test.MaxDepth = std::max(Test.MaxDepth, Depth);
		if (Under && Mode == ActorWater::State::Diving && Depth >= 0.25f && Test.InitialAir - Air >= 0.015f)
		{
			Test.Stage = Phase::Ascend;
			Test.NextLog = 0.f;
			Wish = mcJump;
		}
	}
	else if (Test.Stage == Phase::Ascend)
	{
		Wish = mcJump;
		Test.MaxDepth = std::max(Test.MaxDepth, Depth);
		Test.MinimumAir = std::min(Test.MinimumAir, Air);
		if (AtSurface)
		{
			Test.Stage = Phase::Recover;
			Test.NextLog = 0.f;
			Wish = Swim.Classic ? mcJump : 0;
		}
	}
	else if (Test.Stage == Phase::Recover)
	{
		Wish = Swim.Classic ? mcJump : 0;
		Test.Stable = AtSurface && std::abs(Velocity.y) < 0.16f ? Test.Stable + Dt : 0.f;
		if (Test.Stable >= 0.5f && Air > Test.MinimumAir + 0.005f)
		{
			FinishWaterTest(true, "entry, dive, oxygen consumption, resurfacing and recovery");
		}
	}
}
#endif

#ifdef IXRAY_UNIT_TEST
namespace
{
	struct ShoreRun
	{
		bool Active = false;
		bool Ledge = false;
		bool Returning = false;
		bool EnteredShallow = false;
		bool Swam = false;
		bool LeftDeep = false;
		int Forward = -1;
		int Back = -1;
		int Held = -1;
		float Time = 0.f;
		float NextReport = 0.f;
		int LastState = -1;
	};

	ShoreRun& ShoreScenario()
	{
		static ShoreRun Run;
		return Run;
	}
}

bool StartWaterShoreTest(CActor& Player, bool Ledge)
{
	const Fvector Start = Ledge ? Fvector(5.8f, -1.32f, 1.f) : Fvector(-14.f, 0.46f, 0.f);
	if (!Autotest::Active() || !IsGameTypeSingle() || !Player.g_Alive() ||
		xr_strcmp(*Level().name(), "water_lab") || !WaterPhysics::Enabled() ||
		!Level().ObjectSpace.GetBoundingVolume().contains(Start) || psActorFlags.test(AF_NO_CLIP))
	{
		return false;
	}
	auto& Run = ShoreScenario();
	Run = {};
	Run.Ledge = Ledge;
	Run.Forward = get_action_dik(kFWD);
	Run.Back = get_action_dik(kBACK);
	if (Run.Forward < 0 || Run.Back < 0)
	{
		return false;
	}
	Fmatrix Pose = Player.XFORM();
	Pose.c = Start;
	Player.ForceTransform(Pose);
	Player.SetActorDirection(PI_DIV_2);
	Run.Active = true;
	Msg("~ [%s] start=(%.2f,%.2f,%.2f) forward=%d back=%d", Ledge ? "water_ledge" : "water_shore", VPUSH(Start), Run.Forward, Run.Back);
	return true;
}

void StepWaterShoreTest(CActor& Player, u32& Wish, float Dt)
{
	auto& Run = ShoreScenario();
	if (!Run.Active || Level().CurrentControlEntity() != &Player)
	{
		return;
	}
	Run.Time += Dt;
	const Fvector Position = Player.Position();
	const int Mode = Player.WaterState();
	if (Run.Time >= Run.NextReport || Mode != Run.LastState)
	{
		Msg("~ [%s] t=%.3f returning=%d state=%d feet=(%.3f,%.3f,%.3f) air=%.4f hp=%.4f",
			Run.Ledge ? "water_ledge" : "water_shore", Run.Time, int(Run.Returning), Mode, VPUSH(Position), Player.AirFraction(), Player.GetfHealth());
		Run.NextReport = Run.Time + 0.4f;
		Run.LastState = Mode;
	}
	const bool Wading = Mode == 1 || Mode == 2;
	if (Run.Ledge)
	{
		Run.Swam |= Mode == 3 || Mode == 4;
	}
	else if (!Run.Returning)
	{
		Run.EnteredShallow |= Wading;
		Run.Swam |= Run.EnteredShallow && (Mode == 3 || Mode == 4);
		Run.Returning = Run.Swam && Position.x >= -5.f;
	}
	else
	{
		Run.LeftDeep |= Wading;
	}
	const bool Passed = Mode == 0 && (Run.Ledge
		? (Run.Swam && Position.x >= 8.33f && std::abs(Position.y - 0.4f) < 0.035f)
		: (Run.Returning && Run.LeftDeep && Position.x <= -13.f));
	const bool Failed = !Player.g_Alive() || !_valid(Position) || (Run.Ledge
		? (Run.Time > 8.f || Position.x > 11.6f || std::abs(Position.z - 1.f) > 0.4f)
		: (Run.Time > 30.f || Position.x < -15.f || Position.x > -2.f || std::abs(Position.z) > 2.f));
	const int Key = Run.Returning ? Run.Back : Run.Forward;
	if (Run.Held >= 0 && (Key != Run.Held || Passed || Failed))
	{
		Player.IR_OnKeyboardRelease(Run.Held);
		Run.Held = -1;
	}
	if (Failed || Passed)
	{
		Run.Active = false;
		Msg("~ [%s] %s t=%.3f feet=(%.3f,%.3f,%.3f) shallow=%d swim=%d return_wade=%d dry=%d",
			Run.Ledge ? "water_ledge" : "water_shore", Passed && !Failed ? "PASS" : "FAIL", Run.Time, VPUSH(Position),
			int(Run.EnteredShallow), int(Run.Swam), int(Run.LeftDeep), int(Mode == 0));
		Autotest::Complete(Passed && !Failed);
		return;
	}

	// Settle on the bank, then feed the same binding handlers as keyboard input.
	Player.SetActorDirection(PI_DIV_2);
	if (Run.Ledge || Run.Time >= 0.4f)
	{
		if (Run.Held < 0)
		{
			Player.IR_OnKeyboardPress(Key);
			Run.Held = Key;
		}
		Player.IR_OnKeyboardHold(Key);
		Wish = Player.GetMovementState(ACTOR_DEFS::eWishful);
	}
}
#endif
