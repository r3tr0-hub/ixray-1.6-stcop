#include "StdAfx.h"
#include "WaterMedia.h"
#include "Level.h"
#include "Actor.h"
#include "ParticlesObject.h"
#include "GamePersistent.h"
#include "../xrEngine/Environment.h"
#include "../Common/WaterView.h"
#include "../xrPhysics/WaterPhysics.h"
#include "../xrSound/New/SoundMixer.h"
#ifdef DEBUG_DRAW
#include "debug_renderer.h"
#endif

namespace WaterMedia
{
	int Debug = 0;

	struct Notice
	{
		u32 Serial = 0;
		int Kind = 0;
		Fvector Position;
	};

	struct Wave
	{
		Fvector Position{}, Velocity{}, Direction{};
		float Age = 0, Amplitude = 0, Size = 0;
		u32 Volume = 0;
	};

	// Only the primary SP listener owns the mixer. No level loading or ODE thread touches it.
	class Listener
	{
	public:
		CLevel* Owner = nullptr;
		xr_vector<WaterPhysics::Body> Bodies;
		xr_vector<WaterPhysics::Event> Events;
		xr_vector<WaterPhysics::Edge> Edges;
		WaterPhysics::Stats Counters;
		WaterPhysics::Sample Eye;
		Notice History[128]{};
		u32 Serial = 0;
		bool Submerged = false, WasWet = false, Ready = false, HeadWet = false, Muffled = false;
		float Blend = 0, Stroke = 0, Bubbles = 0, Debounce = 0, Report = 0;
		float Lens = 0, AirAtExit = 1, BreathDelay = 0;
		Wave Waves[WaterView::Effects::RippleLimit]{};
		u32 WaterStroke = 0, ShotBudget = 8, TrailBudget = 20;
		Fvector LastFeet, Surface;
		ref_sound Splash[4], Entry, Exit, Shot, Flow, Murmur, Inhale;

		Listener(CLevel& LevelOwner) : Owner(&LevelOwner)
		{
			const auto Load = [](ref_sound& Clip, const char* Name)
			{
				if (FS.exist(_game_sounds_, (xr_string(Name) + ".ogg").c_str()))
				{
					Clip.create(Name, st_Effect, sg_Undefined);
				}
			};
			Load(Splash[0], R"(material\actor\step\n_water_1)");
			Load(Splash[1], R"(material\actor\step\n_water_3)");
			Load(Splash[2], R"(material\actor\step\n_water_2)");
			Load(Splash[3], R"(material\actor\step\n_water_4)");
			Load(Entry, R"(material\large-weapon\collide\impact_wpn_large_water1)");
			Load(Exit, R"(material\small-weapon\collide\impact_wpn_small_water2)");
			Load(Shot, R"(material\bullet\collide\water01gr)");
			Load(Flow, R"(ambient\waterflow)");
			Load(Murmur, R"(ambient\special\marsh_bubbles)");
			Load(Inhale, R"(actor\breath_1)");
		}

		static void Loop(ref_sound& Clip, float Gain, float Pitch)
		{
			if (!Clip._p)
				return;
			if (Gain <= 0.001f)
			{
				if (Clip.is_playing())
					Clip.stop();
				return;
			}
			if (!Clip.is_playing())
				Clip.play(nullptr, sm_2D | sm_Looped);
			Clip.set_volume(Gain);
			Clip.set_frequency(Pitch);
		}

		void SetUnderwater(bool Wet)
		{
			const bool Dark = Eye.SoundProfile == 1;
			if (Wet == Submerged && (!Wet || Muffled == Dark))
			{
				return;
			}
			using namespace XRay::Sound;
			for (const char* Name : {"effects", "shooting", "shooting_far", "shooting_indoor", "ambient"})
			{
				if (const u32 Bus = Mixer::FindBus(Name))
				{
					if (Wet)
					{
						if (!Submerged)
							Mixer::AddBusShader(Bus, SoundShaderType::LowPass, true);
						Mixer::SetBusShaderParam(Bus, SoundShaderType::LowPass, "cutoff", Dark ? 430.f : 780.f);
					}
					else
					{
						Mixer::RemoveBusShader(Bus, SoundShaderType::LowPass, true);
					}
				}
			}
			Submerged = Wet;
			Muffled = Dark;
		}

		void Push(int Kind, const Fvector& Point)
		{
			++Serial;
			History[Serial % 128] = {Serial, Kind, Point};
		}

		static void Particle(const char* Name, const Fvector& Point, float Scale)
		{
			if (auto Effect = Particles::Details::CreateOneShot(Name, 720))
			{
				Effect->SetScale(Scale);
				Effect->play_at_pos(Point);
			}
		}

		void Ring(const Fvector& Point, const WaterPhysics::Sample& Fluid, float Size, float Strength, const Fvector& Direction = {})
		{
			if (!Fluid.Wet || Device.vCameraPosition.distance_to_sqr(Point) > 40.f * 40.f)
				return;

			// Give a nearby fresh impact precedence over a remote wake and
			// coalesce adjacent hull contacts. No allocations in the render loop.
			Wave* Slot = nullptr;
			float Weakest = Strength / (1.f + 0.004f * Device.vCameraPosition.distance_to_sqr(Point));
			for (auto& W : Waves)
			{
				if (W.Amplitude <= 0.f)
				{
					Slot = &W;
					Weakest = 0.f;
					continue;
				}
				if (W.Volume == Fluid.Id && W.Age < 0.105f && W.Position.distance_to_sqr(Point) < 0.09f)
				{
					if (W.Amplitude >= Strength)
						return;
					Slot = &W;
					break;
				}
				const float Score = W.Amplitude * std::max(0.f, 1.f - W.Age * 0.6f)
					/ (1.f + 0.004f * Device.vCameraPosition.distance_to_sqr(W.Position));
				if (Score < Weakest)
				{
					Slot = &W;
					Weakest = Score;
				}
			}
			if (!Slot)
				return;
			Slot->Velocity = Fluid.Flow;
			Slot->Direction.set(Direction.x, 0.f, Direction.z);
			Slot->Direction.normalize_safe();
			Slot->Position.set(Point.x, Fluid.Surface, Point.z);
			Slot->Volume = Fluid.Id;
			Slot->Amplitude = Strength;
			Slot->Size = Size;
			Slot->Age = 0.f;
		}

		void Publish()
		{
			WaterView::Effects Frame{};
			WaterPhysics::MovingPlane Planes[WaterView::Effects::PlaneLimit]{};
			const u32 Count = WaterPhysics::MovingPlanes(Planes, WaterView::Effects::PlaneLimit);
			for (u32 I = 0; I < Count; ++I)
			{
				const auto& P = Planes[I];
				Frame.Rect[I].set(P.MinX, P.MinZ, P.MaxX, P.MaxZ);
				Frame.Level[I].set(P.BaseY, P.Surface - P.BaseY, 0.f, 0.f);
			}
			u32 N = 0;
			for (const Wave& W : Waves)
			{
				if (W.Amplitude <= 0.f)
					continue;
				float Y = W.Position.y;
				for (u32 I = 0; I < Count; ++I)
					if (Planes[I].Id == W.Volume)
						Y = Planes[I].Surface;
				Frame.Origin[N].set(W.Position.x, Y, W.Position.z, W.Age);
				Frame.Shape[N].set(W.Direction.x, W.Direction.z, W.Amplitude, W.Size);
				++N;
			}
			Frame.Control.set(float(Count), float(N), Blend, Eye.VisualProfile == 1 ? 1.f : 0.f);
			Frame.Camera.set(Submerged ? Eye.Depth : 0.f, Lens, Eye.Flow.x, Eye.Flow.z);
			WaterView::Publish(Owner, Frame);
		}

		void Spray(Fvector Point, float Speed, float Volume, bool Ripple, bool Sound,
			bool Entering = true, float Multiplier = 1.f, const Fvector& Direction = {})
		{
			if (Multiplier <= 0.f)
				return;
			const float Scale = std::clamp((0.35f + std::cbrt(std::max(0.f, Volume)) + 0.065f * Speed) * Multiplier, 0.2f, 2.8f);
			const auto Fluid = WaterPhysics::Query({Point.x, Point.y - 0.015f, Point.z});
			if (Fluid.Wet)
			{
				Point.y = Fluid.Surface + 0.01f;
			}
			Ring(Point, Fluid, Ripple ? -Scale : Scale, Scale * (Ripple ? 0.48f : 1.f), Direction);
			if (!Ripple)
				Particle(Scale > 1.25f ? R"(hit_fx\effects\hit_water_hit_big)" : R"(hit_fx\effects\hit_water_hit)", Point, Scale);
			if (!Ripple && Speed > 0.55f)
			{
				Particle(Scale > 1.25f ? R"(hit_fx\hit_water_01)" : R"(hit_fx\hit_water_00)", Point, Scale);
			}
			if (Sound)
			{
				auto& Audio = Ripple ? Splash[WaterStroke++ % 4] : (Entering ? Entry : Exit);
				if (Audio._p)
				{
					float Gain = std::clamp(Scale * (Ripple ? 0.28f : 0.65f), 0.09f, 1.f);
					float Pitch = std::clamp(1.11f - 0.11f * Scale - (Fluid.SoundProfile == 1 ? 0.14f : 0.f), 0.70f, 1.08f);
					Audio.play_no_feedback(nullptr, 0, 0, &Point, &Gain, &Pitch);
				}
			}
		}

		void Update()
		{
			const float Dt = std::clamp(Device.fTimeDelta, 0.f, 0.15f);
			ShotBudget = 8;
			TrailBudget = 20;
			for (auto& W : Waves)
			{
				if (W.Amplitude <= 0.f)
					continue;
				W.Age += Dt;
				W.Position.x += W.Velocity.x * Dt;
				W.Position.z += W.Velocity.z * Dt;
				if (W.Age >= 1.65f)
					W.Amplitude = 0.f;
			}
			const Fvector Camera = Device.vCameraPosition;
			const auto View = WaterPhysics::Query(Camera);
			if (View.Wet)
			{
				Eye = View;
			}
			const bool WasBelow = Submerged;
			SetUnderwater(View.Wet && (Submerged || View.Depth > 0.012f));
			Lens = Submerged ? 0.f : WasBelow ? Blend : std::max(0.f, Lens - Dt * 0.82f);
			Blend = std::clamp(Blend + (Submerged ? 5.f : -8.f) * Dt, 0.f, 1.f);
			Loop(Flow, Blend * (0.12f + 0.045f * std::min(Eye.Depth, 3.f)), 0.68f);
			Loop(Murmur, Blend * (Muffled ? 0.27f : 0.14f), 0.87f);

			WaterPhysics::ReadFrame(Events, Bodies, Counters, Debug > 0);
			unsigned Budget = 10;
			for (const auto& Hit : Events)
			{
				if (!Hit.Wake)
				{
					Push(Hit.Entering ? 3 : 4, Hit.Point);
				}
				if (Budget && Hit.Point.distance_to_sqr(Camera) < 70.f * 70.f && Hit.Speed > 0.16f)
				{
					Spray(Hit.Point, Hit.Speed, Hit.Volume, Hit.Wake, !Hit.Wake, Hit.Entering, Hit.Wake ? 1.f : Hit.ImpactScale);
					--Budget;
				}
			}

			CActor* Player = g_actor;
			if (!Player || !Player->g_Alive())
			{
				HeadWet = Ready = false;
				return;
			}
			const Fvector Feet = Player->Position();
			const auto Fluid = WaterPhysics::Query({Feet.x, Feet.y + 0.035f, Feet.z});
			const bool Wet = Player->WaterState() != 0 && Fluid.Wet;
			const float Distance = Ready ? Feet.distance_to(LastFeet) : 0.f;
			const float Speed = Distance / std::max(Dt, 0.001f);
			Stroke -= Dt;
			Debounce -= Dt;
			Bubbles -= Dt;
			BreathDelay -= Dt;
			if (Player->HeadUnderwater())
				AirAtExit = Player->AirFraction();
			else if (Ready && HeadWet && AirAtExit < 0.77f && BreathDelay <= 0.f && Inhale._p && Distance < 5.f)
			{
				float Gain = std::clamp(0.82f * (1.f - AirAtExit), 0.20f, 0.85f);
				Inhale.play_no_feedback(nullptr, sm_2D, 0, nullptr, &Gain);
				BreathDelay = 2.5f;
			}
			HeadWet = Player->HeadUnderwater();
			if (Wet)
			{
				Surface.set(Feet.x, Fluid.Surface, Feet.z);
			}
			if (Ready && Distance < 5.f)
			{
				if (Wet != WasWet && Debounce <= 0.f)
				{
					Push(Wet ? 1 : 2, Surface);
					Spray(Surface, std::min(Speed, 22.f), 0.075f, false, true, Wet);
					Debounce = 0.17f;
					Stroke = 0.42f;
				}
				if (Wet && Stroke <= 0.f && Speed > 0.4f && !Player->HeadUnderwater())
				{
					Fvector Direction;
					Direction.sub(Feet, LastFeet);
					Spray(Surface, Speed, 0.055f, true, Player->WaterState() >= 2, true, 1.f, Direction);
					Stroke = std::clamp(0.62f / Speed, 0.25f, 0.6f);
				}
				if (Player->HeadUnderwater() && Submerged && Bubbles <= 0.f)
				{
					Fvector Point;
					Point.mad(Camera, Device.vCameraDirection, 0.48f);
					Point.y -= 0.22f;
					if (WaterPhysics::Query(Point).Wet)
					{
						Particle(R"(anomaly2\effects\mozg_buble)", Point, 0.25f);
					}
					Bubbles = 0.50f + 0.95f * Player->AirFraction();
				}
			}
			LastFeet = Feet;
			WasWet = Wet;
			Ready = true;
			Report -= Dt;
			if (Debug && Report <= 0.f)
			{
				Msg("* Water: xyz=(%.2f %.2f %.2f) id=%u depth=%.3f mode=%d air=%.3f head=%d camera=%d volumes=%u bodies=%u probes=%u queries=%u ms=%.3f",
					Feet.x, Feet.y, Feet.z, Fluid.Id, Fluid.Depth, Player->WaterState(), Player->AirFraction(), int(Player->HeadUnderwater()),
					int(Submerged), Counters.Volumes, Counters.Bodies, Counters.Probes, Counters.Queries, Counters.Milliseconds);
				Report = 0.5f;
			}
		}
	};

	static Listener* g_Listener = nullptr;

	void Impact(const Fvector& Point, float Scale, bool Explosion)
	{
		auto* L = g_Listener;
		if (!L || L->Owner != g_pGameLevel || !L->ShotBudget || Scale <= 0.f || Point.distance_to_sqr(Device.vCameraPosition) > 10000.f)
			return;
		const auto Fluid = WaterPhysics::Query({Point.x, Point.y - 0.015f, Point.z});
		if (!Fluid.Wet || std::abs(Point.y - Fluid.Surface) > 0.12f)
			return;
		--L->ShotBudget;
		Fvector P{Point.x, Fluid.Surface, Point.z};
		const float Size = std::clamp(Scale * (Explosion ? 1.65f : 0.55f), 0.23f, 3.f);
		L->Ring(P, Fluid, Size, Size * 1.4f);
		L->Particle(Explosion ? R"(hit_fx\effects\hit_water_hit_big)" : R"(hit_fx\hit_water_00)", P, Size);
		if (Explosion)
			L->Particle(R"(hit_fx\hit_water_01)", P, Size);
		auto& Clip = Explosion ? L->Entry : L->Shot;
		if (Clip._p)
		{
			float Gain = std::clamp(Size, 0.16f, 1.f);
			Clip.play_no_feedback(nullptr, 0, 0, &P, &Gain);
		}
	}

	void Trail(const Fvector& From, const Fvector& To)
	{
		auto* L = g_Listener;
		if (!L || L->Owner != g_pGameLevel || !L->TrailBudget)
			return;
		const float Length = From.distance_to(To);
		if (Length < 0.06f)
			return;
		const u32 Count = u32(std::clamp(iCeil(Length * 2.5f), 1, 10));
		for (u32 I = 0; I < Count && L->TrailBudget; ++I)
		{
			Fvector P;
			P.lerp(From, To, (float(I) + 0.5f) / float(Count));
			if (P.distance_to_sqr(Device.vCameraPosition) < 625.f && WaterPhysics::Query(P).Wet)
			{
				L->Particle(R"(anomaly2\effects\mozg_buble)", P, 0.10f);
				--L->TrailBudget;
			}
		}
	}

	void Frame(CLevel& Owner)
	{
		if (Owner.IsParallel() || g_dedicated_server || !WaterPhysics::Enabled() || Device.Paused())
		{
			return;
		}
		if (!g_Listener)
		{
			g_Listener = new Listener(Owner);
		}
		if (g_Listener->Owner == &Owner)
		{
			g_Listener->Update();
			g_Listener->Publish();
		}
	}

	void Stop(CLevel& Owner)
	{
		if (g_Listener && g_Listener->Owner == &Owner)
		{
			g_Listener->SetUnderwater(false);
			Listener::Loop(g_Listener->Flow, 0.f, 1.f);
			Listener::Loop(g_Listener->Murmur, 0.f, 1.f);
			WaterView::Publish(nullptr, {});
			xr_delete(g_Listener);
		}
	}

	void Environment()
	{
		if (!g_Listener || g_Listener->Owner != g_pGameLevel || g_Listener->Blend <= 0.f || Device.Paused())
		{
			return;
		}
		auto* Env = g_pGamePersistent->Environment().CurrentEnv;
		if (!Env)
		{
			return;
		}
		const float W = g_Listener->Blend;
		const bool Marsh = g_Listener->Eye.VisualProfile == 1;
		const float Far = Marsh ? 6.f : 16.f;
		const Fvector Tint = Marsh ? Fvector(0.12f, 0.17f, 0.085f) : Fvector(0.04f, 0.16f, 0.18f);
		Env->fog_color.lerp(Env->fog_color, Tint, W);
		Env->fog_density += (0.975f - Env->fog_density) * W;
		Env->fog_distance += (Far - Env->fog_distance) * W;
		Env->fog_near *= 1.f - W;
		Env->fog_far += (Far - Env->fog_far) * W;
		Env->rain_density *= 1.f - W;
		Env->sky_color.mul(1.f - 0.78f * W);
		Env->clouds_color.w *= 1.f - W;
	}

	void RenderDebug()
	{
#ifdef DEBUG_DRAW
		if (!Debug || !g_Listener || g_Listener->Owner != g_pGameLevel)
		{
			return;
		}
		auto& Draw = Level().debug_renderer();
		WaterPhysics::GetEdges(Device.vCameraPosition, 100.f, g_Listener->Edges);
		for (auto& Edge : g_Listener->Edges)
		{
			Draw.draw_line(Fidentity, Edge.A, Edge.B, Edge.Dry ? 0xffff9152 : 0xff00cfff);
		}
		for (auto& B : g_Listener->Bodies)
		{
			Draw.draw_aabb(B.Center, 0.035f, 0.035f, 0.035f, 0xffffdf00);
			Draw.draw_aabb(B.BuoyancyCenter, 0.03f, 0.03f, 0.03f, 0xff00ffff);
			Fvector Tip;
			Tip.mad(B.BuoyancyCenter, B.Force, 1.f / std::max(200.f, B.Force.magnitude() * 0.5f));
			Draw.draw_line(Fidentity, B.BuoyancyCenter, Tip, 0xff54ff95);
		}
		if (g_actor)
		{
			const Fvector Feet = g_actor->Position();
			for (float H : {0.035f, 0.5f * g_actor->CameraHeight(), g_actor->CameraHeight()})
			{
				const Fvector P{Feet.x, Feet.y + H, Feet.z};
				Draw.draw_aabb(P, 0.05f, 0.05f, 0.05f, WaterPhysics::Query(P).Wet ? 0xff2277ff : 0xffffffff);
			}
		}
#endif
	}

	bool CameraWet() { return g_Listener && g_Listener->Owner == g_pGameLevel && g_Listener->Submerged; }
	u32 LastEvent() { return g_Listener && g_Listener->Owner == g_pGameLevel ? g_Listener->Serial : 0; }
	int EventKind(u32 Serial)
	{
		return LastEvent() && Serial && g_Listener->History[Serial % 128].Serial == Serial ? g_Listener->History[Serial % 128].Kind : 0;
	}
	Fvector EventPoint(u32 Serial)
	{
		return EventKind(Serial) ? g_Listener->History[Serial % 128].Position : Fvector{};
	}
}
