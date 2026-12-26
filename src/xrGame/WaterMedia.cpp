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
		bool Submerged = false, WasWet = false, Ready = false;
		float Blend = 0, Stroke = 0, Bubbles = 0, Debounce = 0, Report = 0;
		Fvector LastFeet, Surface;
		ref_sound Splash[3];

		Listener(CLevel& LevelOwner) : Owner(&LevelOwner)
		{
			const char* Names[] = {R"(material\actor\step\n_water_2)", R"(material\large-weapon\collide\impact_wpn_large_water1)", R"(material\actor\step\n_water_4)"};
			for (u32 I = 0; I < 3; ++I)
			{
				if (FS.exist(_game_sounds_, (xr_string(Names[I]) + ".ogg").c_str()))
				{
					Splash[I].create(Names[I], st_Effect, sg_Undefined);
				}
			}
		}

		void SetUnderwater(bool Wet)
		{
			if (Wet == Submerged)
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
						Mixer::AddBusShader(Bus, SoundShaderType::LowPass, true);
						Mixer::SetBusShaderParam(Bus, SoundShaderType::LowPass, "cutoff", Eye.SoundProfile == 1 ? 430.f : 780.f);
					}
					else
					{
						Mixer::RemoveBusShader(Bus, SoundShaderType::LowPass, true);
					}
				}
			}
			Submerged = Wet;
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

		void Spray(Fvector Point, float Speed, float Volume, bool Ripple, bool Sound)
		{
			const float Scale = std::clamp(0.35f + std::cbrt(std::max(0.f, Volume)) + 0.065f * Speed, 0.35f, 2.4f);
			const auto Fluid = WaterPhysics::Query({Point.x, Point.y - 0.015f, Point.z});
			if (Fluid.Wet)
			{
				Point.y = Fluid.Surface + 0.01f;
			}
			Particle(Scale > 1.25f ? R"(hit_fx\effects\hit_water_hit_big)" : R"(hit_fx\effects\hit_water_hit)", Point, Scale);
			if (!Ripple && Speed > 0.55f)
			{
				Particle(Scale > 1.25f ? R"(hit_fx\hit_water_01)" : R"(hit_fx\hit_water_00)", Point, Scale);
			}
			if (Sound)
			{
				auto& Audio = Splash[Fluid.SoundProfile == 1 ? 2 : (Speed > 2.2f ? 1 : 0)];
				if (Audio._p)
				{
					float Gain = std::clamp(Scale * (Ripple ? 0.28f : 0.65f), 0.09f, 1.f);
					Audio.play_no_feedback(nullptr, 0, 0, &Point, &Gain);
				}
			}
		}

		void Update()
		{
			const float Dt = std::clamp(Device.fTimeDelta, 0.f, 0.15f);
			const Fvector Camera = Device.vCameraPosition;
			const auto View = WaterPhysics::Query(Camera);
			if (View.Wet)
			{
				Eye = View;
			}
			SetUnderwater(View.Wet && (Submerged || View.Depth > 0.012f));
			WaterView::SetDepth(Owner, Submerged ? View.Depth : 0.f);
			Blend = std::clamp(Blend + (Submerged ? 5.f : -8.f) * Dt, 0.f, 1.f);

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
					Spray(Hit.Point, Hit.Speed, Hit.Volume, Hit.Wake, !Hit.Wake);
					--Budget;
				}
			}

			CActor* Player = g_actor;
			if (!Player || !Player->g_Alive())
			{
				Ready = false;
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
			if (Wet)
			{
				Surface.set(Feet.x, Fluid.Surface, Feet.z);
			}
			if (Ready && Distance < 5.f)
			{
				if (Wet != WasWet && Debounce <= 0.f)
				{
					Push(Wet ? 1 : 2, Surface);
					Spray(Surface, std::min(Speed, 22.f), 0.075f, false, true);
					Debounce = 0.17f;
					Stroke = 0.42f;
				}
				if (Wet && Stroke <= 0.f && Speed > 0.4f && !Player->HeadUnderwater())
				{
					Spray(Surface, Speed, 0.055f, true, Player->WaterState() >= 2);
					Stroke = 0.48f;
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
					Bubbles = 1.45f;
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
		}
	}

	void Stop(CLevel& Owner)
	{
		if (g_Listener && g_Listener->Owner == &Owner)
		{
			g_Listener->SetUnderwater(false);
			WaterView::SetDepth(nullptr, 0.f);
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
